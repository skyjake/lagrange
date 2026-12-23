/* Copyright 2020-2026 Jaakko Keränen <jaakko.keranen@iki.fi>

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. */

#include "text.h"
#include "text_stb.h"
#include "app.h"
#include "attributedtext.h"
#include "color.h"
#include "paint.h"
#include <lagrange/resources.h>
#include "ui/metrics.h"
#include "ui/window.h"

#include <the_Foundation/array.h>
#include <the_Foundation/file.h>
#include <the_Foundation/fileinfo.h>
#include <the_Foundation/hash.h>
#include <the_Foundation/math.h>
#include <the_Foundation/stringlist.h>
#include <the_Foundation/regexp.h>
#include <the_Foundation/path.h>
#include <the_Foundation/ptrset.h>
#include <the_Foundation/vec2.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_version.h>
#include <stdarg.h>

#if defined (LAGRANGE_ENABLE_HARFBUZZ)
#   include <hb.h>
#endif

#if defined (LAGRANGE_ENABLE_FRIBIDI)
#   include <fribidi.h>
#endif

#if SDL_VERSION_ATLEAST(2, 0, 10)
#   define LAGRANGE_RASTER_DEPTH    8
#   define LAGRANGE_RASTER_FORMAT   SDL_PIXELFORMAT_INDEX8
#else
#   define LAGRANGE_RASTER_DEPTH    32
#   define LAGRANGE_RASTER_FORMAT   SDL_PIXELFORMAT_RGBA8888
#endif

static void *allocPadded_(size_t size) {
    /* stb_truetype may peek at the vertex following the last one. */
    const size_t padding = 32;
    char *ptr = size <= INT32_MAX ? malloc(size + padding) : NULL;
    if (ptr) {
        memset(ptr + size, 0, padding);
    }
    return ptr;
}

#define STBTT_assert(cond)       ((void) 0) /* malformed fonts must not abort */
#define STBTT_malloc(size, user) ((void) (user), allocPadded_(size))
#define STBTT_free(ptr, user)    ((void) (user), free(ptr))
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

typedef iRasterFont iFont;
typedef iRasterText iStbText;

#if defined (LAGRANGE_ENABLE_HARFBUZZ)
hb_font_t *hbFont_FontFile(const iFontFile *d) {
    return stbData_FontFile(d)->hbFont;
}
#endif

iLocalDef iStbText *current_StbText_(void) {
    return currentRaster_Text_();
}

iLocalDef iFont *font_Text_(enum iFontId id) {
    iAssert(current_StbText_());
    return at_Array(&current_StbText_()->fonts, id & mask_FontId);
}

iBaseFont *font_Text(enum iFontId id) {
    return (iBaseFont *) font_Text_(id);
}

static enum iFontId fontId_Text_(const iFont *font) {
    return (enum iFontId) (font - (const iFont *) constData_Array(&current_StbText_()->fonts));
}

enum iFontId fontId_Text(const void *font) {
    return fontId_Text_(font);
}

static void initCache_StbText_  (iStbText *d) { initGrayscaleCache_RasterText_(d); }
static void deinitCache_StbText_(iStbText *d) { deinitGrayscaleCache_RasterText_(d); }

void init_StbText(iStbText *d, SDL_Renderer *render, float documentFontSizeFactor) {
    init_RasterText(d, render, documentFontSizeFactor);
    iText *oldActive = current_Text();
    setCurrent_Text(&d->base);
    initCache_StbText_(d);
    initFonts_RasterText(d);
    setCurrent_Text(oldActive);
}

void deinit_StbText(iStbText *d) {
    deinitFonts_RasterText(d);
    deinitCache_StbText_(d);
    deinit_RasterText(d);
}

/*----------------------------------------------------------------------------------------------*/
/* Backend font metrics API (called from fontpack.c). */

static size_t tableLength_(uint8_t *bytes, size_t fontStart, const char *tag) {
    const size_t numTables = ttUSHORT(bytes + fontStart + 4);
    for (size_t i = 0; i < numTables; i++) {
        uint8_t *entry = bytes + fontStart + 12 + 16 * i;
        if (!memcmp(entry, tag, 4)) {
            return ttULONG(entry + 12);
        }
    }
    return 0;
}

static iBool isTableValid_(const iBlock *data, size_t fontStart, const char *tag, size_t minLength,
                           size_t *pos_out, size_t *length_out) {
    /* The table directory itself must have been validated. */
    uint8_t *bytes = iConstCast(uint8_t *, constData_Block(data));
    *pos_out    = stbtt__find_table(bytes, fontStart, tag);
    *length_out = tableLength_(bytes, fontStart, tag);
    return *pos_out && *length_out >= minLength;
}

static iBool skipCffIndex_(stbtt__buf *d) {
    if (d->size - d->cursor < 2) {
        return iFalse;
    }
    const int count = stbtt__buf_get16(d);
    if (count) {
        const int offsetSize = stbtt__buf_get8(d);
        if (offsetSize < 1 || offsetSize > 4) {
            return iFalse;
        }
        const int start = d->cursor + (count + 1) * offsetSize - 1; /* offsets begin from 1 */
        if (start >= d->size) {
            return iFalse;
        }
        stbtt__buf_skip(d, count * offsetSize);
        const uint32_t length = stbtt__buf_get(d, offsetSize);
        if (length < 1 || length > (uint32_t) (d->size - start)) {
            return iFalse;
        }
        stbtt__buf_seek(d, start + length);
    }
    return iTrue;
}

static iBool skipCffIndexAt_(stbtt__buf *d, size_t pos) {
    if (pos > (size_t) d->size) {
        return iFalse;
    }
    stbtt__buf_seek(d, pos);
    return skipCffIndex_(d);
}

static iBool isValidCffPrivate_(stbtt__buf cff, stbtt__buf fontDict) {
    uint32_t sizeAndPos[2] = { 0, 0 };
    uint32_t subrs         = 0;
    stbtt__dict_get_ints(&fontDict, 18, 2, sizeAndPos);
    if (!sizeAndPos[0] || !sizeAndPos[1]) {
        return iTrue;
    }
    stbtt__buf dict = stbtt__buf_range(&cff, sizeAndPos[1], sizeAndPos[0]);
    if (!dict.size) {
        return iFalse; /* out of bounds */
    }
    stbtt__dict_get_ints(&dict, 19, 1, &subrs);
    return !subrs || skipCffIndexAt_(&cff, (size_t) sizeAndPos[1] + subrs);
}

static iBool isValidCff_(const uint8_t *bytes, size_t length) {
    /* stbtt_InitFont() does not know the size of the table. */
    stbtt__buf cff = stbtt__new_buf(bytes, length);
    if (!skipCffIndexAt_(&cff, bytes[2]) /* names */) {
        return iFalse;
    }
    const int topPos = cff.cursor;
    if (!skipCffIndex_(&cff)) {
        return iFalse;
    }
    stbtt__buf topDict = stbtt__cff_index_get(
        stbtt__buf_range(&cff, topPos, cff.cursor - topPos), 0);
    if (!skipCffIndex_(&cff) /* strings */ || !skipCffIndex_(&cff) /* global subrs */) {
        return iFalse;
    }
    uint32_t glyphs = 0, fontDicts = 0, fdSelect = 0;
    stbtt__dict_get_ints(&topDict, 17, 1, &glyphs);
    stbtt__dict_get_ints(&topDict, 0x100 | 36, 1, &fontDicts);
    stbtt__dict_get_ints(&topDict, 0x100 | 37, 1, &fdSelect);
    return glyphs && fdSelect <= length && isValidCffPrivate_(cff, topDict) &&
           (!fontDicts || skipCffIndexAt_(&cff, fontDicts)) && skipCffIndexAt_(&cff, glyphs);
}

static iBool isValidFont_(const iBlock *data, int colIndex, int *offset_out) {
    /* stb_truetype does not do any bounds checking. */
    uint8_t     *bytes = iConstCast(uint8_t *, constData_Block(data));
    const size_t size  = size_Block(data);
    if (size < 12 || colIndex < 0 ||
        (!memcmp(bytes, "ttcf", 4) && 12 + 4 * ((size_t) colIndex + 1) > size)) {
        return iFalse;
    }
    const int start = stbtt_GetFontOffsetForIndex(bytes, colIndex);
    if (start < 0 || (size_t) start + 12 > size) {
        return iFalse;
    }
    const size_t dirPos    = (size_t) start + 12;
    const size_t numTables = ttUSHORT(bytes + start + 4);
    if (dirPos + 16 * numTables > size) {
        return iFalse;
    }
    for (size_t i = 0; i < numTables; i++) {
        uint8_t     *entry  = bytes + dirPos + 16 * i;
        const size_t pos    = ttULONG(entry + 8);
        const size_t length = ttULONG(entry + 12);
        if (pos > size || length > size - pos || pos > INT32_MAX) {
            return iFalse;
        }
    }
    size_t cmap, cmapLen, head, headLen, hhea, hheaLen, hmtx, hmtxLen, maxp, maxpLen;
    if (!isTableValid_(data, start, "cmap", 4, &cmap, &cmapLen) ||
        !isTableValid_(data, start, "head", 54, &head, &headLen) ||
        !isTableValid_(data, start, "hhea", 36, &hhea, &hheaLen) ||
        !isTableValid_(data, start, "hmtx", 4, &hmtx, &hmtxLen) ||
        !isTableValid_(data, start, "maxp", 6, &maxp, &maxpLen)) {
        return iFalse;
    }
    /* Character map subtables. */
    const size_t numMaps = ttUSHORT(bytes + cmap + 2);
    if (4 + 8 * numMaps > cmapLen) {
        return iFalse;
    }
    for (size_t i = 0; i < numMaps; i++) {
        const size_t pos = ttULONG(bytes + cmap + 4 + 8 * i + 4);
        if (pos + 16 > cmapLen) {
            return iFalse;
        }
        uint8_t     *map    = bytes + cmap + pos;
        const size_t length = ttUSHORT(map) >= 8 ? ttULONG(map + 4) : ttUSHORT(map + 2);
        if (ttUSHORT(map) != 14 && length > cmapLen - pos) {
            return iFalse;
        }
    }
    /* Glyph metrics and locations. */
    const size_t numGlyphs  = ttUSHORT(bytes + maxp + 4);
    const size_t numMetrics = ttUSHORT(bytes + hhea + 34);
    if (!numMetrics || numMetrics > numGlyphs ||
        4 * numMetrics + 2 * (numGlyphs - numMetrics) > hmtxLen) {
        return iFalse;
    }
    size_t glyf, glyfLen, loca, locaLen, cff, cffLen;
    if (isTableValid_(data, start, "glyf", 0, &glyf, &glyfLen)) {
        const iBool isLong = ttUSHORT(bytes + head + 50) != 0;
        if (!isTableValid_(data, start, "loca", (isLong ? 4 : 2) * (numGlyphs + 1),
                           &loca, &locaLen)) {
            return iFalse;
        }
        for (size_t i = 0; i <= numGlyphs; i++) {
            const size_t pos = isLong ? ttULONG(bytes + loca + 4 * i)
                                      : 2 * (size_t) ttUSHORT(bytes + loca + 2 * i);
            if (pos > glyfLen) {
                return iFalse;
            }
        }
    }
    else if (!isTableValid_(data, start, "CFF ", 4, &cff, &cffLen) ||
             !isValidCff_(bytes + cff, cffLen)) {
        return iFalse;
    }
    *offset_out = start;
    return iTrue;
}

#define maxParts_Outline_   256
#define maxExtent_Outline_  4096.0f /* pixels */

static iBool isValidOutline_(const iStbFontData *d, int glyphIndex, int *numParts) {
    /* This matches how stb_truetype reads the outline. */
    const stbtt_fontinfo *info = &d->stbInfo;
    if (info->cff.size) {
        return iTrue; /* bounds are checked when drawing */
    }
    const int offset = stbtt__GetGlyfOffset(info, glyphIndex);
    if (offset < 0) {
        return iTrue; /* nothing to draw */
    }
    if (d->glyfEnd - offset < 10 || ++(*numParts) > maxParts_Outline_) {
        return iFalse;
    }
    uint8_t       *pos         = info->data + offset;
    const uint8_t *end         = info->data + d->glyfEnd;
    const int      numContours = ttSHORT(pos);
    pos += 10;
    if (numContours < 0) {
        for (int flags = 0x20; flags & 0x20; ) {
            if (end - pos < 4) {
                return iFalse;
            }
            flags = ttUSHORT(pos);
            const int part = ttUSHORT(pos + 2);
            const int size = 4 + (flags & 0x1 ? 4 : 2) +
                             (flags & 0x8 ? 2 : flags & 0x40 ? 4 : flags & 0x80 ? 8 : 0);
            if (!(flags & 0x2) /* matching points are not supported */ || end - pos < size ||
                !isValidOutline_(d, part, numParts)) {
                return iFalse;
            }
            pos += size;
        }
        return iTrue;
    }
    if (numContours == 0) {
        return iTrue;
    }
    if (end - pos < 2 * numContours + 2) {
        return iFalse;
    }
    int numPoints = 0;
    for (int i = 0; i < numContours; i++, pos += 2) {
        const int last = ttUSHORT(pos);
        if (last < numPoints) {
            return iFalse;
        }
        numPoints = last + 1;
    }
    const int instructionLen = ttUSHORT(pos);
    pos += 2;
    if (end - pos < instructionLen) {
        return iFalse;
    }
    pos += instructionLen;
    int coordLen = 0;
    while (numPoints > 0) {
        if (end - pos < 1 || (*pos & 0x8 && end - pos < 2)) {
            return iFalse;
        }
        const int flags = *pos++;
        const int count = 1 + (flags & 0x8 ? *pos++ : 0);
        coordLen += count * ((flags & 0x2 ? 1 : flags & 0x10 ? 0 : 2) +
                             (flags & 0x4 ? 1 : flags & 0x20 ? 0 : 2));
        numPoints -= count;
    }
    return numPoints == 0 && end - pos >= coordLen;
}

void allocData_FontFile(iFontFile *d) {
    int offset;
    if (!isValidFont_(&d->sourceData, d->colIndex, &offset)) {
        return;
    }
    iStbFontData *bd = calloc(1, sizeof(iStbFontData));
    if (!stbtt_InitFont(&bd->stbInfo, constData_Block(&d->sourceData), offset)) {
        free(bd);
        return;
    }
    if (bd->stbInfo.cff.size) {
        const uint8_t *end = bd->stbInfo.cff.data + tableLength_(bd->stbInfo.data, offset, "CFF ");
        bd->stbInfo.cff.size = end - bd->stbInfo.cff.data;
        if (bd->stbInfo.fdselect.size) {
            bd->stbInfo.fdselect.size = end - bd->stbInfo.fdselect.data;
        }
    }
    else {
        bd->glyfEnd = bd->stbInfo.glyf + tableLength_(bd->stbInfo.data, offset, "glyf");
    }
    stbtt_GetFontVMetrics(&bd->stbInfo, &d->ascent, &d->descent, NULL);
    stbtt_GetCodepointHMetrics(&bd->stbInfo, 'M', &d->emAdvance, NULL);
#if defined (LAGRANGE_ENABLE_HARFBUZZ)
    bd->hbBlob = hb_blob_create(constData_Block(&d->sourceData), size_Block(&d->sourceData),
                                HB_MEMORY_MODE_READONLY, NULL, NULL);
    bd->hbFace = hb_face_create(bd->hbBlob, d->colIndex);
    bd->hbFont = hb_font_create(bd->hbFace);
#endif
    d->data = bd;
}

void deallocData_FontFile(iFontFile *d) {
    iStbFontData *bd = stbData_FontFile(d);
    if (!bd) return;
#if defined (LAGRANGE_ENABLE_HARFBUZZ)
    hb_font_destroy(bd->hbFont);
    hb_face_destroy(bd->hbFace);
    hb_blob_destroy(bd->hbBlob);
#endif
    free(bd);
    d->data = NULL;
}

uint32_t findGlyphIndex_FontFile(const iFontFile *d, iChar ch) {
    return stbtt_FindGlyphIndex(&stbData_FontFile(d)->stbInfo, ch);
}

iBool isMonospace_FontFile(const iFontFile *d) {
    const iStbFontData *bd = stbData_FontFile(d);
    if (!bd) return iFalse;
    int em, i, period;
    stbtt_GetCodepointHMetrics(&bd->stbInfo, 'M', &em, NULL);
    stbtt_GetCodepointHMetrics(&bd->stbInfo, 'i', &i, NULL);
    stbtt_GetCodepointHMetrics(&bd->stbInfo, '.', &period, NULL);
    return em == i && em == period;
}

float scaleForPixelHeight_FontFile(const iFontFile *d, int pixelHeight) {
    return stbtt_ScaleForPixelHeight(&stbData_FontFile(d)->stbInfo, pixelHeight);
}

uint8_t *rasterizeGlyph_FontFile(const iFontFile *d, float xScale, float yScale, float xShift,
                                 uint32_t glyphIndex, int *w, int *h) {
    /* The outline must have been checked by measureGlyph_FontFile(). */
    return stbtt_GetGlyphBitmapSubpixel(
        &stbData_FontFile(d)->stbInfo, xScale, yScale, xShift, 0.0f, glyphIndex, w, h, 0, 0);
}

void measureGlyph_FontFile(const iFontFile *d, uint32_t glyphIndex,
                           float xScale, float yScale, float xShift,
                           int *x0, int *y0, int *x1, int *y1) {
    /* Malformed and oversized glyphs are considered empty. */
    const iStbFontData *bd = stbData_FontFile(d);
    int numParts = 0;
    int left, bottom, right, top;
    *x0 = *y0 = *x1 = *y1 = 0;
    if (!isValidOutline_(bd, glyphIndex, &numParts) ||
        !stbtt_GetGlyphBox(&bd->stbInfo, glyphIndex, &left, &bottom, &right, &top)) {
        return;
    }
    const float box[4] = { left * xScale + xShift, top * -yScale,
                           right * xScale + xShift, bottom * -yScale };
    iForIndices(i, box) {
        if (!(iAbs(box[i]) <= maxExtent_Outline_)) { /* may be NaN */
            return;
        }
    }
    *x0 = (int) floorf(box[0]);
    *y0 = (int) floorf(box[1]);
    *x1 = (int) ceilf(box[2]);
    *y1 = (int) ceilf(box[3]);
}

int glyphAdvance_FontFile(const iFontFile *d, uint32_t glyphIndex) {
    int adv = 0;
    stbtt_GetGlyphHMetrics(&stbData_FontFile(d)->stbInfo, glyphIndex, &adv, NULL);
    return adv;
}

/*----------------------------------------------------------------------------------------------*/

iText *new_Text(SDL_Renderer *render, float documentFontSizeFactor) {
    iStbText *d = iMalloc(StbText);
    init_StbText(d, render, documentFontSizeFactor);
    return (iText *) d;
}

void delete_Text(iText *d) {
    deinit_StbText((iStbText *) d);
    free(d);
}

void setOpacity_Text(float opacity) {
    SDL_SetTextureAlphaMod(current_StbText_()->grayscaleCache.texture,
                           iClamp(opacity, 0.0f, 1.0f) * 255 + 0.5f);
}

static void resetCache_StbText_(iStbText *d) {
    deinitCache_StbText_(d);
    iForEach(Array, i, &d->fonts) {
        clearGlyphs_GlyphTable_(((iFont *) i.value)->table);
    }
    initCache_StbText_(d);
}

void resetGlyphCaches_(void) {
    resetCache_StbText_(current_StbText_());
}

void resetFontsIfNeeded_Text(iText *d) {
    if (!d->needRefresh) return;
    d->needRefresh = iFalse;
    iText *oldActive = current_Text();
    iStbText *s = (iStbText *) d;
    setCurrent_Text(d); /* some routines rely on the global `activeText_` pointer */
    clearCachedFontRuns_RasterText_(s);
    deinitFonts_RasterText(s);
    deinitCache_StbText_(s);
    initCache_StbText_(s);
    initFonts_RasterText(s);
    setCurrent_Text(oldActive);
}

void resetFontCache_Text(iText *d) {
    iText *oldActive = current_Text();
    setCurrent_Text(d); /* some routines rely on the global `activeText_` pointer */
    resetCache_StbText_((iStbText *) d);
    setCurrent_Text(oldActive);
}

void allocate_Font_(iRasterFont *d, iGlyph *glyph, int hoff) {
    iRect *glRect = &glyph->rect[hoff];
    int    x0, y0, x1, y1;
    measureGlyph_FontFile(d->font.file, index_Glyph_(glyph), d->xScale, d->yScale,
                          hoff * offsetStep_Glyph_(),
                          &x0, &y0, &x1, &y1);
    glRect->size = init_I2(x1 - x0, y1 - y0);
    if (glRect->size.x > 0 && glRect->size.y > 0) {
        glRect->pos = assignPos_GlyphCache(&current_StbText_()->grayscaleCache, glRect->size);
    }
    else {
        /* Zero-size glyph (whitespace, invisible): nothing to rasterize or cache. */
        setRasterized_Glyph_(glyph, hoff);
    }
    glyph->d[hoff] = init_I2(x0, y0);
    glyph->d[hoff].y += d->vertOffset;
    if (hoff == 0) { /* hoff>=1 uses same metrics as `glyph` */
        glyph->advance = d->xScale * glyphAdvance_FontFile(d->font.file, index_Glyph_(glyph));
    }
}

iBool rasterizeForCache_Font_(iRasterFont *font, iGlyph *glyph, SDL_Surface *surfaces[4],
                              SDL_Palette *palette) {
    for (int si = 0; si < numOffsetSteps_Glyph_; si++) {
        if (!isRasterized_Glyph_(glyph, si)) {
            int w, h;
            uint8_t *bmp = rasterizeGlyph_FontFile(
                font->font.file, font->xScale, font->yScale,
                si * offsetStep_Glyph_(), index_Glyph_(glyph), &w, &h);
            if (!bmp) continue;
            SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_INDEX8, bmp, w);
            SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
            SDL_SetSurfacePalette(s, palette);
#if LAGRANGE_RASTER_DEPTH != 8
            SDL_Surface *conv = SDL_ConvertSurface(s, LAGRANGE_RASTER_FORMAT);
            SDL_SetSurfaceBlendMode(conv, SDL_BLENDMODE_NONE);
            free(bmp);
            SDL_DestroySurface(s);
            surfaces[si] = conv;
#else
            surfaces[si] = s; /* pixels owned by surface (SDL_SURFACE_PREALLOCATED) */
#endif
        }
    }
    return iFalse; /* grayscale only; no color emoji in STB backend */
}

iBool isColorGlyph_(const iFontFile *d, uint32_t glyphIndex) {
    iUnused(d, glyphIndex);
    return iFalse; /* STB TrueType does not support color glyphs */
}

float horizKern_Font_(iFont *d, uint32_t glyph1, uint32_t glyph2) {
#if defined (LAGRANGE_ENABLE_KERNING)
    if (!enableKerning_Text || ~d->font.spec->flags & fixNunitoKerning_FontSpecFlag) {
        return 0.0f;
    }
    if (glyph1 && glyph2) {
        /* These indices will be quickly found from the lookup table. */
        const uint32_t gi_h = glyphIndex_Font_(d, 'h');
        const uint32_t gi_i = glyphIndex_Font_(d, 'i');
        int kern = 0;
        /* Nunito needs some kerning fixes. */
        if (glyph1 == glyphIndex_Font_(d, 'W') && (glyph2 == gi_h || glyph2 == gi_i)) {
            kern = -60;
        }
        else if (glyph1 == glyphIndex_Font_(d, 'T') && glyph2 == gi_h) {
            kern = -25;
        }
        else if (glyph1 == glyphIndex_Font_(d, 'V') && glyph2 == gi_i) {
            kern = -40;
        }
        return d->xScale * kern;
    }
#endif
    return 0.0f;
}

/*----------------------------------------------------------------------------------------------*/

iBool checkMissing_Text(void) {
    iStbText *d = current_StbText_();
    const iBool missing = d->missingGlyphs;
    d->missingGlyphs = iFalse;
    return missing;
}

iChar missing_Text(size_t index) {
    iStbText *d = current_StbText_();
    if (index >= iElemCount(d->missingChars)) {
        return 0;
    }
    return d->missingChars[index];
}

void resetMissing_Text(iText *d) {
    ((iStbText *) d)->missingGlyphs = iFalse;
    iZap(((iStbText *) d)->missingChars);
}

SDL_Texture *glyphCache_Text(void) {
    return current_StbText_()->grayscaleCache.texture;
}
