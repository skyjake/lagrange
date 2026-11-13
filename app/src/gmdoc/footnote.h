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

/* Footnote links: references in the text (`[n]`, superscript digits, or `^` to `^^^`) are
   resolved to the first following link label or text line that begins with the same number or
   caret mark. An open footnote is shown in a block below the wrapped line of its reference. */

#include "impl.h"

void    resetFootnotes_GmDocument_              (iGmDocument *); /* when parsing begins */
void    addInlineLinks_GmDocument_              (iGmDocument *, iRangecc line,
                                                 enum iGmLineType type); /* text, bullet, or quote */
void    addFootnote_GmDocument_                 (iGmDocument *, iGmLinkId linkId); /* resolves earlier references */
void    dismissRewrappedFootnotes_GmDocument_   (iGmDocument *); /* before layout */
void    addFootnoteBlocks_Typesetter_           (iTypesetter *, size_t numRunsAdded);
