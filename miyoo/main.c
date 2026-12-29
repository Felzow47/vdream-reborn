#define _GNU_SOURCE
#define _LARGEFILE64_SOURCE
/* VDream Test for the Miyoo Mini: no menu, runs one V.Smile game straight on the
 * framebuffer and shows how fast it goes. The console runs on one core; drawing its
 * picture, the screen and the sound are on the other. */
#include "config.h"
#include "core.h"
#include "log.h"
#include "threads.h"
#include "video.h"
#include "vsmile/ppu.h"
#include "vsmile/vsmile.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/soundcard.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define GW 320
#define GH 240
#define MAX_GAMES 256
#define FRAMES 3 /* pictures on their way from the console to the screen */

static volatile sig_atomic_t s_quit;
static int s_step;	/* leave for the next game */
static int s_again; /* leave to ask for the buttons again */
static int s_fake;	/* VDREAM_FAKE_FB=frames: test on a PC, no screen, every frame drawn and hashed */
static bool s_live; /* with VDREAM_LIVE too: at the real speed, like on the console */

static double Now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec * 1e-9;
}

static double CpuNow(void) /* CPU time of the calling thread only */
{
	struct timespec t;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
	return t.tv_sec + t.tv_nsec * 1e-9;
}

static void OnSignal(int s)
{
	(void)s;
	s_quit = 1;
}

static void OnStuck(int s) /* a sound driver that never answers must not keep the console */
{
	(void)s;
	_exit(s_step || s_again ? 10 : 0);
}

/* ---- text: 5x7, one byte a column, from space to Z ---- */
static const uint8_t s_font[][5] = {{0, 0, 0, 0, 0},
									{0, 0, 0x5f, 0, 0},
									{0, 7, 0, 7, 0},
									{0x14, 0x7f, 0x14, 0x7f, 0x14},
									{0x24, 0x2a, 0x7f, 0x2a, 0x12},
									{0x23, 0x13, 8, 0x64, 0x62},
									{0x36, 0x49, 0x55, 0x22, 0x50},
									{0, 5, 3, 0, 0},
									{0, 0x1c, 0x22, 0x41, 0},
									{0, 0x41, 0x22, 0x1c, 0},
									{0x14, 8, 0x3e, 8, 0x14},
									{8, 8, 0x3e, 8, 8},
									{0, 0x50, 0x30, 0, 0},
									{8, 8, 8, 8, 8},
									{0, 0x60, 0x60, 0, 0},
									{0x20, 0x10, 8, 4, 2},
									{0x3e, 0x51, 0x49, 0x45, 0x3e},
									{0, 0x42, 0x7f, 0x40, 0},
									{0x42, 0x61, 0x51, 0x49, 0x46},
									{0x21, 0x41, 0x45, 0x4b, 0x31},
									{0x18, 0x14, 0x12, 0x7f, 0x10},
									{0x27, 0x45, 0x45, 0x45, 0x39},
									{0x3c, 0x4a, 0x49, 0x49, 0x30},
									{1, 0x71, 9, 5, 3},
									{0x36, 0x49, 0x49, 0x49, 0x36},
									{6, 0x49, 0x49, 0x29, 0x1e},
									{0, 0x36, 0x36, 0, 0},
									{0, 0x56, 0x36, 0, 0},
									{8, 0x14, 0x22, 0x41, 0},
									{0x14, 0x14, 0x14, 0x14, 0x14},
									{0, 0x41, 0x22, 0x14, 8},
									{2, 1, 0x51, 9, 6},
									{0x32, 0x49, 0x79, 0x41, 0x3e},
									{0x7e, 0x11, 0x11, 0x11, 0x7e},
									{0x7f, 0x49, 0x49, 0x49, 0x36},
									{0x3e, 0x41, 0x41, 0x41, 0x22},
									{0x7f, 0x41, 0x41, 0x22, 0x1c},
									{0x7f, 0x49, 0x49, 0x49, 0x41},
									{0x7f, 9, 9, 9, 1},
									{0x3e, 0x41, 0x49, 0x49, 0x7a},
									{0x7f, 8, 8, 8, 0x7f},
									{0, 0x41, 0x7f, 0x41, 0},
									{0x20, 0x40, 0x41, 0x3f, 1},
									{0x7f, 8, 0x14, 0x22, 0x41},
									{0x7f, 0x40, 0x40, 0x40, 0x40},
									{0x7f, 2, 0xc, 2, 0x7f},
									{0x7f, 4, 8, 0x10, 0x7f},
									{0x3e, 0x41, 0x41, 0x41, 0x3e},
									{0x7f, 9, 9, 9, 6},
									{0x3e, 0x41, 0x51, 0x21, 0x5e},
									{0x7f, 9, 0x19, 0x29, 0x46},
									{0x46, 0x49, 0x49, 0x49, 0x31},
									{1, 1, 0x7f, 1, 1},
									{0x3f, 0x40, 0x40, 0x40, 0x3f},
									{0x1f, 0x20, 0x40, 0x20, 0x1f},
									{0x3f, 0x40, 0x38, 0x40, 0x3f},
									{0x63, 0x14, 8, 0x14, 0x63},
									{7, 8, 0x70, 8, 7},
									{0x61, 0x51, 0x49, 0x45, 0x43}};

static void Text(uint32_t* px, int x, int y, const char* s, uint32_t color)
{
	int n = (int)strlen(s);

	for (int j = y - 1; j < y + 8; j++) /* a black strip keeps it readable */
		for (int i = x - 1; i < x + n * 6; i++)
			if (i >= 0 && i < GW && j >= 0 && j < GH)
				px[j * GW + i] = 0xff000000u;
	for (; *s; s++, x += 6)
	{
		int c = *s >= 'a' && *s <= 'z' ? *s - 32 : *s;

		if (c < ' ' || c > 'Z')
			c = '?';
		for (int i = 0; i < 5; i++)
			for (int j = 0; j < 7; j++)
				if ((s_font[c - ' '][i] >> j & 1) && x + i < GW && x + i >= 0)
					px[(y + j) * GW + x + i] = color;
	}
}

/* ---- picture ---- */
static struct
{
	int fd;
	uint8_t* mem;
	size_t size;
	struct fb_var_screeninfo v;
	uint32_t stride;
	int pages, page;
	bool flip180, swapRB;
} fb = {.fd = -1};

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_cond  = PTHREAD_COND_INITIALIZER;
static PpuFrame* s_frame[FRAMES];
static unsigned s_noted, s_drawn; /* frames handed over and finished, under s_lock */
static char s_top[64], s_bottom[64];
static unsigned s_shown; /* pictures that reached the screen, and what they cost */
static double s_drawCpu, s_showCpu;

static bool Fb_Open(void)
{
	struct fb_fix_screeninfo f;

	fb.flip180 = true; /* the Miyoo Mini's panel is mounted upside down */
	if (s_fake)
	{
		fb.v.xres = 640;
		fb.v.yres = 480;
		fb.stride = 640 * 4;
		fb.size	  = 640 * 480 * 4;
		fb.pages  = 1;
		fb.swapRB = true;
		fb.mem	  = calloc(1, fb.size);
		return fb.mem != NULL;
	}
	fb.fd = open("/dev/fb0", O_RDWR);
	if (fb.fd < 0 || ioctl(fb.fd, FBIOGET_VSCREENINFO, &fb.v) < 0)
	{
		fprintf(stderr, "ecran: /dev/fb0: %s\n", strerror(errno));
		return false;
	}
	fprintf(stderr, "ecran: %ux%u, virtuel %ux%u, %u bits, rouge a %u\n", fb.v.xres, fb.v.yres, fb.v.xres_virtual,
			fb.v.yres_virtual, fb.v.bits_per_pixel, fb.v.red.offset);
	if (fb.v.bits_per_pixel != 32 || fb.v.yres_virtual < fb.v.yres * 2 || fb.v.yoffset)
	{
		fb.v.bits_per_pixel = 32;
		if (fb.v.yres_virtual < fb.v.yres * 2)
			fb.v.yres_virtual = fb.v.yres * 2;
		fb.v.yoffset = 0;
		if (ioctl(fb.fd, FBIOPUT_VSCREENINFO, &fb.v) < 0)
			fprintf(stderr, "ecran: reglage refuse: %s\n", strerror(errno));
		ioctl(fb.fd, FBIOGET_VSCREENINFO, &fb.v);
	}
	if (ioctl(fb.fd, FBIOGET_FSCREENINFO, &f) < 0 || fb.v.bits_per_pixel != 32 || fb.v.xres < GW || fb.v.yres < GH)
	{
		fprintf(stderr, "ecran: format non gere (%u bits)\n", fb.v.bits_per_pixel);
		return false;
	}
	fb.stride = f.line_length ? f.line_length : fb.v.xres_virtual * 4;
	fb.size	  = f.smem_len;
	fb.pages  = fb.v.yres_virtual >= fb.v.yres * 2 && fb.size >= (size_t)fb.stride * fb.v.yres * 2 ? 2 : 1;
	fb.swapRB = fb.v.red.offset != 0;
	if (fb.size < (size_t)fb.stride * fb.v.yres)
	{
		fprintf(stderr, "ecran: memoire trop petite (%zu)\n", fb.size);
		return false;
	}
	fb.mem = mmap(NULL, fb.size, PROT_READ | PROT_WRITE, MAP_SHARED, fb.fd, 0);
	if (fb.mem == MAP_FAILED)
	{
		fprintf(stderr, "ecran: mmap: %s\n", strerror(errno));
		return false;
	}
	memset(fb.mem, 0, (size_t)fb.stride * fb.v.yres * fb.pages);
	fprintf(stderr, "ecran: pret, %d page(s), ligne de %u octets\n", fb.pages, fb.stride);
	return true;
}

/* Whole-number enlargement, centred: x2 fills 640x480. */
static void Fb_Show(const uint32_t* src)
{
	static uint32_t line[4096];
	uint32_t k = fb.v.xres / GW < fb.v.yres / GH ? fb.v.xres / GW : fb.v.yres / GH;
	uint32_t w = GW * k, h = GH * k, x0 = (fb.v.xres - w) / 2, y0 = (fb.v.yres - h) / 2;
	int page = fb.pages > 1 ? !fb.page : 0;
	uint8_t* out;

	if (w > 4096)
		return;
	out = fb.mem + (size_t)page * fb.v.yres * fb.stride + (size_t)y0 * fb.stride + x0 * 4;
	for (int y = 0; y < GH; y++)
	{
		const uint32_t* s = src + (size_t)(fb.flip180 ? GH - 1 - y : y) * GW;
		uint32_t* d		  = line;

		for (int x = 0; x < GW; x++)
		{
			uint32_t c = s[fb.flip180 ? GW - 1 - x : x];

			if (fb.swapRB)
				c = (c & 0xff00ff00u) | (c >> 16 & 0xff) | (c & 0xff) << 16;
			for (uint32_t i = 0; i < k; i++)
				*d++ = c;
		}
		for (uint32_t i = 0; i < k; i++, out += fb.stride)
			memcpy(out, line, w * 4);
	}
	if (fb.pages > 1)
	{
		fb.v.yoffset = (uint32_t)page * fb.v.yres;
		if (ioctl(fb.fd, FBIOPAN_DISPLAY, &fb.v) < 0)
		{
			fprintf(stderr, "ecran: double page refusee: %s\n", strerror(errno));
			fb.pages = 1;
		}
		else
			fb.page = page;
	}
}

/* The console alone on the second core; drawing, screen and sound on the first. */
static void RunOn(int core)
{
	cpu_set_t set;

	CPU_ZERO(&set);
	CPU_SET(core, &set);
	if (sched_setaffinity(0, sizeof(set), &set))
		fprintf(stderr, "coeur %d: %s\n", core, strerror(errno));
}

static void* ShowThread(void* arg)
{
	static uint32_t pic[GW * GH];
	char top[64], bottom[64];

	(void)arg;
	RunOn(0);
	for (;;)
	{
		const PpuFrame* f;
		double t0, t1, t2;

		pthread_mutex_lock(&s_lock);
		while (s_noted == s_drawn && !s_quit)
			pthread_cond_wait(&s_cond, &s_lock);
		if (s_quit)
		{
			pthread_mutex_unlock(&s_lock);
			return NULL;
		}
		f = s_frame[s_drawn % FRAMES];
		memcpy(top, s_top, sizeof(top));
		memcpy(bottom, s_bottom, sizeof(bottom));
		pthread_mutex_unlock(&s_lock);
		t0 = CpuNow();
		PPU_DrawFrame(f, pic);
		if (*top)
			Text(pic, 4, 4, top, 0xff00ff80u);
		if (*bottom)
			Text(pic, 4, GH - 12, bottom, 0xffffffffu);
		t1 = CpuNow();
		pthread_mutex_lock(&s_lock);
		s_drawn++; /* its place can be used again while the picture goes to the screen */
		pthread_mutex_unlock(&s_lock);
		Fb_Show(pic);
		t2 = CpuNow();
		pthread_mutex_lock(&s_lock);
		s_shown++;
		s_drawCpu += t1 - t0;
		s_showCpu += t2 - t1;
		pthread_mutex_unlock(&s_lock);
	}
}

/* A page of text, for everything that is not the game. */
static void Page(const char* const* lines, int count, int lit, uint32_t color)
{
	static uint32_t pic[GW * GH];

	for (int i = 0; i < GW * GH; i++)
		pic[i] = 0xff000000u;
	for (int i = 0; i < count; i++)
		Text(pic, 10, 20 + i * 14, lines[i], i == lit ? color : 0xffffffffu);
	Fb_Show(pic);
}

/* ---- sound ----
 * Recent stock systems keep the sound chip busy with "audioserver" and expect games
 * to write to /dev/dsp through a preloaded libpadsp.so; older ones leave the chip to
 * the game, through SigmaStar's own library. Both are tried. */
typedef struct
{
	int32_t rate, bits, mode, sound;
	uint32_t frames, points, codecChannels, channels;
	int32_t i2s[2];
	uint8_t syncClock;
} AoAttr;

typedef struct
{
	int32_t bits, sound;
	void* data[16];
	uint64_t stamp;
	uint32_t seq, len, pool[2];
	void* src[16];
	uint32_t srcLen;
} AoFrame;

#define CHUNK 1024 /* stereo samples, 21 ms */

static int s_dsp = -1;
static int32_t (*Ao_Send)(int32_t, int32_t, AoFrame*, int32_t);
static int32_t (*Ao_Off)(int32_t);
static int32_t (*Ao_ChnOff)(int32_t, int32_t);

static bool Dsp_Open(void)
{
	if (getenv("VDREAM_DSP")) /* PC test: a pipe instead of the sound chip */
		return (s_dsp = open(getenv("VDREAM_DSP"), O_WRONLY)) >= 0;
	int frag = 4 << 16 | 12, fmt = AFMT_S16_LE, ch = 2, rate = 48000;

	s_dsp = open("/dev/dsp", O_WRONLY);
	if (s_dsp < 0)
	{
		fprintf(stderr, "son: /dev/dsp: %s\n", strerror(errno));
		return false;
	}
	ioctl(s_dsp, SNDCTL_DSP_SETFRAGMENT, &frag);
	if (ioctl(s_dsp, SNDCTL_DSP_SETFMT, &fmt) < 0 || ioctl(s_dsp, SNDCTL_DSP_CHANNELS, &ch) < 0 ||
		ioctl(s_dsp, SNDCTL_DSP_SPEED, &rate) < 0 || rate != 48000 || ch != 2)
	{
		fprintf(stderr, "son: /dev/dsp refuse 48 kHz stereo\n");
		close(s_dsp);
		s_dsp = -1;
		return false;
	}
	fprintf(stderr, "son: /dev/dsp\n");
	return true;
}

static bool Ao_Open(void)
{
	void* sys = dlopen("libmi_sys.so", RTLD_NOW | RTLD_GLOBAL);
	void* lib = dlopen("libmi_ao.so", RTLD_NOW | RTLD_GLOBAL);
	int32_t (*init)(void), (*attr)(int32_t, AoAttr*), (*on)(int32_t), (*chnOn)(int32_t, int32_t);
	AoAttr a = {.rate = 48000, .sound = 1, .frames = 6, .points = CHUNK, .channels = 2};
	int32_t r;

	if (!lib)
	{
		fprintf(stderr, "son: %s\n", dlerror());
		return false;
	}
	init	  = sys ? (int32_t(*)(void))dlsym(sys, "MI_SYS_Init") : NULL;
	attr	  = (int32_t(*)(int32_t, AoAttr*))dlsym(lib, "MI_AO_SetPubAttr");
	on		  = (int32_t(*)(int32_t))dlsym(lib, "MI_AO_Enable");
	chnOn	  = (int32_t(*)(int32_t, int32_t))dlsym(lib, "MI_AO_EnableChn");
	Ao_Off	  = (int32_t(*)(int32_t))dlsym(lib, "MI_AO_Disable");
	Ao_ChnOff = (int32_t(*)(int32_t, int32_t))dlsym(lib, "MI_AO_DisableChn");
	Ao_Send	  = (int32_t(*)(int32_t, int32_t, AoFrame*, int32_t))dlsym(lib, "MI_AO_SendFrame");
	if (!attr || !on || !chnOn || !Ao_Send)
	{
		Ao_Send = NULL;
		return false;
	}
	if (init)
		init();
	if ((r = attr(0, &a)) || (r = on(0)) || (r = chnOn(0, 0)))
	{
		fprintf(stderr, "son: MI_AO refuse (%08x)\n", (unsigned)r);
		Ao_Send = NULL;
		return false;
	}
	fprintf(stderr, "son: MI_AO\n");
	return true;
}

/* When the console runs slower than the real one it also makes less sound than the speaker takes.
 * "JUSTE" makes up for it by repeating short bits where they join best, which keeps the pitch;
 * "SIMPLE" plays everything slower, so lower too; "DOUX" is JUSTE with the highs softened.
 * The speaker is never left without data: a missing bit is silence, faded in and out. */
#define STOCK 32768 /* stereo samples waiting, a power of two */
#define WANTED 5760 /* how many it tries to keep: 120 ms */
#define HOP 480		/* JUSTE works 10 ms at a time */
#define SEEK 480	/* how far it may drift before it joins somewhere else */
#define REACH 360	/* how far around the ideal spot it looks; less than SEEK, or it would join again at once */
#define SOUND_KEEP "son.txt"

static const char* const s_soundName[] = {"JUSTE", "SIMPLE", "DOUX"};
static volatile int s_soundMode;
static volatile int s_stretch = 100, s_holes, s_joins, s_low = STOCK;

static int16_t s_stock[STOCK * 2];
static uint32_t s_in, s_out; /* counts of stereo samples, never wrapped to the size */

static inline const int16_t* Stock(uint32_t at)
{
	return s_stock + (at % STOCK) * 2;
}

/* Where near `around` the sound carries on best from what `from` would have played. */
static uint32_t BestJoin(uint32_t from, uint32_t around)
{
	int64_t best = INT64_MAX;
	uint32_t at	 = around;

	for (int d = -REACH; d <= REACH; d += 3)
	{
		int64_t diff = 0;

		for (int i = 0; i < HOP && diff < best; i += 4)
		{
			const int16_t *a = Stock(from + i), *b = Stock(around + d + i);

			diff += abs(a[0] + a[1] - b[0] - b[1]);
		}
		if (diff < best)
		{
			best = diff;
			at	 = around + d;
		}
	}
	return at;
}

/* HOP samples at the right pitch, using up HOP * step of the stock on average. */
static void PlayTrue(int16_t* out, double step, double* due)
{
	double late;

	*due += HOP * step;
	late = *due - HOP; /* how far the plain way of going on is from where we should be */
	if (late > -SEEK && late < SEEK)
	{
		for (int i = 0; i < HOP; i++)
			memcpy(out + i * 2, Stock(s_out + i), 4);
		s_out += HOP;
		*due = late;
		return;
	}
	{
		uint32_t to = BestJoin(s_out, s_out + (int)late);

		for (int i = 0; i < HOP; i++)
		{
			const int16_t *a = Stock(s_out + i), *b = Stock(to + i);

			for (int k = 0; k < 2; k++)
				out[i * 2 + k] = (int16_t)((a[k] * (HOP - i) + b[k] * i) / HOP);
		}
		*due  = late - (int)(to - s_out);
		s_out = to + HOP;
		s_joins++;
	}
}

static void PlaySimple(int16_t* out, double step, double* frac)
{
	for (int i = 0; i < HOP; i++)
	{
		const int16_t *a = Stock(s_out), *b = Stock(s_out + 1);

		for (int k = 0; k < 2; k++)
			out[i * 2 + k] = (int16_t)(a[k] + (b[k] - a[k]) * *frac);
		*frac += step;
		while (*frac >= 1)
		{
			*frac -= 1;
			s_out++;
		}
	}
}

static bool Send(int16_t* buf, int count)
{
	static int errors;

	if (s_dsp >= 0)
	{
		const char* p = (const char*)buf;
		size_t left	  = (size_t)count * 4;

		while (left && !s_quit)
		{
			ssize_t done = write(s_dsp, p, left);

			if (done <= 0)
			{
				if (errors++ < 5)
					fprintf(stderr, "son: write: %s\n", strerror(errno));
				return false;
			}
			p += done;
			left -= (size_t)done;
		}
	}
	else
	{
		AoFrame f = {.sound = 1, .len = (uint32_t)count * 4};
		int32_t e;

		f.data[0] = buf;
		e		  = Ao_Send(0, 0, &f, 1000);
		if (e)
		{
			if (errors++ < 5)
				fprintf(stderr, "son: envoi refuse (%08x)\n", (unsigned)e);
			return false;
		}
	}
	return true;
}

#define SLOTS 8 /* of an eighth of a second */

static void* SoundThread(void* arg)
{
	static int16_t in[2048 * 2], buf[CHUNK * 2], hop[HOP * 2];
	bool ok = Dsp_Open() || Ao_Open(), silent = true;
	uint32_t slot[SLOTS] = {0}, made = 0;
	double slotAt[SLOTS], pos = 0, step = 1, speed = 1, mark = Now();
	int slots = 0, filled = 0, mode = s_soundMode;
	int16_t last[2]		  = {0, 0};
	struct sched_param rt = {.sched_priority = 10};

	(void)arg;
	RunOn(0);
	pthread_setschedparam(pthread_self(), SCHED_RR, &rt);
	if (!ok)
		fprintf(stderr, "son: aucun, le jeu tourne sans\n");
	while (!s_quit)
	{
		uint32_t n;
		int have;
		double now, base, off;

		while (STOCK - (s_in - s_out) >= 2048 + HOP * 2 && (n = Core_GetAudio(in, 2048)) > 0)
		{
			for (uint32_t i = 0; i < n; i++, s_in++)
				memcpy(s_stock + (s_in % STOCK) * 2, in + i * 2, 4);
			made += n;
		}
		now = Now();
		if (now - mark >= 0.125) /* the speed really reached, over the last second */
		{
			double dt	 = 0;
			uint32_t sum = 0;

			slot[slots % SLOTS]	  = made;
			slotAt[slots % SLOTS] = now - mark;
			slots++;
			made = 0;
			mark = now;
			for (int i = 0; i < slots && i < SLOTS; i++)
			{
				dt += slotAt[i];
				sum += slot[i];
			}
			speed = sum / 48000.0 / dt;
		}
		have = (int)(s_in - s_out);
		if (have < s_low)
			s_low = have;
		if (have > WANTED * 3) /* it ran ahead (start, long pause): catch up at once */
		{
			s_out  = s_in - WANTED;
			have   = WANTED;
			silent = true;
		}
		/* Close to full speed the measure is only noise: leave the pitch alone. */
		base = speed > 0.97 ? 1 : speed < 0.4 ? 0.4 : speed;
		off	 = (double)(have - WANTED) / WANTED;
		base *=
			1 + 0.03 * (off > 1 ? 1 : off) + (off < -0.5 ? (off + 0.5) * 0.6 : 0) + (off > 0.8 ? (off - 0.8) * 0.2 : 0);
		step += (base - step) * 0.08;
		s_stretch = (int)(step * 100 + 0.5);
		if (mode != s_soundMode)
		{
			mode = s_soundMode;
			pos	 = 0;
		}

		if (have < (silent ? WANTED : HOP * 2 + SEEK * 2 + 2))
		{
			if (!silent)
				s_holes++;
			for (int i = 0; i < HOP; i++) /* fades from where it stopped */
				for (int k = 0; k < 2; k++)
					hop[i * 2 + k] = (int16_t)(silent ? 0 : last[k] * (HOP - i) / HOP);
			silent = true;
		}
		else
		{
			if (mode == 1)
				PlaySimple(hop, step, &pos);
			else
				PlayTrue(hop, step, &pos);
			for (int i = 0; silent && i < HOP; i++)
				for (int k = 0; k < 2; k++)
					hop[i * 2 + k] = (int16_t)(hop[i * 2 + k] * i / HOP);
			silent = false;
		}
		memcpy(last, hop + (HOP - 1) * 2, 4);
		for (int i = 0; i < HOP; i++)
		{
			memcpy(buf + filled * 2, hop + i * 2, 4);
			if (++filled < CHUNK)
				continue;
			filled = 0;
			if (!ok || !Send(buf, CHUNK)) /* no sound chip: keep its pace all the same */
				usleep(CHUNK * 1000000ll / 48000);
		}
	}
	if (s_dsp >= 0)
		close(s_dsp);
	if (Ao_Send && Ao_ChnOff && Ao_Off)
	{
		Ao_ChnOff(0, 0);
		Ao_Off(0);
	}
	return NULL;
}

/* The one next to it, kept for the next start. */
static void Sound_Change(int by)
{
	FILE* f = fopen(SOUND_KEEP, "w");

	s_soundMode = (s_soundMode + by + 3) % 3;
	Core_SetAudioSmoothing(s_soundMode == 2 ? 3 : 0);
	fprintf(stderr, "son: reglage %s\n", s_soundName[s_soundMode]);
	if (f)
	{
		fprintf(f, "%d\n", s_soundMode);
		fclose(f);
	}
}

/* ---- buttons ----
 * The first start asks for each button in turn and keeps the answers in touches.txt, whatever codes
 * this console's keypad sends. Holding the "quit" button for two seconds asks again. */
#define KEYS "touches.txt"
#define CODES 0x300
#define DO_NEXT (1u << 16)
#define DO_QUIT (1u << 17)
#define HOLD_FRAMES 4 /* a quick tap still lasts long enough for the game to see it */

static int s_count; /* games found */
static uint32_t s_map[CODES];
static uint8_t s_tap[NUM_INPUTS];
static int s_nodes[10], s_nodeCount;
static uint32_t s_pad;
static double s_quitAt; /* since when the quit button is down, 0 when it is up */
static double s_saidAt; /* when the sound setting was last changed */

static const struct
{
	const char* name;
	uint32_t does, color;
	uint16_t usual;
} s_ask[] = {{"HAUT", 1u << INPUT_UP, 0, KEY_UP},
			 {"BAS", 1u << INPUT_DOWN, 0, KEY_DOWN},
			 {"GAUCHE", 1u << INPUT_LEFT, 0, KEY_LEFT},
			 {"DROITE", 1u << INPUT_RIGHT, 0, KEY_RIGHT},
			 {"OK (VALIDER)", 1u << INPUT_ENTER, 0, KEY_ENTER},
			 {"ROUGE", 1u << INPUT_RED, 0xff4040ffu, KEY_SPACE},
			 {"JAUNE", 1u << INPUT_YELLOW, 0xff00e0ffu, KEY_LEFTCTRL},
			 {"BLEU", 1u << INPUT_BLUE, 0xffff9040u, KEY_LEFTSHIFT},
			 {"VERT", 1u << INPUT_GREEN, 0xff40e040u, KEY_LEFTALT},
			 {"SORTIE (RETOUR DANS LE JEU)", 1u << INPUT_EXIT, 0, KEY_RIGHTCTRL},
			 {"AIDE", 1u << INPUT_HELP, 0, KEY_E},
			 {"ABC", 1u << INPUT_ABC, 0, KEY_T},
			 {"JEU SUIVANT", DO_NEXT, 0, KEY_BACKSPACE},
			 {"QUITTER L'APPLI", DO_QUIT, 0, KEY_ESC}};
#define ASKS (int)(sizeof(s_ask) / sizeof(*s_ask))

static void Input_Open(void)
{
	const char* fake = getenv("VDREAM_INPUT");
	char path[32], name[64];

	for (int i = 0; i < 10; i++)
	{
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(fake ? fake : path, O_RDONLY | O_NONBLOCK);
		if (fd < 0)
			continue;
		if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) < 0)
			strcpy(name, "?");
		fprintf(stderr, "boutons: %s (%s)\n", path, name);
		s_nodes[s_nodeCount++] = fd;
		if (fake)
			break;
	}
	if (!s_nodeCount)
		fprintf(stderr, "boutons: aucun peripherique\n");
}

/* The next press or release; the console's own keys (power, volume) are left alone. */
static bool Input_Next(int* code, bool* down)
{
	struct input_event e;

	for (int i = 0; i < s_nodeCount; i++)
		while (read(s_nodes[i], &e, sizeof(e)) == (ssize_t)sizeof(e))
			if (e.type == EV_KEY && e.value != 2 && e.code < CODES && e.code != KEY_POWER && e.code != KEY_VOLUMEUP &&
				e.code != KEY_VOLUMEDOWN)
			{
				*code = e.code;
				*down = e.value != 0;
				return true;
			}
	return false;
}

static void Keys_Usual(void)
{
	memset(s_map, 0, sizeof(s_map));
	for (int i = 0; i < ASKS; i++)
		s_map[s_ask[i].usual] |= s_ask[i].does;
}

static bool Keys_Load(void)
{
	FILE* f = fopen(KEYS, "r");
	unsigned code, does, n = 0;

	if (!f)
		return false;
	memset(s_map, 0, sizeof(s_map));
	while (fscanf(f, "%u %x%*[^\n]", &code, &does) == 2)
		if (code < CODES)
		{
			s_map[code] |= does;
			n++;
		}
	fclose(f);
	return n == (unsigned)ASKS;
}

static void Keys_Ask(void)
{
	uint16_t got[ASKS];
	int code;
	bool down;
	double since;
	FILE* f;

	memset(s_map, 0, sizeof(s_map));
	while (Input_Next(&code, &down))
		;
	for (int i = 0; i < ASKS && !s_quit;)
	{
		char title[64], step[32];
		const char* lines[] = {"REGLAGE DES TOUCHES",
							   "",
							   title,
							   "",
							   step,
							   "",
							   "",
							   "UN BOUTON PEUT SERVIR DEUX FOIS",
							   "(PAR EXEMPLE A POUR OK ET ROUGE).",
							   "",
							   "SANS RIEN FAIRE PENDANT 30 S :",
							   "TOUCHES HABITUELLES."};

		snprintf(title, sizeof(title), "APPUIE SUR : %s", s_ask[i].name);
		snprintf(step, sizeof(step), "%d / %d", i + 1, ASKS);
		Page(lines, 12, 2, s_ask[i].color ? s_ask[i].color : 0xff00ff80u);
		since = Now();
		for (;;)
		{
			if (s_quit)
				return;
			if (Now() - since > 30)
			{
				fprintf(stderr, "touches: pas de reponse, touches habituelles\n");
				Keys_Usual();
				return;
			}
			if (!Input_Next(&code, &down))
				usleep(10000);
			else if (down)
			{
				/* Leaving and changing game must not happen in the middle of playing. */
				if ((s_ask[i].does & (DO_NEXT | DO_QUIT)) && s_map[code])
				{
					lines[5] = "DEJA PRIS : CHOISIS UN AUTRE BOUTON";
					Page(lines, 12, 5, 0xff4040ffu);
					continue;
				}
				break;
			}
		}
		fprintf(stderr, "touches: %s = %d\n", s_ask[i].name, code);
		s_map[code] |= s_ask[i].does;
		got[i++] = (uint16_t)code;
	}
	if (s_quit || !(f = fopen(KEYS, "w")))
		return;
	for (int i = 0; i < ASKS; i++)
		fprintf(f, "%u %x %s\n", got[i], (unsigned)s_ask[i].does, s_ask[i].name);
	fclose(f);
}

/* Once a frame. Returns what the V.Smile pad holds. */
static uint32_t Input_Poll(void)
{
	static uint8_t held[CODES];
	static bool s_combo; /* quit is held to change the sound, not to leave */
	uint32_t pad = 0;
	int code;
	bool down;

	while (Input_Next(&code, &down))
	{
		uint32_t does = s_map[code];

		if (code == KEY_ESC && !does)
			does = DO_QUIT; /* MENU always leaves, whatever else was chosen */
		if (down && (s_quitAt || s_combo) && (does & (1u << INPUT_LEFT | 1u << INPUT_RIGHT)))
		{
			Sound_Change(does & 1u << INPUT_LEFT ? -1 : 1);
			s_saidAt = Now();
			s_quitAt = 0;
			s_combo	 = true;
			continue;
		}
		held[code] = down;
		if (down)
			for (int i = 0; i < NUM_INPUTS; i++)
				if (does >> i & 1)
					s_tap[i] = HOLD_FRAMES;
		if (down && (does & DO_NEXT) && s_count > 1)
		{
			s_step = 1;
			s_quit = 1;
		}
		if (does & DO_QUIT)
		{
			if (!down && s_quitAt)
				s_quit = 1;
			s_quitAt = down ? Now() : 0;
			s_combo	 = false;
		}
		s_pad = 0;
		for (int i = 0; i < CODES; i++)
			if (held[i])
				s_pad |= s_map[i] & 0xffff;
	}
	if (s_quitAt && Now() - s_quitAt > 2)
	{
		remove(KEYS);
		s_again = 1;
		s_quit	= 1;
	}
	for (int i = 0; i < NUM_INPUTS; i++)
		if (s_tap[i])
		{
			s_tap[i]--;
			pad |= 1u << i;
		}
	return pad | s_pad;
}

/* ---- games ---- */
static char* s_games[MAX_GAMES];

static int ByName(const void* a, const void* b)
{
	return strcasecmp(*(char* const*)a, *(char* const*)b);
}

static void FindGames(const char* dir)
{
	DIR* d = opendir(dir);
	struct dirent64* e;

	while (d && (e = readdir64(d)) && s_count < MAX_GAMES)
	{
		const char* dot = strrchr(e->d_name, '.');

		if (e->d_name[0] != '.' && dot && !strcasecmp(dot, ".bin") && (s_games[s_count] = strdup(e->d_name)))
			s_count++;
	}
	if (d)
		closedir(d);
	qsort(s_games, (size_t)s_count, sizeof(*s_games), ByName);
}

static void Dump(void)
{
	FILE* f = fopen("fake_fb.ppm", "wb");

	if (!f)
		return;
	fprintf(f, "P6 640 480 255\n");
	for (int i = 0; i < 640 * 480; i++)
	{
		const uint8_t* p = fb.mem + (size_t)i * 4;
		uint8_t rgb[3]	 = {p[2], p[1], p[0]};
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

static uint64_t s_hash = 14695981039346656037ull;

static void Hash(const void* p, size_t n) /* the test mode's fingerprint of picture and sound */
{
	const uint32_t* w = p;

	for (n /= 4; n--; w++)
		s_hash = (s_hash ^ *w) * 1099511628211ull;
}

static int ReadNumber(const char* path)
{
	FILE* f = fopen(path, "r");
	int n	= 0;

	if (f)
	{
		if (fscanf(f, "%d", &n) != 1)
			n = 0;
		fclose(f);
	}
	return n;
}

/* PC test: nothing in the background, the same input and so the same fingerprint every time. */
static void PlayTest(void)
{
	static uint32_t pic[GW * GH];
	bool split	 = getenv("VDREAM_SPLIT") != NULL;
	double total = 0;
	int16_t pcm[2048];

	for (int i = 0; i < s_fake; i++)
	{
		uint32_t pad = i / 40 % 3 == 0	 ? 1u << INPUT_ENTER
					   : i / 40 % 3 == 1 ? 1u << INPUT_RED
					   : i > 1200		 ? 1u << INPUT_RIGHT
										 : 0;
		double t;

		Core_SetInput(pad);
		PPU_CaptureFrame(split ? s_frame[0] : NULL);
		t = CpuNow();
		Core_RunFrame();
		total += CpuNow() - t;
		if (split)
			PPU_DrawFrame(s_frame[0], pic);
		else
			memcpy(pic, Core_GetFrame().pixels, sizeof(pic));
		Hash(pic, sizeof(pic));
		Hash(pcm, Core_GetAudio(pcm, 1024) * 4);
	}
	Fb_Show(pic);
	fprintf(stderr, "hash=%016llx cpu=%.2fms/trame\n", (unsigned long long)s_hash, total / s_fake * 1e3);
}

static void Play(void)
{
	const double period = 1.0 / Core_GetFrameRate();
	double next = Now(), first = next, mark = next, logMark = next;
	double cpu = 0, worst = 0, logCpu = 0, logDraw = 0, logShow = 0, logWorst = 0;
	double said	 = 0;
	unsigned run = 0, total = 0, logRun = 0, logShown = 0;

	snprintf(s_bottom, sizeof(s_bottom), "SON : QUITTER + GAUCHE/DROITE (%s)", s_soundName[s_soundMode]);
	RunOn(1);
	while (!s_quit)
	{
		double now = Now(), c;
		bool note;

		Core_SetInput(Input_Poll());
		if (s_saidAt > said)
		{
			said = s_saidAt;
			pthread_mutex_lock(&s_lock);
			snprintf(s_bottom, sizeof(s_bottom), "SON : %s", s_soundName[s_soundMode]);
			pthread_mutex_unlock(&s_lock);
		}
		if (now - next > 0.1)
			next = now - 0.1; /* too late to catch up */
		pthread_mutex_lock(&s_lock);
		note = s_noted - s_drawn < FRAMES - 1;
		pthread_mutex_unlock(&s_lock);
		PPU_CaptureFrame(note ? s_frame[s_noted % FRAMES] : NULL);
		Video_SetNull(true); /* the other thread draws */
		c = CpuNow();
		Core_RunFrame();
		if (getenv("VDREAM_SLOW")) /* PC test: a console too slow by that many microseconds */
			usleep((useconds_t)atoi(getenv("VDREAM_SLOW")));
		c = CpuNow() - c;
		cpu += c;
		worst = c > worst ? c : worst;
		run++;
		total++;
		if (note)
		{
			pthread_mutex_lock(&s_lock);
			s_noted++;
			pthread_cond_signal(&s_cond);
			pthread_mutex_unlock(&s_lock);
		}
		next += period;
		now = Now();
		if (now - mark >= 1.0)
		{
			unsigned shown;

			pthread_mutex_lock(&s_lock);
			shown = s_shown;
			logDraw += s_drawCpu;
			logShow += s_showCpu;
			s_shown	  = 0;
			s_drawCpu = s_showCpu = 0;
			/* CPU: share of one frame's time the console takes; over 100 it cannot keep up. */
			snprintf(s_top, sizeof(s_top), "VITESSE %d%%  IMAGES %d/S  CPU %d%%",
					 (int)(run * period / (now - mark) * 100 + .5), (int)(shown / (now - mark) + .5),
					 (int)(cpu / run / period * 100 + .5));
			/* Not Core_GetFault: it looks for a picture, which the core no longer draws itself. */
			if (VSmile_IsHalted())
				snprintf(s_bottom, sizeof(s_bottom), "LE JEU S'EST ARRETE : IL FAUT LE BIOS ?");
			else if (now - first > 8 && now - s_saidAt > 4)
				s_bottom[0] = 0;
			pthread_mutex_unlock(&s_lock);
			logRun += run;
			logShown += shown;
			logCpu += cpu;
			logWorst = worst > logWorst ? worst : logWorst;
			run		 = 0;
			cpu = worst = 0;
			mark		= now;
		}
		if (now - logMark >= 4.99 && mark == now)
		{
			double dt = now - logMark;

			fprintf(stderr,
					"t=%4.0fs vitesse=%3.0f%% images=%4.1f/s console=%5.2fms (pire %5.2f) dessin=%5.2fms ecran=%5.2fms "
					"son=%s %d%% trous=%d raccords=%d reserve mini=%dms puce=%dMHz\n",
					now - first, logRun * period / dt * 100, logShown / dt, logCpu / logRun * 1e3, logWorst * 1e3,
					logShown ? logDraw / logShown * 1e3 : 0, logShown ? logShow / logShown * 1e3 : 0,
					s_soundName[s_soundMode], s_stretch, s_holes, s_joins, s_low / 48,
					ReadNumber("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq") / 1000);
			s_holes = s_joins = 0;
			s_low			  = STOCK;
			logMark			  = now;
			logRun = logShown = 0;
			logCpu = logDraw = logShow = logWorst = 0;
		}
		if (s_fake && (int)total >= s_fake)
			return;
		if (next > now)
			usleep((useconds_t)((next - now) * 1e6));
	}
}

int main(int argc, char** argv)
{
	const char* fake = getenv("VDREAM_FAKE_FB");
	const char* bios = "bios/vsmile.bin";
	int index		 = 0;
	bool hasBios, showStarted = false, soundStarted = false;
	pthread_t show, sound;
	char path[1024], last[64] = "";
	const char* error = NULL;
	FILE* f;

	s_fake = fake ? atoi(fake) : 0;
	s_live = !s_fake || getenv("VDREAM_LIVE");
	if (argc > 1 && chdir(argv[1]))
		return 1;
	signal(SIGTERM, OnSignal);
	signal(SIGINT, OnSignal);
	setvbuf(stderr, NULL, _IOLBF, 0);
	if (!Fb_Open())
		return 1;
	Input_Open();
	Keys_Usual();
	if (s_live && !Keys_Load())
		Keys_Ask();
	for (int i = 0; i < FRAMES; i++)
		if (!(s_frame[i] = PPU_NewFrame()))
			return 1;

	FindGames("roms");
	if ((f = fopen("dernier_jeu.txt", "r")))
	{
		if (fgets(last, sizeof(last), f))
			index = atoi(last);
		fclose(f);
	}
	if (index < 0 || index >= s_count)
		index = 0;
	Page((const char* const[]){"CHARGEMENT..."}, 1, -1, 0);

	Log_Init();
	Core_Init(CONSOLE_VSMILE);
	Config_SetString("Emulation", "Region", "french");
	Core_SetDataDir("");
	Core_SetCpuMode(CPUMODE_INTERPRETER);
	VSmile_SetSlices(true);
	Core_SetHomebrew(false);
	hasBios = access(bios, R_OK) == 0;
	if (!s_count)
		error = "AUCUN JEU .BIN DANS LE DOSSIER ROMS";
	else
	{
		CoreStatus st;

		snprintf(path, sizeof(path), "roms/%s", s_games[index]);
		fprintf(stderr, "jeu: %s (%d/%d), bios: %s\n", s_games[index], index + 1, s_count, hasBios ? "oui" : "non");
		st = Core_OpenGame(path, hasBios ? bios : NULL, hasBios);
		if (st == CORE_ERR_UNKNOWN_GAME) /* only a different dump: try it all the same */
		{
			Core_SetHomebrew(true);
			st = Core_OpenGame(path, hasBios ? bios : NULL, hasBios);
		}
		if (st != CORE_OK)
		{
			fprintf(stderr, "%s\n", Core_StatusText(st));
			error = "CE JEU NE S'OUVRE PAS (VOIR LOG.TXT)";
		}
	}
	s_soundMode = ReadNumber(SOUND_KEEP);
	if (s_soundMode < 0 || s_soundMode > 2)
		s_soundMode = 0;
	Core_SetAudioSmoothing(s_soundMode == 2 ? 3 : 0);
	if (error)
	{
		Page((const char* const[]){error, "", "APPUIE SUR LE BOUTON QUITTER"}, 3, 0, 0xff4040ffu);
		for (int i = 0; !s_quit && !(s_fake && i > 5); i++)
		{
			Input_Poll();
			usleep(50000);
		}
	}
	else if (!s_live)
		PlayTest();
	else
	{
		showStarted	 = !pthread_create(&show, NULL, ShowThread, NULL);
		soundStarted = !pthread_create(&sound, NULL, SoundThread, NULL);
		Play();
	}
	pthread_mutex_lock(&s_lock);
	s_quit = 1;
	pthread_cond_signal(&s_cond);
	pthread_mutex_unlock(&s_lock);
	if (showStarted)
		pthread_join(show, NULL);
	if (s_fake)
		Dump();
	else
	{
		memset(fb.mem, 0, (size_t)fb.stride * fb.v.yres * fb.pages);
		fb.v.yoffset = 0;
		ioctl(fb.fd, FBIOPAN_DISPLAY, &fb.v);
	}
	if (s_step && s_count && (f = fopen("dernier_jeu.txt", "w")))
	{
		fprintf(f, "%d\n", (index + s_step + s_count) % s_count);
		fclose(f);
	}
	if (soundStarted)
	{
		signal(SIGALRM, OnStuck);
		alarm(3);
		pthread_join(sound, NULL);
	}
	fprintf(stderr, "sortie: %s\n", s_again ? "regler les touches" : s_step ? "autre jeu" : "bouton quitter");
	return s_step || s_again ? 10 : 0; /* 10: launch.sh starts the app again */
}
