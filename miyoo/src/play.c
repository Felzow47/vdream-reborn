/* Running a game: the console on one core of the processor, the pictures and the sound on the other. */
#include "app.h"
#include "core.h"
#include "log.h"
#include "ppu.h"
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

bool Play_Init(void)
{
	Log_Init();
	Core_SetDataDir("");
	Core_SetPreOpenHook(BeforeOpen, NULL);
	for (int i = 0; i < FRAMES; i++)
		if (!(s_frame[i] = PPU_NewFrame()))
			return false;
	return true;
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

/* Turns the console off and on: a V.Smile game finds the progress it had put away. The Baby keeps nothing. */
static void Restart(bool baby, const char* said)
{
	static int16_t dropped[1024 * 2];

	Menu_Wait(said);
	PPU_CaptureFrame(NULL);
	Video_SetNull(true);
	if (baby)
		Core_Reset();
	else
		fprintf(stderr, "console off: %s\n", VSmile_PowerCycle() ? "ok" : "the game did not answer");
	while (Core_GetAudio(dropped, 1024) == 1024)
		;
}


const char* Play_Game(Game* game, int from, bool restart)
{
	const char *bios = Games_Bios(false), *babyBios = Games_Bios(true);
	char path[512];
	const char* error = NULL;
	Console console	  = CONSOLE_NONE;
	CoreStatus status;
	LoadResult loaded;

	Core_SetBiosConfig(CONSOLE_VSMILE, bios ? bios : "", bios != NULL);
	Core_SetBiosConfig(CONSOLE_VSMILEBABY, babyBios ? babyBios : "", babyBios != NULL);
	snprintf(path, sizeof(path), "roms/%s", game->file);
	Core_SetHomebrew(false);
	status = Core_OpenGameAuto(CONSOLE_VSMILE, path, true, false, &console);
	if (status == CORE_ERR_UNKNOWN_GAME) /* only a different dump: try it all the same */
	{
		Core_SetHomebrew(true);
		status = Core_OpenGameAuto(CONSOLE_VSMILE, path, true, false, &console);
	}
	fprintf(stderr, "game: %s, console %d, bios: %s: %s\n", game->file, console,
			console == CONSOLE_VSMILEBABY ? (babyBios ? babyBios : "none") : (bios ? bios : "none"),
			status == CORE_OK ? "ok" : Core_StatusText(status));
	if (status != CORE_OK)
	{
		Core_Shutdown();
		return status == CORE_ERR_NO_BIOS
				   ? T("Il manque un BIOS. Ajoute-le dans App/VDream/bios.",
				  "A BIOS is missing. Add it to App/VDream/bios.")
				   : T("Fichier abîmé ou non reconnu.", "Damaged or unknown file.");
	}
	loaded = from != SLOT_NONE ? Games_LoadSlot(game, from) : LOAD_OK;
	if (loaded != LOAD_OK &&
		!Menu_AskNew(game->name, loaded == LOAD_OTHER_BIOS
									 ? T("Sauvegarde faite avec un autre BIOS. Pour la retrouver, change de BIOS dans les réglages.",
									  "Saved with another BIOS. To get it back, change the BIOS in the settings.")
									 : T("Sauvegarde illisible.", "This save cannot be read.")))
	{
		Core_Shutdown();
		return NULL;
	}
	memset(s_picture, 0, sizeof(s_picture));
	RunOn(1);
	if (restart && from != SLOT_NONE && loaded == LOAD_OK) /* the console was off: it only starts */
		Restart(console == CONSOLE_VSMILEBABY, T("Chargement...", "Loading..."));
	for (;;)
	{
		MenuChoice choice;

		Input_Forget();
		if (!Run(console == CONSOLE_VSMILEBABY))
		{
			error = (console == CONSOLE_VSMILEBABY ? babyBios != NULL : bios != NULL)
						? T("Le jeu s'est arrêté. Le fichier est peut-être abîmé.",
						  "The game stopped. The file may be damaged.")
						: T("Le jeu s'est arrêté. Il a sans doute besoin d'un BIOS.",
						  "The game stopped. It probably needs a BIOS.");
			break;
		}
		choice = !g_leave ? Menu_Pause(game, s_picture) : g_set.leave == LEAVE_OFF ? MENU_LEAVE_OFF : MENU_LEAVE;
		if (choice == MENU_RESTART)
			Restart(console == CONSOLE_VSMILEBABY, T("Redémarrage...", "Restarting..."));
		else if (choice != MENU_RESUME)
		{
			if (!SaveOnLeaving(game, choice == MENU_LEAVE_OFF) && !g_leave)
				Menu_Message(T("Sauvegarde impossible", "Could not save"),
							 T("La carte SD est peut-être pleine.", "The SD card may be full."));
			break;
		}
	}
	Core_Shutdown();
	return error;
}
