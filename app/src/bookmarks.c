/* Copyright 2020 Jaakko Keränen <jaakko.keranen@iki.fi>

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

#include "bookmarks.h"
#include <lagrange/gmrequest.h>
#include "app.h"
#include "gmdocument.h"
#include "sync.h"

#include <lagrange/core.h>

#include <the_Foundation/file.h>
#include <the_Foundation/hash.h>
#include <the_Foundation/intset.h>
#include <the_Foundation/mutex.h>
#include <the_Foundation/path.h>
#include <the_Foundation/regexp.h>
#include <the_Foundation/stringset.h>
#include <the_Foundation/toml.h>

void init_Bookmark(iBookmark *d) {
    init_String(&d->url);
    init_String(&d->originalUrl);
    init_String(&d->title);
    init_String(&d->tags);
    init_String(&d->notes);
    init_String(&d->identity);
    iZap(d->flags);
    iZap(d->when);
    d->parentId = 0;
    d->order = 0;
}

void deinit_Bookmark(iBookmark *d) {
    deinit_String(&d->identity);
    deinit_String(&d->notes);
    deinit_String(&d->tags);
    deinit_String(&d->title);
    deinit_String(&d->originalUrl);
    deinit_String(&d->url);
}

static struct {
    const uint32_t bit;
    const char *   tag;
    iBool          isNew; /* no dotless legacy form */
    iRegExp *      pattern;
    iRegExp *      oldPattern;
}
specialTags_[] = {
    { homepage_BookmarkFlag, ".homepage" },
    { remoteSource_BookmarkFlag, ".remotesource" },
    { linkSplit_BookmarkFlag, ".linksplit" },
    { userIcon_BookmarkFlag, ".usericon" },
    { subscribed_BookmarkFlag, ".subscribed" },
    { headings_BookmarkFlag, ".headings" },
    { ignoreWeb_BookmarkFlag, ".ignoreweb" },
    { tinylog_BookmarkFlag, ".tinylog", iTrue },
    { autoDetect_BookmarkFlag, ".autodetect", iTrue },
    { pendingTitle_BookmarkFlag, ".pendingtitle", iTrue },
    { trash_BookmarkFlag, ".trash", iTrue },
    /* `remote_BookmarkFlag` not included because it's runtime only */
};

uint32_t fromSpecialTag_BookmarkFlag(const char *tagOrPrefix) {
    iForIndices(i, specialTags_) {
        if (startsWith_CStr(specialTags_[i].tag, tagOrPrefix)) {
            return specialTags_[i].bit;
        }
    }
    return 0;
}

static void updatePatterns_(size_t index) {
    if (!specialTags_[index].pattern) {
        specialTags_[index].pattern = new_RegExp(format_CStr("(?<!\\w)\\%s\\b(?!\\w)",
                                                             specialTags_[index].tag),
                                                 caseSensitive_RegExpOption); /* never released */
    }
    if (!specialTags_[index].oldPattern) {
        /* TODO: Get rid of these when compatibility with v1.9 or older is not important. */
        specialTags_[index].oldPattern =
            new_RegExp(format_CStr("\\b%s\\b", specialTags_[index].tag + 1), /* dotless */
                       caseSensitive_RegExpOption); /* never released */
    }
}

static void normalizeSpacesInTags_(iString *tags) {
    iBool wasSpace = iFalse;
    iString out;
    init_String(&out);
    for (const char *ch = constBegin_String(tags); ch != constEnd_String(tags); ch++) {
        if (*ch == ' ') {
            if (!wasSpace) {
                wasSpace = iTrue;
            }
            else {
                continue;
            }
        }
        else {
            wasSpace = iFalse;
        }
        appendData_Block(&out.chars, ch, 1);
    }
    trim_String(&out);
    set_String(tags, &out);
    deinit_String(&out);
}

static void unpackDotTags_Bookmark_(iBookmark *d) {
    iZap(d->flags);
    iForIndices(i, specialTags_) {
        updatePatterns_(i);
        iRegExpMatch m;
        init_RegExpMatch(&m);
        iBool isSet = matchString_RegExp(specialTags_[i].pattern, &d->tags, &m);
        if (!isSet && !specialTags_[i].isNew) {
            init_RegExpMatch(&m);
            isSet = matchString_RegExp(specialTags_[i].oldPattern, &d->tags, &m);
        }
        iChangeFlags(d->flags, specialTags_[i].bit, isSet);
        if (isSet) {
            remove_Block(&d->tags.chars, m.range.start, size_Range(&m.range));
        }
    }
    normalizeSpacesInTags_(&d->tags);
}

static iString *packedDotTags_Bookmark_(const iBookmark *d) {
    iString *withDot = copy_String(&d->tags);
    iForIndices(i, specialTags_) {
        if (d->flags & specialTags_[i].bit) {
            if (!isEmpty_String(withDot)) {
                appendCStr_String(withDot, " ");
            }
            appendCStr_String(withDot, specialTags_[i].tag);
        }
    }
    return withDot;
}

iDefineTypeConstruction(Bookmark)

static int cmpTimeDescending_Bookmark_(const iBookmark **a, const iBookmark **b) {
    return iCmp(seconds_Time(&(*b)->when), seconds_Time(&(*a)->when));
}

int cmpTitleAscending_Bookmark(const iBookmark **a, const iBookmark **b) {
    return cmpStringCase_String(&(*a)->title, &(*b)->title);
}

iBool filterInsideFolder_Bookmark(void *context, const iBookmark *bm) {
    if (isTrash_Bookmark(bm)) return iFalse; /* trash is not in any folder */
    return hasParent_Bookmark(bm, id_Bookmark(context));
}

static iBookmark *parent_Bookmark(const iBookmark *d) {
    /* TODO: Parent pointers should be prefetched! */
    if (d->parentId) {
        return get_Bookmarks(bookmarks_App(), d->parentId);
    }
    return NULL;
}

iBool hasParent_Bookmark(const iBookmark *d, uint32_t parentId) {
    /* TODO: Parent pointers should be prefetched! */
    while (d->parentId) {
        if (d->parentId == parentId) {
            return iTrue;
        }
        d = get_Bookmarks(bookmarks_App(), d->parentId);
    }
    return iFalse;
}

int depth_Bookmark(const iBookmark *d) {
    /* TODO: Precalculate this! */
    int depth = 0;
    for (; d->parentId; depth++) {
        d = get_Bookmarks(bookmarks_App(), d->parentId);
    }
    return depth;
}

int cmpTree_Bookmark(const iBookmark **a, const iBookmark **b) {
    const iBookmark *bm1 = *a, *bm2 = *b;
    /* Contents of a parent come after it. */
    if (hasParent_Bookmark(bm2, id_Bookmark(bm1))) {
        return -1;
    }
    if (hasParent_Bookmark(bm1, id_Bookmark(bm2))) {
        return 1;
    }
    /* Comparisons are only valid inside the same parent. */
    while (bm1->parentId != bm2->parentId) {
        int depth1 = depth_Bookmark(bm1);
        int depth2 = depth_Bookmark(bm2);
        if (depth1 != depth2) {
            /* Equalize the depth. */
            while (depth1 > depth2) {
                bm1 = parent_Bookmark(bm1);
                depth1--;
            }
            while (depth2 > depth1) {
                bm2 = parent_Bookmark(bm2);
                depth2--;
            }
            continue;
        }
        bm1 = parent_Bookmark(bm1);
        depth1--;
        bm2 = parent_Bookmark(bm2);
        depth2--;
    }
    const int cmp = iCmp(bm1->order, bm2->order);
    if (cmp) return cmp;
    return cmpStringCase_String(&bm1->title, &bm2->title);
}

/*----------------------------------------------------------------------------------------------*/

static const char *oldFileName_Bookmarks_  = "bookmarks.txt";
static const char *fileName_Bookmarks_     = "bookmarks.ini"; /* since v1.7 (TOML subset) */
static const char *tempFileName_Bookmarks_ = "bookmarks.ini.tmp";

struct Impl_Bookmarks {
    iMutex *  mtx;
    int       idEnum;
    iHash     bookmarks; /* bookmark ID is the hash key */
    uint32_t  recentFolderId; /* recently interacted with */
    iPtrArray remoteRequests;
};

iDefineTypeConstruction(Bookmarks)

static iBookmarks *current_Bookmarks_;

static const iBlock *aboutBookmarksPage_Bookmarks_(iRangecc path, iRangecc query) {
    if (equalCase_Rangecc(path, "bookmarks")) {
        return utf8_String(bookmarkListPage_Bookmarks(
            current_Bookmarks_,
            equal_Rangecc(query, "?tags")      ? listByTag_BookmarkListType
            : equal_Rangecc(query, "?created") ? listByCreationTime_BookmarkListType
                                               : listByFolder_BookmarkListType));
    }
    return NULL;
}

void init_Bookmarks(iBookmarks *d) {
    d->mtx = new_Mutex();
    d->idEnum = 0;
    init_Hash(&d->bookmarks);
    d->recentFolderId = 0;
    init_PtrArray(&d->remoteRequests);
    if (!current_Bookmarks_) {
        current_Bookmarks_ = d;
    }
    addAboutHandler_GmRequest(aboutBookmarksPage_Bookmarks_);
}

void deinit_Bookmarks(iBookmarks *d) {
    iForEach(PtrArray, i, &d->remoteRequests) {
        cancel_GmRequest(i.ptr);
        free(userData_Object(i.ptr));
        iRelease(i.ptr);
    }
    deinit_PtrArray(&d->remoteRequests);
    clear_Bookmarks(d);
    deinit_Hash(&d->bookmarks);
    delete_Mutex(d->mtx);
}

void clear_Bookmarks(iBookmarks *d) {
    lock_Mutex(d->mtx);
    iForEach(Hash, i, &d->bookmarks) {
        delete_Bookmark((iBookmark *) i.value);
    }
    clear_Hash(&d->bookmarks);
    d->idEnum = 0;
    unlock_Mutex(d->mtx);
}

static void insertId_Bookmarks_(iBookmarks *d, iBookmark *bookmark, int id) {
    bookmark->node.key = id;
    insert_Hash(&d->bookmarks, &bookmark->node);
}

static void insert_Bookmarks_(iBookmarks *d, iBookmark *bookmark) {
    lock_Mutex(d->mtx);
    insertId_Bookmarks_(d, bookmark, ++d->idEnum);
    unlock_Mutex(d->mtx);
}

static void loadOldFormat_Bookmarks(iBookmarks *d, const char *dirPath) {
    iFile *f = newCStr_File(concatPath_CStr(dirPath, oldFileName_Bookmarks_));
    if (open_File(f, readOnly_FileMode | text_FileMode)) {
        const iRangecc src = range_Block(collect_Block(readAll_File(f)));
        iRangecc line = iNullRange;
        while (nextSplit_Rangecc(src, "\n", &line)) {
            /* Skip empty lines. */ {
                iRangecc ln = line;
                trim_Rangecc(&ln);
                if (isEmpty_Range(&ln)) {
                    continue;
                }
            }
            iBookmark *bm = new_Bookmark();
            bm->icon = strtoul(line.start, NULL, 16);
            line.start += 9;
            char *endPos;
            initSeconds_Time(&bm->when, strtod(line.start, &endPos));
            line.start = skipSpace_CStr(endPos);
            setRange_String(&bm->url, line);
            /* Clean up the URL. */ {
                iUrl parts;
                init_Url(&parts, &bm->url);
                if (isEmpty_Range(&parts.path) && isEmpty_Range(&parts.query)) {
                    appendChar_String(&bm->url, '/');
                }
                stripDefaultUrlPort_String(&bm->url);
                set_String(&bm->url, canonicalUrl_String(&bm->url));
            }
            nextSplit_Rangecc(src, "\n", &line);
            setRange_String(&bm->title, line);
            nextSplit_Rangecc(src, "\n", &line);
            setRange_String(&bm->tags, line);
            unpackDotTags_Bookmark_(bm);
            insert_Bookmarks_(d, bm);
        }
    }
    iRelease(f);
}

/*----------------------------------------------------------------------------------------------*/

iDeclareType(BookmarkLoader)

struct Impl_BookmarkLoader {
    iTomlParser       *toml;
    iBookmarks        *bookmarks;
    iBookmark         *bm;
    uint32_t           loadId;
    enum iImportMethod method;
    uint32_t           baseId;
    uint32_t           dupFolderId;
    iBool              didImportDuplicates;
    iStringSet        *existing; /* keys of bookmarks already present (when importing) */
};

static const iString *importKey_Bookmark_(const iBookmark *d) {
    /* Bookmarks match if they have the same URL and identity. Trashed bookmarks only match
       other trashed bookmarks, so the trash does not hide bookmarks that are missing. */
    return collectNewFormat_String("%d %s %s",
                                   isTrash_Bookmark(d),
                                   cstr_String(&d->identity),
                                   cstrCollect_String(lower_String(&d->url)));
}

static void handleTable_BookmarkLoader_(void *context, const iString *table, iBool isStart) {
    iBookmarkLoader *d = context;
    if (isStart) {
        iAssert(!d->bm);
        iAssert(d->method != none_ImportMethod);
        d->bm = new_Bookmark();
        d->loadId = toInt_String(table) + d->baseId;
    }
    else if (d->bm) {
        /* Check if import rules. */
        if (d->existing && !isFolder_Bookmark(d->bm)) {
            const iString *key = importKey_Bookmark_(d->bm);
            if (contains_StringSet(d->existing, key)) {
                if (d->method == ifMissing_ImportMethod || isTrash_Bookmark(d->bm)) {
                    /* Already have this one. A second copy in the trash would be useless. */
                    delete_Bookmark(d->bm);
                    d->bm = NULL;
                    return;
                }
                else {
                    d->bm->parentId = d->dupFolderId;
                    d->didImportDuplicates = iTrue;
                }
            }
            else {
                insert_StringSet(d->existing, key);
            }
        }
        d->bookmarks->idEnum = iMax(d->bookmarks->idEnum, d->loadId);
        insertId_Bookmarks_(d->bookmarks, d->bm, d->loadId);
        d->bm = NULL;
    }
}

static void handleKeyValue_BookmarkLoader_(void *context, const iString *table, const iString *key,
                                           const iTomlValue *tv) {
    iBookmarkLoader *d = context;
    iBookmark *bm = d->bm;
    if (bm) {
        iUnused(table); /* it's the current one */
        if (!cmp_String(key, "url") && tv->type == string_TomlType) {
            set_String(&bm->url, canonicalUrl_String(tv->value.string));
        }
        else if (!cmp_String(key, "originalurl") && tv->type == string_TomlType) {
            set_String(&bm->originalUrl, tv->value.string);
        }
        else if (!cmp_String(key, "title") && tv->type == string_TomlType) {
            set_String(&bm->title, tv->value.string);
            trim_String(&bm->title);
        }
        else if (!cmp_String(key, "tags") && tv->type == string_TomlType) {
            set_String(&bm->tags, tv->value.string);
            unpackDotTags_Bookmark_(bm);
        }
        else if (!cmp_String(key, "notes") && tv->type == string_TomlType) {
            set_String(&bm->notes, tv->value.string);
        }
        else if (!cmp_String(key, "identity") && tv->type == string_TomlType) {
            set_String(&bm->identity, tv->value.string);
        }
        else if (!cmp_String(key, "icon") && tv->type == int64_TomlType) {
            bm->icon = (iChar) tv->value.int64;
        }
        else if (!cmp_String(key, "created") && tv->type == int64_TomlType) {
            initSeconds_Time(&bm->when, tv->value.int64);
        }
        else if (!cmp_String(key, "parent") && tv->type == int64_TomlType) {
            bm->parentId = tv->value.int64 + d->baseId;
        }
        else if (!cmp_String(key, "order") && tv->type == int64_TomlType) {
            bm->order = tv->value.int64;
        }
    }
    else if (!cmp_String(key, "recentfolder") && tv->type == int64_TomlType) {
        d->bookmarks->recentFolderId = tv->value.int64 + d->baseId;
    }
}

static void init_BookmarkLoader(iBookmarkLoader *d, iBookmarks *bookmarks) {
    d->toml = new_TomlParser();
    setHandlers_TomlParser(d->toml, handleTable_BookmarkLoader_, handleKeyValue_BookmarkLoader_, d);
    d->bookmarks = bookmarks;
    d->bm = NULL;
    d->loadId = 0;
    d->method = all_ImportMethod;
    d->baseId = bookmarks->idEnum; /* allows importing bookmarks without ID conflicts */
    d->dupFolderId = 0;
    d->didImportDuplicates = iFalse;
    d->existing = NULL;
}

static void deinit_BookmarkLoader(iBookmarkLoader *d) {
    iRelease(d->existing);
    delete_TomlParser(d->toml);
}

static int cmpId_Bookmark_(const iBookmark **a, const iBookmark **b) {
    return iCmp(id_Bookmark(*a), id_Bookmark(*b));
}

static iBool filterTrashedNonFolder_Bookmark_(void *context, const iBookmark *bm) {
    iUnused(context);
    return isTrash_Bookmark(bm) && !isFolder_Bookmark(bm);
}

static void removeDuplicateTrash_Bookmarks_(iBookmarks *d) {
    /* Cleanup for an early 2.0.x bug. */
    iStringSet *seen = new_StringSet();
    size_t numRemoved = 0;
    iConstForEach(PtrArray,
                  i,
                  list_Bookmarks(d, cmpId_Bookmark_, filterTrashedNonFolder_Bookmark_, NULL)) {
        const iBookmark *bm  = i.ptr;
        const iString   *key = collectNewFormat_String("%s %.0f %s %s",
                                                       cstr_String(importKey_Bookmark_(bm)),
                                                       seconds_Time(&bm->when),
                                                       cstr_String(&bm->notes),
                                                       cstr_String(&bm->title));
        if (contains_StringSet(seen, key)) {
            delete_Bookmark((iBookmark *) remove_Hash(&d->bookmarks, id_Bookmark(bm)));
            numRemoved++;
        }
        else {
            insert_StringSet(seen, key);
        }
    }
    iRelease(seen);
    if (numRemoved) {
        /* Saved, backed up, and synced like any other change. */
        notify_App("bookmarks.changed");
    }
}

static iBool doRemove_Bookmarks_(iBookmarks *d, uint32_t id) {
    /* Bookmarks must already be locked, and we don't check for trash. */
    iBookmark *bm = (iBookmark *) remove_Hash(&d->bookmarks, id);
    if (bm) {
        /* Remove all the contained bookmarks as well. */
        iConstForEach(PtrArray, i, list_Bookmarks(d, NULL, filterInsideFolder_Bookmark, bm)) {
            delete_Bookmark((iBookmark *) remove_Hash(&d->bookmarks, id_Bookmark(i.ptr)));
        }
        delete_Bookmark(bm);
        return iTrue;
    }
    return iFalse;
}

static void load_BookmarkLoader(iBookmarkLoader *d, iStream *stream) {
    if (d->baseId) {
        /* Build a lookup table for better performance. */
        d->existing = new_StringSet();
        iConstForEach(Hash, i, &d->bookmarks->bookmarks) {
            const iBookmark *bm = (const iBookmark *) i.value;
            if (!isFolder_Bookmark(bm)) {
                insert_StringSet(d->existing, importKey_Bookmark_(bm));
            }
        }
    }
    if (d->baseId && d->method == all_ImportMethod) {
        /* Make a folder for possible duplicate bookmarks. */
        d->dupFolderId =
            add_Bookmarks(d->bookmarks, NULL, string_Lang("import.userdata.dupfolder"), NULL, 0);
    }
    if (!parse_TomlParser(d->toml, collect_String(readString_Stream(stream)))) {
        fprintf(stderr, "[Bookmarks] syntax error in bookmarks.ini\n");
    }
    if (d->dupFolderId && !d->didImportDuplicates) {
        doRemove_Bookmarks_(d->bookmarks, d->dupFolderId);
    }
}

iDefineTypeConstructionArgs(BookmarkLoader, (iBookmarks *b), b)

/*----------------------------------------------------------------------------------------------*/

static iBool isMatchingParent_Bookmark_(void *context, const iBookmark *bm) {
    return bm->parentId == *(const uint32_t *) context;
}

void sort_Bookmarks(iBookmarks *d, uint32_t parentId, iBookmarksCompareFunc cmp) {
    lock_Mutex(d->mtx);
    iConstForEach(PtrArray, i, list_Bookmarks(d, cmp, isMatchingParent_Bookmark_, &parentId)) {
        iBookmark *bm = i.ptr;
        bm->order = index_PtrArrayConstIterator(&i) + 1;
    }
    unlock_Mutex(d->mtx);
}

static void replaceParentFolder_Bookmarks_(iBookmarks *d, uint32_t old, uint32_t new) {
    iForEach(Hash, i, &d->bookmarks) {
        iBookmark *bm = (iBookmark *) i.value;
        if (bm->parentId == old) {
            bm->parentId = new;
        }
    }
}

static void mergeFolders_BookmarkLoader(iBookmarkLoader *d) {
    if (!d->baseId) {
        /* Only merge after importing. */
        return;
    }
    iHash *hash = &d->bookmarks->bookmarks;
    iForEach(Hash, i, hash) {
        iBookmark *imported = (iBookmark *) i.value;
        if (isFolder_Bookmark(imported) && id_Bookmark(imported) > d->baseId) {
            /* If there already is a folder with a matching name, merge this one into it. */
            iForEach(Hash, j, hash) {
                iBookmark *old = (iBookmark *) j.value;
                if (isFolder_Bookmark(old) && id_Bookmark(old) <= d->baseId &&
                    equal_String(&imported->title, &old->title)) {
                    replaceParentFolder_Bookmarks_(d->bookmarks, id_Bookmark(imported), id_Bookmark(old));
                    remove_HashIterator(&i);
                    delete_Bookmark(imported);
                    break;
                }
            }
        }
    }
}

void deserialize_Bookmarks(iBookmarks *d, iStream *ins, enum iImportMethod method) {
    lock_Mutex(d->mtx);
    iBookmarkLoader loader;
    init_BookmarkLoader(&loader, d);
    loader.method = method;
    load_BookmarkLoader(&loader, ins);
    mergeFolders_BookmarkLoader(&loader);
    deinit_BookmarkLoader(&loader);
    removeDuplicateTrash_Bookmarks_(d); /* may also arrive via sync */
    unlock_Mutex(d->mtx);
}

void load_Bookmarks(iBookmarks *d, const char *dirPath) {
    clear_Bookmarks(d);
    /* Load new .ini bookmarks, if present. */
    iFile *f = iClob(newCStr_File(concatPath_CStr(dirPath, fileName_Bookmarks_)));
    if (!open_File(f, readOnly_FileMode | text_FileMode)) {
        /* As a fallback, try loading the v1.6 bookmarks file. */
        loadOldFormat_Bookmarks(d, dirPath);
        /* Old format has an implicit alphabetic sort order. */
        sort_Bookmarks(d, 0, cmpTitleAscending_Bookmark);
        return;
    }
    iBookmarkLoader loader;
    init_BookmarkLoader(&loader, d);
    load_BookmarkLoader(&loader, stream_File(f));
    deinit_BookmarkLoader(&loader);
    lock_Mutex(d->mtx);
    removeDuplicateTrash_Bookmarks_(d);
    unlock_Mutex(d->mtx);
}

void serialize_Bookmarks(const iBookmarks *d, iStream *out) {
    iString *str = collectNew_String();
    format_String(str, "recentfolder = %u\n\n", d->recentFolderId);
    writeData_Stream(out, cstr_String(str), size_String(str));
    iConstForEach(Hash, i, &d->bookmarks) {
        const iBookmark *bm = (const iBookmark *) i.value;
        if (bm->flags & remote_BookmarkFlag) {
            /* Remote bookmarks are not saved. */
            continue;
        }
        iBeginCollect();
        const iString *packedTags = collect_String(packedDotTags_Bookmark_(bm));
        format_String(str,
                      "[%d]\n"
                      "url = \"%s\"\n"
                      "title = \"%s\"\n"
                      "tags = \"%s\"\n"
                      "icon = 0x%x\n"
                      "created = %.0f  # %s\n",
                      id_Bookmark(bm),
                      cstrCollect_String(quote_String(&bm->url, iFalse)),
                      cstrCollect_String(quote_String(collect_String(trimmed_String(&bm->title)), iFalse)),
                      cstrCollect_String(quote_String(packedTags, iFalse)),
                      bm->icon,
                      seconds_Time(&bm->when),
                      cstrCollect_String(format_Time(&bm->when, "%Y-%m-%d")));
        if (!isEmpty_String(&bm->originalUrl)) {
            appendFormat_String(str, "originalurl = \"%s\"\n",
                                cstrCollect_String(quote_String(&bm->originalUrl, iFalse)));
        }
        if (!isEmpty_String(&bm->notes)) {
            appendFormat_String(str, "notes = \"%s\"\n",
                                cstrCollect_String(quote_String(&bm->notes, iFalse)));
        }
        if (!isEmpty_String(&bm->identity)) {
            appendFormat_String(str, "identity = \"%s\"\n",
                                cstrCollect_String(quote_String(&bm->identity, iFalse)));
        }
        if (bm->parentId) {
            appendFormat_String(str, "parent = %d\n", bm->parentId);
        }
        if (bm->order) {
            appendFormat_String(str, "order = %d\n", bm->order);
        }
        appendCStr_String(str, "\n");
        writeData_Stream(out, cstr_String(str), size_String(str));
        iEndCollect();
    }
}

void save_Bookmarks(const iBookmarks *d, const char *dirPath) {
    const char *tempPath = concatPath_CStr(dirPath, tempFileName_Bookmarks_);
    const char *finalPath = concatPath_CStr(dirPath, fileName_Bookmarks_);
    lock_Mutex(d->mtx);
    iFile *f = newCStr_File(tempPath);
    if (open_File(f, writeOnly_FileMode | text_FileMode)) {
        serialize_Bookmarks(d, stream_File(f));
    }
    iRelease(f);
    unlock_Mutex(d->mtx);
    commitFile_Core(finalPath, tempPath);
}

static iRangei orderRange_Bookmarks_(const iBookmarks *d) {
    iRangei ord = { 0, 0 };
    iConstForEach(Hash, i, &d->bookmarks) {
        const iBookmark *bm = (const iBookmark *) i.value;
        if (isEmpty_Range(&ord)) {
            ord.start = bm->order;
            ord.end = bm->order + 1;
        }
        else {
            ord.start = iMin(ord.start, bm->order);
            ord.end   = iMax(ord.end, bm->order + 1);
        }
    }
    return ord;
}

uint32_t add_Bookmarks(iBookmarks *d, const iString *url, const iString *title, const iString *tags,
                       iChar icon) {
    return addToFolder_Bookmarks(d, url, title, tags, icon, 0);
}

uint32_t addToFolder_Bookmarks(iBookmarks *d, const iString *url, const iString *title,
                               const iString *tags, iChar icon, uint32_t folderId) {
    lock_Mutex(d->mtx);
    iBookmark *bm = new_Bookmark();
    if (url) {
        set_String(&bm->url, canonicalUrl_String(url));
    }
    set_String(&bm->title, title);
    if (tags) {
        set_String(&bm->tags, tags);
    }
    bm->icon = icon;
    initCurrent_Time(&bm->when);
    const iRangei ord = orderRange_Bookmarks_(d);
    if (prefs_App()->addBookmarksToBottom) {
        bm->order = ord.end; /* Last in lists. */
    }
    else {
        bm->order = ord.start - 1; /* First in lists. */
    }
    bm->parentId = folderId;
    insert_Bookmarks_(d, bm);
    unlock_Mutex(d->mtx);
    return id_Bookmark(bm);
}

iBool remove_Bookmarks(iBookmarks *d, uint32_t id) {
    lock_Mutex(d->mtx);
    iAssert(isTrash_Bookmark(get_Bookmarks(d, id)));
    iBool wasRemoved = doRemove_Bookmarks_(d, id);
    unlock_Mutex(d->mtx);
    return wasRemoved;
}

static void trash_Bookmarks_(iBookmarks *d, iBookmark *bm, iBool putInTrash) {
    iChangeFlags(bm->flags, trash_BookmarkFlag, putInTrash);
    if (putInTrash) {
        bm->parentId = 0; /* now in the trash */
    }
}

iBool trash_Bookmarks(iBookmarks *d, uint32_t id, iBool putInTrash) {
    iBool ok = iFalse;
    lock_Mutex(d->mtx);
    iBookmark *bm = get_Bookmarks(d, id);
    if (bm && ~bm->flags & remote_BookmarkFlag) {
        if (putInTrash) {
            /* Trash all the contained bookmarks as well. */
            iConstForEach(PtrArray, i, list_Bookmarks(d, NULL, filterInsideFolder_Bookmark, bm)) {
                trash_Bookmarks_(d, i.ptr, iTrue);
            }
        }
        trash_Bookmarks_(d, bm, putInTrash);
        ok = iTrue;
    }
    unlock_Mutex(d->mtx);
    return ok;
}

iBool updateIcons_Bookmarks(iBookmarks *d, const iString *url, iChar icon) {
    iBool changed = iFalse;
    lock_Mutex(d->mtx);
    iForEach(Hash, i, &d->bookmarks) {
        iBookmark *bm = (iBookmark *) i.value;
        if (~bm->flags & remote_BookmarkFlag && ~bm->flags & userIcon_BookmarkFlag) {
            if (equalCase_String(&bm->url, url) && icon != bm->icon) {
                bm->icon = icon;
                changed = iTrue;
            }
        }
    }
    unlock_Mutex(d->mtx);
    return changed;
}

iBool updateUrls_Bookmark(iBookmarks *d, const iString *oldUrl, const iString *newUrl) {
    iBool changed = iFalse;
    lock_Mutex(d->mtx);
    iForEach(Hash, i, &d->bookmarks) {
        iBookmark *bm = (iBookmark *) i.value;
        if (~bm->flags & remote_BookmarkFlag) {
            if (equalCase_String(&bm->url, oldUrl)) {
                if (isEmpty_String(&bm->originalUrl)) {
                    /* Remember the URL that was originally bookmarked. */
                    set_String(&bm->originalUrl, &bm->url);
                }
                set_String(&bm->url, canonicalUrl_String(newUrl));
                changed = iTrue;
            }
        }
    }
    unlock_Mutex(d->mtx);
    return changed;
}

void reserveIds_Bookmarks(iBookmarks *d, uint32_t maxUsedId) {
    iGuardMutex(d->mtx, d->idEnum = iMax(d->idEnum, (int) maxUsedId));
}

void setRecentFolder_Bookmarks(iBookmarks *d, uint32_t folderId) {
    iBookmark *bm = get_Bookmarks(d, folderId);
    if (bm && isFolder_Bookmark(bm)) {
        d->recentFolderId = folderId;
    }
    else {
        d->recentFolderId = 0;
    }
}

iChar siteIcon_Bookmarks(const iBookmarks *d, const iString *url) {
    if (isEmpty_String(url)) {
        return 0;
    }
    const iRangecc urlRoot      = urlRoot_String(url);
    size_t         matchingSize = iInvalidSize; /* we'll pick the shortest matching */
    iChar          icon         = 0;
    lock_Mutex(d->mtx);
    iConstForEach(Hash, i, &d->bookmarks) {
        const iBookmark *bm = (const iBookmark *) i.value;
        if (bm->icon && bm->flags & userIcon_BookmarkFlag) {
            const iRangecc bmRoot = urlRoot_String(&bm->url);
            if (equalRangeCase_Rangecc(urlRoot, bmRoot)) {
                const size_t n = size_String(&bm->url);
                if (n < matchingSize) {
                    matchingSize = n;
                    icon = bm->icon;
                }
            }
        }
    }
    unlock_Mutex(d->mtx);
    return icon;
}

iBookmark *get_Bookmarks(iBookmarks *d, uint32_t id) {
    return (iBookmark *) value_Hash(&d->bookmarks, id);
}

void reorder_Bookmarks(iBookmarks *d, uint32_t id, int newOrder) {
    lock_Mutex(d->mtx);
    iForEach(Hash, i, &d->bookmarks) {
        iBookmark *bm = (iBookmark *) i.value;
        if (id_Bookmark(bm) == id) {
            bm->order = newOrder;
        }
        else if (bm->order >= newOrder) {
            bm->order++;
        }
    }
    unlock_Mutex(d->mtx);
}

iBool filterHomepage_Bookmark(void *d, const iBookmark *bm) {
    iUnused(d);
    return (bm->flags & homepage_BookmarkFlag) != 0 && !isTrash_Bookmark(bm);
}

uint32_t findUrl_Bookmarks(const iBookmarks *d, const iString *url) {
    return findUrlIdent_Bookmarks(d, url, NULL);
}

static iIntSet *newLinkIds_Bookmarks_(const iBookmarks *d, const iGmDocument *doc) {
    /* Find links that aren't already bookmarked. */
    iIntSet *linkIds = new_IntSet();
    for (size_t linkId = 1; linkId <= numLinks_GmDocument(doc); linkId++) {
        uint32_t bmid;
        if ((bmid = findUrl_Bookmarks(d, linkUrl_GmDocument(doc, linkId))) != 0) {
            const iBookmark *bm = get_Bookmarks(iConstCast(iBookmarks *, d), bmid);
            /* We can import local copies of remote bookmarks. */
            if (~bm->flags & remote_BookmarkFlag) {
                continue; /* This one is bookmarked. */
            }
        }
        insert_IntSet(linkIds, linkId);
    }
    return linkIds;
}

size_t numNewLinks_Bookmarks(const iBookmarks *d, const iGmDocument *doc) {
    iIntSet     *linkIds = newLinkIds_Bookmarks_(d, doc);
    const size_t count   = size_IntSet(linkIds);
    delete_IntSet(linkIds);
    return count;
}

size_t importLinks_Bookmarks(iBookmarks *d, const iGmDocument *doc, uint32_t intoFolder,
                             iBool withHeadings) {
    iIntSet     *linkIds = newLinkIds_Bookmarks_(d, doc);
    const size_t count   = size_IntSet(linkIds);
    if (count == 0) {
        delete_IntSet(linkIds);
        return 0;
    }
    /* We need to prepare some auxiliary bookkeeping to keep track of the folders
       that are created for each section of the page. */
    uint32_t parentId = intoFolder;
    uint32_t hierarchy[] = { intoFolder, 0, 0, 0, 0, 0 };
    const iPtrArray  *headings = headings_GmDocument(doc);
    const iGmHeading *head = isEmpty_Array(headings) ? NULL : constData_Array(headings);
    const iGmHeading *headFirst = head;
    const iGmHeading *headEnd   = isEmpty_Array(headings) ? NULL : constEnd_Array(headings);
    uint32_t *headingBookmarkIds = calloc(size_Array(headings), sizeof(uint32_t));
    /* We will create folders as we go and afterwards delete the ones that
       didn't end up containing any links. */
    iDeclareType(InfoNode);
    struct Impl_InfoNode {
        iHashNode node;
        size_t numChildren;
    };
    iHash *folderInfo = new_Hash();
    /* `linkIds` only contains the new links that need to be bookmarked. */
    iConstForEach(IntSet, j, linkIds) {
        const iGmLinkId linkId = *j.value;
        iRangecc linkRange = linkUrlRange_GmDocument(doc, linkId);
        /* Advance in the headings until we reach the one that this link is under. */
        while (withHeadings && head < headEnd && linkRange.start > head->text.start) {
            if (!headingBookmarkIds[head - headFirst]) {
                const int hlev = head->level + 1;
                parentId       = addToFolder_Bookmarks(d,
                                                 NULL,
                                                 collectNewRange_String(head->text),
                                                 NULL,
                                                 0,
                                                 hierarchy[hlev - 1]);
                hierarchy[hlev] = parentId;
                iInfoNode *info = iMalloc(InfoNode); {
                    info->node.key = parentId;
                    info->numChildren = 0;
                }
                insert_Hash(folderInfo, &info->node);
                headingBookmarkIds[head - headFirst] = parentId;
                /* Keep track of the hierarchy so we know at any time the parent
                   of each heading level. */
                for (int k = 1; k < hlev; k++) {
                    if (hierarchy[k] == 0) {
                        hierarchy[k] = parentId;
                    }
                }
                hierarchy[hlev + 1] = parentId;
                hierarchy[hlev + 2] = parentId;
            }
            head++;
        }
        addToFolder_Bookmarks(d,
                              linkUrl_GmDocument(doc, linkId),
                              collectNewRange_String(linkLabel_GmDocument(doc, linkId)),
                              NULL,
                              0x1f588 /* pin */,
                              withHeadings ? parentId : intoFolder);
        /* Count children. */
        if (withHeadings) {
            for (uint32_t pid = parentId;
                 pid && pid != intoFolder;
                 pid = get_Bookmarks(d, pid)->parentId) {
                iInfoNode *n = (iInfoNode *) value_Hash(folderInfo, pid);
                iAssert(n);
                n->numChildren++;
            }
        }
    }
    iForEach(Hash, iter, folderInfo) {
        iInfoNode *n = (iInfoNode *) iter.value;
        if (n->numChildren == 0) {
            /* This folder was not needed. */
            doRemove_Bookmarks_(d, n->node.key);
        }
        free(remove_HashIterator(&iter));
    }
    delete_Hash(folderInfo);
    free(headingBookmarkIds);
    delete_IntSet(linkIds);
    return count;
}

size_t numTrash_Bookmarks(const iBookmarks *d) {
    size_t n = 0;
    lock_Mutex(d->mtx);
    iConstForEach(Hash, i, &d->bookmarks) {
        const iBookmark *bm = (const iBookmark *) i.value;
        if (isTrash_Bookmark(bm)) n++;
    }
    unlock_Mutex(d->mtx);
    return n;
}

/*----------------------------------------------------------------------------------------------*/

iDeclareType(MatchUrlArgs)

struct Impl_MatchUrlArgs {
    const iString *url;
    const iString *identityFp;
};

static iBool matchUrlAndIdent_(iMatchUrlArgs *args, const iBookmark *bm) {
    /* Bookmark URLs are stored in canonical form. */
    if (cmpStringSc_String(args->url, &bm->url, &iCaseInsensitiveFast) == 0 &&
        !isTrash_Bookmark(bm)) {
        if ((args->identityFp == NULL && isEmpty_String(&bm->identity)) ||
            (args->identityFp && equal_String(args->identityFp, &bm->identity))) {
            return iTrue;
        }
    }
    return iFalse;
}

uint32_t findUrlIdent_Bookmarks(const iBookmarks *d, const iString *url, const iString *identFp) {
    iMatchUrlArgs args = { .url = canonicalUrl_String(url), .identityFp = identFp };
    /* TODO: O(n), boo */
    const iPtrArray *found =
        list_Bookmarks(d, NULL, (iBookmarksFilterFunc) matchUrlAndIdent_, &args);
    if (isEmpty_PtrArray(found)) {
        return 0;
    }
    return id_Bookmark(constFront_PtrArray(found));
}

/*----------------------------------------------------------------------------------------------*/

uint32_t recentFolder_Bookmarks(const iBookmarks *d) {
    return d->recentFolderId;
}

const iPtrArray *list_Bookmarks(const iBookmarks *d, iBookmarksCompareFunc cmp,
                                iBookmarksFilterFunc filter, void *context) {
    lock_Mutex(d->mtx);
    iPtrArray *list = collectNew_PtrArray();
    iConstForEach(Hash, i, &d->bookmarks) {
        const iBookmark *bm = (const iBookmark *) i.value;
        if (!filter && isTrash_Bookmark(bm)) {
            continue; /* trash is only offered to custom filters */
        }
        if (!filter || filter(context, bm)) {
            pushBack_PtrArray(list, bm);
        }
    }
    unlock_Mutex(d->mtx);
    if (!cmp) cmp = cmpTimeDescending_Bookmark_;
    sort_Array(list, (int (*)(const void *, const void *)) cmp);
    return list;
}

size_t count_Bookmarks(const iBookmarks *d) {
    size_t n = 0;
    iConstForEach(Hash, i, &d->bookmarks) {
        if (!isFolder_Bookmark((const iBookmark *) i.value)) {
            n++;
        }
    }
    return n;
}

const iString *bookmarkListPage_Bookmarks(const iBookmarks *d, enum iBookmarkListType listType) {
    iString *str = collectNew_String();
    lock_Mutex(d->mtx);
    format_String(str,
                  "# ${bookmark.export.title.%s}\n\n",
                  listType == listByFolder_BookmarkListType ? "folder"
                  : listType == listByTag_BookmarkListType  ? "tag"
                                                            : "time");
    if (listType == listByFolder_BookmarkListType) {
        appendFormat_String(str,
                            "%s\n\n"
                            "${bookmark.export.saving}\n\n",
                            formatCStrs_Lang("bookmark.export.count.n", count_Bookmarks(d)));
    }
    else if (listType == listByTag_BookmarkListType) {
        appendFormat_String(str, "${bookmark.export.taginfo}\n\n");
    }
    iStringSet *tags = new_StringSet();
    const iPtrArray *bmList =
        list_Bookmarks(d,
                       listType == listByCreationTime_BookmarkListType ? cmpTimeDescending_Bookmark_
                       : listType == listByTag_BookmarkListType        ? cmpTitleAscending_Bookmark
                                                                       : cmpTree_Bookmark,
                       NULL, NULL);
    if (listType == listByFolder_BookmarkListType) {
        iConstForEach(PtrArray, i, bmList) {
            const iBookmark *bm = i.ptr;
            if (!isFolder_Bookmark(bm) && !bm->parentId) {
                appendFormat_String(str, "=> %s %s\n", cstr_String(&bm->url), cstr_String(&bm->title));
            }
        }
    }
    iConstForEach(PtrArray, i, bmList) {
        const iBookmark *bm = i.ptr;
        if (isFolder_Bookmark(bm)) {
            if (listType == listByFolder_BookmarkListType) {
                const int depth = depth_Bookmark(bm);
                appendFormat_String(str, "\n%s %s\n",
                                    depth == 0 ? "##" : "###", cstr_String(&bm->title));
            }
            continue;
        }
        if (listType == listByFolder_BookmarkListType && bm->parentId) {
            appendFormat_String(str, "=> %s %s\n", cstr_String(&bm->url), cstr_String(&bm->title));
        }
        else if (listType == listByCreationTime_BookmarkListType) {
            appendFormat_String(str, "=> %s %s - %s\n", cstr_String(&bm->url),
                                cstrCollect_String(format_Time(&bm->when, "%Y-%m-%d")),
                                cstr_String(&bm->title));
        }
        iRangecc tag = iNullRange;
        while (nextSplit_Rangecc(range_String(&bm->tags), " ", &tag)) {
            if (!isEmpty_Range(&tag)) {
                iString t;
                initRange_String(&t, tag);
                insert_StringSet(tags, &t);
                deinit_String(&t);
            }
        }
    }
    if (listType == listByTag_BookmarkListType) {
        iConstForEach(StringSet, t, tags) {
            const iString *tag = t.value;
            appendFormat_String(str, "\n## %s\n", cstr_String(tag));
            iConstForEach(PtrArray, i, bmList) {
                const iBookmark *bm = i.ptr;
                iRangecc bmTag = iNullRange;
                iBool isTagged = iFalse;
                while (nextSplit_Rangecc(range_String(&bm->tags), " ", &bmTag)) {
                    if (equal_Rangecc(bmTag, cstr_String(tag))) {
                        isTagged = iTrue;
                        break;
                    }
                }
                if (isTagged) {
                    appendFormat_String(
                        str, "=> %s %s\n", cstr_String(&bm->url), cstr_String(&bm->title));
                }
            }
        }
    }
    iRelease(tags);
    unlock_Mutex(d->mtx);
    if (listType == listByCreationTime_BookmarkListType) {
        appendCStr_String(str, "\n${bookmark.export.format.sub}\n");
    }
    else {
        appendFormat_String(str,
                            "\n${bookmark.export.format.linklines} "
                            "%s"
                            "${bookmark.export.format.otherlines}\n",
                            listType == listByFolder_BookmarkListType
                                ? "${bookmark.export.format.folders} "
                            : listType == listByTag_BookmarkListType
                                ? "${bookmark.export.format.tags} "
                                : "");
    }
    translate_Lang(str);
    return str;
}

static iBool isRemoteSource_Bookmark_(void *context, const iBookmark *d) {
    iUnused(context);
    return (d->flags & remoteSource_BookmarkFlag) != 0 && !isTrash_Bookmark(d);
}

void remoteRequestFinished_Bookmarks_(iBookmarks *d, iGmRequest *req) {
    iUnused(d);
    notifyf_App("bookmarks.request.finished req:%p", req);
}

void requestFinished_Bookmarks(iBookmarks *d, iGmRequest *req) {
    iBool found = iFalse;
    iForEach(PtrArray, i, &d->remoteRequests) {
        if (i.ptr == req) {
            remove_PtrArrayIterator(&i);
            found = iTrue;
            break;
        }
    }
    iAssert(found);
    /* Parse all links in the result. */
    if (isSuccess_GmStatusCode(status_GmRequest(req))) {
        iTime now;
        initCurrent_Time(&now);
        iRegExp *linkPattern = new_RegExp("^=>\\s*([^\\s]+)(\\s+(.*))?", 0);
        iString src;
        initBlock_String(&src, body_GmRequest(req));
        iRangecc srcLine = iNullRange;
        while (nextSplit_Rangecc(range_String(&src), "\n", &srcLine)) {
            iRangecc line = srcLine;
            trimEnd_Rangecc(&line);
            iRegExpMatch m;
            init_RegExpMatch(&m);
            if (matchRange_RegExp(linkPattern, line, &m)) {
                const iRangecc url    = capturedRange_RegExpMatch(&m, 1);
                const iRangecc title  = capturedRange_RegExpMatch(&m, 3);
                iString *      urlStr = newRange_String(url);
                const iString *absUrl = canonicalUrl_String(absoluteUrl_String(url_GmRequest(req), urlStr));
                if (!findUrl_Bookmarks(d, absUrl)) {
                    iString *titleStr = newRange_String(title);
                    if (isEmpty_String(titleStr)) {
                        setRange_String(titleStr, urlHost_String(urlStr));
                    }
                    const uint32_t bmId = add_Bookmarks(d, absUrl, titleStr, NULL, 0x2913);
                    iBookmark *bm = get_Bookmarks(d, bmId);
                    bm->flags |= remote_BookmarkFlag;
                    bm->parentId = *(uint32_t *) userData_Object(req);
                    delete_String(titleStr);
                }
                delete_String(urlStr);
            }
        }
        deinit_String(&src);
        iRelease(linkPattern);
    }
    else {
        /* TODO: Show error? */
    }
    free(userData_Object(req));
    iRelease(req);
    if (isEmpty_PtrArray(&d->remoteRequests)) {
        notify_App("bookmarks.changed remote:1");
    }
}

static void discardRemote_Bookmarks_(iBookmarks *d) {
    size_t numRemoved = 0;
    iForEach(Hash, i, &d->bookmarks) {
        iBookmark *bm = (iBookmark *) i.value;
        if (bm->flags & remote_BookmarkFlag) {
            remove_HashIterator(&i);
            delete_Bookmark(bm);
            numRemoved++;
        }
    }
    if (numRemoved) {
        notify_App("bookmarks.changed remote:1");
    }
}

void discardRemote_Bookmarks(iBookmarks *d) {
    iGuardMutex(d->mtx, discardRemote_Bookmarks_(d));
}

iBool isFetchingRemote_Bookmarks(const iBookmarks *d) {
    return !isEmpty_PtrArray(&d->remoteRequests);
}

void fetchRemote_Bookmarks(iBookmarks *d) {
    if (!isEmpty_PtrArray(&d->remoteRequests) || isRunning_Sync()) {
        return; /* Already ongoing, or will be fetched after syncing. */
    }
    lock_Mutex(d->mtx);
    discardRemote_Bookmarks_(d);
    iConstForEach(PtrArray, i, list_Bookmarks(d, NULL, isRemoteSource_Bookmark_, NULL)) {
        const iBookmark *bm   = i.ptr;
        iGmRequest *     req  = new_GmRequest(certs_App());
        uint32_t *       bmId = malloc(4);
        *bmId                 = id_Bookmark(bm);
        setUserData_Object(req, bmId);
        pushBack_PtrArray(&d->remoteRequests, req);
        setUrl_GmRequest(req, &bm->url);
        iConnect(GmRequest, req, finished, req, remoteRequestFinished_Bookmarks_);
        submit_GmRequest(req);
    }
    unlock_Mutex(d->mtx);
}
