// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// A test aid: two buttons that change the player's guns for the next or the last few of a list, to try reloading by hand with each. The
// list is a file of the machine, not a part of the module: guns.txt in the module's data folder, one hash in hexadecimal at the start of a
// line. Without it there are no buttons.
//
// The game lets one person carry only so many (seen: two and two), and does not say so: it brings the gun and it is not there.
// So the loadouts are found by trying. Once a gun stays away while another of its kind is carried, that kind is full, and it is among the
// first to be asked for the next time. One that stays away twice with none of its kind there, or once with none at all, is not to be had.
// What came together is a loadout from then on. The first is what the player had.
//
// The game brings a gun with a task of its own, which a script asks for with a token of its program. The task has to be held in memory
// until it has ended, and let go of on the thread that asked: let go of earlier, it breaks the game's memory. So one that does not end
// is never let go of.
#include "code_is.h"
#include "module.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PLAYER_PED_ID 0x6471F11FF69D8A77u
#define GIVE 0xF6B90B9A3B4F8493u
#define CARRIES 0x2BD74AAD0D65E791u
#define VALID 0xA30CCB4C6C838EE9u
#define TASK_KIND 0xB160382E3F59FF92u // of the tasks the giving is one of
#define ONE_OF_IT 0xFFFFFFFF00000001u
#define NO_REASON 0xE4DF46D500000000u // "default"
#define HOLD 0x381A110u
#define LET_GO 0x205D410u
#define LOADS_A_SAVE 0x9DF77C0u // a byte, 1 while it does
#define TITLE_TIMESTAMP 1794606036u
#define IS_LONG 0xDCA728E5A6798C28u
#define IS_SHORT 0x0F57373710CB6546u
#define TO_HAND 0xAB6883F352096D4Du
#define IN_HAND 0x465FE2ABC5781BB4u
#define ITS_ID 0xC498B5E24B6DE1D7u
#define TAKE 0x6E7EEB7AAE3C48EAu
#define PAUSED 0x7446278u // a byte, 0 in play
#define PATIENCE 10.0 // seconds for one gun
#define TAKING 4.0    // and to take one away, in play
#define PAUSE 0.25    // between two
#define MOST 128
#define LOST_MOST 3   // tasks that never ended, before it is given up for this run

typedef struct { _Alignas(16) uint64_t is[4]; } holder;
typedef struct { _Alignas(16) uint64_t is[16]; } cells;
enum { NOT_YET = -1, NEVER = -2 }; // in no loadout so far; not to be had
static struct {
    uint32_t gun[MOST];
    int guns;
    bool ready, wanted; // the script thread's, like all below
    int in[MOST], kind[MOST]; // the loadout each is in; 0 short, 1 long, 2 neither
    bool away[MOST], tried[MOST]; // stayed away once; asked for in this change
    int alone[MOST];    // stayed away so often with none of its kind there
    int loadouts, here, to, step; // so many are known, the one the player has, the one that is to come, and which way
    bool full[3], begun; // no more of that kind go in; the player's own have been looked at
    bool gone;          // what is not of the loadout to come
    int taking;         // the gun that is being taken away, or -1
    double taking_for;
    int at, came;
    bool runs;          // one is on its way
    holder held[LOST_MOST + 1]; // the last may be in use; the ones before it are lost and stay as they are
    int lost;
    uintptr_t thread, heap;
    double now, since, next;
    bool no_program;    // said once
} g;

static bool look(uintptr_t at, void *out, size_t bytes) { return at >= 0x10000 && host->memory.read(at, out, bytes); }
static uintptr_t pointer(uintptr_t at) {
    uint64_t is = 0;
    return look(at, &is, sizeof is) ? (uintptr_t)is : 0;
}
static uint32_t number(uintptr_t at) {
    uint32_t is = 0;
    return look(at, &is, sizeof is) ? is : 0;
}

// The running script's token for such tasks, or 0. Its program lists its kinds in ranges: whose they are, the first and the end.
static uint32_t token(uintptr_t thread) {
    const uintptr_t frame = pointer(thread + 0x48), program = frame ? pointer(frame + 8) : 0;
    const uint32_t ranges = program ? number(program + 0x144) : 0;
    const uintptr_t table = program ? pointer(program + 0x148) : 0;
    if (!table || !ranges || ranges > 64) return 0;
    for (uint32_t i = 0; i < ranges; i++) {
        const uintptr_t range = table + i * 24u, kinds = pointer(pointer(range) + 0x30);
        const uint32_t first = number(range + 16), end = number(range + 20);
        if (!kinds || end <= first || end - first > 200000) continue;
        for (uint32_t t = first; t < end; t++) {
            uint64_t kind;
            if (!look(kinds + (t - first) * (uintptr_t)136 + 0x10, &kind, sizeof kind)) break;
            if (kind == TASK_KIND) return t;
        }
    }
    return 0;
}

static uintptr_t heap_of(uintptr_t block) { return pointer(block + 0x1470); }

// Where a held task is, or 0.
static uintptr_t task_of(uintptr_t heap, uint32_t handle) {
    const uintptr_t slots = pointer(heap + 0x1610);
    const uint32_t stride = number(heap + 0x161C);
    if (!slots || !handle || stride < 8 || stride > 0x1000) return 0;
    return pointer(slots + ((handle >> 4) & 0xFFFFFFu) * (uintptr_t)stride) & 0x00FFFFFFFFFFFFFFu;
}

static bool ask(uint64_t hash, const uint64_t *args, size_t count, uint64_t *result, size_t room) {
    if (host->natives.invoke(hash, args, count, result, room)) return true;
    say(PENGVIN_LOG_WARN, "guns: the game's function %016llx did not answer: no more are given", (unsigned long long)hash);
    g.wanted = false;
    return false;
}
static bool carries(const uint64_t ped[2], uint32_t gun) {
    const uint64_t args[] = {ped[0], ped[1], gun};
    uint64_t is[1] = {0};
    return ask(CARRIES, args, 3, is, 1) && (is[0] & 1);
}
static bool player(uint64_t ped[2]) { return ask(PLAYER_PED_ID, NULL, 0, ped, 2) && (ped[0] | ped[1]); }

static bool of_the_game(uint32_t at, uintptr_t first, uintptr_t second) { // win64
    const uint64_t args[] = {first, second};
    uint64_t rax = 0;
    uint32_t signal = 0;
    return host->memory.call_win64(host->title_base + at, args, 2, &rax, &signal) && !signal;
}

static int kind_of(uint32_t gun) { // 0 short, 1 long, 2 neither, or the game does not say
    const uint64_t name[] = {gun};
    uint64_t is[1] = {0};
    if (host->natives.invoke(IS_SHORT, name, 1, is, 1) && (is[0] & 1)) return 0;
    is[0] = 0;
    return host->natives.invoke(IS_LONG, name, 1, is, 1) && (is[0] & 1) ? 1 : 2;
}

static uint32_t in_hand(const uint64_t ped[2]) {
    cells found = {0};
    const uint64_t args[] = {ped[0], ped[1], (uintptr_t)&found, 0, 0};
    uint64_t is[1] = {0};
    return ask(IN_HAND, args, 5, is, 1) && (is[0] & 1) ? (uint32_t)found.is[0] : 0;
}
static void to_hand(const uint64_t ped[2], uint32_t gun) {
    const uint64_t args[] = {ped[0], ped[1], gun, 1, 0, 0, 0, 0};
    uint64_t is[1] = {0};
    ask(TO_HAND, args, 8, is, 1);
}

static int left(void) { // so many are in no loadout yet
    int n = 0;
    for (int i = 0; i < g.guns; i++) n += g.in[i] == NOT_YET;
    return n;
}

static void done(const uint64_t ped[2]) {
    const bool fresh = g.to == g.loadouts;
    int on_them = 0, first = -1;
    for (int i = 0; i < g.guns && g.wanted; i++) if (carries(ped, g.gun[i])) on_them++, first = first < 0 && g.in[i] == g.to ? i : first;
    if (!g.wanted) return;
    if (fresh && !g.came && !left()) { // the rest were not to be had: round to the first
        g.to = 0, g.taking = -1, memset(g.tried, 0, sizeof g.tried);
        return;
    }
    g.wanted = false;
    if (fresh && !g.came) {
        say(PENGVIN_LOG_WARN, "guns: nothing new came, with %d of the list on the player", on_them), toast("No new guns came. Try again on foot", 6000);
        return;
    }
    if (fresh) g.loadouts++;
    g.here = g.to;
    if (first >= 0 && !in_hand(ped)) to_hand(ped, g.gun[first]);
    char line[120];
    const int seen = g.guns - left();
    if (left()) snprintf(line, sizeof line, "Loadout %d: %d guns. %d of %d seen so far", g.here + 1, on_them, seen, g.guns);
    else snprintf(line, sizeof line, "Loadout %d of %d: %d guns", g.here + 1, g.loadouts, on_them);
    say(PENGVIN_LOG_INFO, "guns: loadout %d of %d so far: %d came, %d on the player; %d of %d have had their turn", g.here + 1, g.loadouts, g.came, on_them, seen, g.guns);
    toast(line, 6000);
}

static void lose(const char *why) { // the task and what holds it stay as they are for ever
    say(PENGVIN_LOG_WARN, "guns: %08x: %s; its task is left alone", g.gun[g.at], why);
    g.runs = false, g.lost++, g.next = g.now + PAUSE;
    if (g.lost >= LOST_MOST) {
        say(PENGVIN_LOG_WARN, "guns: %d did not end: no more are given until the game starts again", g.lost);
        toast("The game does not hand over guns now", 6000);
        g.wanted = g.ready = false;
    }
}

// Once the task has ended. True when there is nothing to wait for.
static bool ended(uintptr_t block, uintptr_t thread) {
    if (thread != g.thread) return g.now - g.since > PATIENCE ? lose("its script runs no more"), true : false;
    if (heap_of(block) != g.heap) return lose("the game's scripts were begun anew"), true;
    holder *h = &g.held[g.lost];
    const uintptr_t task = task_of(g.heap, (uint32_t)h->is[0]);
    uint8_t state = 0;
    uint64_t error = 0;
    if (!task || !look(task + 0x12, &state, 1) || (state < 5)) return g.now - g.since > PATIENCE ? lose("it does not come"), true : false;
    look(task + 0x20, &error, sizeof error);
    if (!of_the_game(LET_GO, (uintptr_t)h, 0)) return lose("its task could not be let go of"), true;
    memset(h, 0, sizeof *h);
    uint64_t ped[2] = {0};
    const bool here = player(ped) && carries(ped, g.gun[g.at]);
    say(PENGVIN_LOG_INFO, "guns: %08x %s (state %u, error %llx, %.1f s)", g.gun[g.at], here ? "came" : "stayed away", state, (unsigned long long)error, g.now - g.since);
    g.runs = false, g.next = g.now + PAUSE;
    if (here) { g.came++, g.in[g.at] = g.to; return true; }
    const int kind = g.kind[g.at];
    bool others = false, alike = false;
    for (int i = 0; i < g.guns && g.wanted; i++) if (carries(ped, g.gun[i])) others = true, alike |= g.kind[i] == kind || kind == 2;
    if (!g.wanted) return true;
    g.away[g.at] = true;
    if (alike) g.full[kind] = true;
    else if (g.to == g.loadouts && (++g.alone[g.at] > 1 || !others)) g.in[g.at] = NEVER, say(PENGVIN_LOG_INFO, "guns: %08x is not to be had", g.gun[g.at]);
    return true;
}

// Takes away what is not of the loadout to come. True once nothing of it is left.
static bool taken(const uint64_t ped[2]) {
    if (g.taking < 0) {
        for (int i = 0; i < g.guns && g.wanted; i++)
            if (!g.tried[i] && g.in[i] != g.to && carries(ped, g.gun[i])) { g.taking = i, g.taking_for = 0, g.tried[i] = true; break; }
        if (g.taking < 0) return g.wanted;
        to_hand(ped, g.gun[g.taking]);
        return false;
    }
    const uint32_t gun = g.gun[g.taking];
    if (!carries(ped, gun)) { say(PENGVIN_LOG_INFO, "guns: %08x is taken away", gun), g.taking = -1; return false; }
    if (g.taking_for > TAKING) { say(PENGVIN_LOG_WARN, "guns: %08x could not be taken away", gun), g.taking = -1; return false; }
    cells id = {0};
    const uint64_t which[] = {ped[0], ped[1], (uintptr_t)&id};
    uint64_t is[1] = {0};
    if ((in_hand(ped) != gun) || !ask(ITS_ID, which, 3, is, 1) || !(is[0] & 1) || !(id.is[0] | id.is[1])) return false;
    const uint64_t args[] = {ped[0], ped[1], (uintptr_t)&id, 0};
    ask(TAKE, args, 4, is, 1);
    return false;
}

// The next to be asked for, or -1.
static int next_gun(void) {
    if (g.to < g.loadouts) {
        for (int i = 0; i < g.guns; i++) if (g.in[i] == g.to && !g.tried[i]) return i;
        return -1;
    }
    for (int turn = 0; turn < 3; turn++) // first those that found no room before, and of these first what may share its room with any other
        for (int i = 0; i < g.guns; i++)
            if (g.in[i] == NOT_YET && !g.tried[i] && !g.full[g.kind[i]] && (turn == 2 || (g.away[i] && (turn || g.kind[i] == 2)))) return i;
    return -1;
}

// Asks for the next one. True when there is nothing more to do in this frame.
static bool begin(uintptr_t block, uintptr_t thread) {
    uint64_t ped[2] = {0};
    if (!player(ped)) return true;
    if (!g.begun) { // the first loadout is what the player has
        for (int i = 0; i < g.guns; i++) {
            const uint64_t name[] = {g.gun[i]};
            uint64_t is[1] = {0};
            if (!ask(VALID, name, 1, is, 1)) return true;
            g.kind[i] = kind_of(g.gun[i]);
            g.in[i] = !(is[0] & 1) ? NEVER : carries(ped, g.gun[i]) ? 0 : NOT_YET;
            if (g.in[i] == NEVER) say(PENGVIN_LOG_INFO, "guns: the game does not know %08x", g.gun[i]);
        }
        if (!g.wanted) return true;
        g.begun = true, g.loadouts = 1, g.here = 0;
    }
    if (g.step) { // where to, now that it is known what there is
        g.to = g.here + g.step, g.step = 0;
        if (g.to < 0) g.to = g.loadouts - 1;
        if (g.to >= g.loadouts && !left()) g.to = 0;
    }
    if (!g.gone) {
        if (!taken(ped)) return true;
        g.gone = true, g.next = g.now + PAUSE, memset(g.tried, 0, sizeof g.tried);
        return true;
    }
    int at;
    while ((at = next_gun()) >= 0 && carries(ped, g.gun[at]) && g.wanted) g.tried[at] = true;
    if (!g.wanted) return true;
    if (at < 0) return done(ped), true;
    const uintptr_t heap = heap_of(block);
    const uint32_t kind = heap ? token(thread) : 0;
    if (!kind) return false; // another script may have it
    g.at = at, g.tried[at] = true;
    const uint64_t args[] = {ped[0], ped[1], 0, 0, g.gun[g.at], ONE_OF_IT, NO_REASON, 0, 0, kind};
    uint64_t task[2] = {0};
    if (!ask(GIVE, args, 10, task, 1)) return true;
    uint64_t there;
    holder *h = &g.held[g.lost];
    memset(h, 0, sizeof *h);
    if (!look((uintptr_t)task[0], &there, sizeof there) || !of_the_game(HOLD, (uintptr_t)h, (uintptr_t)task[0]) || !(uint32_t)h->is[0])
        return lose("the game began no task for it"), true;
    g.runs = true, g.thread = thread, g.heap = heap, g.since = g.now;
    return true;
}

// PengVIn's call for each script in a frame, until every mod has said no. The game's functions may be called here.
static bool on_script(uintptr_t user, uintptr_t thread, uint32_t frame) {
    (void)user, (void)frame;
    if (!g.wanted && !g.runs && !g.begun) return false;
    uint8_t loads = 0, ready = 0, runs = 0;
    if (host->memory.read(host->title_base + LOADS_A_SAVE, &loads, 1) && loads == 1) {
        if (g.runs) lose("a save is loaded");
        if (g.wanted) say(PENGVIN_LOG_INFO, "guns: a save is loaded: no more are given"), g.wanted = false;
        g.begun = false, memset(g.away, 0, sizeof g.away), memset(g.alone, 0, sizeof g.alone); // and somebody else's guns are the first loadout
        return false;
    }
    if ((!g.wanted && !g.runs) || (!g.runs && g.now < g.next)) return false;
    const uintptr_t block = host->memory.title_tls_block();
    if (!block || !look(block + 0xF48, &ready, 1) || ready != 1 || pointer(block + 0x1478) != thread || !look(thread + 0x10, &runs, 1) || runs != 1) return true;
    if (g.runs) return !ended(block, thread);
    if ((!game_on_foot() || game_has_player() || weapon_carries(0) || weapon_carries(1))) return false; // later
    if (begin(block, thread)) return g.no_program = false, false;
    if (!g.no_program && g.now - g.next > 5) g.no_program = true, say(PENGVIN_LOG_INFO, "guns: none of the scripts that run now can ask for one; waiting");
    return true;
}

void guns_tick(double dt) {
    if (!(dt > 0 && dt < 1)) return;
    g.now += dt;
    uint8_t paused = 0; // with a menu open the game may leave the gun in the hand as it is
    if (g.wanted && g.taking >= 0 && host->memory.read(host->title_base + PAUSED, &paused, 1) && !paused) g.taking_for += dt;
}

static void pressed(uintptr_t way, pengvin_config_id_t id) {
    (void)id;
    if (!g.ready) { toast("The game does not hand over guns now", 6000); return; }
    if (g.wanted || g.runs) { toast("Still changing the guns. Close the menu if it takes long", 4000); return; }
    g.wanted = true, g.step = way ? -1 : 1, g.gone = false, g.taking = -1, g.came = 0, g.next = g.now;
    memset(g.tried, 0, sizeof g.tried), memset(g.full, 0, sizeof g.full);
    say(PENGVIN_LOG_INFO, "guns: the player wants the %s loadout", way ? "last" : "next"), toast("Changing your guns", 3000);
}

void guns_start(void) {
    char path[1024], line[256];
    snprintf(path, sizeof path, "%.*s/guns.txt", (int)host->data_dir.len, (const char *)host->data_dir.data);
    if (access(path, R_OK)) return; // as nearly always: then no file is opened while the module starts
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (g.guns < MOST && fgets(line, sizeof line, f)) {
        char *end;
        const unsigned long is = strtoul(line, &end, 16);
        if (end != line && is && is <= 0xFFFFFFFFu) g.gun[g.guns++] = (uint32_t)is;
    }
    fclose(f);
    if (!g.guns || host->title_timestamp != TITLE_TIMESTAMP || !code_is(HOLD, 16, 0xC305379C6F822B8Cu, NULL) || !code_is(LET_GO, 16, 0x15A4331AA054C760u, NULL)) {
        say(PENGVIN_LOG_WARN, "guns: %s: no button for them", g.guns ? "not the game version this was made for" : "guns.txt names none");
        return;
    }
    if (!host->memory_ext.register_script_observer(host->memory_ext.ctx, on_script, 0)) return;
    const pengvin_config_api_t *c = &host->config;
    g.ready = c->register_button(c->ctx, text("guns_next"), text("Next loadout of guns"),
                                 text("For testing. Takes the guns you carry and gives you the next few, on foot, until you have had them all. The first loadout is "
                                      "the guns you had, without what was fitted to them. The game keeps what you carry when it saves."), pressed, 0) != 0;
    c->register_button(c->ctx, text("guns_last"), text("Previous loadout of guns"), text("Back to the loadout before."), pressed, 1);
    say(PENGVIN_LOG_INFO, "guns: two buttons go through %d", g.guns);
}
