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

/* Private declarations shared by the GmDocument sources. */

#include "gmdocument.h"
#include "color.h"
#include "documentstyle.h"

#include <the_Foundation/archive.h>
#include <the_Foundation/intset.h>
#include <the_Foundation/ptrarray.h>
#include <the_Foundation/stringarray.h>
#include <the_Foundation/stringset.h>

/* Identifiers are 16-bit, and iterated with 16-bit counters. */
#define maxLinks_GmDocument         (UINT16_MAX - 1)
#define maxPreformatted_GmDocument  (UINT16_MAX - 1)

iDeclareType(GmLink)
iDeclareTypeConstruction(GmLink)

struct Impl_GmLink {
    iString  url;        /* resolved */
    iRangecc urlRange;   /* URL in the source */
    iRangecc labelRange; /* label in the source */
    iRangecc labelIcon;  /* special icon defined in the label text */
    iRangecc textRange;  /* shown on the link line */
    iTime    when;
    int      flags;
};

iDeclareType(GmFootnote)

/* A link whose label begins with a footnote mark, or a text line that begins with one. Ranges are
   source offsets. */
struct Impl_GmFootnote {
    iGmLinkId linkId;     /* zero for a text line */
    size_t    labelStart; /* after the mark; empty if it only repeats the URL */
    size_t    labelEnd;
};

iDeclareType(GmPageBands)

struct Impl_GmPageBands {
    iRangecc header;
    iRangecc bookHeader; /* for the left page of a two-page spread */
    iRangecc rightHeader; /* for the right page of a two-page spread, if not the same as header */
    iRangecc footer;
};

iDeclareType(GmParser)
iDeclareTypeConstruction(GmParser)

struct Impl_GmParser {
    iBool    isValid;
    iBool    isPreformat;
    uint16_t preId;             /* current block while `isPreformat` */
    iRangecc line;              /* last parsed line */
    iArray  *oldPreMeta;        /* fold states from before reparsing */
    iBool    isNormalized;      /* same for the whole document */
    iBool    isLocalOrInternal; /* may refer to the user's data directory */
    iBool    hasFootnotes;      /* footnote references are looked for */

    /* Long-range layout state (for seeding the typesetter anywhere): */
    iBool  isPrevPre;    /* previous line was preformatted (for indents) */
    size_t indentPos;    /* offset of the line that enables indents */
    size_t firstTextPos; /* offset of the line that ends the first paragraph (lede) */
};

iDeclareType(GmImport)

struct Impl_GmImport {
    iBool  isValid;     /* imported with the current format and settings */
    size_t pos;         /* `origSource` has been imported up to here */
    iBool  isPreformat; /* normalization state */
};

iDeclareType(Typesetter)
iDeclareType(GmLayoutAnchor)

struct Impl_GmLayoutAnchor {
    size_t startPos; /* source offset; synchronous layout begins at this line */
    int    startTop;
    size_t pos;      /* source offset; the run with this text is kept at `top` (none: invalid) */
    int    top;
    int    bottom;   /* synchronous layout continues until here */
};

struct Impl_GmDocument {
    iObject object;

    /* Origin: */
    iString     url;        /* for resolving relative links */
    iString     localHost;
    iString     themeUrl;   /* remote source of a book on the shelf, if any */
    iString     archiveUrl; /* local Gempub containing the page, if any */
    iArchive *  archive;    /* open while images are being loaded from it */
    iScopeKey   scopeKey;
    iDocPrefs   docPrefs;   /* resolved for the URL and MIME type */

    /* Source: */
    enum iSourceFormat origFormat;
    enum iSourceFormat viewFormat; /* what the user prefers to see */
    enum iSourceFormat format;
    iString     origSource; /* original (unnormalized) source */
    iString     source;     /* normalized (possibly converted) source */
    iString     mimeType;
    iString     lang;       /* from the `lang` parameter of the MIME type */
    enum iTextLang textLang; /* declared or guessed CJK language */
    int         ansiEscapes;
    int         warnings;
    iGmImport   import;
    iGmParser   parser;

    /* Content: */
    iPtrArray   links;
    iStringSet *openURLs;   /* currently open URLs for highlighting links */
    iMedia *    media;
    iString     title;      /* the first top-level title */
    iString     fixedTitle; /* used instead of headings, if set */
    iArray      headings;
    iArray      preMeta;    /* metadata about preformatted blocks */

    /* Footnotes: */
    iArray      footnotes;   /* GmFootnotes in source order */
    iArray      inlineLinks; /* GmInlineLinks in source order */
    iSortedArray *pendingInlineLinks; /* unresolved references by number */
    uint32_t    inlineLinksGen;
    iIntSet     openFootnotes; /* source offsets of the references whose block is open */
    int         footnoteWidth; /* layout width and fonts of the open footnotes */
    uint32_t    footnoteFontKey;

    /* Book: */
    iString     bookTitle;    /* shown in the page header */
    iString     chapterTitle; /* level 1 heading in effect where the document begins */
    iString     partTitle;    /* level 1 heading, if the chapter title is a lower level one */
    int         chapter;      /* position in a book, shown in the page footer; zero if none */
    int         numChapters;
    iGmLinkId   coverImage;   /* link shown only as its image */

    /* Layout: */
    iInt2       size;
    int         contentWidth;       /* some runs may extend past the requested width */
    iGmDocumentMetrics metrics;     /* in effect for the current layout */
    iGmDocumentMetrics requestedMetrics;
    iDocumentStyle style;           /* set up for the current layout */
    uint32_t    layoutFontKey;      /* fonts used for the current layout */
    int         wrapWidth;          /* if non-zero, overrides the line wrap width */
    int         maxLineWidth;       /* widest line of plain text; -1 if not measured */
    uint32_t    maxLineFontKey;
    int         maxRunHeight;       /* at least the height of the tallest run */
    iTypesetter *typesetter;        /* kept until the layout is finished */
    int         layoutSyncHeight;   /* the rest of the layout is done in time slices */
    iGmLayoutAnchor layoutAnchor;   /* for the next layout */
    uint32_t    layoutGen;          /* incremented when the layout is redone */
    size_t      layoutInserted;     /* total number of runs inserted at the front */
    int         layoutShift;        /* total vertical offset applied to existing runs */
    iArray      layout;             /* contents of source, laid out in document space */
    iStringArray auxText;           /* generated text (appears on page, not part of the source) */

    /* Pagination: */
    size_t      numFilledColumns; /* columns with content in a paginated layout */
    iArray      pageBands; /* GmPageBands of each page in a paginated layout */

    /* Theme: */
    uint32_t  themeSeed;
    iChar     siteIcon;
    iColor    palette[tmMax_ColorId]; /* copy of the color palette */

    struct {
        iBool enableCommandLinks : 1; /* `about:command?` only allowed on selected pages */
        iBool isSpartan : 1;
        iBool isNex : 1;
        iBool isLayoutInvalidated : 1;
        iBool isPaletteValid : 1;
        iBool isGopherMenu : 1;
        iBool isConvertedMarkdown : 1;
        iBool isCoverPage : 1;
        iBool isBookCover : 1;
        iBool isBookContents : 1;
        iBool isBookOpen : 1;
        iBool isUiTheme : 1;
        iBool isUiDialog : 1;
        iBool isDocPrefsPinned : 1;
        iBool isPageViewInverted : 1;
        iBool isTinylogEntry : 1;
        iBool isSourceFinal : 1; /* all of the source has been received */
        iBool isLayoutCaughtUp : 1; /* all of the imported source is laid out */
        iBool isAnchoredLayout : 1; /* layout began at a visible line instead of the top */
        iBool isLangGuessed : 1; /* enough of the source seen to tell if it is English */
        iBool isNotEnglish : 1; /* guessed when there is no `lang` parameter */
    } flags;
};

iLocalDef const char *lineStart_Rangecc_(iRangecc text, const char *pos) {
    while (pos > text.start && pos[-1] != '\n') {
        pos--;
    }
    return pos;
}

iLocalDef iBool nextLine_Rangecc_(iRangecc text, iRangecc *line) {
    /* Continues where the previous call left off, also after `text` has grown. */
    if (line->start && line->end + 1 >= text.end) {
        return iFalse;
    }
    return nextSplit_Rangecc(text, "\n", line);
}

/* gmdocument.c */
iBool                   isForcedMonospace_GmDocument_   (const iGmDocument *);
iBool                   isGopher_GmDocument_            (const iGmDocument *);
iBool                   shouldBeNormalized_GmDocument_  (const iGmDocument *);
enum iGmLineType        lineType_GmDocument_            (const iGmDocument *, const iRangecc line);
void                    clearLinks_GmDocument_          (iGmDocument *);
const iString *         archiveEntryPath_GmDocument_    (const iGmDocument *, const iString *url); /* NULL if not in the book */
void                    updateOpenURLs_GmDocument_      (iGmDocument *);
void                    rebase_GmDocument_              (iGmDocument *, const iGmRebase *);

#if !defined (NDEBUG)
void                    layoutDigest_GmDocument         (const iGmDocument *, iString *out);
void                    dumpLayout_GmDocument_          (const iGmDocument *);
void                    logTiming_GmDocument_           (const iGmDocument *, const char *phase,
                                                         const iTime *start);
#endif
