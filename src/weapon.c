// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later

#define _GNU_SOURCE
#include "controllers.h"
#include "hands.h"
#include "module.h"
#include "play.h"
#include "reload.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define TITLE_TIMESTAMP 1794606036u

#define PLAYER_PED_ID 0x6471F11FF69D8A77u
#define GET_CURRENT_PED_WEAPON 0x465FE2ABC5781BB4u
#define GET_CURRENT_PED_WEAPON_GUID 0xC498B5E24B6DE1D7u
#define GET_AMMO_IN_CLIP_BY_INVENTORY_UID 0x767F0AE99870FF7Au
#define SET_AMMO_IN_CLIP 0x29A34B68232D56CBu
#define GET_PED_AMMO_TYPE_FROM_WEAPON 0xCD94608B80152C74u
#define GET_PED_AMMO_BY_TYPE 0xAA86B93EC62DDFCEu
#define SET_PED_AMMO_BY_TYPE 0xEE189281A02E1E0Fu
#define IS_PED_RELOADING 0x739BA6AEDB4EFF39u
#define IS_ENTITY_DEAD 0x18AFB44582A4E077u
#define IS_PED_IN_ANY_VEHICLE 0xE2DA35F466854298u
#define IS_CUTSCENE_PLAYING 0x5729033625EDA6F2u
#define IS_FULL_FIRST_PERSON 0x6BA55EF6A2A154F5u
#define IS_PLAYER_SWITCH_IN_PROGRESS 0xAD6886E212DF34E0u
#define GET_MAX_AMMO_IN_CLIP 0x15769D055C723003u
#define IS_WEAPON_REVOLVER 0xA57DCD443DED0E2Fu
#define IS_WEAPON_SHOTGUN 0xB1316A2A38AC79E8u
#define IS_WEAPON_REPEATER 0x4FF564622CF523FAu
#define IS_WEAPON_LAUNCHER 0xC6F47CEF4B193234u
#define IS_WEAPON_PISTOL 0xCE1125492239B0A1u
#define IS_WEAPON_RIFLE 0x81403BDFF57DCE84u
#define IS_WEAPON_SMG 0xA3A19F618E10F58Du
#define IS_WEAPON_SNIPER 0x7BFB8D1A95299AB7u

#define LOOK_SECONDS 0.1f
#define NEARLY_DRY 4
#define AWAKE_SECONDS 8.5f
#define SHOT_SECONDS 0.25f
#define STILL_FRAMES 8
#define STILL_SECONDS 0.1f
#define UNSEEN_SECONDS 0.3f
#define LONGEST_SECONDS 1
#define WATCH_SECONDS 2
#define GONE_SECONDS 0.25f
#define MOST_WRITES 4
#define STRIKES 3
#define MOST_ROUNDS 1000
#define LARGEST_SIZE 100
#define PLENTY 999
#define FEW 300

typedef struct { _Alignas(16) uint64_t at[16]; } cells;

typedef struct {
    uint64_t ped[2], id[2];
    uint32_t weapon, ammo;
    int clip, count;
    const char *stop;
    bool held;
    bool reloads;
    bool only_reloads;
} gun;

typedef struct {
    uint64_t id[2];
    uint32_t weapon;
    weapon_kind kind;
    int capacity;
    bool known;
    int asked;
    bool cut;
} model;

typedef enum { UNSURE, APART, TOGETHER } counting;

typedef struct {
    uint32_t ammo;
    counting counts, leans;
    int seen;
    bool asked;
    bool filled;
    int full, refused;
} tally;

typedef enum { PLAYING, AWAY, AT_ONCE } meantime;

typedef struct {
    bool runs;
    bool watching;
    bool failed;
    bool silent;
    float gone;
    gun gun;
    counting counts;
    int clip, count;
    int owned;
    int gained;
    int due;
    int back;
    int owed;
    int set, wrote;
    bool set_waits, wrote_waits;
    bool ours;
    int beside;
    int writes;
    bool out;
    float age, still;
    int frames;
} load;

static struct {
    pengvin_config_id_t mode, hand, slide, endless, pouch;
    float fill_wait;
    int most;
    unsigned frame;
    int kept_out;
    int tried;
    bool on, given_up, told;
    float awake, since;
    bool keeps_last;
    reload motion;
    gun now;
    bool known;
    uint64_t change;
    model models[16];
    tally tallies[32];
    unsigned next_model, next_tally;
    unsigned strikes;
    uint32_t stream;
    gun base;
    int shots;
    int fired;
    float still;
    load load;
    bool silent;
    uint64_t failed;
    float sound[3][2400];
} w;

static struct { uint64_t hash; unsigned frame; uint64_t is[2]; } answers[] = {{PLAYER_PED_ID, 0, {0}}, {IS_ENTITY_DEAD, 0, {0}}, {IS_PED_IN_ANY_VEHICLE, 0, {0}},
    {IS_CUTSCENE_PLAYING, 0, {0}}, {IS_PLAYER_SWITCH_IN_PROGRESS, 0, {0}}, {IS_FULL_FIRST_PERSON, 0, {0}}};

static bool call(uint64_t hash, const uint64_t *args, size_t count, uint64_t *results, size_t room) {
    for (size_t i = 0; i < sizeof answers / sizeof *answers; i++) {
        if (answers[i].hash != hash || !w.frame) continue;
        if (answers[i].frame != w.frame) {
            uint64_t is[2] = {0};
            if (!host->natives.invoke(hash, args, count, is, hash == PLAYER_PED_ID ? 2 : 1)) break;
            memcpy(answers[i].is, is, sizeof is);
            answers[i].frame = w.frame;
        }
        memcpy(results, answers[i].is, (room < 2 ? room : 2) * sizeof *results);
        return true;
    }
    if (host->natives.invoke(hash, args, count, results, room)) return true;
    if (w.failed != hash) say(PENGVIN_LOG_WARN, "reload: the game's function %016llx did not answer", (unsigned long long)hash);
    w.failed = hash;
    w.silent = true;
    return false;
}

static bool yes(uint64_t hash, const uint64_t *args, size_t count, bool *answered) {
    uint64_t r[1] = {0};
    if (!call(hash, args, count, r, 1)) *answered = false;
    return (r[0] & 0xFF) != 0;
}

static bool read_clip(gun *g) {
    cells id = {{g->id[0], g->id[1]}}, clip = {0};
    bool ok = true;
    const uint64_t args[] = {g->ped[0], g->ped[1], (uintptr_t)&clip, (uintptr_t)&id};
    if (!yes(GET_AMMO_IN_CLIP_BY_INVENTORY_UID, args, 4, &ok) || !ok) return false;
    g->clip = (int32_t)clip.at[0];
    return g->clip >= 0 && g->clip <= MOST_ROUNDS;
}

static bool read_count(gun *g) {
    uint64_t r[1] = {0};
    const uint64_t args[] = {g->ped[0], g->ped[1], g->ammo};
    if (!call(GET_PED_AMMO_BY_TYPE, args, 3, r, 1)) return false;
    g->count = (int32_t)r[0];
    return g->count >= 0;
}

static bool read_gun(gun *g) {
    *g = (gun){0};
    bool ok = true;
    if (!call(PLAYER_PED_ID, NULL, 0, g->ped, 2) || !(g->ped[0] | g->ped[1])) return false;
    const uint64_t ped[] = {g->ped[0], g->ped[1], 0, 0, 0};
    if (yes(IS_ENTITY_DEAD, ped, 2, &ok)) g->stop = "the player died";
    if (yes(IS_CUTSCENE_PLAYING, NULL, 0, &ok) || yes(IS_PLAYER_SWITCH_IN_PROGRESS, NULL, 0, &ok)) g->stop = "the game has the player";
    if (yes(IS_PED_IN_ANY_VEHICLE, ped, 5, &ok)) g->stop = "the player is in a vehicle";
    g->held = !g->stop;
    g->reloads = yes(IS_PED_RELOADING, ped, 2, &ok);
    g->only_reloads = g->reloads && !g->stop;
    if (g->reloads) g->stop = "the game is reloading";
    cells found = {0}, id = {0};
    const uint64_t in_hand[] = {g->ped[0], g->ped[1], (uintptr_t)&found, 0, 0}, which[] = {g->ped[0], g->ped[1], (uintptr_t)&id};
    if (!yes(GET_CURRENT_PED_WEAPON, in_hand, 5, &ok) || !yes(GET_CURRENT_PED_WEAPON_GUID, which, 3, &ok)) return false;
    memcpy(g->id, id.at, sizeof g->id);
    g->weapon = (uint32_t)found.at[0];
    uint64_t ammo[1] = {0};
    const uint64_t of[] = {g->ped[0], g->ped[1], g->weapon};
    if (!g->weapon || !(g->id[0] | g->id[1]) || !call(GET_PED_AMMO_TYPE_FROM_WEAPON, of, 3, ammo, 1)) return false;
    g->ammo = (uint32_t)ammo[0];
    return ok && g->ammo && read_clip(g) && read_count(g);
}

bool game_has_player(void) {
    if (!w.mode) return false;
    bool ok = true;
    if (yes(IS_CUTSCENE_PLAYING, NULL, 0, &ok) || yes(IS_PLAYER_SWITCH_IN_PROGRESS, NULL, 0, &ok)) return true;
    uint64_t ped[2] = {0};
    return call(PLAYER_PED_ID, NULL, 0, ped, 2) && (ped[0] | ped[1]) && yes(IS_ENTITY_DEAD, ped, 2, &ok);
}

bool game_on_foot(void) {
    if (!w.mode) return false;
    bool ok = true;
    uint64_t ped[5] = {0};
    if (!call(PLAYER_PED_ID, NULL, 0, ped, 2) || !(ped[0] | ped[1])) return false;
    return !yes(IS_ENTITY_DEAD, ped, 2, &ok) && !yes(IS_PED_IN_ANY_VEHICLE, ped, 5, &ok) && ok;
}

bool game_in_first_person(void) {
    bool ok = true;
    return w.mode && yes(IS_FULL_FIRST_PERSON, NULL, 0, &ok);
}

int weapon_fired(void) { return w.fired; }
uint32_t weapon_loaded(void) { return w.on && w.awake > 0 && w.known && w.now.held && !w.now.stop && w.now.clip > 0 && !w.load.runs && w.motion.step == RELOAD_REST ? w.now.weapon : 0; }

static const char *const KIND_NAMES[] = {"none of ours", "a magazine", "opened to load", "single rounds"};

static bool same_gun(const gun *a, const gun *b) { return memcmp(a->id, b->id, sizeof a->id) == 0; }

static int ask_size(const gun *g, model *m) {
    cells most = {0};
    const uint64_t of[] = {g->ped[0], g->ped[1], g->weapon, 1};
    const int asked = call(GET_MAX_AMMO_IN_CLIP, of, 4, most.at, 1) ? (int32_t)most.at[0] : -1;
    if (asked > 0 && asked <= LARGEST_SIZE && !m->cut) m->capacity = asked;
    if (m->capacity < g->clip) m->capacity = g->clip;
    return asked;
}

static model *model_of(const gun *g) {
    model *m = NULL;
    for (size_t i = 0; i < sizeof w.models / sizeof *w.models && !m; i++)
        if (w.models[i].weapon && !memcmp(w.models[i].id, g->id, sizeof g->id)) m = &w.models[i];
    if (!m) {
        m = &w.models[w.next_model++ % (sizeof w.models / sizeof *w.models)];
        *m = (model){.id = {g->id[0], g->id[1]}, .weapon = g->weapon, .capacity = g->clip};
        say(PENGVIN_LOG_INFO, "reload: a new gun, %08x: asking the game about it", g->weapon);
    }
    if (m->capacity < g->clip) m->capacity = g->clip;
    if (m->known) return m;
    w.silent = false;
    const int asked = ask_size(g, m);
    bool ok = true;
    const uint64_t weapon[] = {g->weapon};
    const bool shells = yes(IS_WEAPON_SHOTGUN, weapon, 1, &ok) || yes(IS_WEAPON_REPEATER, weapon, 1, &ok);
    const bool breaks = yes(IS_WEAPON_REVOLVER, weapon, 1, &ok) || yes(IS_WEAPON_LAUNCHER, weapon, 1, &ok);
    const bool magazine = yes(IS_WEAPON_PISTOL, weapon, 1, &ok) || yes(IS_WEAPON_RIFLE, weapon, 1, &ok) ||
                          yes(IS_WEAPON_SMG, weapon, 1, &ok) || yes(IS_WEAPON_SNIPER, weapon, 1, &ok);
    m->known = !w.silent || ++m->asked == 3;
    if (!m->known) return m;
    if (breaks || ((shells || magazine) && m->capacity <= 2)) m->kind = WEAPON_BREAK;
    else if (shells) m->kind = WEAPON_SHELLS;
    else if (magazine) m->kind = WEAPON_MAGAZINE;
    say(PENGVIN_LOG_INFO, "reload: gun %08x loads by %s; %d in it, %d at most (the game says %d), %d counted, ammunition %08x",
        g->weapon, KIND_NAMES[m->kind], g->clip, m->capacity, asked, g->count, g->ammo);
    return m;
}

#define PISTOL_ROUNDS 0x743D4F54u

static tally *tally_of(uint32_t ammo) {
    for (size_t i = 0; i < sizeof w.tallies / sizeof *w.tallies; i++)
        if (w.tallies[i].ammo == ammo ) return &w.tallies[i];
    tally *t = &w.tallies[w.next_tally++ % (sizeof w.tallies / sizeof *w.tallies)];
    *t = (tally){.ammo = ammo, .counts = ammo == PISTOL_ROUNDS ? TOGETHER : UNSURE};
    return t;
}

static int shots_in(float seconds) { return 2 + (int)(30 * seconds); }

static void learn(const gun *was, const gun *is, bool same, float passed) {
    const int fired = was->clip - is->clip;
    if (!same || is->stop || fired < 0 || fired > shots_in(passed) || is->count > was->count) {
        w.base = *is;
        w.shots = 0;
        w.still = 0;
        return;
    }
    w.shots += fired > 0;
    w.still = fired || is->count != was->count ? 0 : w.still + passed;
    if (w.still < SHOT_SECONDS) return;
    const int clip = w.base.clip - is->clip, count = w.base.count - is->count, shots = w.shots;
    const counting seen = !shots ? UNSURE : count == 0 ? APART : count == clip ? TOGETHER : UNSURE;
    w.base = *is;
    w.shots = 0;
    if (seen == UNSURE) return;
    tally *t = tally_of(is->ammo);
    if (seen == t->counts || seen != t->leans) t->seen = 0;
    if (seen == t->counts) return;
    t->leans = seen;
    t->seen += shots;
    int needed = 2;
    for (size_t i = 0; i < sizeof w.tallies / sizeof *w.tallies; i++)
        if (w.tallies[i].counts == seen && t->counts == UNSURE) needed = 1;
    if (t->seen < needed) return;
    t->counts = seen;
    t->seen = 0;
    say(PENGVIN_LOG_INFO, "reload: the game's count %s the rounds in the gun (gun %d to %d, count %d to %d, ammunition %08x)",
        seen == APART ? "leaves out" : "holds", is->clip + clip, is->clip, is->count + count, is->count, is->ammo);
}

static int spare(const gun *g) {
    const counting counts = tally_of(g->ammo)->counts;
    const int rest = counts == APART ? g->count : counts == TOGETHER ? g->count - g->clip : 0;
    return rest > 0 ? rest : 0;
}

static void give_cue(reload_cue cue, float pulled, int gun_hand);
static int gun_hand(void) { return host->config.get_choice(host->config.ctx, w.hand) == 1 ? 0 : 1; }

static void give_up(const char *why) {
    say(PENGVIN_LOG_ERROR, "reload: %s; reloading by hand is off until the game starts again", why);
    toast("Reload by hand stopped: the game's ammunition did not add up. The game reloads as usual.", 8000);
    w.given_up = true;
    w.load.runs = false;
}

#define MOST_OUT 3

static void end_badly(load *l) {
    l->runs = false;
    if (l->out) {
        w.kept_out = MOST_OUT;
        return;
    }
    if (w.on) give_cue(CUE_REFUSE, 0, gun_hand());
    if (++w.strikes == STRIKES) give_up("the rounds could not be moved");
}

static bool follow(load *l, int clip, int count, int shots, meantime since) {
    const int up = clip - l->gun.clip, more = count - l->gun.count, way = l->set - l->gun.clip;
    int fired = 0;
    if (l->set_waits && (way > 0 ? up > 0 : up < 0) && way && clip <= l->set && clip >= l->set - shots) {
        l->set_waits = false;
        l->gained += way;
        if (l->due < l->gained) l->due = l->gained;
        fired = l->set - clip;
    } else if (up > 0 && l->set_waits && since != AWAY) {
        l->gained += up;
        if (clip < l->set) {
            l->set_waits = false;
            model *m = model_of(&l->gun);
            m->capacity = clip;
            m->cut = true;
        }
    } else if (up > 0) {
        if (since != PLAYING || (more && more != -up)) return false;
        l->due += up;
    } else if (-up <= shots) {
        fired = -up;
    } else if (since == PLAYING && -up <= l->gained && (!more || more == -up || more == up)) {
        l->gained += up;
        l->back -= up;
        model *m = model_of(&l->gun);
        m->capacity = clip;
        m->cut = true;
    } else if (since == PLAYING && !clip && more == (l->counts == APART ? -up : 0)) {
        l->ours = false;
        return true;
    } else {
        return false;
    }
    l->owned -= fired;
    if (l->counts == TOGETHER) l->owed += fired;

    const bool ours = l->ours, added = l->counts == TOGETHER && (since == AT_ONCE ? count > l->wrote : more && count == l->wrote + clip);
    if (!more && !added) return true;
    l->ours = false;
    if (l->wrote_waits && (count == l->wrote || added)) {
        l->wrote_waits = false;
        l->beside = count - l->wrote;
        return l->ours = true;
    }
    if (more > 0) {
        if (l->back && more == l->back) l->back = 0;
        else if (l->counts == TOGETHER && up > 0 && more <= up && more >= up - shots) {
            l->owed -= fired;
            l->owned -= up - more;
        }
        else if (since != PLAYING) return false;
        else l->owned += more;
        l->ours = ours;
        return true;
    }
    if (l->counts == APART) return -more <= l->due && (since == PLAYING || -more >= l->gained - shots);
    if (more == up) {
        l->owed -= fired;
        return true;
    }
    const int paid = -more < l->owed ? -more : l->owed;
    l->owed -= paid;
    const int rest = -more - paid;
    if (rest <= shots) l->owned -= rest;
    return rest <= shots || rest == l->gained;
}

static void take_back(load *l);

static void look(load *l, int shots, meantime since) {
    gun now = l->gun;
    uint64_t ped[2] = {0};
    w.silent = false;
    const bool same = call(PLAYER_PED_ID, NULL, 0, ped, 2) && ped[0] == now.ped[0] && ped[1] == now.ped[1];
    const bool read = same && read_clip(&now) && read_count(&now);
    l->silent = w.silent;
    if (l->silent) {
        if (!l->failed && !l->watching) take_back(l);
        return;
    }
    const gun was = l->gun;
    if (!read || !follow(l, now.clip, now.count, shots, since)) {
        say(l->watching ? PENGVIN_LOG_INFO : PENGVIN_LOG_ERROR, "reload: %s; %d in the gun and %d counted became %d and %d: left alone",
            same ? "something else changed the ammunition" : "another person is played", was.clip, was.count, now.clip, now.count);
        if (l->watching) l->runs = false;
        else end_badly(l);
        return;
    }
    if (now.clip == was.clip && now.count == was.count) return;
    if (l->watching)
        say(PENGVIN_LOG_INFO, "reload: since then gun %d to %d, count %d to %d", was.clip, now.clip, was.count, now.count);
    l->gun = now;
    l->still = 0;
    l->frames = 0;
}

static void put_clip(load *l, int rounds) {
    cells id = {{l->gun.id[0], l->gun.id[1]}};
    uint64_t r[1];
    const uint64_t args[] = {l->gun.ped[0], l->gun.ped[1], (uintptr_t)&id, (uint64_t)rounds};
    if (rounds < l->gun.clip && !l->out) l->back += l->gun.clip - rounds;
    l->set = rounds;
    l->set_waits = true;
    l->age = l->still = 0;
    l->frames = 0;
    call(SET_AMMO_IN_CLIP, args, 4, r, 1);
    look(l, 0, AT_ONCE);
}

static void put_count(load *l, int rounds) {
    for (int i = 0; i < 2; i++) {
        const int beside = l->beside;
        l->wrote = rounds > beside ? rounds - beside : 0;
        l->wrote_waits = true;
        l->writes++;
        l->age = l->still = 0;
        l->frames = 0;
        const uint64_t args[] = {l->gun.ped[0], l->gun.ped[1], l->gun.ammo, (uint64_t)l->wrote, 0};
        call(SET_PED_AMMO_BY_TYPE, args, 5, NULL, 0);
        look(l, 0, AT_ONCE);
        if (!l->runs || l->silent || l->beside == beside) return;
    }
}

static void take_back(load *l) {
    const int clip = l->gun.clip > l->gained ? l->gun.clip - l->gained : 0;
    l->failed = true;
    put_clip(l, clip);
    if (l->runs && l->silent && l->writes) put_count(l, l->counts == APART ? l->owned - clip : l->owned);
}

static void judge(load *l) {
    const int want = l->counts == APART ? l->owned - l->gun.clip : l->owned, off = want - l->gun.count;
    const bool right = !off || (l->counts == TOGETHER && off < 0 && -off <= l->owed) ;
    if (l->watching) {
        if (!off || off != l->gained) return;
        say(PENGVIN_LOG_WARN, "reload: the game took the %d rounds late, and so twice", off);
        l->watching = false;
    } else if (!l->gained && !l->failed) {
        say(PENGVIN_LOG_WARN, "reload: the game did not take the rounds");
        take_back(l);
        return;
    } else if (l->gun.clip > l->owned && l->writes < MOST_WRITES) {
        l->writes++;
        put_clip(l, l->owned);
        return;
    }
    if (right && !l->failed) {
        say(PENGVIN_LOG_INFO, "reload: %d moved; gun %d to %d, count %d to %d%s", l->gained, l->clip, l->gun.clip, l->count, l->gun.count,
            l->counts == APART && !l->writes ? " (the game took them itself)" : "");
        w.strikes = 0;
        l->watching = true;
        l->age = 0;
    } else if (right) {
        say(PENGVIN_LOG_ERROR, "reload: gun %d and count %d could not be changed as they should; the gun has %d, the count is %d",
            l->clip, l->count, l->gun.clip, l->gun.count);
        end_badly(l);
    } else if (l->writes < MOST_WRITES && (l->ours || (off <= l->due && -off <= l->due))) {
        put_count(l, want);
    } else if (!l->failed && off < 0) {
        take_back(l);
    } else {
        give_up("the rounds could not be put back");
    }
}

static void load_tick(double dt, bool player_ready) {
    load *l = &w.load;
    if (!l->runs) return;
    const bool still = !(dt >= 0 && dt < 1);
    const float passed = still ? 0 : (float)dt;
    if (!player_ready || still) l->gone += still ? 1 : passed;
    if (!player_ready) return;
    const float gone = l->gone;
    l->gone = 0;
    if (!l->runs) return;
    l->still += passed;
    l->frames++;
    l->age += passed;
    if (gone > GONE_SECONDS) look(l, shots_in(0), AWAY);
    else look(l, shots_in(gone + passed), PLAYING);
    if (!l->runs) return;
    if (l->watching && (l->age > WATCH_SECONDS || (w.known && !same_gun(&l->gun, &w.now)))) {
        l->runs = false;
        return;
    }
    const bool late = !l->watching && l->age > LONGEST_SECONDS;
    if (l->silent) {
        if (late) end_badly(l);
        return;
    }
    const float needed = l->gained || l->failed ? STILL_SECONDS : UNSEEN_SECONDS;
    if (late || (l->frames >= STILL_FRAMES && l->still >= needed)) judge(l);
}

static void take_out(int to) {
    load *l = &w.load;
    const int up = w.now.clip - to;
    say(PENGVIN_LOG_INFO, "reload: the game loaded the gun by itself while its magazine was out, %d to %d: taken out again", to, w.now.clip);
    *l = (load){.runs = true, .out = true, .gun = w.now, .counts = TOGETHER, .clip = w.now.clip, .count = w.now.count, .due = up, .owned = w.now.count};
    put_clip(l, to);
}

static bool begin_load(int want) {
    if (w.load.runs && !w.load.watching) {
        say(PENGVIN_LOG_INFO, "reload: the last rounds are still on their way; nothing moved");
        return false;
    }
    gun g;
    if (!read_gun(&g) || (g.stop && !(g.only_reloads && w.now.only_reloads)) || !same_gun(&g, &w.now)) {
        say(PENGVIN_LOG_INFO, "reload: the gun changed at the last moment; nothing moved");
        return false;
    }
    model *m = model_of(&g);
    ask_size(&g, m);
    const int room = m->capacity - g.clip, rest = spare(&g);
    int n = want < room ? want : room;
    if (n > rest) n = rest;
    if (n <= 0) return false;
    load *l = &w.load;
    *l = (load){.runs = true, .gun = g, .counts = tally_of(g.ammo)->counts, .clip = g.clip, .count = g.count, .due = n};
    l->owned = g.count + (l->counts == APART ? g.clip : 0);
    if (l->counts == TOGETHER && same_gun(&g, &w.base)) {
        const int owed = (w.base.clip - g.clip) - (w.base.count - g.count);
        l->owed = owed > 0 ? owed : 0;
        l->owned -= l->owed;
    }
    put_clip(l, g.clip + n);
    return l->runs && !l->failed;
}

static void make_sounds(void) {
    static const float PITCH[] = {900, 1700, 500}, LENGTH[] = {0.006f, 0.004f, 0.012f};
    uint32_t noise = 1;
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 2400; i++) {
            noise = noise * 1664525 + 1013904223;
            const float t = (float)i / 48000, hiss = (float)(int32_t)noise / 2147483648.0f;
            w.sound[k][i] = expf(-t / LENGTH[k]) * (0.6f * hiss + 0.4f * sinf(2 * (float)M_PI * PITCH[k] * t));
        }
}

static void give_cue(reload_cue cue, float pulled, int gun_hand) {
    static const struct { float gun, other; uint32_t ms; int sound; } FEEL[CUES] = {
        [CUE_POUCH] = {0, 0.5f, 30, -1},  [CUE_REFUSE] = {0.6f, 0.6f, 120, -1}, [CUE_OPEN] = {0.6f, 0, 30, 0},
        [CUE_TAKE] = {0, 0.6f, 30, 1},    [CUE_DROP] = {0, 0.3f, 60, -1},       [CUE_SEAT] = {0.7f, 0.7f, 40, 0},
        [CUE_LOAD] = {1, 1, 60, 2},       [CUE_MISS] = {0, 0.5f, 25, -1},
        [CUE_SWAP] = {0.6f, 0.6f, 30, 0}, [CUE_TOUCH] = {0, 0.5f, 35, -1},    [CUE_HOLD] = {0.3f, 0.8f, 40, -1},
        [CUE_BACK] = {0.6f, 1, 90, 0},    [CUE_SLIP] = {0, 0.4f, 60, -1},
    };
    if (cue == CUE_NONE) return;
    if (cue == CUE_PULL) controllers_buzz(!gun_hand, 0.35f + 0.45f * pulled, 25);
    if (FEEL[cue].gun > 0) controllers_buzz(gun_hand, FEEL[cue].gun, FEEL[cue].ms);
    if (FEEL[cue].other > 0) controllers_buzz(!gun_hand, FEEL[cue].other, FEEL[cue].ms);
    const int k = FEEL[cue].sound;
    if (k < 0) return;
    if (w.stream) host->audio.stream_write(host->audio.ctx, w.stream, w.sound[k], 2400);
    else if (host->audio.clip_play_pcm) host->audio.clip_play_pcm(host->audio.ctx, (uint32_t)k, 48000, 1, w.sound[k], 2400, 0.5f);
}

static void open_sound(bool on) {
    const pengvin_audio_api_t *a = &host->audio;
    if (!a->stream_open || !a->stream_write || !a->stream_close) return;
    if (on && !w.stream) w.stream = a->stream_open(a->ctx, 48000, 1, 0.5f);
    if (!on && w.stream) a->stream_close(a->ctx, w.stream), w.stream = 0;
}

#define GET_CURRENT_PED_WEAPON_ENTITY_INDEX 0x650F4A03C4C6F56Cu
#define ATTACHED_TO_RIGHT_HAND 0x562E4C2A72A20A2Fu
#define ATTACHED_TO_LEFT_HAND 0xECDA45FE2912BC38u
#define GET_ENTITY_BONE_INDEX_BY_NAME 0x3893EDB145357016u
#define DOES_ENTITY_EXIST 0xD1F0E9882BD42914u
#define GET_ENTITY_MODEL 0x6DEF2C9A2589560Cu
#define MOST_LINES 12

static struct {
    uint64_t dead[8];
    unsigned deads;
    uint32_t told[32], asked_of;
    unsigned tolds;
    int next;
    uint64_t gun[2], right[2], gun_model, right_model;
    char found[400];
    bool empty, loads;
    float waited, into;
    uint64_t left;
    int lines;
} parts;

static bool ask(uint64_t hash, const uint64_t *args, size_t count, uint64_t *results, size_t room) {
    for (unsigned i = 0; i < parts.deads; i++) if (parts.dead[i] == hash) return false;
    if (host->natives.invoke(hash, args, count, results, room)) return true;
    if (parts.deads < sizeof parts.dead / sizeof *parts.dead) parts.dead[parts.deads++] = hash;
    say(PENGVIN_LOG_WARN, "parts: the game's function %016llx did not answer, and is not asked again", (unsigned long long)hash);
    return false;
}

static uint64_t model_of_thing(const uint64_t thing[2]) {
    const uint64_t args[] = {thing[0], thing[1]};
    uint64_t there[1] = {0}, name[1] = {0};
    if (!(thing[0] | thing[1]) || !ask(DOES_ENTITY_EXIST, args, 2, there, 1) || !(there[0] & 0xFF)) return 0;
    return ask(GET_ENTITY_MODEL, args, 2, name, 1) ? name[0] : 0;
}

bool weapon_in_hand(int side) {
    static struct { int64_t at; bool is; } last[2];
    struct timespec t = {0};
    clock_gettime(CLOCK_MONOTONIC, &t);
    const int64_t now = t.tv_sec * 1000000000ll + t.tv_nsec;
    if (last[side].at && (now - last[side].at < 100000000 || now - last[!side].at < 5000000)) return last[side].is;
    last[side].at = now;
    uint64_t ped[2] = {0}, thing[2] = {0}, there[1] = {0};
    if (!w.mode || !call(PLAYER_PED_ID, NULL, 0, ped, 2) || !(ped[0] | ped[1])) return last[side].is = false;
    if (ask(side ? ATTACHED_TO_RIGHT_HAND : ATTACHED_TO_LEFT_HAND, ped, 2, thing, 2))
        return last[side].is = (thing[0] | thing[1]) && ask(DOES_ENTITY_EXIST, thing, 2, there, 1) && there[0] & 0xFF;
    return last[side].is = side == !weapon_left_handed() && w.known && w.now.held;
}
bool weapon_carries(int side) { return w.motion.step == RELOAD_CARRY && side == weapon_left_handed(); }

static bool ask_parts(const gun *g) {
    static const char *const BONES[] = {"WAPClip", "WAPClip_2", "AAPClip", "Gun_Magazine", "Gun_Clip", "Gun_Mag", "w_magazine", "w_clip", "magazine", "mag", "clip",
                                        "Gun_GripR", "Gun_Muzzle", "Gun_VFX_Eject"};
    enum { GUN, RIGHT, GUN_MODEL, RIGHT_MODEL, FIRST_BONE, END = FIRST_BONE + sizeof BONES / sizeof *BONES };
    if (parts.asked_of != g->weapon) parts.asked_of = g->weapon, parts.next = GUN;
    const uint64_t ped[] = {g->ped[0], g->ped[1], 0};
    const int at = parts.next++;
    if (at == GUN) {
        say(PENGVIN_LOG_INFO, "parts: asking the game what gun %08x is made of", g->weapon);
        *parts.found = '\0';
        if (!ask(GET_CURRENT_PED_WEAPON_ENTITY_INDEX, ped, 3, parts.gun, 2)) memset(parts.gun, 0, sizeof parts.gun);
    } else if (at == RIGHT) {
        if (!ask(ATTACHED_TO_RIGHT_HAND, ped, 2, parts.right, 2)) memset(parts.right, 0, sizeof parts.right);
    } else if (at == GUN_MODEL) {
        parts.gun_model = model_of_thing(parts.gun);
    } else if (at == RIGHT_MODEL) {
        parts.right_model = model_of_thing(parts.right);
    } else if (at < END && (parts.gun_model || parts.right_model)) {
        const uint64_t *of = parts.gun_model ? parts.gun : parts.right;
        cells name = {0};
        strncpy((char *)&name, BONES[at - FIRST_BONE], sizeof name - 1);
        const uint64_t args[] = {of[0], of[1], (uintptr_t)&name};
        uint64_t there[1] = {0}, index[1] = {0};
        if (!ask(DOES_ENTITY_EXIST, args, 2, there, 1) || !(there[0] & 0xFF)) return parts.asked_of = 0, false;
        const size_t end = strlen(parts.found);
        if (ask(GET_ENTITY_BONE_INDEX_BY_NAME, args, 3, index, 1) && (int32_t)index[0] >= 0)
            snprintf(parts.found + end, sizeof parts.found - end, " %s %d", BONES[at - FIRST_BONE], (int32_t)index[0]);
    } else {
        say(PENGVIN_LOG_INFO, "parts: gun %08x is model %016llx, the right hand holds model %016llx; bones:%s", g->weapon, (unsigned long long)parts.gun_model,
            (unsigned long long)parts.right_model, *parts.found ? parts.found : " none of those asked for");
        return true;
    }
    return false;
}

static void look_at_parts(bool same, float passed) {
    const gun *g = &w.now;
    if (!same) parts.empty = parts.loads = false;
    if (!g->held) return;
    if (g->reloads) {
        if (!parts.loads) {
            parts.loads = true, parts.into = 0, parts.left = 0, parts.lines = 0;
            if (g->clip) say(PENGVIN_LOG_INFO, "parts: the game loads gun %08x with %d still in it", g->weapon, g->clip);
            else say(PENGVIN_LOG_INFO, "parts: the game loads the empty gun %08x, %.2f s after its last round at most", g->weapon, (double)((parts.empty ? parts.waited : 0) + passed));
        } else parts.into += passed;
        const uint64_t ped[] = {g->ped[0], g->ped[1]};
        uint64_t thing[2] = {0};
        const uint64_t model = ask(ATTACHED_TO_LEFT_HAND, ped, 2, thing, 2) ? model_of_thing(thing) : 0;
        if (model != parts.left && parts.lines++ < MOST_LINES)
            say(PENGVIN_LOG_INFO, "parts: %.1f s into it the left hand holds %s %016llx", (double)parts.into, model ? "model" : "nothing after", (unsigned long long)(model ? model : parts.left));
        parts.left = model;
    } else {
        if (parts.loads) say(PENGVIN_LOG_INFO, "parts: that took it %.1f s; %d in the gun", (double)(parts.into + passed), g->clip);
        parts.loads = false;
        parts.waited = parts.empty && !g->clip ? parts.waited + passed : 0;
        bool told = false;
        for (unsigned i = 0; i < parts.tolds; i++) told |= parts.told[i] == g->weapon;
        if (!told && parts.tolds < sizeof parts.told / sizeof *parts.told && ask_parts(g)) parts.told[parts.tolds++] = g->weapon;
    }
    parts.empty = !g->clip;
}

#define DISABLE_CONTROL_ACTION 0xF863094301664992u
#define INPUT_RELOAD 0xE30CD707u

static void keep_out(reload_input *in, bool loading, float passed) {
    static struct { int clip, count, before, frames; float still; } own;
    const bool out = w.motion.step != RELOAD_REST && in->mode == RELOAD_FULL && in->kind == WEAPON_MAGAZINE && in->weapon == w.motion.weapon;
    if (!out) {
        w.kept_out = 0;
        return;
    }
    const uint64_t control[] = {0, INPUT_RELOAD, 1};
    ask(DISABLE_CONTROL_ACTION, control, 3, NULL, 0);
    const bool comes_out = loading && w.load.out, loaded = !loading && w.now.clip > w.motion.clip;
    if (tally_of(w.now.ammo)->counts != TOGETHER || (loaded && w.kept_out >= MOST_OUT)) return;
    if (w.now.only_reloads) in->stop = NULL;
    if (comes_out) in->clip = w.motion.clip;
    if (!loaded) {
        if (!loading) own.before = w.now.count, own.frames = 0, own.still = 0, own.clip = -1;
        return;
    }
    const bool moves = own.clip != w.now.clip || own.count != w.now.count;
    own.clip = w.now.clip, own.count = w.now.count;
    own.frames = moves ? 0 : own.frames + 1;
    own.still = moves ? 0 : own.still + passed;
    in->clip = w.motion.clip;
    if ((own.frames < STILL_FRAMES || own.still < STILL_SECONDS)) return;
    if (own.count != own.before) {
        say(PENGVIN_LOG_INFO, "reload: the game loaded the gun by itself, %d to %d, and its count went from %d to %d: left alone", w.motion.clip, own.clip, own.before, own.count);
        w.kept_out = MOST_OUT;
        return;
    }
    w.kept_out++;
    take_out(w.motion.clip);
}

bool weapon_out(void) {
    return w.on && w.awake > 0 ? w.known && w.now.held : weapon_in_hand(weapon_left_handed() ? 0 : 1);
}

static void never_out(const model *m, float passed) {
    w.fill_wait -= w.fill_wait > 0 ? passed : 0;
    const bool on = w.endless && host->config.get_bool(host->config.ctx, w.endless);
    if (w.now.count > w.most) w.most = w.now.count;
    if (!on || !w.now.held || !m->kind || w.fill_wait > 0) return;
    if ((w.load.runs || w.motion.step > RELOAD_OPEN)) return;
    tally *t = tally_of(w.now.ammo);
    if (t->filled) {
        t->filled = false;
        t->full = w.most;
        t->refused = t->full ? 0 : t->refused + 1;
        say(PENGVIN_LOG_INFO, "reload: never out of ammunition: the game keeps %d rounds of %08x%s", t->full, t->ammo, t->refused == STRIKES ? "; not asked again" : "");
    }
    const int enough = t->full && t->full - t->full / 3 < FEW ? t->full - t->full / 3 : FEW;
    if (t->refused >= STRIKES || w.now.count >= enough) return;
    const uint64_t args[] = {w.now.ped[0], w.now.ped[1], w.now.ammo, PLENTY, 0};
    call(SET_PED_AMMO_BY_TYPE, args, 5, NULL, 0);
    t->filled = true;
    w.fill_wait = 1;
    read_count(&w.now);
    w.most = w.now.count;
    w.base = w.now, w.shots = 0, w.still = 0;
}

static void forget(void) {
    w.motion = (reload){.stale = true};
    w.known = false;
    w.since = LOOK_SECONDS;
}

void weapon_tick(double dt, bool player_ready) {
    if (!w.mode) return;
    w.frame += w.frame + 1 ? 1 : 2;
    load_tick(dt, player_ready);
    const uint32_t mode = w.given_up ? RELOAD_OFF : host->config.get_choice(host->config.ctx, w.mode);
    const bool on = (mode > RELOAD_OFF && mode < RELOAD_MODES);
    controllers_want(on);
    if (on != w.on) {
        if (!w.given_up) say(PENGVIN_LOG_INFO, "reload: by hand is %s", on ? mode == RELOAD_EASY ? "on, easy" : "on, full" : "off");
        w.on = on;
        w.awake = 0;
        open_sound(on);
        forget();
    }
    if (!on) return;

    reload_input in = {.dt = (float)dt, .mode = (int)mode};
    controllers_see(&in.view);
    if (in.view.hand[0].held || in.view.hand[1].held) w.awake = AWAKE_SECONDS;
    else if (w.awake > 0) w.awake -= dt > 0 ? (float)dt : 0;
    if (!(w.awake > 0) || !player_ready) {
        if (w.motion.step != RELOAD_REST)
            say(PENGVIN_LOG_INFO, "reload: ended without a round: %s", player_ready ? "the controllers are gone" : "the player is gone");
        if (w.known || w.motion.step != RELOAD_REST) forget();
        return;
    }
    in.left_handed = host->config.get_choice(host->config.ctx, w.hand) == 1;
    if (!w.told && mode < RELOAD_MODES) {
        w.told = true;
        toast(mode == RELOAD_EASY ? "Reload by hand: squeeze at your hip, bring the hand to the gun."
                                  : "Reload by hand: your magazines are at your waist. Squeeze there, bring it to the gun.", 8000);
    }

    const float passed = dt > 0 ? (float)dt : 0;
    w.since += passed;
    const bool loading = w.load.runs && !w.load.watching;
    if (w.motion.step != RELOAD_REST || w.since >= LOOK_SECONDS || (w.keeps_last && w.now.clip <= NEARLY_DRY) || play_waits()) {
        const gun was = w.now;
        const bool had = w.known;
        const float waited = w.since;
        w.since = 0;
        w.known = read_gun(&w.now);
        const bool same = w.known && had && was.weapon == w.now.weapon && same_gun(&was, &w.now);
        if (!same) w.change++;
        learn(&was, &w.now, same && !loading, waited);
        if (same && !loading && was.clip > w.now.clip) w.fired += was.clip - w.now.clip;
        if (w.known && w.now.stop && !(had && was.stop))
            say(PENGVIN_LOG_INFO, "reload: waiting: %s (gun %d, count %d)", w.now.stop, w.now.clip, w.now.count);
        if (w.known) look_at_parts(same, waited);
    }
    if (w.known) {
        const model *m = model_of(&w.now);
        never_out(m, passed);
        in.kind = m->kind;
        in.weapon = w.change;
        in.clip = w.now.clip;
        in.capacity = m->capacity;
        in.spare = spare(&w.now);
        if (!in.spare && in.clip >= in.capacity && w.now.count > in.clip) in.spare = w.now.count - in.clip;
        in.stop = w.now.stop;
        in.held = w.now.held;
    } else {
        in.stop = "no gun is in hand";
    }

    in.slide = host->config.get_bool(host->config.ctx, w.slide);
    in.pouch = w.pouch ? (int)host->config.get_choice(host->config.ctx, w.pouch) : POUCH_AT_HIP;
    if (w.known) keep_out(&in, loading, passed);
    if (loading) w.motion.clip = in.clip;
    const reload_step before = w.motion.step;
    reload_output out;
    play_share(&in, &w.motion);
    w.keeps_last = in.keeps_last;
    reload_update(&w.motion, &in, &out);
    play_gun_open(w.motion.step != RELOAD_REST && in.mode == RELOAD_FULL && in.kind != WEAPON_SHELLS);
    if (w.motion.dry && w.motion.step == RELOAD_OPEN && before == RELOAD_REST) say(PENGVIN_LOG_INFO, "reload: the gun ran dry with %d in it: its magazine falls out", in.clip);
    if (before == RELOAD_CARRY && w.motion.step != before) {
        const hands_shown seen = hands_carry_shown();
        say(PENGVIN_LOG_INFO, "reload: it was in the hand for %.1f s and came to %.2f m from where it goes in; drawn %u times, %u of them in view, %u in the game's picture",
            (double)w.motion.carried, (double)fminf(w.motion.nearest, 9), seen.drawn, seen.in_view, seen.in_picture);
        if (out.cue == CUE_DROP && !out.stopped) say(PENGVIN_LOG_INFO, "reload: put away with the gun's button");
    } else if (before != RELOAD_CARRY && w.motion.step == RELOAD_CARRY) {
        hands_carry_shown();
    }
    if (out.stopped) say(PENGVIN_LOG_INFO, "reload: ended without a round: %s", out.stopped);
    if (out.fresh) {
        say(PENGVIN_LOG_INFO, "reload: another magazine is in the gun; it was full, so no round moves");
    } else if (w.motion.step != before && !out.stopped && !out.load) {
        static const char *const STEPS[] = {"closed again", "the gun is open", "ammunition in hand", "in the gun, not closed yet"};
        say(PENGVIN_LOG_INFO, "reload: %s", STEPS[w.motion.step]);
    }
    if (out.cue == CUE_HOLD) say(PENGVIN_LOG_INFO, "reload: the hand has the slide");
    if (out.cue == CUE_BACK) say(PENGVIN_LOG_INFO, "reload: the slide is back, and is to be let go");
    if (out.cue == CUE_SLIP) say(PENGVIN_LOG_INFO, "reload: the slide was let go of %.0f%% of the way back", (double)(100 * out.pulled));
    if (out.cue == CUE_MISS)
        say(PENGVIN_LOG_INFO, "reload: the hand closed where there is no ammunition: %.2f m to its side of the head, %.2f below it, %.2f before it",
            (double)w.motion.beside.x, (double)-w.motion.beside.y, (double)w.motion.beside.z);
    if (out.tried && out.cue != CUE_MISS && w.tried++ < 40)
        say(PENGVIN_LOG_INFO, "reload: the hand closed at the waist, %.2f m to its side, %.2f below the eyes, %.2f before them: %s (%d of %d in the gun, %d beside it)",
            (double)w.motion.beside.x, (double)-w.motion.beside.y, (double)w.motion.beside.z,
            w.motion.step == RELOAD_CARRY ? "it has ammunition" : w.motion.in_pouch ? "there is none for it" : "not where the ammunition is", in.clip, in.capacity, in.spare);
    if (out.load) {
        if (w.now.clip > in.clip && !loading) say(PENGVIN_LOG_INFO, "reload: the game has just loaded the gun itself: its rounds stay in");
        else if (!begin_load(out.load)) out.cue = CUE_REFUSE, out.placed = false;
        w.since = LOOK_SECONDS;
    }
    hands_reload(&w.motion, &in, &out, hands_training());
    if (out.cue == CUE_REFUSE && w.known) {
        tally *t = tally_of(w.now.ammo);
        if (t->counts == UNSURE && !t->asked) {
            t->asked = true;
            say(PENGVIN_LOG_INFO, "reload: refused: too few shots seen yet, so the count is not understood");
            toast("Reload by hand: fire two shots with this gun first, so that the count can be checked.", 5000);
        }
    }
    give_cue(out.cue, out.pulled, in.left_handed ? 0 : 1);
}

bool weapon_left_handed(void) { return w.hand && host->config.get_choice(host->config.ctx, w.hand) == 1; }

void weapon_start(void) {
    if (host->title_timestamp != TITLE_TIMESTAMP) {
        say(PENGVIN_LOG_WARN, "reload: not the game version this was made for; no reload by hand");
        return;
    }
    make_sounds();
    const pengvin_config_api_t *c = &host->config;
    const pengvin_utf8_t modes[RELOAD_MODES] = {text("Off"), text("Easy"), text("Full")}, hands[] = {text("Right"), text("Left")};
    w.mode = c->register_choice(c->ctx, text("hand_reload"), text("Reload by hand"),
                                text("With VR controllers. Easy: squeeze at the hip, bring the hand to the gun. Full: the old "
                                     "magazine falls out as you take a new one, and the gun is loaded once the new one is in it. Until then the "
                                     "game does not reload by itself."),
                                modes, RELOAD_MODES, RELOAD_OFF, NULL, 0);
    const pengvin_utf8_t places[POUCH_PLACES] = {text("Side hip"), text("Front of the belt"), text("Both")};
    w.pouch = c->register_choice(c->ctx, text("pouch"), text("Magazine pouch"),
                                 text("Where on your belt you reach for ammunition with the reload by hand: beside the hip of the hand "
                                      "without the gun, at the front of the belt, or either."),
                                 places, POUCH_PLACES, POUCH_AT_HIP, NULL, 0);
    w.slide = c->register_bool(c->ctx, text("reload_slide"), text("Pull the slide"),
                               text("With the full reload by hand: after a magazine into an empty gun, pull its slide back to finish."), false, NULL, 0);
    w.endless = c->register_bool(c->ctx, text("endless_ammo"), text("Never run out of ammunition"),
                                 text("For practising the reload by hand: the rounds beside the gun in your hand are filled up again and again. Its magazine still "
                                      "runs empty. The game saves the rounds you have."), false, NULL, 0);
    w.hand = c->register_choice(c->ctx, text("gun_hand"), text("Gun hand"), text("The hand that holds the gun."), hands, 2, 0,
                                NULL, 0);
    forget();
}
