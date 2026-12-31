/* VDream for the Miyoo Mini, on the console's own system. */
#include "app.h"

#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

volatile sig_atomic_t g_leave;

static void OnSignal(int s)
{
	(void)s;
	g_leave = 1;
}

static double Clock(clockid_t id)
{
	struct timespec t;

	clock_gettime(id, &t);
	return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

double Now(void)
{
	return Clock(CLOCK_MONOTONIC);
}

double CpuNow(void)
{
	return Clock(CLOCK_THREAD_CPUTIME_ID);
}

void RunOn(int core)
{
	cpu_set_t set;

	CPU_ZERO(&set);
	CPU_SET(core, &set);
	if (sched_setaffinity(0, sizeof(set), &set))
		fprintf(stderr, "core %d: %s\n", core, strerror(errno));
}

int main(int argc, char** argv)
{
	int picked;

	if (argc > 1 && chdir(argv[1]))
		return 1;
	signal(SIGTERM, OnSignal);
	signal(SIGINT, OnSignal);
	setvbuf(stderr, NULL, _IOLBF, 0);
	if (!Screen_Open())
		return 1;
	if (!Draw_Load())
	{
		fprintf(stderr, "interface.bin is missing\n");
		Screen_Close();
		return 1;
	}
	Settings_Load();
	Input_Open();
	Games_Find();
	if (!Play_Init())
		return 1;
	Sound_Start();
	while (!g_leave && (picked = Menu_List()) >= 0)
	{
		Game* game = g_games + picked;
		int from		= SLOT_AUTO;
		MenuStart start = Menu_AskStart(game);
		bool restart	= start != START_RESUME;
		const char* error;

		if (start == START_BACK || g_leave)
			continue;
		if (restart)
			from = !game->baby && Games_HasSlot(game, SLOT_OFF) ? SLOT_OFF : SLOT_NONE;
		snprintf(g_set.lastGame, sizeof(g_set.lastGame), "%s", game->file);
		Settings_Save();
		if (start != START_QUICK || !Play_IsPrepared(game)) /* else nothing to wait for */
			Menu_Wait(T("Chargement...", "Loading..."));
		error = Play_Game(game, from, restart, start == START_QUICK);
		if (error && !g_leave)
			Menu_Message(game->name, error);
	}
	Play_StopPreparing();
	Settings_Save();
	Sound_Stop();
	Screen_Close();
	fprintf(stderr, "closed\n");
	return 0;
}
