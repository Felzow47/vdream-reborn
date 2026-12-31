/* Running a game: the console on one core of the processor, the pictures and the sound on the other. */
#include "app.h"
#include "core.h"
#include "log.h"
#include "config.h"
#include "ppu.h"
#include "state.h"
#include "video.h"
#include "vsmile.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FRAMES 3 /* pictures on their way from the console to the screen */
#define LABEL_W 176
#define LABEL_H 28

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_cond  = PTHREAD_COND_INITIALIZER;
static PpuFrame* s_frame[FRAMES];
static unsigned s_noted, s_drawn, s_shown; /* counts of pictures */
static bool s_stop;
static double s_drawCpu, s_showCpu;
static char s_label[48];

static uint32_t s_picture[GAME_W * GAME_H]; /* the last one drawn */

static void* ShowThread(void* arg)
{
	static uint32_t labelPixels[LABEL_W * LABEL_H];
	Canvas label = {LABEL_W, LABEL_H, labelPixels};

	(void)arg;
	RunOn(0);
	for (;;)
	{
		const PpuFrame* f;
		char text[sizeof(s_label)];
		double t0, t1, t2;

		pthread_mutex_lock(&s_lock);
		while (s_noted == s_drawn && !s_stop)
			pthread_cond_wait(&s_cond, &s_lock);
		if (s_noted == s_drawn)
		{
			pthread_mutex_unlock(&s_lock);
			return NULL;
		}
		f = s_frame[s_drawn % FRAMES];
		memcpy(text, s_label, sizeof(text));
		pthread_mutex_unlock(&s_lock);
		t0 = CpuNow();
		PPU_DrawFrame(f, s_picture);
		t1 = CpuNow();
		pthread_mutex_lock(&s_lock);
		s_drawn++; /* its place can be used again while the picture goes to the screen */
		pthread_mutex_unlock(&s_lock);
		if (*text)
		{
			Draw_Gradient(&label, RGB(16, 18, 24), RGB(16, 18, 24));
			Draw_Text(&label, FONT_SMALL, 8, 4, 0, RGB(245, 197, 66), text);
		}
		Screen_ShowGame(s_picture, *text ? &label : NULL);
		t2 = CpuNow();
		pthread_mutex_lock(&s_lock);
		s_shown++;
		s_drawCpu += t1 - t0;
		s_showCpu += t2 - t1;
		pthread_mutex_unlock(&s_lock);
	}
}

static int ProcessorMHz(void)
{
	FILE* f = fopen("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", "r");
	int khz = 0;

	if (f)
	{
		if (fscanf(f, "%d", &khz) != 1)
			khz = 0;
		fclose(f);
	}
	return khz / 1000;
}

/* What the console did since the last call, for the counter and the log. */
typedef struct Measure
{
	double since, cpu, worst, draw, show;
	unsigned run, shown;
} Measure;

static void Log(const Measure* m, double now, double period)
{
	double dt	 = now - m->since;
	SoundStats s = Sound_TakeStats();

	if (!m->run)
		return;
	fprintf(stderr,
			"speed=%3.0f%% pictures=%4.1f/s console=%5.2fms (worst %5.2f) drawing=%5.2fms screen=%5.2fms "
			"sound=%d %d%% holes=%d joins=%d low=%dms chip=%dMHz\n",
			m->run * period / dt * 100, m->shown / dt, m->cpu / m->run * 1e3, m->worst * 1e3,
			m->shown ? m->draw / m->shown * 1e3 : 0, m->shown ? m->show / m->shown * 1e3 : 0, g_set.sound, s.stretch,
			s.holes, s.joins, s.lowMs, ProcessorMHz());
}

/* Until MENU is pressed, the game halts (false) or the app has to leave. */
static bool Run(bool baby)
{
	const double period = 1.0 / Core_GetFrameRate();
	const char* slow	= getenv("VDREAM_SLOW"); /* tests on a PC: a console too slow by that many microseconds */
	double next			= Now();
	Measure second = {.since = next}, log = second;
	bool menu = false, halted = false;
	pthread_t show;

	s_stop	   = false;
	s_label[0] = 0;
	s_shown	   = 0;
	s_drawCpu = s_showCpu = 0;
	if (pthread_create(&show, NULL, ShowThread, NULL))
		return false;
	Sound_TakeStats();
	Sound_Play(true);
	while (!g_leave && !halted)
	{
		double now = Now(), cpu;
		uint32_t pad = Input_Pad(baby, &menu);
		bool note;

		if (menu)
			break;
		Core_SetInput(pad);
		if (now - next > 0.1)
			next = now - 0.1; /* too late to catch up */
		pthread_mutex_lock(&s_lock);
		note = s_noted - s_drawn < FRAMES - 1;
		pthread_mutex_unlock(&s_lock);
		PPU_CaptureFrame(note ? s_frame[s_noted % FRAMES] : NULL);
		Video_SetNull(true); /* the other thread draws */
		cpu = CpuNow();
		Core_RunFrame();
		if (slow)
			usleep((useconds_t)atoi(slow));
		cpu = CpuNow() - cpu;
		Sound_Feed();
		second.cpu += cpu;
		second.worst = cpu > second.worst ? cpu : second.worst;
		second.run++;
		if (note)
		{
			pthread_mutex_lock(&s_lock);
			s_noted++;
			pthread_cond_signal(&s_cond);
			pthread_mutex_unlock(&s_lock);
		}
		next += period;
		now = Now();
		if (now - second.since >= 1.0)
		{
			/* Not Core_GetFault: it looks for a picture, which the core no longer draws itself. */
			halted = VSmile_IsHalted();
			pthread_mutex_lock(&s_lock);
			second.shown = s_shown;
			log.draw += s_drawCpu;
			log.show += s_showCpu;
			s_shown	  = 0;
			s_drawCpu = s_showCpu = 0;
			if (g_set.counter)
				snprintf(s_label, sizeof(s_label), T("%d images/s   %d %%", "%d fps   %d%%"),
						 (int)(second.shown / (now - second.since) + .5),
						 (int)(second.run * period / (now - second.since) * 100 + .5));
			pthread_mutex_unlock(&s_lock);
			log.cpu += second.cpu;
			log.run += second.run;
			log.shown += second.shown;
			log.worst = second.worst > log.worst ? second.worst : log.worst;
			second	  = (Measure){.since = now};
			if (now - log.since >= 9.9)
			{
				Log(&log, now, period);
				log = (Measure){.since = now};
			}
		}
		if (next > now)
			usleep((useconds_t)((next - now) * 1e6));
	}
	Sound_Play(false);
	pthread_mutex_lock(&s_lock);
	s_stop = true;
	pthread_cond_signal(&s_cond);
	pthread_mutex_unlock(&s_lock);
	pthread_join(show, NULL);
	return !halted;
}

static void BeforeOpen(Console console, void* user)
{
	(void)console;
	(void)user;
	Settings_Apply();
	Core_SetCpuMode(CPUMODE_INTERPRETER);
	VSmile_SetSlices(true);
}

/* The game that is open. It stays so when the person leaves it, and the list opens the chosen one ahead of time. */
static char s_openAs[1200]; /* the file and the settings it was opened with, "" for none */
static Console s_console;
static uint8_t* s_fresh; /* the console just turned on */
static size_t s_freshSize;

static void Close(void)
{
	Core_Shutdown();
	free(s_fresh);
	s_fresh		= NULL;
	s_openAs[0] = 0;
}

static CoreStatus Open(const Game* game)
{
	const char *bios = Games_Bios(false), *babyBios = Games_Bios(true);
	char path[512], as[sizeof(s_openAs)];
	CoreStatus status;

	snprintf(as, sizeof(as), "%s|%s|%s", game->file, bios ? bios : "", babyBios ? babyBios : "");
	if (!strcmp(as, s_openAs))
		return CORE_OK;
	Close();
	Core_SetBiosConfig(CONSOLE_VSMILE, bios ? bios : "", bios != NULL);
	Core_SetBiosConfig(CONSOLE_VSMILEBABY, babyBios ? babyBios : "", babyBios != NULL);
	snprintf(path, sizeof(path), "roms/%s", game->file);
	s_console = CONSOLE_NONE;
	Core_SetHomebrew(false);
	status = Core_OpenGameAuto(CONSOLE_VSMILE, path, true, false, &s_console);
	if (status == CORE_ERR_UNKNOWN_GAME) /* only a different dump: try it all the same */
	{
		Core_SetHomebrew(true);
		status = Core_OpenGameAuto(CONSOLE_VSMILE, path, true, false, &s_console);
	}
	fprintf(stderr, "game: %s, console %d, bios: %s: %s\n", game->file, s_console,
			s_console == CONSOLE_VSMILEBABY ? (babyBios ? babyBios : "none") : (bios ? bios : "none"),
			status == CORE_OK ? "ok" : Core_StatusText(status));
	if (status == CORE_OK && Core_CaptureSnapshot(&s_fresh, &s_freshSize))
		snprintf(s_openAs, sizeof(s_openAs), "%s", as);
	else
		Close();
	return s_fresh ? CORE_OK : status == CORE_OK ? CORE_ERR_LOAD : status;
}

/* What the console reads when it starts: the language, and whether the intro is wanted. */
static void SetStraps(bool intro)
{
	Settings_Apply();
	if (!intro)
		Config_SetString("Emulation", "SkipIntro", "true");
	VSmile_ApplyBootStraps();
}

/* Turns the console off and on: a V.Smile game finds the progress it had put away. The Baby keeps nothing. */
static void Restart(bool intro, const volatile bool* stop)
{
	static int16_t dropped[1024 * 2];

	SetStraps(intro);
	PPU_CaptureFrame(NULL);
	Video_SetNull(true);
	if (s_console == CONSOLE_VSMILEBABY)
		Core_Reset();
	else
		fprintf(stderr, "console off: %s\n", VSmile_PowerCycle(stop) ? "ok" : "the game did not answer");
	while (Core_GetAudio(dropped, 1024) == 1024)
		;
}

/* ---- quick start ---- */

/* OK skips what comes before a game's menu, but on the menu it would choose the first line. The menu is the first place
 * where the stick (on the Baby, a color) changes the picture in another way than OK does: before each press, both are
 * tried and the console is put back.
 * What brings the menu in belongs to it, such as the car that drifts into the one of Cars. So the game starts on the last
 * plain picture, where it went from one scene to the next, if the menu then comes by itself. The way there is kept, and
 * the next time nothing is tried. */
#define QUICK_FILE "demarrage.txt"
#define QUICK_ROUNDS 60
#define QUICK_FRAMES 40 /* from one press to the next */
#define QUICK_TRY 16	/* from a try to its picture */
#define QUICK_HELD 6
#define QUICK_LOOK 4	/* a plain picture is looked for every so many frames */
#define QUICK_ARRIVE 10 /* the menu may come by itself so many times QUICK_FRAMES later than with the presses */

static volatile bool s_halt; /* what is being prepared is no longer wanted */

static void QuickFrame(uint32_t pad, PpuFrame* to)
{
	static int16_t dropped[1024 * 2];

	Core_SetInput(pad);
	PPU_CaptureFrame(to);
	Video_SetNull(true);
	Core_RunFrame();
	while (Core_GetAudio(dropped, 1024) == 1024)
		;
}

static void QuickFrames(uint32_t pad, int count, PpuFrame* last)
{
	for (int i = 0; i < count && !s_halt; i++)
		QuickFrame(i < QUICK_HELD ? pad : 0, i == count - 1 ? last : NULL);
}

/* What the picture becomes when `key` is pressed now, -1 for none. */
static uint64_t QuickTry(const uint8_t* now, size_t size, int key)
{
	QuickFrames(key < 0 ? 0 : 1u << key, QUICK_TRY, s_frame[0]);
	if (s_halt)
		return 0;
	PPU_DrawFrame(s_frame[0], s_picture);
	Core_ApplySnapshot(now, size);
	return State_HashBytes(0, s_picture, sizeof(s_picture));
}

/* *before: something like it was seen at the last press. */
static bool IsMenu(bool baby, bool* before)
{
	const int ok = baby ? INPUT_BABY_BALL : INPUT_ENTER;
	uint8_t* now;
	size_t size;
	uint64_t still, moved, other, chosen;
	bool menu = false;

	if (!Core_CaptureSnapshot(&now, &size))
		return false;
	still = QuickTry(now, size, -1);
	moved = QuickTry(now, size, baby ? INPUT_BABY_RED : INPUT_DOWN);
	if (moved != still)
	{
		/* Where any button only skips, another one does the same. On the Baby this can also be a menu, which stays. */
		chosen	= QuickTry(now, size, ok);
		other	= QuickTry(now, size, baby ? INPUT_BABY_YELLOW : INPUT_LEFT);
		menu	= moved != chosen && (moved != other || (baby && *before));
		*before = moved != chosen;
	}
	else
	{
		*before = false;
		if (!baby) /* a menu that goes sideways */
		{
			other = QuickTry(now, size, INPUT_RIGHT);
			menu  = other != still && other != QuickTry(now, size, ok);
		}
	}
	free(now);
	return menu && !s_halt;
}

static bool IsPlain(void)
{
	const uint32_t first = s_picture[0];

	PPU_DrawFrame(s_frame[0], s_picture);
	for (size_t i = 0; i < sizeof(s_picture) / sizeof(*s_picture); i += 7)
		for (int shift = 0; shift < 24; shift += 8)
			if (abs((int)(s_picture[i] >> shift & 255) - (int)(first >> shift & 255)) > 48)
				return false;
	return true;
}

/* The way of the last time: how many frames, and whether they end on a plain picture. */
static bool QuickKnown(const char* key, int* frames, bool* plain)
{
	FILE* f = fopen(QUICK_FILE, "r");
	char line[700];
	bool found = false;

	while (f && fgets(line, sizeof(line), f))
	{
		int count, kind, name = 0;

		line[strcspn(line, "\r\n")] = 0;
		if (sscanf(line, "%d %d %n", &count, &kind, &name) >= 2 && name && !strcmp(line + name, key))
		{
			*frames = count;
			*plain	= kind;
			found	= true;
		}
	}
	if (f)
		fclose(f);
	return found && *frames <= QUICK_ROUNDS * QUICK_FRAMES;
}

/* From a console that starts to the game's menu. */
static bool GoToMenu(const Game* game, bool kept)
{
	const bool baby	  = s_console == CONSOLE_VSMILEBABY;
	const uint32_t ok = 1u << (baby ? INPUT_BABY_BALL : INPUT_ENTER);
	double start	  = Now();
	bool found = false, before = false, plain = false;
	uint8_t *cut = NULL, *menu;
	size_t cutSize, menuSize;
	int frames = 0, cutAt = 0, known;
	char key[600];
	FILE* f;

	snprintf(key, sizeof(key), "%016llx-%d-%d %s", (unsigned long long)Core_GetBiosHash(), g_set.region, kept, game->saved);
	if (QuickKnown(key, &known, &plain))
	{
		if (!known)
			return false;
		if (!Core_CaptureSnapshot(&menu, &menuSize))
			return false;
		for (; frames < known && !s_halt; frames++)
			QuickFrame(frames % QUICK_FRAMES < QUICK_HELD ? ok : 0, frames == known - 1 ? s_frame[0] : NULL);
		if (s_halt)
		{
			free(menu);
			return false;
		}
		if (plain ? IsPlain() : IsMenu(baby, &before))
		{
			fprintf(stderr, "quick start: known, %d frames, %.1f s\n", frames, Now() - start);
			free(menu);
			return true;
		}
		Core_ApplySnapshot(menu, menuSize); /* it went another way this time: look for it again */
		free(menu);
		frames = 0;
		before = false;
	}
	while (frames < QUICK_ROUNDS * QUICK_FRAMES && !s_halt)
	{
		if (frames && frames % QUICK_FRAMES == 0 && (found = IsMenu(baby, &before)))
			break;
		QuickFrame(frames % QUICK_FRAMES < QUICK_HELD ? ok : 0, s_frame[0]);
		if (++frames % QUICK_LOOK == 0 && IsPlain())
		{
			free(cut);
			cut	  = NULL;
			cutAt = Core_CaptureSnapshot(&cut, &cutSize) ? frames : 0;
		}
	}
	plain = false;
	if (found && cutAt && Core_CaptureSnapshot(&menu, &menuSize))
	{
		Core_ApplySnapshot(cut, cutSize);
		before = false;
		for (int i = 0; i < QUICK_ARRIVE && !plain && !s_halt; i++)
		{
			QuickFrames(0, i ? QUICK_FRAMES : frames - cutAt, NULL); /* most take as long as with the presses */
			plain = IsMenu(baby, &before);
		}
		Core_ApplySnapshot(plain ? cut : menu, plain ? cutSize : menuSize);
		free(menu);
	}
	free(cut);
	if (s_halt)
		return false;
	fprintf(stderr, "quick start: %s after %d frames, starts at %d, %.1f s\n", found ? "menu" : "nothing", frames,
			plain ? cutAt : frames, Now() - start);
	if ((f = fopen(QUICK_FILE, "a")))
	{
		fprintf(f, "%d %d %s\n", !found ? 0 : plain ? cutAt : frames, plain, key);
		fclose(f);
	}
	return found;
}

/* The menu is kept with the saved games, for as long as the progress it was reached with stays the game's. */
static void MenuStamp(const Game* game, char* out, size_t size)
{
	char path[512];

	Games_SlotPath(game, SLOT_OFF, "state", path, sizeof(path));
	snprintf(out, size, "%016llx-%d-%016llx", (unsigned long long)Core_GetBiosHash(), g_set.region,
			 !game->baby && Games_HasSlot(game, SLOT_OFF) ? (unsigned long long)State_HashFile(path) : 0ull);
}

static bool HasMenu(const Game* game, const char* stamp)
{
	char path[512], line[80] = "";
	FILE* f;

	Games_SlotPath(game, SLOT_MENU, "txt", path, sizeof(path));
	if (!(f = fopen(path, "r")))
		return false;
	if (!fgets(line, sizeof(line), f))
		line[0] = 0;
	fclose(f);
	return !strcmp(line, stamp);
}

static void KeepMenu(Game* game, const char* stamp)
{
	char path[512];
	FILE* f;

	Games_SlotPath(game, SLOT_MENU, "txt", path, sizeof(path));
	remove(path); /* never a stamp beside the menu of another time */
	if (!Games_SaveSlot(game, SLOT_MENU, NULL) || !(f = fopen(path, "w")))
		return;
	fputs(stamp, f);
	fclose(f);
}

/* Leaves the console on the game's menu; false if it could not. */
static bool Prepare(Game* game)
{
	char stamp[80];
	bool kept;

	if (Open(game) != CORE_OK || s_halt)
		return false;
	MenuStamp(game, stamp, sizeof(stamp));
	if (HasMenu(game, stamp) && Games_LoadSlot(game, SLOT_MENU) == LOAD_OK)
		return true;
	kept = !game->baby && Games_HasSlot(game, SLOT_OFF);
	Core_ApplySnapshot(s_fresh, s_freshSize);
	if (kept && Games_LoadSlot(game, SLOT_OFF) != LOAD_OK)
		return false; /* starting it tells the person why */
	if (kept)
		Restart(false, &s_halt);
	else
		SetStraps(false);
	if (s_halt || !GoToMenu(game, kept))
		return false;
	Core_SetInput(0);
	KeepMenu(game, stamp);
	return true;
}

/* The thread that prepares the game chosen in the list. The core is its own while s_busy is set. */
static pthread_mutex_t s_prepareLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_prepareCond	 = PTHREAD_COND_INITIALIZER;
static Game *s_wanted, *s_prepared; /* s_prepared: done with it, s_ready tells how */
static double s_wantedAt;
static bool s_busy, s_ready;

static void* PrepareThread(void* arg)
{
	(void)arg;
	RunOn(0);
	pthread_mutex_lock(&s_prepareLock);
	for (;;)
	{
		Game* game = s_wanted;
		bool ready;

		if (!game || game == s_prepared)
		{
			pthread_cond_wait(&s_prepareCond, &s_prepareLock);
			continue;
		}
		if (Now() < s_wantedAt) /* the list may only be passing over it */
		{
			pthread_mutex_unlock(&s_prepareLock);
			usleep(20000);
			pthread_mutex_lock(&s_prepareLock);
			continue;
		}
		s_busy = true;
		s_halt = false;
		pthread_mutex_unlock(&s_prepareLock);
		ready = Prepare(game);
		pthread_mutex_lock(&s_prepareLock);
		s_busy = false;
		if (!s_halt)
		{
			s_prepared = game;
			s_ready	   = ready;
		}
		pthread_cond_broadcast(&s_prepareCond);
	}
	return NULL;
}

static void Want(Game* game, double at)
{
	if (s_wanted != game)
	{
		s_halt	   = true;
		s_prepared = NULL;
		s_wantedAt = at;
	}
	else if (at < s_wantedAt)
		s_wantedAt = at;
	s_wanted = game;
	pthread_cond_broadcast(&s_prepareCond);
}

void Play_Prepare(Game* game)
{
	pthread_mutex_lock(&s_prepareLock);
	Want(game, Now() + 0.3);
	pthread_mutex_unlock(&s_prepareLock);
}

void Play_StopPreparing(void)
{
	pthread_mutex_lock(&s_prepareLock);
	Want(NULL, 0);
	while (s_busy)
		pthread_cond_wait(&s_prepareCond, &s_prepareLock);
	pthread_mutex_unlock(&s_prepareLock);
}

bool Play_IsPrepared(const Game* game)
{
	bool is;

	pthread_mutex_lock(&s_prepareLock);
	is = s_prepared == game && s_ready;
	pthread_mutex_unlock(&s_prepareLock);
	return is;
}

/* Waits until the game is on its menu; false if it has none. */
static bool TakePrepared(Game* game)
{
	bool ready;

	pthread_mutex_lock(&s_prepareLock);
	Want(game, 0);
	while (s_prepared != game)
	{
		pthread_mutex_unlock(&s_prepareLock);
		if (g_leave)
		{
			Play_StopPreparing();
			return false;
		}
		usleep(5000);
		pthread_mutex_lock(&s_prepareLock);
	}
	ready = s_ready;
	Want(NULL, 0);
	pthread_mutex_unlock(&s_prepareLock);
	return ready;
}

bool Play_Init(void)
{
	pthread_t thread;

	Log_Init();
	Core_SetDataDir("");
	Core_SetPreOpenHook(BeforeOpen, NULL);
	for (int i = 0; i < FRAMES; i++)
		if (!(s_frame[i] = PPU_NewFrame()))
			return false;
	return !pthread_create(&thread, NULL, PrepareThread, NULL);
}

static bool SaveOnLeaving(Game* game, bool off)
{
	if (!game->baby && !Games_SaveSlot(game, SLOT_OFF, NULL)) /* the Baby keeps nothing */
		return false;
	if (!off)
		return Games_SaveSlot(game, SLOT_AUTO, s_picture);
	Games_DropSlot(game, SLOT_AUTO);
	return true;
}

const char* Play_Game(Game* game, int from, bool restart, bool quick)
{
	const char* error = NULL;
	bool ready		  = quick && TakePrepared(game);
	CoreStatus status;
	LoadResult loaded = LOAD_OK;
	bool baby;

	Play_StopPreparing();
	if (g_leave)
		return NULL;
	s_halt = false;
	if ((status = Open(game)) != CORE_OK)
		return status == CORE_ERR_NO_BIOS
				   ? T("Il manque un BIOS. Ajoute-le dans App/VDream/bios.",
					   "A BIOS is missing. Add it to App/VDream/bios.")
				   : T("Fichier abîmé ou non reconnu.", "Damaged or unknown file.");
	baby = s_console == CONSOLE_VSMILEBABY;
	RunOn(1);
	if (!ready)
	{
		Core_ApplySnapshot(s_fresh, s_freshSize);
		if (from != SLOT_NONE)
			loaded = Games_LoadSlot(game, from);
		if (loaded != LOAD_OK &&
			!Menu_AskNew(game->name,
						 loaded == LOAD_OTHER_BIOS
							 ? T("Sauvegarde faite avec un autre BIOS. Pour la retrouver, change de BIOS dans les réglages.",
								 "Saved with another BIOS. To get it back, change the BIOS in the settings.")
							 : T("Sauvegarde illisible.", "This save cannot be read.")))
			return NULL;
		if (from == SLOT_NONE || loaded != LOAD_OK)
			SetStraps(g_set.intro);
		else if (restart) /* the console was off: it only starts */
			Restart(g_set.intro, NULL);
	}
	Settings_Apply();
	memset(s_picture, 0, sizeof(s_picture));
	for (;;)
	{
		MenuChoice choice;

		Input_Forget();
		if (!Run(baby))
		{
			error = Games_Bios(baby)
						? T("Le jeu s'est arrêté. Le fichier est peut-être abîmé.",
						  "The game stopped. The file may be damaged.")
						: T("Le jeu s'est arrêté. Il a sans doute besoin d'un BIOS.",
						  "The game stopped. It probably needs a BIOS.");
			Close();
			break;
		}
		choice = !g_leave ? Menu_Pause(game, s_picture) : g_set.leave == LEAVE_OFF ? MENU_LEAVE_OFF : MENU_LEAVE;
		if (choice == MENU_RESTART)
		{
			Menu_Wait(T("Redémarrage...", "Restarting..."));
			Restart(g_set.intro, NULL);
		}
		else if (choice != MENU_RESUME)
		{
			if (!SaveOnLeaving(game, choice == MENU_LEAVE_OFF) && !g_leave)
				Menu_Message(T("Sauvegarde impossible", "Could not save"),
							 T("La carte SD est peut-être pleine.", "The SD card may be full."));
			break;
		}
	}
	return error;
}
