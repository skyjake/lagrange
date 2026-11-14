/* Copyright 2026 Jaakko Keränen <jaakko.keranen@iki.fi>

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

/* Text rendering backend using Core Text for Apple platforms (macOS, iOS).
   Provides functionality equivalent to HarfBuzz + FriBidi + stb_truetype.
   Core Text handles shaping, Unicode BiDi, and per-character font fallback
   via CTFont cascade lists built from the app's fontpack priority order. */

#include "render/text.h"
#include "render/font.h"
#include "render/paint.h"
#include "fontpack.h"
#include "color.h"
#include "app.h"
#include "ui/metrics.h"
#include "ui/window.h"
#include <lagrange/prefs.h>
#include <lagrange/defs.h>
#include <lagrange/resources.h>

#include <the_Foundation/array.h>
#include <the_Foundation/file.h>
#include <the_Foundation/fileinfo.h>
#include <the_Foundation/path.h>
#include <the_Foundation/math.h>
#include <the_Foundation/string.h>
#include <the_Foundation/block.h>
#include <the_Foundation/ptrarray.h>
#include <the_Foundation/thread.h>
#include <the_Foundation/time.h>

#include <CoreText/CoreText.h>
#include <CoreGraphics/CoreGraphics.h>
#include <SDL3/SDL_render.h>

#include "apple_text.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static void init_AppleFont_(iAppleFont *d, const iFontSpec *spec, const iFontFile *file,
                            enum iFontSize sizeId, float baseHeight) {
    const int   scaleType   = scaleType_FontSpec(sizeId);
    const float heightScale = spec->heightScale[scaleType];
    const float glyphScale  = spec->glyphScale[scaleType];
    d->font.spec            = spec;
    d->font.file            = file;
    d->font.height          = (int) (baseHeight * heightScale);
    d->ctFont               = NULL;
    d->pointSize            = 0.0f;
    if (!file) {
        /* No font at all; baseline is a rough estimate. */
        d->font.baseline = d->font.height * 3 / 4;
        return;
    }
    /* Compute the target point size and estimate the baseline from design metrics.
       For system fonts loaded from the font cache, file->data is NULL here and will be
       created lazily by ensureCtFont_AppleFont_; metrics are already set from the cache. */
    const int totalEm = file->ascent - file->descent;
    d->pointSize = (totalEm > 0 && file->unitsPerEm > 0)
                       ? d->font.height * glyphScale * (float) file->unitsPerEm / (float) totalEm
                       : (float) d->font.height;
    if (d->pointSize < 1.0f) d->pointSize = 1.0f;
    /* Baseline ≈ ascent fraction of height, derived from the same design metrics. */
    d->font.baseline = (totalEm > 0) ? (int) roundf((float) d->font.height * glyphScale *
                                                    (float) file->ascent / (float) totalEm)
                                     : d->font.height * 3 / 4;
    if (d->font.baseline >= d->font.height) {
        d->font.baseline = d->font.height - 1;
    }
    d->vertOffset = (int) roundf(d->font.height * (1.0f - glyphScale) / 2.0f *
                                 spec->vertOffsetScale[scaleType]);
}

void ensureCtFont_AppleFont_(iAppleFont *d, CFArrayRef cascadeList) {
    if (d->ctFont || d->pointSize <= 0.0f) return;
    if (!d->font.file) return;
    if (!d->font.file->data) {
        /* Font was loaded from cache: create the reference CTFont lazily now. */
        allocData_FontFile((iFontFile *) d->font.file);
        if (!d->font.file->data) {
            d->pointSize = 0.0f; /* permanently unavailable; skip future attempts */
            return;
        }
    }
    CTFontRef ref = (CTFontRef) (uintptr_t) d->font.file->data;
    CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(kCFAllocatorDefault,
                                                             2,
                                                             &kCFTypeDictionaryKeyCallBacks,
                                                             &kCFTypeDictionaryValueCallBacks);
    if (cascadeList) {
        CFDictionarySetValue(attrs, kCTFontCascadeListAttribute, cascadeList);
    }
    /* Point size is in pixels. Optical size and tracking must use the size in points. */ {
        const iWindow *win = get_Window();
        const CGFloat opticalSize =
            d->pointSize / (win && win->pixelRatio > 0.0f ? win->pixelRatio : 1.0f);
        CFNumberRef num = CFNumberCreate(kCFAllocatorDefault, kCFNumberCGFloatType, &opticalSize);
        CFDictionarySetValue(attrs, kCTFontOpticalSizeAttribute, num);
        CFRelease(num);
    }
    CTFontDescriptorRef desc = CTFontDescriptorCreateWithAttributes(attrs);
    CFRelease(attrs);
    d->ctFont = CTFontCreateCopyWithAttributes(ref, (CGFloat) d->pointSize, NULL, desc);
    CFRelease(desc);
}

static void deinit_AppleFont_(iAppleFont *d) {
    if (d->ctFont) {
        CFRelease(d->ctFont);
        d->ctFont = NULL;
    }
}

/*----------------------------------------------------------------------------------------------*/

#define maxRunCache_AppleText_      256 /* big enough for UI label and document runs */
#define maxSfSymbolCache_AppleText_ 64

typedef struct {
    const char *name; /* static string from systemImageName_Apple() */
    float       pointSize;
    int         slotPixels;
    iColor      color;
    CGImageRef  image;
    uint32_t    lastUsed;
} iSfSymbolImage;

struct Impl_AppleText {
    iObject        object;
    iText          base;               /* public iText instance */
    iArray         fonts;              /* initialized fonts ready for use */
    int            overrideFontId;     /* always checked first for glyphs */
    iFontSpec      monoFallback;       /* copy of Iosevka spec, low priority fallback */
    iArray         fontPriorityOrder;  /* PrioMapItem[] (descending priority) */
    CFArrayRef     cascadeList;        /* retained; shared by all lazily-created CTFonts */
    float          opacity;

    /* Run cache stores CTTypesetters and UTF16-to-source mappings for recently shaped text.
       A run is keyed by (CRC of raw text, fontId, colorId). */
    iAppleTextRun *runCache[maxRunCache_AppleText_];
    uint32_t       runCacheSerial;
    iSfSymbolImage sfSymbolCache[maxSfSymbolCache_AppleText_];
    uint32_t       sfSymbolCacheSerial;
#if !defined(NDEBUG)
    /* Cache performance statistics: */
    uint32_t       cacheHits;
    uint32_t       cacheMisses;
    uint32_t       cacheEvictions; /* valid entries displaced by a new miss */
#endif
};

iLocalDef iAppleText *appleText_(iText *t) {
    /* `t is a member of the class intance, so back up to find the instance itself. */
    return (iAppleText *) ((char *) t - offsetof(iAppleText, base));
}

iLocalDef iAppleText *current_AppleText_(void) {
    return appleText_(current_Text());
}

const iAppleFont *constAppleFont_AppleText_(const iAppleText *d, int id) {
    return constAt_Array(&d->fonts, id & mask_FontId);
}

iAppleFont *appleFont_AppleText_(iAppleText *d, int id) {
    return at_Array(&d->fonts, id & mask_FontId);
}

iLocalDef iAppleFont *appleFont_Text_(int id) {
    return appleFont_AppleText_(current_AppleText_(), id);
}

CFArrayRef cascadeList_AppleText_(const iAppleText *d) {
    return d->cascadeList;
}

static void clearRunCache_AppleText_(iAppleText *);

static CFArrayRef buildCascadeList_AppleText_(iAppleText *d) {
    /* Build a cascade list (CFArrayRef of CTFontDescriptors) from user-installed FontPack fonts
       in priority order, followed by the filtered system cascade for Unicode coverage.
       System-enumerated fonts ("apple-*" IDs) are excluded from the fontpack section. */
    CFMutableArrayRef list = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
    if (get_Prefs()->colorEmoji) {
        /* System Emoji font gets top priority. */
        CTFontRef ref = CTFontCreateWithName(CFSTR("AppleColorEmoji"), 0.0, NULL);
        if (ref) {
            CTFontDescriptorRef desc = CTFontCopyFontDescriptor(ref);
            CFArrayAppendValue(list, desc);
            CFRelease(desc);
            CFRelease(ref);
        }
    }
    iConstForEach(Array, it, &d->fontPriorityOrder) {
        const iPrioMapItem *item = it.value;
        const iAppleFont   *af =
            appleFont_AppleText_(d, FONT_ID(item->fontIndex, regular_FontStyle, uiNormal_FontSize));
        if (!af || !af->font.spec || !af->font.file || !af->font.file->data) continue;
        /* Skip fonts that are not intended to participate in the cascade fallback chain. */
        if (af->font.spec->flags & ignoreAsFallback_FontSpecFlag) continue;
        CTFontRef           ref  = (CTFontRef) (uintptr_t) af->font.file->data;
        CTFontDescriptorRef desc = CTFontCopyFontDescriptor(ref);
        CFArrayAppendValue(list, desc);
        CFRelease(desc);
    }
    /* Final fallback for broad Unicode coverage. */
    CTFontRef sysFont = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 0.0, NULL);
    if (sysFont) {
        CTFontDescriptorRef desc = CTFontCopyFontDescriptor(sysFont);
        CFArrayAppendValue(list, desc);
        CFRelease(desc);
        CFRelease(sysFont);
    }
    return list;
}

CTFontRef overrideFont_AppleText_(const iAppleText *d, iChar ch, float pointSize) {
    const iBool forceMonochrome = (ch == 0x1F310 /* globe with meridians */);
    /* Widgets can temporarily disable color Emoji; see setDisableColorEmoji_Text(). */
    if (get_Prefs()->colorEmoji && !isColorEmojiDisabled_Text() && !forceMonochrome) {
        return NULL; /* cascade decides */
    }
    /* Build UTF-16 units for CTFontGetGlyphsForCharacters. */
    UniChar uChars[2];
    CGGlyph glyphs[2];
    CFIndex nUnits;
    if (ch >= 0x10000) {
        iChar tmp = ch - 0x10000;
        uChars[0] = (UniChar) (0xD800 + (tmp >> 10));
        uChars[1] = (UniChar) (0xDC00 + (tmp & 0x3FF));
        nUnits    = 2;
    }
    else {
        uChars[0] = (UniChar) ch;
        nUnits    = 1;
    }
    /* Find the highest-priority B&W auxiliary font that has a glyph for this codepoint. */
    iConstForEach(Array, it, &d->fontPriorityOrder) {
        const iPrioMapItem *item = it.value;
        const iAppleFont   *af =
            constAppleFont_AppleText_(d, FONT_ID(item->fontIndex, regular_FontStyle, uiNormal_FontSize));
        if (!af || !af->font.spec || !af->font.file || !af->font.file->data) continue;
        if (af->font.spec->flags & ignoreAsFallback_FontSpecFlag) continue;
        if (!(af->font.spec->flags & auxiliary_FontSpecFlag)) continue;
        CTFontRef ref = (CTFontRef) (uintptr_t) af->font.file->data;
        if (CTFontGetGlyphsForCharacters(ref, uChars, glyphs, nUnits) && glyphs[0] != 0) {
            return CTFontCreateCopyWithAttributes(ref, (CGFloat) pointSize, NULL, NULL);
        }
    }
    /* No B&W font has the glyph. */
    if (forceMonochrome) return NULL; /* cascade decides */
    return CTFontCreateWithName(CFSTR("AppleColorEmoji"), (CGFloat) pointSize, NULL);
}

CTFontRef overrideFontForChar_AppleText_(const iAppleText *d, iChar ch) {
    if (ch == 0x20 || d->overrideFontId < 0 ||
        (get_Prefs()->colorEmoji && !isColorEmojiDisabled_Text())) {
        return NULL;
    }
    const iAppleFont *af =
        constAppleFont_AppleText_(d, FONT_ID(d->overrideFontId, regular_FontStyle, uiNormal_FontSize));
    if (!af || !af->font.file || !af->font.file->data) {
        return NULL;
    }
    UniChar uChars[2];
    CGGlyph glyphs[2];
    CFIndex nUnits = 1;
    if (ch >= 0x10000) {
        iChar tmp = ch - 0x10000;
        uChars[0] = (UniChar) (0xD800 + (tmp >> 10));
        uChars[1] = (UniChar) (0xDC00 + (tmp & 0x3FF));
        nUnits    = 2;
    }
    else {
        uChars[0] = (UniChar) ch;
    }
    CTFontRef ref = (CTFontRef) (uintptr_t) af->font.file->data;
    if (CTFontGetGlyphsForCharacters(ref, uChars, glyphs, nUnits) && glyphs[0] != 0) {
        return ref;
    }
    return NULL;
}

static iBool isSameFont_(CTFontRef a, CTFontRef b) {
    CFStringRef na = CTFontCopyPostScriptName(a);
    CFStringRef nb = CTFontCopyPostScriptName(b);
    const iBool same = CFEqual(na, nb);
    CFRelease(na);
    CFRelease(nb);
    return same;
}

static iBool isLigature_(CTFontRef font, CFStringRef seq, const UniChar *mapped, CFIndex numMapped) {
    CGGlyph glyphs[maxEmojiSequenceUtf16_AppleText];
    if (!CTFontGetGlyphsForCharacters(font, mapped, glyphs, numMapped)) {
        return iFalse;
    }
    const void *key = kCTFontAttributeName, *value = font;
    CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, &key, &value, 1,
                                               &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    CFAttributedStringRef str  = CFAttributedStringCreate(kCFAllocatorDefault, seq, attrs);
    CTLineRef             line = CTLineCreateWithAttributedString(str);
    CFArrayRef            runs = CTLineGetGlyphRuns(line);
    iBool isLig = iFalse;
    if (CFArrayGetCount(runs) == 1) {
        CTRunRef  run     = CFArrayGetValueAtIndex(runs, 0);
        CTFontRef runFont = CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName);
        isLig = (CTRunGetGlyphCount(run) == 1 && runFont && isSameFont_(runFont, font));
    }
    CFRelease(line);
    CFRelease(str);
    CFRelease(attrs);
    return isLig;
}

CTFontRef sequenceFont_AppleText_(const iAppleText *d, const UniChar *seq, CFIndex len,
                                  float pointSize) {
    if ((get_Prefs()->colorEmoji && !isColorEmojiDisabled_Text()) ||
        len > maxEmojiSequenceUtf16_AppleText) {
        return NULL; /* cascade decides */
    }
    /* VS16 would make Core Text switch to the system Emoji font. */
    UniChar probe[maxEmojiSequenceUtf16_AppleText];
    UniChar mapped[maxEmojiSequenceUtf16_AppleText];
    CFIndex numMapped = 0;
    for (CFIndex i = 0; i < len; i++) {
        probe[i] = (seq[i] == 0xfe0f ? 0xfe0e : seq[i]);
        if (seq[i] != 0xfe0e && seq[i] != 0xfe0f) {
            mapped[numMapped++] = seq[i];
        }
    }
    CFStringRef probeStr = CFStringCreateWithCharacters(kCFAllocatorDefault, probe, len);
    CTFontRef   result   = NULL;
    iConstForEach(Array, it, &d->fontPriorityOrder) {
        const iPrioMapItem *item = it.value;
        const iAppleFont   *af =
            constAppleFont_AppleText_(d, FONT_ID(item->fontIndex, regular_FontStyle, uiNormal_FontSize));
        if (!af || !af->font.spec || !af->font.file || !af->font.file->data) continue;
        if (af->font.spec->flags & ignoreAsFallback_FontSpecFlag) continue;
        if (!(af->font.spec->flags & auxiliary_FontSpecFlag)) continue;
        CTFontRef ref = (CTFontRef) (uintptr_t) af->font.file->data;
        if (isLigature_(ref, probeStr, mapped, numMapped)) {
            result = CTFontCreateCopyWithAttributes(ref, (CGFloat) pointSize, NULL, NULL);
            break;
        }
    }
    CFRelease(probeStr);
    return result;
}

static void applyCascadeList_AppleText_(iAppleText *d) {
    /* Rebuild the cascade list and discard all existing CTFonts so they are recreated lazily
       with the updated cascade on next use. */
    if (d->cascadeList) {
        CFRelease(d->cascadeList);
    }
    d->cascadeList = buildCascadeList_AppleText_(d);
    iForEach(Array, it, &d->fonts) {
        iAppleFont *af = it.value;
        if (af->ctFont) {
            CFRelease(af->ctFont);
            af->ctFont = NULL;
        }
    }
    clearRunCache_AppleText_(d);
}

static void setupFontVariants_AppleText_(iAppleText *d, const iFontSpec *spec, int baseId,
                                         float uiSize, float textSize) {
    if (!spec) return;
    if (spec->flags & override_FontSpecFlag && d->overrideFontId < 0) {
        d->overrideFontId = baseId;
    }
    pushBack_Array(&d->fontPriorityOrder,
                   &(iPrioMapItem){ spec->priority, (uint32_t) baseId });
    for (enum iFontStyle style = 0; style < max_FontStyle; style++) {
        const iFontFile *file = spec->styles[style];
        for (enum iFontSize sizeId = 0; sizeId < max_FontSize; sizeId++) {
            const float base = (sizeId < contentRegular_FontSize ? uiSize : textSize);
            init_AppleFont_(appleFont_AppleText_(d, FONT_ID(baseId, style, sizeId)),
                           spec, file, sizeId, base * scale_FontSize(sizeId));
        }
    }
}

static void setupVariants_AppleText_(iText *base, const iFontSpec *spec, int baseId,
                                       float uiSize, float textSize) {
    setupFontVariants_AppleText_(appleText_(base), spec, baseId, uiSize, textSize);
}

static iBool hasVariant_AppleText_(iText *base, const iFontSpec *spec) {
    const iAppleText *d = appleText_(base);
    for (size_t i = 0; i < size_Array(&d->fonts); i += maxVariants_Fonts) {
        if (((const iAppleFont *) constAt_Array(&d->fonts, i))->font.spec == spec) return iTrue;
    }
    return iFalse;
}

static int allocateSlot_AppleText_(iText *base) {
    iAppleText *d = appleText_(base);
    const int fontId = (int) size_Array(&d->fonts);
    resize_Array(&d->fonts, fontId + maxVariants_Fonts);
    return fontId;
}

static void initFonts_AppleText_(iAppleText *d) {
    resize_Array(&d->fonts, auxiliary_FontId); /* pre-size for mandatory font slots */
    initFonts_Text(&d->base,
                   &d->fontPriorityOrder,
                   &d->overrideFontId,
                   &d->monoFallback,
                   NULL, NULL, /* CoreText handles color Emoji via its own cascade; see overrideFont_AppleText_() */
                   NULL,       /* system fonts are in the cascade list */
                   &(iFontInitCallbacks) {
                       .setupSpec = setupVariants_AppleText_,
                       .hasSpec   = hasVariant_AppleText_,
                       .alloc     = allocateSlot_AppleText_,
                   });
    applyCascadeList_AppleText_(d);
#if !defined (NDEBUG)
    printf("[Text] %zu font variants ready\n", size_Array(&d->fonts));
#endif
}

static void deinitFonts_AppleText_(iAppleText *d) {
    iForEach(Array, it, &d->fonts) {
        deinit_AppleFont_(it.value);
    }
    clear_Array(&d->fonts);
    if (d->cascadeList) {
        CFRelease(d->cascadeList);
        d->cascadeList = NULL;
    }
}

static void clearRunCache_AppleText_(iAppleText *d) {
    iForIndices(i, d->runCache) {
        if (d->runCache[i]) {
            delete_AppleTextRun(d->runCache[i]);
            d->runCache[i] = NULL;
        }
    }
    d->runCacheSerial = 0;
    iForIndices(i, d->sfSymbolCache) {
        if (d->sfSymbolCache[i].image) {
            CGImageRelease(d->sfSymbolCache[i].image);
        }
    }
    iZap(d->sfSymbolCache);
    d->sfSymbolCacheSerial = 0;
}

CGImageRef sfSymbolImage_AppleText_(iAppleText *d, const char *symbolName, float pointSize,
                                    iColor color, int slotPixels) {
    /* Empty slots have lastUsed=0, so they are picked first for replacement. */
    iSfSymbolImage *lru = &d->sfSymbolCache[0];
    iForIndices(i, d->sfSymbolCache) {
        iSfSymbolImage *s = &d->sfSymbolCache[i];
        if (s->image && s->name == symbolName && s->pointSize == pointSize &&
            s->slotPixels == slotPixels && equal_Color(s->color, color)) {
            s->lastUsed = ++d->sfSymbolCacheSerial;
            return CGImageRetain(s->image);
        }
        if (s->lastUsed < lru->lastUsed) {
            lru = s;
        }
    }
    CGColorRef cg  = cgColorCreate_Apple(color);
    CGImageRef img = sfSymbolCreateImage_Apple(symbolName, pointSize, cg, slotPixels);
    CGColorRelease(cg);
    if (!img) {
        return NULL;
    }
    if (lru->image) {
        CGImageRelease(lru->image);
    }
    *lru = (iSfSymbolImage){ symbolName, pointSize, slotPixels, color, CGImageRetain(img),
                             ++d->sfSymbolCacheSerial };
    return img;
}

static iAppleTextRun *maybeMakeRun_AppleText_(iAppleText *d, iRangecc text, int fontId,
                                              int colorId, int baseDir, iChar overrideChar) {
    /* Find or create a run cache entry for the given raw text, font, and base color.
       The resolved RGBA is part of the key so palette changes cause cache misses. */
    const size_t   rawLen        = (size_t) (text.end - text.start);
    const iColor   resolvedColor = get_Color(colorId & mask_ColorId);
    const iColor   themeBgColor  = current_Root() ? get_Color(tmBackground_ColorId)
                                                  : (iColor){ 0, 0, 0, 0 }; /* no theme */
    const iText   *tx            = current_Text();
    const uint32_t contextCrc    = isEmpty_String(&tx->escapeContext)
                                       ? 0
                                       : iCrc32(cstr_String(&tx->escapeContext),
                                                size_String(&tx->escapeContext));
    uint32_t       colorPacked;
    memcpy(&colorPacked, &resolvedColor, 4);
    const uint32_t hash = iCrc32(text.start, rawLen)
                          ^ (uint32_t) ((unsigned) fontId << 8)
                          ^ colorPacked;
    /* Search for an existing entry. */
    for (int i = 0; i < maxRunCache_AppleText_; i++) {
        iAppleTextRun *r = d->runCache[i];
        if (r && r->hash == hash && r->fontId == fontId && r->baseDir == baseDir &&
            r->overrideChar == overrideChar && equal_Color(r->resolvedColor, resolvedColor) && r->rawTextLen == rawLen &&
            (r->colorId & permanent_ColorId) == (colorId & permanent_ColorId) &&
            r->styleFontId == tx->baseFontId && r->styleFgColorId == tx->baseFgColorId &&
            equal_Color(r->themeBgColor, themeBgColor) && r->escapeContextCrc == contextCrc &&
            r->ansiFlags == tx->ansiFlags) {
            r->lastUsed = ++d->runCacheSerial;
#if !defined(NDEBUG)
            d->cacheHits++;
#endif
            return r;
        }
    }
    /* Find the least recently used slot. */
    int      lruSlot   = 0;
    uint32_t lruSerial = UINT32_MAX;
    for (int i = 0; i < maxRunCache_AppleText_; i++) {
        if (!d->runCache[i]) {
            lruSlot   = i;
            lruSerial = 0;
            break;
        }
        if (d->runCache[i]->lastUsed < lruSerial) {
            lruSerial = d->runCache[i]->lastUsed;
            lruSlot   = i;
        }
    }
    /* Evict the LRU entry. */
    if (d->runCache[lruSlot]) {
#if !defined(NDEBUG)
        d->cacheEvictions++;
#endif
        delete_AppleTextRun(d->runCache[lruSlot]);
        d->runCache[lruSlot] = NULL;
    }
#if !defined(NDEBUG)
    d->cacheMisses++;
    /* Print a rolling summary every 500 misses. */
    if (d->cacheMisses % 500 == 0) {
        const uint32_t total = d->cacheHits + d->cacheMisses;
        printf("[RunCache] hits=%u misses=%u evictions=%u hit-rate=%.1f%% (capacity=%d)\n",
               d->cacheHits, d->cacheMisses, d->cacheEvictions,
               total ? 100.0 * d->cacheHits / total : 0.0,
               maxRunCache_AppleText_);
    }
#endif
    /* Create a new run. */
    iAppleTextRun *r = new_AppleTextRun(
        text.start, rawLen, fontId, colorId, resolvedColor, baseDir, overrideChar, d);
    if (r) {
        r->lastUsed          = ++d->runCacheSerial;
        r->styleFontId       = tx->baseFontId;
        r->styleFgColorId    = tx->baseFgColorId;
        r->themeBgColor      = themeBgColor;
        r->escapeContextCrc  = contextCrc;
        r->ansiFlags         = tx->ansiFlags;
        d->runCache[lruSlot] = r;
    }
    return r;
}

static void drawLine_AppleText_(iAppleText *d, CTLineRef line, iAppleFont *af, iInt2 pos,
                                int color, int runMode) {
    /* Draw a CTLine into an SDL texture and render it at the given position.
       Foreground colors are baked into the bitmap via kCTForegroundColorAttributeName;
       background colors are drawn as CG fills before CTLineDraw. SDL is used only for
       the final texture copy. */
    iUnused(color, runMode);
    double ascentD, descentD, leadingD;
    double lineWidth = CTLineGetTypographicBounds(line, &ascentD, &descentD, &leadingD);
    int    w         = (int) ceilf((float) lineWidth) + 2; /* +2 avoids clipping at right edge */
    int    h         = af->font.height;
    if (w <= 0 || h <= 0) return;
    /* Allocate a pixel buffer for ARGB8888 premultiplied rasterization. */
    const size_t stride = (size_t) w * 4;
    uint32_t    *pixels = calloc(h, stride);
    if (!pixels) return;
    /* Create CGBitmapContext: ARGB premultiplied, 32-bit little-endian (=
       SDL_PIXELFORMAT_ARGB8888).
       Use sRGB (not device RGB) so that the color encoding matches the SDL render target
       on all hardware, including P3-gamut displays where device RGB would differ. */
    CGColorSpaceRef cs  = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef    ctx = CGBitmapContextCreate(
        pixels, w, h, 8, stride, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
    CGColorSpaceRelease(cs);
    if (!ctx) {
        free(pixels);
        return;
    }
    /* Enable fractional glyph positioning: glyphs are placed at their natural
       sub-pixel advances rather than being quantized to integer pixel boundaries.
       This is the CoreText equivalent of the STB backend's per-glyph subpixel variants. */
    CGContextSetShouldAntialias(ctx, true);
    CGContextSetShouldSubpixelPositionFonts(ctx, true);
    CGContextSetShouldSubpixelQuantizeFonts(ctx, false);
    CGContextSetAllowsFontSmoothing(ctx, false);
    CGContextSetShouldSmoothFonts(ctx, false);
    /* CG origin is at bottom-left (y-up). `baseline` is the distance from the top of the
       line box to the baseline; vertOffset shifts the glyph down to center it. */
    CGContextSetTextPosition(ctx, 0.0, (CGFloat) (h - af->font.baseline - af->vertOffset));
    /* Draw background color fills (before glyphs) for any runs that carry lagBgKey_. */
    CFArrayRef glyphRuns = CTLineGetGlyphRuns(line);
    CFIndex    runCount  = CFArrayGetCount(glyphRuns);
    for (CFIndex ri = 0; ri < runCount; ri++) {
        CTRunRef        ctRun = (CTRunRef) CFArrayGetValueAtIndex(glyphRuns, ri);
        CFDictionaryRef ra    = CTRunGetAttributes(ctRun);
        CGColorRef      bgCg  = (CGColorRef) CFDictionaryGetValue(ra, lagBgKey_);
        if (!bgCg) continue;
        CFRange  sr   = CTRunGetStringRange(ctRun);
        CGFloat  xOff = CTLineGetOffsetForStringIndex(line, sr.location, NULL);
        double   rW   = CTRunGetTypographicBounds(ctRun, CFRangeMake(0, 0), NULL, NULL, NULL);
        CGContextSetFillColorWithColor(ctx, bgCg);
        CGContextFillRect(ctx, CGRectMake(xOff, (CGFloat) af->vertOffset,
                                              (CGFloat) rW, (CGFloat) (h - af->vertOffset)));
    }
    /* Draw glyphs with baked-in foreground colors from kCTForegroundColorAttributeName. */
    CTLineDraw(line, ctx);
    /* Composite SF Symbol images for any runs carrying lagSfSymbolKey_. */
    if (lagSfSymbolKey_) {
        for (CFIndex ri = 0; ri < runCount; ri++) {
            CTRunRef        ctRun = (CTRunRef) CFArrayGetValueAtIndex(glyphRuns, ri);
            CFDictionaryRef ra    = CTRunGetAttributes(ctRun);
            CGImageRef      sfImg = (CGImageRef) CFDictionaryGetValue(ra, lagSfSymbolKey_);
            if (!sfImg) continue;
            CFRange sr   = CTRunGetStringRange(ctRun);
            CGFloat xOff = CTLineGetOffsetForStringIndex(line, sr.location, NULL);
            double  rW   = CTRunGetTypographicBounds(ctRun, CFRangeMake(0, 0), NULL, NULL, NULL);
            /* The CGImage was rendered at exactly (slotPixels × natural aspect ratio) pixels,
               so draw it 1:1 with no scaling. Center in the line height box to have margin
               all sides. */
            CGFloat drawW = (CGFloat) CGImageGetWidth(sfImg);
            CGFloat drawH = (CGFloat) CGImageGetHeight(sfImg);
            CGFloat drawX = xOff + floorf(((CGFloat) rW - drawW) * 0.5f);
            CGFloat drawY = floorf(((CGFloat) h - drawH) * 0.5f + 0.5f);
            CGContextDrawImage(ctx, CGRectMake(drawX, drawY, drawW, drawH), sfImg);
        }
    }
    CGContextRelease(ctx);
    /* Upload to an SDL texture and blit it. Use STREAMING access with Lock/Unlock to
       avoid breaking the Metal render encoder when a render target is active. */
    SDL_Renderer *render = get_Window()->render;
    SDL_Texture  *tex =
        SDL_CreateTexture(render, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    if (tex) {
        void *texPixels = NULL;
        int   texPitch  = 0;
        if (SDL_LockTexture(tex, NULL, &texPixels, &texPitch)) {
            for (int row = 0; row < h; row++) {
                memcpy((char *) texPixels + row * texPitch,
                       (char *) pixels    + row * (int) stride,
                       (size_t) w * 4);
            }
            SDL_UnlockTexture(tex);
        }
        /* Premultiplied-alpha blend: srcRGB is already multiplied by coverage, so
           use srcColorFactor=ONE to avoid double-multiplying. This prevents the
           heavier/darker glyph edges that SDL_BLENDMODE_BLEND would produce. */
        SDL_SetTextureBlendMode(tex, SDL_ComposeCustomBlendMode(
            SDL_BLENDFACTOR_ONE,
            SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            SDL_BLENDOPERATION_ADD,
            SDL_BLENDFACTOR_ONE,
            SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            SDL_BLENDOPERATION_ADD));
        const uint8_t alphaMod = (uint8_t) (d->opacity * 255.0f + 0.5f);
        SDL_SetTextureAlphaMod(tex, alphaMod);
        if (alphaMod < 255) {
            /* Need to pre-multiply RGB with alpha. */
            SDL_SetTextureColorMod(tex, alphaMod, alphaMod, alphaMod);
        }
        const iInt2 orig = origin_Paint;
        SDL_RenderTexture(render,
                       tex,
                       &(SDL_FRect) { 0, 0, w, h },
                       &(SDL_FRect) { pos.x + orig.x, pos.y + orig.y, w, h });
        // SDL_RenderRect(render, &(SDL_Rect) { pos.x + orig.x, pos.y + orig.y, w - 1, h - 1 }); /* debug */
        SDL_DestroyTexture(tex);
    }
    free(pixels);
}

static iChar charAt_AppleTextRun_(const iAppleTextRun *d, const char *src, CFIndex index) {
    iChar ch = 0;
    decodeBytes_MultibyteChar(src + d->utf16ToSrc[index], src + d->rawTextLen, &ch);
    return ch;
}

static CFIndex hyphenate_AppleTextRun_(const iAppleTextRun *d, const char *src, CFIndex startIdx,
                                       CFIndex breakIdx, double wrapWidth, const iWrapText *wrap) {
    /* Returns the end of a line that ends in a hyphenation break, or zero. The word that
       didn't fit may begin before `breakIdx` if it was too long for a line by itself. */
    if (breakIdx >= d->utf16Len || !isAlpha_Char(charAt_AppleTextRun_(d, src, breakIdx)) ||
        (breakIdx > 0 && charAt_AppleTextRun_(d, src, breakIdx - 1) == '\n')) {
        return 0;
    }
    CFIndex wordStart = breakIdx;
    while (wordStart > 0) {
        const iChar   prev    = charAt_AppleTextRun_(d, src, wordStart - 1);
        const CFIndex prevIdx = wordStart - (prev >= 0x10000 ? 2 : 1);
        if (!isAlpha_Char(prev)) {
            break;
        }
        if (prevIdx < startIdx) {
            return 0; /* rest of a word that was broken on the previous line */
        }
        wordStart = prevIdx;
    }
    iChar   chars[maxWordLength_Hyphenator];
    CFIndex indices[maxWordLength_Hyphenator];
    size_t  len = 0;
    CFIndex idx = wordStart;
    while (idx < d->utf16Len) {
        const iChar ch = charAt_AppleTextRun_(d, src, idx);
        if (!isAlpha_Char(ch)) {
            break;
        }
        if (len == maxWordLength_Hyphenator) {
            return 0;
        }
        indices[len] = idx;
        chars[len++] = ch;
        idx += (ch >= 0x10000 ? 2 : 1);
    }
    const char *wordEnd = src + (idx < d->utf16Len ? d->utf16ToSrc[idx] : d->rawTextLen);
    uint8_t     breaks[maxWordLength_Hyphenator];
    if (!hyphenBreaks_WrapText(wrap, chars, len, wordEnd, breaks)) {
        return 0;
    }
    CFIndex   hyphEnd = 0;
    CTLineRef line    = CTTypesetterCreateLine(d->typesetter, CFRangeMake(startIdx, idx - startIdx));
    for (size_t i = len - 1; i > 0; i--) {
        if (breaks[i] && CTLineGetOffsetForStringIndex(line, indices[i], NULL) + wrap->hyphenWidth <=
                             wrapWidth) {
            hyphEnd = indices[i];
            break;
        }
    }
    CFRelease(line);
    return hyphEnd;
}

/*----------------------------------------------------------------------------------------------*/

void run_Font(iBaseFont *d, const iRunArgs *args) {
    iAppleFont *af = (iAppleFont *) d;
    iAppleText *tx = current_AppleText_();

    const iBool isMeasure = (args->mode & modeMask_RunMode) == measure_RunMode;
    const iBool isDraw    = (args->mode & modeMask_RunMode) == draw_RunMode;

    /* Limit text to maxLen characters. */
    iRangecc text = args->text;
    if (args->maxLen > 0) {
        const char *p = text.start;
        for (size_t i = 0; i < args->maxLen && p < text.end; i++) {
            iChar ch;
            int   n = decodeBytes_MultibyteChar(p, text.end, &ch);
            if (n <= 0) break;
            p += n;
        }
        text.end = p;
    }
    if (text.start >= text.end) {
        if (args->metrics_out) {
            args->metrics_out->bounds  = init_Rect(0, 0, 0, d->height);
            args->metrics_out->advance = zero_I2();
        }
        return;
    }
#define srcPtr_(idx_) (text.start + run->utf16ToSrc[(idx_)])
    /* Get or create the CTTypesetter run from the cache. Font and color attributes are
       resolved inside the run constructor (textrun_apple.c). */
    const int fontId = fontId_Text(d) & (int) mask_FontId;
    iAppleTextRun *run = maybeMakeRun_AppleText_(
        tx,
        text,
        fontId,
        args->color | (args->mode & permanentColorFlag_RunMode ? permanent_ColorId : 0),
        iSign(args->baseDir),
        args->wrap ? args->wrap->overrideChar : 0);
    if (!run) {
        if (args->metrics_out) {
            args->metrics_out->bounds  = init_Rect(0, 0, 0, d->height);
            args->metrics_out->advance = zero_I2();
        }
        return;
    }
    /* Initialize the wrap range before starting the line loop. */
    iWrapText *wrap = args->wrap;
    if (wrap) {
        wrap->wrapRange_ = (iRangecc) { text.start, text.start };
        wrap->baseDir    = run->isBaseRTL ? -1 : +1;
    }
    const int layoutBound = (wrap ? wrap->maxWidth : args->layoutBound);

    const iBool isVisual = (args->mode & visualFlag_RunMode) != 0;

    iInt2   pos          = args->pos;
    int     totalWidth   = 0;
    int     lastLineW    = 0;
    int     lineCount    = 0;
    CFIndex startIdx     = 0;
    iBool   keepGoing    = iTrue;
    iRect   visualBounds = { zero_I2(), zero_I2() }; /* accumulated when isVisual */

    while (startIdx < run->utf16Len && keepGoing) {
        /* Determine how many UTF-16 units fit on this line.
           When there is no explicit width limit, use a very large value so that
           CTTypesetterSuggestLineBreak still honours hard newlines (\n). */
        const int    lineIndent = (lineCount == 0 && wrap ? wrap->firstLineIndent : 0);
        const double wrapWidth  = (wrap && wrap->maxWidth > 0)
                                      ? (double) (wrap->maxWidth - lineIndent)
                                      : 1e9;
        CFIndex lineLen;
        if (!wrap || wrap->mode == word_WrapTextMode) {
            lineLen = CTTypesetterSuggestLineBreak(run->typesetter, startIdx, wrapWidth);
        }
        else { /* anyCharacter_WrapTextMode */
            lineLen = CTTypesetterSuggestClusterBreak(run->typesetter, startIdx, wrapWidth);
        }
        if (lineLen <= 0) break;
        iBool isHyphenBreak = iFalse;
        if (wrap && wrap->hyphenator && wrap->mode == word_WrapTextMode && wrap->maxWidth > 0 &&
            !run->isBaseRTL) {
            const CFIndex hyphEnd = hyphenate_AppleTextRun_(
                run, text.start, startIdx, startIdx + lineLen, wrapWidth, wrap);
            if (hyphEnd > startIdx) {
                lineLen       = hyphEnd - startIdx;
                isHyphenBreak = iTrue;
            }
        }
        /* Shape the line. */
        CTLineRef line = CTTypesetterCreateLine(run->typesetter, CFRangeMake(startIdx, lineLen));
        /* Measure the line. */
        double ascentD, descentD, leadingD;
        double lineWidth = CTLineGetTypographicBounds(line, &ascentD, &descentD, &leadingD);
        lastLineW        = (int) ceilf((float) lineWidth);
        /* Create a justified version of the line when justification is requested.
           This must be used for both drawing and offset/hit queries so that
           CTLineGetOffsetForStringIndex returns positions matching the drawn glyphs. */
        CTLineRef justifiedLine = NULL;
        if (args->justify && args->layoutBound > 0) {
            justifiedLine = CTLineCreateJustifiedLine(line, 1.0, (double) args->layoutBound);
        }
        CTLineRef activeLine = justifiedLine ? justifiedLine : line;
        /* RTL lines are aligned to the right edge of the layout bounds. */
        int origin = lineIndent;
        if (run->isBaseRTL && layoutBound > 0) {
            const int activeW =
                justifiedLine
                    ? (int) ceil(CTLineGetTypographicBounds(justifiedLine, NULL, NULL, NULL))
                    : lastLineW;
            origin = layoutBound - activeW - lineIndent;
        }
        const iInt2 linePos = addX_I2(pos, origin);
        /* Visual (ink) bounds: tight glyph path box, converted to screen coords (y-down). */
        if (isVisual && args->metrics_out) {
            CGRect vb = CTLineGetBoundsWithOptions(line, kCTLineBoundsUseGlyphPathBounds);
            /* CoreText coords: origin.y = descent below baseline (negative); y increases up.
               Screen coords: y increases down, baseline at pos.y + af->font.baseline. */
            int vx = linePos.x + (int) floor(vb.origin.x);
            int vy = pos.y + af->font.baseline + af->vertOffset
                     - (int) ceil(vb.origin.y + vb.size.height);
            int vw = (int) ceil(vb.size.width);
            int vh = (int) ceil(vb.size.height);
            iRect lineVisual = init_Rect(vx, vy, vw, vh);
            visualBounds = isEmpty_Rect(visualBounds) ? lineVisual
                                                      : union_Rect(visualBounds, lineVisual);
            /* kCTLineBoundsUseGlyphPathBounds ignores CTRunDelegate inline objects (no glyph
               path for the transparent U+FFFC placeholder). Add SF Symbol rects manually. */
            if (lagSfSymbolKey_) {
                CFArrayRef sfRuns   = CTLineGetGlyphRuns(line);
                CFIndex    sfRunCnt = CFArrayGetCount(sfRuns);
                for (CFIndex ri = 0; ri < sfRunCnt; ri++) {
                    CTRunRef        sr    = (CTRunRef) CFArrayGetValueAtIndex(sfRuns, ri);
                    CFDictionaryRef ra    = CTRunGetAttributes(sr);
                    CGImageRef      sfImg = (CGImageRef) CFDictionaryGetValue(ra, lagSfSymbolKey_);
                    if (!sfImg) continue;
                    CFRange strRange = CTRunGetStringRange(sr);
                    CGFloat sx       = CTLineGetOffsetForStringIndex(line, strRange.location, NULL);
                    double  sW       = CTRunGetTypographicBounds(sr, CFRangeMake(0,0),
                                                                 NULL, NULL, NULL);
                    /* Use the actual drawn image dimensions (not the typographic slot) so the
                       visual bounds correctly reflects what is visible on screen. The draw
                       position mirrors drawLine_AppleText_: drawY = floor((h-drawH)/2) in CG
                       Y-up, which maps to screen top = pos.y + ceil((h-drawH)/2). */
                    CGFloat drawW = (CGFloat) CGImageGetWidth(sfImg);
                    CGFloat drawH = (CGFloat) CGImageGetHeight(sfImg);
                    int sfx = linePos.x + (int) floor(sx + ((CGFloat)sW - drawW) * 0.5f);
                    int sfy = pos.y + (int) ceil(((float)af->font.height - drawH) * 0.5f);
                    iRect sfRect = init_Rect(sfx, sfy, (int) ceil(drawW), (int) ceil(drawH));
                    visualBounds = isEmpty_Rect(visualBounds) ? sfRect
                                                              : union_Rect(visualBounds, sfRect);
                }
            }
        }
        /* Source text pointers for the line boundaries. */
        const CFIndex endIdx    = startIdx + lineLen;
        const char   *lineStart = srcPtr_(startIdx);
        const char   *lineEnd   = (endIdx <= run->utf16Len) ? srcPtr_(endIdx) : text.end;
        if (wrap && wrap->wrapRange_.start) {
            iTextAttrib attrib      = { .fgColorId = args->color, .isBaseRTL = run->isBaseRTL };
            wrap->isHyphenBreak_out = isHyphenBreak;
            keepGoing               = notify_WrapText(wrap, lineEnd, attrib, origin, lastLineW);
        }
        /* Position at `lineEnd` belongs to the next line, if there is one. */
        const iBool isLastLine =
            !keepGoing || endIdx >= run->utf16Len ||
            (wrap && wrap->maxLines > 0 && (size_t) lineCount + 1 >= wrap->maxLines);
        /* Draw the line (only when in draw mode). */
        if (isDraw) {
            drawLine_AppleText_(tx, activeLine, af, linePos, args->color, args->mode);
        }
        /* Hit testing: find the character at hitPoint (screen coordinate -> source pointer). */
        if (wrap && !wrap->hitChar_out && !isEqual_I2(wrap->hitPoint, zero_I2())) {
            const int lineTop    = pos.y;
            const int lineBottom = pos.y + d->height;
            if (wrap->hitPoint.y >= lineTop && wrap->hitPoint.y < lineBottom) {
                int localX = wrap->hitPoint.x - linePos.x;
                if (localX < 0) localX = 0;
                CFIndex idx =
                    CTLineGetStringIndexForPosition(activeLine, CGPointMake((CGFloat) localX, 0.0));
                /* Clamp to the line's range. */
                if (idx < startIdx) idx = startIdx;
                if (idx > endIdx) idx = endIdx;
                if (idx == endIdx && !isLastLine && endIdx > startIdx) {
                    /* Stay on this line, after the last word. */
                    const char *hit = srcPtr_(endIdx - 1);
                    while (hit > lineStart && isSpace_Char(hit[-1])) {
                        hit--;
                    }
                    wrap->hitChar_out = hit;
                }
                /* Guard against out-of-bounds access. */
                else if (idx <= run->utf16Len) {
                    wrap->hitChar_out = srcPtr_(idx);
                }
                else {
                    wrap->hitChar_out = lineEnd;
                }
                /* Normalized X position within the glyph. */
                CGFloat thisOff = CTLineGetOffsetForStringIndex(activeLine, idx, NULL);
                CGFloat nextOff = CTLineGetOffsetForStringIndex(activeLine, idx + 1, NULL);
                if (nextOff > thisOff + 0.5f) {
                    wrap->hitGlyphNormX_out = iClamp(
                        (float) (localX - thisOff) / (float) (nextOff - thisOff), 0.0f, 1.0f);
                }
            }
        }
        /* Hit testing: find the pixel advance to hitChar (source pointer -> screen offset). */
        if (wrap && wrap->hitChar && wrap->hitChar >= lineStart &&
            (wrap->hitChar < lineEnd || (isLastLine && wrap->hitChar == lineEnd))) {
            /* Scan for the UTF-16 index that corresponds to the source pointer. */
            CFIndex hitIdx = endIdx;
            for (CFIndex i = startIdx; i <= endIdx && i <= run->utf16Len; i++) {
                if (srcPtr_(i) >= wrap->hitChar) {
                    hitIdx = i;
                    break;
                }
            }
            CGFloat off          = CTLineGetOffsetForStringIndex(activeLine, hitIdx, NULL);
            wrap->hitAdvance_out =
                init_I2((int) (linePos.x - args->pos.x + off), pos.y - args->pos.y);
            wrap->hitChar        = NULL; /* mark as found */
        }
        /* Update running metrics. */
        totalWidth = iMax(totalWidth, lastLineW);
        lineCount++;
        if (justifiedLine) CFRelease(justifiedLine);
        CFRelease(line);
        startIdx += lineLen;
        pos.y += d->height;
        /* Stop when wrapping limit or max lines is reached. */
        if (wrap && wrap->maxLines > 0 && (size_t) lineCount >= wrap->maxLines) {
            break;
        }
    }
    if (args->metrics_out) {
        args->metrics_out->bounds = isVisual ? visualBounds
                                             : init_Rect(0, 0, totalWidth, lineCount * d->height);
        /* advance.x is where more text could be appended: the last line's width,
           unless the text ended with \n, in which case the cursor has jumped to
           the left edge of the next (empty) line. */
        const iBool endedWithNewline = (run->textLen > 0 &&
                                        run->text[run->textLen - 1] == '\n');
        args->metrics_out->advance =
            init_I2(endedWithNewline ? 0 : lastLineW, lineCount * d->height);
    }
#undef srcPtr_
}

void allocData_FontFile(iFontFile *d) {
    CTFontRef font = NULL;
    if (size_Block(&d->sourceData) > 0) {
        /* Create a CTFont from raw font data. */
        const void       *bytes    = constData_Block(&d->sourceData);
        size_t            sz       = size_Block(&d->sourceData);
        CGDataProviderRef provider = CGDataProviderCreateWithData(NULL, bytes, sz, NULL);
        CGFontRef         cgFont   = CGFontCreateWithDataProvider(provider);
        CGDataProviderRelease(provider);
        if (!cgFont) return;
        /* Read ascent/descent/lineGap from CGFont (in design units). */
        d->ascent  = CGFontGetAscent(cgFont);  /* positive */
        d->descent = CGFontGetDescent(cgFont); /* negative (same sign convention as stbtt) */
        d->lineGap = iMax(0, CGFontGetLeading(cgFont)); /* non-negative line gap */
        font       = CTFontCreateWithGraphicsFont(cgFont, 12.0, NULL, NULL);
        CGFontRelease(cgFont);
        /* Read usWin metrics from the OS/2 table. For example, NSLayoutManager uses these
           for the line-fragment rectangle, so they must inform our glyphScale calculation
           for us to replicate the native text layout. */
        if (font) {
            CFDataRef os2 = CTFontCopyTable(font, kCTFontTableOS2, kCTFontTableOptionNoOptions);
            if (os2 && CFDataGetLength(os2) >= 78) {
                const uint8_t *b = (const uint8_t *) CFDataGetBytePtr(os2);
                d->winAscent     = (b[74] << 8) | b[75]; /* usWinAscent  (uint16, big-endian) */
                d->winDescent    = (b[76] << 8) | b[77]; /* usWinDescent (uint16, big-endian) */
            }
            if (os2) CFRelease(os2);
        }
    }
    else if (!isEmpty_String(&d->id)) {
        /* Named system font: look up by PostScript name. */
        font = newSystemUIFont_AppleText(&d->id);
        if (!font) {
            CFStringRef psName = CFStringCreateWithCString(
                kCFAllocatorDefault, cstr_String(&d->id), kCFStringEncodingUTF8);
            font = CTFontCreateWithName(psName, 12.0, NULL);
            CFRelease(psName);
        }
        if (!font) return;
        /* Read design-unit metrics via CGFont. */
        CGFontRef cgFont = CTFontCopyGraphicsFont(font, NULL);
        if (cgFont) {
            d->ascent  = CGFontGetAscent(cgFont);
            d->descent = CGFontGetDescent(cgFont);
            d->lineGap = iMax(0, CGFontGetLeading(cgFont));
            CGFontRelease(cgFont);
        }
        else {
            /* Fallback: scale pixel metrics at 12pt to design units. */
            CGFloat upm = (CGFloat) CTFontGetUnitsPerEm(font);
            d->ascent   = (int) roundf((float) (CTFontGetAscent(font) * upm / 12.0));
            d->descent  = -(int) roundf((float) (CTFontGetDescent(font) * upm / 12.0));
            d->lineGap  = iMax(0, (int) roundf((float) (CTFontGetLeading(font) * upm / 12.0)));
        }
        /* Read usWin metrics from the OS/2 table manually. */ {
            CFDataRef os2 = CTFontCopyTable(font, kCTFontTableOS2, kCTFontTableOptionNoOptions);
            if (os2 && CFDataGetLength(os2) >= 78) {
                const uint8_t *b = (const uint8_t *) CFDataGetBytePtr(os2);
                d->winAscent     = (b[74] << 8) | b[75];
                d->winDescent    = (b[76] << 8) | b[77];
            }
            if (os2) CFRelease(os2);
        }
    }
    if (!font) return;
    /* Read the 'M' advance and convert to design units for emAdvance. */
    UniChar mChar  = 'M';
    CGGlyph mGlyph = 0;
    CTFontGetGlyphsForCharacters(font, &mChar, &mGlyph, 1);
    if (mGlyph) {
        CGSize adv = CGSizeZero;
        CTFontGetAdvancesForGlyphs(font, kCTFontOrientationDefault, &mGlyph, &adv, 1);
        CGFloat unitsPerEm = (CGFloat) CTFontGetUnitsPerEm(font);
        CGFloat pointSize  = CTFontGetSize(font);
        d->emAdvance       = (int) roundf((float) (adv.width * unitsPerEm / pointSize));
        d->unitsPerEm      = (int) unitsPerEm;
    }
    else {
        d->unitsPerEm = (int) CTFontGetUnitsPerEm(font);
        d->emAdvance  = d->unitsPerEm;
    }
    d->data = (void *) (uintptr_t) font; /* retained; released by deallocData_FontFile */
}

void deallocData_FontFile(iFontFile *d) {
    if (d->data) {
        CFRelease((CTFontRef) d->data);
        d->data = NULL;
    }
}

iBool isMonospace_FontFile(const iFontFile *d) {
    CTFontRef font = (CTFontRef) d->data;
    if (!font) return iFalse;
    UniChar chars[3]  = { 'M', 'i', '.' };
    CGGlyph glyphs[3] = { 0, 0, 0 };
    CTFontGetGlyphsForCharacters(font, chars, glyphs, 3);
    CGSize adv[3];
    CTFontGetAdvancesForGlyphs(font, kCTFontOrientationDefault, glyphs, adv, 3);
    return fabsf((float) (adv[0].width - adv[1].width)) < 0.01f &&
           fabsf((float) (adv[0].width - adv[2].width)) < 0.01f;
}

/*----------------------------------------------------------------------------------------------*/

iText *new_Text(SDL_Renderer *render, float documentFontSizeFactor) {
    if (!lagBgKey_) {
        lagBgKey_       = CFSTR("LagrangeBgColor");  /* per-run background CGColorRef */
        lagSfSymbolKey_ = CFSTR("LagrangeSfSymbol"); /* per-run SF Symbol CGImageRef */
    }
    iAppleText *d = iNew(AppleText);
    init_Text(&d->base, render, documentFontSizeFactor);
    iText *oldActive = current_Text();
    setCurrent_Text(&d->base);
    init_Array(&d->fonts, sizeof(iAppleFont));
    init_Array(&d->fontPriorityOrder, sizeof(iPrioMapItem));
    d->overrideFontId = -1;
    d->cascadeList    = NULL;
    d->opacity        = 1.0f;
    d->runCacheSerial = 0;
    iZap(d->runCache);
    iZap(d->sfSymbolCache);
    d->sfSymbolCacheSerial = 0;
    initFonts_AppleText_(d);
    setCurrent_Text(oldActive);
    return &d->base;
}

void deinit_AppleText(iAppleText *d) {
    clearRunCache_AppleText_(d);
    deinitFonts_AppleText_(d);
    deinit_Array(&d->fontPriorityOrder);
    deinit_Array(&d->fonts);
    deinit_Text(&d->base);
}

void delete_Text(iText *d) {
    deref_Object(appleText_(d));
}

void setOpacity_Text(float opacity) {
    current_AppleText_()->opacity = iClamp(opacity, 0.0f, 1.0f);
}

void resetFontsIfNeeded_Text(iText *d) {
    iAppleText *at = appleText_(d);
    if (d->needRefresh) {
        iText *oldActive = current_Text();
        setCurrent_Text(d);
        clearRunCache_AppleText_(at);
        deinitFonts_AppleText_(at);
        initFonts_AppleText_(at);
        setCurrent_Text(oldActive);
        d->needRefresh = iFalse;
    }
}

void resetFontCache_Text(iText *d) {
    iAppleText *at = appleText_(d);
    iText *oldActive = current_Text();
    setCurrent_Text(d);
    clearRunCache_AppleText_(at);
    setCurrent_Text(oldActive);
}

iBool checkMissing_Text(void) {
    /* Core Text handles missing glyphs internally via the cascade list, so the missing-glyph
       machinery is mostly a no-op here. We can assume the OS will find the glyph. */
    return iFalse;
}

iChar missing_Text(size_t index) {
    iUnused(index);
    return 0;
}

void resetMissing_Text(iText *d) {
    iUnused(d);
}

SDL_Texture *glyphCache_Text(void) {
    /* There is no separate glyph cache texture in the Core Text backend; returns NULL. */
    return NULL;
}

void cache_Text(int fontId, iRangecc text) {
    /* Pre-rendering is a no-op in the Core Text backend; runs are cached lazily. */
    iUnused(fontId, text);
}

iBaseFont *font_Text(enum iFontId id) {
    return (iBaseFont *) appleFont_Text_(id);
}

CTFontRef ctFont_Text(int fontId, int *baseline) {
    iAppleText *d  = current_AppleText_();
    iAppleFont *af = appleFont_AppleText_(d, fontId);
    ensureCtFont_AppleFont_(af, d->cascadeList);
    if (baseline) {
        *baseline = af->font.baseline + af->vertOffset; /* from the top of the line */
    }
    return af->ctFont;
}

enum iFontId fontId_Text(const void *font) {
    const iAppleFont *af = font;
    return (enum iFontId)(af - (const iAppleFont *) constData_Array(&current_AppleText_()->fonts));
}

iBaseFont *characterFont_BaseFont(iBaseFont *d, iChar ch) {
    /* Core Text handles per-character fallback internally via the cascade list.
       Return d unchanged; the cascade list ensures correct glyph selection. */
    iUnused(ch);
    return d;
}

iBool isJustifiable_BaseFont(const iBaseFont *d) {
    iUnused(d);
    return iTrue;
}

iBaseFont *sequenceFont_BaseFont(iBaseFont *d, const iChar *seq, size_t len) {
    /* See sequenceFont_AppleText_(). */
    iUnused(d, seq, len);
    return NULL;
}

iDefineClass(AppleText)
