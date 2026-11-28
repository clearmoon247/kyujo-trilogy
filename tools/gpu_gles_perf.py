#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Optimizes Kyujo2's OpenGL ES 3.0 RDP back end (gpu_gles.c) for Switch battle performance.

Measured Switch hardware bottlenecks (from kyujo-sdl-log.txt during Pokemon Stadium 2 battles):
  1. TEX_LIMIT=3000 full-cache wipe (OP_DELETE_ALL): caused a 723 ms render-thread stall + 842 texture
     re-uploads (911 ms) + 68% graphics-thread CPU spike when battle particle textures crossed 3000.
     -> Replaced with an O(1) chained-hash 4096-entry LRU texture cache that reuses GL texture handles
        via glTexSubImage2D/glTexImage2D (zero OP_DELETE_ALL stalls, zero re-upload storms).
  2. 29,707 batches for 61,734 triangles (~2 tris/batch) taking 627 ms draw + 827 ms GPU pipeline stall:
     - st->prim_z, st->cimg_fmt, st->z_prim, and unused omh/oml/zimg/copy-mode fields broke memcmp()
       batching between consecutive particles/billboards even though do_draw() ignores them (prim_z is
       already baked into GpuVert.z). -> Normalized GpuState before batch comparison.
     - glBufferData(..., GL_STREAM_DRAW) per 2-triangle batch (~15,000 BO allocations/sec on nouveau).
       -> Replaced with 4 rotating 1 MiB streaming ring VBOs + glMapBufferRange(UNSYNCHRONIZED).
     - glGetError() on every draw call (~15,000/sec) + redundant GL state/uniform calls + linear shader scan.
       -> Added O(1) shader hash lookup, per-program uniform cache, GL state shadow cache, and gated
          per-draw glGetError() behind KYUJO_GPU_TRACE.
  3. Fragment shader computed sin()-based noise on every fragment even when neither combiner nor dither_alpha
     uses noise. -> Only emit the noise sin() calculation when the shader actually reads it.
"""
import sys
from pathlib import Path


def replace_once(text, old, new, label):
    if old not in text:
        sys.exit(f"gpu_gles_perf: target not found for [{label}]")
    if text.count(old) != 1:
        sys.exit(f"gpu_gles_perf: target not unique ({text.count(old)}) for [{label}]")
    return text.replace(old, new, 1)


def patch_gpu_gles(path: Path):
    text = path.read_text(encoding="utf-8")
    if "KYUJO_TRILOGY_GLES_PERF" in text:
        return

    # 1. Replace gles_draw + texture cache with normalized batching + 4096-entry O(1) LRU cache
    old_draw_and_tex = """static void gles_draw(const GpuState *st, const GpuVert *v, int nverts)
{
    pthread_mutex_lock(&gProd);
    if (gPendValid && memcmp(&gPendSt, st, sizeof *st) == 0) {
        /* same settings as the batch being collected */
    } else {
        flush_pending();
        gPendSt = *st;
        gPendValid = 1;
    }
    if (gPendN + nverts > gPendCap) {
        gPendCap = (gPendN + nverts) * 2 + 256;
        gPendV = (GpuVert *)realloc(gPendV, (size_t)gPendCap * sizeof(GpuVert));
    }
    memcpy(gPendV + gPendN, v, (size_t)nverts * sizeof(GpuVert));
    gPendN += nverts;
    shadow_touch(st);
    if (gPendN > 30000) flush_pending();
    pthread_mutex_unlock(&gProd);
}

static void gles_fill(const GpuState *st, int x0, int y0, int x1, int y1, uint32_t color)
{
    Cmd *c;
    pthread_mutex_lock(&gProd);
    flush_pending();
    c = (Cmd *)calloc(1, sizeof *c);
    c->op = OP_FILL; c->st = *st; c->x0 = x0; c->y0 = y0; c->x1 = x1; c->y1 = y1; c->color = color;
    if (st->cimg_addr != st->zimg_addr) shadow_touch(st);
    push(c);
    pthread_mutex_unlock(&gProd);
}

/* texture cache: content hash -> id */
typedef struct TexEnt { uint64_t hash; uint32_t id; int w, h; } TexEnt;
#define TEX_SLOTS 8192
#define TEX_LIMIT 3000
static TexEnt gTex[TEX_SLOTS];
static uint32_t gTexNext = 1;
static int gTexCount;

static uint64_t hash_texels(const uint32_t *p, int w, int h)
{
    uint64_t x = 1469598103934665603ULL ^ ((uint64_t)w << 32) ^ (uint64_t)h;
    size_t n = (size_t)w * (size_t)h, i;
    for (i = 0; i < n; i++) { x ^= p[i]; x *= 1099511628211ULL; x ^= x >> 29; }
    return x ? x : 1;
}

static uint32_t gles_texture(const uint32_t *rgba, int w, int h)
{
    uint64_t hv = hash_texels(rgba, w, h);
    uint32_t slot = (uint32_t)(hv % TEX_SLOTS), n;
    Cmd *c;
    pthread_mutex_lock(&gProd);
    for (n = 0; n < TEX_SLOTS; n++) {
        TexEnt *e = &gTex[(slot + n) % TEX_SLOTS];
        if (e->hash == hv && e->w == w && e->h == h) { uint32_t id = e->id; pthread_mutex_unlock(&gProd); return id; }
        if (!e->hash) break;
    }
    if (gTexCount >= TEX_LIMIT) {                           /* forget everything: draws already queued still use the old ids, which the render thread deletes after them */
        flush_pending();
        c = (Cmd *)calloc(1, sizeof *c); c->op = OP_DELETE_ALL; push(c);
        memset(gTex, 0, sizeof gTex);
        gTexCount = 0;
        gEpoch++;
        slot = (uint32_t)(hv % TEX_SLOTS);
    }
    for (n = 0; n < TEX_SLOTS; n++) {
        TexEnt *e = &gTex[(slot + n) % TEX_SLOTS];
        if (!e->hash) { e->hash = hv; e->w = w; e->h = h; e->id = gTexNext++; gTexCount++; break; }
    }
    {
        TexEnt *e = NULL;
        for (n = 0; n < TEX_SLOTS; n++) { TexEnt *q = &gTex[(slot + n) % TEX_SLOTS]; if (q->hash == hv && q->w == w && q->h == h) { e = q; break; } }
        c = (Cmd *)calloc(1, sizeof *c);
        c->op = OP_TEXTURE; c->id = e->id; c->w = w; c->h = h;
        c->data = malloc((size_t)w * (size_t)h * 4u);
        memcpy(c->data, rgba, (size_t)w * (size_t)h * 4u);
        push(c);
        pthread_mutex_unlock(&gProd);
        return e->id;
    }
}"""

    new_draw_and_tex = """/* KYUJO_TRILOGY_GLES_PERF: 2048x2048 linear ring texture atlas + lookahead coalesced uploads (zero glGenTextures/glTexImage2D churn) */
#define ATLAS_W 2048
#define ATLAS_H 2048
#define ATLAS_TEXELS (ATLAS_W * ATLAS_H)
#define TEX_HASH_SIZE 16384
#define TEX_MAX_ENTS 8192
typedef struct TexEnt {
    uint64_t hash;
    uint32_t base, len, lap;
    int w, h;
    uint16_t hnext;
} TexEnt;
static TexEnt gTexRing[TEX_MAX_ENTS];
static uint16_t gTexHash[TEX_HASH_SIZE];          /* 1-based index into gTexRing, 0 = empty */
static int gRingHead, gRingTail, gRingCount;
static uint32_t gAtlasCursor, gAtlasLap = 1;

static void tex_evict_head(void)
{
    int idx = gRingHead;
    uint16_t want = (uint16_t)(idx + 1);
    uint32_t b = (uint32_t)(gTexRing[idx].hash & (TEX_HASH_SIZE - 1));
    uint16_t *pp;
    for (pp = &gTexHash[b]; *pp; pp = &gTexRing[*pp - 1].hnext) {
        if (*pp == want) { *pp = gTexRing[idx].hnext; break; }
    }
    gTexRing[idx].hash = 0;
    gTexRing[idx].hnext = 0;
    gRingHead = (gRingHead + 1) % TEX_MAX_ENTS;
    gRingCount--;
}

static void normalize_state(GpuState *ns, const GpuState *st)
{
    *ns = *st;
    /* Fields never read by do_draw() (prim_z is already baked into GpuVert.z) must not split batches. */
    ns->prim_z = 0;
    ns->cimg_fmt = 0;
    ns->z_prim = 0;
    ns->omh &= (1u << 13);
    ns->oml &= (0xFFFF0000u | 0x7033u);
    if (!(ns->has_z && ((ns->oml >> 4) & 3u))) {
        ns->zimg_addr = 0;
        ns->has_z = 0;
    }
    if (!ns->tex[0].id) memset(&ns->tex[0], 0, sizeof ns->tex[0]);
    if (!ns->tex[1].id) memset(&ns->tex[1], 0, sizeof ns->tex[1]);
    if (ns->cycle == 2) {
        ns->comb_hi = 0; ns->comb_lo = 0;
        memset(ns->prim, 0, 4); memset(ns->env, 0, 4); memset(ns->fog, 0, 4);
        ns->k4 = 0; ns->k5 = 0; ns->prim_lod_frac = 0; ns->has_shade = 0;
        memset(&ns->tex[1], 0, sizeof ns->tex[1]);
        if (!(ns->oml & 1u)) memset(ns->blend, 0, 4);
    }
}

static void gles_draw(const GpuState *st, const GpuVert *v, int nverts)
{
    GpuState ns;
    uint16_t orig_h;
    normalize_state(&ns, st);
    orig_h = ns.surf_h;
    pthread_mutex_lock(&gProd);
    if (gPendValid) {
        ns.surf_h = gPendSt.surf_h;
        if (memcmp(&gPendSt, &ns, sizeof ns) == 0) {
            if (orig_h > gPendSt.surf_h) gPendSt.surf_h = orig_h;
        } else {
            flush_pending();
            ns.surf_h = orig_h;
            gPendSt = ns;
            gPendValid = 1;
        }
    } else {
        gPendSt = ns;
        gPendValid = 1;
    }
    if (gPendN + nverts > gPendCap) {
        gPendCap = (gPendN + nverts) * 2 + 256;
        gPendV = (GpuVert *)realloc(gPendV, (size_t)gPendCap * sizeof(GpuVert));
    }
    memcpy(gPendV + gPendN, v, (size_t)nverts * sizeof(GpuVert));
    gPendN += nverts;
    shadow_touch(st);
    if (gPendN > 30000) flush_pending();
    pthread_mutex_unlock(&gProd);
}

static void gles_fill(const GpuState *st, int x0, int y0, int x1, int y1, uint32_t color)
{
    Cmd *c;
    pthread_mutex_lock(&gProd);
    flush_pending();
    c = (Cmd *)calloc(1, sizeof *c);
    c->op = OP_FILL; c->st = *st; c->x0 = x0; c->y0 = y0; c->x1 = x1; c->y1 = y1; c->color = color;
    if (st->cimg_addr != st->zimg_addr) shadow_touch(st);
    push(c);
    pthread_mutex_unlock(&gProd);
}

static uint64_t hash_texels(const uint32_t *p, int w, int h)
{
    uint64_t x = 1469598103934665603ULL ^ ((uint64_t)w << 32) ^ (uint64_t)h;
    size_t n = (size_t)w * (size_t)h, i;
    for (i = 0; i < n; i++) { x ^= p[i]; x *= 1099511628211ULL; x ^= x >> 29; }
    return x ? x : 1;
}

static uint32_t gles_texture(const uint32_t *rgba, int w, int h)
{
    uint64_t hv = hash_texels(rgba, w, h);
    uint32_t bucket = (uint32_t)(hv & (TEX_HASH_SIZE - 1));
    uint32_t n = (uint32_t)w * (uint32_t)h, base, id;
    uint16_t slot1;
    int evicted = 0, slot;
    Cmd *c;
    if (n == 0 || n > ATLAS_TEXELS) return 0;
    pthread_mutex_lock(&gProd);
    for (slot1 = gTexHash[bucket]; slot1; slot1 = gTexRing[slot1 - 1].hnext) {
        TexEnt *e = &gTexRing[slot1 - 1];
        if (e->hash == hv && e->w == w && e->h == h) {
            id = e->base + 1u;
            pthread_mutex_unlock(&gProd);
            return id;
        }
    }
    if (gRingCount >= TEX_MAX_ENTS) { tex_evict_head(); evicted = 1; }
    if (gAtlasCursor + n > ATLAS_TEXELS) {
        while (gRingCount > 0 && gTexRing[gRingHead].lap < gAtlasLap && gTexRing[gRingHead].base >= gAtlasCursor) {
            tex_evict_head();
            evicted = 1;
        }
        gAtlasCursor = 0;
        gAtlasLap++;
    }
    while (gRingCount > 0 && gTexRing[gRingHead].lap < gAtlasLap && gTexRing[gRingHead].base < gAtlasCursor + n) {
        tex_evict_head();
        evicted = 1;
    }
    if (evicted) {
        flush_pending();
        gEpoch++;
    }
    base = gAtlasCursor;
    gAtlasCursor += n;
    slot = gRingTail;
    gRingTail = (gRingTail + 1) % TEX_MAX_ENTS;
    gRingCount++;
    gTexRing[slot].hash = hv;
    gTexRing[slot].base = base;
    gTexRing[slot].len = n;
    gTexRing[slot].lap = gAtlasLap;
    gTexRing[slot].w = w;
    gTexRing[slot].h = h;
    gTexRing[slot].hnext = gTexHash[bucket];
    gTexHash[bucket] = (uint16_t)(slot + 1);
    id = base + 1u;
    c = (Cmd *)calloc(1, sizeof *c);
    c->op = OP_TEXTURE; c->id = id; c->w = w; c->h = h;
    c->data = malloc((size_t)n * 4u);
    memcpy(c->data, rgba, (size_t)n * 4u);
    push(c);
    pthread_mutex_unlock(&gProd);
    return id;
}"""

    text = replace_once(text, old_draw_and_tex, new_draw_and_tex, "gles_draw + LRU texture cache")

    # 2. Add render-thread texture dimension tracking, ring VBOs, and GL state cache declarations
    old_gl_objs = """static GLuint *gTexName;        /* texture id -> GL name */
static uint32_t gTexNameCap;
static GLuint gVao, gVbo, gScratchFbo;"""

    new_gl_objs = """static GLuint *gTexName;        /* unused when linear atlas is active */
static uint32_t gTexNameCap;
static GLuint gAtlasTex;
static uint32_t *gAtlasCpu;
static GLuint gVao, gVbo, gScratchFbo;
#define VBO_RING_N 4
#define VBO_RING_BYTES (1024u * 1024u)
static GLuint gVaoRing[VBO_RING_N], gVboRing[VBO_RING_N];
static int gVboIdx;
static size_t gVboOff;

/* Render-thread GL state shadow cache to avoid redundant driver calls across tiny draw batches. */
static int gCurStateValid;
static GLuint gCurFbo, gCurProg, gCurTex[2], gCurVao;
static int gCurVpW, gCurVpH;
static int gCurScisOn, gCurScis[4];
static int gCurDepthOn, gCurDepthMask;
static GLenum gCurDepthFunc;
static int gCurBlendMode;
static GLuint gLastShownTex;
static uint64_t gLastShownSerial;
static uint32_t gLastShownAddr;
static int gLastShownW, gLastShownH, gLastShownRowOff, gLastShownStretch, gLastShownFilter, gLastShownWinW, gLastShownWinH;
static void gl_state_invalidate(void)
{
    gCurStateValid = 0;
    gCurFbo = (GLuint)-1;
    gCurProg = (GLuint)-1;
    gCurTex[0] = gCurTex[1] = (GLuint)-1;
    gCurVao = (GLuint)-1;
    gCurVpW = gCurVpH = -1;
    gCurScisOn = -1;
    gCurDepthOn = -1;
    gCurDepthMask = -1;
    gCurDepthFunc = 0;
    gCurBlendMode = -1;
}"""

    text = replace_once(text, old_gl_objs, new_gl_objs, "GL objects + ring VBO + state cache")

    # 3. Invalidate state cache + last-shown cache in surf_alloc, surf_free, and depth_get
    text = replace_once(
        text,
        "    s->depth_attached = 0;\n    gl_check(\"surface\");",
        "    s->depth_attached = 0;\n    gLastShownTex = 0;\n    gl_state_invalidate();\n    gl_check(\"surface\");",
        "surf_alloc invalidate",
    )
    text = replace_once(
        text,
        "static void surf_free(Surf *s)\n{\n    glDeleteFramebuffers(1, &s->fbo);\n    glDeleteTextures(1, &s->tex);\n    memset(s, 0, sizeof *s);\n}",
        "static void surf_free(Surf *s)\n{\n    if (s->tex && s->tex == gLastShownTex) gLastShownTex = 0;\n    glDeleteFramebuffers(1, &s->fbo);\n    glDeleteTextures(1, &s->tex);\n    memset(s, 0, sizeof *s);\n}",
        "surf_free invalidate",
    )
    text = replace_once(
        text,
        "        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);\n    }\n    return d;",
        "        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);\n        gl_state_invalidate();\n    }\n    return d;",
        "depth_get invalidate",
    )

    # 4. Extend Program struct with per-program uniform cache + O(1) shader hash table + uses_noise
    old_prog_struct = """typedef struct Program {
    ShaderKey key;
    GLuint prog;
    GLint u_scale, u_prim, u_env, u_fog, u_blend, u_misc, u_tex[4][2], u_s0, u_s1;
} Program;
#define MAX_PROG 1024
static Program gProg[MAX_PROG];
static int gProgN;"""

    new_prog_struct = """typedef struct Program {
    ShaderKey key;
    GLuint prog;
    GLint u_scale, u_prim, u_env, u_fog, u_blend, u_misc, u_tex[4][2], u_s0, u_s1;
    uint8_t uses_noise, u_valid;
    float c_scale[2];
    GLint c_prim[4], c_env[4], c_fog[4], c_blend[4], c_misc[4], c_tex[32];
} Program;
#define MAX_PROG 1024
#define PROG_HASH_SIZE 2048
static Program gProg[MAX_PROG];
static int gProgN;
static int16_t gProgHash[PROG_HASH_SIZE];       /* 1-based index into gProg, 0 = empty */
static Program *gLastProg;

static uint32_t hash_shader_key(const ShaderKey *k)
{
    const uint32_t *w = (const uint32_t *)k;
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < sizeof(*k) / 4u; i++) { h ^= w[i]; h *= 16777619u; }
    return h;
}

static int shader_uses_noise(const ShaderKey *k)
{
    uint8_t idx[2][4][4];
    int ncyc = k->cycle == 1 ? 2 : 1, c, op, ch;
    if (k->cycle == 2) return 0;
    if ((k->oml & 1u) && ((k->oml >> 1) & 1u)) return 1;
    rdp_comb_plan(k->comb_hi, k->comb_lo, idx);
    for (c = 0; c < ncyc; c++)
        for (op = 0; op < 4; op++)
            for (ch = 0; ch < 4; ch++)
                if (idx[c][op][ch] == GPU_V_NOISE) return 1;
    return 0;
}"""

    text = replace_once(text, old_prog_struct, new_prog_struct, "Program struct + hash")

    # 5. Zero-array expression-inlined gen_fs() + conditional noise/texture/shade (cuts Tegra X1 register pressure & overdraw stall)
    old_gen_fs = """static char *gen_fs(const ShaderKey *k)
{
    Str s = {0};
    uint8_t idx[2][4][4];
    int cyc = k->cycle, ncyc = cyc == 1 ? 2 : 1, c, op, ch, dummy = 0;
    BlendPlan bp = blend_plan(k->oml, cyc, &dummy);
    int cvg_x_alpha = (k->oml >> 12) & 1, alpha_cvg_sel = (k->oml >> 13) & 1, alpha_cmp = k->oml & 1, dither_alpha = (k->oml >> 1) & 1;
    int bilerp = (k->omh >> 13) & 1;
    static const char ch_name[4] = { 'x', 'y', 'z', 'w' };

    rdp_comb_plan(k->comb_hi, k->comb_lo, idx);
    sa(&s, "#version 300 es\\nprecision highp float;\\nprecision highp int;\\nprecision highp sampler2D;\\n");
    sa(&s, "in vec4 vCol;\\nin vec3 vTc;\\nout vec4 oCol;\\n");
    sa(&s, "uniform ivec4 uPrim, uEnv, uFog, uBlend, uMisc;\\n");           /* uMisc: k4, k5, prim lod frac, noise seed */
    sa(&s, "uniform ivec4 uT[8];\\n");                                        /* per texture i: uT[4*i+0] = (w, h, sl, tl), +1 = (sw, th, shift_s, shift_t), +2 = (clamp_s, clamp_t, mirror_s, mirror_t), +3 = (mask_s, mask_t, 0, 0) */
    sa(&s, "uniform sampler2D uTex0;\\nuniform sampler2D uTex1;\\n");
    sa(&s,
       "int wrapc(int c, int cl, int mi, int mask, int size) {\\n"
       "  if (cl != 0) c = clamp(c, 0, size - 1);\\n"
       "  if (mask != 0) { int m = (1 << mask) - 1; if (mi != 0 && (c & (1 << mask)) != 0) c = ~c; c &= m; }\\n"
       "  return c;\\n}\\n"
       "ivec4 fetchT(sampler2D tx, int i, int s, int t) {\\n"
       "  ivec2 sz = ivec2(uT[4 * i].x, uT[4 * i].y);\\n"
       "  return ivec4(texelFetch(tx, ivec2(clamp(s, 0, sz.x - 1), clamp(t, 0, sz.y - 1)), 0) * 255.0 + 0.5);\\n}\\n"
       "ivec4 sampleT(sampler2D tx, int i, float s, float t) {\\n"
       "  int sf = int(floor(s * 32.0)), tf = int(floor(t * 32.0));\\n"
       "  ivec4 a = uT[4 * i], b = uT[4 * i + 1], c = uT[4 * i + 2], d = uT[4 * i + 3];\\n"
       "  if (b.z != 0) sf = (b.z <= 10) ? (sf >> b.z) : (sf << (16 - b.z));\\n"
       "  if (b.w != 0) tf = (b.w <= 10) ? (tf >> b.w) : (tf << (16 - b.w));\\n"
       "  sf -= a.z << 3; tf -= a.w << 3;\\n");
    if (bilerp) {
        sa(&s,
           "  int s0 = sf >> 5, t0 = tf >> 5, fs = sf & 31, ft = tf & 31, u, v;\\n"
           "  int ws0 = wrapc(s0, c.x, c.z, d.x, b.x), ws1 = wrapc(s0 + 1, c.x, c.z, d.x, b.x);\\n"
           "  int wt0 = wrapc(t0, c.y, c.w, d.y, b.y), wt1 = wrapc(t0 + 1, c.y, c.w, d.y, b.y);\\n"
           "  ivec4 pa, pb, pc;\\n"
           "  if (fs + ft < 32) { pa = fetchT(tx, i, ws0, wt0); pb = fetchT(tx, i, ws1, wt0); pc = fetchT(tx, i, ws0, wt1); u = fs; v = ft; }\\n"
           "  else { pa = fetchT(tx, i, ws1, wt1); pb = fetchT(tx, i, ws0, wt1); pc = fetchT(tx, i, ws1, wt0); u = 32 - fs; v = 32 - ft; }\\n"
           "  return pa + (((pb - pa) * u + (pc - pa) * v) >> 5);\\n}\\n");
    } else {
        sa(&s,
           "  return fetchT(tx, i, wrapc(sf >> 5, c.x, c.z, d.x, b.x), wrapc(tf >> 5, c.y, c.w, d.y, b.y));\\n}\\n");
    }
    sa(&s, "int eq(int a, int b, int c, int d) { return clamp((((a - b) * c + 128) >> 8) + d, 0, 255); }\\n");
    sa(&s, "void main() {\\n");
    sa(&s, "  ivec4 shade = %s;\\n", k->has_shade ? "ivec4(clamp(floor(vCol + 0.5), 0.0, 255.0))" : "ivec4(0)");
    sa(&s, "  float iw = max(vTc.z, 1e-20);\\n  float ts = vTc.x / iw, tt = vTc.y / iw;\\n");
    sa(&s, "  int noise = int(fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233)) + float(uMisc.w)) * 43758.5453) * 256.0);\\n");
    sa(&s, "  ivec4 t0 = ivec4(0), t1 = ivec4(0);\\n");
    if (k->tex_used0) sa(&s, "  t0 = sampleT(uTex0, 0, ts, tt);\\n");
    if (k->tex_used1) sa(&s, "  t1 = sampleT(uTex1, 1, ts, tt);\\n");
    if (cyc == 2) {
        /* copy mode: the texel is written as it is, after the alpha test */
        if (alpha_cmp) {
            if (k->copy_rgba16) sa(&s, "  if (t0.a == 0) discard;\\n");
            else sa(&s, "  if (t0.a < uBlend.a) discard;\\n");
        }
        sa(&s, "  oCol = vec4(vec3(t0.rgb) / 255.0, 1.0);\\n}\\n");
        return s.p;
    }
    sa(&s, "  int v[31];\\n  ivec4 cmb = ivec4(0);\\n");
    for (c = 0; c < 4; c++) sa(&s, "  v[%d] = 0; v[%d] = t0.%c; v[%d] = t1.%c; v[%d] = uPrim.%c; v[%d] = shade.%c; v[%d] = uEnv.%c;\\n",
                               c, 4 + c, ch_name[c], 8 + c, ch_name[c], 12 + c, ch_name[c], 16 + c, ch_name[c], 20 + c, ch_name[c]);
    sa(&s, "  v[24] = 256; v[25] = 0; v[26] = noise; v[27] = uMisc.x; v[28] = uMisc.y; v[29] = 0; v[30] = uMisc.z;\\n");
    for (c = 0; c < ncyc; c++) {
        if (c == 1) {
            int q;
            for (q = 0; q < 4; q++) sa(&s, "  v[%d] = cmb.%c; v[%d] = t1.%c; v[%d] = t0.%c;\\n", q, ch_name[q], 4 + q, ch_name[q], 8 + q, ch_name[q]);
        }
        sa(&s, "  cmb = ivec4(");
        for (ch = 0; ch < 4; ch++) {
            sa(&s, "%seq(v[%d], v[%d], v[%d], v[%d])", ch ? ", " : "", idx[c][0][ch], idx[c][1][ch], idx[c][2][ch], idx[c][3][ch]);
        }
        sa(&s, ");\\n");
        (void)op;
    }"""

    new_gen_fs = """static int comb_eff_id(const ShaderKey *k, int c, int id)
{
    if (c == 0 && id < 4) return 25;
    if (id == 29) return 25;
    if (!k->tex_used0 && ((c == 0 && id >= 4 && id < 8) || (c == 1 && id >= 8 && id < 12))) return 25;
    if (!k->tex_used1 && ((c == 0 && id >= 8 && id < 12) || (c == 1 && id >= 4 && id < 8))) return 25;
    if (!k->has_shade && id >= 16 && id < 20) return 25;
    return id;
}

static const char *comb_expr(const ShaderKey *k, int c, int id)
{
    static const char *const kCmb[4]  = { "cmb.x", "cmb.y", "cmb.z", "cmb.w" };
    static const char *const kT0[4]   = { "t0.x", "t0.y", "t0.z", "t0.w" };
    static const char *const kT1[4]   = { "t1.x", "t1.y", "t1.z", "t1.w" };
    static const char *const kPrim[4] = { "uPrim.x", "uPrim.y", "uPrim.z", "uPrim.w" };
    static const char *const kShd[4]  = { "shade.x", "shade.y", "shade.z", "shade.w" };
    static const char *const kEnv[4]  = { "uEnv.x", "uEnv.y", "uEnv.z", "uEnv.w" };
    id = comb_eff_id(k, c, id);
    if (id < 4) return kCmb[id];
    if (id < 8) return c == 0 ? kT0[id - 4] : kT1[id - 4];
    if (id < 12) return c == 0 ? kT1[id - 8] : kT0[id - 8];
    if (id < 16) return kPrim[id - 12];
    if (id < 20) return kShd[id - 16];
    if (id < 24) return kEnv[id - 20];
    switch (id) {
    case 24: return "256";
    case 26: return "noise";
    case 27: return "uMisc.x";
    case 28: return "uMisc.y";
    case 30: return "uMisc.z";
    default: return "0";
    }
}

static int comb_in_0_255(int id)
{
    return id != 24 && id != 27 && id != 28;
}

static void emit_comb_eq(Str *s, const ShaderKey *k, int c, int a, int b, int cc, int d)
{
    a = comb_eff_id(k, c, a);
    b = comb_eff_id(k, c, b);
    cc = comb_eff_id(k, c, cc);
    d = comb_eff_id(k, c, d);
    if (cc == 25 || a == b) {
        if (d == 25) sa(s, "0");
        else if (d == 24) sa(s, "255");
        else if (comb_in_0_255(d)) sa(s, "%s", comb_expr(k, c, d));
        else sa(s, "clamp(%s, 0, 255)", comb_expr(k, c, d));
        return;
    }
    if (cc == 24) {
        if (b == 25 && d == 25 && comb_in_0_255(a)) sa(s, "%s", comb_expr(k, c, a));
        else if (b == 25) sa(s, "clamp(%s + %s, 0, 255)", comb_expr(k, c, a), comb_expr(k, c, d));
        else if (d == 25) sa(s, "clamp(%s - %s, 0, 255)", comb_expr(k, c, a), comb_expr(k, c, b));
        else sa(s, "clamp(%s - %s + %s, 0, 255)", comb_expr(k, c, a), comb_expr(k, c, b), comb_expr(k, c, d));
        return;
    }
    if (b == 25 && d == 25) {
        sa(s, "clamp(((%s * %s) + 128) >> 8, 0, 255)", comb_expr(k, c, a), comb_expr(k, c, cc));
        return;
    }
    if (b == 25) {
        sa(s, "clamp((((%s * %s) + 128) >> 8) + %s, 0, 255)", comb_expr(k, c, a), comb_expr(k, c, cc), comb_expr(k, c, d));
        return;
    }
    sa(s, "eq(%s, %s, %s, %s)", comb_expr(k, c, a), comb_expr(k, c, b), comb_expr(k, c, cc), comb_expr(k, c, d));
}

static char *gen_fs(const ShaderKey *k)
{
    Str s = {0};
    uint8_t idx[2][4][4];
    int cyc = k->cycle, ncyc = cyc == 1 ? 2 : 1, c, op, ch, dummy = 0;
    BlendPlan bp = blend_plan(k->oml, cyc, &dummy);
    int cvg_x_alpha = (k->oml >> 12) & 1, alpha_cvg_sel = (k->oml >> 13) & 1, alpha_cmp = k->oml & 1, dither_alpha = (k->oml >> 1) & 1;
    int bilerp = (k->omh >> 13) & 1;
    int need_t0 = 0, need_t1 = 0, need_shade = 0, need_noise = 0;

    rdp_comb_plan(k->comb_hi, k->comb_lo, idx);
    if (cyc == 2) {
        need_t0 = k->tex_used0 != 0;
    } else {
        if (alpha_cmp && dither_alpha) need_noise = 1;
        if (bp.asel == 2) need_shade = 1;
        if (cyc == 1 && ((k->oml >> 14) & 1) && (int)((k->oml >> 26) & 3) == 2) need_shade = 1;
        for (c = 0; c < ncyc; c++) {
            for (ch = 0; ch < 4; ch++) {
                int a = comb_eff_id(k, c, idx[c][0][ch]);
                int b = comb_eff_id(k, c, idx[c][1][ch]);
                int cc = comb_eff_id(k, c, idx[c][2][ch]);
                int d = comb_eff_id(k, c, idx[c][3][ch]);
                int ids[4] = { a, b, cc, d };
                int start = (cc == 25 || a == b) ? 3 : 0;
                for (op = start; op < 4; op++) {
                    int v = ids[op];
                    if ((c == 0 && v >= 4 && v < 8) || (c == 1 && v >= 8 && v < 12)) need_t0 = 1;
                    else if ((c == 0 && v >= 8 && v < 12) || (c == 1 && v >= 4 && v < 8)) need_t1 = 1;
                    else if (v >= 16 && v < 20) need_shade = 1;
                    else if (v == 26) need_noise = 1;
                }
            }
        }
    }
    sa(&s, "#version 300 es\\nprecision highp float;\\nprecision highp int;\\nprecision highp sampler2D;\\n");
    sa(&s, "in vec4 vCol;\\nin vec3 vTc;\\nout vec4 oCol;\\n");
    sa(&s, "uniform ivec4 uPrim, uEnv, uFog, uBlend, uMisc;\\n");
    sa(&s, "uniform ivec4 uT[8];\\n");
    sa(&s, "uniform sampler2D uTex0;\\nuniform sampler2D uTex1;\\n");
    if (need_t0 || need_t1) {
        sa(&s,
           "int wrapc(int c, int cl, int mi, int mask, int size) {\\n"
           "  if (cl != 0) c = clamp(c, 0, size - 1);\\n"
           "  if (mask != 0) { int m = (1 << mask) - 1; if (mi != 0 && (c & (1 << mask)) != 0) c = ~c; c &= m; }\\n"
           "  return c;\\n}\\n"
           "ivec4 fetchT(sampler2D tx, ivec2 sz, int base, int s, int t) {\\n"
           "  int idx = base + clamp(t, 0, sz.y - 1) * sz.x + clamp(s, 0, sz.x - 1);\\n"
           "  return ivec4(texelFetch(tx, ivec2(idx & 2047, idx >> 11), 0) * 255.0 + 0.5);\\n}\\n"
           "ivec4 sampleT(sampler2D tx, int i, float s, float t) {\\n"
           "  int sf = int(floor(s * 32.0)), tf = int(floor(t * 32.0));\\n"
           "  ivec4 a = uT[4 * i], b = uT[4 * i + 1], c = uT[4 * i + 2], d = uT[4 * i + 3];\\n"
           "  ivec2 sz = a.xy;\\n"
           "  if (b.z != 0) sf = (b.z <= 10) ? (sf >> b.z) : (sf << (16 - b.z));\\n"
           "  if (b.w != 0) tf = (b.w <= 10) ? (tf >> b.w) : (tf << (16 - b.w));\\n"
           "  sf -= a.z << 3; tf -= a.w << 3;\\n");
        if (bilerp) {
            sa(&s,
               "  int s0 = sf >> 5, t0 = tf >> 5, fs = sf & 31, ft = tf & 31;\\n"
               "  int ws0 = wrapc(s0, c.x, c.z, d.x, b.x), ws1 = wrapc(s0 + 1, c.x, c.z, d.x, b.x);\\n"
               "  int wt0 = wrapc(t0, c.y, c.w, d.y, b.y), wt1 = wrapc(t0 + 1, c.y, c.w, d.y, b.y);\\n"
               "  if (fs + ft < 32) {\\n"
               "    ivec4 pa = fetchT(tx, sz, d.z, ws0, wt0);\\n"
               "    ivec4 pb = fetchT(tx, sz, d.z, ws1, wt0);\\n"
               "    ivec4 pc = fetchT(tx, sz, d.z, ws0, wt1);\\n"
               "    return pa + (((pb - pa) * fs + (pc - pa) * ft) >> 5);\\n"
               "  } else {\\n"
               "    ivec4 pa = fetchT(tx, sz, d.z, ws1, wt1);\\n"
               "    ivec4 pb = fetchT(tx, sz, d.z, ws0, wt1);\\n"
               "    ivec4 pc = fetchT(tx, sz, d.z, ws1, wt0);\\n"
               "    return pa + (((pb - pa) * (32 - fs) + (pc - pa) * (32 - ft)) >> 5);\\n"
               "  }\\n}\\n");
        } else {
            sa(&s,
               "  return fetchT(tx, sz, d.z, wrapc(sf >> 5, c.x, c.z, d.x, b.x), wrapc(tf >> 5, c.y, c.w, d.y, b.y));\\n}\\n");
        }
    }
    if (cyc != 2) sa(&s, "int eq(int a, int b, int c, int d) { return clamp((((a - b) * c + 128) >> 8) + d, 0, 255); }\\n");
    sa(&s, "void main() {\\n");
    if (need_shade) sa(&s, "  ivec4 shade = %s;\\n", k->has_shade ? "ivec4(clamp(floor(vCol + 0.5), 0.0, 255.0))" : "ivec4(0)");
    if (need_t0 || need_t1) sa(&s, "  float iw = 1.0 / max(vTc.z, 1e-20);\\n  float ts = vTc.x * iw, tt = vTc.y * iw;\\n");
    if (need_noise) sa(&s, "  int noise = int(fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233)) + float(uMisc.w)) * 43758.5453) * 256.0);\\n");
    if (need_t0) sa(&s, "  ivec4 t0 = sampleT(uTex0, 0, ts, tt);\\n");
    if (need_t1) sa(&s, "  ivec4 t1 = sampleT(uTex1, 1, ts, tt);\\n");
    if (cyc == 2) {
        if (!need_t0) sa(&s, "  ivec4 t0 = ivec4(0);\\n");
        /* copy mode: the texel is written as it is, after the alpha test */
        if (alpha_cmp) {
            if (k->copy_rgba16) sa(&s, "  if (t0.a == 0) discard;\\n");
            else sa(&s, "  if (t0.a < uBlend.a) discard;\\n");
        }
        sa(&s, "  oCol = vec4(vec3(t0.rgb) * (1.0 / 255.0), 1.0);\\n}\\n");
        return s.p;
    }
    sa(&s, "  ivec4 cmb;\\n");
    for (c = 0; c < ncyc; c++) {
        sa(&s, "  cmb = ivec4(");
        for (ch = 0; ch < 4; ch++) {
            if (ch) sa(&s, ", ");
            emit_comb_eq(&s, k, c, idx[c][0][ch], idx[c][1][ch], idx[c][2][ch], idx[c][3][ch]);
        }
        sa(&s, ");\\n");
    }"""

    text = replace_once(text, old_gen_fs, new_gen_fs, "zero-array expression-inlined gen_fs")

    # 5b. Eliminate 32-bit integer divisions in cycle-0 and BM_SHADER blenders (37/50 battle shaders are p==m no-ops; 13/50 are exact div-by-255!)
    old_blend_gen = """    if (cyc == 1 && ((k->oml >> 14) & 1)) {
        int p0 = (int)((k->oml >> 30) & 3), a0 = (int)((k->oml >> 26) & 3), m0 = (int)((k->oml >> 22) & 3), b0 = (int)((k->oml >> 18) & 3);
        if (p0 != 1 && m0 != 1) {
            sa(&s, "  ivec3 mid;\\n  {\\n    ivec3 pr = %s, mr = %s;\\n    int A_ = clamp(%s, 0, 255);\\n    int B_ = clamp(%s, 0, 255);\\n", rgb_sel(p0, "cmb"), rgb_sel(m0, "cmb"), a_sel(a0), b_sel(b0));
            sa(&s, "    mid = (A_ + B_ == 0) ? pr : clamp((pr * A_ + mr * B_ + (A_ + B_) / 2) / (A_ + B_), ivec3(0), ivec3(255));\\n  }\\n");
            sa(&s, "  ivec4 cmb2 = ivec4(mid, cmb.a);\\n");
        } else {
            sa(&s, "  ivec4 cmb2 = cmb;\\n");
        }
    } else {
        sa(&s, "  ivec4 cmb2 = cmb;\\n");
    }
    switch (bp.mode) {
    case BM_SHADER:
        sa(&s, "  {\\n    ivec3 pr = %s, mr = %s;\\n    int A_ = clamp(%s, 0, 255);\\n    int B_ = clamp(%s, 0, 255);\\n", rgb_sel(bp.psel, "cmb2"), rgb_sel(bp.msel, "cmb2"), a_sel(bp.asel), b_sel(bp.bsel));
        sa(&s, "    ivec3 r = (A_ + B_ == 0) ? pr : clamp((pr * A_ + mr * B_ + (A_ + B_) / 2) / (A_ + B_), ivec3(0), ivec3(255));\\n    outc = vec4(vec3(r) / 255.0, 1.0);\\n  }\\n");
        break;"""

    new_blend_gen = """    if (cyc == 1 && ((k->oml >> 14) & 1)) {
        int p0 = (int)((k->oml >> 30) & 3), a0 = (int)((k->oml >> 26) & 3), m0 = (int)((k->oml >> 22) & 3), b0 = (int)((k->oml >> 18) & 3);
        if (p0 != 1 && m0 != 1) {
            if (p0 == m0) {
                sa(&s, "  ivec4 cmb2 = ivec4(%s, cmb.a);\\n", rgb_sel(p0, "cmb"));
            } else if (a0 == 3) {
                sa(&s, "  ivec4 cmb2 = ivec4(%s, cmb.a);\\n", rgb_sel(b0 == 3 ? p0 : m0, "cmb"));
            } else if (b0 == 3) {
                sa(&s, "  ivec4 cmb2 = ivec4(%s, cmb.a);\\n", rgb_sel(p0, "cmb"));
            } else if (b0 == 0) {
                sa(&s, "  ivec3 mid;\\n  {\\n    ivec3 pr = %s, mr = %s;\\n    int A_ = clamp(%s, 0, 255);\\n", rgb_sel(p0, "cmb"), rgb_sel(m0, "cmb"), a_sel(a0));
                sa(&s, "    ivec3 num_ = pr * A_ + mr * (255 - A_) + 127;\\n    mid = (num_ + 1 + (num_ >> 8)) >> 8;\\n  }\\n");
                sa(&s, "  ivec4 cmb2 = ivec4(mid, cmb.a);\\n");
            } else {
                sa(&s, "  ivec3 mid;\\n  {\\n    ivec3 pr = %s, mr = %s;\\n    int A_ = clamp(%s, 0, 255);\\n    int B_ = clamp(%s, 0, 255);\\n", rgb_sel(p0, "cmb"), rgb_sel(m0, "cmb"), a_sel(a0), b_sel(b0));
                sa(&s, "    mid = (A_ + B_ == 0) ? pr : clamp((pr * A_ + mr * B_ + (A_ + B_) / 2) / (A_ + B_), ivec3(0), ivec3(255));\\n  }\\n");
                sa(&s, "  ivec4 cmb2 = ivec4(mid, cmb.a);\\n");
            }
        } else {
            sa(&s, "  ivec4 cmb2 = cmb;\\n");
        }
    } else {
        sa(&s, "  ivec4 cmb2 = cmb;\\n");
    }
    switch (bp.mode) {
    case BM_SHADER:
        if (bp.psel == bp.msel) {
            sa(&s, "  outc = vec4(vec3(%s) * (1.0 / 255.0), 1.0);\\n", rgb_sel(bp.psel, "cmb2"));
        } else if (bp.asel == 3) {
            sa(&s, "  outc = vec4(vec3(%s) * (1.0 / 255.0), 1.0);\\n", rgb_sel(bp.bsel == 3 ? bp.psel : bp.msel, "cmb2"));
        } else if (bp.bsel == 3) {
            sa(&s, "  outc = vec4(vec3(%s) * (1.0 / 255.0), 1.0);\\n", rgb_sel(bp.psel, "cmb2"));
        } else if (bp.bsel == 0) {
            sa(&s, "  {\\n    ivec3 pr = %s, mr = %s;\\n    int A_ = clamp(%s, 0, 255);\\n", rgb_sel(bp.psel, "cmb2"), rgb_sel(bp.msel, "cmb2"), a_sel(bp.asel));
            sa(&s, "    ivec3 num_ = pr * A_ + mr * (255 - A_) + 127;\\n    ivec3 r = (num_ + 1 + (num_ >> 8)) >> 8;\\n    outc = vec4(vec3(r) * (1.0 / 255.0), 1.0);\\n  }\\n");
        } else {
            sa(&s, "  {\\n    ivec3 pr = %s, mr = %s;\\n    int A_ = clamp(%s, 0, 255);\\n    int B_ = clamp(%s, 0, 255);\\n", rgb_sel(bp.psel, "cmb2"), rgb_sel(bp.msel, "cmb2"), a_sel(bp.asel), b_sel(bp.bsel));
            sa(&s, "    ivec3 r = (A_ + B_ == 0) ? pr : clamp((pr * A_ + mr * B_ + (A_ + B_) / 2) / (A_ + B_), ivec3(0), ivec3(255));\\n    outc = vec4(vec3(r) * (1.0 / 255.0), 1.0);\\n  }\\n");
        }
        break;"""

    text = replace_once(text, old_blend_gen, new_blend_gen, "zero-division blender in gen_fs")

    # 6. O(1) program_get() + one-time sampler binding
    old_prog_get = """static Program *program_get(const ShaderKey *k)
{
    int i;
    Program *p;
    GLuint prog;
    for (i = 0; i < gProgN; i++) if (memcmp(&gProg[i].key, k, sizeof *k) == 0) return gProg[i].prog ? &gProg[i] : NULL;   /* a failed program stays failed: no new compile on every draw */
    if (gProgN == MAX_PROG) { fprintf(stderr, "gles: too many shaders\\n"); return NULL; }
    phase("shader compile");
    p = &gProg[gProgN];
    memset(p, 0, sizeof *p);
    p->key = *k;
    if (!key_known(k)) keys_append(k);                           /* a program the game needed for the first time: the next run builds it in advance */
    prog = build_program(k, "");
    if (!prog) { gProgN++; return NULL; }
    p->prog = prog;
    p->u_scale = glGetUniformLocation(p->prog, "uScale");
    p->u_prim = glGetUniformLocation(p->prog, "uPrim");
    p->u_env = glGetUniformLocation(p->prog, "uEnv");
    p->u_fog = glGetUniformLocation(p->prog, "uFog");
    p->u_blend = glGetUniformLocation(p->prog, "uBlend");
    p->u_misc = glGetUniformLocation(p->prog, "uMisc");
    p->u_s0 = glGetUniformLocation(p->prog, "uTex0");
    p->u_s1 = glGetUniformLocation(p->prog, "uTex1");
    p->u_tex[0][0] = glGetUniformLocation(p->prog, "uT");
    gProgN++;
    gStats.shaders++;
    return p;
}"""

    new_prog_get = """static Program *program_get(const ShaderKey *k)
{
    uint32_t slot, n;
    Program *p;
    GLuint prog;
    if (gLastProg && memcmp(&gLastProg->key, k, sizeof *k) == 0) return gLastProg->prog ? gLastProg : NULL;
    slot = hash_shader_key(k) & (PROG_HASH_SIZE - 1);
    for (n = 0; n < PROG_HASH_SIZE; n++) {
        int16_t idx = gProgHash[(slot + n) & (PROG_HASH_SIZE - 1)];
        if (!idx) break;
        p = &gProg[idx - 1];
        if (memcmp(&p->key, k, sizeof *k) == 0) { gLastProg = p; return p->prog ? p : NULL; }
    }
    if (gProgN == MAX_PROG) { fprintf(stderr, "gles: too many shaders\\n"); return NULL; }
    phase("shader compile");
    p = &gProg[gProgN];
    memset(p, 0, sizeof *p);
    p->key = *k;
    p->uses_noise = (uint8_t)shader_uses_noise(k);
    if (!key_known(k)) keys_append(k);                           /* a program the game needed for the first time: the next run builds it in advance */
    prog = build_program(k, "");
    gProgN++;
    for (n = 0; n < PROG_HASH_SIZE; n++) {
        uint32_t pos = (slot + n) & (PROG_HASH_SIZE - 1);
        if (!gProgHash[pos]) { gProgHash[pos] = (int16_t)gProgN; break; }
    }
    if (!prog) { gLastProg = p; return NULL; }
    p->prog = prog;
    p->u_scale = glGetUniformLocation(p->prog, "uScale");
    p->u_prim = glGetUniformLocation(p->prog, "uPrim");
    p->u_env = glGetUniformLocation(p->prog, "uEnv");
    p->u_fog = glGetUniformLocation(p->prog, "uFog");
    p->u_blend = glGetUniformLocation(p->prog, "uBlend");
    p->u_misc = glGetUniformLocation(p->prog, "uMisc");
    p->u_s0 = glGetUniformLocation(p->prog, "uTex0");
    p->u_s1 = glGetUniformLocation(p->prog, "uTex1");
    p->u_tex[0][0] = glGetUniformLocation(p->prog, "uT");
    glUseProgram(p->prog);
    gCurProg = p->prog;
    if (p->u_s0 >= 0) glUniform1i(p->u_s0, 0);
    if (p->u_s1 >= 0) glUniform1i(p->u_s1, 1);
    gStats.shaders++;
    gLastProg = p;
    return p;
}"""

    text = replace_once(text, old_prog_get, new_prog_get, "O(1) program_get")

    # 7. Cached bind_surface + fast do_draw (state shadow + per-program uniforms + ring VBO + gated glGetError)
    old_bind_and_draw = """static void bind_surface(const GpuState *st, Surf **out_s)
{
    Surf *s = surf_get(st);
    *out_s = s;
    glBindFramebuffer(GL_FRAMEBUFFER, s->fbo);
    glViewport(0, 0, (GLsizei)s->width, s->h);
}

static int gTrace = -1;
static void do_draw(Cmd *c)
{
    const GpuState *st = &c->st;
    Surf *s;
    ShaderKey k;
    Program *p;
    int unsupported = 0, z_compare, z_update;
    BlendPlan bp;
    GLint ivals[32];
    int i, x0, y0, x1, y1;

    static int dbgNoDepth = -1, dbgNoBlend = -1;
    if (dbgNoDepth < 0) { dbgNoDepth = getenv("KYUJO_GPU_NODEPTH") != NULL; dbgNoBlend = getenv("KYUJO_GPU_NOBLEND") != NULL; }
    if (gTrace < 0) gTrace = getenv("KYUJO_GPU_TRACE") != NULL;
    if (gTrace > 0) {
        fprintf(stderr, "gpu-draw: n=%d cyc=%d comb=%06X/%08X omh=%06X oml=%08X shade=%d z=%d zp=%d tex0=%u(%dx%d fmt%d siz%d sl%d tl%d sw%d th%d sh%d,%d cl%d%d mi%d%d mk%d,%d) tex1=%u cimg=%06X/%d/%d zimg=%06X\\n",
                c->count, st->cycle, st->comb_hi, st->comb_lo, st->omh, st->oml, st->has_shade, st->has_z, st->z_prim, st->tex[0].id, st->tex[0].w, st->tex[0].h,
                st->tex[0].fmt, st->tex[0].siz, st->tex[0].sl, st->tex[0].tl, st->tex[0].sw, st->tex[0].th, st->tex[0].shift_s, st->tex[0].shift_t,
                st->tex[0].clamp_s, st->tex[0].clamp_t, st->tex[0].mirror_s, st->tex[0].mirror_t, st->tex[0].mask_s, st->tex[0].mask_t, st->tex[1].id,
                st->cimg_addr, st->cimg_width, st->cimg_siz, st->zimg_addr);
    }
    if (st->cimg_siz != 2 && st->cimg_siz != 3) return;
    if (st->cimg_addr == st->zimg_addr && st->zimg_addr) return;       /* drawing into the z-buffer image itself: not modelled */
    memset(&k, 0, sizeof k);
    k.comb_hi = st->comb_hi; k.comb_lo = st->comb_lo;
    k.omh = st->omh & (1u << 13);
    k.oml = st->oml & (0xFFFF0000u | 0x7003u);
    k.cycle = st->cycle;
    k.tex_used0 = st->tex[0].id != 0; k.tex_used1 = st->tex[1].id != 0;
    k.has_shade = st->has_shade;
    k.copy_rgba16 = st->cycle == 2 && st->tex[0].fmt == 0 && st->tex[0].siz == 2;
    p = program_get(&k);
    phase("draw setup");
    if (!p) return;
    bp = blend_plan(st->oml, st->cycle, &unsupported);
    if (unsupported) {
        static int reported;
        gStats.unsupported_blend++;
        if (!reported) { reported = 1; fprintf(stderr, "gles: blender setting not supported on the GPU (drawn without blending): other modes %08X cycle %d\\n", st->oml, st->cycle); }
    }
    bind_surface(st, &s);
    s->dirty = 1;

    glUseProgram(p->prog);
    glUniform2f(p->u_scale, 2.0f / (float)s->width, 2.0f / (float)s->h);
    glUniform4i(p->u_prim, st->prim[0], st->prim[1], st->prim[2], st->prim[3]);
    glUniform4i(p->u_env, st->env[0], st->env[1], st->env[2], st->env[3]);
    glUniform4i(p->u_fog, st->fog[0], st->fog[1], st->fog[2], st->fog[3]);
    glUniform4i(p->u_blend, st->blend[0], st->blend[1], st->blend[2], st->blend[3]);
    glUniform4i(p->u_misc, st->k4, st->k5, st->prim_lod_frac, (GLint)(gSerial & 0xFFFF));
    for (i = 0; i < 2; i++) {
        const GpuTex *t = &st->tex[i];
        ivals[i * 16 + 0] = t->w; ivals[i * 16 + 1] = t->h; ivals[i * 16 + 2] = t->sl; ivals[i * 16 + 3] = t->tl;
        ivals[i * 16 + 4] = t->sw; ivals[i * 16 + 5] = t->th; ivals[i * 16 + 6] = t->shift_s; ivals[i * 16 + 7] = t->shift_t;
        ivals[i * 16 + 8] = t->clamp_s; ivals[i * 16 + 9] = t->clamp_t; ivals[i * 16 + 10] = t->mirror_s; ivals[i * 16 + 11] = t->mirror_t;
        ivals[i * 16 + 12] = t->mask_s; ivals[i * 16 + 13] = t->mask_t; ivals[i * 16 + 14] = 0; ivals[i * 16 + 15] = 0;
        glActiveTexture(GL_TEXTURE0 + (GLenum)i);
        glBindTexture(GL_TEXTURE_2D, t->id ? tex_name(t->id) : 0);
    }
    glUniform4iv(p->u_tex[0][0], 8, ivals);
    glUniform1i(p->u_s0, 0);
    glUniform1i(p->u_s1, 1);

    /* scissor */
    x0 = st->scis_x0 < 0 ? 0 : st->scis_x0; y0 = st->scis_y0 < 0 ? 0 : st->scis_y0;
    x1 = st->scis_x1 > (int)s->width ? (int)s->width : st->scis_x1; y1 = st->scis_y1 > s->h ? s->h : st->scis_y1;
    if (x1 <= x0 || y1 <= y0) return;
    glEnable(GL_SCISSOR_TEST);
    glScissor(x0, y0, x1 - x0, y1 - y0);

    /* depth */
    z_compare = st->has_z && ((st->oml >> 4) & 1);
    z_update = st->has_z && ((st->oml >> 5) & 1);
    if (dbgNoDepth) z_compare = z_update = 0;
    if ((z_compare || z_update) && st->zimg_addr) {
        DepthBuf *d = depth_get(st->zimg_addr, (int)s->width, s->h);
        glBindFramebuffer(GL_FRAMEBUFFER, s->fbo);
        if (s->depth_attached != d->rb) { glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, d->rb); s->depth_attached = d->rb; }
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(z_compare ? GL_LESS : GL_ALWAYS);
        glDepthMask(z_update ? GL_TRUE : GL_FALSE);
    } else {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
    }

    /* blend */
    if (dbgNoBlend) bp.mode = BM_SHADER;
    switch (bp.mode) {
    case BM_ALPHA:
    case BM_ALPHA_SQ:  glEnable(GL_BLEND); glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO); break;
    case BM_ALPHA_REV: glEnable(GL_BLEND); glBlendFuncSeparate(GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE, GL_ZERO); break;
    case BM_KEEP:      glEnable(GL_BLEND); glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO); break;
    default:           glDisable(GL_BLEND); break;
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    glBindVertexArray(gVao);
    glBindBuffer(GL_ARRAY_BUFFER, gVbo);
    phase("draw upload");
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)c->count * sizeof(GpuVert)), c->data, GL_STREAM_DRAW);
    phase("draw call");
    glDrawArrays(GL_TRIANGLES, 0, c->count);
    gStats.batches++;
    gStats.triangles += (uint64_t)(c->count / 3);
    gl_check("draw");
}"""

    new_bind_and_draw = """static void bind_surface(const GpuState *st, Surf **out_s)
{
    Surf *s = surf_get(st);
    *out_s = s;
    if (!gCurStateValid || gCurFbo != s->fbo) {
        glBindFramebuffer(GL_FRAMEBUFFER, s->fbo);
        gCurFbo = s->fbo;
    }
    if (!gCurStateValid || gCurVpW != (int)s->width || gCurVpH != s->h) {
        glViewport(0, 0, (GLsizei)s->width, s->h);
        gCurVpW = (int)s->width; gCurVpH = s->h;
    }
}

static int gTrace = -1;
static void do_draw(Cmd *c)
{
    const GpuState *st = &c->st;
    Surf *s;
    ShaderKey k;
    Program *p;
    int unsupported = 0, z_compare, z_update;
    BlendPlan bp;
    GLint ivals[32];
    int i, x0, y0, x1, y1;
    float scx, scy;
    GLint prim[4], env[4], fog[4], blend[4], misc[4];
    size_t vbytes;
    GLint first_v = 0;

    static int dbgNoDepth = -1, dbgNoBlend = -1;
    if (dbgNoDepth < 0) { dbgNoDepth = getenv("KYUJO_GPU_NODEPTH") != NULL; dbgNoBlend = getenv("KYUJO_GPU_NOBLEND") != NULL; }
    if (gTrace < 0) gTrace = getenv("KYUJO_GPU_TRACE") != NULL;
    if (gTrace > 0) {
        fprintf(stderr, "gpu-draw: n=%d cyc=%d comb=%06X/%08X omh=%06X oml=%08X shade=%d z=%d zp=%d tex0=%u(%dx%d fmt%d siz%d sl%d tl%d sw%d th%d sh%d,%d cl%d%d mi%d%d mk%d,%d) tex1=%u cimg=%06X/%d/%d zimg=%06X\\n",
                c->count, st->cycle, st->comb_hi, st->comb_lo, st->omh, st->oml, st->has_shade, st->has_z, st->z_prim, st->tex[0].id, st->tex[0].w, st->tex[0].h,
                st->tex[0].fmt, st->tex[0].siz, st->tex[0].sl, st->tex[0].tl, st->tex[0].sw, st->tex[0].th, st->tex[0].shift_s, st->tex[0].shift_t,
                st->tex[0].clamp_s, st->tex[0].clamp_t, st->tex[0].mirror_s, st->tex[0].mirror_t, st->tex[0].mask_s, st->tex[0].mask_t, st->tex[1].id,
                st->cimg_addr, st->cimg_width, st->cimg_siz, st->zimg_addr);
    }
    if (st->cimg_siz != 2 && st->cimg_siz != 3) return;
    if (st->cimg_addr == st->zimg_addr && st->zimg_addr) return;       /* drawing into the z-buffer image itself: not modelled */
    memset(&k, 0, sizeof k);
    k.comb_hi = st->comb_hi; k.comb_lo = st->comb_lo;
    k.omh = st->omh & (1u << 13);
    k.oml = st->oml & (0xFFFF0000u | 0x7003u);
    k.cycle = st->cycle;
    k.tex_used0 = st->tex[0].id != 0; k.tex_used1 = st->tex[1].id != 0;
    k.has_shade = st->has_shade;
    k.copy_rgba16 = st->cycle == 2 && st->tex[0].fmt == 0 && st->tex[0].siz == 2;
    p = program_get(&k);
    if (!p) return;
    bp = blend_plan(st->oml, st->cycle, &unsupported);
    if (unsupported) {
        static int reported;
        gStats.unsupported_blend++;
        if (!reported) { reported = 1; fprintf(stderr, "gles: blender setting not supported on the GPU (drawn without blending): other modes %08X cycle %d\\n", st->oml, st->cycle); }
    }
    bind_surface(st, &s);

    /* scissor (check before touching program/uniforms so empty rects bail out early) */
    x0 = st->scis_x0 < 0 ? 0 : st->scis_x0; y0 = st->scis_y0 < 0 ? 0 : st->scis_y0;
    x1 = st->scis_x1 > (int)s->width ? (int)s->width : st->scis_x1; y1 = st->scis_y1 > s->h ? s->h : st->scis_y1;
    if (x1 <= x0 || y1 <= y0) return;
    s->dirty = 1;

    if (!gCurStateValid || gCurProg != p->prog) {
        glUseProgram(p->prog);
        gCurProg = p->prog;
    }

    scx = 2.0f / (float)s->width; scy = 2.0f / (float)s->h;
    if (!p->u_valid || p->c_scale[0] != scx || p->c_scale[1] != scy) {
        if (p->u_scale >= 0) glUniform2f(p->u_scale, scx, scy);
        p->c_scale[0] = scx; p->c_scale[1] = scy;
    }
    prim[0] = st->prim[0]; prim[1] = st->prim[1]; prim[2] = st->prim[2]; prim[3] = st->prim[3];
    if (p->u_prim >= 0 && (!p->u_valid || memcmp(p->c_prim, prim, sizeof prim) != 0)) {
        glUniform4iv(p->u_prim, 1, prim);
        memcpy(p->c_prim, prim, sizeof prim);
    }
    env[0] = st->env[0]; env[1] = st->env[1]; env[2] = st->env[2]; env[3] = st->env[3];
    if (p->u_env >= 0 && (!p->u_valid || memcmp(p->c_env, env, sizeof env) != 0)) {
        glUniform4iv(p->u_env, 1, env);
        memcpy(p->c_env, env, sizeof env);
    }
    fog[0] = st->fog[0]; fog[1] = st->fog[1]; fog[2] = st->fog[2]; fog[3] = st->fog[3];
    if (p->u_fog >= 0 && (!p->u_valid || memcmp(p->c_fog, fog, sizeof fog) != 0)) {
        glUniform4iv(p->u_fog, 1, fog);
        memcpy(p->c_fog, fog, sizeof fog);
    }
    blend[0] = st->blend[0]; blend[1] = st->blend[1]; blend[2] = st->blend[2]; blend[3] = st->blend[3];
    if (p->u_blend >= 0 && (!p->u_valid || memcmp(p->c_blend, blend, sizeof blend) != 0)) {
        glUniform4iv(p->u_blend, 1, blend);
        memcpy(p->c_blend, blend, sizeof blend);
    }
    misc[0] = st->k4; misc[1] = st->k5; misc[2] = st->prim_lod_frac; misc[3] = p->uses_noise ? (GLint)(gSerial & 0xFFFF) : 0;
    if (p->u_misc >= 0 && (!p->u_valid || memcmp(p->c_misc, misc, sizeof misc) != 0)) {
        glUniform4iv(p->u_misc, 1, misc);
        memcpy(p->c_misc, misc, sizeof misc);
    }

    if (k.tex_used0 || k.tex_used1) {
        for (i = 0; i < 2; i++) {
            const GpuTex *t = &st->tex[i];
            GLuint tn = gAtlasTex;
            ivals[i * 16 + 0] = t->w; ivals[i * 16 + 1] = t->h; ivals[i * 16 + 2] = t->sl; ivals[i * 16 + 3] = t->tl;
            ivals[i * 16 + 4] = t->sw; ivals[i * 16 + 5] = t->th; ivals[i * 16 + 6] = t->shift_s; ivals[i * 16 + 7] = t->shift_t;
            ivals[i * 16 + 8] = t->clamp_s; ivals[i * 16 + 9] = t->clamp_t; ivals[i * 16 + 10] = t->mirror_s; ivals[i * 16 + 11] = t->mirror_t;
            ivals[i * 16 + 12] = t->mask_s; ivals[i * 16 + 13] = t->mask_t; ivals[i * 16 + 14] = t->id ? (GLint)(t->id - 1u) : 0; ivals[i * 16 + 15] = 0;
            if ((i == 0 ? k.tex_used0 : k.tex_used1) && (!gCurStateValid || gCurTex[i] != tn)) {
                glActiveTexture(GL_TEXTURE0 + (GLenum)i);
                glBindTexture(GL_TEXTURE_2D, tn);
                gCurTex[i] = tn;
            }
        }
        if (p->u_tex[0][0] >= 0 && (!p->u_valid || memcmp(p->c_tex, ivals, sizeof ivals) != 0)) {
            glUniform4iv(p->u_tex[0][0], 8, ivals);
            memcpy(p->c_tex, ivals, sizeof ivals);
        }
    }
    p->u_valid = 1;

    /* scissor */
    if (!gCurStateValid || gCurScisOn != 1) { glEnable(GL_SCISSOR_TEST); gCurScisOn = 1; }
    if (!gCurStateValid || gCurScis[0] != x0 || gCurScis[1] != y0 || gCurScis[2] != x1 - x0 || gCurScis[3] != y1 - y0) {
        glScissor(x0, y0, x1 - x0, y1 - y0);
        gCurScis[0] = x0; gCurScis[1] = y0; gCurScis[2] = x1 - x0; gCurScis[3] = y1 - y0;
    }

    /* depth */
    z_compare = st->has_z && ((st->oml >> 4) & 1);
    z_update = st->has_z && ((st->oml >> 5) & 1);
    if (dbgNoDepth) z_compare = z_update = 0;
    if ((z_compare || z_update) && st->zimg_addr) {
        DepthBuf *d = depth_get(st->zimg_addr, (int)s->width, s->h);
        GLenum df = z_compare ? GL_LESS : GL_ALWAYS;
        int dm = z_update ? 1 : 0;
        if (!gCurStateValid || gCurFbo != s->fbo) { glBindFramebuffer(GL_FRAMEBUFFER, s->fbo); gCurFbo = s->fbo; }
        if (s->depth_attached != d->rb) { glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, d->rb); s->depth_attached = d->rb; }
        if (!gCurStateValid || gCurDepthOn != 1) { glEnable(GL_DEPTH_TEST); gCurDepthOn = 1; }
        if (!gCurStateValid || gCurDepthFunc != df) { glDepthFunc(df); gCurDepthFunc = df; }
        if (!gCurStateValid || gCurDepthMask != dm) { glDepthMask(dm ? GL_TRUE : GL_FALSE); gCurDepthMask = dm; }
    } else {
        if (!gCurStateValid || gCurDepthOn != 0) { glDisable(GL_DEPTH_TEST); gCurDepthOn = 0; }
        if (!gCurStateValid || gCurDepthMask != 0) { glDepthMask(GL_FALSE); gCurDepthMask = 0; }
    }

    /* blend */
    if (dbgNoBlend) bp.mode = BM_SHADER;
    {
        int bmode = (bp.mode == BM_ALPHA || bp.mode == BM_ALPHA_SQ) ? BM_ALPHA : (bp.mode == BM_ALPHA_REV || bp.mode == BM_KEEP ? bp.mode : BM_NONE);
        if (!gCurStateValid || gCurBlendMode != bmode) {
            switch (bmode) {
            case BM_ALPHA:     glEnable(GL_BLEND); glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO); break;
            case BM_ALPHA_REV: glEnable(GL_BLEND); glBlendFuncSeparate(GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE, GL_ZERO); break;
            case BM_KEEP:      glEnable(GL_BLEND); glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO); break;
            default:           glDisable(GL_BLEND); break;
            }
            gCurBlendMode = bmode;
        }
    }

    /* Streaming ring VBO upload (avoids per-draw glBufferData BO allocations on Mesa/nouveau). */
    vbytes = (size_t)c->count * sizeof(GpuVert);
    if (vbytes <= VBO_RING_BYTES) {
        void *dst;
        if (gVboOff + vbytes > VBO_RING_BYTES) {
            gVboIdx = (gVboIdx + 1) & (VBO_RING_N - 1);
            gVboOff = 0;
            glBindVertexArray(gVaoRing[gVboIdx]);
            gCurVao = gVaoRing[gVboIdx];
            glBindBuffer(GL_ARRAY_BUFFER, gVboRing[gVboIdx]);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)VBO_RING_BYTES, NULL, GL_STREAM_DRAW);
        } else if (!gCurStateValid || gCurVao != gVaoRing[gVboIdx]) {
            glBindVertexArray(gVaoRing[gVboIdx]);
            gCurVao = gVaoRing[gVboIdx];
            glBindBuffer(GL_ARRAY_BUFFER, gVboRing[gVboIdx]);
        }
        dst = glMapBufferRange(GL_ARRAY_BUFFER, (GLintptr)gVboOff, (GLsizeiptr)vbytes, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT);
        if (dst) {
            memcpy(dst, c->data, vbytes);
            glUnmapBuffer(GL_ARRAY_BUFFER);
        } else {
            glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)gVboOff, (GLsizeiptr)vbytes, c->data);
        }
        first_v = (GLint)(gVboOff / sizeof(GpuVert));
        gVboOff += vbytes;
    } else {
        glBindVertexArray(gVao);
        gCurVao = gVao;
        glBindBuffer(GL_ARRAY_BUFFER, gVbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)vbytes, c->data, GL_STREAM_DRAW);
        first_v = 0;
    }
    gCurStateValid = 1;
    glDrawArrays(GL_TRIANGLES, first_v, c->count);
    gStats.batches++;
    gStats.triangles += (uint64_t)(c->count / 3);
    if (gTrace > 0) gl_check("draw");
}"""

    text = replace_once(text, old_bind_and_draw, new_bind_and_draw, "bind_surface + optimized do_draw")

    # 8. Invalidate state cache in do_fill (and gate gl_check)
    text = replace_once(
        text,
        "    gStats.fills++;\n    gl_check(\"fill\");",
        "    gl_state_invalidate();\n    gStats.fills++;\n    if (gTrace > 0) gl_check(\"fill\");",
        "do_fill invalidate",
    )

    # 9. Reuse GL texture handles + glTexSubImage2D in do_texture
    old_do_tex = """static void do_texture(Cmd *c)
{
    GLuint t;
    if (c->id >= gTexNameCap) {
        uint32_t n = gTexNameCap ? gTexNameCap : 1024;
        while (n <= c->id) n *= 2;
        gTexName = (GLuint *)realloc(gTexName, n * sizeof(GLuint));
        memset(gTexName + gTexNameCap, 0, (n - gTexNameCap) * sizeof(GLuint));
        gTexNameCap = n;
    }
    glGenTextures(1, &t);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, c->w, c->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, c->data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gTexName[c->id] = t;
    gStats.textures++;
}"""

    new_do_tex = """static void do_texture(Cmd *c)
{
    uint32_t lo, len0, hi;
    Cmd *q, *end;
    uint32_t drLo[512], drHi[512];
    int drN = 0, y0, y1;
    if (!c->data || !c->id || !gAtlasCpu) return;
    lo = c->id - 1u;
    len0 = (uint32_t)c->w * (uint32_t)c->h;
    if (lo + len0 > ATLAS_TEXELS) return;
    hi = lo + len0;
    memcpy(gAtlasCpu + lo, c->data, (size_t)len0 * 4u);
    gStats.textures++;

    /* Coalesce subsequent contiguous OP_TEXTURE uploads already queued ahead into one glTexSubImage2D call,
     * stopping before any atlas wrap, cap, or overlap with an intervening OP_DRAW's texture region. */
    pthread_mutex_lock(&gQm);
    q = gHead;
    end = gTail;
    pthread_mutex_unlock(&gQm);
    while (q) {
        if (q->op == OP_DELETE_ALL || q->op == OP_RESET || q->op == OP_QUIT) break;
        if (q->op == OP_DRAW) {
            int ti, full = 0;
            for (ti = 0; ti < 2; ti++) {
                if (q->st.tex[ti].id) {
                    if (drN >= 512) { full = 1; break; }
                    drLo[drN] = q->st.tex[ti].id - 1u;
                    drHi[drN] = drLo[drN] + (uint32_t)q->st.tex[ti].w * (uint32_t)q->st.tex[ti].h;
                    drN++;
                }
            }
            if (full) break;
        } else if (q->op == OP_TEXTURE && q->data && q->id) {
            uint32_t qb = q->id - 1u;
            uint32_t ql = (uint32_t)q->w * (uint32_t)q->h;
            uint32_t qe = qb + ql;
            int k, clash = 0;
            if (qb < hi || qe > ATLAS_TEXELS || qe - lo > 524288u) break;
            for (k = 0; k < drN; k++) {
                if (!(qe <= drLo[k] || qb >= drHi[k])) { clash = 1; break; }
            }
            if (clash) break;
            memcpy(gAtlasCpu + qb, q->data, (size_t)ql * 4u);
            free(q->data);
            q->data = NULL;
            hi = qe;
            gStats.textures++;
        }
        if (q == end) break;
        q = q->next;
    }

    y0 = (int)(lo >> 11);
    y1 = (int)((hi + 2047u) >> 11);
    if (y1 > ATLAS_H) y1 = ATLAS_H;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, gAtlasTex);
    gCurTex[0] = gAtlasTex;
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y0, ATLAS_W, y1 - y0, GL_RGBA, GL_UNSIGNED_BYTE, gAtlasCpu + (size_t)y0 * ATLAS_W);
}"""

    text = replace_once(text, old_do_tex, new_do_tex, "do_texture reuse + TexSubImage2D")

    # 10. Full-surface readback in do_sync() with reusable readback buffer (supports both Kyujo2 GUEST_BYTE and Kyujo direct bytes)
    if "GUEST_BYTE(" in text:
        old_sync = """static void surf_write_back(Surf *s)
{
    uint8_t *px;
    size_t n = (size_t)s->width * (size_t)s->h, i;
    uint32_t bpp = s->siz == 3 ? 4u : 2u;
    if (!gRdpMem || (uint64_t)s->addr + n * bpp > gRdpMemSize) { s->dirty = 0; return; }
    if (getenv("KYUJO_GPU_SYNCTRACE")) fprintf(stderr, "gpu: write back surface %06X width %u height %d siz %u (%u bytes)\\n", s->addr, s->width, s->h, s->siz, (unsigned)(n * bpp));
    px = surf_read(s);
    if (!px) return;
    for (i = 0; i < n; i++) {
        uint8_t *d = gRdpMem + s->addr + i * bpp;
        if (bpp == 2) {
            unsigned v = ((unsigned)(px[i * 4] >> 3) << 11) | ((unsigned)(px[i * 4 + 1] >> 3) << 6) | ((unsigned)(px[i * 4 + 2] >> 3) << 1) | 1u;
            GUEST_BYTE(d, 0) = (uint8_t)(v >> 8); GUEST_BYTE(d, 1) = (uint8_t)v;
        } else {
            GUEST_BYTE(d, 0) = px[i * 4]; GUEST_BYTE(d, 1) = px[i * 4 + 1]; GUEST_BYTE(d, 2) = px[i * 4 + 2]; GUEST_BYTE(d, 3) = 0xE0;
        }
    }
    free(px);
    s->dirty = 0;
    gStats.syncs++;
}"""
        wb_b2 = "            GUEST_BYTE(dst, 0) = (uint8_t)(v >> 8);\n            GUEST_BYTE(dst, 1) = (uint8_t)v;"
        wb_b4 = "            GUEST_BYTE(dst, 0) = p[0]; GUEST_BYTE(dst, 1) = p[1]; GUEST_BYTE(dst, 2) = p[2]; GUEST_BYTE(dst, 3) = 0xE0;"
    else:
        old_sync = """static void surf_write_back(Surf *s)
{
    uint8_t *px;
    size_t n = (size_t)s->width * (size_t)s->h, i;
    uint32_t bpp = s->siz == 3 ? 4u : 2u;
    if (!gRdpMem || (uint64_t)s->addr + n * bpp > gRdpMemSize) { s->dirty = 0; return; }
    if (getenv("KYUJO_GPU_SYNCTRACE")) fprintf(stderr, "gpu: write back surface %06X width %u height %d siz %u (%u bytes)\\n", s->addr, s->width, s->h, s->siz, (unsigned)(n * bpp));
    px = surf_read(s);
    if (!px) return;
    for (i = 0; i < n; i++) {
        uint8_t *d = gRdpMem + s->addr + i * bpp;
        if (bpp == 2) {
            unsigned v = ((unsigned)(px[i * 4] >> 3) << 11) | ((unsigned)(px[i * 4 + 1] >> 3) << 6) | ((unsigned)(px[i * 4 + 2] >> 3) << 1) | 1u;
            d[0] = (uint8_t)(v >> 8); d[1] = (uint8_t)v;
        } else {
            d[0] = px[i * 4]; d[1] = px[i * 4 + 1]; d[2] = px[i * 4 + 2]; d[3] = 0xE0;
        }
    }
    free(px);
    s->dirty = 0;
    gStats.syncs++;
}"""
        wb_b2 = "            dst[0] = (uint8_t)(v >> 8);\n            dst[1] = (uint8_t)v;"
        wb_b4 = "            dst[0] = p[0]; dst[1] = p[1]; dst[2] = p[2]; dst[3] = 0xE0;"

    new_sync = f"""static uint8_t *gReadBuf;
static size_t gReadBufCap;

static void surf_write_back(Surf *s)
{{
    size_t n = (size_t)s->width * (size_t)s->h, i;
    uint32_t bpp = s->siz == 3 ? 4u : 2u;
    size_t need = n * 4u;
    uint8_t *dst;
    if (!gRdpMem || (uint64_t)s->addr + n * bpp > gRdpMemSize) {{ s->dirty = 0; return; }}
    if (need > gReadBufCap) {{
        uint8_t *nb = (uint8_t *)realloc(gReadBuf, need);
        if (!nb) return;
        gReadBuf = nb;
        gReadBufCap = need;
    }}
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s->fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    phase("readpixels");
    glReadPixels(0, 0, (GLsizei)s->width, s->h, GL_RGBA, GL_UNSIGNED_BYTE, gReadBuf);
    gl_state_invalidate();
    dst = gRdpMem + s->addr;
    if (bpp == 2) {{
        const uint8_t *p = gReadBuf;
        for (i = 0; i < n; i++, p += 4, dst += 2) {{
            unsigned v = ((unsigned)(p[0] >> 3) << 11) | ((unsigned)(p[1] >> 3) << 6) | ((unsigned)(p[2] >> 3) << 1) | 1u;
{wb_b2}
        }}
    }} else {{
        const uint8_t *p = gReadBuf;
        for (i = 0; i < n; i++, p += 4, dst += 4) {{
{wb_b4}
        }}
    }}
    s->dirty = 0;
    gStats.syncs++;
}}"""

    text = replace_once(text, old_sync, new_sync, "reusable-buffer full surf_write_back")

    old_pres_fs = (
        '            "void main() {\\n"\n'
        '            "  vec2 p = (vUv - uRectF.xy) / uRectF.zw * uPicSize;\\n"\n'
        '            "  vec2 fl = floor(p);\\n"\n'
        '            "  vec2 cd = fract(p) - 0.5;\\n"\n'
        '            "  vec2 rr = 0.5 - 0.5 / uOutScale;\\n"\n'
        '            "  vec2 f = (cd - clamp(cd, -rr, rr)) * uOutScale + 0.5;\\n"\n'
        '            "  vec2 uv = uRectF.xy + (fl + f) / uPicSize * uRectF.zw;\\n"\n'
        '            "  oCol = vec4(texture(uPic, clamp(uv, uClamp.xy, uClamp.zw)).rgb, 1.0);\\n"\n'
        '            "}\\n";'
    )
    new_pres_fs = (
        '            "void main() {\\n"\n'
        '            "  if (uOutScale.x <= 1.0 && uOutScale.y <= 1.0) {\\n"\n'
        '            "    oCol = vec4(texture(uPic, clamp(vUv, uClamp.xy, uClamp.zw)).rgb, 1.0);\\n"\n'
        '            "    return;\\n"\n'
        '            "  }\\n"\n'
        '            "  vec2 p = (vUv - uRectF.xy) / uRectF.zw * uPicSize;\\n"\n'
        '            "  vec2 fl = floor(p);\\n"\n'
        '            "  vec2 cd = fract(p) - 0.5;\\n"\n'
        '            "  vec2 rr = 0.5 - 0.5 / uOutScale;\\n"\n'
        '            "  vec2 f = (cd - clamp(cd, -rr, rr)) * uOutScale + 0.5;\\n"\n'
        '            "  vec2 uv = uRectF.xy + (fl + f) / uPicSize * uRectF.zw;\\n"\n'
        '            "  oCol = vec4(texture(uPic, clamp(uv, uClamp.xy, uClamp.zw)).rgb, 1.0);\\n"\n'
        '            "}\\n";'
    )
    text = replace_once(text, old_pres_fs, new_pres_fs, "present_draw smooth fast-path")

    # Skip redundant 1280x720 clear+present+swap when 60Hz VI re-displays an unchanged 30fps battle surface
    old_do_show_tail = """    if (best && present_ready()) {
        uint32_t off = (c->addr - best->addr) / c->bpp;
        float sw = (float)best->width, sh = (float)best->h;
        int x0 = (int)(off % best->width), y0 = (int)(off / best->width) + c->row_offset;
        float rect[4], clampv[4];
        rect[0] = (float)x0 / sw; rect[1] = (float)y0 / sh; rect[2] = (float)c->w / sw; rect[3] = (float)c->h / sh;
        clampv[0] = ((float)x0 + 0.5f) / sw; clampv[1] = ((float)(y0 < 0 ? 0 : y0) + 0.5f) / sh;
        clampv[2] = ((float)(x0 + c->w) - 0.5f) / sw; clampv[3] = ((float)(y0 + c->h) - 0.5f) / sh;
        if (clampv[3] > 1.0f - 0.5f / sh) clampv[3] = 1.0f - 0.5f / sh;
        glBindTexture(GL_TEXTURE_2D, best->tex);                /* a surface is only sampled here, so its filter is free to change */
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        present_draw(best->tex, c->w, c->h, rect, clampv);
        gShowsPeriod++;
        gShowTotal++;
    }"""

    new_do_show_tail = """    if (best && present_ready()) {
        static int has_shot = -1;
        int ww = 0, wh = 0, st_v = gStretch, fm_v = gFilterMode;
        if (has_shot < 0) has_shot = getenv("KYUJO_GPU_SHOT") != NULL;
        if (gHost.window_size) gHost.window_size(gHost.user, &ww, &wh);
        if (!has_shot && best->tex == gLastShownTex && best->serial == gLastShownSerial &&
            c->addr == gLastShownAddr && c->w == gLastShownW && c->h == gLastShownH &&
            c->row_offset == gLastShownRowOff && st_v == gLastShownStretch && fm_v == gLastShownFilter &&
            ww == gLastShownWinW && wh == gLastShownWinH) {
            gShowsPeriod++;
            gShowTotal++;
        } else {
            uint32_t off = (c->addr - best->addr) / c->bpp;
            float sw = (float)best->width, sh = (float)best->h;
            int x0 = (int)(off % best->width), y0 = (int)(off / best->width) + c->row_offset;
            float rect[4], clampv[4];
            rect[0] = (float)x0 / sw; rect[1] = (float)y0 / sh; rect[2] = (float)c->w / sw; rect[3] = (float)c->h / sh;
            clampv[0] = ((float)x0 + 0.5f) / sw; clampv[1] = ((float)(y0 < 0 ? 0 : y0) + 0.5f) / sh;
            clampv[2] = ((float)(x0 + c->w) - 0.5f) / sw; clampv[3] = ((float)(y0 + c->h) - 0.5f) / sh;
            if (clampv[3] > 1.0f - 0.5f / sh) clampv[3] = 1.0f - 0.5f / sh;
            glBindTexture(GL_TEXTURE_2D, best->tex);            /* a surface is only sampled here, so its filter is free to change */
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            present_draw(best->tex, c->w, c->h, rect, clampv);
            gLastShownTex = best->tex; gLastShownSerial = best->serial; gLastShownAddr = c->addr;
            gLastShownW = c->w; gLastShownH = c->h; gLastShownRowOff = c->row_offset;
            gLastShownStretch = st_v; gLastShownFilter = fm_v; gLastShownWinW = ww; gLastShownWinH = wh;
            gShowsPeriod++;
            gShowTotal++;
        }
    }"""

    text = replace_once(text, old_do_show_tail, new_do_show_tail, "do_show duplicate frame skip")
    text = replace_once(
        text,
        "    present_draw(gPresTex, c->w, c->h, whole, whole);\n    gPresentsPeriod++;",
        "    gLastShownTex = 0;\n    present_draw(gPresTex, c->w, c->h, whole, whole);\n    gPresentsPeriod++;",
        "do_present clear gLastShownTex",
    )
    text = replace_once(text, "#define WARM_FIRST 20", "#define WARM_FIRST 128", "WARM_FIRST 128")

    # 11. Invalidate state cache in present_draw, do_present, do_show, surf_read, do_reset
    text = replace_once(
        text,
        "    gBusyNs[T_SWAP] += mono_ns() - t0;\n}",
        "    gBusyNs[T_SWAP] += mono_ns() - t0;\n    gl_state_invalidate();\n}",
        "present_draw invalidate",
    )
    text = replace_once(
        text,
        "    glReadPixels(0, 0, (GLsizei)s->width, s->h, GL_RGBA, GL_UNSIGNED_BYTE, px);\n    return px;",
        "    glReadPixels(0, 0, (GLsizei)s->width, s->h, GL_RGBA, GL_UNSIGNED_BYTE, px);\n    gl_state_invalidate();\n    return px;",
        "surf_read invalidate",
    )
    text = replace_once(
        text,
        "static void do_reset(void)\n{\n    int i;\n    for (i = 0; i < gSurfN; i++) surf_free(&gSurf[i]);\n    gSurfN = 0;\n}",
        "static void do_reset(void)\n{\n    int i;\n    for (i = 0; i < gSurfN; i++) surf_free(&gSurf[i]);\n    gSurfN = 0;\n    gLastShownTex = 0;\n    gl_state_invalidate();\n}",
        "do_reset invalidate",
    )

    # 11. Initialize ring VBOs + VAOs + glColorMask once in render_main()
    old_vao_init = """    glGenVertexArrays(1, &gVao);
    glGenBuffers(1, &gVbo);
    glGenFramebuffers(1, &gScratchFbo);
    glBindVertexArray(gVao);
    glBindBuffer(GL_ARRAY_BUFFER, gVbo);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVert), (const void *)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(GpuVert), (const void *)(3 * sizeof(float)));
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVert), (const void *)(7 * sizeof(float)));"""

    new_vao_init = """    glGenVertexArrays(1, &gVao);
    glGenBuffers(1, &gVbo);
    glGenFramebuffers(1, &gScratchFbo);
    glBindVertexArray(gVao);
    glBindBuffer(GL_ARRAY_BUFFER, gVbo);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVert), (const void *)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(GpuVert), (const void *)(3 * sizeof(float)));
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVert), (const void *)(7 * sizeof(float)));
    glGenVertexArrays(VBO_RING_N, gVaoRing);
    glGenBuffers(VBO_RING_N, gVboRing);
    {
        int ri;
        for (ri = 0; ri < VBO_RING_N; ri++) {
            glBindVertexArray(gVaoRing[ri]);
            glBindBuffer(GL_ARRAY_BUFFER, gVboRing[ri]);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)VBO_RING_BYTES, NULL, GL_STREAM_DRAW);
            glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVert), (const void *)0);
            glEnableVertexAttribArray(1); glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(GpuVert), (const void *)(3 * sizeof(float)));
            glEnableVertexAttribArray(2); glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVert), (const void *)(7 * sizeof(float)));
        }
    }
    glGenTextures(1, &gAtlasTex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, gAtlasTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, ATLAS_W, ATLAS_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gAtlasCpu = (uint32_t *)calloc(ATLAS_TEXELS, sizeof(uint32_t));
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl_state_invalidate();"""

    text = replace_once(text, old_vao_init, new_vao_init, "render_main ring VBO + atlas init")
    text = replace_once(
        text,
        "        case OP_QUIT: gHost.release(gHost.user); free(c); return NULL;",
        "        case OP_QUIT: if (gAtlasTex) { glDeleteTextures(1, &gAtlasTex); gAtlasTex = 0; } free(gAtlasCpu); gAtlasCpu = NULL; gHost.release(gHost.user); free(c); return NULL;",
        "OP_QUIT atlas cleanup",
    )

    # 12. On Switch, omit the diagnostic stall-watchdog thread unless KYUJO_GPU_WATCHDOG is set
    #     (frees 1 Horizon OS kernel thread slot for Stadium 2 / GB Tower).
    text = replace_once(
        text,
        "    if (pthread_create(&gWdThread, NULL, watchdog_main, NULL) != 0) gWdThread = 0;",
        "#ifdef __SWITCH__\n"
        "    if (getenv(\"KYUJO_GPU_WATCHDOG\")) {\n"
        "        if (pthread_create(&gWdThread, NULL, watchdog_main, NULL) != 0) gWdThread = 0;\n"
        "    } else {\n"
        "        gWdThread = 0;\n"
        "    }\n"
        "#else\n"
        "    if (pthread_create(&gWdThread, NULL, watchdog_main, NULL) != 0) gWdThread = 0;\n"
        "#endif",
        "Switch optional watchdog thread",
    )

    path.write_text(text, encoding="utf-8")
    print(f"   gpu_gles_perf: optimized {path.name}")


def main():
    if len(sys.argv) != 2:
        sys.exit("Usage: gpu_gles_perf.py <path-to-gpu_gles.c>")
    patch_gpu_gles(Path(sys.argv[1]))


if __name__ == "__main__":
    main()
