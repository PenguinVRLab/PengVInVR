/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_gltf.c — the loader and contract validator. */
#pragma STDC FP_CONTRACT OFF
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cgltf.h"
#include "hk_gltf.h"
#include "hk_joints.h"

static const char *const k_codes[] = { "OK", "FORMAT", "JOINTS", "BIND", "AXES", "SIDE", "TRIS", "WEIGHTS.COUNT",
                                       "WEIGHTS.SUM", "WEIGHTS.UNWEIGHTED", "MATERIAL", "PROFILE", "NOMEM" };

const char *hk_err_code(hk_err e)
{
    return (int)e >= 0 && (size_t)e < sizeof(k_codes) / sizeof(k_codes[0]) ? k_codes[e] : "?";
}

#if defined(__GNUC__) || defined(__clang__)
static hk_err refuse(char *why, size_t n, hk_err code, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
#endif
static hk_err refuse(char *why, size_t n, hk_err code, const char *fmt, ...)
{
    if (why && n) {
        int k = snprintf(why, n, "%s: ", hk_err_code(code));
        if (k >= 0 && (size_t)k < n) {
            va_list ap;
            va_start(ap, fmt);
            vsnprintf(why + k, n - (size_t)k, fmt, ap);
            va_end(ap);
        }
    }
    return code;
}

/* ---- a top-level-only reader of a JSON object (the scene's extras) ---------------------------- */
typedef struct jr {
    const char *p;
} jr;

static void jr_ws(jr *j)
{
    while (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r') {
        j->p++;
    }
}

/* A JSON string at j->p into dst (n bytes, may be NULL); *over set when it did not fit. 0 when malformed. Escapes
 * other than \uXXXX are decoded; \uXXXX is kept as '?' (no key or value the contract names needs it). */
static int jr_str(jr *j, char *dst, size_t n, int *over)
{
    size_t k = 0;
    if (*j->p != '"') {
        return 0;
    }
    j->p++;
    while (*j->p && *j->p != '"') {
        char c = *j->p++;
        if (c == '\\') {
            const char e = *j->p;
            if (!e) {
                return 0;
            }
            j->p++;
            switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'u': {
                int i;
                for (i = 0; i < 4; i++) {
                    if (!j->p[i]) {
                        return 0;
                    }
                }
                j->p += 4;
                c = '?';
                break;
            }
            default: c = e; break; /* " \ / */
            }
        }
        if (dst && k + 1 < n) {
            dst[k++] = c;
        } else if (over) {
            *over = 1;
        }
    }
    if (*j->p != '"') {
        return 0;
    }
    j->p++;
    if (dst && n) {
        dst[k] = '\0';
    }
    return 1;
}

/* Skip one value: a string, an object or array (nested), or a scalar. 0 when malformed. */
static int jr_skip(jr *j)
{
    jr_ws(j);
    if (*j->p == '"') {
        return jr_str(j, NULL, 0, NULL);
    }
    if (*j->p == '{' || *j->p == '[') {
        int depth = 0;
        do {
            if (*j->p == '"') {
                if (!jr_str(j, NULL, 0, NULL)) {
                    return 0;
                }
                continue;
            }
            if (*j->p == '{' || *j->p == '[') {
                depth++;
            } else if (*j->p == '}' || *j->p == ']') {
                depth--;
            } else if (!*j->p) {
                return 0;
            }
            j->p++;
        } while (depth > 0);
        return 1;
    }
    {
        const char *s = j->p;
        while (*j->p && *j->p != ',' && *j->p != '}' && *j->p != ']' && *j->p != ' ' && *j->p != '\t' &&
               *j->p != '\n' && *j->p != '\r') {
            j->p++;
        }
        return j->p > s;
    }
}

/* The string value of `key` at the top level of the object `json`. 1 = found (copied into val), 0 = absent (or json
 * NULL), -1 = present but not a string (or too long), -2 = malformed. A nested object's keys are never read. */
static int extras_top_string(const char *json, const char *key, char *val, size_t n)
{
    jr j;
    if (!json) {
        return 0;
    }
    j.p = json;
    jr_ws(&j);
    if (*j.p != '{') {
        return -2;
    }
    j.p++;
    for (;;) {
        char k[64];
        int over = 0;
        jr_ws(&j);
        if (*j.p == '}') {
            return 0;
        }
        if (!jr_str(&j, k, sizeof(k), &over)) {
            return -2;
        }
        jr_ws(&j);
        if (*j.p++ != ':') {
            return -2;
        }
        jr_ws(&j);
        if (!over && !strcmp(k, key)) {
            int vover = 0;
            if (*j.p != '"') {
                return -1;
            }
            if (!jr_str(&j, val, n, &vover)) {
                return -2;
            }
            return vover ? -1 : 1;
        }
        if (!jr_skip(&j)) {
            return -2;
        }
        jr_ws(&j);
        if (*j.p == ',') {
            j.p++;
            continue;
        }
        if (*j.p == '}') {
            return 0;
        }
        return -2;
    }
}

/* ---- the JSON chunk's nesting depth ------------------------------------------------------ */

/* 1 when the GLB's first chunk nests objects and arrays deeper than `limit`. cgltf's tokenizer scans back over the
 * open tokens at each closing bracket, so its time grows with the square of the depth (a 390 KB file 40 000 deep took
 * 2 s, 200 000 deep over 30 s); this scan is linear. It reads at most the chunk length the header gives, within
 * `size`; a malformed header is left to cgltf_parse. A closing bracket never takes the depth below 0, so an
 * unbalanced prefix cannot hide depth that follows it. */
static int glb_json_too_deep(const unsigned char *g, size_t size, unsigned limit)
{
    size_t n, i;
    unsigned depth = 0;
    int in_str = 0;
    if (size < 20) {
        return 0;
    }
    n = (size_t)g[12] | ((size_t)g[13] << 8) | ((size_t)g[14] << 16) | ((size_t)g[15] << 24);
    if (n > size - 20) {
        n = size - 20;
    }
    for (i = 0; i < n; i++) {
        const unsigned char c = g[20 + i];
        if (in_str) {
            if (c == '\\') {
                i++;
            } else if (c == '"') {
                in_str = 0;
            }
        } else if (c == '"') {
            in_str = 1;
        } else if (c == '{' || c == '[') {
            if (++depth > limit) {
                return 1;
            }
        } else if ((c == '}' || c == ']') && depth > 0) {
            depth--;
        }
    }
    return 0;
}

/* ---- the loader ------------------------------------------------------------------------------------------- */

/* max |a*b - I| over the 16 entries (column-major 4x4s) */
static float mat_mul_dev_identity(const float a[16], const float b[16])
{
    float dev = 0.0f;
    int c, r, k;
    for (c = 0; c < 4; c++) {
        for (r = 0; r < 4; r++) {
            float s = 0.0f, d;
            for (k = 0; k < 4; k++) {
                s += a[k * 4 + r] * b[c * 4 + k];
            }
            d = fabsf(s - (r == c ? 1.0f : 0.0f));
            dev = d > dev ? d : dev;
        }
    }
    return dev;
}

static const cgltf_attribute *find_attr(const cgltf_primitive *p, cgltf_attribute_type t, int index)
{
    cgltf_size i;
    for (i = 0; i < p->attributes_count; i++) {
        if (p->attributes[i].type == t && p->attributes[i].index == index) {
            return &p->attributes[i];
        }
    }
    return NULL;
}

static int check_float_attr(const cgltf_attribute *a, cgltf_type type, cgltf_size count)
{
    return a && a->data && a->data->type == type && a->data->component_type == cgltf_component_type_r_32f &&
           !a->data->is_sparse && a->data->count == count;
}

hk_err hk_gltf_load(const void *glb, size_t size, hk_side want, hk_hand_asset *out, char *why, size_t why_len)
{
    cgltf_options opt;
    cgltf_data *d = NULL;
    cgltf_result res;
    hk_err err = HK_OK;
    int side_from_thumb = 0;

    memset(out, 0, sizeof(*out));
    if (why && why_len) {
        why[0] = '\0';
    }
    memset(&opt, 0, sizeof(opt));
    opt.type = cgltf_file_type_glb;

    /* the container */
    if (!glb || size < 12 || memcmp(glb, "glTF", 4) != 0) {
        return refuse(why, why_len, HK_ERR_FORMAT, "not a binary glTF (.glb)");
    }
    {
        int depth_check = 1;
        if (depth_check && glb_json_too_deep((const unsigned char *)glb, size, HK_GLTF_MAX_JSON_DEPTH)) {
            return refuse(why, why_len, HK_ERR_FORMAT, "the JSON nests objects and arrays deeper than %u",
                          HK_GLTF_MAX_JSON_DEPTH);
        }
    }
    res = cgltf_parse(&opt, glb, size, &d);
    if (res != cgltf_result_success) {
        return refuse(why, why_len, HK_ERR_FORMAT, "cgltf_parse failed (%d)", (int)res);
    }
    if (d->file_type != cgltf_file_type_glb || !d->asset.version || strcmp(d->asset.version, "2.0") != 0) {
        err = refuse(why, why_len, HK_ERR_FORMAT, "not glTF 2.0 binary");
        goto done;
    }
    if (d->extensions_required_count) {
        err = refuse(why, why_len, HK_ERR_FORMAT, "extensionsRequired: %s", d->extensions_required[0]);
        goto done;
    }
    if (d->buffers_count != 1 || d->buffers[0].uri || !d->bin) {
        err = refuse(why, why_len, HK_ERR_FORMAT, "%u buffers; exactly one, embedded, is allowed",
                     (unsigned)d->buffers_count);
        goto done;
    }
    if (d->images_count || d->textures_count) {
        err = refuse(why, why_len, HK_ERR_MATERIAL, "%u images, %u textures: none allowed (glove profile)",
                     (unsigned)d->images_count, (unsigned)d->textures_count);
        goto done;
    }
    res = cgltf_load_buffers(&opt, d, NULL);
    if (res != cgltf_result_success) {
        err = refuse(why, why_len, HK_ERR_FORMAT, "embedded buffer unreadable (%d)", (int)res);
        goto done;
    }
    res = cgltf_validate(d);
    if (res != cgltf_result_success) {
        err = refuse(why, why_len, HK_ERR_FORMAT, "cgltf_validate failed (%d)", (int)res);
        goto done;
    }
    /* a bufferView's byteStride is 0 (packed) or at least the element of each accessor on it; a shorter
     * stride makes elements overlap, and cgltf_validate does not check it */
    {
        cgltf_size q;
        int stride_check = 1;
        for (q = 0; stride_check && q < d->accessors_count; q++) {
            const cgltf_accessor *a = &d->accessors[q];
            const cgltf_size el = cgltf_calc_size(a->type, a->component_type);
            if (a->buffer_view && a->buffer_view->stride && a->buffer_view->stride < el) {
                err = refuse(why, why_len, HK_ERR_FORMAT, "accessor %u: byteStride %u is less than its %u-byte "
                             "element", (unsigned)q, (unsigned)a->buffer_view->stride, (unsigned)el);
                goto done;
            }
        }
    }

    /* the default scene's extras (else scenes[0]'s), top-level keys only */
    {
        const cgltf_scene *sc = d->scene ? d->scene : (d->scenes_count ? &d->scenes[0] : NULL);
        const char *ex = sc ? sc->extras.data : NULL;
        char val[32];
        int r = extras_top_string(ex, "profile", val, sizeof(val));
        if (r == -2) {
            err = refuse(why, why_len, HK_ERR_FORMAT, "the scene's extras are not a JSON object");
            goto done;
        }
        if (r == -1 || (r == 1 && strcmp(val, "glove") != 0)) {
            err = refuse(why, why_len, HK_ERR_PROFILE, "profile \"%s\": this library loads the glove profile only",
                         r == 1 ? val : "(not a string)");
            goto done;
        }
        r = extras_top_string(ex, "xr_hand", val, sizeof(val));
        if (!side_from_thumb) {
            const char *w = want == HK_LEFT ? "left" : "right";
            if (r != 1 || strcmp(val, w) != 0) {
                err = refuse(why, why_len, HK_ERR_SIDE, "the scene's extras do not say \"xr_hand\": \"%s\" at the top "
                             "level", w);
                goto done;
            }
        }
    }

    /* the skin, exactly the 26 joints, mapped by name */
    if (d->skins_count != 1) {
        err = refuse(why, why_len, HK_ERR_JOINTS, "%u skins; exactly one is allowed", (unsigned)d->skins_count);
        goto done;
    }
    {
        const cgltf_skin *skin = &d->skins[0];
        const cgltf_accessor *ibm;
        const cgltf_node *mnode = NULL;
        const cgltf_mesh *mesh;
        const cgltf_primitive *prim;
        const cgltf_attribute *ap, *an, *ac, *aj, *aw;
        int map[HK_JOINTS];   /* skin joint k -> joint value */
        int named[HK_JOINTS]; /* the same, always by name */
        int seen[HK_JOINTS];
        float rest_pos[HK_JOINTS][3];
        float base[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        cgltf_size nv, ni, v, i;
        int k;

        if (skin->joints_count != HK_JOINTS) {
            err = refuse(why, why_len, HK_ERR_JOINTS, "%u skin joints; the contract has %d",
                         (unsigned)skin->joints_count, HK_JOINTS);
            goto done;
        }
        memset(seen, 0, sizeof(seen));
        for (k = 0; k < HK_JOINTS; k++) {
            const int j = hk_joint_by_name(skin->joints[k]->name);
            if (j < 0 || seen[j]) {
                err = refuse(why, why_len, HK_ERR_JOINTS, "skin joint %d is \"%s\": %s", k,
                             skin->joints[k]->name ? skin->joints[k]->name : "(null)",
                             j < 0 ? "not an XrHandJointEXT name" : "named twice");
                goto done;
            }
            seen[j] = 1;
            named[k] = j;
            map[k] = j;
        }
        ibm = skin->inverse_bind_matrices;
        if (!ibm || ibm->type != cgltf_type_mat4 || ibm->component_type != cgltf_component_type_r_32f ||
            ibm->count != HK_JOINTS) {
            err = refuse(why, why_len, HK_ERR_BIND, "inverse bind matrices missing or not 26 float MAT4");
            goto done;
        }
        for (k = 0; k < HK_JOINTS; k++) {
            float m[16], rest[16], dev;
            int check_bind = 1;
            cgltf_accessor_read_float(ibm, (cgltf_size)k, m, 16);
            memcpy(out->ibm[map[k]], m, sizeof(m));
            cgltf_node_transform_world(skin->joints[k], rest);
            memcpy(out->rest[map[k]], rest, sizeof(rest));
            memcpy(rest_pos[named[k]], &rest[12], sizeof(rest_pos[0]));
            {
                /* a NaN or an infinity passes the deviation test below (a NaN compares false, and the
                 * running max drops it), so every entry of the IBM and of the rest transform must be finite */
                int q, finite = 1;
                for (q = 0; q < 16; q++) {
                    finite = finite && isfinite(m[q]) && isfinite(rest[q]);
                }
                if (!finite) {
                    err = refuse(why, why_len, HK_ERR_BIND, "%s: its IBM or its rest transform has a NaN or an "
                                 "infinite entry", skin->joints[k]->name);
                    goto done;
                }
            }
            dev = mat_mul_dev_identity(m, rest);
            if (check_bind && dev > 1e-4f) {
                err = refuse(why, why_len, HK_ERR_BIND, "%s: IBM x rest transform differs from the identity by %.2g",
                             skin->joints[k]->name, (double)dev);
                goto done;
            }
            if (named[k] == HK_WRIST) {
                float off = 0.0f, rot = 0.0f;
                int c, r;
                for (c = 0; c < 3; c++) {
                    off = fmaxf(off, fabsf(rest[12 + c]));
                    for (r = 0; r < 3; r++) {
                        rot = fmaxf(rot, fabsf(rest[c * 4 + r] - (r == c ? 1.0f : 0.0f)));
                    }
                }
                if (off > 1e-3f || rot > 0.035f) { /* 1 mm; about 2 degrees */
                    err = refuse(why, why_len, HK_ERR_AXES, "the wrist's rest transform is not the identity at the "
                                 "origin (%.2g m, %.2g)", (double)off, (double)rot);
                    goto done;
                }
            }
        }
        if (side_from_thumb) {
            /* Fallback: the right hand's thumb is on -X of its little finger */
            const hk_side guess = rest_pos[HK_THUMB_TIP][0] < rest_pos[HK_LITTLE_TIP][0] ? HK_RIGHT : HK_LEFT;
            if (guess != want) {
                err = refuse(why, why_len, HK_ERR_SIDE, "the thumb's side is not the wanted hand");
                goto done;
            }
        }
        {
            const float *a = rest_pos[HK_WRIST];
            const float *b = rest_pos[HK_MIDDLE_TIP];
            out->wrist_to_middle_tip_m =
                sqrtf((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
        }

        /* one skinned mesh node, one triangle primitive */
        for (i = 0; i < d->nodes_count; i++) {
            if (d->nodes[i].mesh) {
                if (mnode) {
                    err = refuse(why, why_len, HK_ERR_FORMAT, "more than one mesh node");
                    goto done;
                }
                mnode = &d->nodes[i];
            }
        }
        if (d->meshes_count != 1 || !mnode || mnode->skin != skin) {
            err = refuse(why, why_len, HK_ERR_FORMAT, "%u meshes; exactly one, skinned by the hand's skin, is allowed",
                         (unsigned)d->meshes_count);
            goto done;
        }
        mesh = &d->meshes[0];
        if (mesh->primitives_count != 1 || mesh->primitives[0].type != cgltf_primitive_type_triangles ||
            !mesh->primitives[0].indices || mesh->primitives[0].targets_count) {
            err = refuse(why, why_len, HK_ERR_TRIS, "the mesh must be one indexed TRIANGLES primitive with no morph "
                         "targets");
            goto done;
        }
        prim = &mesh->primitives[0];
        ap = find_attr(prim, cgltf_attribute_type_position, 0);
        if (!ap || !ap->data) {
            err = refuse(why, why_len, HK_ERR_FORMAT, "no POSITION");
            goto done;
        }
        nv = ap->data->count;
        ni = prim->indices->count;
        if (nv == 0 || nv > HK_GLTF_MAX_VERTS || ni % 3 || ni / 3 == 0 || ni / 3 > HK_GLTF_MAX_TRIS) {
            err = refuse(why, why_len, HK_ERR_TRIS, "%u vertices, %u indices: the budget is %u vertices and 1..%u "
                         "triangles", (unsigned)nv, (unsigned)ni, HK_GLTF_MAX_VERTS, HK_GLTF_MAX_TRIS);
            goto done;
        }
        an = find_attr(prim, cgltf_attribute_type_normal, 0);
        ac = find_attr(prim, cgltf_attribute_type_color, 0);
        aj = find_attr(prim, cgltf_attribute_type_joints, 0);
        aw = find_attr(prim, cgltf_attribute_type_weights, 0);
        if (!check_float_attr(ap, cgltf_type_vec3, nv) || !check_float_attr(an, cgltf_type_vec3, nv)) {
            err = refuse(why, why_len, HK_ERR_FORMAT, "POSITION and NORMAL must be float VEC3, one per vertex");
            goto done;
        }
        if (!aj || !aw || !aj->data || !aw->data || aj->data->type != cgltf_type_vec4 ||
            aw->data->type != cgltf_type_vec4 || aj->data->count != nv || aw->data->count != nv) {
            err = refuse(why, why_len, HK_ERR_WEIGHTS_COUNT, "JOINTS_0 and WEIGHTS_0 must be VEC4, one per vertex");
            goto done;
        }
        if (find_attr(prim, cgltf_attribute_type_joints, 1) || find_attr(prim, cgltf_attribute_type_weights, 1)) {
            err = refuse(why, why_len, HK_ERR_WEIGHTS_COUNT, "JOINTS_1/WEIGHTS_1: at most 4 influences");
            goto done;
        }
        if (ac && (!ac->data || ac->data->count != nv ||
                   (ac->data->type != cgltf_type_vec3 && ac->data->type != cgltf_type_vec4))) {
            err = refuse(why, why_len, HK_ERR_MATERIAL, "COLOR_0 must be VEC3/VEC4, one per vertex");
            goto done;
        }
        if (d->materials_count > 1) {
            err = refuse(why, why_len, HK_ERR_MATERIAL, "%u materials; at most one", (unsigned)d->materials_count);
            goto done;
        }
        if (prim->material) {
            if (!prim->material->has_pbr_metallic_roughness) {
                err = refuse(why, why_len, HK_ERR_MATERIAL, "the material is not pbrMetallicRoughness");
                goto done;
            }
            memcpy(base, prim->material->pbr_metallic_roughness.base_color_factor, sizeof(base));
            out->double_sided = prim->material->double_sided ? 1 : 0;
        }
        memcpy(out->base_color, base, sizeof(base));

        out->nv = (uint32_t)nv;
        out->ni = (uint32_t)ni;
        out->pos = (float *)malloc(nv * 3 * sizeof(float));
        out->nrm = (float *)malloc(nv * 3 * sizeof(float));
        out->col = (float *)malloc(nv * 3 * sizeof(float));
        out->jnt = (uint8_t *)malloc(nv * 4);
        out->wgt = (float *)malloc(nv * 4 * sizeof(float));
        out->idx = (uint32_t *)malloc(ni * sizeof(uint32_t));
        if (!out->pos || !out->nrm || !out->col || !out->jnt || !out->wgt || !out->idx) {
            err = refuse(why, why_len, HK_ERR_NOMEM, "out of memory");
            goto done;
        }
        for (v = 0; v < nv; v++) {
            float c[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
            cgltf_uint jk[4];
            float w[4], sum = 0.0f;
            int negative = 0, nonfinite = 0, bad_sum, lax_weights = 0, lax_joints = 0, q;
            cgltf_accessor_read_float(ap->data, v, &out->pos[v * 3], 3);
            cgltf_accessor_read_float(an->data, v, &out->nrm[v * 3], 3);
            if (ac) {
                cgltf_accessor_read_float(ac->data, v, c, ac->data->type == cgltf_type_vec4 ? 4 : 3);
            }
            for (q = 0; q < 3; q++) {
                out->col[v * 3 + q] = c[q] * base[q];
            }
            if (!cgltf_accessor_read_uint(aj->data, v, jk, 4) || !cgltf_accessor_read_float(aw->data, v, w, 4)) {
                err = refuse(why, why_len, HK_ERR_WEIGHTS_COUNT, "vertex %u: unreadable joints or weights",
                             (unsigned)v);
                goto done;
            }
            for (q = 0; q < 4; q++) {
                /* every joint index is checked, whatever its weight */
                if (jk[q] >= HK_JOINTS && !(lax_joints && w[q] == 0.0f)) {
                    err = refuse(why, why_len, HK_ERR_WEIGHTS_COUNT, "vertex %u: influence %d (joint %u, weight %g) "
                                 "is not a skin joint", (unsigned)v, q, (unsigned)jk[q], (double)w[q]);
                    goto done;
                }
                if (w[q] < 0.0f) {
                    negative = 1;
                }
                if (!isfinite(w[q])) {
                    nonfinite = 1;
                }
                sum += w[q];
                if (jk[q] >= HK_JOINTS) {
                    jk[q] = 0;
                }
                out->jnt[v * 4 + q] = (uint8_t)(w[q] > 0.0f ? map[jk[q]] : 0);
                out->wgt[v * 4 + q] = w[q] > 0.0f ? w[q] : 0.0f;
                if (w[q] > 0.0f) {
                    out->weighted_mask |= 1u << map[jk[q]];
                }
            }
            /* never renormalised. A NaN or infinite weight is a miss, and the sum test is written so that a
             * NaN sum fails it */
            bad_sum = !(fabsf(sum - 1.0f) <= 1e-3f);
            if (!lax_weights && (negative || nonfinite || bad_sum)) {
                err = refuse(why, why_len,
                             (sum == 0.0f && !negative && !nonfinite) ? HK_ERR_WEIGHTS_UNWEIGHTED : HK_ERR_WEIGHTS_SUM,
                             "vertex %u: weights sum to %g%s", (unsigned)v, (double)sum,
                             negative ? " with a negative weight" : nonfinite ? " with a non-finite weight" : "");
                goto done;
            }
        }
        /* (cgltf_validate refuses an index past the vertex count first, as FORMAT) */
        for (i = 0; i < ni; i++) {
            const cgltf_size x = cgltf_accessor_read_index(prim->indices, i);
            if (x >= nv) {
                err = refuse(why, why_len, HK_ERR_TRIS, "index %u is %u, past %u vertices", (unsigned)i, (unsigned)x,
                             (unsigned)nv);
                goto done;
            }
            out->idx[i] = (uint32_t)x;
        }
        out->side = want;
    }

done:
    cgltf_free(d);
    if (err != HK_OK) {
        hk_gltf_free(out);
    }
    return err;
}

void hk_gltf_free(hk_hand_asset *a)
{
    free(a->pos);
    free(a->nrm);
    free(a->col);
    free(a->jnt);
    free(a->wgt);
    free(a->idx);
    memset(a, 0, sizeof(*a));
}
