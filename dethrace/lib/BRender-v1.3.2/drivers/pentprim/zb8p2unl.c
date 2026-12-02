#include "brender.h"
#include "fpsetup.h"
#include "x86emu.h"
#include <stdarg.h>
#include "work.h"
#include "stdio.h"
#include "common.h"
#include "fpwork.h"

// TriangleRender_ZT_I8_D16_POW2 3,_8
// TriangleRender_ZT_I8_D16_POW2 4,_16
// TriangleRender_ZT_I8_D16_POW2 5,_32
// TriangleRender_ZT_I8_D16_POW2 6,_64
// TriangleRender_ZT_I8_D16_POW2 7,_128
// TriangleRender_ZT_I8_D16_POW2 8,_256
// TriangleRender_ZT_I8_D16_POW2 10,_1024

// ;**************************
// ; UnLit Textured Power Of 2
// ;**************************

#ifdef FRANK_CARMA
#define DRAW_ZT_I8_D16_POW2 DRAW_ZT_I8_D16_POW2_x86
#endif
void DRAW_ZT_I8_D16_POW2(uint32_t *minorX, uint32_t *d_minorX, char direction, int32_t *halfCount, int pow2) {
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
// 	local drawPixel,drawLine,done,lineDrawn,noPlot,mask
	uint32_t mask=0;
// ; height test
	MAKE_N_LOW_BIT_MASK(&mask,pow2);

// 	mov ebp,ws.&half&Count
	ebp.v = *halfCount;
// 	mov edx,ws.s_z
	edx.v = ws.s_z;

// 	cmp ebp,0
// 	jl done
	if (ebp.int_val < 0) {
		goto frank_out;
	}

// 	mov ebx,ws.minorX
	ebx.v = *minorX;
// 	mov eax,ws.s_u
	eax.v = ws.s_u;

// 	mov ecx,ws.xm
	ecx.v = ws.xm;
// 	mov esi,ws.s_v
	esi.v = ws.s_v;

// 	mov ws.c_u,eax
	ws.c_u = eax.v;
// 	mov ws.c_v,esi
	ws.c_v = esi.v;

// 	mov edi,ws.scanAddress
	edi.v = ws.scanAddress;
// 	; unpaired instruction
drawLine:
// 	shr ebx,16
	ebx.v = ebx.v >> 16;
// 	mov ebp,ws.depthAddress
	ebp.v = ws.depthAddress;

// 	shr ecx,16
	ecx.v >>= 16;
// 	add edi,ebx
	edi.v += ebx.v;

// 	ror edx,16
	ROR16(edx);

// 	lea ebp,[ebp+2*ebx]
	ebp.v += ebx.v * 2;

// 	sub ecx,ebx
	ecx.v -= ebx.v;
// 	jg_d lineDrawn,direction
	JG_D(ecx.int_val, lineDrawn, direction);

drawPixel:
// 	shr esi,16-pow2
	esi.v >>= (16 - pow2);
// 	mov bl,[ebp+2*ecx]
	ebx.v = DEPTH_READ16(w_depth, ebp.v, ecx.v);

// 	shr eax,16
	eax.v >>= 16;
// 	and esi,mask shl pow2
	esi.v &= (mask << pow2);

// 	and eax,mask
	eax.v &= mask;
// 	mov bh,[ebp+2*ecx+1]

// 	or eax,esi
	eax.v |= esi.v;
// 	mov esi,w_texture
	esi.v = WORK_TEXTURE_BASE;

// 	cmp dx,bx ;two cycles
// 	ja noPlot
	if(edx.short_low > ebx.short_low) {
		goto noPlot;
	}


// 	mov al,[esi+eax]
	eax.v = ((uint8_t *)w_texture)[esi.v + eax.v];

// 	test al,al
// 	jz noPlot
	if(eax.v == 0) {
        goto noPlot;
    }

// 	mov [ebp+2*ecx],dl
// 	mov [ebp+2*ecx+1],dh
	DEPTH_WRITE16(w_depth, ebp.v, ecx.v, edx.short_low);
// 	mov [edi+ecx],al
	((uint8_t *)w_colour)[edi.v + ecx.v] = eax.l;

noPlot:
// 	mov ebx,ws.d_z_x
	ebx.v = ws.d_z_x;

// 	add_d edx,ebx,direction
	ADD_SET_CF_D(edx.v, ebx.v, direction);
// 	mov esi,ws.c_v
	esi.v = ws.c_v;

// 	adc_d edx,0,direction
	ADC_D(edx.v, 0, direction);
// 	mov ebx,ws.d_v_x
	ebx.v = ws.d_v_x;

// 	add_d esi,ebx,direction
	ADD_D(esi.v, ebx.v, direction);
// 	mov eax,ws.c_u
	eax.v = ws.c_u;

// 	mov ws.c_v,esi
	ws.c_v = esi.v;
// 	mov ebx,ws.d_u_x
	ebx.v = ws.d_u_x;

// 	add_d eax,ebx,direction
	ADD_D(eax.v, ebx.v, direction);
// 	inc_d ecx,direction
	INC_D(ecx.v, direction);

// 	mov ws.c_u,eax
	ws.c_u = eax.v;
// 	jle_d drawPixel,direction
	JLE_D(ecx.int_val, drawPixel, direction);

lineDrawn:
// ;perform per line updates

// 	mov ebp,ws.xm_f
	ebp.v = ws.xm_f;
// 	mov edi,ws.d_xm_f
	edi.v = ws.d_xm_f;

// 	add ebp,edi
	ADD_AND_SET_CF(ebp.v, edi.v);

// 	mov eax,ws.s_u
	eax.v = ws.s_u;

// 	sbb edx,edx
	SBB(edx.v, edx.v);
// 	mov ws.xm_f,ebp
	ws.xm_f = ebp.v;

// 	mov ebp,ws.depthAddress
	ebp.v = ws.depthAddress;
// 	mov ecx,w_depth_stride
	ecx.v = w_depth_stride;

// 	add ebp,ecx
	ebp.v += ecx.v;
// 	mov ecx,[ws.d_u_y_0+edx*8]
	ecx.v = ((uint32_t *)&ws.d_u_y_0)[2 * edx.int_val];

// 	mov ws.depthAddress,ebp
	ws.depthAddress = ebp.v;
// 	mov esi,ws.s_v
	esi.v = ws.s_v;

// 	add eax,ecx
	eax.v += ecx.v;
// 	mov ebx,[ws.d_v_y_0+edx*8]
	ebx.v = ((uint32_t *)&ws.d_v_y_0)[2 * edx.int_val];

// 	mov ws.s_u,eax
	ws.s_u = eax.v;
// 	add esi,ebx
	esi.v += ebx.v;

// 	mov ws.c_u,eax
	ws.c_u = eax.v;
// 	mov ws.c_v,esi
	ws.c_v = esi.v;

// 	mov ebp,ws.s_z
	ebp.v = ws.s_z;
// 	mov edx,[ws.d_z_y_0+edx*8]
	edx.v = ((uint32_t *)&ws.d_z_y_0)[2 * edx.int_val];

// 	mov ws.s_v,esi
	ws.s_v = esi.v;
// 	add edx,ebp
	edx.v += ebp.v;

// 	mov ws.s_z,edx
	ws.s_z = edx.v;
// 	mov edi,ws.scanAddress
	edi.v = ws.scanAddress;

// 	mov ebx,w_colour_stride
	ebx.v = w_colour_stride;
// 	mov ecx,ws.d_&minorX
	ecx.v = *d_minorX;

// 	add edi,ebx
	edi.v += ebx.v;
// 	mov ebx,ws.minorX
	ebx.v = *minorX;

// 	mov ws.scanAddress,edi
	ws.scanAddress = edi.v;
// 	add ebx,ecx
	ebx.v += ecx.v;

// 	mov ws.minorX,ebx
	*minorX = ebx.v;
// 	mov ecx,ws.xm
	ecx.v = ws.xm;

// 	mov ebp,ws.d_xm
	ebp.v = ws.d_xm;
// 	;unpaired instruction

// 	add ecx,ebp
	ecx.v += ebp.v;
// 	mov ebp,ws.&half&Count
	ebp.v = *halfCount;

// 	dec ebp
	ebp.v--;
// 	mov ws.xm,ecx
	ws.xm = ecx.v;

// 	mov ws.&half&Count,ebp
	*halfCount = ebp.v;
// 	jge drawLine
	if (*halfCount >= 0) {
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
#undef DRAW_ZT_I8_D16_POW2
/* frank-carma: the span loops in plain C (frank_draw_pow2.h) */
#include "frank_draw_pow2.h"

static __attribute__((noinline)) void DRAW_ZT_I8_D16_POW2_F(uint32_t *minorX, uint32_t *d_minorX, int32_t *halfCount, int pow2) {
    FRANK_DRAW_POW2(minorX, d_minorX, DIR_F, halfCount, pow2, 0);
}

static __attribute__((noinline)) void DRAW_ZT_I8_D16_POW2_B(uint32_t *minorX, uint32_t *d_minorX, int32_t *halfCount, int pow2) {
    FRANK_DRAW_POW2(minorX, d_minorX, DIR_B, halfCount, pow2, 0);
}

void DRAW_ZT_I8_D16_POW2(uint32_t *minorX, uint32_t *d_minorX, char direction, int32_t *halfCount, int pow2) {
    if (direction == DRAW_LR)
        DRAW_ZT_I8_D16_POW2_F(minorX, d_minorX, halfCount, pow2);
    else
        DRAW_ZT_I8_D16_POW2_B(minorX, d_minorX, halfCount, pow2);
}
#endif

void BR_ASM_CALL TriangleRender_ZT_I8_D16_POW2(brp_block *block, int pow2, int skip_setup, brp_vertex* v0, brp_vertex* v1, brp_vertex* v2) {
    /*
	brp_vertex *v0; // [esp+18h] [ebp+Ch]
    brp_vertex *v1; // [esp+1Ch] [ebp+10h]
    brp_vertex *v2; // [esp+20h] [ebp+14h]
	*/

	if (!skip_setup) {
		workspace.v0 = v0;
		workspace.v1 = v1;
		workspace.v2 = v2;

		TriangleSetup_ZT(v0, v1, v2);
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
		DRAW_ZT_I8_D16_POW2 (&workspace.x1, &workspace.d_x1, DRAW_LR,&workspace.topCount,pow2);
		DRAW_ZT_I8_D16_POW2 (&workspace.x2, &workspace.d_x2, DRAW_LR,&workspace.bottomCount,pow2);
	} else {
		DRAW_ZT_I8_D16_POW2 (&workspace.x1, &workspace.d_x1, DRAW_RL,&workspace.topCount,pow2);
		DRAW_ZT_I8_D16_POW2 (&workspace.x2, &workspace.d_x2, DRAW_RL,&workspace.bottomCount,pow2);
	}
}

void BR_ASM_CALL TriangleRender_ZT_I8_D16_8(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZT_I8_D16_POW2(block, 3, 0, v0, v1, v2);
}

void BR_ASM_CALL TriangleRender_ZT_I8_D16_16(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZT_I8_D16_POW2(block, 4, 0, v0, v1, v2);
}

void BR_ASM_CALL TriangleRender_ZT_I8_D16_32(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZT_I8_D16_POW2(block, 5, 0, v0, v1, v2);
}

void BR_ASM_CALL TriangleRender_ZT_I8_D16_64(brp_block *block, brp_vertex* v0, brp_vertex* v1, brp_vertex* v2) {
	TriangleRender_ZT_I8_D16_POW2(block, 6, 0, v0, v1, v2);
}

void BR_ASM_CALL TriangleRender_ZT_I8_D16_128(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZT_I8_D16_POW2(block, 7, 0, v0, v1, v2);
}

void BR_ASM_CALL TriangleRender_ZT_I8_D16_256(brp_block *block, brp_vertex* v0, brp_vertex* v1, brp_vertex* v2) {
	TriangleRender_ZT_I8_D16_POW2(block, 8, 0, v0, v1, v2);
}

void BR_ASM_CALL TriangleRender_ZT_I8_D16_1024(brp_block *block, brp_vertex *v0, brp_vertex *v1,brp_vertex *v2) {
    TriangleRender_ZT_I8_D16_POW2(block, 10, 0, v0, v1, v2);
}
