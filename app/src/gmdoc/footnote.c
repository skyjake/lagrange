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

#include "footnote.h"
#include "parser.h"
#include "typesetter.h"
#include "app.h"
#include "render/text.h"

/* A reference only matches a footnote of the same notation. Numbers are written as `[n]`, in
   superscript digits, or for footnotes only, as `n: ` at the start. */
enum iFootnoteNotation {
    number_FootnoteNotation,
    caret_FootnoteNotation, /* ^, ^^, ^^^ are numbered 1, 2, 3 */
};

iDeclareType(FootnoteMark)

struct Impl_FootnoteMark {
    enum iFootnoteNotation notation;
    uint32_t               number;
};

iDeclareType(PendingInlineLink)

struct Impl_PendingInlineLink {
    iFootnoteMark mark;
    size_t        index; /* in `inlineLinks` */
};

static int cmpMark_PendingInlineLink_(const void *a, const void *b) {
    const iFootnoteMark *x = &((const iPendingInlineLink *) a)->mark;
    const iFootnoteMark *y = &((const iPendingInlineLink *) b)->mark;
    const int cmp = iCmp(x->notation, y->notation);
    return cmp ? cmp : iCmp(x->number, y->number);
}

static int cmp_PendingInlineLink_(const void *a, const void *b) {
    const int cmp = cmpMark_PendingInlineLink_(a, b);
    return cmp ? cmp
               : iCmp(((const iPendingInlineLink *) a)->index,
                      ((const iPendingInlineLink *) b)->index);
}

static int superscriptDigit_Char_(iChar c) {
    switch (c) {
        case 0x2070: return 0;
        case 0xb9:   return 1;
        case 0xb2:   return 2;
        case 0xb3:   return 3;
    }
    return c >= 0x2074 && c <= 0x2079 ? (int) (c - 0x2070) : -1;
}

static const char *parseDigits_(const char *pos, const char *end, uint32_t *number_out) {
    /* One to nine decimal digits. */
    const char *start  = pos;
    uint32_t    number = 0;
    for (; pos < end && *pos >= '0' && *pos <= '9'; pos++) {
        if (pos - start == 9) {
            return NULL;
        }
        number = number * 10 + (uint32_t) (*pos - '0');
    }
    if (pos == start) {
        return NULL;
    }
    *number_out = number;
    return pos;
}

static const char *parseBracket_(const char *pos, const char *end, uint32_t *number_out) {
    pos = parseDigits_(pos + 1, end, number_out);
    return pos && pos < end && *pos == ']' ? pos + 1 : NULL;
}

static const char *parseSuperscript_(const char *pos, const char *end, uint32_t *number_out) {
    iChar ch;
    int   len     = decodeBytes_MultibyteChar(pos, end, &ch);
    const iBool isParen = (len > 0 && ch == 0x207d);
    if (isParen) {
        pos += len;
    }
    uint32_t number    = 0;
    int      numDigits = 0;
    while (pos < end && (len = decodeBytes_MultibyteChar(pos, end, &ch)) > 0) {
        const int digit = superscriptDigit_Char_(ch);
        if (digit < 0) {
            break;
        }
        if (++numDigits > 9) {
            return NULL;
        }
        number = number * 10 + (uint32_t) digit;
        pos += len;
    }
    if (numDigits == 0) {
        return NULL;
    }
    if (isParen) {
        if (pos >= end || (len = decodeBytes_MultibyteChar(pos, end, &ch)) <= 0 || ch != 0x207e) {
            return NULL;
        }
        pos += len;
    }
    *number_out = number;
    return pos;
}

static const char *parseCarets_(const char *pos, const char *end, uint32_t *number_out) {
    const char *start = pos;
    while (pos < end && *pos == '^') {
        pos++;
    }
    if (pos - start > 3) {
        return NULL;
    }
    *number_out = (uint32_t) (pos - start);
    return pos;
}

static const char *parseMark_(const char *pos, const char *end, iFootnoteMark *mark_out) {
    /* Returns the end of a footnote mark that begins at `pos`, or NULL. */
    if (pos >= end) {
        return NULL;
    }
    switch ((uint8_t) *pos) {
        case '[':
            mark_out->notation = number_FootnoteNotation;
            return parseBracket_(pos, end, &mark_out->number);
        case '^':
            mark_out->notation = caret_FootnoteNotation;
            return parseCarets_(pos, end, &mark_out->number);
        case 0xc2: /* lead bytes of the superscript digits and parens */
        case 0xe2:
            mark_out->notation = number_FootnoteNotation;
            return parseSuperscript_(pos, end, &mark_out->number);
    }
    return NULL;
}

static const char *parseFootnoteMark_(const char *pos, const char *end, iFootnoteMark *mark_out) {
    /* Footnotes may also begin with a plain number followed by a colon and a space. */
    const char *markEnd = parseMark_(pos, end, mark_out);
    if (markEnd) {
        return markEnd;
    }
    uint32_t number;
    pos = parseDigits_(pos, end, &number);
    if (!pos || end - pos < 2 || pos[0] != ':' || !isSpace_Char((uint8_t) pos[1])) {
        return NULL;
    }
    *mark_out = (iFootnoteMark){ number_FootnoteNotation, number };
    return pos + 1;
}

static const char *parseReference_(iRangecc line, const char *pos, iFootnoteMark *mark_out) {
    const char *end = parseMark_(pos, line.end, mark_out);
    if (end && mark_out->notation == caret_FootnoteNotation) {
        /* Carets are attached to the end of a word, unlike in math or emoticons. */
        iChar prev = 0, next = 0;
        if (decodePrecedingBytes_MultibyteChar(pos, line.start, &prev) <= 0 ||
            isSpace_Char(prev) || prev == '^' || prev == '_') {
            return NULL;
        }
        if (end < line.end && decodeBytes_MultibyteChar(end, line.end, &next) > 0 &&
            !isSpace_Char(next) &&
            (!isPunct_Char(next) || (next < 128 && strchr("([{-+_", (int) next)))) {
            return NULL;
        }
    }
    return end;
}

static iBool isFootnoteLabelSeparator_Char_(iChar c) {
    return isSpace_Char(c) || c == ':' || c == ';' || c == ',' || c == '.' || c == '-' ||
           c == '|' || c == 0x2013 /* en dash */ || c == 0x2014 /* em dash */;
}

static iRangecc footnoteLabel_(const char *start, const char *end) {
    /* The label follows the mark and any separators. */
    iRangecc label = { start, end };
    while (label.start < label.end) {
        iChar     ch;
        const int len = decodeBytes_MultibyteChar(label.start, label.end, &ch);
        if (len <= 0 || !isFootnoteLabelSeparator_Char_(ch)) {
            break;
        }
        label.start += len;
    }
    trimEnd_Rangecc(&label);
    return label;
}

static void registerFootnote_GmDocument_(iGmDocument *d, iFootnoteMark mark, iGmLinkId linkId,
                                         iRangecc label) {
    /* References before the footnote that are still unresolved point to it. */
    const char *srcStart = constBegin_String(&d->source);
    pushBack_Array(&d->footnotes,
                   &(iGmFootnote){ .linkId     = linkId,
                                   .labelStart = label.start - srcStart,
                                   .labelEnd   = label.end - srcStart });
    const uint32_t footnote = size_Array(&d->footnotes);
    const iRanges  pending  = locateRange_SortedArray(
        d->pendingInlineLinks, &(iPendingInlineLink){ .mark = mark }, cmpMark_PendingInlineLink_);
    if (!isEmpty_Range(&pending)) {
        for (size_t i = pending.start; i < pending.end; i++) {
            const iPendingInlineLink *p   = constAt_SortedArray(d->pendingInlineLinks, i);
            iGmInlineLink            *ref = at_Array(&d->inlineLinks, p->index);
            ref->footnote = footnote;
            ref->linkId   = linkId;
        }
        removeRange_SortedArray(d->pendingInlineLinks, pending);
        d->inlineLinksGen++;
    }
}

static int addFootnoteBlock_Typesetter_(iTypesetter *d, size_t layoutPos, int top,
                                        size_t inlineLink, uint16_t footnoteId) {
    /* Inserts the runs of a footnote block and returns its height. */
    iGmDocument          *doc     = d->doc;
    const iDocumentStyle *style   = d->style;
    const iGmInlineLink  *ref     = constAt_Array(&doc->inlineLinks, inlineLink);
    const iGmFootnote    *fn      = constAt_Array(&doc->footnotes, ref->footnote - 1);
    const char           *src     = constBegin_String(&doc->source);
    const iInt2           margin  = preRunMargin_GmDocument(doc, 0);
    const int             indent  = style->indents[text_GmLineType] * gap_Text;
    const int             bandTop = top + gap_Text;
    const int             width   =
        doc->size.x - indent - style->rightMargins[text_GmLineType] * gap_Text;
    iArray block;
    init_Array(&block, sizeof(iGmRun));
    iGmRun frame = { .flags = decoration_GmRunFlag | startOfLine_GmRunFlag |
                              endOfLine_GmRunFlag, /* both frame lines */
                     .mediaType = footnote_GmRunMediaType,
                     .mediaId   = footnoteId };
    pushBack_Array(&block, &frame);
    iGmRun run = { .mediaType = footnote_GmRunMediaType,
                   .mediaId   = footnoteId,
                   .flags     = notJustified_GmRunFlag };
    int y = bandTop + margin.y;
    if (fn->linkId) {
        /* The link is shown like a link line. */
        const iGmLink *link       = constAt_PtrArray(&doc->links, fn->linkId - 1);
        const int      linkIndent = style->indents[link_GmLineType] * gap_Text;
        run.linkId   = fn->linkId;
        run.font     = style->fonts[link_GmLineType];
        run.color    = style->colors[link_GmLineType];
        run.lineType = link_GmLineType;
        if (!d->isMono && !d->prefs->boldLinkVisited.value &&
            link->flags & visited_GmLinkFlag) {
            run.font = style->fonts[text_GmLineType];
        }
        const iGmRun icon =
            linkIcon_Typesetter_(d, &run, init_I2(0, y), style->indents[link_GmLineType]);
        pushBack_Array(&block, &icon);
        y = typesetText_Typesetter_(d, &block, &run, link->urlRange, y, linkIndent,
                                    width - (linkIndent - indent), anyCharacter_WrapTextMode);
        if (fn->labelEnd > fn->labelStart) {
            /* Same margin as between a link line and text. */
            y += iMax(style->topMargins[text_GmLineType], style->bottomMargins[link_GmLineType]) *
                 lineHeight_Text(style->fonts[text_GmLineType]) * d->prefs->lineSpacing.value;
        }
    }
    if (fn->labelEnd > fn->labelStart) {
        run.linkId   = 0;
        run.font     = style->fonts[text_GmLineType];
        run.color    = tmQuote_ColorId; /* like the alt text of a folded preformatted block */
        run.lineType = text_GmLineType;
        y = typesetText_Typesetter_(d, &block, &run,
                                    (iRangecc){ src + fn->labelStart, src + fn->labelEnd }, y,
                                    indent, width, word_WrapTextMode);
    }
    const int bandBottom = y + margin.y;
    ((iGmRun *) at_Array(&block, 0))->visBounds =
        init_Rect(0, bandTop, doc->size.x, bandBottom - bandTop);
    insertN_Array(d->layout, layoutPos, constData_Array(&block), size_Array(&block));
    deinit_Array(&block);
    return bandBottom + gap_Text - top;
}

void resetFootnotes_GmDocument_(iGmDocument *d) {
    clear_Array(&d->footnotes);
    clear_Array(&d->inlineLinks);
    if (!d->pendingInlineLinks) {
        d->pendingInlineLinks = new_SortedArray(sizeof(iPendingInlineLink), cmp_PendingInlineLink_);
    }
    clear_SortedArray(d->pendingInlineLinks);
    d->inlineLinksGen++;
}

void addInlineLinks_GmDocument_(iGmDocument *d, iRangecc line, enum iGmLineType type) {
    const char   *srcStart = constBegin_String(&d->source);
    iFootnoteMark mark;
    const char   *pos = line.start;
    const char   *prefixEnd;
    if (type == text_GmLineType && (prefixEnd = parseFootnoteMark_(line.start, line.end, &mark))) {
        /* A text line that begins with a mark is a footnote, not a reference. */
        const iRangecc label = footnoteLabel_(prefixEnd, line.end);
        if (!isEmpty_Range(&label)) {
            registerFootnote_GmDocument_(d, mark, 0, label);
        }
        pos = prefixEnd;
    }
    for (; pos < line.end; pos++) {
        const char *end = parseReference_(line, pos, &mark);
        if (end) {
            pushBack_Array(&d->inlineLinks,
                           &(iGmInlineLink){ .start = pos - srcStart, .end = end - srcStart });
            insert_SortedArray(d->pendingInlineLinks,
                               &(iPendingInlineLink){ mark, size_Array(&d->inlineLinks) - 1 });
            pos = end - 1;
        }
    }
}

void addFootnote_GmDocument_(iGmDocument *d, iGmLinkId linkId) {
    const iGmLink *link = constAt_PtrArray(&d->links, linkId - 1);
    iFootnoteMark  mark;
    const char    *prefixEnd =
        parseFootnoteMark_(link->labelRange.start, link->labelRange.end, &mark);
    if (!prefixEnd) {
        return;
    }
    iRangecc label = footnoteLabel_(prefixEnd, link->labelRange.end);
    if (equalRange_Rangecc(label, link->urlRange) ||
        equal_Rangecc(label, cstr_String(&link->url))) {
        label.start = label.end;
    }
    registerFootnote_GmDocument_(d, mark, linkId, label);
}

void dismissRewrappedFootnotes_GmDocument_(iGmDocument *d) {
    /* Open footnotes are placed on wrapped lines, which change with the width and fonts. */
    const int width = d->requestedMetrics.width;
    if (width > 0 && (width != d->footnoteWidth || fontKey_App() != d->footnoteFontKey)) {
        clear_IntSet(&d->openFootnotes);
        d->footnoteWidth   = width;
        d->footnoteFontKey = fontKey_App();
    }
}

void addFootnoteBlocks_Typesetter_(iTypesetter *d, size_t numRunsAdded) {
    /* An open footnote is shown below the wrapped line of its reference. The rest of the
       paragraph moves down. */
    iGmDocument *doc = d->doc;
    if (isEmpty_IntSet(&doc->openFootnotes)) {
        return;
    }
    for (size_t i = size_Array(d->layout) - numRunsAdded; i < size_Array(d->layout); i++) {
        const iGmRun *run  = constAt_Array(d->layout, i);
        const iRanges refs = inlineLinksIn_GmDocument(doc, run->text);
        size_t        open = iInvalidPos;
        size_t        pos  = 0;
        for (size_t j = refs.start; j < refs.end; j++) {
            if (locate_IntSet(&doc->openFootnotes, (int) inlineLink_GmDocument(doc, j)->start,
                              &pos)) {
                open = j;
                break;
            }
        }
        if (open == iInvalidPos || pos >= 2047 /* see GmRun::mediaId */ ||
            !resolveInlineLink_GmDocument_(doc, open)) {
            continue;
        }
        const int    top     = (i + 1 < size_Array(d->layout) ? top_Rect(run[1].visBounds)
                                                              : d->pos.y);
        const size_t oldSize = size_Array(d->layout);
        const int    height  = addFootnoteBlock_Typesetter_(d, i + 1, top, open, pos + 1);
        const size_t numAdded = size_Array(d->layout) - oldSize;
        for (size_t k = i + 1 + numAdded; k < size_Array(d->layout); k++) {
            iGmRun *later = at_Array(d->layout, k);
            later->visBounds.pos.y += height;
            if (!isEmpty_Rect(later->bounds)) {
                later->bounds.pos.y += height;
            }
        }
        d->pos.y += height;
        i += numAdded;
    }
}

/*----------------------------------------------------------------------------------------------*/

iBool toggleFootnote_GmDocument(iGmDocument *d, size_t inlineLink) {
    const iGmInlineLink *ref = inlineLink_GmDocument(d, inlineLink);
    if (!ref || !ref->footnote) {
        return iFalse;
    }
    if (remove_IntSet(&d->openFootnotes, (int) ref->start)) {
        return iTrue;
    }
    /* Only one block may be open below each wrapped line. */
    const iGmRun *run = findRunAtLoc_GmDocument(d, constBegin_String(&d->source) + ref->start);
    if (run) {
        const iRanges onLine = inlineLinksIn_GmDocument(d, run->text);
        for (size_t i = onLine.start; i < onLine.end; i++) {
            remove_IntSet(&d->openFootnotes, (int) inlineLink_GmDocument(d, i)->start);
        }
    }
    insert_IntSet(&d->openFootnotes, (int) ref->start);
    return iTrue;
}

iRangecc findLocInFootnote_GmDocument(const iGmDocument *d, iInt2 pos, uint16_t footnoteId) {
    if (!footnoteId) {
        /* Inside a footnote block, the location is at the end of the line above it. */
        const iGmRun *run = findRun_GmDocument(d, pos);
        if (run && footnoteId_GmRun(run)) {
            while ((run = precedingRun_GmDocument(d, run)) != NULL &&
                   (footnoteId_GmRun(run) || run->flags & decoration_GmRunFlag)) {}
            return run ? (iRangecc){ run->text.end, run->text.end } : iNullRange;
        }
        return run ? findLoc_GmRun(run, pos) : iNullRange;
    }
    /* Only the runs of the block. */
    const iGmRun *first = NULL;
    const iGmRun *hit   = NULL;
    iConstForEach(Array, i, &d->layout) {
        const iGmRun *run = i.value;
        if (footnoteId_GmRun(run) != footnoteId || run->flags & decoration_GmRunFlag) {
            if (first) {
                break; /* runs of a block are consecutive */
            }
            continue;
        }
        if (!first) {
            first = run;
        }
        /* Later runs on the same line only if the position is past their left edge. */
        if (top_Rect(run->bounds) <= pos.y &&
            (!hit || top_Rect(hit->bounds) != top_Rect(run->bounds) ||
             pos.x >= left_Rect(run->bounds))) {
            hit = run;
        }
    }
    if (!first) {
        return iNullRange;
    }
    if (!hit) {
        return (iRangecc){ first->text.start, first->text.start };
    }
    const iRangecc loc = findLoc_GmRun(hit, pos);
    return loc.start ? loc : (iRangecc){ hit->text.end, hit->text.end };
}

iRanges inlineLinksIn_GmDocument(const iGmDocument *d, iRangecc text) {
    const iRangecc src = range_String(&d->source);
    const size_t   num = size_Array(&d->inlineLinks);
    if (!num || text.start < src.start || text.start > src.end) {
        return (iRanges){ 0, 0 };
    }
    const size_t start = text.start - src.start;
    const size_t end   = text.end - src.start;
    size_t lo = 0, hi = num;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (constValue_Array(&d->inlineLinks, mid, iGmInlineLink).end <= start) {
            lo = mid + 1;
        }
        else {
            hi = mid;
        }
    }
    size_t last = lo;
    while (last < num && constValue_Array(&d->inlineLinks, last, iGmInlineLink).start < end) {
        last++;
    }
    return (iRanges){ lo, last };
}

const iGmInlineLink *inlineLink_GmDocument(const iGmDocument *d, size_t index) {
    return index < size_Array(&d->inlineLinks) ? constAt_Array(&d->inlineLinks, index) : NULL;
}

iRangecc inlineLinkRange_GmDocument(const iGmDocument *d, size_t index) {
    const iGmInlineLink *ref = inlineLink_GmDocument(d, index);
    if (!ref) {
        return iNullRange;
    }
    const char *src = constBegin_String(&d->source);
    return (iRangecc){ src + ref->start, src + ref->end };
}

iBool isFootnoteOpen_GmDocument(const iGmDocument *d, size_t inlineLink) {
    const iGmInlineLink *ref = inlineLink_GmDocument(d, inlineLink);
    return ref && contains_IntSet(&d->openFootnotes, (int) ref->start);
}

uint32_t inlineLinksGen_GmDocument(const iGmDocument *d) {
    return d->inlineLinksGen;
}
