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
#include "pagedview.h"
#include "render/text.h"

static void addVisibleInlineLinksOnly_DocumentView_(void *context, const iGmRun *run) {
    addVisibleInlineLinks_DocumentView_(context, run);
}

void addVisibleInlineLinks_DocumentView_(iDocumentView *d, const iGmRun *run) {
    if (run->flags & decoration_GmRunFlag || run->mediaType || isEmpty_Range(&run->text)) {
        return;
    }
    const iRanges refs = inlineLinksIn_GmDocument(d->doc, run->text);
    if (isEmpty_Range(&refs)) {
        return;
    }
    const iRangecc escapeContext = runEscapeContext_GmDocument(d->doc, run);
    setRunTextAttributes_GmDocument(d->doc, run);
    for (size_t i = refs.start; i < refs.end; i++) {
        const iGmInlineLink *ref = inlineLink_GmDocument(d->doc, i);
        if (!ref->footnote) {
            continue;
        }
        iRangecc text = inlineLinkRange_GmDocument(d->doc, i);
        text.start = iMax(text.start, run->text.start);
        text.end   = iMin(text.end, run->text.end);
        int x0 = advanceToLoc_GmRun(run, text.start);
        int x1 = advanceToLoc_GmRun(run, text.end);
        if (x1 < x0) {
            iSwap(int, x0, x1);
        }
        const iRect textRect = { init_I2(left_Rect(run->visBounds) + x0, top_Rect(run->visBounds)),
                                 init_I2(x1 - x0, height_Rect(run->visBounds)) };
        iRect rect     = textRect;
        iInt2 framePos = textRect.pos;
        if (!isTerminal_Platform()) {
            /* The frame covers the visible glyphs, which have extra spacing in justified text.
               The framed mark is drawn separately, centered in the frame. */
            if (escapeContext.start) {
                setEscapeContext_Text((iRangecc){ escapeContext.start, text.start });
            }
            const iRect vis      = visualBounds_Text(run->font, text);
            const int   numChars = length_Rangecc(text);
            const int   natural  = measureRange_Text(run->font, text).advance.x;
            setEscapeContext_Text(escapeContext);
            iRect       ink      = vis;
            if (numChars > 1) {
                ink.size.x += (numChars - 1) * (x1 - x0 - natural) / numChars;
            }
            /* Full line height, since some marks are small (superscripts, carets). */
            rect = expanded_Rect(moved_Rect(ink, textRect.pos), init_I2(gap_Text / 2, 0));
            rect.pos.y  = top_Rect(textRect);
            rect.size.y = height_Rect(textRect);
            framePos.x = mid_Rect(rect).x - left_Rect(vis) - width_Rect(vis) / 2;
        }
        pushBack_Array(&d->visibleInlineLinks,
                       &(iVisibleInlineLink){
                           .rect       = rect,
                           .textRect   = textRect,
                           .text       = text,
                           .framePos   = framePos,
                           .inlineLink = i,
                           .linkId     = ref->linkId,
                           .isOpen     = isFootnoteOpen_GmDocument(d->doc, i),
                           .run        = run });
    }
    setRunTextAttributes_GmDocument(d->doc, NULL);
}

void updateVisibleInlineLinks_DocumentView_(iDocumentView *d) {
    /* References in view may have been resolved after the last scan. */
    if (d->visibleInlineLinksGen != inlineLinksGen_GmDocument(d->doc)) {
        clear_Array(&d->visibleInlineLinks);
        d->visibleInlineLinksGen = inlineLinksGen_GmDocument(d->doc);
        render_GmDocument(d->doc, visibleRange_DocumentView(d),
                          addVisibleInlineLinksOnly_DocumentView_, d);
    }
}

void invalidateInlineLink_DocumentView_(iDocumentView *d, size_t inlineLink) {
    iConstForEach(Array, i, &d->visibleInlineLinks) {
        const iVisibleInlineLink *vis = i.value;
        if (vis->inlineLink == inlineLink) {
            insert_PtrSet(d->invalidRuns, vis->run);
        }
    }
}

size_t findHoverInlineLink_DocumentView_(const iDocumentView *d, iInt2 docPos) {
    iConstForEach(Array, i, &d->visibleInlineLinks) {
        const iVisibleInlineLink *vis = i.value;
        if (contains_Rect(expanded_Rect(vis->rect, init_I2(gap_Text / 2, 0)), docPos)) {
            return vis->inlineLink;
        }
    }
    return iInvalidPos;
}

/*----------------------------------------------------------------------------------------------*/

void drawFootnoteFrame_DocumentView_(const iDocumentView *d, iPaint *p, const iGmRun *run,
                                     iInt2 origin, int fullWidth) {
    /* The frame extends to the edges of the view or the column. */
    iRect rect = moved_Rect(run->visBounds, origin);
    if (isPaged_DocumentView(d)) {
        const int canvasWidth = metrics_GmDocument(d->doc)->canvasWidth;
        rect.pos.x -= (canvasWidth - width_Rect(run->visBounds)) / 2;
        rect.size.x = canvasWidth;
    }
    else {
        rect.pos.x  = 0;
        rect.size.x = fullWidth;
    }
    fillRect_Paint(p, rect, tmBackgroundAltText_ColorId);
    /* A block split into columns has the lines only at its ends. */
    if (run->flags & startOfLine_GmRunFlag) {
        drawHLine_Paint(p, topLeft_Rect(rect), width_Rect(rect), tmFrameAltText_ColorId);
    }
    if (run->flags & endOfLine_GmRunFlag) {
        drawHLine_Paint(p, addY_I2(bottomLeft_Rect(rect), -1), width_Rect(rect),
                        tmFrameAltText_ColorId);
    }
}

void drawInlineLinks_DocumentView_(const iDocumentView *d, iPaint *p, const iGmRun *run,
                                   iInt2 visPos) {
    /* Open references are drawn inverted, and hovered ones with the link color. */
    const iInt2 offset = sub_I2(visPos, topLeft_Rect(run->visBounds));
    iConstForEach(Array, i, &d->visibleInlineLinks) {
        const iVisibleInlineLink *vis = i.value;
        if (vis->run != run) {
            continue;
        }
        if (vis->isOpen) {
            /* Escapes may change the font, but the inverted color stays. */
            const iRangecc ctx = runEscapeContext_GmDocument(d->doc, run);
            if (ctx.start) {
                setEscapeContext_Text((iRangecc){ ctx.start, vis->text.start });
            }
            fillRect_Paint(p, moved_Rect(vis->rect, offset), run->color);
            drawRange_Text(run->font, add_I2(vis->framePos, offset),
                           tmBackground_ColorId | permanent_ColorId, vis->text);
            setEscapeContext_Text(ctx);
        }
        else if (vis->inlineLink == d->hoverInlineLink) {
            /* The whole run is drawn again so the glyphs stay in place. */
            const iRect rect = moved_Rect(vis->textRect, offset);
            setClip_Paint(p, rect);
            fillRect_Paint(p, rect, tmBackground_ColorId);
            drawBoundRange_Text(run->font,
                                visPos,
                                drawBoundWidth_GmRun(run),
                                isJustified_GmRun(run),
                                vis->linkId ? linkColor_GmDocument(d->doc, vis->linkId,
                                                                   textHover_GmLinkPart)
                                            : tmLinkTextHover_ColorId,
                                run->text);
            unsetClip_Paint(p);
        }
    }
}
