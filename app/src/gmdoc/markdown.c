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

#include "markdown.h"

#include <the_Foundation/regexp.h>

#include <ctype.h>

/* Link destination with an optional title, which is dropped. The URL may contain balanced
   parentheses. */
#define linkDestination_ \
    "\\(\\s*((?:[^()\\s]|\\([^()\\s]*\\))+)(?:\\s+(?:\"[^\"]*\"|'[^']*'))?\\s*\\)"

iDeclareType(PendingLink)
struct Impl_PendingLink {
    iString *url;
    iString *title;
    int      number;
};

static void replaceInlineLinks_(iString *line, const iRegExp *pattern, iArray *pendingLinks,
                                int *count) {
    /* Inline and named links become `[n]` references to the link lines that follow. */
    iRegExpMatch m;
    iString      result;
    const char  *pos = constBegin_String(line);
    init_RegExpMatch(&m);
    init_String(&result);
    while (matchString_RegExp(pattern, line, &m)) {
        appendRange_String(&result, (iRangecc){ pos, begin_RegExpMatch(&m) });
        appendRange_String(&result, capturedRange_RegExpMatch(&m, 1));
        if (!isEmpty_String(&result) && !isSpace_Char(last_String(&result))) {
            appendCStr_String(&result, " ");
        }
        appendFormat_String(&result, "[%d]", ++*count);
        const iRangecc name = capturedRange_RegExpMatch(&m, 3);
        pushBack_Array(pendingLinks, &(iPendingLink){
            .url    = !isEmpty_Range(&name) ? newFormat_String("[]%s", cstr_Rangecc(name))
                                            : captured_RegExpMatch(&m, 2),
            .title  = captured_RegExpMatch(&m, 1),
            .number = *count
        });
        pos = end_RegExpMatch(&m);
    }
    appendRange_String(&result, (iRangecc){ pos, constEnd_String(line) });
    set_String(line, &result);
    deinit_String(&result);
}

static void separateFences_(iString *source) {
    /* Fences are moved onto their own lines. One that already is keeps its info string. */
    iRegExp     *pattern = new_RegExp("^```[^`\n]*$|```", multiLine_RegExpOption);
    iRegExpMatch m;
    iString      result;
    const char  *pos = constBegin_String(source);
    const char  *end = constEnd_String(source);
    init_RegExpMatch(&m);
    init_String(&result);
    while (matchString_RegExp(pattern, source, &m)) {
        const iRangecc fence = capturedRange_RegExpMatch(&m, 0);
        appendRange_String(&result, (iRangecc){ pos, fence.start });
        if ((fence.start == constBegin_String(source) || fence.start[-1] == '\n') &&
            (fence.end == end || *fence.end == '\n')) {
            appendRange_String(&result, fence);
        }
        else {
            appendCStr_String(&result, "\n```\n");
        }
        pos = fence.end;
    }
    appendRange_String(&result, (iRangecc){ pos, end });
    set_String(source, &result);
    deinit_String(&result);
    iRelease(pattern);
}

static void flushPendingLinks_(iArray *links, const iString *source, iString *out) {
    iRegExp *namePattern =
        new_RegExp("^[ \t]{0,3}\\[([^]\n]+)\\]:[ \t]*(\\S+)", multiLine_RegExpOption);
    if (!endsWith_String(out, "\n")) {
        appendCStr_String(out, "\n");
    }
    iForEach(Array, i, links) {
        iPendingLink *pending = i.value;
        const char *url = cstr_String(pending->url);
        if (startsWith_CStr(url, "[]")) {
            /* Find the matching named link. */
            iRegExpMatch m;
            init_RegExpMatch(&m);
            while (matchString_RegExp(namePattern, source, &m)) {
                if (equal_Rangecc(capturedRange_RegExpMatch(&m, 1), url + 2)) {
                    url = cstrCollect_String(captured_RegExpMatch(&m, 2));
                    break;
                }
            }
        }
        appendFormat_String(out, "\n=> %s [%d] %s", url, pending->number, cstr_String(pending->title));
        delete_String(pending->url);
        delete_String(pending->title);
    }
    clear_Array(links);
    iRelease(namePattern);
}

void convertMarkdownToGemtext_GmDocument_(iGmDocument *d) {
    iAssert(d->origFormat == markdown_SourceFormat);
    /* Get rid of indented preformats. */ {
        iArray        *pendingLinks     = collectNew_Array(sizeof(iPendingLink));
        const iRegExp *imageLinkPattern = iClob(new_RegExp("\n?!\\[([^]]*)\\]" linkDestination_ "\n?", 0));
        const iRegExp *linkPattern      = iClob(new_RegExp("\\[([^]]+)\\](?:" linkDestination_ "|\\[([^]]+)\\])", 0));
        const iRegExp *standaloneLinkPattern = iClob(new_RegExp("^[\\s*_]*\\[([^]]+)\\]" linkDestination_ "[\\s*_]*$", 0));
        const iRegExp *namePattern      = iClob(new_RegExp("^\\s{0,3}\\[([^]]+)\\]:\\s*\\S+.*$", 0));
        iString result;
        init_String(&result);
        replace_String(&d->source, "&nbsp;", "\u00a0");
        separateFences_(&d->source);
        iRangecc line = iNullRange;
        iBool isPre = iFalse;
        iBool isBlock = iFalse;
        iBool isLastEmpty = iFalse;
        int   numLinks    = 0;
        while (nextSplit_Rangecc(range_String(&d->source), "\n", &line)) {
            if (!isPre && !isBlock) {
                if (startsWith_Rangecc(line, "```")) {
                    isBlock = iTrue;
                    appendCStr_String(&result, "\n");
                    appendRange_String(&result, line); /* keeps the info string */
                    continue;
                }
                if (*line.start == '#') {
                    flushPendingLinks_(pendingLinks, &d->source, &result);
                }
                if (isEmpty_Range(&line)) {
                    isLastEmpty = iTrue;
                    continue;
                }
                if (isLastEmpty) {
                    appendCStr_String(&result, "\n\n");
                }
                else if (size_Range(&line) >= 2 && isdigit(line.start[0]) &&
                         (line.start[1] == '.' ||
                          (isdigit(line.start[1]) && line.start[2] == '.'))) {
                    appendCStr_String(&result, "\n\n");
                }
                else if (endsWith_String(&result, "  ") ||
                         *line.start == '*' || *line.start == '>' || *line.start == '#' ||
                         (*line.start == '|' && endsWith_String(&result, "|"))) {
                    appendCStr_String(&result, "\n");
                }
                else {
                    appendCStr_String(&result, " ");
                }
                isLastEmpty = iFalse;
            }
            else if (isBlock) {
                iRangecc trimmed = line;
                trim_Rangecc(&trimmed);
                if (equal_Rangecc(trimmed, "```")) {
                    isBlock     = iFalse;
                    isLastEmpty = iTrue; /* the next line begins a paragraph */
                    appendCStr_String(&result, "\n```\n");
                }
                else {
                    appendCStr_String(&result, "\n");
                    appendRange_String(&result, line);
                }
                continue;
            }
            if (startsWith_Rangecc(line, "    ")) {
                line.start += 4;
                if (!isPre) {
                    while (!isEmpty_String(&result) &&
                           (last_String(&result) == ' ' || last_String(&result) == '\t')) {
                        removeEnd_String(&result, 1);
                    }
                    appendCStr_String(&result, "```\n");
                    isPre = iTrue;
                }
            }
            else if (isPre) {
                if (!endsWith_String(&result, "\n")) {
                    appendCStr_String(&result, "\n");
                }
                appendCStr_String(&result, "```\n");
                if (equal_Rangecc(line, "```")) {
                    line.start = line.end; /* don't repeat it */
                }
                isPre = iFalse;
            }
            if (isPre) {
                appendRange_String(&result, line);
                appendCStr_String(&result, "\n");
            }
            else {
                iString ln;
                initRange_String(&ln, line);
                replaceRegExp_String(&ln, namePattern, "", NULL, 0);
                replaceRegExp_String(&ln, standaloneLinkPattern, "\n=> \\2 \\1", NULL, NULL);
                replaceRegExp_String(&ln, imageLinkPattern, "\n=> \\2 \\1\n", NULL, NULL);
                replaceInlineLinks_(&ln, linkPattern, pendingLinks, &numLinks);
                replaceRegExp_String(&ln, iClob(new_RegExp("\\*\\*(.+?)\\*\\*", 0)), "\x1b[1m\\1\x1b[0m", NULL, NULL);
                replaceRegExp_String(&ln, iClob(new_RegExp("__(.+?)__", 0)), "\x1b[1m\\1\x1b[0m", NULL, NULL);
                replaceRegExp_String(&ln, iClob(new_RegExp("\\*(.+?)\\*", 0)), "\x1b[3m\\1\x1b[0m", NULL, NULL);
                replaceRegExp_String(&ln, iClob(new_RegExp("\\b_([^_]+?)_\\b", 0)), "\x1b[3m\\1\x1b[0m", NULL, NULL);
                replaceRegExp_String(&ln, iClob(new_RegExp("(?<!`)`([^`]+?)`(?!`)", 0)), "\x1b[11m\\1\x1b[0m", NULL, NULL);
                replace_String(&ln, "\\_", "_");
                append_String(&result, &ln);
                deinit_String(&ln);
            }
        }
        flushPendingLinks_(pendingLinks, &d->source, &result);
        set_String(&d->source, &result);
        deinit_String(&result);
    }
    /* Replace Markdown syntax with equivalent Gemtext, where possible. */
    replaceRegExp_String(&d->source, iClob(new_RegExp("(\\s*\n){2,}", 0)), "\n\n", NULL, NULL); /* normalize paragraph breaks */
    // printf("Converted:\n%s", cstr_String(&d->source));
    d->format = gemini_SourceFormat;
}
