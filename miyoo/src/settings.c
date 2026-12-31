/* What the person chose, kept in reglages.txt beside the app. */
#include "app.h"
#include "config.h"
#include "core.h"

#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PATH "reglages.txt"

Settings g_set = {.volume = 2, .region = 2, .intro = true, .preview = true};

static const char* const s_regionKeys[REGION_COUNT] = {"us",	 "uk",	  "french",		"spanish", "german",
													   "italian", "dutch", "portuguese", "chinese"};

void Settings_UsualKeys(bool baby)
{
	static const uint16_t usual[2][KEY_FUNCTIONS] = {{
		[INPUT_UP] = KEY_UP,			 [INPUT_DOWN] = KEY_DOWN,		 [INPUT_LEFT] = KEY_LEFT,
		[INPUT_RIGHT] = KEY_RIGHT,		 [INPUT_RED] = KEY_ENTER,		 [INPUT_YELLOW] = KEY_LEFTCTRL,
		[INPUT_BLUE] = KEY_LEFTSHIFT,	 [INPUT_GREEN] = KEY_LEFTALT,	 [INPUT_ENTER] = KEY_SPACE,
		[INPUT_HELP] = KEY_E,			 [INPUT_EXIT] = KEY_RIGHTCTRL,	 [INPUT_ABC] = KEY_T}, {
		[INPUT_BABY_RED] = KEY_SPACE,	 [INPUT_BABY_YELLOW] = KEY_LEFTCTRL, [INPUT_BABY_BLUE] = KEY_LEFTSHIFT,
		[INPUT_BABY_GREEN] = KEY_LEFTALT, [INPUT_BABY_ORANGE] = KEY_T,	 [INPUT_BABY_CLOUD] = KEY_E,
		[INPUT_BABY_BALL] = KEY_ENTER,	 [INPUT_BABY_EXIT] = KEY_RIGHTCTRL, [INPUT_BABY_MODE1] = KEY_LEFT,
		[INPUT_BABY_MODE2] = KEY_UP,	 [INPUT_BABY_MODE3] = KEY_RIGHT}};

	memcpy(g_set.keys[baby], usual[baby], sizeof(usual[baby]));
}

static int Between(int value, int count)
{
	return value < 0 || value >= count ? 0 : value;
}

void Settings_Load(void)
{
	FILE* f = fopen(PATH, "r");
	char line[600];

	Settings_UsualKeys(false);
	Settings_UsualKeys(true);
	while (f && fgets(line, sizeof(line), f))
	{
		char* value = strchr(line, '=');
		int n;

		if (!value)
			continue;
		*value++					   = 0;
		value[strcspn(value, "\r\n")] = 0;
		n							   = atoi(value);
		if (!strcmp(line, "sound"))
			g_set.sound = Between(n, SOUND_COUNT);
		else if (!strcmp(line, "volume"))
			g_set.volume = Between(n, VOLUME_COUNT);
		else if (!strcmp(line, "region"))
			g_set.region = Between(n, REGION_COUNT);
		else if (!strcmp(line, "english"))
			g_set.english = n;
		else if (!strcmp(line, "intro"))
			g_set.intro = n;
		else if (!strcmp(line, "counter"))
			g_set.counter = n;
		else if (!strcmp(line, "consoles"))
			g_set.consoles = Between(n, CONSOLES);
		else if (!strcmp(line, "leave"))
			g_set.leave = Between(n, LEAVE_COUNT);
		else if (!strcmp(line, "preview"))
			g_set.preview = n;
		else if (!strcmp(line, "okona"))
			g_set.okOnA = n;
		else if (!strcmp(line, "progress"))
			g_set.ownProgress = n;
		else if (!strcmp(line, "bios"))
			snprintf(g_set.bios[0], sizeof(g_set.bios[0]), "%s", value);
		else if (!strcmp(line, "biosbaby"))
			snprintf(g_set.bios[1], sizeof(g_set.bios[1]), "%s", value);
		else if (!strcmp(line, "game"))
			snprintf(g_set.lastGame, sizeof(g_set.lastGame), "%s", value);
		else if (!strncmp(line, "key", 3) && atoi(line + 3) >= 0 && atoi(line + 3) < KEY_FUNCTIONS)
			g_set.keys[0][atoi(line + 3)] = (uint16_t)n;
		else if (!strncmp(line, "baby", 4) && atoi(line + 4) >= 0 && atoi(line + 4) < NUM_BABY_INPUTS)
			g_set.keys[1][atoi(line + 4)] = (uint16_t)n;
	}
	if (f)
		fclose(f);
	/* Keys kept from when OK was on START and red on A follow the change, once. */
	if (!g_set.okOnA && g_set.keys[0][INPUT_RED] == KEY_SPACE && g_set.keys[0][INPUT_ENTER] == KEY_ENTER)
	{
		g_set.keys[0][INPUT_RED]   = KEY_ENTER;
		g_set.keys[0][INPUT_ENTER] = KEY_SPACE;
	}
	g_set.okOnA = true;
}

void Settings_Save(void)
{
	FILE* f = fopen(PATH ".tmp", "w");
	bool ok;

	if (!f)
		return;
	fprintf(f, "sound=%d\nvolume=%d\nregion=%d\nenglish=%d\nintro=%d\ncounter=%d\ngame=%s\n", g_set.sound, g_set.volume, g_set.region,
			g_set.english, g_set.intro, g_set.counter, g_set.lastGame);
	fprintf(f, "consoles=%d\npreview=%d\nleave=%d\nprogress=%d\nokona=%d\n", g_set.consoles, g_set.preview, g_set.leave,
			g_set.ownProgress, g_set.okOnA);
	fprintf(f, "bios=%s\nbiosbaby=%s\n", g_set.bios[0], g_set.bios[1]);
	for (int i = 0; i < KEY_FUNCTIONS; i++)
		fprintf(f, "key%d=%d\n", i, g_set.keys[0][i]);
	for (int i = 0; i < NUM_BABY_INPUTS; i++)
		fprintf(f, "baby%d=%d\n", i, g_set.keys[1][i]);
	ok = !ferror(f) && !fflush(f) && !fsync(fileno(f));
	fclose(f);
	if (ok)
		rename(PATH ".tmp", PATH);
}

void Settings_Apply(void)
{
	Config_SetString("Emulation", "Region", s_regionKeys[g_set.region]);
	Config_SetString("Emulation", "SkipIntro", g_set.intro ? "false" : "true");
	Core_SetAudioSmoothing(g_set.sound == SOUND_SOFT ? 3 : 0);
}
