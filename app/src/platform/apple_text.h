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

#pragma once

#include <CoreText/CoreText.h>
#include <CoreGraphics/CoreGraphics.h>

#include "render/font.h"

iDeclareType(AppleFont)
iDeclareType(AppleTextRun)
iDeclareType(FontFile)
iDeclareClass(AppleText)

#define defaultSystemGlyphScale_AppleText 0.866f   /* empirically determined */
#define maxEmojiSequenceUtf16_AppleText   64

/* Font variant (size + style) with a lazily-created CTFont. */
struct Impl_AppleFont {
    iBaseFont font;
    CTFontRef ctFont;     /* NULL until first use (lazy load) */
    float     pointSize;  /* target point size; computed at init, used when creating ctFont */
    int       vertOffset; /* pixels to shift baseline down to center glyph in line box */
};

void ensureCtFont_AppleFont_(iAppleFont *, CFArrayRef cascadeList);

/* Cached shaped text run with escape-parsed attributes. */
struct Impl_AppleTextRun {
    uint32_t        hash;         /* CRC for cache lookup */
    size_t          rawTextLen;   /* raw byte length, for cache collision check */
    int             fontId;
    int             colorId;      /* base fg color ID; used for drawing */
    iColor          resolvedColor; /* actual RGBA at creation time; part of cache key */
    int             baseDir;      /* requested paragraph direction; 0: natural */
    iChar           overrideChar; /* replaces all characters, if nonzero */
    int             styleFontId;  /* base attributes at creation time; part of cache key */
    int             styleFgColorId;
    iColor          themeBgColor; /* affects legibility of ANSI colors; part of cache key */
    uint32_t        escapeContextCrc; /* escapes from preceding text; part of cache key */
    int             ansiFlags;    /* enabled escape styling; part of cache key */
    iBool           isBaseRTL;    /* resolved paragraph direction */
    char           *text;         /* clean UTF-8 (escape-stripped); owned */
    size_t          textLen;
    CTTypesetterRef typesetter;
    size_t         *utf16ToSrc;  /* [utf16Idx] -> byte offset from rawText start; owned */
    CFIndex         utf16Len;    /* UTF-16 unit count of clean text */
    uint32_t        lastUsed;    /* LRU serial */
};

iDeclareTypeConstructionArgs(AppleTextRun,
    const char *rawText, size_t rawLen, int fontId, int colorId, iColor resolvedColor, int baseDir,
    iChar overrideChar, iAppleText *tx)

/*----------------------------------------------------------------------------------------------*/

const iAppleFont *  constAppleFont_AppleText_   (const iAppleText *, int fontId);
CFArrayRef          cascadeList_AppleText_      (const iAppleText *);
CTFontRef           overrideFont_AppleText_     (const iAppleText *, iChar ch, float pointSize);
CTFontRef           overrideFontForChar_AppleText_(const iAppleText *, iChar ch); /* not retained */
CTFontRef           sequenceFont_AppleText_     (const iAppleText *, const UniChar *seq, CFIndex len,
                                                 float pointSize); /* B&W Emoji ligature */

iAppleFont *appleFont_AppleText_        (iAppleText *, int fontId);
CGImageRef  sfSymbolImage_AppleText_    (iAppleText *, const char *symbolName, float pointSize,
                                         iColor color, int slotPixels); /* caller releases */

enum iSystemFontDesign {
    default_SystemFontDesign,
    serif_SystemFontDesign,
    rounded_SystemFontDesign,
    max_SystemFontDesign
};

void        allocData_FontFile          (iFontFile *); /* backend-implemented */
CTFontRef   newSystemUIFont_AppleText   (const iString *fontFileId); /* NULL if not a system font */
CTFontRef   ctFont_Text                 (int fontId, int *baseline); /* pixels; NULL if unavailable */
#if defined (iPlatformAppleMobile)
CTFontDescriptorRef newSystemDesignFontDescriptor_iOS(CTFontDescriptorRef, enum iSystemFontDesign);
#endif

/* Render an SF Symbol glyph as a tinted CGImage (caller must CGImageRelease).
   `slotPixels`: height of the square slot in screen pixels in which to place the glyph. */
CGImageRef  sfSymbolCreateImage_Apple   (const char *symbolName, float pointSize, CGColorRef color,
                                         int slotPixels);
CGColorRef  cgColorCreate_Apple         (iColor); /* caller must CGColorRelease */

extern CFStringRef lagBgKey_;       /* custom CFAttributedString attribute: per-run bg CGColorRef */
extern CFStringRef lagSfSymbolKey_; /* custom CFAttributedString attribute: SF Symbol CGImageRef */
