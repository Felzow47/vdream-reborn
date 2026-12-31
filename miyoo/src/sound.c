/* Sound, always at the speaker's own pace.
 * Recent stock systems keep the sound chip busy with "audioserver" and expect games
 * to write to /dev/dsp through a preloaded libpadsp.so; older ones leave the chip to
 * the game, through SigmaStar's own library. Both are tried. */
#include "app.h"
#include "core.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/soundcard.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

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
		fprintf(stderr, "sound: /dev/dsp: %s\n", strerror(errno));
		return false;
	}
	ioctl(s_dsp, SNDCTL_DSP_SETFRAGMENT, &frag);
	if (ioctl(s_dsp, SNDCTL_DSP_SETFMT, &fmt) < 0 || ioctl(s_dsp, SNDCTL_DSP_CHANNELS, &ch) < 0 ||
		ioctl(s_dsp, SNDCTL_DSP_SPEED, &rate) < 0 || rate != 48000 || ch != 2)
	{
		fprintf(stderr, "sound: /dev/dsp refuses 48 kHz stereo\n");
		close(s_dsp);
		s_dsp = -1;
		return false;
	}
	fprintf(stderr, "sound: /dev/dsp\n");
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
		fprintf(stderr, "sound: %s\n", dlerror());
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
		fprintf(stderr, "sound: MI_AO refuse (%08x)\n", (unsigned)r);
		Ao_Send = NULL;
		return false;
	}
	fprintf(stderr, "sound: MI_AO\n");
	return true;
}

/* When the console runs slower than the real one it also makes less sound than the speaker takes.
 * SOUND_TRUE makes up for it by repeating short bits where they join best, which keeps the pitch;
 * SOUND_SIMPLE plays everything slower, so lower too. At full speed the two only differ from the speaker's pace by a hair:
 * both follow it like SOUND_SIMPLE, by less than the ear can tell, because each repeated bit may be heard as a small tick. The speaker is never left without data: a
 * missing bit is silence, faded in and out. */
#define STOCK 32768 /* stereo samples waiting, a power of two */
#define WANTED 5760 /* how many it tries to keep: 120 ms */
#define HOP 480		/* the work is done 10 ms at a time */
#define SEEK 480	/* how far it may drift before it joins somewhere else */
#define REACH 360	/* how far around the ideal spot it looks; less than SEEK, or it would join again at once */
#define HAIR 0.015  /* how far from full speed that is */
#define MARGIN 4096 /* samples already played that BestJoin may still look at */

static pthread_t s_thread;
static bool s_started;
static volatile int s_stop, s_playing;
static volatile int s_stretch = 100, s_holes, s_joins, s_low = STOCK;

/* Written by Sound_Feed, read by the sound's thread. */
static int16_t s_stock[STOCK * 2];
static volatile uint32_t s_in, s_out; /* counts of stereo samples, never wrapped to the size */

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

/* One value between b and c, t of the way, on a smooth curve through the four. */
static inline float Between(float a, float b, float c, float d, float t)
{
	return b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
}

static void PlaySimple(int16_t* out, double step, double* frac)
{
	for (int i = 0; i < HOP; i++)
	{
		const int16_t *a = Stock(s_out - 1), *b = Stock(s_out), *c = Stock(s_out + 1), *d = Stock(s_out + 2);

		for (int k = 0; k < 2; k++)
		{
			float v = Between(a[k], b[k], c[k], d[k], (float)*frac);

			out[i * 2 + k] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
		}
		*frac += step;
		while (*frac >= 1)
		{
			*frac -= 1;
			s_out++;
		}
	}
}

/* The V.Smile plays some 15 dB lower than the other consoles' games. This makes it louder, and turns the
 * loudest moments down just enough, in time, for them not to saturate. What goes in comes out one HOP later. */
static void Louder(int16_t* hop)
{
	static const float gains[VOLUME_COUNT] = {1, 4, 8, 14}; /* 0, 12, 18 and 23 dB */
	static int16_t held[HOP * 2];
	static float heldMost = 1, from = 1; /* the most gain `held` can take; the gain it starts with */
	float gain = gains[g_set.volume], most, to, by;
	int peak   = 1;

	for (int i = 0; i < HOP * 2; i++)
	{
		int a = abs(hop[i]);

		peak = a > peak ? a : peak;
	}
	most = 30000.0f / (float)peak;
	most = most > gain ? gain : most;
	to	 = from * 1.02f; /* back up slowly: 17 dB a second */
	to	 = to > most ? most : to;
	to	 = to > heldMost ? heldMost : to;
	by	 = (to - from) / HOP;
	for (int i = 0; i < HOP; i++)
	{
		float g = from + by * (float)i;

		for (int k = 0; k < 2; k++)
		{
			int16_t next = hop[i * 2 + k];

			hop[i * 2 + k]	= (int16_t)((float)held[i * 2 + k] * g);
			held[i * 2 + k] = next;
		}
	}
	from	 = to;
	heldMost = most;
}

static bool Send(int16_t* buf, int count)
{
	static int errors;

	if (s_dsp >= 0)
	{
		const char* p = (const char*)buf;
		size_t left	  = (size_t)count * 4;

		while (left && !s_stop)
		{
			ssize_t done = write(s_dsp, p, left);

			if (done <= 0)
			{
				if (errors++ < 5)
					fprintf(stderr, "sound: write: %s\n", strerror(errno));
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
				fprintf(stderr, "sound: refused (%08x)\n", (unsigned)e);
			return false;
		}
	}
	return true;
}

#define SLOTS 8 /* of an eighth of a second */

static void* Run(void* arg)
{
	static int16_t buf[CHUNK * 2], hop[HOP * 2];
	bool ok = Dsp_Open() || Ao_Open(), silent = true;
	uint32_t slot[SLOTS] = {0}, counted = 0;
	double slotAt[SLOTS], pos = 0, step = 1, speed = 1, mark = Now();
	int slots = 0, filled = 0;
	bool joining = false;
	int16_t last[2]		  = {0, 0};
	struct sched_param rt = {.sched_priority = 10};

	(void)arg;
	RunOn(0);
	pthread_setschedparam(pthread_self(), SCHED_RR, &rt);
	if (!ok)
		fprintf(stderr, "sound: none, the game runs without\n");
	while (!s_stop)
	{
		uint32_t in = __atomic_load_n(&s_in, __ATOMIC_ACQUIRE);
		int have;
		double now, base, off;

		if (!s_playing)
		{
			s_out = counted = in;
			slots			= 0;
			speed = step = 1;
			pos			 = 0;
			mark		 = Now();
		}
		now = Now();
		if (now - mark >= 0.125) /* the speed really reached, over the last second */
		{
			double dt	 = 0;
			uint32_t sum = 0;

			slot[slots % SLOTS]	  = in - counted;
			slotAt[slots % SLOTS] = now - mark;
			slots++;
			counted = in;
			mark = now;
			for (int i = 0; i < slots && i < SLOTS; i++)
			{
				dt += slotAt[i];
				sum += slot[i];
			}
			speed = sum / 48000.0 / dt;
		}
		have = (int)(in - s_out);
		if (!silent && have < s_low)
			s_low = have;
		if (have > WANTED * 3) /* it ran ahead (start, long pause): catch up at once */
		{
			s_out  = in - WANTED;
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
		if (joining != (g_set.sound != SOUND_SIMPLE && fabs(step - 1) > (joining ? HAIR / 2 : HAIR)))
		{
			joining = !joining;
			pos		= 0;
		}

		if (have < (silent ? WANTED : HOP * 2 + SEEK * 2 + 4))
		{
			if (!silent && s_playing)
				s_holes++;
			for (int i = 0; i < HOP; i++) /* fades from where it stopped */
				for (int k = 0; k < 2; k++)
					hop[i * 2 + k] = (int16_t)(silent ? 0 : last[k] * (HOP - i) / HOP);
			silent = true;
		}
		else
		{
			if (joining)
				PlayTrue(hop, step, &pos);
			else
				PlaySimple(hop, step, &pos);
			for (int i = 0; silent && i < HOP; i++)
				for (int k = 0; k < 2; k++)
					hop[i * 2 + k] = (int16_t)(hop[i * 2 + k] * i / HOP);
			silent = false;
		}
		memcpy(last, hop + (HOP - 1) * 2, 4);
		Louder(hop);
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

/* A sound driver that never answers must not keep the console. */
static void OnStuck(int s)
{
	(void)s;
	_exit(0);
}

void Sound_Start(void)
{
	s_started = !pthread_create(&s_thread, NULL, Run, NULL);
}

void Sound_Stop(void)
{
	if (!s_started)
		return;
	s_stop = 1;
	signal(SIGALRM, OnStuck);
	alarm(3);
	pthread_join(s_thread, NULL);
	alarm(0);
}

void Sound_Play(bool on)
{
	s_playing = on;
}

void Sound_Feed(void)
{
	static int16_t part[1024 * 2];
	uint32_t n;

	while ((n = Core_GetAudio(part, 1024)) > 0)
	{
		if (STOCK - MARGIN - (s_in - s_out) < n)
			continue;
		for (uint32_t i = 0; i < n; i++)
			memcpy(s_stock + ((s_in + i) % STOCK) * 2, part + i * 2, 4);
		__atomic_store_n(&s_in, s_in + n, __ATOMIC_RELEASE);
	}
}

SoundStats Sound_TakeStats(void)
{
	SoundStats stats = {s_stretch, s_holes, s_joins, s_low / 48};

	s_holes = s_joins = 0;
	s_low			  = STOCK;
	return stats;
}
