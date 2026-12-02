/*
 * frank-carma: SETUP_FLOAT (the triangle's area, its vertices in Y
 * order, the edge gradients and the X intercepts of the edges) in single
 * precision, for fpsetup.c and pfpsetup.c. The x87 code (kept under #else
 * in both) runs on x86emu's software long doubles, which are software
 * doubles on the Cortex-M33.
 *
 * The results are those of the x87 code: the counts, the vertex order and
 * the direction are the same integer operations; the edge gradients and the
 * X intercepts are the same values in 16.16 fixed point, to a unit or so in
 * the last place: the x87 code adds 1.5 * 2^36 (fp_conv_d16, fconv_d16_*)
 * so that the low word of the double is the value rounded to 16.16, which
 * is frank_fixed16() here. The three gradients are three divides, where the
 * x87 code shares one, R = 1 / (dy1 dy2 dy3); the area's sign (the edge
 * direction) is computed with a fused multiply-add.
 *
 * FRANK_SETUP_PERSP: the variant of pfpsetup.c, which also keeps the
 * vertices (workspace.v0..v2, top_mid_bot_vertices) and has the direction
 * in work.tsl, not in workspace.flip (that keeps the flip table's bit).
 */
#ifndef FRANK_SETUP_FLOAT_H
#define FRANK_SETUP_FLOAT_H

#include <math.h>
#include <stdint.h>
#include <string.h>

static inline uint32_t frank_fixed16(float x) {
    float y = x * 65536.0f;
    if (y > -2147483520.0f && y < 2147483520.0f)
        return (uint32_t)(int32_t)(y >= 0.0f ? y + 0.5f : y - 0.5f);
    return (uint32_t)(int64_t)y;
}

/* floor of a positive float as the x87 code does it, with integer operations */
static inline uint32_t frank_float_floor(float f) {
    union { float f; uint32_t u; } b = { f };
    uint32_t sh = ((((127u + 23u) << 23) | 0x07fffffu) - b.u) >> 23;
    return ((b.u & 0x007fffffu) | (1u << 23)) >> (sh & 31);
}

static inline uint32_t frank_float_bits(float f) {
    union { float f; uint32_t u; } b = { f };
    return b.u;
}

#define FRANK_SETUP_STORE_F(dst, val) do { float _v = (val); memcpy(&(dst), &_v, 4); } while (0)

#endif

static inline __attribute__((always_inline)) int
#if FRANK_SETUP_PERSP
frank_setup_float_persp
#else
frank_setup_float
#endif
(brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    const float x0 = v0->comp_f[C_SX], y0 = v0->comp_f[C_SY];
    const float dx1 = v1->comp_f[C_SX] - x0, dx2 = v2->comp_f[C_SX] - x0;
    const float dy1 = v1->comp_f[C_SY] - y0, dy2 = v2->comp_f[C_SY] - y0;
    const float a = 1.0f / fmaf(dx1, dy2, -(dx2 * dy1));

#if FRANK_SETUP_PERSP
    workspace.v0 = v0;
    workspace.v1 = v1;
    workspace.v2 = v2;
#endif
    /* the order of the vertices in Y: the compares of the float bits */
    const uint32_t b0 = frank_float_bits(y0), b1 = frank_float_bits(v1->comp_f[C_SY]),
                   b2 = frank_float_bits(v2->comp_f[C_SY]);
    const uint32_t order = (uint32_t)(b1 < b0) << 2 | (uint32_t)(b2 < b0) << 1 | (uint32_t)(b2 < b1);
    brp_vertex *const vt = workspace.v0_array[sort_table_0[order]];
    brp_vertex *const vm = workspace.v0_array[sort_table_1[order]];
    brp_vertex *const vb = workspace.v0_array[sort_table_2[order]];
    workspace.flip = flip_table[order];

    const float xt = vt->comp_f[C_SX], yt = vt->comp_f[C_SY];
    const float xm = vm->comp_f[C_SX], ym = vm->comp_f[C_SY];
    const float xb = vb->comp_f[C_SX], yb = vb->comp_f[C_SY];
    uint32_t y_t = frank_float_floor(yt), y_m = frank_float_floor(ym);
    const uint32_t y_b = frank_float_floor(yb);
    float dsy1 = ym - yt, dsy2 = yb - ym;
    if (y_t == y_m) {
        if (y_t == y_b) {
            workspace.topCount = -1;
            workspace.bottomCount = -1;
            eax.ptr_v = vt;
            ebx.ptr_v = vm;
            edx.ptr_v = vb;
            return FPSETUP_EMPTY_TRIANGLE;
        }
        dsy1 = 1.0f;
    } else if (y_m == y_b) {
        dsy2 = 1.0f;
    }
    const float dsy3 = yb - yt;

    FRANK_SETUP_STORE_F(workspace.iarea, a);
    FRANK_SETUP_STORE_F(workspace.dx1_a, dx1 * a);
    FRANK_SETUP_STORE_F(workspace.dy2_a, dy2 * a);
    FRANK_SETUP_STORE_F(workspace.dx2_a, dx2 * a);
    FRANK_SETUP_STORE_F(workspace.dy1_a, dy1 * a);

    /* the edges' direction (left to right or right to left) */
    const uint32_t dir = (flip_table[order] ^ frank_float_bits(a)) >> 31;
#if FRANK_SETUP_PERSP
    top_mid_bot_vertices[0] = vt;
    top_mid_bot_vertices[1] = vm;
    top_mid_bot_vertices[2] = vb;
    work.tsl.direction = (int32_t)dir;
#else
    workspace.flip = dir;
#endif

    /* the edge gradients: top to middle, top to bottom (major), middle to bottom */
    const float g1 = (xm - xt) / dsy1;
    const float gm = (xb - xt) / dsy3;
    const float g2 = (xb - xm) / dsy2;

    /* the counts */
    y_t++;
    workspace.t_y = y_t;
    workspace.topCount = (int32_t)(y_m - y_t);
    y_m++;
    workspace.bottomCount = (int32_t)(y_b - y_m);

    /* the X intercepts with the top and middle scanlines */
    const float t_dy = (float)(int32_t)y_t - yt;
    const float m_dy = (float)(int32_t)y_m - ym;
    FRANK_SETUP_STORE_F(workspace.t_dy, t_dy);
    const uint32_t fxt = frank_fixed16(xt);
    const uint32_t d_x1 = frank_fixed16(g1), d_xm = frank_fixed16(gm), d_x2 = frank_fixed16(g2);
    workspace.x1 = fxt + frank_fixed16(t_dy * g1) + (dir ? 0x10000u : 0);
    workspace.xm = fxt + frank_fixed16(t_dy * gm) + (dir ? 0 : 0x10000u);
    workspace.x2 = frank_fixed16(xm) + frank_fixed16(m_dy * g2) + (dir ? 0x10000u : 0);
    workspace.d_x1 = d_x1;
    workspace.d_xm = d_xm;
    workspace.d_x2 = d_x2;

    /* the start's X offset, the X steps of the major edge */
    const int32_t t_x = (int32_t)workspace.xm >> 16;
    const int32_t xstep = (int32_t)d_xm >> 16;
    FRANK_SETUP_STORE_F(workspace.t_dx, (float)t_x - xt);
    FRANK_SETUP_STORE_F(workspace.xstep_0, (float)xstep);
    FRANK_SETUP_STORE_F(workspace.xstep_1, (float)(xstep + 1));

    /* the registers as the x87 code leaves them */
    eax.ptr_v = vt;
    ebx.ptr_v = workspace.v0;
    ecx.ptr_v = workspace.v1;
    edx.ptr_v = workspace.v2;
    esi.v = d_x1;
    edi.v = d_x2;
    ebp.v = y_t;
    return FPSETUP_SUCCESS;
}
