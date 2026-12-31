/* Every screen of the app but the game itself. */
#include "app.h"
#include "core.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define WHITE RGB(240, 242, 246)
#define GREY RGB(150, 157, 170)
#define DARK RGB(17, 19, 24)
#define PANEL RGB(34, 37, 45)
#define BLUE RGB(45, 116, 228)
#define GOLD RGB(245, 197, 66)

static uint32_t s_pixels[UI_W * UI_H];
static Canvas s_ui = {UI_W, UI_H, s_pixels};
static uint32_t s_behind[UI_W * UI_H]; /* the stopped game, darkened */
static bool s_overGame;

static void Background(void)
{
	if (s_overGame)
		memcpy(s_pixels, s_behind, sizeof(s_pixels));
	else
		Draw_Gradient(&s_ui, RGB(30, 33, 41), DARK);
}

static void Header(const char* title)
{
	Draw_Box(&s_ui, 0, 0, UI_W, 56, 0, ALPHA(DARK, 200));
	Draw_Image(&s_ui, &g_logo, 16, (56 - g_logo.h) / 2);
	if (title)
		Draw_Text(&s_ui, FONT_NORMAL, UI_W - 16 - Draw_TextWidth(FONT_NORMAL, title), 15, 0, WHITE, title);
}

typedef struct Hint
{
	const char *button, *does;
	uint32_t color;
} Hint;

#define HINT_A(does) {"A", does, RGB(214, 64, 69)}
#define HINT_B(does) {"B", does, RGB(222, 170, 40)}
#define HINT_X(does) {"X", does, RGB(52, 120, 220)}
#define HINT(button, does) {button, does, RGB(88, 95, 110)}

static void Hints(const Hint* hints, int count)
{
	int x = 16, y = UI_H - 34;

	Draw_Box(&s_ui, 0, UI_H - 42, UI_W, 42, 0, ALPHA(DARK, 200));
	for (int i = 0; i < count; i++)
	{
		int w = Draw_TextWidth(FONT_SMALL, hints[i].button) + 14;

		if (w < 26)
			w = 26;
		Draw_Box(&s_ui, x, y, w, 26, 13, hints[i].color);
		Draw_Text(&s_ui, FONT_SMALL, x + (w - Draw_TextWidth(FONT_SMALL, hints[i].button)) / 2, y + 2, 0, WHITE,
				  hints[i].button);
		x = Draw_Text(&s_ui, FONT_SMALL, x + w + 8, y + 2, 0, GREY, hints[i].does) + 22;
	}
}

#define HINTS(...) Hints((const Hint[]){__VA_ARGS__}, (int)(sizeof((const Hint[]){__VA_ARGS__}) / sizeof(Hint)))

static int Step(int at, int by, int count)
{
	return (at + by + count) % count;
}

/* ---- small windows ---- */

/* A question or a message with its answers. Returns the answer, -1 for B. */
/* details: a line under each answer (NULL: none). tick: a last row to tick or not, called `tickName` (NULL: none). */
static int AskMore(const char* title, const char* text, const char* const* answers, const char* const* details, int count,
				   int chosen, bool* tick, const char* tickName)
{
	int w = 480, textH, h, x = (UI_W - w) / 2, y, rowH = details ? 64 : 40;

	textH = text ? Draw_Paragraph(&s_ui, FONT_SMALL, 0, UI_H, w - 48, 8, 0, text) + 14 : 0;
	h	  = 24 + 34 + 10 + textH + count * (rowH + 6) + (tick ? 46 : 0) + 14;
	y	  = (UI_H - 42 - h) / 2;
	for (;;)
	{
		Background();
		Draw_Box(&s_ui, x, y, w, h, 14, PANEL);
		Draw_Text(&s_ui, FONT_NORMAL, x + 24, y + 24, w - 48, WHITE, title);
		if (text)
			Draw_Paragraph(&s_ui, FONT_SMALL, x + 24, y + 68, w - 48, 8, GREY, text);
		for (int i = 0; i < count; i++)
		{
			int top = y + 68 + textH + i * (rowH + 6);

			Draw_Box(&s_ui, x + 16, top, w - 32, rowH, 9, i == chosen ? BLUE : RGB(46, 50, 60));
			Draw_Text(&s_ui, FONT_NORMAL, x + (w - Draw_TextWidth(FONT_NORMAL, answers[i])) / 2, top + 7, 0, WHITE,
					  answers[i]);
			if (details)
				Draw_Text(&s_ui, FONT_SMALL, x + (w - Draw_TextWidth(FONT_SMALL, details[i])) / 2, top + 35, 0,
						  i == chosen ? WHITE : GREY, details[i]);
		}
		if (tick)
		{
			int top = y + 68 + textH + count * (rowH + 6), left = x + 36;

			if (chosen == count)
				Draw_Box(&s_ui, x + 16, top, w - 32, 40, 9, BLUE);
			Draw_Box(&s_ui, left, top + 9, 22, 22, 5, WHITE);
			Draw_Box(&s_ui, left + 2, top + 11, 18, 18, 4, chosen == count ? BLUE : PANEL);
			if (*tick)
			{
				Draw_Line(&s_ui, left + 6, top + 20, left + 10, top + 24, 1.5f, 1.5f, WHITE);
				Draw_Line(&s_ui, left + 10, top + 24, left + 17, top + 15, 1.5f, 1.5f, WHITE);
			}
			Draw_Text(&s_ui, FONT_NORMAL, left + 34, top + 7, 0, WHITE, tickName);
		}
		if (tick && chosen == count)
			HINTS(HINT_A(*tick ? T("Décocher", "Uncheck") : T("Cocher", "Check")), HINT_B(T("Retour", "Back")));
		else if (count > 1)
			HINTS(HINT_A(T("Choisir", "Choose")), HINT_B(T("Retour", "Back")));
		else
			HINTS(HINT_A("OK"));
		Screen_Show(&s_ui);
		switch (Input_WaitUi())
		{
			case UI_UP:
				chosen = Step(chosen, -1, count + !!tick);
				break;
			case UI_DOWN:
				chosen = Step(chosen, 1, count + !!tick);
				break;
			case UI_OK:
			case UI_START:
				if (chosen < count)
					return chosen;
				*tick = !*tick;
				break;
			case UI_NONE:
			case UI_BACK:
				return -1;
			default:
				break;
		}
	}
}

static int Ask(const char* title, const char* text, const char* const* answers, int count, int chosen)
{
	return AskMore(title, text, answers, NULL, count, chosen, NULL, NULL);
}

void Menu_Message(const char* title, const char* text)
{
	Ask(title, text, (const char* const[]){"OK"}, 1, 0);
}

void Menu_Wait(const char* text)
{
	Background();
	Draw_Text(&s_ui, FONT_BIG, (UI_W - Draw_TextWidth(FONT_BIG, text)) / 2, 220, 0, WHITE, text);
	Screen_Show(&s_ui);
}

/* ---- settings ---- */

#define LABEL_W 102
#define LABEL_H 44
#define RED RGB(226, 62, 68)
#define YELLOW RGB(240, 196, 50)
#define SKY RGB(58, 128, 236)
#define GREEN RGB(62, 178, 92)
#define ORANGE RGB(242, 138, 30)

/* The keys of the two real pads: where each is in the picture, in thousandths of its size, and where its label goes around
 * it on the screen. */
typedef struct PadKey
{
	uint8_t input;
	const char *french, *english;
	uint32_t color;
	short x, y, labelX, labelY;
} PadKey;

static const PadKey s_pad[2][KEY_FUNCTIONS] = {
	{{INPUT_UP, "Haut", "Up", 0, 133, 75, 4, 62},
	 {INPUT_DOWN, "Bas", "Down", 0, 151, 439, 6, 262},
	 {INPUT_LEFT, "Gauche", "Left", 0, 10, 268, 6, 206},
	 {INPUT_RIGHT, "Droite", "Right", 0, 262, 217, 110, 62},
	 {INPUT_RED, "Rouge", "Red", RED, 580, 142, 216, 62},
	 {INPUT_YELLOW, "Jaune", "Yellow", YELLOW, 698, 75, 322, 62},
	 {INPUT_BLUE, "Bleu", "Blue", SKY, 819, 90, 428, 62},
	 {INPUT_GREEN, "Vert", "Green", GREEN, 919, 171, 534, 62},
	 {INPUT_ENTER, "OK", "OK", 0, 797, 478, 532, 236},
	 {INPUT_HELP, "Aide", "Help", 0, 505, 630, 163, 390},
	 {INPUT_EXIT, "Quitter", "Exit", 0, 545, 736, 269, 390},
	 {INPUT_ABC, "ABC", "ABC", 0, 686, 826, 375, 390}},
	{{INPUT_BABY_YELLOW, "Jaune", "Yellow", YELLOW, 99, 238, 6, 170},
	 {INPUT_BABY_BLUE, "Bleu", "Blue", SKY, 315, 351, 163, 390},
	 {INPUT_BABY_ORANGE, "Orange", "Orange", ORANGE, 504, 435, 269, 390},
	 {INPUT_BABY_GREEN, "Vert", "Green", GREEN, 690, 365, 375, 390},
	 {INPUT_BABY_RED, "Rouge", "Red", RED, 918, 252, 532, 170},
	 {INPUT_BABY_CLOUD, "Nuage", "Cloud", 0, 144, 582, 6, 262},
	 {INPUT_BABY_BALL, "Balle", "Ball", 0, 853, 603, 532, 262},
	 {INPUT_BABY_EXIT, "Quitter", "Exit", 0, 513, 39, 216, 62},
	 {INPUT_BABY_MODE1, "Mode 1", "Mode 1", 0, 425, 112, 110, 62},
	 {INPUT_BABY_MODE2, "Mode 2", "Mode 2", 0, 531, 133, 322, 62},
	 {INPUT_BABY_MODE3, "Mode 3", "Mode 3", 0, 605, 115, 428, 62}}};

static void Arrow(float x0, float y0, float x1, float y1, uint32_t color)
{
	float length = hypotf(x1 - x0, y1 - y0), back = 13 / (length > 1 ? length : 1);
	float bx = x1 - (x1 - x0) * back, by = y1 - (y1 - y0) * back;

	Draw_Line(&s_ui, x0, y0, bx, by, 2.4f, 2.4f, ALPHA(0, 130));
	Draw_Line(&s_ui, bx, by, x1, y1, 6.2f, 1, ALPHA(0, 130));
	Draw_Line(&s_ui, x0, y0, bx, by, 1, 1, color);
	Draw_Line(&s_ui, bx, by, x1, y1, 4.6f, 0, color);
}

/* The picture of the pad with every key around it, like the version for PC. */
static void WholePad(bool baby, int count, int chosen, bool waiting)
{
	const Image* pad = &g_pads[baby];
	int x = (UI_W - pad->w) / 2, y = 122 + (254 - pad->h) / 2;

	Draw_Image(&s_ui, pad, x, y);
	for (int pass = 0; pass < 2; pass++) /* the chosen one comes over the others */
		for (int i = 0; i < count; i++)
		{
			const PadKey* key = &s_pad[baby][i];
			bool above = key->labelY < 120, below = key->labelY > 380;
			int lx = key->labelX, ly = key->labelY;
			uint32_t bg = i != chosen ? PANEL : waiting ? RGB(184, 130, 20) : BLUE;

			if ((i == chosen) != pass)
				continue;
			Arrow((float)(above || below ? lx + LABEL_W / 2 : lx < 300 ? lx + LABEL_W : lx),
				  (float)(above ? ly + LABEL_H : below ? ly : ly + LABEL_H / 2), (float)(x + key->x * pad->w / 1000),
				  (float)(y + key->y * pad->h / 1000), i == chosen ? GOLD : WHITE);
			Draw_Box(&s_ui, lx, ly, LABEL_W, LABEL_H, 8, bg);
			if (key->color)
				Draw_Box(&s_ui, lx + 5, ly + 7, 4, LABEL_H - 14, 2, key->color);
			Draw_Text(&s_ui, FONT_SMALL, lx + 14, ly + 2, 0, WHITE, T(key->french, key->english));
			Draw_Text(&s_ui, FONT_SMALL, lx + 14, ly + 21, LABEL_W - 16, i == chosen ? WHITE : GREY,
					  waiting && i == chosen ? "..." : Input_CodeName(g_set.keys[baby][key->input]));
		}
}

/* The keys in a list, and the chosen one shown on the picture. */
static void KeyList(bool baby, int count, int chosen, bool waiting)
{
	const Image* pad = &g_pads[baby];
	const char* reset = T("Réinitialiser", "Reset to default");
	int x = 238 + (396 - pad->w) / 2, y = 102;

	for (int i = 0; i < 2; i++)
	{
		const char* name = i ? "V.Smile Baby" : "V.Smile";

		Draw_Box(&s_ui, 16 + i * 148, 62, 140, 30, 9, i == baby ? BLUE : PANEL);
		Draw_Text(&s_ui, FONT_SMALL, 16 + i * 148 + (140 - Draw_TextWidth(FONT_SMALL, name)) / 2, 66, 0,
				  i == baby ? WHITE : GREY, name);
	}
	Draw_Box(&s_ui, 10, 98, 222, 336, 12, ALPHA(PANEL, 235));
	Draw_Image(&s_ui, pad, x, y);
	for (int i = 0; i <= count; i++)
	{
		const PadKey* key = &s_pad[baby][i < count ? i : 0];
		int top			  = 103 + i * 25;

		if (i == chosen)
			Draw_Box(&s_ui, 14, top, 214, 25, 7, waiting ? RGB(184, 130, 20) : BLUE);
		if (i == count)
			Draw_Text(&s_ui, FONT_SMALL, 42, top + 2, 0, WHITE, reset);
		else
		{
			const char* value = waiting && i == chosen ? "..." : Input_CodeName(g_set.keys[baby][key->input]);

			if (key->color)
				Draw_Box(&s_ui, 22, top + 6, 13, 13, 6, key->color);
			Draw_Text(&s_ui, FONT_SMALL, 42, top + 2, 0, WHITE, T(key->french, key->english));
			Draw_Text(&s_ui, FONT_SMALL, 218 - Draw_TextWidth(FONT_SMALL, value), top + 2, 0, i == chosen ? WHITE : GREY,
					  value);
		}
	}
	if (chosen < count)
	{
		const PadKey* key = &s_pad[baby][chosen];
		char text[80];
		int w;

		snprintf(text, sizeof(text), "%s : %s", T(key->french, key->english),
				 waiting ? T("appuie sur un bouton", "press a button") : Input_CodeName(g_set.keys[baby][key->input]));
		w = Draw_TextWidth(FONT_NORMAL, text) + 32;
		Arrow(436, 386, (float)(x + key->x * pad->w / 1000), (float)(y + key->y * pad->h / 1000), GOLD);
		Draw_Box(&s_ui, 436 - w / 2, 386, w, 40, 10, waiting ? RGB(184, 130, 20) : BLUE);
		Draw_Text(&s_ui, FONT_NORMAL, 436 - w / 2 + 16, 393, 0, WHITE, text);
	}
}

static void KeysScreen(void)
{
	static bool baby;
	int chosen	 = 0;
	bool waiting = false, whole = false;

	for (;;)
	{
		int count = baby ? NUM_BABY_INPUTS : KEY_FUNCTIONS, rows = whole ? count : count + 1;

		Background();
		Header(whole ? baby ? "V.Smile Baby" : "V.Smile" : T("Boutons", "Buttons"));
		(whole ? WholePad : KeyList)(baby, count, chosen, waiting);
		if (waiting)
			HINTS(HINT("Menu", T("Annuler", "Cancel")));
		else
			HINTS(HINT_A(T("Changer", "Change")),
				  HINT_X(whole ? T("Liste", "List") : T("Manette", "Pad")),
				  HINT("L / R", "V.Smile / Baby"), HINT_B(T("Retour", "Back")));
		Screen_Show(&s_ui);
		if (waiting)
		{
			uint16_t* keys = g_set.keys[baby];
			int code	   = Input_WaitCode();
			int input	   = s_pad[baby][chosen].input;

			waiting = false;
			if (!code)
				continue;
			for (int i = 0; i < count; i++) /* the key that had this button takes the old one */
				if (keys[i] == code)
					keys[i] = keys[input];
			keys[input] = (uint16_t)code;
			continue;
		}
		switch (Input_WaitUi())
		{
			case UI_UP:
				chosen = Step(chosen, -1, rows);
				break;
			case UI_DOWN:
				chosen = Step(chosen, 1, rows);
				break;
			case UI_LEFT:
			case UI_RIGHT:
			case UI_L:
			case UI_R:
				baby   = !baby;
				chosen = 0;
				break;
			case UI_X:
				whole  = !whole;
				chosen = chosen < count ? chosen : 0;
				break;
			case UI_OK:
				if (chosen == count)
					Settings_UsualKeys(baby);
				else
					waiting = true;
				break;
			case UI_BACK:
				if (!whole)
					return;
				whole = false;
				break;
			case UI_NONE:
			case UI_MENU:
				return;
			default:
				break;
		}
	}
}

/* Pieces of one line in turn plain and blue, centered. */
static void Line(int y, const char* const* pieces, int count)
{
	int w = 0, x;

	for (int i = 0; i < count; i++)
		w += Draw_TextWidth(FONT_SMALL, pieces[i]);
	x = (UI_W - w) / 2;
	for (int i = 0; i < count; i++)
		x = Draw_Text(&s_ui, FONT_SMALL, x, y, 0, i & 1 ? RGB(138, 180, 248) : WHITE, pieces[i]);
}

/* The same page as in the version for PC. */
static void About(void)
{
	int y;

	Background();
	Draw_Image(&s_ui, &g_bigLogo, (UI_W - g_bigLogo.w) / 2, 6);
	Draw_Centered(&s_ui, FONT_NORMAL, 0, 82, UI_W, 1, WHITE, "VDream Reborn v" APP_VERSION);
	y = 112;
	y += Draw_Centered(&s_ui, FONT_SMALL, 16, y, UI_W - 32, 5, WHITE,
					   T("VDream Reborn est un émulateur libre et open source pour les systèmes de la famille VTech V.Smile. "
						 "Cette version pour Miyoo Mini fait tourner les jeux originaux et les homebrews de la V.Smile (2004) "
						 "et de la V.Smile Baby (2006).",
						 "VDream Reborn is a free and open-source emulator for the VTech V.Smile family systems. This version "
						 "for the Miyoo Mini runs original games and homebrew for the V.Smile (2004) and the V.Smile Baby "
						 "(2006)."));
	y += 8;
	Line(y,
		 (const char* const[]){T("VDream Reborn est un fork de ", "VDream Reborn is a fork by "), "Felzow47",
							   T(", basé sur ", ", based on "), "V.Dream"},
		 4);
	y += Draw_LineHeight(FONT_SMALL);
	Line(y, (const char* const[]){T("de FODSOFT (Néo Foderé de Frutos).", "by FODSOFT (Néo Foderé de Frutos).")}, 1);
	y += Draw_LineHeight(FONT_SMALL) + 4;
	Line(y, (const char* const[]){"", "github.com/Felzow47/vdream-reborn"}, 2);
	y += Draw_LineHeight(FONT_SMALL) + 8;
	Draw_Box(&s_ui, 28, y, UI_W - 56, 1, 0, RGB(90, 96, 110));
	y += 10;
	Draw_Image(&s_ui, &g_fodsoft, 28, y + 30);
	y += Draw_Paragraph(&s_ui, FONT_SMALL, 132, y, UI_W - 132 - 16, 5, GREY,
						T("VDream Reborn est un projet indépendant. Il n'est ni affilié à FODSOFT™, à VTech® ou à l'une de ses "
						  "filiales, ni approuvé par eux, ni lié à eux de quelque manière que ce soit.",
						  "VDream Reborn is an independent project and is not affiliated with, endorsed by, or in any way "
						  "connected to FODSOFT™, VTech® or any of its subsidiaries or affiliates."));
	Draw_Paragraph(&s_ui, FONT_SMALL, 132, y + 4, UI_W - 132 - 16, 2, WHITE,
				   "© 2026 FODSOFT™. Néo Foderé de Frutos.\n© 2026 Felzow47 (VDream Reborn).");
	HINTS(HINT_B(T("Fermer", "Close")));
	Screen_Show(&s_ui);
	for (;;)
		switch (Input_WaitUi())
		{
			case UI_NONE:
			case UI_OK:
			case UI_BACK:
			case UI_START:
			case UI_MENU:
				return;
			default:
				break;
		}
}

static void DataScreen(void);

static void BiosScreen(void)
{
	int chosen = 0;

	for (;;)
	{
		int by = 0;

		Background();
		Header("BIOS");
		for (int i = 0; i < 2; i++)
		{
			const char* path = Games_Bios(i);
			const char* name = path ? strrchr(path, '/') + 1 : T("Aucun", "None");
			int y = 74 + i * 96, w = Draw_TextWidth(FONT_NORMAL, name);

			w = w > 480 ? 480 : w;
			Draw_Box(&s_ui, 16, y, UI_W - 32, 86, 12, i == chosen ? BLUE : ALPHA(PANEL, 235));
			Draw_Text(&s_ui, FONT_SMALL, 40, y + 12, 0, i == chosen ? WHITE : GREY, i ? "V.Smile Baby" : "V.Smile");
			Draw_Text(&s_ui, FONT_NORMAL, (UI_W - w) / 2, y + 42, 480, WHITE, name);
			if (i == chosen)
			{
				Draw_Text(&s_ui, FONT_NORMAL, 40, y + 42, 0, WHITE, "<");
				Draw_Text(&s_ui, FONT_NORMAL, UI_W - 40 - Draw_TextWidth(FONT_NORMAL, ">"), y + 42, 0, WHITE, ">");
			}
		}
		Draw_Paragraph(&s_ui, FONT_SMALL, 40, 280, UI_W - 80, 5, GREY,
					   T("Mets tes BIOS dans App/VDream/bios, sur la carte SD. Le choix s'applique au prochain jeu lancé.\n"
						"Une sauvegarde marche seulement avec le BIOS utilisé pour la faire.",
						"Put your BIOS files in App/VDream/bios on the SD card. The choice applies to the next game you start.\n"
						"A save only works with the BIOS it was made with."));
		HINTS(HINT_A(T("Changer", "Change")), HINT_B(T("Retour", "Back")));
		Screen_Show(&s_ui);
		switch (Input_WaitUi())
		{
			case UI_UP:
			case UI_DOWN:
				chosen = !chosen;
				break;
			case UI_LEFT:
				by = -1;
				break;
			case UI_RIGHT:
			case UI_OK:
				by = 1;
				break;
			case UI_NONE:
			case UI_BACK:
			case UI_MENU:
				return;
			default:
				break;
		}
		if (by)
			Games_NextBios(chosen, by);
	}
}

enum
{
	SET_VOLUME,
	SET_SOUND,
	SET_COUNTER,
	SET_LIST,
	SET_LEAVE,
	SET_KEYS,
	SET_BIOS,
	SET_DATA,
	SET_REGION,
	SET_INTRO,
	SET_LANGUAGE,
	SET_ABOUT,
	SET_COUNT
};

static void SettingsScreen(void)
{
	int chosen = 0;

	for (;;)
	{
		const char* const sounds[]	= {T("Juste", "Exact"), T("Simple", "Simple"), T("Doux", "Soft")};
		const char* const volumes[] = {T("Bas", "Low"), T("Moyen", "Medium"), T("Fort", "High"), T("Très fort", "Very high")};
		const char* const soundIs[] = {
			T("Garde la bonne hauteur si le jeu ralentit.", "Keeps the right pitch if the game slows down."),
			T("Devient plus grave si le jeu ralentit.", "Gets deeper if the game slows down."),
			T("Comme Juste, avec moins d'aigus.", "Like Exact, with less treble.")};
		const char* const regions[] = {T("Anglais (États-Unis)", "English (US)"),
									   T("Anglais (Royaume-Uni)", "English (UK)"),
									   T("Français", "French"),
									   T("Espagnol", "Spanish"),
									   T("Allemand", "German"),
									   T("Italien", "Italian"),
									   T("Néerlandais", "Dutch"),
									   T("Portugais", "Portuguese"),
									   T("Chinois", "Chinese")};
		const char* const leaves[] = {T("Demander", "Ask"), T("Reprendre plus tard", "Resume later"),
									  T("Éteindre la console", "Turn off the console")};
		const char* const leaveIs[] = {
			T("Le choix t'est proposé à chaque fois.", "You choose each time."),
			T("Le jeu reprendra exactement au même endroit.", "The game will resume exactly where you left it."),
			T("Démarrage normal au prochain lancement.", "Normal start next time you play.")};
		const char* later = T("S'applique au prochain jeu lancé.", "Applies to the next game you start.");
		const struct
		{
			const char *name, *value, *help;
		} rows[SET_COUNT] = {
			[SET_VOLUME]   = {T("Volume", "Volume"), volumes[g_set.volume],
							  T("S'ajoute aux boutons de volume de la Miyoo.",
							  "Works along with the Miyoo's volume buttons.")},
			[SET_SOUND]	   = {T("Son", "Sound"), sounds[g_set.sound], soundIs[g_set.sound]},
			[SET_COUNTER]  = {T("Compteur FPS", "FPS counter"), g_set.counter ? T("Oui", "On") : T("Non", "Off"),
							  T("Affiché en haut à gauche pendant le jeu.", "Shown at the top left while you play.")},
			[SET_LIST]	   = {T("Liste des jeux", "Game list"), g_set.preview ? T("Avec aperçu", "With preview") : T("Simple",
			  "Simple"),
							  T("Raccourci : X dans la liste.", "Shortcut: X in the list.")},
			[SET_LEAVE]	   = {T("En quittant un jeu", "When quitting a game"), leaves[g_set.leave],
							  leaveIs[g_set.leave]},
			[SET_KEYS]	   = {T("Boutons", "Buttons"), "", T("Pour la V.Smile et la V.Smile Baby.",
			  "For the V.Smile and the V.Smile Baby.")},
			[SET_BIOS]	   = {"BIOS", "", T("Pour la V.Smile et la V.Smile Baby.", "For the V.Smile and the V.Smile Baby.")},
			[SET_DATA]	   = {T("Sauvegardes", "Saves"), "", T("Voir et effacer les sauvegardes.", "See and erase the saves.")},
			[SET_REGION]   = {T("Langue de la V.Smile", "V.Smile language"), regions[g_set.region], later},
			[SET_INTRO]	   = {T("Intro VTech", "VTech intro"), g_set.intro ? T("Oui", "On") : T("Non", "Off"), later},
			[SET_LANGUAGE] = {T("Langue de l'app", "App language"), g_set.english ? "English" : "Français", ""},
			[SET_ABOUT]	   = {T("À propos", "About"), "", ""}};
		int by = 0;

		Background();
		Header(T("Réglages", "Settings"));
		Draw_Box(&s_ui, 16, 64, UI_W - 32, SET_COUNT * 28 + 8, 12, ALPHA(PANEL, 235));
		for (int i = 0; i < SET_COUNT; i++)
		{
			int y = 68 + i * 28, right = UI_W - 40;

			if (i == chosen)
				Draw_Box(&s_ui, 22, y, UI_W - 44, 28, 8, BLUE);
			Draw_Text(&s_ui, FONT_NORMAL, 40, y + 2, 0, WHITE, rows[i].name);
			if (*rows[i].value && i == chosen)
			{
				right -= Draw_TextWidth(FONT_NORMAL, ">");
				Draw_Text(&s_ui, FONT_NORMAL, right, y + 2, 0, WHITE, ">");
				right -= 12;
			}
			right -= Draw_TextWidth(FONT_NORMAL, rows[i].value);
			Draw_Text(&s_ui, FONT_NORMAL, right, y + 2, 0, i == chosen ? WHITE : GREY, rows[i].value);
			if (*rows[i].value && i == chosen)
				Draw_Text(&s_ui, FONT_NORMAL, right - 12 - Draw_TextWidth(FONT_NORMAL, "<"), y + 2, 0, WHITE, "<");
		}
		Draw_Text(&s_ui, FONT_SMALL, 40, 413, UI_W - 80, GREY, rows[chosen].help);
		HINTS(HINT_A(*rows[chosen].value ? T("Changer", "Change") : T("Ouvrir", "Open")), HINT_B(T("Retour", "Back")));
		Screen_Show(&s_ui);
		switch (Input_WaitUi())
		{
			case UI_UP:
				chosen = Step(chosen, -1, SET_COUNT);
				break;
			case UI_DOWN:
				chosen = Step(chosen, 1, SET_COUNT);
				break;
			case UI_LEFT:
				by = -1;
				break;
			case UI_RIGHT:
				by = 1;
				break;
			case UI_OK:
				by = 1;
				if (chosen == SET_KEYS)
					KeysScreen();
				else if (chosen == SET_BIOS)
					BiosScreen();
				else if (chosen == SET_DATA)
					DataScreen();
				else if (chosen == SET_ABOUT)
					About();
				break;
			case UI_NONE:
			case UI_BACK:
			case UI_MENU:
				Settings_Save();
				Settings_Apply();
				return;
			default:
				break;
		}
		if (!by)
			continue;
		if (chosen == SET_VOLUME)
			g_set.volume = Step(g_set.volume, by, VOLUME_COUNT);
		else if (chosen == SET_SOUND)
			g_set.sound = Step(g_set.sound, by, SOUND_COUNT);
		else if (chosen == SET_COUNTER)
			g_set.counter = !g_set.counter;
		else if (chosen == SET_LIST)
			g_set.preview = !g_set.preview;
		else if (chosen == SET_LEAVE)
			g_set.leave = Step(g_set.leave, by, LEAVE_COUNT);
		else if (chosen == SET_REGION)
			g_set.region = Step(g_set.region, by, REGION_COUNT);
		else if (chosen == SET_INTRO)
			g_set.intro = !g_set.intro;
		else if (chosen == SET_LANGUAGE)
			g_set.english = !g_set.english;
	}
}

/* ---- the list of games ---- */

#define ROWS 8
#define ROW_H 42
#define LIST_Y 99
#define SIDE_X 406
#define SIDE_W 218
#define SHOT_SHOWN_H 150

static int* s_rows; /* the games of the chosen console, as places in g_games */
static int s_rowCount;

static void FindRows(void)
{
	if (!s_rows && !(s_rows = malloc((size_t)(g_gameCount + 1) * sizeof(int))))
		abort();
	s_rowCount = 0;
	for (int i = 0; i < g_gameCount; i++)
		if (g_set.consoles == CONSOLES_ALL || g_games[i].baby == (g_set.consoles == CONSOLES_BABY))
			s_rows[s_rowCount++] = i;
}

/* Which console's games are shown, always in sight. */
static void Tabs(void)
{
	const char* const names[CONSOLES] = {T("Tout", "All"), "V.Smile", "V.Smile Baby"};
	int x							  = 10;

	for (int i = 0; i < CONSOLES; i++)
	{
		bool on = i == g_set.consoles;
		int w	= Draw_TextWidth(FONT_SMALL, names[i]) + 62;

		Draw_Box(&s_ui, x, 60, w, 34, 9, on ? BLUE : PANEL);
		Draw_Image(&s_ui, &g_icons[i], x + 10 + (30 - g_icons[i].w) / 2, 60 + (34 - g_icons[i].h) / 2);
		Draw_Text(&s_ui, FONT_SMALL, x + 48, 66, 0, on ? WHITE : GREY, names[i]);
		x += w + 8;
	}
}

static void Side(const Game* game)
{
	static uint16_t shot[SHOT_W * SHOT_H];
	const Image* cartridge = &g_cartridges[game->baby];
	int y				   = LIST_Y;

	if (game->started && Games_LoadShot(game, SLOT_AUTO, shot))
		Draw_Shot(&s_ui, shot, SIDE_X, y, SIDE_W, SHOT_SHOWN_H, 10);
	else
	{
		Draw_Box(&s_ui, SIDE_X, y, SIDE_W, SHOT_SHOWN_H, 10, PANEL);
		Draw_Image(&s_ui, cartridge, SIDE_X + (SIDE_W - cartridge->w) / 2, y + (SHOT_SHOWN_H - cartridge->h) / 2);
	}
	y += SHOT_SHOWN_H + 8;
	y += Draw_Paragraph(&s_ui, FONT_NORMAL, SIDE_X, y, SIDE_W, 3, WHITE, game->name) + 4;
	Draw_Text(&s_ui, FONT_SMALL, SIDE_X, y, SIDE_W, GREY, game->baby ? "V.Smile Baby" : "V.Smile");
	y += Draw_LineHeight(FONT_SMALL) + 1;
	if (game->language)
	{
		Draw_Text(&s_ui, FONT_SMALL, SIDE_X, y, SIDE_W, GREY, Games_Language(game));
		y += Draw_LineHeight(FONT_SMALL) + 1;
	}
	if (strchr(game->file, '/')) /* the folder it is in */
	{
		char folder[540];

		snprintf(folder, sizeof(folder), T("Dossier : %.*s", "Folder: %.*s"), (int)(strrchr(game->file, '/') - game->file),
				 game->file);
		Draw_Text(&s_ui, FONT_SMALL, SIDE_X, y, SIDE_W, GREY, folder);
		y += Draw_LineHeight(FONT_SMALL) + 1;
	}
	if (game->started)
		Draw_Text(&s_ui, FONT_SMALL, SIDE_X, y, SIDE_W, GOLD, T("Partie en cours", "Game in progress"));
	else if (!Games_Bios(game->baby))
		Draw_Text(&s_ui, FONT_SMALL, SIDE_X, y, SIDE_W, RGB(240, 120, 90),
				  game->baby ? T("Pas de BIOS V.Smile Baby", "No V.Smile Baby BIOS") : T("Pas de BIOS V.Smile", "No V.Smile BIOS"));
}

/* Beside the picture of the chosen game. */
static void ShortRow(const Game* game, int y, bool on)
{
	if (on)
		Draw_Box(&s_ui, 10, y, 378, ROW_H - 2, 9, BLUE);
	Draw_Text(&s_ui, FONT_NORMAL, 22, y + 7, 340, on ? WHITE : RGB(205, 210, 220), game->name);
	if (game->started)
		Draw_Box(&s_ui, 372, y + 16, 8, 8, 4, GOLD);
}

/* Across the screen, like the list of the version for PC. */
static void LongRow(const Game* game, int y, bool on)
{
	const Image* icon = &g_icons[game->baby ? CONSOLES_BABY : CONSOLES_VSMILE];
	int right		  = 612 - Draw_TextWidth(FONT_SMALL, Games_Language(game));

	Draw_Box(&s_ui, 10, y, 612, ROW_H - 4, 8, on ? RGB(176, 206, 246) : RGB(52, 84, 130));
	Draw_Box(&s_ui, 12, y + 2, 608, ROW_H - 8, 6, on ? BLUE : RGB(28, 55, 96));
	Draw_Image(&s_ui, icon, 20 + (30 - icon->w) / 2, y + (ROW_H - 4 - icon->h) / 2);
	Draw_Text(&s_ui, FONT_SMALL, right, y + 9, 0, on ? WHITE : RGB(160, 180, 210), Games_Language(game));
	if (game->started)
	{
		right -= 16;
		Draw_Box(&s_ui, right, y + 15, 8, 8, 4, GOLD);
	}
	Draw_Text(&s_ui, FONT_NORMAL, 60, y + 6, right - 12 - 60, WHITE, game->name);
}

static void List(int chosen, int top)
{
	char count[32];

	snprintf(count, sizeof(count), T("%d jeu%s", "%d game%s"), s_rowCount, s_rowCount > 1 ? T("x", "s") : "");
	Background();
	Header(count);
	if (!g_gameCount)
	{
		Draw_Text(&s_ui, FONT_BIG, 40, 150, 0, WHITE, T("Aucun jeu trouvé", "No game found"));
		Draw_Paragraph(&s_ui, FONT_NORMAL, 40, 200, UI_W - 80, 5, GREY,
					   T("Éteins la Miyoo, puis copie tes jeux (.bin) dans App/VDream/roms, sur la carte SD.",
					  "Turn off the Miyoo, then copy your games (.bin) to App/VDream/roms on the SD card."));
		HINTS(HINT("Menu", T("Options", "Options")));
		return;
	}
	Tabs();
	if (!s_rowCount)
		Draw_Text(&s_ui, FONT_NORMAL, 40, 200, 0, GREY, T("Aucun jeu pour cette console.", "No game for this console."));
	for (int i = 0; i < ROWS && top + i < s_rowCount; i++)
		(g_set.preview ? ShortRow : LongRow)(g_games + s_rows[top + i], LIST_Y + i * ROW_H, top + i == chosen);
	if (s_rowCount > ROWS)
	{
		int track = ROWS * ROW_H - 4, h = track * ROWS / s_rowCount, x = g_set.preview ? 393 : 629;

		h = h < 24 ? 24 : h;
		Draw_Box(&s_ui, x, LIST_Y, 4, track, 2, PANEL);
		Draw_Box(&s_ui, x, LIST_Y + (track - h) * top / (s_rowCount - ROWS), 4, h, 2, RGB(96, 104, 122));
	}
	if (g_set.preview && s_rowCount)
		Side(g_games + s_rows[chosen]);
	HINTS(HINT_A(T("Jouer", "Play")), HINT("L / R", T("Console", "Console")),
		  HINT_X(g_set.preview ? T("Liste simple", "Simple list") : T("Avec aperçu", "With preview")),
		  HINT("Menu", T("Options", "Options")));
}

int Menu_List(void)
{
	static int chosen, top;
	static bool found;

	s_overGame = false;
	if (!found)
	{
		int last = Games_IndexOf(g_set.lastGame);

		found = true;
		FindRows();
		for (int i = 0; i < s_rowCount; i++)
			if (s_rows[i] == last)
				chosen = i;
	}
	Input_Forget();
	for (;;)
	{
		int by = 0, console = g_set.consoles;

		if (chosen < top)
			top = chosen;
		if (chosen >= top + ROWS)
			top = chosen - ROWS + 1;
		List(chosen, top);
		Screen_Show(&s_ui);
		if (s_rowCount)
			Play_Prepare(g_games + s_rows[chosen]);
		else
			Play_StopPreparing();
		switch (Input_WaitUi())
		{
			case UI_UP:
				by = -1;
				break;
			case UI_DOWN:
				by = 1;
				break;
			case UI_LEFT:
				by = chosen > ROWS ? -ROWS : -chosen;
				break;
			case UI_RIGHT:
				by = chosen + ROWS < s_rowCount ? ROWS : s_rowCount - 1 - chosen;
				break;
			case UI_L:
				console = Step(console, -1, CONSOLES);
				break;
			case UI_R:
				console = Step(console, 1, CONSOLES);
				break;
			case UI_X:
				g_set.preview = !g_set.preview;
				break;
			case UI_OK:
			case UI_START:
				if (s_rowCount)
					return s_rows[chosen];
				break;
			case UI_MENU:
				Play_StopPreparing();
				switch (Ask(T("Menu", "Menu"), NULL,
							(const char* const[]){T("Réglages", "Settings"), T("Quitter VDream", "Quit VDream")}, 2, 0))
				{
					case 0:
						SettingsScreen();
						break;
					case 1:
						return -1;
				}
				break;
			case UI_NONE:
				return -1;
			default:
				break;
		}
		if (by && s_rowCount)
			chosen = Step(chosen, by, s_rowCount);
		if (console != g_set.consoles) /* the same game stays chosen if it is there */
		{
			int game = s_rowCount ? s_rows[chosen] : 0;

			g_set.consoles = console;
			FindRows();
			chosen = top = 0;
			for (int i = 0; i < s_rowCount; i++)
				if (s_rows[i] == game)
					chosen = i;
		}
	}
}

/* ---- saved games ---- */

/* The picture of a saved game, with its name in the corner. shot: NULL if there is none. */
static void Slot(int x, int y, int w, int h, const char* name, bool used, const uint16_t* shot, bool on)
{
	const char* none = used ? "?" : T("Vide", "Empty");

	if (on)
		Draw_Box(&s_ui, x - 5, y - 5, w + 10, h + 10, 14, BLUE);
	Draw_Box(&s_ui, x, y, w, h, 10, PANEL);
	if (used && shot)
		Draw_Shot(&s_ui, shot, x, y, w, h, 10);
	else
		Draw_Text(&s_ui, FONT_NORMAL, x + (w - Draw_TextWidth(FONT_NORMAL, none)) / 2, y + h / 2 - 13, 0, GREY, none);
	Draw_Box(&s_ui, x + 8, y + 8, Draw_TextWidth(FONT_SMALL, name) + 18, 26, 13, ALPHA(DARK, 210));
	Draw_Text(&s_ui, FONT_SMALL, x + 17, y + 10, 0, WHITE, name);
}

static const char* SlotName(int slot)
{
	static char name[64];

	if (slot == SLOT_AUTO)
		return T("Partie en cours", "Game in progress");
	snprintf(name, sizeof(name), T("Emplacement %d", "Slot %d"), slot);
	return name;
}

static bool AskErase(const char* title, const char* text)
{
	return Ask(title, text, (const char* const[]){T("Effacer", "Erase"), T("Annuler", "Cancel")}, 2, 1) == 0;
}

/* How many saved games of the emulator there are, the paused one included. */
static int SaveCount(const Game* game)
{
	int count = 0;

	for (int i = SLOT_AUTO; i <= SLOT_COUNT; i++)
		count += Games_HasSlot(game, i);
	return count;
}

/* The saved games of one game, to erase them. */
static void SavesScreen(Game* game)
{
	static uint16_t shot[SLOT_COUNT + 1][SHOT_W * SHOT_H];
	bool used[SLOT_COUNT + 1], seen[SLOT_COUNT + 1];
	int chosen = 0;

	for (int i = 0; i <= SLOT_COUNT; i++)
	{
		used[i] = Games_HasSlot(game, i);
		seen[i] = used[i] && Games_LoadShot(game, i, shot[i]);
	}
	while (chosen < SLOT_COUNT && !used[chosen])
		chosen++;
	for (;;)
	{
		int first = chosen, last = chosen;

		Background();
		Header(T("Sauvegardes", "Saves"));
		Draw_Text(&s_ui, FONT_NORMAL, 16, 66, UI_W - 32, WHITE, game->name);
		for (int i = 0; i <= SLOT_COUNT; i++)
			Slot(16 + i % 3 * 207, 104 + i / 3 * 162, 194, 146, SlotName(i), used[i], seen[i] ? shot[i] : NULL, i == chosen);
		if (used[chosen])
			HINTS(HINT_A(T("Effacer", "Erase")), HINT_X(T("Tout effacer", "Erase all")), HINT_B(T("Retour", "Back")));
		else
			HINTS(HINT_X(T("Tout effacer", "Erase all")), HINT_B(T("Retour", "Back")));
		Screen_Show(&s_ui);
		switch (Input_WaitUi())
		{
			case UI_LEFT:
				chosen = Step(chosen, -1, SLOT_COUNT + 1);
				continue;
			case UI_RIGHT:
				chosen = Step(chosen, 1, SLOT_COUNT + 1);
				continue;
			case UI_UP:
			case UI_DOWN:
				chosen = chosen >= 3 ? chosen - 3 : chosen + 3 > SLOT_COUNT ? SLOT_COUNT : chosen + 3;
				continue;
			case UI_OK:
				if (!used[chosen] || !AskErase(T("Effacer cette sauvegarde ?", "Erase this save?"), NULL))
					continue;
				break;
			case UI_X:
				if (!AskErase(T("Effacer toutes les sauvegardes ?", "Erase all the saves?"), game->name))
					continue;
				first = SLOT_AUTO;
				last  = SLOT_COUNT;
				break;
			case UI_NONE:
			case UI_BACK:
			case UI_MENU:
				return;
			default:
				continue;
		}
		for (int i = first; i <= last; i++)
		{
			Games_DropSlot(game, i);
			used[i] = false;
		}
		sync();
		if (!SaveCount(game))
			return;
	}
}

#define DATA_ROWS 7

/* What is kept for each game: the progress the games saved themselves, and the saved games of the emulator. */
static void DataScreen(void)
{
	int* rows = malloc((size_t)(g_gameCount + 1) * sizeof(int));
	int tab = 0, count = 0, chosen = 0, top = 0;
	bool look = true;

	if (!rows)
		return;
	if (s_overGame) /* the game would only put its data back */
	{
		free(rows);
		Menu_Message(T("Sauvegardes", "Saves"), T("Quitte d'abord le jeu.", "Quit the game first."));
		return;
	}
	for (;;)
	{
		const char* const tabs[2] = {T("Jeux V.Smile", "V.Smile games"), T("Émulateur", "Emulator")};
		Game* game;
		int x = 10;

		if (look)
		{
			count = 0;
			for (int i = 0; i < g_gameCount; i++)
				if (tab ? SaveCount(g_games + i) > 0 : !g_games[i].baby && Games_HasSlot(g_games + i, SLOT_OFF))
					rows[count++] = i;
			look = false;
		}
		chosen = chosen >= count ? count - 1 : chosen;
		chosen = chosen < 0 ? 0 : chosen;
		top	   = chosen < top ? chosen : chosen >= top + DATA_ROWS ? chosen - DATA_ROWS + 1 : top;
		game   = count ? g_games + rows[chosen] : NULL;
		Background();
		Header(T("Sauvegardes", "Saves"));
		for (int i = 0; i < 2; i++)
		{
			int w = Draw_TextWidth(FONT_SMALL, tabs[i]) + 32;

			Draw_Box(&s_ui, x, 60, w, 34, 9, i == tab ? BLUE : PANEL);
			Draw_Text(&s_ui, FONT_SMALL, x + 16, 66, 0, i == tab ? WHITE : GREY, tabs[i]);
			x += w + 8;
		}
		if (!count)
			Draw_Text(&s_ui, FONT_NORMAL, 40, 200, 0, GREY,
					  T("Aucune sauvegarde.", "No saves."));
		for (int i = top; i < count && i < top + DATA_ROWS; i++)
		{
			const Game* g	  = g_games + rows[i];
			const Image* icon = &g_icons[g->baby ? CONSOLES_BABY : CONSOLES_VSMILE];
			int y = LIST_Y + (i - top) * ROW_H, right = 612, n = tab ? SaveCount(g) : (Games_SlotSize(g, SLOT_OFF) + 1023) / 1024;
			char text[32];

			snprintf(text, sizeof(text), tab ? "%d" : T("%d Ko", "%d KB"), n);
			Draw_Box(&s_ui, 10, y, 612, ROW_H - 4, 8, i == chosen ? BLUE : PANEL);
			Draw_Image(&s_ui, icon, 20 + (30 - icon->w) / 2, y + (ROW_H - 4 - icon->h) / 2);
			right -= Draw_TextWidth(FONT_SMALL, text);
			Draw_Text(&s_ui, FONT_SMALL, right, y + 9, 0, i == chosen ? WHITE : GREY, text);
			Draw_Text(&s_ui, FONT_NORMAL, 60, y + 6, right - 12 - 60, WHITE, g->name);
		}
		if (count > DATA_ROWS)
		{
			int track = DATA_ROWS * ROW_H - 4, h = track * DATA_ROWS / count;

			h = h < 24 ? 24 : h;
			Draw_Box(&s_ui, 629, LIST_Y, 4, track, 2, PANEL);
			Draw_Box(&s_ui, 629, LIST_Y + (track - h) * top / (count - DATA_ROWS), 4, h, 2, RGB(96, 104, 122));
		}
		Draw_Text(&s_ui, FONT_SMALL, 16, 404, UI_W - 32, GREY,
				  tab ? T("Parties en cours et emplacements 1 à 4.", "Games in progress and slots 1 to 4.")
					  : T("Enregistrées par les jeux eux-mêmes, comme sur la vraie V.Smile.",
							"Made by the games themselves, like on the real V.Smile."));
		if (count)
			HINTS(HINT_A(tab ? T("Ouvrir", "Open") : T("Effacer", "Erase")), HINT("L / R", tabs[!tab]),
				  HINT_B(T("Retour", "Back")));
		else
			HINTS(HINT("L / R", tabs[!tab]), HINT_B(T("Retour", "Back")));
		Screen_Show(&s_ui);
		switch (Input_WaitUi())
		{
			case UI_UP:
				chosen = count ? Step(chosen, -1, count) : 0;
				break;
			case UI_DOWN:
				chosen = count ? Step(chosen, 1, count) : 0;
				break;
			case UI_LEFT:
				chosen -= DATA_ROWS;
				break;
			case UI_RIGHT:
				chosen += DATA_ROWS;
				break;
			case UI_L:
			case UI_R:
				tab	   = !tab;
				chosen = top = 0;
				look		 = true;
				break;
			case UI_OK:
				if (!game)
					break;
				look = true;
				if (tab)
					SavesScreen(game);
				else if (AskErase(T("Effacer la sauvegarde du jeu ?", "Erase the game's own save?"), game->name))
				{
					Games_DropSlot(game, SLOT_OFF);
					sync();
				}
				break;
			case UI_NONE:
			case UI_BACK:
			case UI_MENU:
				free(rows);
				return;
			default:
				break;
		}
	}
}

/* ---- during a game ---- */

/* Returns the slot, 0 for B. */
static int SlotScreen(const Game* game, bool saving)
{
	static uint16_t shot[SLOT_COUNT][SHOT_W * SHOT_H];
	bool used[SLOT_COUNT], seen[SLOT_COUNT];
	static int chosen;

	for (int i = 0; i < SLOT_COUNT; i++)
	{
		used[i] = Games_HasSlot(game, i + 1);
		seen[i] = used[i] && Games_LoadShot(game, i + 1, shot[i]);
	}
	for (;;)
	{
		Background();
		Header(saving ? T("Sauvegarder", "Save") : T("Charger", "Load"));
		for (int i = 0; i < SLOT_COUNT; i++)
			Slot(76 + (i & 1) * 250, 68 + (i >> 1) * 184, 238, 174, SlotName(i + 1), used[i], seen[i] ? shot[i] : NULL,
				 i == chosen);
		HINTS(HINT_A(saving ? T("Sauvegarder", "Save") : T("Charger", "Load")), HINT_B(T("Retour", "Back")));
		Screen_Show(&s_ui);
		switch (Input_WaitUi())
		{
			case UI_LEFT:
			case UI_RIGHT:
				chosen ^= 1;
				break;
			case UI_UP:
			case UI_DOWN:
				chosen ^= 2;
				break;
			case UI_OK:
				if (!saving && !used[chosen])
					break;
				if (saving && used[chosen] &&
					Ask(T("Remplacer cette sauvegarde ?", "Replace this save?"), NULL,
						(const char* const[]){T("Remplacer", "Replace"), T("Annuler", "Cancel")}, 2, 1) != 0)
					break;
				return chosen + 1;
			case UI_NONE:
			case UI_BACK:
			case UI_MENU:
				return 0;
			default:
				break;
		}
	}
}

MenuStart Menu_AskStart(const Game* game)
{
	static int s_last; /* the way of the last time, for a game that is not in progress */
	const char* const names[]	= {T("Reprendre la partie", "Resume the game"), T("Démarrer normalement", "Start normally"),
								   T("Démarrage rapide", "Quick start")};
	const char* const details[] = {T("Exactement où tu t'es arrêté", "Exactly where you left off"),
								   T("Avec les intros", "With the intros"),
								   T("Directement au menu du jeu", "Straight to the game's menu")};
	int first  = game->started ? 0 : 1;
	int answer = AskMore(game->name, NULL, names + first, details + first, 3 - first, game->started ? 0 : s_last, NULL, NULL);

	if (answer < 0)
		return START_BACK;
	if (!game->started)
		s_last = answer;
	return START_RESUME + first + answer;
}

bool Menu_AskNew(const char* title, const char* text)
{
	return Ask(title, text,
			   (const char* const[]){T("Nouvelle partie", "New game"), T("Retour", "Back")}, 2, 1) == 0;
}

static void Darken(const uint32_t* picture)
{
	for (int y = 0; y < UI_H; y++)
		for (int x = 0; x < UI_W; x++)
		{
			uint32_t c = picture[(y >> 1) * GAME_W + (x >> 1)];

			s_behind[y * UI_W + x] = 0xff000000u | (c >> 2 & 0x3f3f3fu);
		}
}

static bool AskLeave(bool baby, MenuChoice* choice)
{
	static int s_last; /* the answer of the last time */
	bool remember = false;
	int answer	  = g_set.leave - LEAVE_PAUSED;

	if (g_set.leave == LEAVE_ASK)
	{
		answer = AskMore(T("Quitter le jeu", "Quit the game"),
						 baby ? NULL /* it keeps nothing once turned off */
							  : T("Ta progression est sauvegardée dans les deux cas.", "Your progress is saved either way."),
						 (const char* const[]){T("Reprendre plus tard", "Resume later"),
											   T("Éteindre la console", "Turn off the console")},
						 (const char* const[]){T("Le jeu reprendra exactement ici", "The game will resume exactly here"),
											   baby ? T("Le jeu repartira du début", "The game will start over")
													: T("Démarrage normal au prochain lancement", "Normal start next time you play")},
						 2, s_last, &remember, T("Se souvenir de ce choix", "Remember this choice"));
		if (answer < 0)
			return false;
		s_last = answer;
		if (remember)
		{
			g_set.leave = LEAVE_PAUSED + answer;
			Settings_Save();
		}
	}
	*choice = answer ? MENU_LEAVE_OFF : MENU_LEAVE;
	return true;
}

MenuChoice Menu_Pause(Game* game, const uint32_t* picture)
{
	enum
	{
		RESUME,
		SAVE,
		LOAD,
		SETTINGS,
		RESTART,
		LEAVE,
		COUNT
	};
	const char* said = "";
	int chosen		 = RESUME;
	MenuChoice choice;

	Darken(picture);
	s_overGame = true;
	Input_Forget();
	for (;;)
	{
		const char* const rows[COUNT] = {T("Reprendre", "Resume"),
										 T("Sauvegarder", "Save"),
										 T("Charger", "Load"),
										 T("Réglages", "Settings"),
										 T("Redémarrer la console", "Restart the console"),
										 T("Quitter le jeu", "Quit the game")};
		int slot;

		Background();
		Header(NULL);
		Draw_Text(&s_ui, FONT_NORMAL, 160, 78, 320, WHITE, game->name);
		for (int i = 0; i < COUNT; i++)
		{
			int y = 114 + i * 48;

			Draw_Box(&s_ui, 160, y, 320, 42, 10, i == chosen ? BLUE : ALPHA(PANEL, 235));
			Draw_Text(&s_ui, FONT_NORMAL, 180, y + 8, 0, WHITE, rows[i]);
		}
		Draw_Text(&s_ui, FONT_SMALL, 160, 408, 320, GOLD, said);
		HINTS(HINT_A(T("Choisir", "Choose")), HINT_B(T("Reprendre", "Resume")));
		Screen_Show(&s_ui);
		said = "";
		switch (Input_WaitUi())
		{
			case UI_UP:
				chosen = Step(chosen, -1, COUNT);
				continue;
			case UI_DOWN:
				chosen = Step(chosen, 1, COUNT);
				continue;
			case UI_BACK:
			case UI_MENU:
			case UI_START:
				return MENU_RESUME;
			case UI_NONE:
				return MENU_LEAVE;
			case UI_OK:
				break;
			default:
				continue;
		}
		switch (chosen)
		{
			case RESUME:
				return MENU_RESUME;
			case SAVE:
				if ((slot = SlotScreen(game, true)))
					said = Games_SaveSlot(game, slot, picture)
							   ? T("Sauvegardé.", "Saved.")
							   : T("Échec : carte SD pleine ?", "Failed: is the SD card full?");
				break;
			case LOAD:
				if (!(slot = SlotScreen(game, false)))
					break;
				switch (Games_LoadSlot(game, slot))
				{
					case LOAD_OK:
						return MENU_RESUME;
					case LOAD_OTHER_BIOS:
						said = T("Sauvegarde d'un autre BIOS.", "Saved with another BIOS.");
						break;
					default:
						said = T("Sauvegarde illisible.", "This save cannot be read.");
				}
				break;
			case SETTINGS:
				SettingsScreen();
				break;
			case RESTART:
				if (Ask(T("Redémarrer la console ?", "Restart the console?"),
						game->baby ? T("Le jeu repartira du début.", "The game will start over.")
								   : T("La sauvegarde du jeu est conservée.", "The game's own save is kept."),
						(const char* const[]){T("Redémarrer", "Restart"), T("Annuler", "Cancel")}, 2, 1) == 0)
					return MENU_RESTART;
				break;
			case LEAVE:
				if (AskLeave(game->baby, &choice))
					return choice;
				break;
		}
	}
}
