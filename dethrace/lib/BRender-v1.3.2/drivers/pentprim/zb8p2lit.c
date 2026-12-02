#include "brender.h"
#include "fpsetup.h"
#include "fpwork.h"
#include <stdarg.h>
#include "work.h"
#include "x86emu.h"
#include "common.h"

#ifdef FRANK_CARMA
#define DRAW_ZTI_I8_D16_POW2 DRAW_ZTI_I8_D16_POW2_x86
#endif
void DRAW_ZTI_I8_D16_POW2(uint32_t *minorX, uint32_t *d_minorX, char direction, int32_t *halfCount, int pow2) {
#ifdef FRANK_CARMA
    // frank-carma: the "registers", the flags and the workspace as
    // locals (see fti8pizp.c), written back on return; the pointer
    // arguments point into the workspace, they are moved to the copy
    x86_reg eax, ebx, ecx, edx, esi, edi, ebp;
    struct {
        uint32_t cf;
        uint32_t x86_swap;
    } x86_state = { 0, 0 };
    struct workspace_t ws = workspace;
#define FRANK_WS(p) ((__typeof__(p))((char *)&ws + ((char *)(p) - (char *)&workspace)))
    minorX = FRANK_WS(minorX);
    d_minorX = FRANK_WS(d_minorX);
    halfCount = FRANK_WS(halfCount);
#undef FRANK_WS
    void *const w_texture = work.texture.base;
    void *const w_shade = work.shade_table;
    void *const w_depth = work.depth.base;
    void *const w_colour = work.colour.base;
    const int32_t w_depth_stride = work.depth.stride_b;
    const int32_t w_colour_stride = work.colour.stride_b;
#else
#define ws workspace
#define w_texture work.texture.base
#define w_shade work.shade_table
#define w_depth work.depth.base
#define w_colour work.colour.base
#define w_depth_stride work.depth.stride_b
#define w_colour_stride work.colour.stride_b
#endif
    // local drawPixel,drawLine,done,lineDrawn,noPlot,mask
    uint32_t mask=0;
// ; height test
	MAKE_N_LOW_BIT_MASK(&mask,pow2);

    // mov edx,ws.&half&Count
    edx.v = *halfCount;
    // mov ebx,ws.s_z
    ebx.v = ws.s_z;
    // cmp edx,0
    // jl done
    if (edx.int_val < 0) {
        goto frank_out;
    }
    // mov edx,ws.minorX
    edx.v = *minorX;
    // mov esi,ws.s_i
    esi.v = ws.s_i;
    // mov ecx,ws.xm
    ecx.v = ws.xm;
    // mov eax,ws.s_u
    eax.v = ws.s_u;
    // mov ws.c_i,esi
    ws.c_i = esi.v;
    // mov edi,ws.s_v
    edi.v = ws.s_v;
    // mov ws.c_u,eax
    ws.c_u = eax.v;
    // mov ws.c_v,edi
    ws.c_v = edi.v;
    // mov ebp,ws.depthAddress
    ebp.v = ws.depthAddress;
drawLine:
    // shr edx,16
    edx.v >>= 16;
    // mov esi,ws.scanAddress
    esi.v = ws.scanAddress;
    // shr ecx,16
    ecx.v >>= 16;
    // add esi,edx
    esi.v += edx.v;
    // lea ebp,[ebp+2*edx]
    ebp.v += edx.v * 2;
    // mov ws.scratch0,esi
    ws.scratch0 = esi.v;
    // sub ecx,edx
    ecx.v -= edx.v;
    // jg_d lineDrawn,direction
    JG_D(ecx.int_val, lineDrawn, direction);
    // ror ebx,16
    ROR16(ebx);
    // mov ws.scratch1,ebp
    ws.scratch1 = ebp.v;
    // mov edi,ws.s_v
    edi.v = ws.s_v;

drawPixel:
    // shr eax,16
    eax.v >>= 16;
    // mov ebp,ws.scratch1
    ebp.v = ws.scratch1;
    // shr edi,16-pow2
    edi.v >>= (16-pow2);
    // and eax,mask
    eax.v &= mask;
    // mov esi,w_texture
    esi.v = WORK_TEXTURE_BASE;
    // and edi,mask shl pow2
    edi.v &= (mask << pow2);
    // mov dl,[ebp+2*ecx]
    edx.v = DEPTH_READ16(w_depth, ebp.v, ecx.v); //grab both bytes at once
    // or eax,edi
    eax.v |= edi.v;
    // mov dh,[ebp+2*ecx+1]
    // -
    // mov edi,w_shade
    edi.v = WORK_SHADE_BASE;
    // cmp bx,dx ;two cycles

    // mov al,[esi+eax]
    eax.l = ((uint8_t *)w_texture)[esi.v + eax.v];
    // mov ah,byte ptr[ws.c_i+2]
    eax.h = BYTE2(ws.c_i);
    // ja noPlot
    if (ebx.short_low > edx.short_low) {
        goto noPlot;
    }
    // test al,al
    int original_pixel_is_0 = eax.l == 0;
    // mov esi,ws.scratch0
    esi.v = ws.scratch0;
    // mov al,[edi+eax]
    eax.l = ((uint8_t *)w_shade)[edi.v + eax.v]; // get lit pixel
    // jz noPlot
    if (original_pixel_is_0) {
        goto noPlot;
    }
    // mov [ebp+2*ecx],bx ;two cycles
    DEPTH_WRITE16(w_depth, ebp.v, ecx.v, ebx.short_low);
    // mov [esi+ecx],al
    ((uint8_t *)w_colour)[esi.v + ecx.v] = eax.l;

noPlot:
    // mov eax,ws.c_i
    eax.v = ws.c_i;
    // mov ebp,ws.d_z_x
    ebp.v = ws.d_z_x;
    // add_d ebx,ebp,direction
    ADD_SET_CF_D(ebx.v, ebp.v, direction);
    // mov esi,ws.d_i_x
    esi.v = ws.d_i_x;
    // adc_d ebx,0,direction
    ADC_D(ebx.v, 0, direction);
    // mov edi,ws.c_v
    edi.v = ws.c_v;
    // add_d eax,esi,direction
    ADD_D(eax.v, esi.v, direction);
    // mov ebp,ws.d_v_x
    ebp.v = ws.d_v_x;
    // add_d edi,ebp,direction
    ADD_D(edi.v, ebp.v, direction);
    // mov ws.c_i,eax
    ws.c_i = eax.v;
    // mov eax,ws.c_u
    eax.v = ws.c_u;
    // mov ebp,ws.d_u_x
    ebp.v = ws.d_u_x;
    // add_d eax,ebp,direction
    ADD_D(eax.v, ebp.v, direction);
    // mov ws.c_v,edi
    ws.c_v = edi.v;
    // mov ws.c_u,eax
    ws.c_u = eax.v;
    // inc_d ecx,direction
    INC_D(ecx.v, direction);
    // ; cycle wasted
    // jle_d drawPixel,direction
    JLE_D(ecx.int_val, drawPixel, direction);

lineDrawn:
    // ;perform per line updates

    // mov ebp,ws.xm_f
    ebp.v = ws.xm_f;
    // mov edi,ws.d_xm_f
    edi.v = ws.d_xm_f;
    // add ebp,edi
    ADD_AND_SET_CF(ebp.v, edi.v);
    // mov edi,ws.s_i
    edi.v = ws.s_i;
    // sbb edx,edx
    SBB(edx.v, edx.v);
    // mov ws.xm_f,ebp
    ws.xm_f = ebp.v;
    // mov ebx,ws.s_z
    ebx.v = ws.s_z;
    // mov ebp,ws.depthAddress
    ebp.v = ws.depthAddress;
    // mov esi,[ws.d_i_y_0+edx*8]
    esi.v = ((uint32_t *)&ws.d_i_y_0)[2 * edx.int_val];
    // mov eax,ws.s_u
    eax.v = ws.s_u;
    // add edi,esi
    edi.v += esi.v;
    // mov ecx,[ws.d_z_y_0+edx*8]
    ecx.v = ((uint32_t *)&ws.d_z_y_0)[2 * edx.int_val];
    // mov ws.c_i,edi
    ws.c_i = edi.v;
    // add ebx,ecx
    ebx.v += ecx.v;
    // mov ws.s_i,edi
    ws.s_i = edi.v;
    // mov ws.s_z,ebx
    ws.s_z = ebx.v;
    // mov ecx,[ws.d_u_y_0+edx*8]
    ecx.v = ((uint32_t *)&ws.d_u_y_0)[2 * edx.int_val];
    // mov edi,ws.s_v
    edi.v = ws.s_v;
    // add eax,ecx
    eax.v += ecx.v;
    // mov esi,[ws.d_v_y_0+edx*8]
    esi.v = ((uint32_t *)&ws.d_v_y_0)[2 * edx.int_val];
    // mov ws.s_u,eax
    ws.s_u = eax.v;
    // add edi,esi
    edi.v += esi.v;
    // mov ws.c_u,eax
    ws.c_u = eax.v;
    // mov ws.c_v,edi
    ws.c_v = edi.v;
    // mov ws.s_v,edi
    ws.s_v = edi.v;
    // mov ecx,w_depth_stride
    ecx.v = w_depth_stride;
    // add ebp,ecx
    ebp.v += ecx.v;
    // mov edi,ws.scanAddress
    edi.v = ws.scanAddress;
    // mov ws.depthAddress,ebp
    ws.depthAddress = ebp.v;
    // mov esi,w_colour_stride
    esi.v = w_colour_stride;
    // add edi,esi
    edi.v += esi.v;
    // mov edx,ws.minorX
    edx.v = *minorX;
    // mov ws.scanAddress,edi
    ws.scanAddress = edi.v;
    // mov ecx,ws.d_&minorX
    ecx.v = *d_minorX;
    // add edx,ecx
    edx.v += ecx.v;
    // mov ecx,ws.xm
    ecx.v = ws.xm;
    // mov esi,ws.d_xm
    esi.v = ws.d_xm;
    // mov ws.minorX,edx
    *minorX = edx.v;
    // add ecx,esi
    ecx.v += esi.v;
    // mov esi,ws.&half&Count
    esi.v = *halfCount;
    // dec esi
    esi.v--;
    // mov ws.xm,ecx
    ws.xm = ecx.v;
    // mov ws.&half&Count,esi
    *halfCount = esi.v;
    // jge drawLine
    if (esi.int_val >= 0) {
        goto drawLine;
    }
frank_out:
#ifdef FRANK_CARMA
    workspace = ws;
#else
#undef ws
#undef w_texture
#undef w_shade
#undef w_depth
#undef w_colour
#undef w_depth_stride
#undef w_colour_stride
#endif
    ;
}
#ifdef FRANK_CARMA
#undef DRAW_ZTI_I8_D16_POW2
/* frank-carma: the span loops in plain C (frank_draw_pow2.h) */
#include "frank_draw_pow2.h"

static __attribute__((noinline)) void DRAW_ZTI_I8_D16_POW2_F(uint32_t *minorX, uint32_t *d_minorX, int32_t *halfCount, int pow2) {
    FRANK_DRAW_POW2(minorX, d_minorX, DIR_F, halfCount, pow2, 1);
}

static __attribute__((noinline)) void DRAW_ZTI_I8_D16_POW2_B(uint32_t *minorX, uint32_t *d_minorX, int32_t *halfCount, int pow2) {
    FRANK_DRAW_POW2(minorX, d_minorX, DIR_B, halfCount, pow2, 1);
}

void DRAW_ZTI_I8_D16_POW2(uint32_t *minorX, uint32_t *d_minorX, char direction, int32_t *halfCount, int pow2) {
    if (direction == DRAW_LR)
        DRAW_ZTI_I8_D16_POW2_F(minorX, d_minorX, halfCount, pow2);
    else
        DRAW_ZTI_I8_D16_POW2_B(minorX, d_minorX, halfCount, pow2);
}
#endif

void BR_ASM_CALL TriangleRender_ZTI_I8_D16_POW2(brp_block *block, int pow2, int skip_setup, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    /*
	brp_vertex *v0; // [esp+18h] [ebp+Ch]
    brp_vertex *v1; // [esp+1Ch] [ebp+10h]
    brp_vertex *v2; // [esp+20h] [ebp+14h]
    */

	if (!skip_setup) {
		workspace.v0 = v0;
		workspace.v1 = v1;
		workspace.v2 = v2;

		TriangleSetup_ZTI(v0, v1, v2);
	}

	intptr_t cb = 0;
    intptr_t db = 0;

// ;										st(0)		st(1)		st(2)		st(3)		st(4)		st(5)		st(6)		st(7)
// 	fild work.colour.base			;	cb
	FILD(cb);
// 	fild workspace.t_y				;	ty			cb
	FILD(workspace.t_y);
// 	fild work.depth.base			;	db			ty			cb
	FILD(db);
// 	fild work.colour.stride_b		;	cs			db			ty			cb
	FILD(work.colour.stride_b);
// 	fild work.depth.stride_b		;	ds			cs			db			ty			cb
	FILD(work.depth.stride_b);
// 	fxch st(4)						;	cb			cs			db			ty			ds
	FXCH(4);
// 	fsub fp_one						;	cb-1		cs			db			ty			ds
	FSUB(fp_one);
// 	 fxch st(3)						;	ty			cs			db			cb-1		ds
	FXCH(3);
// 	fsub fp_one						;	ty-1		cs			db			cb-1		ds
	FSUB(fp_one);
// 	fxch st(2)						;	db			cs			ty-1		cb-1		ds
	FXCH(2);
// 	fsub fp_two						;	db-2		cs			ty-1		cb-1		ds
	FSUB(fp_two);
// 	 fxch st(3)						;	cb-1		cs			ty-1		db-2		ds
	FXCH(3);
// 	fadd fp_conv_d					;	cb-1I		cs			ty-1		db-2		ds
	FADD(fp_conv_d);
// 	 fxch st(1)						;	cs			cb-1I		ty-1		db-2		ds
	FXCH(1);
// 	fmul st,st(2)					;	csy			cb-1I		ty-1		db-2		ds
	FMUL_ST(0, 2);
// 	 fxch st(3)						;	db-2		cb-1I		ty-1		csy			ds
	FXCH(3);
// 	fadd fp_conv_d					;	db-2I		cb-1I		ty-1		csy			ds
	FADD(fp_conv_d);
// 	 fxch st(2)						;	ty-1		cb-1I		db-2I		csy			ds
	FXCH(2);
// 	fmulp st(4),st					;	cb-1I		db-2I		csy			dsy
	FMULP_ST(4, 0);
// 	faddp st(2),st					;	db-2I		ca			dsy
	FADDP_ST(2, 0);
// 	;x-stall
// 	mov eax,workspace.xm
    eax.v = workspace.xm;
// 	mov ebx,workspace.d_xm
	ebx.v = workspace.d_xm;

// 	faddp st(2),st					;	ca			da
	FADDP_ST(2, 0);
// 	;x-stall
// 	;x-stall

// 	shl eax,16
	eax.v <<= 16;
// 	mov edx,workspace.d_z_x
	edx.v = workspace.d_z_x;

// 	shl ebx,16
	ebx.v <<= 16;
// 	mov workspace.xm_f,eax
	workspace.xm_f = eax.v;

// 	fstp qword ptr workspace.scanAddress
	FSTP64(&workspace.scanAddress_double);
// 	fstp qword ptr workspace.depthAddress
	FSTP64(&workspace.depthAddress_double);

// 	mov workspace.d_xm_f,ebx
	workspace.d_xm_f = ebx.v;
// 	cmp edx,80000000
	CMP(edx.v, 0x80000000);

// 	adc edx,-1
	ADC(edx.v, -1);

// 	mov	eax,workspace.flip
	eax.v = workspace.flip;

// 	ror edx,16
    ROR16(edx);

// 	test eax,eax

// 	mov workspace.d_z_x,edx
	workspace.d_z_x = edx.v;
// 	jnz	drawRL

// 	DRAW_ZT_I8_D16_POW2 x1,DRAW_LR,top,pow2
// 	DRAW_ZT_I8_D16_POW2 x2,DRAW_LR,bottom,pow2
// 	ret

// drawRL:
// 	DRAW_ZT_I8_D16_POW2 x1,DRAW_RL,top,pow2
// 	DRAW_ZT_I8_D16_POW2 x2,DRAW_RL,bottom,pow2
// 	ret
// eax is 0, ZF=1
	if (eax.v == 0) {
		DRAW_ZTI_I8_D16_POW2 (&workspace.x1, &workspace.d_x1, DRAW_LR,&workspace.topCount,pow2);
		DRAW_ZTI_I8_D16_POW2 (&workspace.x2, &workspace.d_x2, DRAW_LR,&workspace.bottomCount,pow2);
	} else {
		DRAW_ZTI_I8_D16_POW2 (&workspace.x1, &workspace.d_x1, DRAW_RL,&workspace.topCount,pow2);
		DRAW_ZTI_I8_D16_POW2 (&workspace.x2, &workspace.d_x2, DRAW_RL,&workspace.bottomCount,pow2);
	}
}

void BR_ASM_CALL TriangleRender_ZTI_I8_D16_8(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZTI_I8_D16_POW2(block, 3, 0, v0, v1, v2);
}
void BR_ASM_CALL TriangleRender_ZTI_I8_D16_16(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZTI_I8_D16_POW2(block, 4, 0, v0, v1, v2);
}
void BR_ASM_CALL TriangleRender_ZTI_I8_D16_32(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZTI_I8_D16_POW2(block, 5, 0, v0, v1, v2);
}
void BR_ASM_CALL TriangleRender_ZTI_I8_D16_64(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
	TriangleRender_ZTI_I8_D16_POW2(block, 6, 0, v0, v1, v2);
}
void BR_ASM_CALL TriangleRender_ZTI_I8_D16_128(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZTI_I8_D16_POW2(block, 7, 0, v0, v1, v2);
}
void BR_ASM_CALL TriangleRender_ZTI_I8_D16_256(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZTI_I8_D16_POW2(block, 8, 0, v0, v1, v2);
}
void BR_ASM_CALL TriangleRender_ZTI_I8_D16_1024(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZTI_I8_D16_POW2(block, 10, 0, v0, v1, v2);
}
