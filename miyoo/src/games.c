/* The games in roms, and the saved games in parties. */
#include "app.h"
#include "state.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define ROMS "roms"
#define BIOS "bios"
#define SAVED "parties"

Game* g_games;
int g_gameCount;

/* The first of these found in the brackets of a file's name tells the language. */
static const struct
{
	const char *mark, *french, *english;
} s_languages[] = {{"(France", "Français", "French"},	{"(FR", "Français", "French"},
				   {"(USA", "Anglais (États-Unis)", "English (US)"}, {"(US)", "Anglais (États-Unis)", "English (US)"},
				   {"(U)", "Anglais (États-Unis)", "English (US)"},  {"(Europe", "Anglais", "English"},
				   {"(UK", "Anglais", "English"},		{"(EN", "Anglais", "English"},
				   {"(Germany", "Allemand", "German"},	{"(DE", "Allemand", "German"},
				   {"(GE", "Allemand", "German"},
				   {"(Spain", "Espagnol", "Spanish"},	{"(SP", "Espagnol", "Spanish"},
				   {"(Mexico", "Espagnol", "Spanish"},	{"(Netherlands", "Néerlandais", "Dutch"},
				   {"(NL", "Néerlandais", "Dutch"},		{"(Italy", "Italien", "Italian"},
				   {"(IT", "Italien", "Italian"},		{"(Port", "Portugais", "Portuguese"},
				   {"(Sweden", "Suédois", "Swedish"},	{"(Denmark", "Danois", "Danish"},
				   {"(China", "Chinois", "Chinese"},	{"(CN", "Chinois", "Chinese"}};

static const char* FileName(const char* path)
{
	const char* slash = strrchr(path, '/');

	return slash ? slash + 1 : path;
}

const char* Games_Language(const Game* game)
{
	return game->language ? T(s_languages[game->language - 1].french, s_languages[game->language - 1].english) : "";
}

static void ReadName(Game* game)
{
	char* name = game->name;
	char *end, *article;

	for (int i = 0; i < (int)(sizeof(s_languages) / sizeof(*s_languages)) && !game->language; i++)
		if (strcasestr(game->file, s_languages[i].mark))
			game->language = i + 1;
	snprintf(name, sizeof(game->name), "%s", FileName(game->file));
	if ((end = strrchr(name, '.')))
		*end = 0;
	if ((end = strstr(name, " (")) || (end = strchr(name, '(')))
		if (end > name)
			*end = 0;
	/* "Little Mermaid, The - Ariel" is filed that way but reads "The Little Mermaid - Ariel". */
	if ((article = strchr(name, ',')))
	{
		static const char* const articles[] = {"The", "Il", "Les", "Le", "La", "Die", "Der", "Das", "El", "Los"};

		for (size_t i = 0; i < sizeof(articles) / sizeof(*articles); i++)
		{
			size_t n = strlen(articles[i]);
			char turned[sizeof(game->name)];

			if (strncmp(article, ", ", 2) || strncmp(article + 2, articles[i], n) ||
				(article[2 + n] && article[2 + n] != ' '))
				continue;
			snprintf(turned, sizeof(turned), "%s %.*s%s", articles[i], (int)(article - name), name, article + 2 + n);
			memcpy(name, turned, sizeof(turned));
			break;
		}
	}
}

static int ByName(const void* a, const void* b)
{
	const Game *x = a, *y = b;
	int order = strcasecmp(x->name, y->name);

	return order ? order : strcasecmp(x->file, y->file);
}

static void FindBios(void);

/* The cartridges of the Baby have a header at word 0x4000: 1, then an address below 0x80000. Two of the V.Smile's have one
 * too, with an address above it, and the others have nothing there. */
static bool IsBaby(const char* path)
{
	uint8_t head[6] = {0};
	FILE* f			= fopen(path, "rb");

	if (!f)
		return false;
	if (fseek(f, 0x8000, SEEK_SET) || fread(head, sizeof(head), 1, f) != 1)
		head[0] = 0;
	fclose(f);
	return head[0] == 1 && !head[1] && head[4] < 8 && !head[5];
}

/* The games of `folder`, "" or a path from roms that ends with "/", and of the folders in it. */
static void FindIn(const char* folder, int depth)
{
	static int room;
	char path[512];
	struct dirent64* e;
	DIR* d;

	snprintf(path, sizeof(path), ROMS "/%s", folder);
	d = opendir(path);
	while (d && (e = readdir64(d)))
	{
		const char* dot = strrchr(e->d_name, '.');
		char file[512 - sizeof(ROMS)];
		struct stat64 st;
		Game* game;

		if (e->d_name[0] == '.' ||
			snprintf(file, sizeof(file) - 1, "%s%s", folder, e->d_name) >= (int)sizeof(file) - 1)
			continue;
		snprintf(path, sizeof(path), ROMS "/%s", file);
		if (stat64(path, &st))
			continue;
		if (S_ISDIR(st.st_mode))
		{
			if (depth < 8)
				FindIn(strcat(file, "/"), depth + 1);
			continue;
		}
		if (!S_ISREG(st.st_mode) || !dot || strcasecmp(dot, ".bin"))
			continue;
		if (g_gameCount == room)
		{
			Game* more = realloc(g_games, (size_t)(room + 64) * sizeof(Game));

			if (!more)
				break;
			g_games = more;
			room += 64;
		}
		game  = g_games + g_gameCount;
		*game = (Game){.file = strdup(file), .baby = IsBaby(path)};
		if (!game->file)
			break;
		ReadName(game);
		g_gameCount++;
	}
	if (d)
		closedir(d);
}

/* Saved games go by the name of the file alone, so that they follow it to another folder. When several folders have a file
 * of that name, the folders are part of the name. */
static void NameSaved(Game* game)
{
	const char* name = FileName(game->file);
	bool alone		 = true;

	for (int i = 0; i < g_gameCount && alone; i++)
		alone = g_games + i == game || strcasecmp(FileName(g_games[i].file), name);
	game->saved = strdup(alone ? name : game->file);
	if (!game->saved)
		abort();
	*strrchr(game->saved, '.') = 0;
	for (char* c = game->saved; *c; c++)
		if (*c == '/')
			*c = '_';
}

/* Before the games' own progress had its place, it was only in the paused game: copies it from there, once. */
static void SplitProgress(void)
{
	for (int i = 0; i < g_gameCount; i++)
	{
		const Game* game = g_games + i;
		char from[512], to[512], part[520], block[4096];
		FILE *in, *out;
		size_t n;
		bool ok;

		if (game->baby || !game->started || Games_HasSlot(game, SLOT_OFF))
			continue;
		Games_SlotPath(game, SLOT_AUTO, "state", from, sizeof(from));
		Games_SlotPath(game, SLOT_OFF, "state", to, sizeof(to));
		snprintf(part, sizeof(part), "%s.tmp", to);
		in	= fopen(from, "rb");
		out = fopen(part, "wb");
		ok	= in && out;
		while (ok && (n = fread(block, 1, sizeof(block), in)))
			ok = fwrite(block, 1, n, out) == n;
		ok = ok && !ferror(in);
		if (in)
			fclose(in);
		if (out && fclose(out))
			ok = false;
		if (!ok || rename(part, to))
		{
			remove(part);
			return; /* tried again next time */
		}
	}
	sync();
	g_set.ownProgress = true;
	Settings_Save();
}

void Games_Find(void)
{
	mkdir(SAVED, 0755);
	FindBios();
	FindIn("", 0);
	if (g_gameCount)
		qsort(g_games, (size_t)g_gameCount, sizeof(*g_games), ByName);
	for (int i = 0; i < g_gameCount; i++)
	{
		NameSaved(g_games + i);
		g_games[i].started = Games_HasSlot(g_games + i, SLOT_AUTO);
	}
	if (!g_set.ownProgress)
		SplitProgress();
	fprintf(stderr, "games: %d\n", g_gameCount);
}

int Games_IndexOf(const char* file)
{
	for (int i = 0; i < g_gameCount; i++)
		if (!strcmp(g_games[i].file, file))
			return i;
	return 0;
}

void Games_SlotPath(const Game* game, int slot, const char* extension, char* out, size_t size)
{
	snprintf(out, size, SAVED "/%s-%d.%s", game->saved, slot, extension);
}

bool Games_HasSlot(const Game* game, int slot)
{
	char path[512];

	Games_SlotPath(game, slot, "state", path, sizeof(path));
	return access(path, R_OK) == 0;
}

bool Games_LoadShot(const Game* game, int slot, uint16_t* shot)
{
	char path[512];
	FILE* f;
	bool ok;

	Games_SlotPath(game, slot, "shot", path, sizeof(path));
	if (!(f = fopen(path, "rb")))
		return false;
	ok = fread(shot, 2, SHOT_W * SHOT_H, f) == SHOT_W * SHOT_H;
	fclose(f);
	return ok;
}

/* Three quarters of the game's picture: each pixel is the average of four neighbours. */
static bool SaveShot(const char* path, const uint32_t* picture)
{
	static uint16_t shot[SHOT_W * SHOT_H];
	FILE* f;
	bool ok;

	for (int y = 0; y < SHOT_H; y++)
		for (int x = 0; x < SHOT_W; x++)
		{
			const uint32_t* p = picture + y * 4 / 3 * GAME_W + x * 4 / 3;
			uint32_t r = 0, g = 0, b = 0;

			for (int i = 0; i < 4; i++)
			{
				uint32_t c = p[(i & 1) + (i >> 1) * GAME_W];

				r += c & 255;
				g += c >> 8 & 255;
				b += c >> 16 & 255;
			}
			shot[y * SHOT_W + x] = (uint16_t)(r >> 5 << 11 | g >> 4 << 5 | b >> 5);
		}
	if (!(f = fopen(path, "wb")))
		return false;
	ok = fwrite(shot, sizeof(shot), 1, f) == 1;
	return !fclose(f) && ok;
}

bool Games_SaveSlot(Game* game, int slot, const uint32_t* picture)
{
	char path[512], part[520];
	StateResult result;

	Games_SlotPath(game, slot, "state", path, sizeof(path));
	snprintf(part, sizeof(part), "%s.tmp", path);
	result = Core_SaveState(part);
	if (result != STATE_OK || rename(part, path))
	{
		fprintf(stderr, "saved games: %s: %s\n", path, State_ResultText(result));
		remove(part);
		return false;
	}
	Games_SlotPath(game, slot, "shot", path, sizeof(path));
	if (picture)
		SaveShot(path, picture);
	sync();
	if (slot == SLOT_AUTO)
		game->started = true;
	return true;
}

LoadResult Games_LoadSlot(const Game* game, int slot)
{
	char path[512];
	StateResult result;

	Games_SlotPath(game, slot, "state", path, sizeof(path));
	result = Core_LoadState(path);
	if (result != STATE_OK)
		fprintf(stderr, "saved games: %s: %s\n", path, State_ResultText(result));
	return result == STATE_OK ? LOAD_OK : result == STATE_ERR_BIOS_MISMATCH ? LOAD_OTHER_BIOS : LOAD_FAILED;
}

void Games_DropSlot(Game* game, int slot)
{
	char path[512];

	Games_SlotPath(game, slot, "state", path, sizeof(path));
	remove(path);
	Games_SlotPath(game, slot, "shot", path, sizeof(path));
	remove(path);
	if (slot == SLOT_AUTO)
		game->started = false;
}

int Games_SlotSize(const Game* game, int slot)
{
	char path[512];
	struct stat64 st;

	Games_SlotPath(game, slot, "state", path, sizeof(path));
	return stat64(path, &st) ? 0 : (int)st.st_size;
}

#define BIOS_MAX 16
static char* s_bios[2][BIOS_MAX];
static int s_biosCount[2];

static int ByFile(const void* a, const void* b)
{
	return strcasecmp(*(char* const*)a, *(char* const*)b);
}

static void FindBios(void)
{
	static const char* const usual[2] = {"vsmile.bin", "vsmilebaby.bin"};
	static const off64_t sizes[2]	  = {2 << 20, 8 << 20};
	DIR* d							  = opendir(BIOS);
	struct dirent64* e;

	while (d && (e = readdir64(d)))
	{
		char path[512];
		struct stat64 st;

		snprintf(path, sizeof(path), BIOS "/%s", e->d_name);
		if (e->d_name[0] == '.' || stat64(path, &st) || !S_ISREG(st.st_mode))
			continue;
		for (int k = 0; k < 2; k++)
			if ((st.st_size == sizes[k] || !strcasecmp(e->d_name, usual[k])) && s_biosCount[k] < BIOS_MAX &&
				(s_bios[k][s_biosCount[k]] = strdup(e->d_name)))
				s_biosCount[k]++;
	}
	if (d)
		closedir(d);
	for (int k = 0; k < 2; k++)
	{
		qsort(s_bios[k], (size_t)s_biosCount[k], sizeof(char*), ByFile);
		for (int i = 1; i < s_biosCount[k]; i++) /* the usual name comes first */
			if (!strcasecmp(s_bios[k][i], usual[k]))
			{
				char* first = s_bios[k][i];

				memmove(s_bios[k] + 1, s_bios[k], (size_t)i * sizeof(char*));
				s_bios[k][0] = first;
			}
	}
}

/* The place in s_bios of the one to use, s_biosCount for none. */
static int BiosIndex(bool baby)
{
	if (!strcmp(g_set.bios[baby], NO_BIOS))
		return s_biosCount[baby];
	for (int i = 0; i < s_biosCount[baby]; i++)
		if (!strcmp(s_bios[baby][i], g_set.bios[baby]))
			return i;
	return 0;
}

const char* Games_Bios(bool baby)
{
	static char path[2][512];
	int i = BiosIndex(baby);

	if (i == s_biosCount[baby])
		return NULL;
	snprintf(path[baby], sizeof(path[baby]), BIOS "/%s", s_bios[baby][i]);
	return path[baby];
}

void Games_NextBios(bool baby, int by)
{
	int count = s_biosCount[baby] + 1, i = (BiosIndex(baby) + by + count) % count;

	if (count > 1)
		snprintf(g_set.bios[baby], sizeof(g_set.bios[baby]), "%s", i == count - 1 ? NO_BIOS : s_bios[baby][i]);
}
