// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// $Id:$
//
// Copyright (C) 1993-1996 by id Software, Inc.
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// $Log:$
//
// DESCRIPTION:
//	DOOM graphics stuff for X11, UNIX.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] = "$Id: i_x.c,v 1.6 1997/02/03 22:45:10 b1 Exp $";

#include "config.h"
#include "v_video.h"
#include "m_argv.h"
#include "d_event.h"
#include "d_main.h"
#include "i_video.h"
#include "i_system.h"
#include "z_zone.h"

#include "tables.h"
#include "doomkeys.h"

#include "doomgeneric.h"

#include <stdbool.h>
#include <stdlib.h>

#include <fcntl.h>

#include <stdarg.h>

#include <sys/types.h>

//#define CMAP256

struct FB_BitField
{
	uint32_t offset;			/* beginning of bitfield	*/
	uint32_t length;			/* length of bitfield		*/
};

struct FB_ScreenInfo
{
	uint32_t xres;			/* visible resolution		*/
	uint32_t yres;
	uint32_t xres_virtual;		/* virtual resolution		*/
	uint32_t yres_virtual;

	uint32_t bits_per_pixel;		/* guess what			*/
	
							/* >1 = FOURCC			*/
	struct FB_BitField red;		/* bitfield in s_Fb mem if true color, */
	struct FB_BitField green;	/* else only length is significant */
	struct FB_BitField blue;
	struct FB_BitField transp;	/* transparency			*/
};

static struct FB_ScreenInfo s_Fb;
int fb_scaling = 1;
int usemouse = 0;


#ifdef CMAP256

boolean palette_changed;
struct color colors[256];

#else  // CMAP256

static struct color colors[256];


#endif  // CMAP256

void I_GetEvent(void);

// The screen buffer; this is modified to draw things to the screen

byte *I_VideoBuffer = NULL;

// If true, game is running as a screensaver

boolean screensaver_mode = false;

// Flag indicating whether the screen is currently visible:
// when the screen isnt visible, don't render the screen

boolean screenvisible;

// Mouse acceleration
//
// This emulates some of the behavior of DOS mouse drivers by increasing
// the speed when the mouse is moved fast.
//
// The mouse input values are input directly to the game, but when
// the values exceed the value of mouse_threshold, they are multiplied
// by mouse_acceleration to increase the speed.

float mouse_acceleration = 2.0;
int mouse_threshold = 10;

// Gamma correction level to use

int usegamma = 0;

typedef struct
{
	byte r;
	byte g;
	byte b;
} col_t;

// Palette converted to RGB565

static uint16_t rgb565_palette[256];

void cmap_to_rgb565(uint16_t * out, uint8_t * in, int in_pixels)
{
    int i, j;
    struct color c;
    uint16_t r, g, b;

    for (i = 0; i < in_pixels; i++)
    {
        c = colors[*in]; 
        r = ((uint16_t)(c.r >> 3)) << 11;
        g = ((uint16_t)(c.g >> 2)) << 5;
        b = ((uint16_t)(c.b >> 3)) << 0;
        *out = (r | g | b);

        in++;
        for (j = 0; j < fb_scaling; j++) {
            out++;
        }
    }
}

void cmap_to_fb(uint8_t *out, uint8_t *in, int in_pixels)
{
    int i, k;
    struct color c;
    uint32_t pix;

    for (i = 0; i < in_pixels; i++)
    {
        c = colors[*in];  // R:8 G:8 B:8

        if (s_Fb.bits_per_pixel == 16)
        {
            // RGB565 packing
            uint16_t p = ((c.r & 0xF8) << 8) |
                         ((c.g & 0xFC) << 3) |
                         (c.b >> 3);

#ifdef SYS_BIG_ENDIAN
            p = swapeLE16(p); // can't use SHORT() because this needs to stay unsigned
#endif
            for (k = 0; k < fb_scaling; k++) {
                *(uint16_t *)out = p;
                out += 2;
            }
        }
        else if (s_Fb.bits_per_pixel == 32)
        {
            // Assuming RGBA8888
            pix = (c.r << s_Fb.red.offset) |
                  (c.g << s_Fb.green.offset) |
                  (c.b << s_Fb.blue.offset);

#ifdef SYS_BIG_ENDIAN
            pix = swapLE32(pix);
#endif
            for (k = 0; k < fb_scaling; k++) {
                *(uint32_t *)out = pix;
                out += 4;
            }
        }
        else {
            // no clue how to convert this
            I_Error("No idea how to convert %d bpp pixels", s_Fb.bits_per_pixel);
        }

        in++;
    }
}

void I_InitGraphics (void)
{
    int i, gfxmodeparm;
    char *mode;

	memset(&s_Fb, 0, sizeof(struct FB_ScreenInfo));
	s_Fb.xres = DOOMGENERIC_RESX;
	s_Fb.yres = DOOMGENERIC_RESY;
	s_Fb.xres_virtual = s_Fb.xres;
	s_Fb.yres_virtual = s_Fb.yres;

#ifdef CMAP256

	s_Fb.bits_per_pixel = 8;

#else  // CMAP256

	gfxmodeparm = M_CheckParmWithArgs("-gfxmode", 1);

	if (gfxmodeparm) {
		mode = myargv[gfxmodeparm + 1];
	}
	else {
		// default to rgba8888 like the old behavior, for compatibility
		// maybe could warn here?
		mode = "rgba8888";
	}

	if (strcmp(mode, "rgba8888") == 0) {
		// default mode
		s_Fb.bits_per_pixel = 32;

		s_Fb.blue.length = 8;
		s_Fb.green.length = 8;
		s_Fb.red.length = 8;
		s_Fb.transp.length = 8;

		s_Fb.blue.offset = 0;
		s_Fb.green.offset = 8;
		s_Fb.red.offset = 16;
		s_Fb.transp.offset = 24;
	}

	else if (strcmp(mode, "rgb565") == 0) {
		s_Fb.bits_per_pixel = 16;

		s_Fb.blue.length = 5;
		s_Fb.green.length = 6;
		s_Fb.red.length = 5;
		s_Fb.transp.length = 0;

		s_Fb.blue.offset = 11;
		s_Fb.green.offset = 5;
		s_Fb.red.offset = 0;
		s_Fb.transp.offset = 16;
	}
	else
		I_Error("Unknown gfxmode value: %s\n", mode);


#endif  // CMAP256

    printf("I_InitGraphics: framebuffer: x_res: %d, y_res: %d, x_virtual: %d, y_virtual: %d, bpp: %d\n",
            s_Fb.xres, s_Fb.yres, s_Fb.xres_virtual, s_Fb.yres_virtual, s_Fb.bits_per_pixel);

    printf("I_InitGraphics: framebuffer: RGBA: %d%d%d%d, red_off: %d, green_off: %d, blue_off: %d, transp_off: %d\n",
            s_Fb.red.length, s_Fb.green.length, s_Fb.blue.length, s_Fb.transp.length, s_Fb.red.offset, s_Fb.green.offset, s_Fb.blue.offset, s_Fb.transp.offset);

    printf("I_InitGraphics: DOOM screen size: w x h: %d x %d\n", SCREENWIDTH, SCREENHEIGHT);


    i = M_CheckParmWithArgs("-scaling", 1);
    if (i > 0) {
        i = atoi(myargv[i + 1]);
        fb_scaling = i;
        printf("I_InitGraphics: Scaling factor: %d\n", fb_scaling);
    } else {
        fb_scaling = s_Fb.xres / SCREENWIDTH;
        if (s_Fb.yres / SCREENHEIGHT < fb_scaling)
            fb_scaling = s_Fb.yres / SCREENHEIGHT;
        printf("I_InitGraphics: Auto-scaling factor: %d\n", fb_scaling);
    }


    /* Allocate screen to draw to */
#ifndef DOOM_VBUF_SDRAM
	/* Draw into internal SRAM1 (64,000 B at 0x20000000; the draw loops sit in
	 * SRAM3 at 0x20020000, see R_SramInit): the column loops write one byte
	 * per pixel, 320 bytes apart, which costs a full bus access on SDRAM.
	 * timedemo 9.41 -> 10.48 fps. */
	I_VideoBuffer = (byte*)0x20000000u;
#else
	I_VideoBuffer = (byte*)Z_Malloc (SCREENWIDTH * SCREENHEIGHT, PU_STATIC, NULL);  // For DOOM to draw on
#endif

	screenvisible = true;

    extern void I_InitInput(void);
    I_InitInput();
}

void I_ShutdownGraphics (void)
{
#ifdef DOOM_VBUF_SDRAM
	Z_Free (I_VideoBuffer);
#endif
}

void I_StartFrame (void)
{

}

void I_StartTic (void)
{
	I_GetEvent();
}

void I_UpdateNoBlit (void)
{
}

//
// I_FinishUpdate
//
#include <linux/fb.h>
#include <time.h>
extern struct fb_fix_screeninfo finfo;
extern void DG_DrawFrame(void);   /* backend present hook (page flip on DRM) */
extern uint64_t g_rot_us;         /* perf: rotation/copy loop time (us) */

int dg_x_offset = 20;   /* panel-column left margin of the rotated game (backend overrides) */

// I_Rotate: DOOM 320x200 -> the panel's 200x320, one 4x4 byte block per
// inner step. Words a, b, c, d hold 4 pixels of rows i..i+3; output column
// k (panel row) gets byte k of each: (a_k, b_k, c_k, d_k). With the M4 DSP
// ops that is UXTB16 (bytes 0,2 or, with ROR #8, 1,3 of a word), ORR with
// the shift folded in, then PKHBT/PKHTB to join halfwords: 16 data ops per
// 16 pixels instead of 30 byte extract/insert ops, which GCC does not find
// on its own. .text runs from SDRAM with no I-cache (~2.4 cycles per
// instruction byte), so the shorter loop is the speedup.
// out = panel address of game column 0 of row 0 (panel row 319).
// In "sramcode", so R_SramInit copies it to SRAM3 with the draw loops: no
// calls and no literal-pool loads in here, it must run from any address.
#define UXTB16(x)        ({ uint32_t r_; __asm__("uxtb16 %0, %1" : "=r"(r_) : "r"(x)); r_; })
#define UXTB16_ROR8(x)   ({ uint32_t r_; __asm__("uxtb16 %0, %1, ror #8" : "=r"(r_) : "r"(x)); r_; })
#define PKHBT16(lo, hi)  ({ uint32_t r_; __asm__("pkhbt %0, %1, %2, lsl #16" : "=r"(r_) : "r"(lo), "r"(hi)); r_; })
#define PKHTB16(hi, lo)  ({ uint32_t r_; __asm__("pkhtb %0, %1, %2, asr #16" : "=r"(r_) : "r"(hi), "r"(lo)); r_; })

__attribute__((section("sramcode"), noinline))
static void I_Rotate(const uint8_t *in, uint8_t *out, int stride)
{
    for (int i = 0; i < SCREENHEIGHT; i += 4) {
        const uint32_t *p = (const uint32_t *)(in + i * SCREENWIDTH);
        uint8_t *o = out + i;
        for (int j = 0; j < SCREENWIDTH / 4; j++, p++, o -= 4 * stride) {
            uint32_t a = p[0], b = p[SCREENWIDTH / 4];
            uint32_t c = p[SCREENWIDTH / 2], d = p[3 * SCREENWIDTH / 4];
            uint32_t ab02 = UXTB16(a) | (UXTB16(b) << 8);            /* a0 b0 a2 b2 */
            uint32_t ab13 = UXTB16_ROR8(a) | (UXTB16_ROR8(b) << 8);  /* a1 b1 a3 b3 */
            uint32_t cd02 = UXTB16(c) | (UXTB16(d) << 8);
            uint32_t cd13 = UXTB16_ROR8(c) | (UXTB16_ROR8(d) << 8);
            *(uint32_t *)(o             ) = PKHBT16(ab02, cd02);     /* column 4j+0 */
            *(uint32_t *)(o -     stride) = PKHBT16(ab13, cd13);     /* column 4j+1 */
            *(uint32_t *)(o - 2 * stride) = PKHTB16(cd02, ab02);     /* column 4j+2 */
            *(uint32_t *)(o - 3 * stride) = PKHTB16(cd13, ab13);     /* column 4j+3 */
        }
    }
}

i_rotate_t I_RotateFn = I_Rotate;

void I_FinishUpdate (void)
{
    uint8_t *line_in;
    uint8_t *line_out;
    line_in  = (uint8_t *) I_VideoBuffer;
    line_out = (uint8_t *) DG_ScreenBuffer;
    /* Rotate DOOM 320x200 -> 200x320 for the 240-wide portrait panel. Both axes
     * reversed vs. the naive map (the other 90-degree direction) so it isn't
     * upside-down. dg_x_offset = left margin in panel columns: 20 centres it
     * (standalone), 0 left-aligns it to [0..199] leaving [200..239] for buttons
     * (cellphone app). Backends set dg_x_offset in DG_Init.
     *
     * The panel buffer holds raw 8-bit palette indices (DRM_FORMAT_C8): the
     * LTDC's hardware CLUT does index -> RGB during scan-out (see I_SetPalette
     * / DG_SetPalette), so this loop only ever moves bytes -- no per-pixel
     * color conversion runs on the CPU. */
    const int stride = finfo.line_length;   /* bytes per panel row (1 byte/pixel) */
    struct timespec _ta, _tb;
    clock_gettime(CLOCK_MONOTONIC, &_ta);
    /* Iterate so the dumb-buffer WRITE is sequential (out[0..199] contiguous).
     * The 90-degree rotation otherwise strides writes by one panel row, which
     * kills write-combining on the WC-mapped framebuffer; here the strided
     * access lands on cached RAM (the read) instead. Output is identical.
     * Four input rows are grouped per outer step so each store is a full
     * 32-bit word of four 1-byte palette indices. */
    I_RotateFn(line_in, line_out + (SCREENWIDTH - 1) * stride + dg_x_offset, stride);
    clock_gettime(CLOCK_MONOTONIC, &_tb);
    g_rot_us = (uint64_t)(_tb.tv_sec - _ta.tv_sec) * 1000000ull
             + (_tb.tv_nsec - _ta.tv_nsec) / 1000;

    DG_DrawFrame();          /* present the frame (page flip on the DRM backend) */
}

//
// I_ReadScreen
//
void I_ReadScreen (byte* scr)
{
    memcpy (scr, I_VideoBuffer, SCREENWIDTH * SCREENHEIGHT);
}

//
// I_SetPalette
//
#define GFX_RGB565(r, g, b)			((((r & 0xF8) >> 3) << 11) | (((g & 0xFC) >> 2) << 5) | ((b & 0xF8) >> 3))
#define GFX_RGB565_R(color)			((0xF800 & color) >> 11)
#define GFX_RGB565_G(color)			((0x07E0 & color) >> 5)
#define GFX_RGB565_B(color)			(0x001F & color)

/* backend hook (doomgeneric_drm.c): push 256 gamma-corrected {r,g,b} triples
 * into the LTDC's hardware CLUT (via drmModeCrtcSetGamma). Index -> RGB then
 * happens entirely in hardware during scan-out -- I_FinishUpdate never has
 * to convert a pixel. */
extern void DG_SetPalette(const byte *rgb256x3);
extern uint64_t g_pal_us;   /* perf: I_SetPalette time, incl. the CLUT push (us) */

void I_SetPalette (byte* palette)
{
	int i;
	byte rgb256x3[256 * 3];
	struct timespec _pa, _pb;

    /* performance boost:
     * map to the right pixel format over here! */

    /* Same pattern as I_FinishUpdate's g_rot_us: time this function's own
     * work (palette/gamma build + the CLUT push), accumulated rather than
     * overwritten since I_SetPalette can fire more than once per tic (e.g.
     * a damage flash and a state-change reset landing in the same tic). */
    clock_gettime(CLOCK_MONOTONIC, &_pa);

    for (i=0; i<256; ++i ) {
        colors[i].a = 0;
        colors[i].r = gammatable[usegamma][*palette++];
        colors[i].g = gammatable[usegamma][*palette++];
        colors[i].b = gammatable[usegamma][*palette++];
        rgb256x3[i*3 + 0] = colors[i].r;
        rgb256x3[i*3 + 1] = colors[i].g;
        rgb256x3[i*3 + 2] = colors[i].b;
    }
    DG_SetPalette(rgb256x3);

    clock_gettime(CLOCK_MONOTONIC, &_pb);
    g_pal_us += (uint64_t)(_pb.tv_sec - _pa.tv_sec) * 1000000ull
              + (_pb.tv_nsec - _pa.tv_nsec) / 1000;

#ifdef CMAP256

    palette_changed = true;

#endif  // CMAP256
}

// Given an RGB value, find the closest matching palette index.

int I_GetPaletteIndex (int r, int g, int b)
{
    int best, best_diff, diff;
    int i;
    col_t color;

    printf("I_GetPaletteIndex\n");

    best = 0;
    best_diff = INT_MAX;

    for (i = 0; i < 256; ++i)
    {
    	color.r = GFX_RGB565_R(rgb565_palette[i]);
    	color.g = GFX_RGB565_G(rgb565_palette[i]);
    	color.b = GFX_RGB565_B(rgb565_palette[i]);

        diff = (r - color.r) * (r - color.r)
             + (g - color.g) * (g - color.g)
             + (b - color.b) * (b - color.b);

        if (diff < best_diff)
        {
            best = i;
            best_diff = diff;
        }

        if (diff == 0)
        {
            break;
        }
    }

    return best;
}

void I_BeginRead (void)
{
}

void I_EndRead (void)
{
}

void I_SetWindowTitle (char *title)
{
	DG_SetWindowTitle(title);
}

void I_GraphicsCheckCommandLine (void)
{
}

void I_SetGrabMouseCallback (grabmouse_callback_t func)
{
}

void I_EnableLoadingDisk(void)
{
}

void I_BindVideoVariables (void)
{
}

void I_DisplayFPSDots (boolean dots_on)
{
}

void I_CheckIsScreensaver (void)
{
}
