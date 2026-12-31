// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "ppu.h"
#include "video.h"
#include "sound.h"

static PPU_t this;

#define Bus_Load Bus_LoadFast

/* What one line needs to be drawn. It is noted while the console runs, and drawn right away or later,
 * possibly by another thread: PPU_DrawLine looks at nothing else but the tiles' own pixels. */
#define LAYER_TILES 44

typedef struct
{
	bool on;
	TileAttr_t attr;
	TileCtrl_t ctrl;
	uint16_t xOffset, hOffset, segment;
	uint8_t y;
	uint32_t bitmap;
	uint16_t tile[LAYER_TILES];
	uint8_t tileAttr[LAYER_TILES];
} PpuLayerJob;

typedef struct
{
	const uint16_t* map[4];
	PpuLayerJob layer[2];
	uint16_t spriteSegment;
	uint8_t colors, sprites; /* which of the frame's palettes and sprite lists; */
	bool spritesOn;
	uint8_t opacity; /* of what is drawn see-through, in quarters */
} PpuLineJob;

struct PpuFrame
{
	PpuLineJob line[240];
	uint32_t colorSets, spriteSets;
	uint32_t colors[240][0x100];
	Sprite_t sprites[240][0x100];
};

static PpuFrame s_direct;	/* noted and drawn line by line */
static PpuFrame* s_capture; /* where the frame is noted for later, if asked */

/* The palette as screen colours, 0 for a transparent entry (screen colours always have alpha set). */
static uint32_t s_colors[0x100];
static bool s_colorsChanged, s_spritesChanged;

/* For the drawing side: which sprites touch each line, in drawing order. */
static uint8_t s_lineSprites[240][0x100];
static uint16_t s_lineCount[240];
static const Sprite_t* s_sorted;
static int s_camX, s_camY;

static void PPU_SetColor(uint32_t i, uint16_t color)
{
	s_colorsChanged = true;
	s_colors[i]		= color & 0x8000 ? 0 : RGB5A1_TO_RGBA8(color & 0x7fff);
}

static void PPU_Refresh(void)
{
	for (uint32_t i = 0; i < 0x100; i++)
		PPU_SetColor(i, this.palette[i]);
	s_spritesChanged = true;
}

static void PPU_SortSprites(const Sprite_t* sprites)
{
	memset(s_lineCount, 0, sizeof(s_lineCount));
	for (int32_t i = 0; i < 256; i++)
	{
		int32_t height, top, bottom;

		if (sprites[i].tileID == 0)
			continue;
		height = 8 << sprites[i].attr.height;
		top	   = (int16_t)(120 - sprites[i].yPos - (height / 2) + 8 - s_camY);
		bottom = top + height < 240 ? top + height : 240;
		for (int32_t y = top > 0 ? top : 0; y < bottom; y++)
			s_lineSprites[y][s_lineCount[y]++] = (uint8_t)i;
	}
}

bool PPU_Init()
{
	memset(&this, 0, sizeof(PPU_t));
	this.layerEnabled[0] = true;
	this.layerEnabled[1] = true;
	this.layerEnabled[2] = true;
	PPU_Refresh();
	return (true);
}

void PPU_Cleanup()
{
}

bool PPU_Reset()
{
	this.irqCtrl = 0;
	this.irqStat = 0;
	return (true);
}

void PPU_SaveState(SaveStateWriter write)
{
	write(&this, sizeof(PPU_t));
}

bool PPU_LoadState(SaveStateReader read)
{
	uint32_t* scanlineBuffer = this.scanlineBuffer;
	if (!read(&this, sizeof(PPU_t)))
		return (false);
	this.scanlineBuffer = scanlineBuffer;
	PPU_Refresh();
	return (true);
}

void PPU_UpdateScreen()
{
}

static void PPU_NoteLine(PpuFrame* frame, uint32_t line);
static void PPU_DrawLine(const PpuFrame* frame, uint32_t line, uint32_t* out);

bool PPU_RenderLine()
{
	if (this.currLine < 240)
	{
		uint32_t* out;

		if (s_capture)
			PPU_NoteLine(s_capture, this.currLine);
		else if (Video_ShouldRender() && (out = Video_GetLine(this.currLine)) != NULL)
		{
			PPU_NoteLine(&s_direct, this.currLine);
			PPU_DrawLine(&s_direct, this.currLine, out);
		}
	}
	if (this.currLine == this.vCompare)
		PPU_SetIRQFlags(0x0002);
	if (this.currLine == 240)
		PPU_SetIRQFlags(0x0001);
	this.currLine++;
	if (this.currLine >= LINES_PER_FIELD)
	{
		this.currLine = 0;
		return (true);
	}
	return (false);
}

uint32_t* PPU_GetPixelBuffer()
{
	return (uint32_t*)&this.pixelBuffer;
}

uint16_t PPU_Read(uint16_t addr)
{
	if (addr < 0x2900)
	{
		switch (addr)
		{
			case 0x2810:
				return (this.layers[0].xPos);
			case 0x2811:
				return (this.layers[0].yPos);
			case 0x2812:
				return (this.layers[0].attr.raw);
			case 0x2813:
				return (this.layers[0].ctrl.raw);
			case 0x2814:
				return (this.layers[0].tilemapAddr);
			case 0x2815:
				return (this.layers[0].attribAddr);
			case 0x2816:
				return (this.layers[1].xPos);
			case 0x2817:
				return (this.layers[1].yPos);
			case 0x2818:
				return (this.layers[1].attr.raw);
			case 0x2819:
				return (this.layers[1].ctrl.raw);
			case 0x281a:
				return (this.layers[1].tilemapAddr);
			case 0x281b:
				return (this.layers[1].attribAddr);
			case 0x281c:
				return (this.vertScale);
			case 0x281d:
				return (this.vertMovement);
			case 0x2820:
				return (this.segmentPtr[0]);
			case 0x2821:
				return (this.segmentPtr[1]);
			case 0x2822:
				return (this.spriteSegment);
			case 0x282a:
				return (this.blendLevel);
			case 0x2830:
				return (this.fadeLevel);
			case 0x2836:
				return (this.vCompare);
			case 0x2837:
				return (this.hCompare);
			case 0x2838:
				return (this.currLine);
			case 0x283c:
				return (this.hueSatAdjust);
			case 0x283d:
				return (this.LFPInterlace);
			case 0x283e:
				return (this.lightpenX);
			case 0x283f:
				return (this.lightpenY);
			case 0x2842:
				return (this.spriteEnable);
			case 0x2854:
				return (this.lcdCtrl);
			case 0x2862:
				return (this.irqCtrl);
			case 0x2863:
				return (this.irqStat);
			case 0x2870:
				return (this.dmaSrc);
			case 0x2871:
				return (this.dmaDst);
			case 0x2872:
				return (this.dmaSize);
		}
		return (0x0000);
	}
	else if (addr < 0x2a00)
		return (this.scroll[addr - 0x2900]);
	else if (addr < 0x2b00)
		return (this.hScale[addr - 0x2a00]);
	else if (addr < 0x2c00)
		return (this.palette[addr - 0x2b00]);
	else if (addr < 0x3000)
		return (this.sprData[addr - 0x2c00]);
	return (0x0000);
}

void PPU_Write(uint16_t addr, uint16_t data)
{
	if (addr < 0x2900)
	{
		switch (addr)
		{
			case 0x2810:
				this.layers[0].xPos = data & 0x1ff;
				return;
			case 0x2811:
				this.layers[0].yPos = data & 0xff;
				return;
			case 0x2812:
				this.layers[0].attr.raw = data;
				return;
			case 0x2813:
				this.layers[0].ctrl.raw = data;
				return;
			case 0x2814:
				this.layers[0].tilemapAddr = data;
				return;
			case 0x2815:
				this.layers[0].attribAddr = data;
				return;
			case 0x2816:
				this.layers[1].xPos = data & 0x1ff;
				return;
			case 0x2817:
				this.layers[1].yPos = data & 0xff;
				return;
			case 0x2818:
				this.layers[1].attr.raw = data;
				return;
			case 0x2819:
				this.layers[1].ctrl.raw = data;
				return;
			case 0x281a:
				this.layers[1].tilemapAddr = data;
				return;
			case 0x281b:
				this.layers[1].attribAddr = data;
				return;
			case 0x281c:
				this.vertScale = data & 0xff;
				return;
			case 0x281d:
				this.vertMovement = data & 0x1ff;
				return;
			case 0x2820:
				this.segmentPtr[0] = data;
				return;
			case 0x2821:
				this.segmentPtr[1] = data;
				return;
			case 0x2822:
				this.spriteSegment = data;
				return;
			case 0x282a:
				this.blendLevel = data & 3;
				return;
			case 0x2830:
				this.fadeLevel = data & 0xff;
				return;
			case 0x2836:
				this.vCompare = data & 0x1ff;
				return;
			case 0x2837:
				this.hCompare = data & 0x1ff;
				return;
			case 0x283c:
				this.hueSatAdjust = data & 0xff;
				return;
			case 0x283d:
				this.LFPInterlace = data & 0x5;
				return;
			case 0x283e:
				this.lightpenX = data & 0x1ff;
				return;
			case 0x283f:
				this.lightpenY = data & 0x1ff;
				return;
			case 0x2842:
				this.spriteEnable = data & 1;
				return;
			case 0x2854:
				this.lcdCtrl = data & 0x3f;
				return;
			case 0x2862:
				this.irqCtrl = data;
				return;
			case 0x2863:
				this.irqStat &= ~data;
				return;
			case 0x2870:
				this.dmaSrc = data & 0x3fff;
				return;
			case 0x2871:
				this.dmaDst = data & 0x3ff;
				return;
			case 0x2872:
				PPU_DoDMA(data);
				return;
		}
		return;
	}
	else if (addr < 0x2a00)
	{
		this.scroll[addr - 0x2900] = data;
		return;
	}
	else if (addr < 0x2b00)
	{
		this.hScale[addr - 0x2a00] = data;
		return;
	}
	else if (addr < 0x2c00)
	{
		this.palette[addr - 0x2b00] = data;
		PPU_SetColor(addr - 0x2b00, data);
		return;
	}
	else if (addr < 0x3000)
	{
		this.sprData[addr - 0x2c00] = data;
		s_spritesChanged			= true;
		return;
	}
}

/* The pixels of the tiles themselves; the registers are no place to keep any. */
static inline uint16_t PPU_Pixels(const PpuLineJob* job, uint32_t addr)
{
	const uint16_t* rom;

	if (addr < RAM_SIZE)
		return (g_bus.ram[addr]);
	if (addr < 0x4000)
		return (0);
	rom = job->map[addr >> 20 & 3];
	return (rom ? rom[addr & 0xfffff] : Bus_Load(addr));
}

/* One colour over another, `opacity` quarters of it. */
static inline uint32_t PPU_Mix(uint32_t under, uint32_t over, uint32_t opacity)
{
	uint32_t rb = ((under & 0xff00ffu) * (4 - opacity) + (over & 0xff00ffu) * opacity) >> 2 & 0xff00ffu;
	uint32_t g	= ((under & 0x00ff00u) * (4 - opacity) + (over & 0x00ff00u) * opacity) >> 2 & 0x00ff00u;

	return (0xff000000u | rb | g);
}

static void PPU_DrawStrip(const PpuLineJob* job, const uint32_t* palette, uint32_t* out, uint32_t line, int32_t xPos,
						  int32_t tileWidth, uint32_t nc, uint32_t palOffset, uint32_t tileData, bool hFlip, bool vFlip,
						  bool blend)
{
	uint32_t m	   = tileData;
	uint32_t bits  = 0;
	uint32_t nbits = 0;
	int32_t start, end, step;
	if (xPos >= 320 || xPos + tileWidth <= 0)
		return;
	if (!this.flipVisualEnabled && palOffset + (1u << nc) <= 0x100)
	{
		/* The usual case: 16 bits at a time, only the pixels on screen. */
		const uint32_t* colors = palette + palOffset;
		uint32_t mask		   = (1u << nc) - 1;
		uint32_t* dst		   = out + (hFlip ? xPos + tileWidth - 1 : xPos);
		int32_t left		   = tileWidth;
		int32_t skip		   = hFlip ? xPos + tileWidth - 320 : -xPos;
		int32_t cut			   = hFlip ? -xPos : xPos + tileWidth - 320;

		step = hFlip ? -1 : 1;
		if (cut > 0)
			left -= cut;
		if (skip > 0)
		{
			uint32_t bit = (uint32_t)skip * nc;

			m += bit >> 4;
			dst += step * skip;
			left -= skip;
			if (bit & 15)
			{
				uint16_t b = PPU_Pixels(job, m++ & 0x3fffff);
				nbits	   = 16 - (bit & 15);
				bits	   = (uint16_t)((b << 8) | (b >> 8));
			}
		}
		while (left > 0)
		{
			int32_t n;

			if (nbits < nc) /* six bits a pixel do not fall evenly into a word */
			{
				uint16_t b = PPU_Pixels(job, m++ & 0x3fffff);
				bits	   = bits << 16 | (uint16_t)((b << 8) | (b >> 8));
				nbits += 16;
			}
			n = (int32_t)(nbits / nc);
			n = n < left ? n : left;
			left -= n;
			do
			{
				uint32_t color;

				nbits -= nc;
				color = colors[bits >> nbits & mask];
				if (color)
					*dst = blend ? PPU_Mix(*dst, color, job->opacity) : color;
				dst += step;
			} while (--n);
		}
		return;
	}
	if (hFlip)
	{
		start = xPos + (tileWidth - 1);
		end	  = xPos - 1;
		step  = -1;
	}
	else
	{
		start = xPos;
		end	  = xPos + tileWidth;
		step  = 1;
	}
	for (int32_t x = start; x != end; x += step)
	{
		bits <<= nc;
		if (nbits < nc)
		{
			uint16_t b = PPU_Pixels(job, m++ & 0x3fffff);
			b		   = (b << 8) | (b >> 8);
			bits |= b << (nc - nbits);
			nbits += 16;
		}
		nbits -= nc;
		uint32_t index = palOffset + (bits >> 16);
		uint32_t color = index < 0x100 ? palette[index] : 0; /* past the palette there is nothing */
		if (x >= 0 && x < 320)
		{
			if (color)
				out[x] = blend ? PPU_Mix(out[x], color, job->opacity) : color;
			if (this.flipVisualEnabled)
			{
				uint16_t color = 0x0000;
				if (hFlip)
					color |= 0xf800;
				if (vFlip)
					color |= 0x001f;
				if ((x & 1) == (int32_t)(line & 1) && (hFlip || vFlip))
					out[x] = RGB5A1_TO_RGBA8(color);
			}
		}
		bits &= 0xffff;
	}
}

/* Free camera: the whole picture is shifted by (x, y) screen pixels. The
 * scroll registers are not touched, so the game never notices. */
void PPU_SetFreeCam(int x, int y)
{
	s_spritesChanged = true;
	s_camX = x;
	s_camY = y;
}

static void PPU_NoteLayer(PpuLayerJob* job, int32_t layer, int32_t line)
{
	const Layer_t* L = &this.layers[layer];
	uint16_t yOffset = (uint16_t)(L->yPos + s_camY);
	uint32_t tileWidth, tilesW, count, t;
	uint16_t tileRow, attributeRow;

	job->on = this.layerEnabled[layer] && L->ctrl.pageEnable;
	if (!job->on)
		return;
	job->attr	 = L->attr;
	job->ctrl	 = L->ctrl;
	job->segment = this.segmentPtr[layer];
	if (L->ctrl.bitMap)
	{
		uint32_t row	 = (uint32_t)line + L->yPos;
		uint16_t palette = Bus_Load(L->attribAddr + (row >> 1));

		job->bitmap = (uint32_t)(line & 1 ? palette >> 8 : palette & 0xff) << 16 | Bus_Load(L->tilemapAddr + row);
		return;
	}
	job->y		 = (uint8_t)(line + yOffset);
	job->xOffset = (uint16_t)(L->xPos + s_camX);
	job->hOffset = L->ctrl.rowScroll ? this.scroll[job->y] : 0;
	tileWidth	 = 8u << L->attr.width;
	tilesW		 = 512 / tileWidth;
	count		 = 320 / tileWidth + 3;
	tileRow		 = L->tilemapAddr;
	attributeRow = L->attribAddr;
	t			 = 0;
	if (!L->ctrl.wallPaper)
	{
		uint32_t row = job->y >> (3 + L->attr.height);

		tileRow += tilesW * row;
		attributeRow += tilesW / 2 * row;
		t = (job->xOffset / tileWidth - 1 + job->hOffset / tileWidth) & (tilesW - 1);
	}
	for (uint32_t i = 0; i < count; i++)
	{
		job->tile[i] = Bus_Load(tileRow + t);
		if (!L->ctrl.regSet)
			job->tileAttr[i] = (uint8_t)(Bus_Load(attributeRow + (t >> 1)) >> (t & 1 ? 8 : 0));
		if (!L->ctrl.wallPaper)
			t = (t + 1) & (tilesW - 1);
	}
}

static void PPU_NoteLine(PpuFrame* frame, uint32_t line)
{
	PpuLineJob* job = &frame->line[line];

	if (line == 0)
	{
		frame->colorSets = frame->spriteSets = 0;
		s_colorsChanged = s_spritesChanged = true;
	}
	if ((s_colorsChanged || !frame->colorSets) && frame->colorSets < 240)
		memcpy(frame->colors[frame->colorSets++], s_colors, sizeof(s_colors));
	if ((s_spritesChanged || !frame->spriteSets) && frame->spriteSets < 240)
		memcpy(frame->sprites[frame->spriteSets++], this.sprites, sizeof(this.sprites));
	s_colorsChanged = s_spritesChanged = false;
	memcpy(job->map, g_busMap, sizeof(job->map));
	job->colors		   = (uint8_t)(frame->colorSets - 1);
	job->sprites	   = (uint8_t)(frame->spriteSets - 1);
	job->spriteSegment = this.spriteSegment;
	job->spritesOn	   = this.layerEnabled[2] && this.spriteEnable;
	job->opacity	   = (uint8_t)((this.blendLevel & 3) + 1);
	PPU_NoteLayer(&job->layer[0], 0, (int32_t)line);
	PPU_NoteLayer(&job->layer[1], 1, (int32_t)line);
}

static void PPU_DrawBitmap(const PpuLineJob* job, const PpuLayerJob* L, const uint32_t* palette, uint32_t* out)
{
	uint32_t opacity = L->ctrl.blendEnable ? job->opacity : 4;
	uint32_t addr	 = L->bitmap;

	if (L->ctrl.directColor)
	{
		for (int32_t i = 0; i < 320; i++)
		{
			uint16_t data = PPU_Pixels(job, addr++ & 0x3fffff);

			if (!(data & 0x8000))
				out[i] = PPU_Mix(out[i], RGB5A1_TO_RGBA8(data & 0x7fff), opacity);
		}
		return;
	}
	for (int32_t i = 0; i < 320; i += 2)
	{
		uint16_t data = PPU_Pixels(job, addr++ & 0x3fffff);
		uint32_t left = palette[data & 0xff], right = palette[data >> 8];

		if (left)
			out[i] = PPU_Mix(out[i], left, opacity);
		if (right)
			out[i + 1] = PPU_Mix(out[i + 1], right, opacity);
	}
}

static void PPU_DrawLayer(const PpuLineJob* job, const PpuLayerJob* L, const uint32_t* palette, uint32_t* out,
						  uint32_t line)
{
	TileAttr_t attr	  = L->attr;
	int32_t width	  = 8 << attr.width;
	int32_t height	  = 8 << attr.height;
	uint32_t nc		  = (attr.bpp + 1u) << 1;
	uint32_t rowWords = (uint32_t)width * nc / 16;
	int32_t xPos	  = -width - (L->xOffset & (width - 1)) - (L->hOffset & (width - 1));

	if (L->ctrl.bitMap)
	{
		PPU_DrawBitmap(job, L, palette, out);
		return;
	}
	for (int32_t i = 0; i < 320 / width + 3; i++, xPos += width)
	{
		uint32_t row = L->y & (height - 1);
		bool blend	 = L->ctrl.regSet ? L->ctrl.blendEnable : L->tileAttr[i] >> 6 & 1;

		if (!L->ctrl.regSet)
			attr.raw =
				(uint16_t)((attr.raw & ~0x0f0c) | (L->tileAttr[i] >> 2 & 0x000c) | (L->tileAttr[i] << 8 & 0x0f00));
		if (attr.vFlip)
			row = height - row - 1;
		if (L->tile[i])
			PPU_DrawStrip(job, palette, out, line, xPos, width, nc, (uint32_t)attr.palBank << 4 >> nc << nc,
						  ((uint32_t)L->segment << 6) + rowWords * height * L->tile[i] + row * rowWords, attr.hFlip,
						  attr.vFlip, blend);
	}
}

static void PPU_DrawSprites(const PpuLineJob* job, const Sprite_t* sprites, const uint32_t* palette, uint32_t* out,
							int32_t line, uint32_t depth)
{
	for (int32_t n = 0; n < s_lineCount[line]; n++)
	{
		const Sprite_t* sprite = &sprites[s_lineSprites[line][n]];
		TileAttr_t attr		   = sprite->attr;
		int32_t width, height, xPos, yPos;
		uint32_t nc, row, rowWords;

		if (attr.depth != depth)
			continue;
		width	 = 8 << attr.width;
		height	 = 8 << attr.height;
		nc		 = (attr.bpp + 1u) << 1;
		rowWords = (uint32_t)width * nc / 16;
		xPos	 = (int16_t)(160 + sprite->xPos - width / 2 - s_camX);
		yPos	 = (int16_t)(120 - sprite->yPos - height / 2 + 8 - s_camY);
		row		 = (uint32_t)(attr.vFlip ? height - (line - yPos) - 1 : line - yPos);
		PPU_DrawStrip(job, palette, out, line, xPos, width, nc, (uint32_t)attr.palBank << 4,
					  ((uint32_t)job->spriteSegment << 6) + rowWords * height * sprite->tileID + row * rowWords,
					  attr.hFlip, attr.vFlip, attr.blend);
		if (this.spriteOutlinesEnabled)
		{
			bool edge = line == yPos || line == yPos + height - 1;

			for (int32_t x = xPos; x < xPos + width; x += edge ? 1 : width - 1)
				if (x >= 0 && x < 320)
					out[x] = RGB5A1_TO_RGBA8(0xf800);
		}
	}
}

static void PPU_DrawLine(const PpuFrame* frame, uint32_t line, uint32_t* out)
{
	const PpuLineJob* job	= &frame->line[line];
	const uint32_t* palette = frame->colors[job->colors];
	const Sprite_t* sprites = frame->sprites[job->sprites];

	for (int32_t x = 0; x < 320; x++)
		out[x] = 0xff000000u;
	if (line == 0 || s_sorted != sprites)
		PPU_SortSprites(sprites);
	s_sorted = sprites;
	for (uint32_t depth = 0; depth < 4; depth++)
	{
		for (int32_t i = 0; i < 2; i++)
			if (job->layer[i].on && job->layer[i].attr.depth == depth)
				PPU_DrawLayer(job, &job->layer[i], palette, out, line);
		if (job->spritesOn)
			PPU_DrawSprites(job, sprites, palette, out, (int32_t)line, depth);
	}
}

PpuFrame* PPU_NewFrame(void)
{
	return ((PpuFrame*)calloc(1, sizeof(PpuFrame)));
}

void PPU_CaptureFrame(PpuFrame* frame)
{
	s_capture = frame;
}

void PPU_DrawFrame(const PpuFrame* frame, uint32_t* out)
{
	for (uint32_t line = 0; line < 240; line++)
		PPU_DrawLine(frame, line, out + (size_t)line * 320);
}

uint16_t PPU_GetCurrLine()
{
	return (this.currLine);
}

void PPU_DoDMA(uint16_t data)
{
	data &= 0x03ff;
	if (data == 0)
		data = 0x0400;
	uint32_t src = this.dmaSrc;
	uint32_t dst = this.dmaDst;
	for (uint32_t i = 0; i < data; i++)
	{
		uint16_t transfer				= Bus_Load(src + i);
		this.sprData[(dst + i) & 0x3ff] = transfer;
	}
	s_spritesChanged = true;
	this.dmaSize	 = 0;
	PPU_SetIRQFlags(0x0004);
}

void PPU_SetIRQFlags(uint16_t data)
{
	/* An event whose interrupt is off leaves no trace: Freds Zahlen Rallye trusts every bit it finds set. */
	this.irqStat |= data & this.irqCtrl;
	CPU_ActivatePendingIRQs();
}

bool PPU_GetSpriteOutlines()
{
	return (this.spriteOutlinesEnabled);
}

void PPU_SetSpriteOutlines(bool isEnabled)
{
	this.spriteOutlinesEnabled = isEnabled;
}

bool PPU_GetFlipVisual()
{
	return (this.flipVisualEnabled);
}

void PPU_SetFlipVisual(bool isEnabled)
{
	this.flipVisualEnabled = isEnabled;
}

bool PPU_GetLayerVisibility(uint8_t layer)
{
	return (this.layerEnabled[layer]);
}

void PPU_SetLayerVisibility(uint8_t layer, bool isEnabled)
{
	this.layerEnabled[layer] = isEnabled;
}
// FODSOFT(TM). Neo Fodere de Frutos.
/* ---- debugger views -----------------------------------------------------
 * Pictures of what the PPU has in memory right now, for the debugger's
 * Sprites / Tiles tab. Pixels are ARGB (alpha 0 = transparent), the caller
 * draws them over a checkerboard. Nothing here touches the emulation. */

/* One row of `width` tile pixels, decoded exactly like PPU_RenderTileStrip. */
static void DebugTileRow(uint32_t* dst, int16_t width, uint16_t nc, uint16_t palOffset, uint32_t tileData, bool hFlip)
{
	uint32_t m	   = tileData;
	uint32_t bits  = 0;
	uint32_t nbits = 0;
	int32_t	 start = hFlip ? width - 1 : 0;
	int32_t	 end   = hFlip ? -1 : width;
	int32_t	 step  = hFlip ? -1 : 1;

	for (int32_t x = start; x != end; x += step)
	{
		bits <<= nc;
		if (nbits < nc)
		{
			uint16_t b = Bus_Load(m++ & 0x3fffff);
			b		   = (b << 8) | (b >> 8);
			bits |= b << (nc - nbits);
			nbits += 16;
		}
		nbits -= nc;
		{
			uint16_t color = this.palette[(palOffset + (bits >> 16)) & 0xff];
			dst[x]		   = (color & 0x8000) ? 0 : (RGB5A1_TO_RGBA8(color & 0x7fff) | 0xFF000000u);
		}
		bits &= 0xffff;
	}
}

/* view: 0 sprites (16x16 cells of 64x64), 1/2 layer 0/1 tilemap (512x256),
 * 3 palette (256x256), 4/5 raw tile memory of layer 0/1 from tile `param`
 * (1024x1024). Returns false if the view cannot be drawn; `info` gets a
 * line of text about it. */
bool PPU_DebugRender(int view, uint32_t param, uint32_t* out, uint32_t cap, uint32_t* outW, uint32_t* outH,
					 char* info, size_t infoSize)
{
	uint32_t row[512];

	info[0] = 0;
	if (view == 0)
	{
		int active = 0;

		if (cap < 1024u * 1024u)
			return false;
		memset(out, 0, 1024u * 1024u * 4);
		for (int i = 0; i < 256; i++)
		{
			Sprite_t spr  = this.sprites[i];
			uint16_t tile = spr.tileID;
			uint8_t	 sw	  = 8 << spr.attr.width, sh = 8 << spr.attr.height;
			uint8_t	 nc	  = (spr.attr.bpp + 1) << 1;
			uint16_t pal  = spr.attr.palBank << 4;

			if (!tile)
				continue;
			active++;
			for (int y = 0; y < sh; y++)
			{
				int		 yy		= spr.attr.vFlip ? sh - y - 1 : y;
				uint32_t size	= (uint32_t)sw * sh * nc / 16 * tile;
				uint32_t data	= ((uint32_t)this.spriteSegment << 6) + size + (uint32_t)yy * (sw * nc / 16);
				uint32_t* dst	= out + (size_t)((i / 16) * 64 + y) * 1024 + (i % 16) * 64;

				DebugTileRow(dst, sw, nc, pal, data, spr.attr.hFlip);
			}
		}
		*outW = *outH = 1024;
		snprintf(info, infoSize, "%d of 256 sprites in use, sprite segment %04X, sprites %s", active,
				 this.spriteSegment, this.spriteEnable ? "enabled" : "disabled");
		return true;
	}
	if (view == 1 || view == 2)
	{
		int		layer = view - 1;
		Layer_t L	  = this.layers[layer];
		uint16_t tw	  = 8 << L.attr.width, th = 8 << L.attr.height;
		uint16_t nc	  = (L.attr.bpp + 1) << 1;
		int		numTilesW = 512 / tw;

		if (cap < 512u * 256u)
			return false;
		memset(out, 0, 512u * 256u * 4);
		*outW = 512;
		*outH = 256;
		if (L.ctrl.bitMap)
		{
			snprintf(info, infoSize, "Layer %d is in bitmap mode (no tilemap)", layer);
			return true;
		}
		for (int y = 0; y < 256; y++)
		{
			int tileRowIdx = y / th, tyOff = y & (th - 1);

			for (int t = 0; t < numTilesW; t++)
			{
				TileAttr_t attr = L.attr;
				uint16_t   tile = Bus_Load((L.tilemapAddr + numTilesW * tileRowIdx + t) & 0xffff);
				int		   yo	= tyOff;
				uint16_t   pal;

				if (!L.ctrl.regSet)
				{
					uint16_t a = Bus_Load((L.attribAddr + (numTilesW / 2) * tileRowIdx + (t >> 1)) & 0xffff);

					if (t & 1)
						a >>= 8;
					else
						a &= 0xff;
					attr.raw &= ~0x000c;
					attr.raw |= ((a >> 2) & 0x000c);
					attr.raw &= ~0x0f00;
					attr.raw |= ((a << 8) & 0x0f00);
				}
				if (attr.vFlip)
					yo = th - yo - 1;
				pal = (uint16_t)((attr.palBank << 4) >> nc << nc);
				if (!tile)
					continue;
				DebugTileRow(row, tw, nc, pal,
							 ((uint32_t)this.segmentPtr[layer] << 6) + (uint32_t)tw * th * nc / 16 * tile +
								 (uint32_t)yo * (tw * nc / 16),
							 attr.hFlip);
				memcpy(out + (size_t)y * 512 + t * tw, row, tw * 4);
			}
		}
		snprintf(info, infoSize, "Layer %d: %dx%d tiles of %dx%d, %d colours, tilemap %04X, segment %04X, %s", layer,
				 numTilesW, 256 / th, tw, th, 1 << nc, L.tilemapAddr, this.segmentPtr[layer],
				 (L.ctrl.pageEnable && this.layerEnabled[layer]) ? "visible" : "hidden");
		return true;
	}
	if (view == 3)
	{
		if (cap < 256u * 256u)
			return false;
		for (int i = 0; i < 256; i++)
		{
			uint16_t c	= this.palette[i];
			uint32_t px = (c & 0x8000) ? 0 : (RGB5A1_TO_RGBA8(c & 0x7fff) | 0xFF000000u);

			for (int y = 0; y < 16; y++)
				for (int x = 0; x < 16; x++)
					out[(size_t)((i / 16) * 16 + y) * 256 + (i % 16) * 16 + x] = px;
		}
		*outW = *outH = 256;
		snprintf(info, infoSize, "Palette: 256 colours (a transparent entry is drawn empty)");
		return true;
	}
	if (view == 4 || view == 5)
	{
		int		layer = view - 4;
		Layer_t L	  = this.layers[layer];
		uint16_t tw	  = 8 << L.attr.width, th = 8 << L.attr.height;
		uint16_t nc	  = (L.attr.bpp + 1) << 1;
		uint16_t pal  = (uint16_t)((L.attr.palBank << 4) >> nc << nc);
		int		cols  = 1024 / tw, rows = 1024 / th;

		if (cap < 1024u * 1024u)
			return false;
		memset(out, 0, 1024u * 1024u * 4);
		for (int i = 0; i < cols * rows; i++)
		{
			uint32_t tile = param + (uint32_t)i;

			if (!tile)
				continue;
			for (int y = 0; y < th; y++)
				DebugTileRow(out + (size_t)((i / cols) * th + y) * 1024 + (i % cols) * tw, tw, nc, pal,
							 ((uint32_t)this.segmentPtr[layer] << 6) + (uint32_t)tw * th * nc / 16 * tile +
								 (uint32_t)y * (tw * nc / 16),
							 false);
		}
		*outW = *outH = 1024;
		snprintf(info, infoSize, "Raw tiles %u-%u of layer %d's segment %04X (%dx%d, %d colours)", param,
				 param + (uint32_t)(cols * rows) - 1, layer, this.segmentPtr[layer], tw, th, 1 << nc);
		return true;
	}
	return false;
}
