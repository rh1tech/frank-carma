/*
 * frank-carma: the power-of-2 textured z-buffered spans
 * (DRAW_ZT_I8_D16_POW2, zb8p2unl.c; DRAW_ZTI_I8_D16_POW2, zb8p2lit.c) as
 * plain C: the same arithmetic as the translated assembly (the 16.16 values,
 * z kept "rotated" with its fraction in the high half and the carry added
 * back in, the y steps picked by the carry of the major edge's fraction),
 * with every value in a local, so that the per-pixel loop stays in
 * registers. Included by the two files with FRANK_LIT 0 or 1.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* the rows this core draws (fti8pizp.c, pentprim/frank_queue.c) */
extern int frank_row_filter;

static inline __attribute__((always_inline)) uint32_t frank_rot16(uint32_t x) {
    return (x >> 16) | (x << 16);
}

/* z (rotated) += dz with the carry of the add added in (DIR_F), or -= dz
 * with the borrow taken off (DIR_B) */
static inline __attribute__((always_inline)) uint32_t frank_step_z(uint32_t z, uint32_t dz, int dirn) {
    if (dirn == DIR_F) {
        uint32_t s = z + dz;
        return s + (s < dz);
    } else {
        uint32_t s = z - dz;
        return s - (z < dz);
    }
}

static inline __attribute__((always_inline)) void FRANK_DRAW_POW2(uint32_t *minorX, uint32_t *d_minorX, int dirn,
                                                                 int32_t *halfCount, int pow2, int lit) {
    int32_t count = *halfCount;
    if (count < 0)
        return;

    const uint32_t mask = (1u << pow2) - 1;
    const uint32_t vmask = mask << pow2;
    const uint32_t vshift = 16 - pow2;
    const uint8_t *const tex = (const uint8_t *)work.texture.base;
    const uint8_t *const shade = (const uint8_t *)work.shade_table;
    uint8_t *const colour = (uint8_t *)work.colour.base;
    uint8_t *const depth = (uint8_t *)work.depth.base;
    const int32_t cstride = work.colour.stride_b, dstride = work.depth.stride_b;

    uint32_t minor = *minorX;
    const uint32_t dminor = *d_minorX;
    uint32_t xm = workspace.xm, xm_f = workspace.xm_f;
    const uint32_t dxm = workspace.d_xm, dxm_f = workspace.d_xm_f;
    uint32_t s_z = workspace.s_z, s_i = workspace.s_i, s_u = workspace.s_u, s_v = workspace.s_v;
    const uint32_t dzx = workspace.d_z_x, dix = workspace.d_i_x, dux = workspace.d_u_x, dvx = workspace.d_v_x;
    /* the y steps: [0] without the carry, [-2] with it (the _1 values) */
    const uint32_t *const dzy = (const uint32_t *)&workspace.d_z_y_0;
    const uint32_t *const diy = (const uint32_t *)&workspace.d_i_y_0;
    const uint32_t *const duy = (const uint32_t *)&workspace.d_u_y_0;
    const uint32_t *const dvy = (const uint32_t *)&workspace.d_v_y_0;
    uint32_t scan = workspace.scanAddress, dep = workspace.depthAddress;
    uint32_t c_i = s_i, c_u = s_u, c_v = s_v;

    for (;;) {
        int32_t x0 = (int32_t)(minor >> 16);
        int32_t n = (int32_t)(xm >> 16) - x0;
        const int filter = frank_row_filter;
        if (!((dirn == DIR_F && n > 0) || (dirn == DIR_B && n < 0)) &&
            !(filter >= 0 && ((scan / (uint32_t)cstride ^ (uint32_t)filter) & 1))) {
            uint8_t *crow = colour + scan + x0;
            uint16_t *drow = (uint16_t *)(depth + dep + 2 * x0);
            uint32_t z = frank_rot16(s_z);
            uint32_t u = s_u, v = s_v, i = s_i;
            int32_t idx = n;
            for (;;) {
                uint16_t zi = (uint16_t)z;
                if (lit) {
                    uint32_t t = tex[((u >> 16) & mask) | ((v >> vshift) & vmask)];
                    if (zi <= drow[idx] && t != 0) {
                        drow[idx] = zi;
                        crow[idx] = shade[t | (((i >> 16) & 0xff) << 8)];
                    }
                } else if (zi <= drow[idx]) {
                    uint32_t t = tex[((u >> 16) & mask) | ((v >> vshift) & vmask)];
                    if (t != 0) {
                        drow[idx] = zi;
                        crow[idx] = (uint8_t)t;
                    }
                }
                z = frank_step_z(z, dzx, dirn);
                if (dirn == DIR_F) {
                    if (lit)
                        i += dix;
                    v += dvx;
                    u += dux;
                    if (++idx > 0)
                        break;
                } else {
                    if (lit)
                        i -= dix;
                    v -= dvx;
                    u -= dux;
                    if (--idx < 0)
                        break;
                }
            }
            c_i = i;
            c_u = u;
            c_v = v;
        }
        /* the next line */
        uint32_t f = xm_f + dxm_f;
        int k = f < dxm_f ? -2 : 0; /* the carry: the _1 steps */
        xm_f = f;
        if (lit)
            s_i += diy[k];
        s_z += dzy[k];
        s_u += duy[k];
        s_v += dvy[k];
        c_i = s_i;
        c_u = s_u;
        c_v = s_v;
        dep += dstride;
        scan += cstride;
        minor += dminor;
        xm += dxm;
        if (--count < 0)
            break;
    }

    *minorX = minor;
    *halfCount = count;
    workspace.xm = xm;
    workspace.xm_f = xm_f;
    workspace.s_z = s_z;
    workspace.s_u = s_u;
    workspace.s_v = s_v;
    workspace.c_u = c_u;
    workspace.c_v = c_v;
    if (lit) {
        workspace.s_i = s_i;
        workspace.c_i = c_i;
    }
    workspace.scanAddress = scan;
    workspace.depthAddress = dep;
}
