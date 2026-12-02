#include "brender.h"
#include "priminfo.h"
#include "pfpsetup.h"
#include "work.h"
#include "x86emu.h"
#include "common.h"
#include "fpwork.h"
#include <stdio.h>

#define work_main_i				workspace.xm
#define work_main_d_i			workspace.d_xm
#define work_main_y				workspace.t_y

#define work_top_count			workspace.topCount
#define work_top_i				workspace.x1
#define work_top_d_i			workspace.d_x1

#define work_bot_count			workspace.bottomCount
#define work_bot_i				workspace.x2
#define work_bot_d_i			workspace.d_x2

#define work_pz_current			workspace.s_z
#define work_pz_grad_x			workspace.d_z_x
#define work_pz_d_nocarry		workspace.d_z_y_0
#define work_pz_d_carry			workspace.d_z_y_1

#define work_pi_current			workspace.s_i
#define work_pi_grad_x			workspace.d_i_x
#define work_pi_d_nocarry		workspace.d_i_y_0
#define work_pi_d_carry			workspace.d_i_y_1

// The version of BRender shipped with Carmageddon disabled perspective cheating for blended triangles
// BRender v1.3.2 has perspective cheating enabled except for fogged triangles
#define ENABLE_PERSPECTIVE_CHEAT_FOR_BLEND 0

// non-perspective if following cheat mode
void BR_ASM_CALL TriangleRender_ZT_I8_D16_POW2(brp_block *block, int pow2, int skip_setup, brp_vertex* v0, brp_vertex* v1, brp_vertex* v2);
void BR_ASM_CALL TriangleRender_ZTB_I8_D16_POW2(brp_block *block, int pow2, int skip_setup, brp_vertex* v0, brp_vertex* v1, brp_vertex* v2);
void BR_ASM_CALL TriangleRender_ZTI_I8_D16_POW2(brp_block *block, int pow2, int skip_setup, brp_vertex* v0, brp_vertex* v1, brp_vertex* v2);

#ifdef FRANK_CARMA
/* frank-carma: the rows this core draws when two share a triangle
 * (pentprim/frank_queue.c): -1 all, 0 the even ones, 1 the odd ones. Each
 * core has its own (core 0's copy of this object: c0_frank_row_filter). */
int frank_row_filter = -1;
#endif

typedef struct tSize_specific_params {
    int pre;
    int incu;
    int decu;
    int incv;
    int decv;
    int post1;
    int post2;
} tSize_specific_params;

enum tScan_direction {
    eScan_direction_i,
    eScan_direction_d,
    eScan_direction_b,
};

enum tTrapezium_size {
    eTrapezium_size_32x32,
    eTrapezium_size_64x64,
    eTrapezium_size_128x128,
    eTrapezium_size_256x256,
};

// 	<>,\
// 	<inc al>,<dec al>,<inc ah>,<dec ah>,\
// 	<>,<>
// TrapeziumRender_ZPT_I8_D16 256,b,\
// 	<>,\
// 	<inc al>,<dec al>,<inc ah>,<dec ah>,\
// 	<>,<>

tSize_specific_params size_specific_params[] = {
    // 32x32
    { .pre = 3, .incu = 8, .decu = 8, .incv = 1, .decv = 1, .post1 = 3, .post2 = 0x03ff },
    // 64x64
    { .pre = 2, .incu = 4, .decu = 4, .incv = 1, .decv = 1, .post1 = 2, .post2 = 0x0fff },
    // 128x128
    { .pre = 1, .incu = 2, .decu = 2, .incv = 1, .decv = 1, .post1 = 2, .post2 = 0x3fff },
    // 256x256
    { .pre = 0, .incu = 1, .decu = 1, .incv = 1, .decv = 1, .post1 = 0, .post2 = 0xffffffff },
};

#if defined(FRANK_CARMA) && !defined(FRANK_ZPT_X86)
/*
 * frank-carma: the perspective span in plain C, the same arithmetic
 * as the translated assembly below (ScanlineRender_ZPT_I8_D16_x86): u and v
 * are a texel offset (bytes of src, stepped by incu/decu, incv/decv) and an
 * error numerator against the shared denominator, which moves them a texel
 * at a time; z is rotated (the fraction in the high half) with the carry
 * added back in. In locals, so that the loop stays in registers; the scan
 * state left in work.tsl is not used after a span (the trapezium sets it
 * again for each row).
 */
/*
 * frank-carma: the perspective span subdivided (as Quake draws its
 * spans): the texel is exact every FRANK_ZPT_BLOCK pixels, one divide,
 * and steps linearly in 16.16 in between; the exact span (below) does an
 * error numerator and a carry loop for u and v at every pixel. u and v are
 * floor(pu/pq) and floor(pv/pq) texels from the span's first texel (all the
 * exact span's u, v directions are that); the texture is W x W, W = 256 >>
 * pre, and src = v W + u. "zptsub" switches back to the exact span.
 */
int frank_zpt_sub = 1;
#define FRANK_ZPT_BLOCK 16
static inline __attribute__((always_inline)) void ScanlineRender_ZPT_sub(int dirn, const tSize_specific_params *sp) {
    const int lw = 8 - sp->pre;
    const uint32_t wm = (1u << lw) - 1;
    const uint8_t *const tex = (const uint8_t *)work.texture.base;
    const uint32_t src = work.tsl.source;
    uint8_t *dest = (uint8_t *)work.tsl.start;
    const uint8_t *const end = (const uint8_t *)work.tsl.end;
    uint16_t *zd = (uint16_t *)work.tsl.zstart;
    uint32_t z = ((uint32_t)work_pz_current >> 16) | ((uint32_t)work_pz_current << 16);
    const uint32_t dz = work.tsl.dz;
    int n = (dirn == DIR_F ? (int)(end - dest) : (int)(dest - end)) + 1;
    float q = (float)(int32_t)work.pq.current, dq = (float)(int32_t)work.pq.grad_x;
    float pu = (float)(int32_t)work.pu.current, du = (float)(int32_t)work.pu.grad_x;
    float pv = (float)(int32_t)work.pv.current, dv = (float)(int32_t)work.pv.grad_x;
    if (dirn == DIR_B) {
        dq = -dq;
        du = -du;
        dv = -dv;
    }
    /* in 16.16, with 1024 texels added (positive for the conversion) */
    const float bu = (float)(src & wm) + 1024.0f, bv = (float)((src >> lw) & wm) + 1024.0f;
    float iq = 1.0f / q;
    int32_t u = (int32_t)((pu * iq + bu) * 65536.0f), v = (int32_t)((pv * iq + bv) * 65536.0f);
    if (n < 1)
        n = 1;
    while (n > 0) {
        int m = n < FRANK_ZPT_BLOCK ? n : FRANK_ZPT_BLOCK;
        /* the next block's first pixel, or this span's last */
        const int ahead = n > m ? m : m - 1;
        int32_t u1 = u, v1 = v, su = 0, sv = 0;
        if (ahead > 0) {
            q += dq * (float)ahead;
            pu += du * (float)ahead;
            pv += dv * (float)ahead;
            iq = 1.0f / q;
            u1 = (int32_t)((pu * iq + bu) * 65536.0f);
            v1 = (int32_t)((pv * iq + bv) * 65536.0f);
            if (ahead == FRANK_ZPT_BLOCK) {
                su = (u1 - u) >> 4;
                sv = (v1 - v) >> 4;
            } else {
                su = (u1 - u) / ahead;
                sv = (v1 - v) / ahead;
            }
        }
        n -= m;
        do {
            const uint8_t t = tex[((((uint32_t)v >> 16) & wm) << lw) | (((uint32_t)u >> 16) & wm)];
            if ((uint16_t)z <= *zd && t != 0) {
                *zd = (uint16_t)z;
                *dest = t;
            }
            if (dirn == DIR_F) {
                dest++;
                zd++;
                uint32_t s2 = z + dz;
                z = s2 + (s2 < dz);
            } else {
                dest--;
                zd--;
                uint32_t s2 = z - dz;
                z = s2 - (z < dz);
            }
            u += su;
            v += sv;
        } while (--m);
        u = u1;
        v = v1;
    }
}
static void __attribute__((noipa)) ScanlineRender_ZPT_sub_F(const tSize_specific_params *sp) {
    ScanlineRender_ZPT_sub(DIR_F, sp);
}
static void __attribute__((noipa)) ScanlineRender_ZPT_sub_B(const tSize_specific_params *sp) {
    ScanlineRender_ZPT_sub(DIR_B, sp);
}

#define FRANK_SETL(src, l) (((src) & ~0xffu) | ((l) & 0xffu))
#define FRANK_SETH(src, h) (((src) & ~0xff00u) | (((h) & 0xffu) << 8))
static inline __attribute__((always_inline)) void ScanlineRender_ZPT_I8_D16(int dirn, tSize_specific_params *sized_params, int udirn, int vdirn, tFog_enabled fogging, tBlend_enabled blend) {
    (void)fogging;
    (void)blend;
    if (frank_row_filter >= 0 && (((uint32_t)workspace.scanAddress / (uint32_t)work.colour.stride_b ^ (uint32_t)frank_row_filter) & 1))
        return;
    if (frank_zpt_sub) {
        if (dirn == DIR_F)
            ScanlineRender_ZPT_sub_F(sized_params);
        else
            ScanlineRender_ZPT_sub_B(sized_params);
        return;
    }
    const uint32_t pre = sized_params->pre, post1 = sized_params->post1, post2 = sized_params->post2;
    const uint32_t incu = sized_params->incu, decu = sized_params->decu;
    const uint32_t incv = sized_params->incv, decv = sized_params->decv;
    uint32_t un = work.pu.current, du = work.pu.grad_x;
    uint32_t vn = work.pv.current, dv = work.pv.grad_x;
    if (udirn == eScan_direction_i) {
        un -= work.pq.current;
        du -= work.pq.grad_x;
    }
    if (vdirn == eScan_direction_i) {
        vn -= work.pq.current;
        dv -= work.pq.grad_x;
    }
    const uint8_t *const tex = (const uint8_t *)work.texture.base;
    uint32_t src = work.tsl.source;
    uint8_t *dest = (uint8_t *)work.tsl.start;
    const uint8_t *const end = (const uint8_t *)work.tsl.end;
    uint16_t *zd = (uint16_t *)work.tsl.zstart;
    uint32_t z = ((uint32_t)work_pz_current >> 16) | ((uint32_t)work_pz_current << 16);
    const uint32_t dz = work.tsl.dz;
    uint32_t den = work.pq.current;
    const uint32_t dden = work.tsl.ddenominator;

    for (;;) {
        uint8_t t = tex[src];
        if ((uint16_t)z <= *zd && t != 0) {
            *zd = (uint16_t)z;
            *dest = t;
        }
        src <<= pre;
        if (dirn == DIR_F) {
            dest++;
            zd++;
            if (dest > end)
                return;
            uint32_t s2 = z + dz;
            z = s2 + (s2 < dz);
            den += dden;
            un += du;
        } else {
            dest--;
            zd--;
            if (dest < end)
                return;
            uint32_t s2 = z - dz;
            z = s2 - (z < dz);
            den -= dden;
            un -= du;
        }

        /* u */
        if (udirn == eScan_direction_b) {
            if ((int32_t)un < 0) {
                do {
                    src = FRANK_SETL(src, src - decu);
                    du += dden;
                    un += den;
                } while ((int32_t)un < 0);
            } else if ((int32_t)un >= (int32_t)den) {
                do {
                    src = FRANK_SETL(src, src + incu);
                    du -= dden;
                    un -= den;
                } while ((int32_t)un >= (int32_t)den);
            }
        } else if (udirn == eScan_direction_i) {
            if ((int32_t)un >= 0) {
                do {
                    src = FRANK_SETL(src, src + incu);
                    du -= dden;
                    un -= den;
                } while ((int32_t)un >= 0);
            }
        } else { /* d */
            if ((int32_t)un < 0) {
                uint32_t carry;
                do {
                    src = FRANK_SETL(src, src - decu);
                    du += dden;
                    un += den;
                    carry = un < den;
                } while (!carry);
            }
        }

        /* v (dirn applies to the numerator step) */
        if (dirn == DIR_F)
            vn += dv;
        else
            vn -= dv;
        if (vdirn == eScan_direction_b) {
            if ((int32_t)vn < 0) {
                do {
                    src = FRANK_SETH(src, (src >> 8) - decv);
                    dv += dden;
                    vn += den;
                } while ((int32_t)vn < 0);
            } else if ((int32_t)vn >= (int32_t)den) {
                do {
                    src = FRANK_SETH(src, (src >> 8) + incv);
                    dv -= dden;
                    vn -= den;
                } while ((int32_t)vn >= (int32_t)den);
            }
        } else if (vdirn == eScan_direction_i) {
            if ((int32_t)vn >= 0) {
                do {
                    src = FRANK_SETH(src, (src >> 8) + incv);
                    dv -= dden;
                    vn -= den;
                } while ((int32_t)vn >= 0);
            }
        } else { /* d */
            if ((int32_t)vn < 0) {
                uint32_t carry;
                do {
                    src = FRANK_SETH(src, (src >> 8) - decv);
                    dv += dden;
                    vn += den;
                    carry = vn < den;
                } while (!carry);
            }
        }

        src >>= post1;
        src &= post2;
    }
}
#define ScanlineRender_ZPT_I8_D16 ScanlineRender_ZPT_I8_D16_x86
#endif

static inline __attribute__((always_inline)) void ScanlineRender_ZPT_I8_D16(int dirn, tSize_specific_params *sized_params, int udirn, int vdirn, tFog_enabled fogging, tBlend_enabled blend) {
#ifdef FRANK_CARMA
    // frank-carma: the "registers", the flags and the scan state as
    // locals (the globals of x86emu.c and work.tsl), so that they live in
    // registers and are not reloaded after each byte stored; written back
    // on return (the callers reload the registers they use)
    x86_reg eax, ebx, ecx, edx, esi, edi, ebp;
    struct {
        uint32_t cf;
        uint32_t x86_swap;
    } x86_state = { 0, 0 };
    /* a row the other core draws (nothing after the span reads what it
     * leaves in work.tsl) */
    if (frank_row_filter >= 0 && (((uint32_t)workspace.scanAddress / (uint32_t)work.colour.stride_b ^ (uint32_t)frank_row_filter) & 1))
        return;
    struct perspective_scan tsl = work.tsl;
    const tSize_specific_params sp = *sized_params;
#else
#define tsl work.tsl
#define sp (*sized_params)
#endif
    // ; Make temporary copies of parameters that change
	// ;

    // mov		edx,work.pu.current
    edx.v = work.pu.current;
    // mov		esi,work.pu.grad_x
    esi.v = work.pu.grad_x;

    if (udirn == eScan_direction_i) {
        // mov		ebx,work.pq.current
        ebx.v = work.pq.current;
        // mov		ecx,work.pq.grad_x
        ecx.v = work.pq.grad_x;
        // sub		edx,ebx				; Move error into the range -1..0
        edx.v -= ebx.v;
        // sub		esi,ecx
        esi.v -= ecx.v;
    }

     // mov		ebp,work.pv.current
    ebp.v = work.pv.current;
    // mov		edi,work.pv.grad_x
    edi.v = work.pv.grad_x;

    // ifidni <vdirn>,<i>
    if (vdirn == eScan_direction_i) {
        // ifdifi <udirn>,<i>
        if (udirn != eScan_direction_i) {
            // mov		ebx,work.pq.current
            ebx.v = work.pq.current;
            // mov		ecx,work.pq.grad_x
            ecx.v = work.pq.grad_x;
        }

        // sub		ebp,ebx				; Move error into the range -1..0
        ebp.v -= ebx.v;
        // sub		edi,ecx
        edi.v -= ecx.v;

    }

    // mov		tsl.u_numerator, edx
    tsl.u_numerator = edx.v;
    // mov		tsl.du_numerator, esi
    tsl.du_numerator = esi.v;
    // mov		tsl.v_numerator, ebp
    tsl.v_numerator = ebp.v;
    // mov		tsl.dv_numerator, edi
    tsl.dv_numerator = edi.v;
    // mov		esi,work.texture.base
    esi.ptr_v = work.texture.base;
    // mov		eax,tsl.source
    eax.v = tsl.source;
    // mov		edi,tsl.start
    edi.ptr_v = tsl.start;
    // mov		ebp,tsl.zstart
    ebp.ptr_v = tsl.zstart;
    // mov		ebx,work_pz_current
    ebx.v = work_pz_current;
    // mov		edx,work.pq.current
    edx.v = work.pq.current;
    // ror		ebx,16					; Swap z words
    ROR16(ebx);
    // mov		tsl.denominator,edx
    tsl.denominator = edx.v;
    // mov		tsl.z,ebx
    tsl.z = ebx.v;
    // mov		tsl.dest,edi
    tsl.dest = edi.ptr_v;

next_pixel:
	// ; Texel fetch and store section
	// ;
	// ; eax = source offset
	// ; ebx = new z value
	// ; ecx = texel
	// ; edx = old z value, shade table
	// ; esi = texture base
	// ; edi = dest
	// ; ebp = zdest

	// ; Perform z buffer test and get texel
	// ;

    // mov		dl,[ebp]
    edx.short_low = *ebp.ptr_16;
    // mov		cl,[eax+esi]
    ecx.l = esi.ptr_8[eax.v];

    // mov		dh,[ebp+1]
    // no-op - already read both depth bytes
    // mov		edi,tsl.dest
    edi.ptr_8 = (uint8_t*)tsl.dest;

    // cmp		bx,dx
    // ja		nodraw
    if (ebx.short_low > edx.short_low) {
        goto nodraw;
    }

	// ; Test for transparency
	// ;
    // test	cl,cl
    // jz		nodraw
    if (ecx.l == 0) {
        goto nodraw;
    }

    // ifidni <fogging>,<F>
    if (fogging == eFog_yes) {
        // ifidni <blend>,<B>
        if (blend == eBlend_yes) {
            // ; Look texel up in fog table + blend table, store texel
            // not implemented
            BrAbort();
        } else {
            // ; Look texel up in fog table, store texel and z
            // not implemented
            BrAbort();
        }
    } else if (blend == eBlend_yes) {
        // ; Look texel up in blend table, store texel
        // ;
        // and     ecx,0ffh
        ecx.v &= 0xff;
        // mov     edx,work.blend_table
        edx.ptr_8 = work.blend_table;
        // mov     ch,[edi]
        ecx.h = *edi.ptr_8;
        // ;AGI stall
        // mov     cl,[edx+ecx]
        ecx.l = edx.ptr_8[ecx.v];
        // mov     [edi],cl
        *edi.ptr_8 = ecx.l;

    } else {
        // ; Store texel and z
	    // ;
        // mov     [ebp],bx
        *ebp.ptr_16 = ebx.short_low;
        // mov     [edi],cl
        *edi.ptr_8 = ecx.l;
    }

nodraw:

	// ; Linear interpolation section
	// ;
	// ; eax =
	// ; ebx = z
	// ; ecx = dz
	// ; edx =
	// ; esi =
	// ; edi = dest
	// ; ebp = zdest

	// ; Prepare source offset for modification
	// ;

    // pre
    eax.v <<= sp.pre;
    // mov		ecx,tsl._end
    ecx.ptr_v = tsl.end;
    // ; Update destinations and check for end of scan
    // ;
    // inc_&dirn	edi
    INC_D(edi.ptr_8, dirn);
    // add_&dirn	ebp,2
    ADD_D(ebp.ptr_8, 2, dirn);

    // cmp		edi,ecx
    // jg_&dirn    ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_done
    if (dirn == DIR_F && edi.v > ecx.v || dirn == DIR_B && edi.v < ecx.v) {
        { work.tsl = tsl; return; }
    }

    // ; Interpolate z
    // ;
    // mov		ecx,tsl.dz
    ecx.v = tsl.dz;
    // mov		tsl.dest,edi
    tsl.dest = edi.ptr_v;
    // add_&dirn	ebx,ecx
    ADD_SET_CF_D(ebx.v, ecx.v, dirn);
    // mov		tsl.zdest,ebp
    tsl.zdest = ebp.ptr_v;
    // adc_&dirn	ebx,0		; carry into integer part of z
    ADC_D(ebx.v, 0, dirn);

    // ; Perspective interpolation section
	// ;
	// ; eax = source offset
	// ; ebx = u
	// ; ecx = v
	// ; edx = q
	// ; esi =
	// ; edi = du,dv
	// ; ebp = dq
	// ;

    // mov		edx,tsl.denominator
    edx.v = tsl.denominator;
    // mov		tsl.z,ebx
    tsl.z = ebx.v;
    // mov		ebp,tsl.ddenominator
    ebp.v = tsl.ddenominator;
    // mov		ebx,tsl.u_numerator
    ebx.v = tsl.u_numerator;
    // mov		edi,tsl.du_numerator
    edi.v = tsl.du_numerator;
    // ; Interpolate u numerator and denominator
    // ;
    // add_&dirn	edx,ebp
    ADD_D(edx.v, ebp.v, dirn);
    // add_&dirn	ebx,edi
    ADD_D(ebx.v, edi.v, dirn);
    // mov		ecx,tsl.v_numerator
    ecx.v = tsl.v_numerator;

    // ifidni <udirn>,<b>
    if (udirn == eScan_direction_b) {

        // ; Check for u error going outside range 0..1
        // ;
        // jge		nodecu
        if (ebx.int_val >= 0) {
            goto nodecu;
        }
        // ; Adjust u downward
        // ;
deculoop:
        // decu
        eax.l -= sp.decu;
        // add		edi,ebp
        edi.v += ebp.v;
        // add		ebx,edx
        ebx.v += edx.v;
        // jl		deculoop
        if (ebx.int_val < 0) {
            goto deculoop;
        }
        // mov		tsl.du_numerator,edi
        tsl.du_numerator = edi.v;
        // jmp		doneu
        goto doneu;
nodecu:
        // cmp		ebx,edx
        // jl		doneu
        if (ebx.int_val < edx.int_val) {
            goto doneu;
        }
        // ; Adjust u upward
        // ;
inculoop:
        // incu
        eax.l += sp.incu;
        // sub		edi,ebp
        edi.v -= ebp.v;
        // sub		ebx,edx
        ebx.v -= edx.v;
        // cmp		ebx,edx
        // jge		inculoop
        if (ebx.int_val >= edx.int_val) {
            goto inculoop;
        }
        // mov		tsl.du_numerator,edi
        tsl.du_numerator = edi.v;
        // vslot
        // no op

    } else {

        // ; Check for u error going outside range 0..1
	    // ;
        // jl_&udirn	doneu
        if (udirn == eScan_direction_i && ebx.int_val < 0) {
            goto doneu;
        } else if (udirn == eScan_direction_b && ebx.int_val > 0) {
            goto doneu;
        } else if (udirn == eScan_direction_d && ebx.int_val >= 0) {
            goto doneu;
        }

        // ; Adjust u
	    // ;
stepuloop:
        // ifidni <udirn>,<i>
        // incu
        if (udirn == eScan_direction_i) {
            eax.l += sp.incu;
        }
        // else
		// decu
        else {
            eax.l -= sp.decu;
        }
        // endif

        // sub_&udirn	edi,ebp
        // sub_&udirn	ebx,edx
        if (udirn == eScan_direction_i) {
            edi.v -= ebp.v;
            SUB_AND_SET_CF(ebx.v, edx.v);
        } else if (udirn == eScan_direction_b) {
            edi.v += ebp.v;
            ADD_AND_SET_CF(ebx.v, edx.v);
        } else if (udirn == eScan_direction_d) {
            edi.v += ebp.v;
            ADD_AND_SET_CF(ebx.v, edx.v);
        }

        // jge_&udirn	stepuloop
        if (udirn == eScan_direction_i && ebx.int_val >= 0) {
            goto stepuloop;
        } else if (udirn == eScan_direction_b && ebx.int_val <= 0) {
            goto stepuloop;
        } else if (udirn == eScan_direction_d && x86_state.cf == 0) {
            goto stepuloop;
        }

		// mov		tsl.du_numerator,edi
        tsl.du_numerator = edi.v;
		// vslot

    }


doneu:
    // mov		edi,tsl.dv_numerator
    edi.v = tsl.dv_numerator;
    // mov		tsl.u_numerator,ebx
    tsl.u_numerator = ebx.v;
    // ; Interpolate v numerator
    // ;
    // add_&dirn	ecx,edi
    ADD_D(ecx.v, edi.v, dirn);
    // mov		tsl.denominator,edx
    tsl.denominator = edx.v;


    // ifidni <vdirn>,<b>
    if (vdirn == eScan_direction_b) {
        // ; Check for v error going outside range 0..1
        // ;
        // uslot
        // no-op
        // jge		nodecv
        if (ecx.int_val >= 0) {
            goto nodecv;
        }
        // ; Adjust v downward
        // ;
decvloop:
        // decv
        eax.h -= sp.decv;
        // add		edi,ebp
        edi.v += ebp.v;
        // add		ecx,edx
        ecx.v += edx.v;
        // jl		decvloop
        if (ecx.int_val < 0) {
            goto decvloop;
        }
        // mov		tsl.dv_numerator,edi
        tsl.dv_numerator = edi.v;
        // jmp		donev
        goto donev;
nodecv:
        // cmp		ecx,edx
        // jl		donev
        if (ecx.int_val < edx.int_val) {
            goto donev;
        }
        // ; Adjust v upward
        // ;
incvloop:
        // incv
        eax.h += sp.incv;
        // sub		edi,ebp
        edi.v -= ebp.v;
        // sub		ecx,edx
        ecx.v -= edx.v;
        // cmp		ecx,edx
        // jge		incvloop
        if (ecx.int_val >= edx.int_val) {
            goto incvloop;
        }
        // mov		tsl.dv_numerator,edi
        tsl.dv_numerator = edi.v;
        // vslot
        // no-op
    } else {
        // ; Check for v error going outside range 0..1
	    // ;
        // uslot
		// jl_&vdirn	donev
        if (vdirn == eScan_direction_i && ecx.int_val < 0) {
            goto donev;
        } else if (vdirn == eScan_direction_b && ecx.int_val > 0) {
            goto donev;
        } else if (vdirn == eScan_direction_d && ecx.int_val >= 0) {
            goto donev;
        }

        // ; Adjust v
        // ;
stepvloop:

        // ifidni <vdirn>,<i>
        //         incv
        // else
        //         decv
        // endif
        if (vdirn == eScan_direction_i) {
            eax.h += sp.incv;
        } else {
            eax.h -= sp.decv;
        }

        // sub_&vdirn	edi,ebp
        // sub_&vdirn	ecx,edx
        // jge_&vdirn	stepvloop
        if (vdirn == eScan_direction_i) {
            edi.v -= ebp.v;
            SUB_AND_SET_CF(ecx.v, edx.v);
            if (ecx.int_val >= 0) {
                goto stepvloop;
            }
        } else if (vdirn == eScan_direction_b) {
            edi.v += ebp.v;
            ADD_AND_SET_CF(ecx.v, edx.v);
            if (ecx.int_val <= 0) {
                goto stepvloop;
            }
        } else if (vdirn == eScan_direction_d) {
            edi.v += ebp.v;
            ADD_AND_SET_CF(ecx.v, edx.v);
            if (x86_state.cf == 0) {
                goto stepvloop;
            }
        }

		// mov		tsl.dv_numerator,edi
        tsl.dv_numerator = edi.v;
		// vslot
        // no-op
    }

donev:

	// ; Fix wrapping of source offset after modification
	// ;
    // post1
    eax.v >>= sp.post1;
    // mov	tsl.v_numerator,ecx
    tsl.v_numerator = ecx.v;

    // post2
    eax.v &= sp.post2;
    // mov		ebp,tsl.zdest
    ebp.ptr_v = tsl.zdest;

    // mov		ebx,tsl.z
    ebx.v = tsl.z;
    // jmp		next_pixel
    goto next_pixel;
}
#if defined(FRANK_CARMA) && !defined(FRANK_ZPT_X86)
#undef ScanlineRender_ZPT_I8_D16
#endif
#ifndef FRANK_CARMA
#undef tsl
#undef sp
#endif

static inline void ScanlineRender_ZPTI_I8_D16(int dirn, tSize_specific_params *sized_params, int udirn, int vdirn, tFog_enabled fogging, tBlend_enabled blend) {
#ifdef FRANK_CARMA
    // frank-carma: the "registers", the flags and the scan state as
    // locals (the globals of x86emu.c and work.tsl), so that they live in
    // registers and are not reloaded after each byte stored; written back
    // on return (the callers reload the registers they use)
    x86_reg eax, ebx, ecx, edx, esi, edi, ebp;
    struct {
        uint32_t cf;
        uint32_t x86_swap;
    } x86_state = { 0, 0 };
    struct perspective_scan tsl = work.tsl;
    const tSize_specific_params sp = *sized_params;
#else
#define tsl work.tsl
#define sp (*sized_params)
#endif
    // mov		edx,work.pu.current
    edx.v = work.pu.current;
    // mov		esi,work.pu.grad_x
    esi.v = work.pu.grad_x;

    if (udirn == eScan_direction_i) {
        // mov		ebx,work.pq.current
        ebx.v = work.pq.current;
        // mov		ecx,work.pq.grad_x
        ecx.v = work.pq.grad_x;
        // sub		edx,ebx				; Move error into the range -1..0
        edx.v -= ebx.v;
        // sub		esi,ecx
        esi.v -= ecx.v;
    }

     // mov		ebp,work.pv.current
    ebp.v = work.pv.current;
    // mov		edi,work.pv.grad_x
    edi.v = work.pv.grad_x;

    // ifidni <vdirn>,<i>
    if (vdirn == eScan_direction_i) {
        // ifdifi <udirn>,<i>
        if (udirn != eScan_direction_i) {
            // mov		ebx,work.pq.current
            ebx.v = work.pq.current;
            // mov		ecx,work.pq.grad_x
            ecx.v = work.pq.grad_x;
        }

        // sub		ebp,ebx				; Move error into the range -1..0
        ebp.v -= ebx.v;
        // sub		edi,ecx
        edi.v -= ecx.v;

    }

    // mov		tsl.u_numerator, edx
    tsl.u_numerator = edx.v;
    // mov		tsl.du_numerator, esi
    tsl.du_numerator = esi.v;
    // mov		tsl.v_numerator, ebp
    tsl.v_numerator = ebp.v;
    // mov		tsl.dv_numerator, edi
    tsl.dv_numerator = edi.v;
    // mov		esi,work.texture.base
    esi.ptr_v = work.texture.base;
    // mov		eax,tsl.source
    eax.v = tsl.source;
    // mov		edi,tsl.start
    edi.ptr_v = tsl.start;
    // mov		ebp,tsl.zstart
    ebp.ptr_v = tsl.zstart;
    // mov		ebx,work_pz_current
    ebx.v = work_pz_current;

    // mov		edx,work_pi_current
    edx.v = work_pi_current;
    // ror		ebx,16					; Swap z words
    ROR16(ebx);
    // mov		tsl.i,edx
    tsl.i = edx.v;
    // mov		tsl.z,ebx
    tsl.z = ebx.v;
    // mov		edx,work.pq.current
    edx.v = work.pq.current;
    // mov		tsl.denominator,edx
    tsl.denominator = edx.v;

next_pixel:
	// ; Texel fetch and store section
	// ;
	// ; eax = source offset
	// ; ebx = new z value
	// ; ecx = texel
	// ; edx = old z value, shade table
	// ; esi = texture base
	// ; edi = dest
	// ; ebp = zdest

	// ; Perform z buffer test and get texel
	// ;

    // mov		dx,[ebp]
    edx.short_low = *ebp.ptr_16;
    // xor		ecx,ecx
    ecx.v = 0;
    // mov		ebx,tsl.z
    ebx.v = tsl.z;
    // mov		cl,[eax+esi]
    ecx.l = esi.ptr_8[eax.v];

    // cmp		bx,dx
    // ja		nodraw
    if (ebx.short_low > edx.short_low) {
        goto nodraw;
    }

    // ; Get intensity
	// ;
    // mov		edx,work.shade_table
    edx.ptr_8 = work.shade_table;
    // mov		ch,byte ptr (tsl.i+2)
    ecx.h = BYTE2(tsl.i);

	// ; Test for transparency
	// ;
    // test	cl,cl
    // jz		nodraw
    if (ecx.l == 0) {
        goto nodraw;
    }

    // ifidni <fogging>,<F>
    if (fogging == 1) {
        // ifidni <blend>,<B>
        if (blend == 1) {
            // ; Look texel up in shade table, fog table, blend table, store texel
            // not implemented
            BrFailure("Not implemented");
        } else {
            // ; Look texel up in shade table + fog table, store texel and z
            // not implemented
            BrAbort();
        }
    } else if (blend == 1) {
        // ; Look texel up in shade table + blend table, store texel
        // not implemented
        BrAbort();
    } else {
        // ; Look texel up in shade table, store texel and z
	    // ;
        // mov     [ebp],bx
        *ebp.ptr_16 = ebx.short_low;
        // mov     cl,[ecx+edx]
        ecx.l = edx.ptr_8[ecx.v];
        // mov     [edi],cl
        *edi.ptr_8 = ecx.l;
    }

nodraw:

	// ; Linear interpolation section
	// ;
	// ; eax =
	// ; ebx = z
	// ; ecx = dz, i
	// ; edx = di
	// ; esi =
	// ; edi = dest
	// ; ebp = zdest

	// ; Prepare source offset for modification
	// ;

    // pre
    eax.v <<= sp.pre;
    // mov		ecx,tsl._end
    ecx.ptr_8 = (uint8_t*)tsl.end;
    // ; Update destinations and check for end of scan
    // ;
    // inc_&dirn	edi
    INC_D(edi.ptr_8, dirn);
    // add_&dirn	ebp,2
    ADD_D(ebp.ptr_8, 2, dirn);
    // cmp		edi,ecx
    // jg_&dirn    ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_done
    if (dirn == DIR_F && edi.v > ecx.v || dirn == DIR_B && edi.v < ecx.v) {
        { work.tsl = tsl; return; }
    }


    // ; Interpolate z and i
    // ;
    // mov		ecx,tsl.dz
    ecx.v = tsl.dz;
    // mov		edx,tsl._di
    edx.v = tsl.di;
    // add_&dirn	ebx,ecx
    ADD_SET_CF_D(ebx.v, ecx.v, dirn);
    // mov		ecx,tsl.i
    ecx.v = tsl.i;
    // adc_&dirn	ebx,0		; carry into integer part of z
    ADC_D(ebx.v, 0, dirn);
    // add_&dirn	ecx,edx
    ADD_D(ecx.v, edx.v, dirn);
    // mov		tsl.dest,edi
    tsl.dest = edi.ptr_v;
    // mov		tsl.zdest,ebp
    tsl.zdest = ebp.ptr_v;
    // mov		tsl.z,ebx
    tsl.z = ebx.v;
    // mov		tsl.i,ecx
    tsl.i = ecx.v;

    // ; Perspective interpolation section
	// ;
	// ; eax = source offset
	// ; ebx = u
	// ; ecx = v
	// ; edx = q
	// ; esi =
	// ; edi = du,dv
	// ; ebp = dq
	// ;

    // mov		edx,tsl.denominator
    edx.v = tsl.denominator;
    // mov		ebp,tsl.ddenominator
    ebp.v = tsl.ddenominator;
    // mov		ebx,tsl.u_numerator
    ebx.v = tsl.u_numerator;
    // mov		edi,tsl.du_numerator
    edi.v = tsl.du_numerator;
    // ; Interpolate u numerator and denominator
    // ;
    // add_&dirn	edx,ebp
    ADD_D(edx.v, ebp.v, dirn);
    // add_&dirn	ebx,edi
    ADD_D(ebx.v, edi.v, dirn);
    // mov		ecx,tsl.v_numerator
    ecx.v = tsl.v_numerator;

    // ifidni <udirn>,<b>
    if (udirn == eScan_direction_b) {

        // ; Check for u error going outside range 0..1
        // ;
        // jge		nodecu
        if (ebx.int_val >= 0) {
            goto nodecu;
        }
        // ; Adjust u downward
        // ;
deculoop:
        // decu
        eax.l -= sp.decu;
        // add		edi,ebp
        edi.v += ebp.v;
        // add		ebx,edx
        ebx.v += edx.v;
        // jl		deculoop
        if (ebx.int_val < 0) {
            goto deculoop;
        }
        // mov		tsl.du_numerator,edi
        tsl.du_numerator = edi.v;
        // jmp		doneu
        goto doneu;
nodecu:
        // cmp		ebx,edx
        // jl		doneu
        if (ebx.int_val < edx.int_val) {
            goto doneu;
        }
        // ; Adjust u upward
        // ;
inculoop:
        // incu
        eax.l += sp.incu;
        // sub		edi,ebp
        edi.v -= ebp.v;
        // sub		ebx,edx
        ebx.v -= edx.v;
        // cmp		ebx,edx
        // jge		inculoop
        if (ebx.int_val >= edx.int_val) {
            goto inculoop;
        }
        // mov		tsl.du_numerator,edi
        tsl.du_numerator = edi.v;
        // vslot
        // no op

    } else {

        // ; Check for u error going outside range 0..1
	    // ;
        // jl_&udirn	doneu
        if (udirn == eScan_direction_i && ebx.int_val < 0) {
            goto doneu;
        } else if (udirn == eScan_direction_b && ebx.int_val > 0) {
            goto doneu;
        } else if (udirn == eScan_direction_d && ebx.int_val >= 0) {
            goto doneu;
        }

        // ; Adjust u
	    // ;
stepuloop:
        // ifidni <udirn>,<i>
        // incu
        if (udirn == eScan_direction_i) {
            eax.l += sp.incu;
        }
        // else
		// decu
        else {
            eax.l -= sp.decu;
        }
        // endif

        // sub_&udirn	edi,ebp
        // sub_&udirn	ebx,edx
        if (udirn == eScan_direction_i) {
            edi.v -= ebp.v;
            SUB_AND_SET_CF(ebx.v, edx.v);
        } else if (udirn == eScan_direction_b) {
            edi.v += ebp.v;
            ADD_AND_SET_CF(ebx.v, edx.v);
        } else if (udirn == eScan_direction_d) {
            edi.v += ebp.v;
            ADD_AND_SET_CF(ebx.v, edx.v);
        }

        // jge_&udirn	stepuloop
        if (udirn == eScan_direction_i && ebx.int_val >= 0) {
            goto stepuloop;
        } else if (udirn == eScan_direction_b && ebx.int_val <= 0) {
            goto stepuloop;
        } else if (udirn == eScan_direction_d && x86_state.cf == 0) {
            goto stepuloop;
        }

		// mov		tsl.du_numerator,edi
        tsl.du_numerator = edi.v;
		// vslot

    }


doneu:
    // mov		edi,tsl.dv_numerator
    edi.v = tsl.dv_numerator;
    // mov		tsl.u_numerator,ebx
    tsl.u_numerator = ebx.v;
    // ; Interpolate v numerator
    // ;
    // add_&dirn	ecx,edi
    ADD_D(ecx.v, edi.v, dirn);
    // mov		tsl.denominator,edx
    tsl.denominator = edx.v;


    // ifidni <vdirn>,<b>
    if (vdirn == eScan_direction_b) {
        // ; Check for v error going outside range 0..1
        // ;
        // uslot
        // no-op
        // jge		nodecv
        if (ecx.int_val >= 0) {
            goto nodecv;
        }
        // ; Adjust v downward
        // ;
decvloop:
        // decv
        eax.h -= sp.decv;
        // add		edi,ebp
        edi.v += ebp.v;
        // add		ecx,edx
        ecx.v += edx.v;
        // jl		decvloop
        if (ecx.int_val < 0) {
            goto decvloop;
        }
        // mov		tsl.dv_numerator,edi
        tsl.dv_numerator = edi.v;
        // jmp		donev
        goto donev;
nodecv:
        // cmp		ecx,edx
        // jl		donev
        if (ecx.int_val < edx.int_val) {
            goto donev;
        }
        // ; Adjust v upward
        // ;
incvloop:
        // incv
        eax.h += sp.incv;
        // sub		edi,ebp
        edi.v -= ebp.v;
        // sub		ecx,edx
        ecx.v -= edx.v;
        // cmp		ecx,edx
        // jge		incvloop
        if (ecx.int_val >= edx.int_val) {
            goto incvloop;
        }
        // mov		tsl.dv_numerator,edi
        tsl.dv_numerator = edi.v;
        // vslot
        // no-op
    } else {
        // ; Check for v error going outside range 0..1
	    // ;
        // uslot
		// jl_&vdirn	donev
        if (vdirn == eScan_direction_i && ecx.int_val < 0) {
            goto donev;
        } else if (vdirn == eScan_direction_b && ecx.int_val > 0) {
            goto donev;
        } else if (vdirn == eScan_direction_d && ecx.int_val >= 0) {
            goto donev;
        }

        // ; Adjust v
        // ;
stepvloop:

        // ifidni <vdirn>,<i>
        //         incv
        // else
        //         decv
        // endif
        if (vdirn == eScan_direction_i) {
            eax.h += sp.incv;
        } else {
            eax.h -= sp.decv;
        }

        // sub_&vdirn	edi,ebp
        // sub_&vdirn	ecx,edx
        // jge_&vdirn	stepvloop
        if (vdirn == eScan_direction_i) {
            edi.v -= ebp.v;
            SUB_AND_SET_CF(ecx.v, edx.v);
            if (ecx.int_val >= 0) {
                goto stepvloop;
            }
        } else if (vdirn == eScan_direction_b) {
            edi.v += ebp.v;
            ADD_AND_SET_CF(ecx.v, edx.v);
            if (ecx.int_val <= 0) {
                goto stepvloop;
            }
        } else if (vdirn == eScan_direction_d) {
            edi.v += ebp.v;
            ADD_AND_SET_CF(ecx.v, edx.v);
            if (x86_state.cf == 0) {
                goto stepvloop;
            }
        }

		// mov		tsl.dv_numerator,edi
        tsl.dv_numerator = edi.v;
		// vslot
        // no-op
    }

donev:

	// ; Fix wrapping of source offset after modification
	// ;
    // post1
    eax.v >>= sp.post1;
    // mov	tsl.v_numerator,ecx
    tsl.v_numerator = ecx.v;

    // post2
    eax.v &= sp.post2;
    // mov		ebp,tsl.zdest
    ebp.ptr_v = tsl.zdest;

    // mov		edi,tsl.dest
    edi.ptr_v = tsl.dest;
    // jmp		next_pixel
    goto next_pixel;
}
#ifndef FRANK_CARMA
#undef tsl
#undef sp
#endif

// TrapeziumRender_ZPT_I8_D16 64,f,\
//pre 	<shl eax,2>,\
//incu 	<add al,100b>,
// decu <sub al,100b>,
// incv <inc ah>,
// decv <dec ah>,\
// post1 <shr eax,2>,
// post2 <and eax,0fffh>
// TrapeziumRender_ZPT_I8_D16 64,b,\
// 	<shl eax,2>,\
// 	<add al,100b>,<sub al,100b>,<inc ah>,<dec ah>,\
// 	<shr eax,2>,<and eax,0fffh>

// TrapeziumRender_ZPT_I8_D16 256,f,\
// 	<>,\
// 	<inc al>,<dec al>,<inc ah>,<dec ah>,\
// 	<>,<>
// TrapeziumRender_ZPT_I8_D16 256,b,\
// 	<>,\
// 	<inc al>,<dec al>,<inc ah>,<dec ah>,\
// 	<>,<>


static inline __attribute__((always_inline)) void TrapeziumRender_ZPT_I8_D16(int dirn, tSize_specific_params *sized_params, tFog_enabled fogging, tBlend_enabled blend) {

    // mov		ebx,work_top_count	; check for empty trapezium
    ebx.v = work_top_count;
    // test	ebx,ebx
    // jl		done_trapezium
    if (ebx.int_val < 0) {
        return;
    }
    // mov		edi,work_top_i
    edi.v = work_top_i;
    // mov		ebp,work_main_i
    ebp.v = work_main_i;
    // shr		edi,16				; get integer part of end of first scanline
    edi.v >>= 16;
    // and		ebp,0ffffh			; get integer part of start of first scanline
    ebp.v &= 0xffff;

scan_loop:

	// ; Calculate start and end addresses for next scanline
	// ;
    // cmp		ebp,edi				; calculate pixel count
    // jg_&dirn	no_pixels
    if (dirn == DIR_F && ebp.int_val > edi.int_val || dirn == DIR_B && ebp.int_val < edi.int_val){
        goto no_pixels;
    }
    // mov		eax,workspace.scanAddress
    eax.v = workspace.scanAddress;
    // mov		ebx,workspace.depthAddress
    ebx.v = workspace.depthAddress;
    // add		edi,eax				; calculate end colour buffer pointer
    edi.v += eax.v;
    // add		eax,ebp				; calculate start colour buffer pointer
    eax.v += ebp.v;
    // mov		work.tsl._end,edi
    work.tsl.end =  ((char*)work.colour.base) + edi.v;
    // lea		ebx,[ebx+ebp*2]		; calculate start depth buffer pointer
    ebx.v += ebp.v * 2;
    // mov		work.tsl.start,eax
    work.tsl.start = ((char*)work.colour.base) + eax.v;
    // mov		work.tsl.zstart,ebx
    work.tsl.zstart = ((char*)work.depth.base) + ebx.v;

    // ; Fix up the error values
	// ;
     // mov		eax,work.tsl.source
    eax.v = work.tsl.source;
    // mov		ebx,work.pq.current
    ebx.v = work.pq.current;
    // mov		ecx,work.pq.grad_x
    ecx.v = work.pq.grad_x;
    // mov		edx,work.pq.d_nocarry
    edx.v = work.pq.d_nocarry;
    // pre
    eax.v <<= sized_params->pre;
    // mov		ebp,work.pu.current
    ebp.v = work.pu.current;
    // mov		edi,work.pu.grad_x
    edi.v = work.pu.grad_x;
    // mov		esi,work.pu.d_nocarry
    esi.v = work.pu.d_nocarry;
    // cmp		ebp,ebx
    // jl		uidone
    if (ebp.int_val < ebx.int_val) {
        goto uidone;
    }

uiloop:
    // incu							; work.tsl.source = incu(work.tsl.source)
    eax.l += sized_params->incu;
    // sub		edi,ecx					; work.pu.grad_x -= work.pq.grad_x
    edi.v -= ecx.v;
    // sub		esi,edx					; work.pu.d_nocarry -= work.pq.d_nocarry
    esi.v -= edx.v;
    // sub		ebp,ebx					; work.pu.current -= work.pq.current
    ebp.v -= ebx.v;
    // cmp		ebp,ebx
    // jge		uiloop
    if (ebp.int_val >= ebx.int_val) {
        goto uiloop;
    }
    // jmp		uddone
    goto uddone;

uidone:
    // cmp		ebp, 0
    // jge		uddone
    if (ebp.int_val >= 0) {
        goto uddone;
    }
udloop:
    // decu							; work.tsl.source = decu(work.tsl.source)
    eax.l -= sized_params->decu;
    // add		edi,ecx					; work.pu.grad_x += work.pq.grad_x
    edi.v += ecx.v;
    // add		esi,edx					; work.pu.d_nocarry += work.pq.d_nocarry
    esi.v += edx.v;
    // add		ebp,ebx					; work.pu.current += work.pq.current
    ADD_AND_SET_CF(ebp.v, ebx.v);
    // uslot
    // no-op
    // jl		udloop
    if (ebp.int_val < 0) {
        goto udloop;
    }
uddone:
    // mov		work.pu.current,ebp
    work.pu.current = ebp.v;
    // mov		work.pu.grad_x,edi
    work.pu.grad_x = edi.v;
    // mov		work.pu.d_nocarry,esi
    work.pu.d_nocarry = esi.v;
    // mov		ebp,work.pv.current
    ebp.v = work.pv.current;
    // mov		edi,work.pv.grad_x
    edi.v = work.pv.grad_x;
    // mov		esi,work.pv.d_nocarry
    esi.v = work.pv.d_nocarry;
    // cmp		ebp,ebx
    // jl		vidone
    if (ebp.int_val < ebx.int_val) {
        goto vidone;
    }
viloop:
    // incv							; work.tsl.source = incv(work.tsl.source)
    eax.h += sized_params->incv;
    // sub		edi,ecx					; work.pv.grad_x -= work.pq.grad_x
    edi.v -= ecx.v;
    // sub		esi,edx					; work.pv.d_nocarry -= work.pq.d_nocarry
    esi.v -= edx.v;
    // sub		ebp,ebx					; work.pv.current -= work.pq.current
    ebp.v -= ebx.v;
    // cmp		ebp,ebx
    // jge		viloop
    if (ebp.int_val >= ebx.int_val) {
        goto viloop;
    }
    // jmp		vddone
    goto vddone;
vidone:
    // test	ebp,ebp
    // jge		vddone
    if (ebp.int_val >= 0) {
        goto vddone;
    }
vdloop:
    // decv							; work.tsl.source = decv(work.tsl.source)
    eax.h -= sized_params->decv;
    // add		edi,ecx					; work.pv.grad_x += work.pq.grad_x
    edi.v += ecx.v;
    // add		esi,edx					; work.pv.d_nocarry += work.pq.d_nocarry
    esi.v += edx.v;
    // add		ebp,ebx					; work.pv.current += work.pq.current
    ADD_AND_SET_CF(ebp.v, ebx.v);
    // uslot
    // no op
    // jl		vdloop
    if (ebp.int_val < 0) {
        goto vdloop;
    }
vddone:
    // ; Select scanline loop and jump to it
	// ;
    // post1
    eax.v >>= sized_params->post1;
    // mov		work.pv.current,ebp
    work.pv.current = ebp.v;
    // post2
    eax.v &= sized_params->post2;
    // mov		work.pv.grad_x,edi
    work.pv.grad_x = edi.v;
    // mov		work.pv.d_nocarry,esi
    work.pv.d_nocarry = esi.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		esi,work.pu.grad_x
    esi.v = work.pu.grad_x;
    // mov		ebp,work.pq.grad_x
    ebp.v = work.pq.grad_x;
    // test	ebp,ebp
    // jl_&dirn	qd
    JL_D(ebp.int_val, qd, dirn);
    // test	esi,esi
    // jle_&dirn	qi_ud
    JLE_D(esi.int_val, qi_ud, dirn);
    // test	edi,edi
    // jle_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ui_vd
    if (dirn == DIR_F && edi.int_val <= 0 || dirn == DIR_B && edi.int_val >= 0) {
        ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_i, eScan_direction_d, fogging, blend);
        goto ScanlineRender_ZPT_done;
    }
    // jmp		ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ui_vi
    ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_i, eScan_direction_i, fogging, blend);
    goto ScanlineRender_ZPT_done;
qi_ud:
    // test	edi,edi
    // jle_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ud_vd
    if (dirn == DIR_F && edi.int_val <= 0 || dirn == DIR_B && edi.int_val >= 0) {
        ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_d, eScan_direction_d, fogging, blend);
        goto ScanlineRender_ZPT_done;
    }
    // jmp		ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ud_vi
    ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_d, eScan_direction_i, fogging, blend);
    goto ScanlineRender_ZPT_done;
qd:
    // test	esi,esi
    // jle_&dirn	qd_ud
    JLE_D(esi.int_val, qd_ud, dirn);
qd_ui:
    // test	edi,edi
    // jg_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ui_vi
    if (dirn == DIR_F && edi.int_val > 0 || dirn == DIR_B && edi.int_val < 0) {
        ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_i, eScan_direction_i, fogging, blend);
        goto ScanlineRender_ZPT_done;
    }
    // cmp		edi,ebp
    // jle_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ui_vd
    if (dirn == DIR_F && edi.int_val <= ebp.int_val || dirn == DIR_B && edi.int_val >= ebp.int_val) {
        ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_i, eScan_direction_d, fogging, blend);
        goto ScanlineRender_ZPT_done;
    }
    // jmp		ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ub_vb
    ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_b, eScan_direction_b, fogging, blend);
    goto ScanlineRender_ZPT_done;
qd_ud:
    // cmp		esi,ebp
    // jg_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ub_vb
    if (dirn == DIR_F && esi.int_val > ebp.int_val || dirn == DIR_B && esi.int_val < ebp.int_val) {
        ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_b, eScan_direction_b, fogging, blend);
        goto ScanlineRender_ZPT_done;
    }
    // test	edi,edi
    // jg_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ud_vi
    if (dirn == DIR_F && edi.int_val > 0 || dirn == DIR_B && edi.int_val < 0) {
        ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_d, eScan_direction_i, fogging, blend);
        goto ScanlineRender_ZPT_done;
    }
    // cmp		edi,ebp
    // jle_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ud_vd
    if (dirn == DIR_F && edi.int_val <= ebp.int_val || dirn == DIR_B && edi.int_val >= ebp.int_val) {
        ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_d, eScan_direction_d, fogging, blend);
        goto ScanlineRender_ZPT_done;
    }
    // jmp		ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ub_vb
    ScanlineRender_ZPT_I8_D16(dirn, sized_params, eScan_direction_b, eScan_direction_b, fogging, blend);

    // ; Scanline loops return here when finished
	// ;
ScanlineRender_ZPT_done:
no_pixels:
    // ; Updates for next scanline:
	// ;
    // mov		eax,workspace.scanAddress
    eax.v = workspace.scanAddress;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,workspace.depthAddress
    ecx.v = workspace.depthAddress;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // add		eax,ebx				; move down one line in colour buffer
    eax.v += ebx.v;
    // add		ecx,edx				; move down one line in depth buffer
    ecx.v += edx.v;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;
    // mov		ebp,work_main_i
    ebp.v = work_main_i;
    // mov		eax,work_main_d_i
    eax.v = work_main_d_i;
    // add		ebp,eax				; step major edge
    ADD_AND_SET_CF(ebp.v, eax.v);
    // jc		carry
    if (x86_state.cf) {
        goto carry;
    }
    // mov		edi,work_top_i
    edi.v = work_top_i;
    // mov		work_main_i,ebp
    work_main_i = ebp.v;
    // mov		eax,work_top_d_i
    eax.v = work_top_d_i;
    // add		edi,eax				; step minor edge
    edi.v += eax.v;
    // mov		eax,work.pq.current
    eax.v = work.pq.current;
    // mov		work_top_i,edi
    work_top_i = edi.v;
    // mov		ebx,work.pq.d_nocarry
    ebx.v = work.pq.d_nocarry;
    // shr		edi,16				; get integer part of end of next scanline
    edi.v >>= 16;
    // add		eax,ebx				; step q according to carry from major edge
    eax.v += ebx.v;
    // and		ebp,0ffffh			; get integer part of start of next scanline
    ebp.v &= 0xffff;
    // mov		work.pq.current,eax
    work.pq.current = eax.v;
    // mov		eax,work_pz_current
    eax.v = work_pz_current;
    // mov		ebx,work_pz_d_nocarry
    ebx.v = work_pz_d_nocarry;
    // add		eax,ebx				; step z according to carry from major edge
    eax.v += ebx.v;
    // mov		ebx,work.pv.current
    ebx.v = work.pv.current;
    // mov		work_pz_current,eax
    work_pz_current = eax.v;
    // mov		eax,work.pu.current
    eax.v = work.pu.current;
    // add		eax,work.pu.d_nocarry	; step u according to carry from major edge
    eax.v += work.pu.d_nocarry;
    // add		ebx,work.pv.d_nocarry	; step v according to carry from major edge
    ebx.v += work.pv.d_nocarry;
    // mov		work.pu.current,eax
    work.pu.current = eax.v;
    // mov		ecx,work_top_count
    ecx.v = work_top_count;
    // mov		work.pv.current,ebx
    work.pv.current = ebx.v;
    // dec		ecx					; decrement line counter
    ecx.v--;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // jge		scan_loop
    if (ecx.int_val >= 0) {
        goto scan_loop;
    }
    // ret
    return;

carry:
    // adc		ebp,0
    ADC(ebp.v, 0);
    // mov		edi,work_top_i
    edi.v = work_top_i;
    // mov		work_main_i,ebp
    work_main_i = ebp.v;
    // mov		eax,work_top_d_i
    eax.v = work_top_d_i;
    // add		edi,eax				; step minor edge
    edi.v += eax.v;
    // mov		eax,work.pq.current
    eax.v = work.pq.current;
    // mov		work_top_i,edi
    work_top_i = edi.v;
    // mov		ebx,work.pq.d_carry
    ebx.v = work.pq.d_carry;
    // shr		edi,16				; get integer part of end of next scanline
    edi.v >>= 16;
    // add		eax,ebx				; step q according to carry from major edge
    eax.v += ebx.v;
    // and		ebp,0ffffh			; get integer part of start of next scanline
    ebp.v &= 0xffff;
    // mov		work.pq.current,eax
    work.pq.current = eax.v;
    // mov		eax,work_pz_current
    eax.v = work_pz_current;
    // mov		ebx,work_pz_d_carry
    ebx.v = work_pz_d_carry;
    // add		eax,ebx				; step z according to carry from major edge
    eax.v += ebx.v;
    // mov		ebx,work.pv.current
    ebx.v = work.pv.current;
    // mov		work_pz_current,eax
    work_pz_current = eax.v;
    // mov		eax,work.pu.current
    eax.v = work.pu.current;
    // add		eax,work.pu.d_nocarry	; step u according to carry from major edge
    eax.v += work.pu.d_nocarry;
    // add		ebx,work.pv.d_nocarry	; step v according to carry from major edge
    ebx.v += work.pv.d_nocarry;
    // add		eax,work.pu.grad_x	; avoids the need to fixup nocarry and carry
    eax.v += work.pu.grad_x;
    // add		ebx,work.pv.grad_x	; versions
    ebx.v += work.pv.grad_x;
    // mov		work.pu.current,eax
    work.pu.current = eax.v;
    // mov		ecx,work_top_count
    ecx.v = work_top_count;
    // mov		work.pv.current,ebx
    work.pv.current = ebx.v;
    // dec		ecx					; decrement line counter
    ecx.v--;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // jge		scan_loop
    if (ecx.int_val >= 0) {
        goto scan_loop;
    }
}

static inline void TrapeziumRender_ZPTI_I8_D16(int dirn, tSize_specific_params *sized_params, tFog_enabled fog, tBlend_enabled blend) {

    // mov		ebx,work_top_count	; check for empty trapezium
    ebx.v = work_top_count;
    // test	ebx,ebx
    // jl		done_trapezium
    if (ebx.int_val < 0) {
        return;
    }
    // mov		edi,work_top_i
    edi.v = work_top_i;
    // mov		ebp,work_main_i
    ebp.v = work_main_i;
    // shr		edi,16				; get integer part of end of first scanline
    edi.v >>= 16;
    // and		ebp,0ffffh			; get integer part of start of first scanline
    ebp.v &= 0xffff;

scan_loop:

	// ; Calculate start and end addresses for next scanline
	// ;
    // cmp		ebp,edi				; calculate pixel count
    // jg_&dirn	no_pixels
    if (dirn == DIR_F && ebp.int_val > edi.int_val || dirn == DIR_B && ebp.int_val < edi.int_val){
        goto no_pixels;
    }
    // mov		eax,workspace.scanAddress
    eax.v = workspace.scanAddress;
    // mov		ebx,workspace.depthAddress
    ebx.v = workspace.depthAddress;
    // add		edi,eax				; calculate end colour buffer pointer
    edi.v += eax.v;
    // add		eax,ebp				; calculate start colour buffer pointer
    eax.v += ebp.v;
    // mov		work.tsl._end,edi
    work.tsl.end =  ((char*)work.colour.base) + edi.v;
    // lea		ebx,[ebx+ebp*2]		; calculate start depth buffer pointer
    ebx.v += ebp.v * 2;
    // mov		work.tsl.start,eax
    work.tsl.start = ((char*)work.colour.base) + eax.v;
    // mov		work.tsl.zstart,ebx
    work.tsl.zstart = ((char*)work.depth.base) + ebx.v;

    // ; Fix up the error values
	// ;
     // mov		eax,work.tsl.source
    eax.v = work.tsl.source;
    // mov		ebx,work.pq.current
    ebx.v = work.pq.current;
    // mov		ecx,work.pq.grad_x
    ecx.v = work.pq.grad_x;
    // mov		edx,work.pq.d_nocarry
    edx.v = work.pq.d_nocarry;
    // pre
    eax.v <<= sized_params->pre;
    // mov		ebp,work.pu.current
    ebp.v = work.pu.current;
    // mov		edi,work.pu.grad_x
    edi.v = work.pu.grad_x;
    // mov		esi,work.pu.d_nocarry
    esi.v = work.pu.d_nocarry;
    // cmp		ebp,ebx
    // jl		uidone
    if (ebp.int_val < ebx.int_val) {
        goto uidone;
    }

uiloop:
    // incu							; work.tsl.source = incu(work.tsl.source)
    eax.l += sized_params->incu;
    // sub		edi,ecx					; work.pu.grad_x -= work.pq.grad_x
    edi.v -= ecx.v;
    // sub		esi,edx					; work.pu.d_nocarry -= work.pq.d_nocarry
    esi.v -= edx.v;
    // sub		ebp,ebx					; work.pu.current -= work.pq.current
    ebp.v -= ebx.v;
    // cmp		ebp,ebx
    // jge		uiloop
    if (ebp.int_val >= ebx.int_val) {
        goto uiloop;
    }
    // jmp		uddone
    goto uddone;

uidone:
    // cmp		ebp, 0
    // jge		uddone
    if (ebp.int_val >= 0) {
        goto uddone;
    }
udloop:
    // decu							; work.tsl.source = decu(work.tsl.source)
    eax.l -= sized_params->decu;
    // add		edi,ecx					; work.pu.grad_x += work.pq.grad_x
    edi.v += ecx.v;
    // add		esi,edx					; work.pu.d_nocarry += work.pq.d_nocarry
    esi.v += edx.v;
    // add		ebp,ebx					; work.pu.current += work.pq.current
    ADD_AND_SET_CF(ebp.v, ebx.v);
    // uslot
    // no-op
    // jl		udloop
    if (ebp.int_val < 0) {
        goto udloop;
    }
uddone:
    // mov		work.pu.current,ebp
    work.pu.current = ebp.v;
    // mov		work.pu.grad_x,edi
    work.pu.grad_x = edi.v;
    // mov		work.pu.d_nocarry,esi
    work.pu.d_nocarry = esi.v;
    // mov		ebp,work.pv.current
    ebp.v = work.pv.current;
    // mov		edi,work.pv.grad_x
    edi.v = work.pv.grad_x;
    // mov		esi,work.pv.d_nocarry
    esi.v = work.pv.d_nocarry;
    // cmp		ebp,ebx
    // jl		vidone
    if (ebp.int_val < ebx.int_val) {
        goto vidone;
    }
viloop:
    // incv							; work.tsl.source = incv(work.tsl.source)
    eax.h += sized_params->incv;
    // sub		edi,ecx					; work.pv.grad_x -= work.pq.grad_x
    edi.v -= ecx.v;
    // sub		esi,edx					; work.pv.d_nocarry -= work.pq.d_nocarry
    esi.v -= edx.v;
    // sub		ebp,ebx					; work.pv.current -= work.pq.current
    ebp.v -= ebx.v;
    // cmp		ebp,ebx
    // jge		viloop
    if (ebp.int_val >= ebx.int_val) {
        goto viloop;
    }
    // jmp		vddone
    goto vddone;
vidone:
    // test	ebp,ebp
    // jge		vddone
    if (ebp.int_val >= 0) {
        goto vddone;
    }
vdloop:
    // decv							; work.tsl.source = decv(work.tsl.source)
    eax.h -= sized_params->decv;
    // add		edi,ecx					; work.pv.grad_x += work.pq.grad_x
    edi.v += ecx.v;
    // add		esi,edx					; work.pv.d_nocarry += work.pq.d_nocarry
    esi.v += edx.v;
    // add		ebp,ebx					; work.pv.current += work.pq.current
    ADD_AND_SET_CF(ebp.v, ebx.v);
    // uslot
    // no op
    // jl		vdloop
    if (ebp.int_val < 0) {
        goto vdloop;
    }
vddone:
    // ; Select scanline loop and jump to it
	// ;
    // post1
    eax.v >>= sized_params->post1;
    // mov		work.pv.current,ebp
    work.pv.current = ebp.v;
    // post2
    eax.v &= sized_params->post2;
    // mov		work.pv.grad_x,edi
    work.pv.grad_x = edi.v;
    // mov		work.pv.d_nocarry,esi
    work.pv.d_nocarry = esi.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		esi,work.pu.grad_x
    esi.v = work.pu.grad_x;
    // mov		ebp,work.pq.grad_x
    ebp.v = work.pq.grad_x;
    // test	ebp,ebp
    // jl_&dirn	qd
    JL_D(ebp.int_val, qd, dirn);
    // test	esi,esi
    // jle_&dirn	qi_ud
    JLE_D(esi.int_val, qi_ud, dirn);
    // test	edi,edi
    // jle_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ui_vd
    if (dirn == DIR_F && edi.int_val <= 0 || dirn == DIR_B && edi.int_val >= 0) {
        ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_i, eScan_direction_d, fog, blend);
        goto ScanlineRender_ZPTI_done;
    }
    // jmp		ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ui_vi
    ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_i, eScan_direction_i, fog, blend);
    goto ScanlineRender_ZPTI_done;
qi_ud:
    // test	edi,edi
    // jle_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ud_vd
    if (dirn == DIR_F && edi.int_val <= 0 || dirn == DIR_B && edi.int_val >= 0) {
        ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_d, eScan_direction_d, fog, blend);
        goto ScanlineRender_ZPTI_done;
    }
    // jmp		ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ud_vi
    ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_d, eScan_direction_i, fog, blend);
    goto ScanlineRender_ZPTI_done;
qd:
    // test	esi,esi
    // jle_&dirn	qd_ud
    JLE_D(esi.int_val, qd_ud, dirn);
qd_ui:
    // test	edi,edi
    // jg_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ui_vi
    if (dirn == DIR_F && edi.int_val > 0 || dirn == DIR_B && edi.int_val < 0) {
        ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_i, eScan_direction_i, fog, blend);
        goto ScanlineRender_ZPTI_done;
    }
    // cmp		edi,ebp
    // jle_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ui_vd
    if (dirn == DIR_F && edi.int_val <= ebp.int_val || dirn == DIR_B && edi.int_val >= ebp.int_val) {
        ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_i, eScan_direction_d, fog, blend);
        goto ScanlineRender_ZPTI_done;
    }
    // jmp		ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ub_vb
    ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_b, eScan_direction_b, fog, blend);
    goto ScanlineRender_ZPTI_done;
qd_ud:
    // cmp		esi,ebp
    // jg_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ub_vb
    if (dirn == DIR_F && esi.int_val > ebp.int_val || dirn == DIR_B && esi.int_val < ebp.int_val) {
        ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_b, eScan_direction_b, fog, blend);
        goto ScanlineRender_ZPTI_done;
    }
    // test	edi,edi
    // jg_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ud_vi
    if (dirn == DIR_F && edi.int_val > 0 || dirn == DIR_B && edi.int_val < 0) {
        ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_d, eScan_direction_i, fog, blend);
        goto ScanlineRender_ZPTI_done;
    }
    // cmp		edi,ebp
    // jle_&dirn	ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ud_vd
    if (dirn == DIR_F && edi.int_val <= ebp.int_val || dirn == DIR_B && edi.int_val >= ebp.int_val) {
        ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_d, eScan_direction_d, fog, blend);
        goto ScanlineRender_ZPTI_done;
    }
    // jmp		ScanlineRender_ZPT&fogging&&blend&_I8_D16_&size&_&dirn&_ub_vb
    ScanlineRender_ZPTI_I8_D16(dirn, sized_params, eScan_direction_b, eScan_direction_b, fog, blend);

    // ; Scanline loops return here when finished
	// ;
ScanlineRender_ZPTI_done:
no_pixels:
    // ; Updates for next scanline:
	// ;
    // mov		eax,workspace.scanAddress
    eax.v = workspace.scanAddress;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,workspace.depthAddress
    ecx.v = workspace.depthAddress;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // add		eax,ebx				; move down one line in colour buffer
    eax.v += ebx.v;
    // add		ecx,edx				; move down one line in depth buffer
    ecx.v += edx.v;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;
    // mov		ebp,work_main_i
    ebp.v = work_main_i;
    // mov		eax,work_main_d_i
    eax.v = work_main_d_i;
    // add		ebp,eax				; step major edge
    ADD_AND_SET_CF(ebp.v, eax.v);
    // jc		carry
    if (x86_state.cf) {
        goto carry;
    }
    // mov		edi,work_top_i
    edi.v = work_top_i;
    // mov		work_main_i,ebp
    work_main_i = ebp.v;
    // mov		eax,work_top_d_i
    eax.v = work_top_d_i;
    // add		edi,eax				; step minor edge
    edi.v += eax.v;
    // mov		eax,work.pq.current
    eax.v = work.pq.current;
    // mov		work_top_i,edi
    work_top_i = edi.v;
    // mov		ebx,work.pq.d_nocarry
    ebx.v = work.pq.d_nocarry;
    // shr		edi,16				; get integer part of end of next scanline
    edi.v >>= 16;
    // add		eax,ebx				; step q according to carry from major edge
    eax.v += ebx.v;
    // and		ebp,0ffffh			; get integer part of start of next scanline
    ebp.v &= 0xffff;
    // mov		work.pq.current,eax
    work.pq.current = eax.v;
    // mov		eax,work_pz_current
    eax.v = work_pz_current;

    // mov		ebx,work_pi_current
    ebx.v = work_pi_current;
    // add		eax,work_pz_d_nocarry	; step z according to carry from major edge
    eax.v += work_pz_d_nocarry;
    // add		ebx,work_pi_d_nocarry	; step i according to carry from major edge
    ebx.v += work_pi_d_nocarry;
    // mov		work_pz_current,eax
    work_pz_current = eax.v;
    // mov		work_pi_current,ebx
    work_pi_current = ebx.v;     // ZPTI
    // mov		eax,work.pu.current
    eax.v = work.pu.current;
    // mov		ebx,work.pv.current     // ZPTI
    ebx.v = work.pv.current;

    // add		eax,work.pu.d_nocarry	; step u according to carry from major edge
    eax.v += work.pu.d_nocarry;
    // add		ebx,work.pv.d_nocarry	; step v according to carry from major edge
    ebx.v += work.pv.d_nocarry;
    // mov		work.pu.current,eax
    work.pu.current = eax.v;
    // mov		ecx,work_top_count
    ecx.v = work_top_count;
    // mov		work.pv.current,ebx
    work.pv.current = ebx.v;
    // dec		ecx					; decrement line counter
    ecx.v--;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // jge		scan_loop
    if (ecx.int_val >= 0) {
        goto scan_loop;
    }
    // ret
    return;

carry:
    // adc		ebp,0
    ADC(ebp.v, 0);
    // mov		edi,work_top_i
    edi.v = work_top_i;
    // mov		work_main_i,ebp
    work_main_i = ebp.v;
    // mov		eax,work_top_d_i
    eax.v = work_top_d_i;
    // add		edi,eax				; step minor edge
    edi.v += eax.v;
    // mov		eax,work.pq.current
    eax.v = work.pq.current;
    // mov		work_top_i,edi
    work_top_i = edi.v;
    // mov		ebx,work.pq.d_carry
    ebx.v = work.pq.d_carry;
    // shr		edi,16				; get integer part of end of next scanline
    edi.v >>= 16;
    // add		eax,ebx				; step q according to carry from major edge
    eax.v += ebx.v;
    // and		ebp,0ffffh			; get integer part of start of next scanline
    ebp.v &= 0xffff;
    // mov		work.pq.current,eax
    work.pq.current = eax.v;
    // mov		eax,work_pz_current
    eax.v = work_pz_current;
    // mov		ebx,work_pz_d_carry

    // mov		ebx,work_pi_current
    ebx.v = work_pi_current;
    // add		eax,work_pz_d_carry	; step z according to carry from major edge
    eax.v += work_pz_d_carry;
    // add		ebx,work_pi_d_carry	; step i according to carry from major edge
    ebx.v += work_pi_d_carry;


    // mov		work_pz_current,eax
    work_pz_current = eax.v;
    // mov		work_pi_current,ebx
    work_pi_current = ebx.v;
    // mov		eax,work.pu.current
    eax.v = work.pu.current;
    // mov		ebx,work.pv.current
    ebx.v = work.pv.current;
    // add		eax,work.pu.d_nocarry	; step u according to carry from major edge
    eax.v += work.pu.d_nocarry;
    // add		ebx,work.pv.d_nocarry	; step v according to carry from major edge
    ebx.v += work.pv.d_nocarry;
    // add		eax,work.pu.grad_x	; avoids the need to fixup nocarry and carry
    eax.v += work.pu.grad_x;
    // add		ebx,work.pv.grad_x	; versions
    ebx.v += work.pv.grad_x;
    // mov		work.pu.current,eax
    work.pu.current = eax.v;
    // mov		ecx,work_top_count
    ecx.v = work_top_count;
    // mov		work.pv.current,ebx
    work.pv.current = ebx.v;
    // dec		ecx					; decrement line counter
    ecx.v--;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // jge		scan_loop
    if (ecx.int_val >= 0) {
        goto scan_loop;
    }
}

void BR_ASM_CALL TriangleRender_ZPTI_I8_D16_32(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    tSize_specific_params *params = &size_specific_params[eTrapezium_size_32x32];

    TriangleSetup_ZPTI(v0, v1, v2);
    // jc TriangleRasterise_ZTI_I8_D16_32
    if (x86_state.cf) {
        TriangleRender_ZTI_I8_D16_POW2(block, 5, 1, v0, v1, v2);
        return;
    }

    // ; Calculate address of first scanline in colour and depth buffers
	// ;
    // mov		esi,work_main_y
    esi.v = work_main_y;
    // mov		eax,work.colour.base
    eax.v = WORK_COLOUR_BASE;
    // dec		esi
    esi.v--;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,work.depth.base
    ecx.v = WORK_DEPTH_BASE;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // imul	ebx,esi
    ebx.int_val *= esi.int_val;
    // imul	edx,esi
    edx.int_val *= esi.int_val;
    // add		eax,ebx
    eax.v += ebx.v;
    // add		ecx,edx
    ecx.v += edx.v;
    // dec		eax
    eax.v--;
    // sub		ecx,2
    ecx.v -= 2;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;

    // ; Swap integer and fractional parts of major edge starting value and delta and z gradient
	// ; Copy some values into perspective texture mappng workspace
	// ; Calculate offset of starting pixel in texture map
	// ;
    // mov		eax,work_main_i
    eax.v = work_main_i;
    // mov		ebx,work_main_d_i
    ebx.v = work_main_d_i;
    // ror		eax,16
    ROR16(eax);
    // cmp		ebx,80000000h
    CMP(ebx.v, 0x80000000);
    // adc		ebx,-1
    ADC(ebx.v, -1);
    // mov		ecx,work_pz_grad_x
    ecx.v = work_pz_grad_x;
    // ror		ebx,16
    ROR16(ebx);
    // cmp		ecx,80000000h
    CMP(ecx.v, 0x80000000);
    // adc		ecx,-1
    ADC(ecx.v, -1);


    // mov		edx,work_pi_grad_x
    edx.v = work_pi_grad_x;
	// 	ror		ecx,16
    ROR16(ecx);
	// 	cmp		edx,80000000h
    CMP(edx.v, 0x80000000);
	// 	adc		edx,-1
    ADC(edx.v, -1);

    // mov		work_main_i,eax
    work_main_i = eax.v;


    // mov		al,byte ptr work.awsl.u_current
    eax.l = work.awsl.u_current;

    // mov		work_main_d_i,ebx
    work_main_d_i = ebx.v;

    // mov		ah,byte ptr work.awsl.v_current
    eax.h = work.awsl.v_current;

    // mov		work.tsl.dz,ecx
    work.tsl.dz = ecx.v;

    // shl		al,3
    eax.l <<= 3;
    // mov		work.tsl._di,edx
    work.tsl.di = edx.v;

    // shr		eax,3
    eax.v >>= 3;
    // mov		ebx,work.pq.grad_x
    ebx.v = work.pq.grad_x;
    // and		eax,31*33
    eax.v &= 31*33;
    // mov		work.tsl.ddenominator,ebx
    work.tsl.ddenominator = ebx.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		eax,work.tsl.direction
    eax.v = work.tsl.direction;

    // ; Check scan direction and use appropriate rasteriser
	// ;
    // test	eax,eax
    // jnz		reversed
    if (eax.v != 0) {
        goto reversed;
    }
    // call    TrapeziumRender_ZPT_I8_D16_32_f
    TrapeziumRender_ZPTI_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_32_f
   TrapeziumRender_ZPTI_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // ret
    return;

reversed:

    // call    TrapeziumRender_ZPT_I8_D16_32_b
   TrapeziumRender_ZPTI_I8_D16(DIR_B, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_32_b
    TrapeziumRender_ZPTI_I8_D16(DIR_B, params, eFog_no, eBlend_no);
}

void BR_ASM_CALL TriangleRender_ZPTI_I8_D16_32_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
#ifdef FRANK_CARMA
// frank-carma: one copy of the trapezium and its scanline loops for
// each direction, the direction a constant in it (no per-pixel tests)
static __attribute__((noinline)) void TrapeziumRender_ZPT_I8_D16_F(tSize_specific_params *sized_params) {
    TrapeziumRender_ZPT_I8_D16(DIR_F, sized_params, eFog_no, eBlend_no);
}
static __attribute__((noinline)) void TrapeziumRender_ZPT_I8_D16_B(tSize_specific_params *sized_params) {
    TrapeziumRender_ZPT_I8_D16(DIR_B, sized_params, eFog_no, eBlend_no);
}
#define TrapeziumRender_ZPT_I8_D16(d, p, f, b) ((d) == DIR_F ? TrapeziumRender_ZPT_I8_D16_F(p) : TrapeziumRender_ZPT_I8_D16_B(p))
#endif

void BR_ASM_CALL TriangleRender_ZPT_I8_D16_32(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    tSize_specific_params *params = &size_specific_params[eTrapezium_size_32x32];
    TriangleSetup_ZPT(v0, v1, v2);
    // jc TriangleRasterise_ZT_I8_D16_32
    if (x86_state.cf) {
        TriangleRender_ZT_I8_D16_POW2(block, 5, 1, v0, v1, v2);
        return;
    }

    // ; Calculate address of first scanline in colour and depth buffers
	// ;
    // mov		esi,work_main_y
    esi.v = work_main_y;
    // mov		eax,work.colour.base
    eax.v = WORK_COLOUR_BASE;
    // dec		esi
    esi.v--;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,work.depth.base
    ecx.v = WORK_DEPTH_BASE;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // imul	ebx,esi
    ebx.int_val *= esi.int_val;
    // imul	edx,esi
    edx.int_val *= esi.int_val;
    // add		eax,ebx
    eax.v += ebx.v;
    // add		ecx,edx
    ecx.v += edx.v;
    // dec		eax
    eax.v--;
    // sub		ecx,2
    ecx.v -= 2;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;

    // ; Swap integer and fractional parts of major edge starting value and delta and z gradient
	// ; Copy some values into perspective texture mappng workspace
	// ; Calculate offset of starting pixel in texture map
	// ;
    // mov		eax,work_main_i
    eax.v = work_main_i;
    // mov		ebx,work_main_d_i
    ebx.v = work_main_d_i;
    // ror		eax,16
    ROR16(eax);
    // cmp		ebx,80000000h
    CMP(ebx.v, 0x80000000);
    // adc		ebx,-1
    ADC(ebx.v, -1);
    // mov		ecx,work_pz_grad_x
    ecx.v = work_pz_grad_x;
    // ror		ebx,16
    ROR16(ebx);
    // cmp		ecx,80000000h
    CMP(ecx.v, 0x80000000);
    // adc		ecx,-1
    ADC(ecx.v, -1);
    // mov		work_main_i,eax
    work_main_i = eax.v;
    // ror		ecx,16
    ROR16(ecx);
    // mov		al,byte ptr work.awsl.u_current
    eax.l = work.awsl.u_current;
    // mov		ah,byte ptr work.awsl.v_current
    eax.h = work.awsl.v_current;
    // mov		work_main_d_i,ebx
    work_main_d_i = ebx.v;
    // shl		al,3
    eax.l <<= 3;
    // mov		work.tsl.dz,ecx
    work.tsl.dz = ecx.v;
    // shr		eax,3
    eax.v >>= 3;
    // mov		ebx,work.pq.grad_x
    ebx.v = work.pq.grad_x;
    // and		eax,31*33
    eax.v &= 31*33;
    // mov		work.tsl.ddenominator,ebx
    work.tsl.ddenominator = ebx.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		eax,work.tsl.direction
    eax.v = work.tsl.direction;

    // ; Check scan direction and use appropriate rasteriser
	// ;
    // test	eax,eax
    // jnz		reversed
    if (eax.v != 0) {
        goto reversed;
    }
    // call    TrapeziumRender_ZPT_I8_D16_32_f
    TrapeziumRender_ZPT_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_32_f
   TrapeziumRender_ZPT_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // ret
    return;

reversed:

    // call    TrapeziumRender_ZPT_I8_D16_32_b
   TrapeziumRender_ZPT_I8_D16(DIR_B, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_64_b
    TrapeziumRender_ZPT_I8_D16(DIR_B, params, eFog_no, eBlend_no);
}

void BR_ASM_CALL TriangleRender_ZPTI_I8_D16_64(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    tSize_specific_params *params = &size_specific_params[eTrapezium_size_64x64];
    TriangleSetup_ZPTI(v0, v1, v2);
    // jc TriangleRasterise_ZTI_I8_D16_64
    if (x86_state.cf) {
        TriangleRender_ZTI_I8_D16_POW2(block, 6, 1, v0, v1, v2);
        return;
    }

    // ; Calculate address of first scanline in colour and depth buffers
	// ;
    // mov		esi,work_main_y
    esi.v = work_main_y;
    // mov		eax,work.colour.base
    eax.v = WORK_COLOUR_BASE;
    // dec		esi
    esi.v--;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,work.depth.base
    ecx.v = WORK_DEPTH_BASE;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // imul	ebx,esi
    ebx.int_val *= esi.int_val;
    // imul	edx,esi
    edx.int_val *= esi.int_val;
    // add		eax,ebx
    eax.v += ebx.v;
    // add		ecx,edx
    ecx.v += edx.v;
    // dec		eax
    eax.v--;
    // sub		ecx,2
    ecx.v -= 2;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;

    // ; Swap integer and fractional parts of major edge starting value and delta and z gradient
	// ; Copy some values into perspective texture mappng workspace
	// ; Calculate offset of starting pixel in texture map
	// ;
    // mov		eax,work_main_i
    eax.v = work_main_i;
    // mov		ebx,work_main_d_i
    ebx.v = work_main_d_i;
    // ror		eax,16
    ROR16(eax);
    // cmp		ebx,80000000h
    CMP(ebx.v, 0x80000000);
    // adc		ebx,-1
    ADC(ebx.v, -1);
    // mov		ecx,work_pz_grad_x
    ecx.v = work_pz_grad_x;
    // ror		ebx,16
    ROR16(ebx);
    // cmp		ecx,80000000h
    CMP(ecx.v, 0x80000000);
    // adc		ecx,-1
    ADC(ecx.v, -1);


    // mov		edx,work_pi_grad_x
    edx.v = work_pi_grad_x;
	// 	ror		ecx,16
    ROR16(ecx);
	// 	cmp		edx,80000000h
    CMP(edx.v, 0x80000000);
	// 	adc		edx,-1
    ADC(edx.v, -1);

    // mov		work_main_i,eax
    work_main_i = eax.v;


    // mov		al,byte ptr work.awsl.u_current
    eax.l = work.awsl.u_current;

    // mov		work_main_d_i,ebx
    work_main_d_i = ebx.v;

    // mov		ah,byte ptr work.awsl.v_current
    eax.h = work.awsl.v_current;

    // mov		work.tsl.dz,ecx
    work.tsl.dz = ecx.v;

    // shl		al,2
    eax.l <<= 2;
    // mov		work.tsl._di,edx
    work.tsl.di = edx.v;

    // shr		eax,2
    eax.v >>= 2;
    // mov		ebx,work.pq.grad_x
    ebx.v = work.pq.grad_x;
    // and		eax,63*65
    eax.v &= 63*65;
    // mov		work.tsl.ddenominator,ebx
    work.tsl.ddenominator = ebx.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		eax,work.tsl.direction
    eax.v = work.tsl.direction;

    // ; Check scan direction and use appropriate rasteriser
	// ;
    // test	eax,eax
    // jnz		reversed
    if (eax.v != 0) {
        goto reversed;
    }
    // call    TrapeziumRender_ZPT_I8_D16_64_f
    TrapeziumRender_ZPTI_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_64_f
   TrapeziumRender_ZPTI_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // ret
    return;

reversed:

    // call    TrapeziumRender_ZPT_I8_D16_64_b
   TrapeziumRender_ZPTI_I8_D16(DIR_B, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_64_b
    TrapeziumRender_ZPTI_I8_D16(DIR_B, params, eFog_no, eBlend_no);
}

void BR_ASM_CALL TriangleRender_ZPTI_I8_D16_64_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}

void BR_ASM_CALL TriangleRender_ZPT_I8_D16_64(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    tSize_specific_params *params = &size_specific_params[eTrapezium_size_64x64];
    TriangleSetup_ZPT(v0, v1, v2);
    // jc TriangleRasterise_ZT_I8_D16_64
    if (x86_state.cf) {
        TriangleRender_ZT_I8_D16_POW2(block, 6, 1, v0, v1, v2);
        return;
    }

    // ; Calculate address of first scanline in colour and depth buffers
	// ;
    // mov		esi,work_main_y
    esi.v = work_main_y;
    // mov		eax,work.colour.base
    eax.v = WORK_COLOUR_BASE;
    // dec		esi
    esi.v--;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,work.depth.base
    ecx.v = WORK_DEPTH_BASE;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // imul	ebx,esi
    ebx.int_val *= esi.int_val;
    // imul	edx,esi
    edx.int_val *= esi.int_val;
    // add		eax,ebx
    eax.v += ebx.v;
    // add		ecx,edx
    ecx.v += edx.v;
    // dec		eax
    eax.v--;
    // sub		ecx,2
    ecx.v -= 2;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;

    // ; Swap integer and fractional parts of major edge starting value and delta and z gradient
	// ; Copy some values into perspective texture mappng workspace
	// ; Calculate offset of starting pixel in texture map
	// ;
    // mov		eax,work_main_i
    eax.v = work_main_i;
    // mov		ebx,work_main_d_i
    ebx.v = work_main_d_i;
    // ror		eax,16
    ROR16(eax);
    // cmp		ebx,80000000h
    CMP(ebx.v, 0x80000000);
    // adc		ebx,-1
    ADC(ebx.v, -1);
    // mov		ecx,work_pz_grad_x
    ecx.v = work_pz_grad_x;
    // ror		ebx,16
    ROR16(ebx);
    // cmp		ecx,80000000h
    CMP(ecx.v, 0x80000000);
    // adc		ecx,-1
    ADC(ecx.v, -1);
    // mov		work_main_i,eax
    work_main_i = eax.v;
    // ror		ecx,16
    ROR16(ecx);
    // mov		al,byte ptr work.awsl.u_current
    eax.l = work.awsl.u_current;
    // mov		ah,byte ptr work.awsl.v_current
    eax.h = work.awsl.v_current;
    // mov		work_main_d_i,ebx
    work_main_d_i = ebx.v;
    // shl		al,2
    eax.l <<= 2;
    // mov		work.tsl.dz,ecx
    work.tsl.dz = ecx.v;
    // shr		eax,2
    eax.v >>= 2;
    // mov		ebx,work.pq.grad_x
    ebx.v = work.pq.grad_x;
    // and		eax,63*65
    eax.v &= 63*65;
    // mov		work.tsl.ddenominator,ebx
    work.tsl.ddenominator = ebx.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		eax,work.tsl.direction
    eax.v = work.tsl.direction;

    // ; Check scan direction and use appropriate rasteriser
	// ;
    // test	eax,eax
    // jnz		reversed
    if (eax.v != 0) {
        goto reversed;
    }
    // call    TrapeziumRender_ZPT_I8_D16_64_f
    TrapeziumRender_ZPT_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_64_f
   TrapeziumRender_ZPT_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // ret
    return;

reversed:

    // call    TrapeziumRender_ZPT_I8_D16_64_b
   TrapeziumRender_ZPT_I8_D16(DIR_B, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_64_b
    TrapeziumRender_ZPT_I8_D16(DIR_B, params, eFog_no, eBlend_no);

}

void BR_ASM_CALL TriangleRender_ZPTI_I8_D16_128(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    tSize_specific_params *params = &size_specific_params[eTrapezium_size_128x128];
    TriangleSetup_ZPTI(v0, v1, v2);
    // jc TriangleRasterise_ZTI_I8_D16_64
    if (x86_state.cf) {
        TriangleRender_ZTI_I8_D16_POW2(block, 7, 1, v0, v1, v2);
        return;
    }

    // ; Calculate address of first scanline in colour and depth buffers
	// ;
    // mov		esi,work_main_y
    esi.v = work_main_y;
    // mov		eax,work.colour.base
    eax.v = WORK_COLOUR_BASE;
    // dec		esi
    esi.v--;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,work.depth.base
    ecx.v = WORK_DEPTH_BASE;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // imul	ebx,esi
    ebx.int_val *= esi.int_val;
    // imul	edx,esi
    edx.int_val *= esi.int_val;
    // add		eax,ebx
    eax.v += ebx.v;
    // add		ecx,edx
    ecx.v += edx.v;
    // dec		eax
    eax.v--;
    // sub		ecx,2
    ecx.v -= 2;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;

    // ; Swap integer and fractional parts of major edge starting value and delta and z gradient
	// ; Copy some values into perspective texture mappng workspace
	// ; Calculate offset of starting pixel in texture map
	// ;
    // mov		eax,work_main_i
    eax.v = work_main_i;
    // mov		ebx,work_main_d_i
    ebx.v = work_main_d_i;
    // ror		eax,16
    ROR16(eax);
    // cmp		ebx,80000000h
    CMP(ebx.v, 0x80000000);
    // adc		ebx,-1
    ADC(ebx.v, -1);
    // mov		ecx,work_pz_grad_x
    ecx.v = work_pz_grad_x;
    // ror		ebx,16
    ROR16(ebx);
    // cmp		ecx,80000000h
    CMP(ecx.v, 0x80000000);
    // adc		ecx,-1
    ADC(ecx.v, -1);


    // mov		edx,work_pi_grad_x
    edx.v = work_pi_grad_x;
	// 	ror		ecx,16
    ROR16(ecx);
	// 	cmp		edx,80000000h
    CMP(edx.v, 0x80000000);
	// 	adc		edx,-1
    ADC(edx.v, -1);

    // mov		work_main_i,eax
    work_main_i = eax.v;


    // mov		al,byte ptr work.awsl.u_current
    eax.l = work.awsl.u_current;

    // mov		work_main_d_i,ebx
    work_main_d_i = ebx.v;

    // mov		ah,byte ptr work.awsl.v_current
    eax.h = work.awsl.v_current;

    // mov		work.tsl.dz,ecx
    work.tsl.dz = ecx.v;

    // shl		al,2
    eax.l <<= 1;
    // mov		work.tsl._di,edx
    work.tsl.di = edx.v;

    // shr		eax,2
    eax.v >>= 1;
    // mov		ebx,work.pq.grad_x
    ebx.v = work.pq.grad_x;
    // and		eax,63*65
    eax.v &= 127*129;
    // mov		work.tsl.ddenominator,ebx
    work.tsl.ddenominator = ebx.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		eax,work.tsl.direction
    eax.v = work.tsl.direction;

    // ; Check scan direction and use appropriate rasteriser
	// ;
    // test	eax,eax
    // jnz		reversed
    if (eax.v != 0) {
        goto reversed;
    }
    // call    TrapeziumRender_ZPT_I8_D16_128_f
    TrapeziumRender_ZPTI_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_128_f
   TrapeziumRender_ZPTI_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // ret
    return;

reversed:

    // call    TrapeziumRender_ZPT_I8_D16_128_b
   TrapeziumRender_ZPTI_I8_D16(DIR_B, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_64_b
    TrapeziumRender_ZPTI_I8_D16(DIR_B, params, eFog_no, eBlend_no);
}

void BR_ASM_CALL TriangleRender_ZPTI_I8_D16_128_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}

void BR_ASM_CALL TriangleRender_ZPT_I8_D16_128(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}

void BR_ASM_CALL TriangleRender_ZPTI_I8_D16_256(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    tSize_specific_params *params = &size_specific_params[eTrapezium_size_256x256];
    TriangleSetup_ZPTI(v0, v1, v2);
    // jc TriangleRasterise_ZTI_I8_D16_256
    if (x86_state.cf) {
        TriangleRender_ZTI_I8_D16_POW2(block, 8, 1, v0, v1, v2);
        return;
    }

    // ; Calculate address of first scanline in colour and depth buffers
	// ;
    // mov		esi,work_main_y
    esi.v = work_main_y;
    // mov		eax,work.colour.base
    eax.v = WORK_COLOUR_BASE;
    // dec		esi
    esi.v--;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,work.depth.base
    ecx.v = WORK_DEPTH_BASE;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // imul	ebx,esi
    ebx.int_val *= esi.int_val;
    // imul	edx,esi
    edx.int_val *= esi.int_val;
    // add		eax,ebx
    eax.v += ebx.v;
    // add		ecx,edx
    ecx.v += edx.v;
    // dec		eax
    eax.v--;
    // sub		ecx,2
    ecx.v -= 2;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;

    // ; Swap integer and fractional parts of major edge starting value and delta and z gradient
	// ; Copy some values into perspective texture mappng workspace
	// ; Calculate offset of starting pixel in texture map
	// ;
    // mov		eax,work_main_i
    eax.v = work_main_i;
    // mov		ebx,work_main_d_i
    ebx.v = work_main_d_i;
    // ror		eax,16
    ROR16(eax);
    // cmp		ebx,80000000h
    CMP(ebx.v, 0x80000000);
    // adc		ebx,-1
    ADC(ebx.v, -1);
    // mov		ecx,work_pz_grad_x
    ecx.v = work_pz_grad_x;
    // ror		ebx,16
    ROR16(ebx);
    // cmp		ecx,80000000h
    CMP(ecx.v, 0x80000000);
    // adc		ecx,-1
    ADC(ecx.v, -1);
    // mov		edx,work_pi_grad_x
    edx.v = work_pi_grad_x;
    // ror		ecx,16
    ROR16(ecx);
    // cmp		edx,80000000h
    CMP(edx.v, 0x80000000);
    // adc		edx,-1
    ADC(edx.v, -1);
    // mov		work_main_i,eax
    work_main_i = eax.v;
    // xor		eax,eax
    eax.v = 0;
    // mov		work_main_d_i,ebx
    work_main_d_i = ebx.v;
    // mov		al,byte ptr work.awsl.u_current
    eax.l = work.awsl.u_current & 0xff;
    // mov		work.tsl.dz,ecx
    work.tsl.dz = ecx.v;
    // mov		ah,byte ptr work.awsl.v_current
    eax.h = work.awsl.v_current & 0xff;
    // mov		work.tsl._di,edx
    work.tsl.di = edx.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		ebx,work.pq.grad_x
    ebx.v = work.pq.grad_x;
    // mov		work.tsl.ddenominator,ebx
    work.tsl.ddenominator = ebx.v;
    // mov		eax,work.tsl.direction
    eax.v = work.tsl.direction;

    // ; Check scan direction and use appropriate rasteriser
	// ;
    // test	eax,eax
    // jnz		reversed
    if (eax.v != 0) {
        goto reversed;
    }
    // call    TrapeziumRender_ZPTI_I8_D16_256_f
    TrapeziumRender_ZPTI_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPTI_I8_D16_256_f
   TrapeziumRender_ZPTI_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // ret
    return;

reversed:

    // call    TrapeziumRender_ZPTI_I8_D16_64_b
   TrapeziumRender_ZPTI_I8_D16(DIR_B, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPTI_I8_D16_64_b
    TrapeziumRender_ZPTI_I8_D16(DIR_B, params, eFog_no, eBlend_no);
}

void BR_ASM_CALL TriangleRender_ZPTI_I8_D16_256_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}

void BR_ASM_CALL TriangleRender_ZPT_I8_D16_256(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    tSize_specific_params *params = &size_specific_params[eTrapezium_size_256x256];
    TriangleSetup_ZPT(v0, v1, v2);
    // jc TriangleRasterise_ZT_I8_D16_256
    if (x86_state.cf) {
        TriangleRender_ZT_I8_D16_POW2(block, 8, 1, v0, v1, v2);
        return;
    }

    // ; Calculate address of first scanline in colour and depth buffers
	// ;
    // mov		esi,work_main_y
    esi.v = work_main_y;
    // mov		eax,work.colour.base
    eax.v = WORK_COLOUR_BASE;
    // dec		esi
    esi.v--;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,work.depth.base
    ecx.v = WORK_DEPTH_BASE;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // imul	ebx,esi
    ebx.int_val *= esi.int_val;
    // imul	edx,esi
    edx.int_val *= esi.int_val;
    // add		eax,ebx
    eax.v += ebx.v;
    // add		ecx,edx
    ecx.v += edx.v;
    // dec		eax
    eax.v--;
    // sub		ecx,2
    ecx.v -= 2;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;

    // ; Swap integer and fractional parts of major edge starting value and delta and z gradient
	// ; Copy some values into perspective texture mappng workspace
	// ; Calculate offset of starting pixel in texture map
	// ;
    // mov		eax,work_main_i
    eax.v = work_main_i;
    // mov		ebx,work_main_d_i
    ebx.v = work_main_d_i;
    // ror		eax,16
    ROR16(eax);
    // cmp		ebx,80000000h
    CMP(ebx.v, 0x80000000);
    // adc		ebx,-1
    ADC(ebx.v, -1);
    // mov		ecx,work_pz_grad_x
    ecx.v = work_pz_grad_x;
    // ror		ebx,16
    ROR16(ebx);
    // cmp		ecx,80000000h
    CMP(ecx.v, 0x80000000);
    // adc		ecx,-1
    ADC(ecx.v, -1);
    // mov		work_main_i,eax
    work_main_i = eax.v;
    // ror		ecx,16
    ROR16(ecx);
    // mov		work_main_d_i,ebx
    work_main_d_i = ebx.v;
    // xor eax,eax
    eax.v = 0;
    // mov		work.tsl.dz,ecx
    work.tsl.dz = ecx.v;
    // mov		al,byte ptr work.awsl.u_current
    eax.l = work.awsl.u_current;
    // mov		ebx,work.pq.grad_x
    ebx.v = work.pq.grad_x;
    // mov		ah,byte ptr work.awsl.v_current
    eax.h = work.awsl.v_current;
    // mov		work.tsl.ddenominator,ebx
    work.tsl.ddenominator = ebx.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		eax,work.tsl.direction
    eax.v = work.tsl.direction;

    // ; Check scan direction and use appropriate rasteriser
	// ;
    // test	eax,eax
    // jnz		reversed
    if (eax.v != 0) {
        goto reversed;
    }
    // call    TrapeziumRender_ZPT_I8_D16_256_f
    TrapeziumRender_ZPT_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_256_f
   TrapeziumRender_ZPT_I8_D16(DIR_F, params, eFog_no, eBlend_no);
    // ret
    return;

reversed:

    // call    TrapeziumRender_ZPT_I8_D16_256_b
   TrapeziumRender_ZPT_I8_D16(DIR_B, params, eFog_no, eBlend_no);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_256_b
    TrapeziumRender_ZPT_I8_D16(DIR_B, params, eFog_no, eBlend_no);
}

void BR_ASM_CALL TriangleRender_ZPTI_I8_D16_1024(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTI_I8_D16_1024_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPT_I8_D16_1024(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIF_I8_D16_32(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIF_I8_D16_32_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTF_I8_D16_32(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIF_I8_D16_64(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIF_I8_D16_64_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTF_I8_D16_64(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIF_I8_D16_128(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIF_I8_D16_128_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTF_I8_D16_128(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIF_I8_D16_256(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIF_I8_D16_256_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTF_I8_D16_256(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIF_I8_D16_1024(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIF_I8_D16_1024_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTF_I8_D16_1024(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIB_I8_D16_32(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIB_I8_D16_32_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTB_I8_D16_32(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIB_I8_D16_64(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIB_I8_D16_64_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTB_I8_D16_64(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    tSize_specific_params *params = &size_specific_params[eTrapezium_size_64x64];
#if ENABLE_PERSPECTIVE_CHEAT_FOR_BLEND==1
    TriangleSetup_ZPT(v0, v1, v2);
    // jc TriangleRasterise_ZTB_I8_D16_64
    if (x86_state.cf) {
        TriangleRender_ZTB_I8_D16_POW2(block, 6, 1, v0, v1, v2);
        return;
    }
#else
    TriangleSetup_ZPT_NOCHEAT(v0, v1, v2);
#endif

    // ; Calculate address of first scanline in colour and depth buffers
	// ;
    // mov		esi,work_main_y
    esi.v = work_main_y;
    // mov		eax,work.colour.base
    eax.v = WORK_COLOUR_BASE;
    // dec		esi
    esi.v--;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,work.depth.base
    ecx.v = WORK_DEPTH_BASE;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // imul	ebx,esi
    ebx.int_val *= esi.int_val;
    // imul	edx,esi
    edx.int_val *= esi.int_val;
    // add		eax,ebx
    eax.v += ebx.v;
    // add		ecx,edx
    ecx.v += edx.v;
    // dec		eax
    eax.v--;
    // sub		ecx,2
    ecx.v -= 2;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;

    // ; Swap integer and fractional parts of major edge starting value and delta and z gradient
	// ; Copy some values into perspective texture mappng workspace
	// ; Calculate offset of starting pixel in texture map
	// ;
    // mov		eax,work_main_i
    eax.v = work_main_i;
    // mov		ebx,work_main_d_i
    ebx.v = work_main_d_i;
    // ror		eax,16
    ROR16(eax);
    // cmp		ebx,80000000h
    CMP(ebx.v, 0x80000000);
    // adc		ebx,-1
    ADC(ebx.v, -1);
    // mov		ecx,work_pz_grad_x
    ecx.v = work_pz_grad_x;
    // ror		ebx,16
    ROR16(ebx);
    // cmp		ecx,80000000h
    CMP(ecx.v, 0x80000000);
    // adc		ecx,-1
    ADC(ecx.v, -1);
    // mov		work_main_i,eax
    work_main_i = eax.v;
    // ror		ecx,16
    ROR16(ecx);
    // mov		al,byte ptr work.awsl.u_current
    eax.l = work.awsl.u_current;
    // mov		ah,byte ptr work.awsl.v_current
    eax.h = work.awsl.v_current;
    // mov		work_main_d_i,ebx
    work_main_d_i = ebx.v;
    // shl		al,2
    eax.l <<= 2;
    // mov		work.tsl.dz,ecx
    work.tsl.dz = ecx.v;
    // shr		eax,2
    eax.v >>= 2;
    // mov		ebx,work.pq.grad_x
    ebx.v = work.pq.grad_x;
    // and		eax,63*65
    eax.v &= 63*65;
    // mov		work.tsl.ddenominator,ebx
    work.tsl.ddenominator = ebx.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		eax,work.tsl.direction
    eax.v = work.tsl.direction;

    // ; Check scan direction and use appropriate rasteriser
	// ;
    // test	eax,eax
    // jnz		reversed
    if (eax.v != 0) {
        goto reversed;
    }
    // call    TrapeziumRender_ZPTB_I8_D16_64_f
    TrapeziumRender_ZPT_I8_D16(DIR_F, params, eFog_no, eBlend_yes);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPTB_I8_D16_64_f
   TrapeziumRender_ZPT_I8_D16(DIR_F, params, eFog_no, eBlend_yes);
    // ret
    return;

reversed:

    // call    TrapeziumRender_ZPTB_I8_D16_64_b
   TrapeziumRender_ZPT_I8_D16(DIR_B, params, eFog_no, eBlend_yes);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPTB_I8_D16_64_b
    TrapeziumRender_ZPT_I8_D16(DIR_B, params, eFog_no, eBlend_yes);

}

void BR_ASM_CALL TriangleRender_ZPTIB_I8_D16_128(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIB_I8_D16_128_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTB_I8_D16_128(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIB_I8_D16_256(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIB_I8_D16_256_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTB_I8_D16_256(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    tSize_specific_params *params = &size_specific_params[eTrapezium_size_256x256];
#if ENABLE_PERSPECTIVE_CHEAT_FOR_BLEND==1
    TriangleSetup_ZPT(v0, v1, v2);
    // jc TriangleRasterise_ZTB_I8_D16_256
    if (x86_state.cf) {
        TriangleRender_ZTB_I8_D16_POW2(block, 8, 1, v0, v1, v2);
        return;
    }
#else
    TriangleSetup_ZPT_NOCHEAT(v0, v1, v2);
#endif

    // ; Calculate address of first scanline in colour and depth buffers
	// ;
    // mov		esi,work_main_y
    esi.v = work_main_y;
    // mov		eax,work.colour.base
    eax.v = WORK_COLOUR_BASE;
    // dec		esi
    esi.v--;
    // mov		ebx,work.colour.stride_b
    ebx.v = work.colour.stride_b;
    // mov		ecx,work.depth.base
    ecx.v = WORK_DEPTH_BASE;
    // mov		edx,work.depth.stride_b
    edx.v = work.depth.stride_b;
    // imul	ebx,esi
    ebx.int_val *= esi.int_val;
    // imul	edx,esi
    edx.int_val *= esi.int_val;
    // add		eax,ebx
    eax.v += ebx.v;
    // add		ecx,edx
    ecx.v += edx.v;
    // dec		eax
    eax.v--;
    // sub		ecx,2
    ecx.v -= 2;
    // mov		workspace.scanAddress,eax
    workspace.scanAddress = eax.v;
    // mov		workspace.depthAddress,ecx
    workspace.depthAddress = ecx.v;

    // ; Swap integer and fractional parts of major edge starting value and delta and z gradient
	// ; Copy some values into perspective texture mappng workspace
	// ; Calculate offset of starting pixel in texture map
	// ;
    // mov		eax,work_main_i
    eax.v = work_main_i;
    // mov		ebx,work_main_d_i
    ebx.v = work_main_d_i;
    // ror		eax,16
    ROR16(eax);
    // cmp		ebx,80000000h
    CMP(ebx.v, 0x80000000);
    // adc		ebx,-1
    ADC(ebx.v, -1);
    // mov		ecx,work_pz_grad_x
    ecx.v = work_pz_grad_x;
    // ror		ebx,16
    ROR16(ebx);
    // cmp		ecx,80000000h
    CMP(ecx.v, 0x80000000);
    // adc		ecx,-1
    ADC(ecx.v, -1);
    // mov		work_main_i,eax
    work_main_i = eax.v;
    // ror		ecx,16
    ROR16(ecx);
    // mov		work_main_d_i,ebx
    work_main_d_i = ebx.v;
    // xor eax,eax
    eax.v = 0;
    // mov		work.tsl.dz,ecx
    work.tsl.dz = ecx.v;
    // mov		al,byte ptr work.awsl.u_current
    eax.l = work.awsl.u_current;
    // mov		ebx,work.pq.grad_x
    ebx.v = work.pq.grad_x;
    // mov		ah,byte ptr work.awsl.v_current
    eax.h = work.awsl.v_current;
    // mov		work.tsl.ddenominator,ebx
    work.tsl.ddenominator = ebx.v;
    // mov		work.tsl.source,eax
    work.tsl.source = eax.v;
    // mov		eax,work.tsl.direction
    eax.v = work.tsl.direction;

    // ; Check scan direction and use appropriate rasteriser
	// ;
    // test	eax,eax
    // jnz		reversed
    if (eax.v != 0) {
        goto reversed;
    }
    // call    TrapeziumRender_ZPT_I8_D16_256_f
    TrapeziumRender_ZPT_I8_D16(DIR_F, params, eFog_no, eBlend_yes);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_256_f
   TrapeziumRender_ZPT_I8_D16(DIR_F, params, eFog_no, eBlend_yes);
    // ret
    return;

reversed:

    // call    TrapeziumRender_ZPT_I8_D16_64_b
   TrapeziumRender_ZPT_I8_D16(DIR_B, params, eFog_no, eBlend_yes);
    // mov		eax,work_bot_i
    eax.v = work_bot_i;
    // mov		ebx,work_bot_d_i
    ebx.v = work_bot_d_i;
    // mov		ecx,work_bot_count
    ecx.v = work_bot_count;
    // mov		work_top_i,eax
    work_top_i = eax.v;
    // mov		work_top_d_i,ebx
    work_top_d_i = ebx.v;
    // mov		work_top_count,ecx
    work_top_count = ecx.v;
    // call    TrapeziumRender_ZPT_I8_D16_64_b
    TrapeziumRender_ZPT_I8_D16(DIR_B, params, eFog_no, eBlend_yes);
}

void BR_ASM_CALL TriangleRender_ZPTIB_I8_D16_1024(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIB_I8_D16_1024_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTB_I8_D16_1024(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIFB_I8_D16_32(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIFB_I8_D16_32_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTFB_I8_D16_32(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIFB_I8_D16_64(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIFB_I8_D16_64_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTFB_I8_D16_64(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIFB_I8_D16_128(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIFB_I8_D16_128_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTFB_I8_D16_128(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIFB_I8_D16_256(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIFB_I8_D16_256_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTFB_I8_D16_256(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIFB_I8_D16_1024(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTIFB_I8_D16_1024_FLAT(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
void BR_ASM_CALL TriangleRender_ZPTFB_I8_D16_1024(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2) {
    // Not implemented
    BrAbort();
}
