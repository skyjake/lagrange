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

#include "escape.h"
#include "text.h"

#include <lagrange/defs.h>
#include <the_Foundation/regexp.h>

#include <stdlib.h>

static iRegExp *ansiPattern_(void) {
    static iRegExp *pattern_;
    if (!pattern_) {
        pattern_ = new_RegExp("^\x1b[[()][?]?([0-9;AB]*?)([ABCDEFGHJKSTfhilmn])", 0);
    }
    return pattern_;
}

static const char *nextArg_(const char *pos, const char *end) {
    while (pos < end && *pos != ';') {
        pos++;
    }
    return pos < end ? pos + 1 : end;
}

static iBool isColorArg_(int arg) {
    return (arg >= 30 && arg <= 49) || (arg >= 90 && arg <= 97) || (arg >= 100 && arg <= 107);
}

static void setFg_EscapeState_(iEscapeState *d, int colorId) {
    if (!d->isPermanent) {
        d->attrib.fgColorId = colorId;
        d->fgColor.a = 0;
    }
}

static void applyStyle_EscapeState_(iEscapeState *d, int arg) {
    iTextAttrib *at = &d->attrib;
    switch (arg) {
        case 1:
            at->bold    = iTrue;
            at->regular = at->light = iFalse;
            if (d->baseFgColorId == tmParagraph_ColorId) {
                setFg_EscapeState_(d, tmFirstParagraph_ColorId);
            }
            break;
        case 2:
            at->light   = iTrue;
            at->regular = at->bold = iFalse;
            break;
        case 3:
            at->italic = iTrue;
            break;
        case 10:
            at->regular = iTrue;
            at->bold = at->light = at->italic = iFalse;
            break;
        case 11:
            at->monospace = iTrue;
            setFg_EscapeState_(d, tmPreformatted_ColorId);
            break;
    }
}

static void applySgr_EscapeState_(iEscapeState *d, iRangecc args) {
    const iBool allowStyle = (d->ansiFlags & allowFontStyle_AnsiFlag) != 0;
    iTextAttrib *at = &d->attrib;
    if (isEmpty_Range(&args)) {
        args = range_CStr("0");
    }
    for (const char *pos = args.start; pos < args.end; ) {
        char     *argEnd;
        const int arg = (int) strtoul(pos, &argEnd, 10);
        if (argEnd < args.end && *argEnd != ';') {
            break; /* malformed */
        }
        const char *next = nextArg_(pos, args.end);
        if (arg == 0) {
            at->regular = at->bold = at->light = at->italic = at->monospace = iFalse;
            d->plainFontId = d->baseFontId;
            setFg_EscapeState_(d, d->baseFgColorId != none_ColorId ? d->baseFgColorId : d->colorId);
            d->fgColor.a = 0;
            d->bgColor.a = 0;
        }
        else if (arg == 1 || arg == 2 || arg == 3 || arg == 10 || arg == 11) {
            if (allowStyle) {
                applyStyle_EscapeState_(d, arg);
            }
        }
        else if (isColorArg_(arg)) {
            if (arg == 38 || arg == 48) {
                /* Extended color: 5;index or 2;r;g;b */
                const int kind = (int) strtoul(next, NULL, 10);
                next = nextArg_(next, args.end);
                for (int i = (kind == 5 ? 1 : kind == 2 ? 3 : 0); i > 0; i--) {
                    next = nextArg_(next, args.end);
                }
            }
            /* SGR 39/49 may set a transparent color, which reverts to `fgColorId`. */
            iColor fg = d->fgColor;
            iColor bg = d->bgColor;
            ansiColors_Color((iRangecc){ pos, next },
                             d->baseFgColorId,
                             none_ColorId,
                             at->bold != 0,
                             d->ansiFlags & allowFg_AnsiFlag ? &fg : NULL,
                             d->ansiFlags & allowBg_AnsiFlag ? &bg : NULL,
                             NULL);
            if (!d->isPermanent) {
                d->fgColor = fg;
                d->bgColor = bg;
            }
        }
        pos = next;
    }
}

/*----------------------------------------------------------------------------------------------*/

iBool parse_Escape(iEscape *d, const char *pos, const char *end) {
    if (pos >= end) {
        return iFalse;
    }
    if (*pos == '\v') {
        const char *code = pos + (pos + 1 < end && pos[1] == '\v' ? 2 : 1);
        d->mode  = '\v';
        d->args  = (iRangecc){ iMin(code, end), iMin(code + 1, end) }; /* empty if truncated */
        d->range = (iRangecc){ pos, d->args.end };
        return iTrue;
    }
    if (*pos == 0x1b) {
        iRegExpMatch m;
        init_RegExpMatch(&m);
        if (match_RegExp(ansiPattern_(), pos, end - pos, &m)) {
            d->range = capturedRange_RegExpMatch(&m, 0);
            d->args  = capturedRange_RegExpMatch(&m, 1);
            d->mode  = *capturedRange_RegExpMatch(&m, 2).start;
            return iTrue;
        }
    }
    return iFalse;
}

iBool isFullReset_Escape(const iEscape *d) {
    return d->mode == 'm' && (isEmpty_Range(&d->args) || equal_Rangecc(d->args, "0"));
}

iColor fgColor_Escape(int fgColorId, iColor fgColor, iColor bgColor) {
    if (fgColor.a) {
        /* Ensure legibility if only the foreground color is set. */
        return bgColor.a ? fgColor : legibleAnsiFg_Color(fgColor);
    }
    if (fgColorId == none_ColorId) {
        return (iColor){ 255, 255, 255, 255 };
    }
    return get_Color(fgColorId);
}

int font_TextAttrib(const iTextAttrib *d, int baseFontId, int plainFontId) {
    if (d->monospace) {
        return fontWithFamily_Text(baseFontId, monospace_FontId);
    }
    if (d->italic) {
        return fontWithStyle_Text(baseFontId, italic_FontStyle);
    }
    if (d->regular) {
        return fontWithStyle_Text(baseFontId, regular_FontStyle);
    }
    if (d->bold) {
        return fontWithStyle_Text(baseFontId, bold_FontStyle);
    }
    if (d->light) {
        return fontWithStyle_Text(baseFontId, light_FontStyle);
    }
    return plainFontId;
}

void removeEscapes_String(iString *d) {
    const iRangecc text = range_String(d);
    const char    *span = text.start;
    iString        out;
    init_String(&out);
    for (const char *pos = text.start; pos < text.end; pos++) {
        iEscape esc;
        if ((*pos == '\v' || *pos == 0x1b) && parse_Escape(&esc, pos, text.end)) {
            appendRange_String(&out, (iRangecc){ span, pos });
            span = esc.range.end;
            pos  = span - 1;
        }
    }
    if (span != text.start) {
        appendRange_String(&out, (iRangecc){ span, text.end });
        set_String(d, &out);
    }
    deinit_String(&out);
}

iBool hasAnsiEscapes_Rangecc(iRangecc text) {
    iEscape esc;
    for (const char *pos = text.start; pos < text.end; pos++) {
        if (*pos == 0x1b && parse_Escape(&esc, pos, text.end)) {
            return iTrue;
        }
    }
    return iFalse;
}

/*----------------------------------------------------------------------------------------------*/

void init_EscapeState(iEscapeState *d, int fontId, int colorId, int baseFontId,
                      int baseFgColorId) {
    const iText *tx = current_Text();
    iZap(*d);
    d->isPermanent      = (colorId & permanent_ColorId) != 0;
    d->colorId          = colorId & mask_ColorId;
    d->attrib.fgColorId = d->colorId;
    d->attrib.bgColorId = none_ColorId;
    d->plainFontId      = fontId;
    d->baseFontId       = baseFontId >= 0 ? baseFontId : fontId;
    d->baseFgColorId    = baseFgColorId;
    d->ansiFlags        = tx->ansiFlags;
    /* Styling carried over from preceding text. */
    const iRangecc ctx = range_String(&tx->escapeContext);
    iEscape    esc;
    for (const char *pos = ctx.start; parse_Escape(&esc, pos, ctx.end); pos = esc.range.end) {
        apply_EscapeState(d, &esc);
    }
}

void apply_EscapeState(iEscapeState *d, const iEscape *esc) {
    if (esc->mode == '\v') {
        if (isEmpty_Range(&esc->args)) {
            return; /* truncated */
        }
        if (size_Range(&esc->range) == 2 && *esc->args.start == 0x24) { /* ASCII Cancel */
            setFg_EscapeState_(d, d->colorId);
            d->bgColor.a = 0;
        }
        else {
            setFg_EscapeState_(d, parseEscape_Color(esc->range.start, NULL));
        }
        return;
    }
    if (esc->mode == 'm' && d->ansiFlags) {
        applySgr_EscapeState_(d, esc->args);
    }
}
