/* The Miyoo Mini's screen: /dev/fb0, a panel mounted upside down. */
#include "app.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define WIDEST 4096

static struct
{
	int fd;
	uint8_t* mem;
	size_t size;
	struct fb_var_screeninfo v;
	uint32_t stride;
	int pages, page;
	bool swapRB, fake;
} fb = {.fd = -1};

/* Tests on a PC: a plain file of 640x480 pixels instead of the screen. */
static bool OpenFake(const char* path)
{
	fb.fake	  = true;
	fb.v.xres = 640;
	fb.v.yres = 480;
	fb.stride = 640 * 4;
	fb.size	  = 640 * 480 * 4;
	fb.pages  = 1;
	fb.fd	  = open(path, O_RDWR | O_CREAT, 0644);
	if (fb.fd < 0 || ftruncate(fb.fd, (off_t)fb.size))
		return false;
	fb.mem = mmap(NULL, fb.size, PROT_READ | PROT_WRITE, MAP_SHARED, fb.fd, 0);
	return fb.mem != MAP_FAILED;
}

bool Screen_Open(void)
{
	struct fb_fix_screeninfo f;

	if (getenv("VDREAM_SCREEN"))
		return OpenFake(getenv("VDREAM_SCREEN"));
	fb.fd = open("/dev/fb0", O_RDWR);
	if (fb.fd < 0 || ioctl(fb.fd, FBIOGET_VSCREENINFO, &fb.v) < 0)
	{
		fprintf(stderr, "screen: /dev/fb0: %s\n", strerror(errno));
		return false;
	}
	fprintf(stderr, "screen: %ux%u, virtual %ux%u, %u bits, red at %u\n", fb.v.xres, fb.v.yres, fb.v.xres_virtual,
			fb.v.yres_virtual, fb.v.bits_per_pixel, fb.v.red.offset);
	if (fb.v.bits_per_pixel != 32 || fb.v.yres_virtual < fb.v.yres * 2 || fb.v.yoffset)
	{
		fb.v.bits_per_pixel = 32;
		if (fb.v.yres_virtual < fb.v.yres * 2)
			fb.v.yres_virtual = fb.v.yres * 2;
		fb.v.yoffset = 0;
		if (ioctl(fb.fd, FBIOPUT_VSCREENINFO, &fb.v) < 0)
			fprintf(stderr, "screen: mode refused: %s\n", strerror(errno));
		ioctl(fb.fd, FBIOGET_VSCREENINFO, &fb.v);
	}
	if (ioctl(fb.fd, FBIOGET_FSCREENINFO, &f) < 0 || fb.v.bits_per_pixel != 32 || fb.v.xres < UI_W ||
		fb.v.yres < UI_H || fb.v.xres > WIDEST)
	{
		fprintf(stderr, "screen: format not handled\n");
		return false;
	}
	fb.stride = f.line_length ? f.line_length : fb.v.xres_virtual * 4;
	fb.size	  = f.smem_len;
	fb.pages  = fb.v.yres_virtual >= fb.v.yres * 2 && fb.size >= (size_t)fb.stride * fb.v.yres * 2 ? 2 : 1;
	fb.swapRB = fb.v.red.offset != 0;
	if (fb.size < (size_t)fb.stride * fb.v.yres)
	{
		fprintf(stderr, "screen: memory too small (%zu)\n", fb.size);
		return false;
	}
	fb.mem = mmap(NULL, fb.size, PROT_READ | PROT_WRITE, MAP_SHARED, fb.fd, 0);
	if (fb.mem == MAP_FAILED)
	{
		fprintf(stderr, "screen: mmap: %s\n", strerror(errno));
		return false;
	}
	memset(fb.mem, 0, (size_t)fb.stride * fb.v.yres * fb.pages);
	return true;
}

void Screen_Close(void)
{
	if (fb.fake || !fb.mem)
		return;
	memset(fb.mem, 0, (size_t)fb.stride * fb.v.yres * fb.pages);
	fb.v.yoffset = 0;
	ioctl(fb.fd, FBIOPAN_DISPLAY, &fb.v);
}

static uint8_t* Page(void)
{
	return fb.mem + (size_t)(fb.pages > 1 ? !fb.page : 0) * fb.v.yres * fb.stride;
}

static void Flip(void)
{
	if (fb.pages < 2)
		return;
	fb.v.yoffset = (uint32_t)!fb.page * fb.v.yres;
	if (ioctl(fb.fd, FBIOPAN_DISPLAY, &fb.v) < 0)
	{
		fprintf(stderr, "screen: page flip refused: %s\n", strerror(errno));
		fb.pages = 1;
	}
	else
		fb.page = !fb.page;
}

/* One line of the picture, where the panel wants it. */
static void PutLine(uint8_t* page, int y, const uint32_t* line, int w, int h)
{
	int left = ((int)fb.v.xres - w) / 2, top = ((int)fb.v.yres - h) / 2;
	uint32_t* out = (uint32_t*)(page + (size_t)(top + (fb.fake ? y : h - 1 - y)) * fb.stride) + left;
	uint32_t turned[WIDEST];

	if (fb.fake)
	{
		memcpy(out, line, (size_t)w * 4);
		return;
	}
	for (int x = 0; x < w; x++)
	{
		uint32_t c = line[w - 1 - x];

		turned[x] = fb.swapRB ? (c & 0xff00ff00u) | (c >> 16 & 0xff) | (c & 0xff) << 16 : c;
	}
	memcpy(out, turned, (size_t)w * 4);
}

void Screen_Show(const Canvas* c)
{
	uint8_t* page = Page();

	for (int y = 0; y < c->h; y++)
		PutLine(page, y, c->px + y * c->w, c->w, c->h);
	Flip();
}

void Screen_ShowGame(const uint32_t* picture, const Canvas* label)
{
	uint32_t line[WIDEST];
	uint8_t* page = Page();
	int k		  = (int)fb.v.xres / GAME_W < (int)fb.v.yres / GAME_H ? (int)fb.v.xres / GAME_W : (int)fb.v.yres / GAME_H;
	int w = GAME_W * k, h = GAME_H * k;

	for (int y = 0; y < GAME_H; y++)
	{
		const uint32_t* s = picture + y * GAME_W;

		for (int x = 0; x < GAME_W; x++)
			for (int i = 0; i < k; i++)
				line[x * k + i] = s[x];
		for (int i = 0; i < k; i++)
		{
			int row = y * k + i;

			if (label && row < label->h)
				memcpy(line, label->px + row * label->w, (size_t)label->w * 4);
			PutLine(page, row, line, w, h);
		}
		if (label && y * k + k > label->h)
			label = NULL;
	}
	Flip();
}
