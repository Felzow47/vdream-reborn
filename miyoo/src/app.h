/* VDream for the Miyoo Mini: what the parts of the app share. */
#ifndef APP_H
#define APP_H

#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GAME_W 320
#define GAME_H 240
#define UI_W 640
#define UI_H 480

/* ---- main.c ---- */
extern volatile sig_atomic_t g_leave; /* the system wants the app gone */
double Now(void);
double CpuNow(void); /* of the calling thread */
void RunOn(int core);

/* ---- settings.c ---- */
enum
{
	SOUND_TRUE,	  /* keeps the pitch when the game slows down */
	SOUND_SIMPLE, /* gets lower with it */
	SOUND_SOFT,	  /* TRUE with less treble */
	SOUND_COUNT
};

#define VOLUME_COUNT 4 /* from the V.Smile's own level, a very low one, to VOLUME_COUNT - 1 */

enum
{
	KEY_FUNCTIONS = 12, /* the V.Smile pad: INPUT_UP to INPUT_ABC; the Baby has one less, from INPUT_BABY_YELLOW */
	REGION_COUNT  = 9
};

#define NO_BIOS "-"

enum /* leaving a game always saves it */
{
	LEAVE_ASK,
	LEAVE_PAUSED, /* the list shows it, and it can be resumed where it was */
	LEAVE_OFF,	  /* the console starts again next time, with what the game kept */
	LEAVE_COUNT
};
enum /* the games the list shows */
{
	CONSOLES_ALL,
	CONSOLES_VSMILE,
	CONSOLES_BABY,
	CONSOLES
};

typedef struct Settings
{
	int sound, volume, region, consoles, leave;
	bool english, intro, counter, preview; /* preview: a picture of the chosen game beside the list */
	bool okOnA;		  /* the usual keys have OK on A and red on START */
	bool ownProgress; /* the games' own progress has its place in parties: SLOT_OFF */
	uint16_t keys[2][KEY_FUNCTIONS]; /* for the V.Smile and the Baby */
	char lastGame[512];
	char bios[2][256]; /* for the V.Smile and the Baby: a file of the bios folder, "" the first one, NO_BIOS none */
} Settings;

extern Settings g_set;
#define T(french, english_) (g_set.english ? (english_) : (french))

void Settings_Load(void);
void Settings_Save(void);
void Settings_Apply(void); /* to the core; the region and the intro count from the next start of a game */
void Settings_UsualKeys(bool baby);

/* ---- draw.c ---- */
typedef struct Canvas
{
	int w, h;
	uint32_t* px; /* red in the low byte, like the core's pictures */
} Canvas;

#define RGB(r, g, b) (0xff000000u | (uint32_t)(b) << 16 | (uint32_t)(g) << 8 | (uint32_t)(r))
#define ALPHA(color, a) (((color) & 0xffffffu) | (uint32_t)(a) << 24)

typedef enum Font
{
	FONT_SMALL,
	FONT_NORMAL,
	FONT_BIG,
	FONT_COUNT
} Font;

typedef struct Image
{
	int w, h;
	uint32_t* px;
} Image;

/* A reduced picture of the game, kept beside each saved game. */
#define SHOT_W 240
#define SHOT_H 180

bool Draw_Load(void);
extern Image g_logo, g_cartridges[2], g_icons[CONSOLES], g_bigLogo, g_fodsoft, g_pads[2];
void Draw_Gradient(Canvas* c, uint32_t top, uint32_t bottom);
void Draw_Box(Canvas* c, int x, int y, int w, int h, int radius, uint32_t color);
void Draw_Image(Canvas* c, const Image* image, int x, int y);
void Draw_Shot(Canvas* c, const uint16_t* shot, int x, int y, int w, int h, int radius);
/* A line with round ends, r0 thick on one side and r1 on the other: 0 makes a point. */
void Draw_Line(Canvas* c, float x0, float y0, float x1, float y1, float r0, float r1, uint32_t color);
/* Text stops with "..." at `width` (0: no limit); returns where it ends. y is the top of the line. */
int Draw_Text(Canvas* c, Font font, int x, int y, int width, uint32_t color, const char* text);
int Draw_TextWidth(Font font, const char* text);
int Draw_LineHeight(Font font);
/* Breaks the text between words; returns the height used. */
int Draw_Paragraph(Canvas* c, Font font, int x, int y, int width, int maxLines, uint32_t color, const char* text);
int Draw_Centered(Canvas* c, Font font, int x, int y, int width, int maxLines, uint32_t color, const char* text);

/* ---- screen.c ---- */
bool Screen_Open(void);
void Screen_Close(void);
void Screen_Show(const Canvas* c);
/* The game's picture, as large as whole pixels allow, with an opaque label in the top left corner if any. */
void Screen_ShowGame(const uint32_t* picture, const Canvas* label);

/* ---- sound.c ---- */
typedef struct SoundStats
{
	int stretch, holes, joins, lowMs;
} SoundStats;

void Sound_Start(void);
void Sound_Stop(void);
void Sound_Play(bool on); /* off: silence, and what is waiting is dropped */
void Sound_Feed(void);	  /* takes what the core has made; the thread that runs the core calls it */
SoundStats Sound_TakeStats(void);

/* ---- input.c ---- */
typedef enum UiKey
{
	UI_NONE,
	UI_UP,
	UI_DOWN,
	UI_LEFT,
	UI_RIGHT,
	UI_OK,
	UI_BACK,
	UI_START,
	UI_X,
	UI_L,
	UI_R,
	UI_MENU
} UiKey;

void Input_Open(void);
void Input_Forget(void);   /* what is held now does nothing until it is pressed again */
UiKey Input_WaitUi(void);  /* UI_NONE only when the app has to leave */
int Input_WaitCode(void);  /* any button but MENU; 0 when that one is pressed instead */
/* Once a frame: what the game's pad holds. *menu tells that MENU was pressed. */
uint32_t Input_Pad(bool baby, bool* menu);
const char* Input_CodeName(int code);

/* ---- games.c ---- */
typedef struct Game
{
	char* file; /* from the roms folder, sub-folders included */
	char* saved; /* the name of its saved games */
	char name[160];
	int language; /* that of the game, 0 if its file does not tell */
	bool baby;	  /* for the V.Smile Baby */
	bool started; /* there is a game to resume */
} Game;

#define SLOT_AUTO 0 /* the paused game; 1 to SLOT_COUNT are the person's */
#define SLOT_COUNT 4
#define SLOT_OFF 5 /* a V.Smile game's own progress: the console's memory when the game was last left, paused or not */
#define SLOT_MENU 6 /* the game's menu, ready for a quick start */
#define SLOT_NONE -1

extern Game* g_games;
extern int g_gameCount;
void Games_Find(void);
int Games_IndexOf(const char* file);
const char* Games_Language(const Game* game); /* "" if unknown */
void Games_SlotPath(const Game* game, int slot, const char* extension, char* out, size_t size);
bool Games_HasSlot(const Game* game, int slot);
bool Games_LoadShot(const Game* game, int slot, uint16_t* shot);
bool Games_SaveSlot(Game* game, int slot, const uint32_t* picture); /* picture: NULL for none */
typedef enum LoadResult
{
	LOAD_OK,
	LOAD_OTHER_BIOS, /* saved with another one than what runs now */
	LOAD_FAILED
} LoadResult;
LoadResult Games_LoadSlot(const Game* game, int slot);
void Games_DropSlot(Game* game, int slot);
int Games_SlotSize(const Game* game, int slot); /* in bytes, 0 if there is none */
/* The consoles' own programs, recognized by their size. The one the settings ask for: a path, or NULL. */
const char* Games_Bios(bool baby);
void Games_NextBios(bool baby, int by); /* chooses the next one in the folder; none comes after the last */

/* ---- play.c ---- */
bool Play_Init(void);
/* The list tells which game is chosen, and it gets ready in the background, on its menu. It must be stopped before the
 * settings or the saved games change. */
void Play_Prepare(Game* game);
void Play_StopPreparing(void);
bool Play_IsPrepared(const Game* game);
/* Runs a game until the person leaves it: from a saved one or not (SLOT_NONE), where it was or by turning the console off
 * and on, and then from the start or from the game's menu (quick). Returns what went wrong, NULL if nothing did. */
const char* Play_Game(Game* game, int from, bool restart, bool quick);

/* ---- menu.c ---- */
typedef enum MenuChoice
{
	MENU_RESUME,
	MENU_RESTART,
	MENU_LEAVE,
	MENU_LEAVE_OFF,
} MenuChoice;

int Menu_List(void);								 /* the game to play, -1 to leave the app */
typedef enum MenuStart
{
	START_BACK, /* to the list */
	START_RESUME,
	START_NORMAL,
	START_QUICK /* from the game's menu, without what comes before it */
} MenuStart;
MenuStart Menu_AskStart(const Game* game);
bool Menu_AskNew(const char* title, const char* text); /* the saved game cannot be used: start a new one? */
MenuChoice Menu_Pause(Game* game, const uint32_t* picture); /* over the picture of a stopped game */
void Menu_Message(const char* title, const char* text);
void Menu_Wait(const char* text);

#endif
