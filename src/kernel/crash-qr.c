#include <gint/config.h>
#include <gint/display.h>
#include <gint/hardware.h>
#include <gint/defs/attributes.h>
#include <gint/mpu/dma.h>
#include <string.h>
#include "crash-qr.h"
#include "qrcodegen.h"

/* Version 9 fits even the 128x64 screen including the quiet zone.
   Medium ECC allows 180 bytes in byte mode. */
#define QR_VERSION 9
#define QR_BUFFER qrcodegen_BUFFER_LEN_FOR_VERSION(QR_VERSION)

GVISIBLE GUSED volatile uint32_t gint_crash_context[25];
/* Build QR buffers on the panic stack: reserving them in .bss removes
   more than 700 bytes from the tiny EX-word resident heap. */
static bool busy;

/* Wire format is explicitly big-endian, independent of struct layout. */
static void put32(uint8_t temp[], int *n, uint32_t v)
{
	for(int shift = 24; shift >= 0; shift -= 8)
		temp[(*n)++] = v >> shift;
}

bool gint_crash_draw(uint32_t code)
{
	if(busy || !gint_vram) return false;
	busy = true;

	bool context = gint_crash_context[24] != 0;
	gint_crash_context[24] = 0;
	/* A bank-1 fault has already lost the active low registers in
	   the exception dispatcher. Do not present the other bank as them. */
	bool low = context && !(gint_crash_context[21] & (1u << 29));
	bool dma = code == 0x1020 && isSH4();

	uint8_t temp[QR_BUFFER], qr[QR_BUFFER];
	int n = 0;
	put32(temp, &n, 0x47435231); /* GCR1 */
	put32(temp, &n, (context ? 1 : 0) | (low ? 2 : 0) | (dma ? 4 : 0));
	put32(temp, &n, GINT_HASH);
	put32(temp, &n, gint[HWCALC]);
	put32(temp, &n, gint[HWMPU]);
	put32(temp, &n, code);
	if(context) {
		for(int i = 0; i < 24; i++)
			put32(temp, &n, i < 8 && !low ? 0 : gint_crash_context[i]);
	}
	if(dma) {
		#define DMA SH7305_DMA
		put32(temp, &n, DMA.DMA0.SAR);
		put32(temp, &n, DMA.DMA0.DAR);
		put32(temp, &n, DMA.DMA0.TCR);
		put32(temp, &n, DMA.DMA0.CHCR.lword);
		put32(temp, &n, DMA.DMA1.SAR);
		put32(temp, &n, DMA.DMA1.DAR);
		put32(temp, &n, DMA.DMA1.TCR);
		put32(temp, &n, DMA.DMA1.CHCR.lword);
		put32(temp, &n, DMA.OR.word);
		#undef DMA
	}

	if(!qrcodegen_encodeBinary(temp, n, qr, qrcodegen_Ecc_MEDIUM,
		1, QR_VERSION, qrcodegen_Mask_AUTO, true))
		return false;

	int size = qrcodegen_getSize(qr);
	int side = size + 8;
	int scale = (DWIDTH < DHEIGHT ? DWIDTH : DHEIGHT) / side;
	if(!scale) return false;
	int x0 = (DWIDTH - side * scale) / 2 + 4 * scale;
	int y0 = (DHEIGHT - side * scale) / 2 + 4 * scale;

	/* Bypass the renderer's clipping window and optional dmode. */
#if GINT_RENDER_MONO
	memset(gint_vram, 0, 1024);
#elif GINT_RENDER_RGB
	memset(gint_vram, 0xff, DWIDTH * DHEIGHT * 2);
#endif
	for(int y = 0; y < size; y++)
	for(int x = 0; x < size; x++) {
		if(!qrcodegen_getModule(qr, x, y)) continue;
		for(int dy = 0; dy < scale; dy++)
		for(int dx = 0; dx < scale; dx++) {
			int px = x0 + x * scale + dx;
			int py = y0 + y * scale + dy;
#if GINT_RENDER_MONO
			gint_vram[py * 4 + (px >> 5)] |= 1u << (31 - (px & 31));
#elif GINT_RENDER_RGB
			gint_vram[py * DWIDTH + px] = C_BLACK;
#endif
		}
	}
	return true;
}
