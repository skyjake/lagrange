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

/* Draw-time styling escapes: internal `\v` color escapes and ANSI escape sequences. */

#include "font.h"

#include <the_Foundation/string.h>

iDeclareType(Escape)
iDeclareType(EscapeState)

struct Impl_Escape {
    iRangecc range; /* entire sequence */
    iRangecc args;  /* ANSI parameters, or the color character of a `\v` escape */
    char     mode;  /* '\v', or the final character of an ANSI sequence */
};

iBool   parse_Escape            (iEscape *, const char *pos, const char *end); /* only at `pos` */
iBool   isFullReset_Escape      (const iEscape *);

iColor  fgColor_Escape          (int fgColorId, iColor fgColor, iColor bgColor);
int     font_TextAttrib         (const iTextAttrib *, int baseFontId, int plainFontId);

void    removeEscapes_String    (iString *);
iBool   hasAnsiEscapes_Rangecc  (iRangecc);

/* Styling state that escapes modify. SGR styles are relative to the base font, and SGR 0
   restores the base color. */
struct Impl_EscapeState {
    iTextAttrib attrib;      /* style bits and fgColorId */
    iColor      fgColor;     /* a > 0: ANSI color overrides fgColorId */
    iColor      bgColor;     /* a > 0: ANSI background color */
    int         plainFontId; /* used when no style bits are set */
    int         colorId;     /* default color of the text */
    int         baseFontId;
    int         baseFgColorId;
    int         ansiFlags;
    iBool       isPermanent; /* colors are not changed */
};

void    init_EscapeState        (iEscapeState *, int fontId, int colorId, int baseFontId,
                                 int baseFgColorId); /* applies the current escape context */
void    apply_EscapeState       (iEscapeState *, const iEscape *);

iLocalDef int fontId_EscapeState(const iEscapeState *d) {
    return font_TextAttrib(&d->attrib, d->baseFontId, d->plainFontId);
}
iLocalDef iColor fgColor_EscapeState(const iEscapeState *d) {
    return fgColor_Escape(d->attrib.fgColorId, d->fgColor, d->bgColor);
}
