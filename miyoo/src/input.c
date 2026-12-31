/* The console's buttons. Power and volume are the system's business and are left alone. */
#include "app.h"
#include "core.h"

#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define CODES 0x300
#define NODES 10
#define TAP_FRAMES 4 /* a quick tap still lasts long enough for the game to see it */
#define REPEAT_FIRST 0.35
#define REPEAT_NEXT 0.09

static int s_nodes[NODES], s_nodeCount;
static bool s_held[CODES], s_ignored[CODES];
static uint8_t s_tap[32];

static const struct
{
	uint16_t code;
	uint8_t ui;
	const char* name;
} s_buttons[] = {{KEY_UP, UI_UP, "Haut"},		   {KEY_DOWN, UI_DOWN, "Bas"},	  {KEY_LEFT, UI_LEFT, "Gauche"},
				 {KEY_RIGHT, UI_RIGHT, "Droite"},  {KEY_SPACE, UI_OK, "A"},		  {KEY_LEFTCTRL, UI_BACK, "B"},
				 {KEY_LEFTSHIFT, UI_X, "X"},	   {KEY_LEFTALT, UI_NONE, "Y"},	  {KEY_ENTER, UI_START, "Start"},
				 {KEY_RIGHTCTRL, UI_NONE, "Select"}, {KEY_E, UI_L, "L1"},			  {KEY_T, UI_R, "R1"},
				 {KEY_TAB, UI_L, "L2"},			   {KEY_BACKSPACE, UI_R, "R2"},	  {KEY_ESC, UI_MENU, "Menu"}};
#define BUTTONS (int)(sizeof(s_buttons) / sizeof(*s_buttons))

void Input_Open(void)
{
	const char* fake = getenv("VDREAM_INPUT"); /* tests on a PC: a pipe */
	char path[32], name[64];

	for (int i = 0; i < NODES; i++)
	{
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(fake ? fake : path, O_RDONLY | O_NONBLOCK);
		if (fd < 0)
			continue;
		if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) < 0)
			strcpy(name, "?");
		fprintf(stderr, "buttons: %s (%s)\n", fake ? fake : path, name);
		s_nodes[s_nodeCount++] = fd;
		if (fake)
			break;
	}
	if (!s_nodeCount)
		fprintf(stderr, "buttons: no device\n");
}

static bool NextEvent(int* code, bool* down)
{
	struct input_event e;

	for (int i = 0; i < s_nodeCount; i++)
		while (read(s_nodes[i], &e, sizeof(e)) == (ssize_t)sizeof(e))
		{
			if (e.type != EV_KEY || e.value == 2 || e.code >= CODES || e.code == KEY_POWER || e.code == KEY_VOLUMEUP ||
				e.code == KEY_VOLUMEDOWN)
				continue;
			*code		   = e.code;
			*down		   = e.value != 0;
			s_held[e.code] = *down;
			if (!*down)
				s_ignored[e.code] = false;
			return true;
		}
	return false;
}

void Input_Forget(void)
{
	int code;
	bool down;

	while (NextEvent(&code, &down))
		;
	memcpy(s_ignored, s_held, sizeof(s_ignored));
	memset(s_tap, 0, sizeof(s_tap));
}

static UiKey UiOf(int code)
{
	for (int i = 0; i < BUTTONS; i++)
		if (s_buttons[i].code == code)
			return (UiKey)s_buttons[i].ui;
	return UI_NONE;
}

UiKey Input_WaitUi(void)
{
	static int repeated;
	static double repeatAt;
	int code;
	bool down;

	while (!g_leave)
	{
		while (NextEvent(&code, &down))
		{
			UiKey key = UiOf(code);

			if (!down || key == UI_NONE)
				continue;
			repeated = key <= UI_RIGHT || key == UI_L || key == UI_R ? code : 0;
			repeatAt = Now() + REPEAT_FIRST;
			return key;
		}
		if (repeated && s_held[repeated] && !s_ignored[repeated] && Now() >= repeatAt)
		{
			repeatAt = Now() + REPEAT_NEXT;
			return UiOf(repeated);
		}
		usleep(10000);
	}
	return UI_NONE;
}

int Input_WaitCode(void)
{
	int code;
	bool down;

	while (!g_leave)
	{
		while (NextEvent(&code, &down))
			if (down)
				return code == KEY_ESC ? 0 : code;
		usleep(10000);
	}
	return 0;
}

static uint32_t PadOf(int code, bool baby)
{
	uint32_t pad = 0;

	for (int i = 0; i < KEY_FUNCTIONS; i++)
		if (g_set.keys[baby][i] == code)
			pad |= 1u << i;
	return pad;
}

uint32_t Input_Pad(bool baby, bool* menu)
{
	uint32_t pad = 0;
	int code;
	bool down;

	*menu = false;
	while (NextEvent(&code, &down))
	{
		uint32_t does = down ? PadOf(code, baby) : 0;

		*menu |= down && code == KEY_ESC;
		for (int i = 0; i < 32; i++)
			if (does >> i & 1)
				s_tap[i] = TAP_FRAMES;
	}
	for (int i = 0; i < CODES; i++)
		if (s_held[i] && !s_ignored[i])
			pad |= PadOf(i, baby);
	for (int i = 0; i < 32; i++)
		if (s_tap[i])
		{
			s_tap[i]--;
			pad |= 1u << i;
		}
	return pad;
}

const char* Input_CodeName(int code)
{
	static const char* const english[] = {"Up", "Down", "Left", "Right"};
	static char other[16];

	for (int i = 0; i < BUTTONS; i++)
		if (s_buttons[i].code == code)
			return i < 4 && g_set.english ? english[i] : s_buttons[i].name;
	snprintf(other, sizeof(other), "%d", code);
	return other;
}
