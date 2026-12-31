/* Drawing on a picture in memory: boxes with round corners, text, images. */
#include "app.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Glyph
{
	uint16_t code;
	uint8_t w, h;
	int8_t x, y;
	uint8_t advance, zero;
	uint32_t at; /* in the half bytes of coverage */
} Glyph;

static struct
{
	int height, count;
	const Glyph* glyph;
	const uint8_t* bits;
} s_font[FONT_COUNT];

Image g_logo, g_cartridges[2], g_icons[CONSOLES], g_bigLogo, g_fodsoft, g_pads[2];

static uint8_t* ReadFile(const char* path)
{
	FILE* f = fopen(path, "rb");
	uint8_t* data;
	long size;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	data = malloc((size_t)size + 4);
	if (!data || fread(data, 1, (size_t)size, f) != (size_t)size)
	{
		free(data);
		data = NULL;
	}
	fclose(f);
	return data;
}

/* The files come from tools/make_assets.py. */
bool Draw_Load(void)
{
	const uint8_t* data = ReadFile("interface.bin");
	Image* images[]		= {&g_logo,		&g_cartridges[0], &g_cartridges[1], &g_icons[0], &g_icons[1],
						   &g_icons[2], &g_bigLogo,		  &g_fodsoft,		&g_pads[0],	 &g_pads[1]};

	if (!data)
		return false;
	for (int i = 0; i < FONT_COUNT; i++)
	{
		const uint32_t* head = (const uint32_t*)data; /* size of the block, line height, glyphs */

		s_font[i].height = (int)head[1];
		s_font[i].count	 = (int)head[2];
		s_font[i].glyph	 = (const Glyph*)(head + 3);
		s_font[i].bits	 = (const uint8_t*)(s_font[i].glyph + head[2]);
		data += head[0];
	}
	for (size_t i = 0; i < sizeof(images) / sizeof(*images); i++)
	{
		const uint32_t* head = (const uint32_t*)data;

		*images[i] = (Image){(int)head[1], (int)head[2], (uint32_t*)(head + 3)};
		data += head[0];
	}
	return true;
}

/* `color` over `under`, both opaque pictures' pixels; a from 0 to 256. */
static inline uint32_t Blend(uint32_t under, uint32_t color, uint32_t a)
{
	uint32_t rb = (under & 0xff00ffu) * (256 - a) + (color & 0xff00ffu) * a;
	uint32_t g	= (under & 0x00ff00u) * (256 - a) + (color & 0x00ff00u) * a;

	return 0xff000000u | (rb >> 8 & 0xff00ffu) | (g >> 8 & 0x00ff00u);
}

static inline uint32_t Alpha(uint32_t color)
{
	return (color >> 24) + (color >> 31);
}

void Draw_Gradient(Canvas* c, uint32_t top, uint32_t bottom)
{
	for (int y = 0; y < c->h; y++)
	{
		uint32_t color = Blend(top, bottom, (uint32_t)(y * 256 / c->h));

		for (int x = 0; x < c->w; x++)
			c->px[y * c->w + x] = color;
	}
}

/* How much of a pixel is inside a w x h box with round corners, 0 to 256. */
static uint32_t Corner(int x, int y, int w, int h, int radius)
{
	int dx = x < radius ? radius - x : x >= w - radius ? x - (w - radius) + 1 : 0;
	int dy = y < radius ? radius - y : y >= h - radius ? y - (h - radius) + 1 : 0;
	int inside = 0;

	if (!dx || !dy)
		return 256;
	for (int i = 0; i < 16; i++)
	{
		int sx = dx * 8 - 1 - (i & 3) * 2, sy = dy * 8 - 1 - (i >> 2) * 2;

		inside += sx * sx + sy * sy <= radius * radius * 64;
	}
	return (uint32_t)inside * 16;
}

void Draw_Box(Canvas* c, int x, int y, int w, int h, int radius, uint32_t color)
{
	uint32_t a = Alpha(color);

	for (int j = y < 0 ? -y : 0; j < h && y + j < c->h; j++)
		for (int i = x < 0 ? -x : 0; i < w && x + i < c->w; i++)
		{
			uint32_t* p = c->px + (y + j) * c->w + x + i;

			*p = Blend(*p, color, a * Corner(i, j, w, h, radius) >> 8);
		}
}

void Draw_Line(Canvas* c, float x0, float y0, float x1, float y1, float r0, float r1, uint32_t color)
{
	float dx = x1 - x0, dy = y1 - y0, length = dx * dx + dy * dy, most = fmaxf(r0, r1) + 1;
	int left = (int)fmaxf(fminf(x0, x1) - most, 0), right = (int)fminf(fmaxf(x0, x1) + most, (float)(c->w - 1));
	int top = (int)fmaxf(fminf(y0, y1) - most, 0), bottom = (int)fminf(fmaxf(y0, y1) + most, (float)(c->h - 1));

	for (int y = top; y <= bottom; y++)
		for (int x = left; x <= right; x++)
		{
			float px = (float)x - x0, py = (float)y - y0;
			float at	= length > 0 ? fminf(fmaxf((px * dx + py * dy) / length, 0), 1) : 0;
			float cover = r0 + (r1 - r0) * at + 0.5f - hypotf(px - at * dx, py - at * dy);
			uint32_t* p = c->px + y * c->w + x;

			if (cover > 0)
				*p = Blend(*p, color, (uint32_t)((float)Alpha(color) * fminf(cover, 1)));
		}
}

void Draw_Image(Canvas* c, const Image* image, int x, int y)
{
	for (int j = 0; j < image->h; j++)
		for (int i = 0; i < image->w; i++)
			if (x + i >= 0 && x + i < c->w && y + j >= 0 && y + j < c->h)
			{
				uint32_t* p	   = c->px + (y + j) * c->w + x + i;
				uint32_t color = image->px[j * image->w + i];

				*p = Blend(*p, color, Alpha(color));
			}
}

static inline uint32_t Wide(uint16_t c)
{
	return RGB((c >> 11) * 255 / 31, (c >> 5 & 63) * 255 / 63, (c & 31) * 255 / 31);
}

void Draw_Shot(Canvas* c, const uint16_t* shot, int x, int y, int w, int h, int radius)
{
	for (int j = 0; j < h; j++)
	{
		int v = h > 1 ? j * (SHOT_H - 1) * 256 / (h - 1) : 0, v0 = v >> 8, v1 = v0 + (v0 < SHOT_H - 1);

		for (int i = 0; i < w; i++)
		{
			int u = i * (SHOT_W - 1) * 256 / (w - 1), u0 = u >> 8, u1 = u0 + (u0 < SHOT_W - 1);
			const uint16_t *a = shot + v0 * SHOT_W, *b = shot + v1 * SHOT_W;
			uint32_t up	  = Blend(Wide(a[u0]), Wide(a[u1]), (uint32_t)u & 255);
			uint32_t down = Blend(Wide(b[u0]), Wide(b[u1]), (uint32_t)u & 255);
			uint32_t* p	  = c->px + (y + j) * c->w + x + i;

			*p = Blend(*p, Blend(up, down, (uint32_t)v & 255), Corner(i, j, w, h, radius));
		}
	}
}

/* The next character; a byte that is not UTF-8 is taken for Latin-1. */
static uint32_t Next(const char** text)
{
	const uint8_t* s = (const uint8_t*)*text;
	uint32_t code	 = s[0];
	int more		 = code >= 0xe0 && code < 0xf0 ? 2 : code >= 0xc2 && code < 0xe0 ? 1 : 0;

	for (int i = 1; i <= more; i++)
		if ((s[i] & 0xc0) != 0x80)
			more = 0;
	if (more)
		code &= more == 1 ? 0x1f : 0x0f;
	for (int i = 1; i <= more; i++)
		code = code << 6 | (s[i] & 0x3f);
	*text += more + 1;
	return code;
}

static const Glyph* Find(Font font, uint32_t code)
{
	int low = 0, high = s_font[font].count - 1;

	while (low <= high)
	{
		int mid		   = (low + high) / 2;
		const Glyph* g = s_font[font].glyph + mid;

		if (g->code == code)
			return g;
		if (g->code < code)
			low = mid + 1;
		else
			high = mid - 1;
	}
	return code == '?' ? s_font[font].glyph : Find(font, '?');
}

int Draw_LineHeight(Font font)
{
	return s_font[font].height;
}

static int Width(Font font, const char* text, const char* end)
{
	int w = 0;

	while (*text && text < end)
		w += Find(font, Next(&text))->advance;
	return w;
}

int Draw_TextWidth(Font font, const char* text)
{
	return Width(font, text, text + strlen(text));
}

static int DrawGlyph(Canvas* c, Font font, int x, int y, uint32_t color, uint32_t code)
{
	const Glyph* g = Find(font, code);
	uint32_t a	   = Alpha(color);

	for (int j = 0; j < g->h; j++)
		for (int i = 0; i < g->w; i++)
		{
			uint32_t at	   = g->at + (uint32_t)(j * g->w + i);
			uint32_t cover = s_font[font].bits[at >> 1] >> (at & 1 ? 4 : 0) & 15;
			int px = x + g->x + i, py = y + g->y + j;

			if (cover && px >= 0 && px < c->w && py >= 0 && py < c->h)
			{
				uint32_t* p = c->px + py * c->w + px;

				*p = Blend(*p, color, cover * a * 17 / 255);
			}
		}
	return x + g->advance;
}

static int DrawRun(Canvas* c, Font font, int x, int y, uint32_t color, const char* text, const char* end)
{
	while (*text && text < end)
		x = DrawGlyph(c, font, x, y, color, Next(&text));
	return x;
}

int Draw_Text(Canvas* c, Font font, int x, int y, int width, uint32_t color, const char* text)
{
	const char* end = text + strlen(text);

	if (width && Draw_TextWidth(font, text) > width)
	{
		int room = width - Draw_TextWidth(font, "...");
		const char *next = text, *cut = text;

		while (*next && Width(font, text, next) <= room)
		{
			cut = next;
			Next(&next);
		}
		while (cut > text && cut[-1] == ' ')
			cut--;
		x = DrawRun(c, font, x, y, color, text, cut);
		return DrawRun(c, font, x, y, color, "...", end);
	}
	return DrawRun(c, font, x, y, color, text, end);
}

static int Paragraph(Canvas* c, Font font, int x, int y, int width, int maxLines, uint32_t color, const char* text,
					 bool centered)
{
	int top = y;

	for (int line = 0; *text && line < maxLines; line++)
	{
		const char *end = text, *word = text;

		if (line == maxLines - 1 && !strchr(text, '\n') && Draw_TextWidth(font, text) > width)
		{
			Draw_Text(c, font, x, y, width, color, text);
			return y + s_font[font].height - top;
		}
		for (;;)
		{
			while (*word && *word != ' ' && *word != '\n')
				word++;
			if (Width(font, text, word) > width && end > text)
				break;
			end = word;
			if (*word != ' ')
				break;
			word++;
		}
		if (Width(font, text, end) > width) /* a single word too long for the line */
			return Draw_Text(c, font, x, y, width, color, text), y + s_font[font].height - top;
		DrawRun(c, font, centered ? x + (width - Width(font, text, end)) / 2 : x, y, color, text, end);
		y += s_font[font].height;
		text = *end ? end + 1 : end;
	}
	return y - top;
}

int Draw_Paragraph(Canvas* c, Font font, int x, int y, int width, int maxLines, uint32_t color, const char* text)
{
	return Paragraph(c, font, x, y, width, maxLines, color, text, false);
}

int Draw_Centered(Canvas* c, Font font, int x, int y, int width, int maxLines, uint32_t color, const char* text)
{
	return Paragraph(c, font, x, y, width, maxLines, color, text, true);
}
