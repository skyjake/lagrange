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

#include "documentdialog.h"

#include "app.h"
#include "command.h"
#include "dialog.h"
#include "gmdocument.h"
#include "labelwidget.h"
#include "mobile.h"
#include "periodic.h"
#include "render/text.h"
#include "root.h"
#include "simpledocumentwidget.h"
#include "util.h"
#include "window.h"

#include <lagrange/gmrequest.h>
#include <lagrange/gmutil.h>
#include <lagrange/lang.h>

struct Impl_DocumentDialog {
    iWidget                widget;
    iString                url;
    int                    flags;
    iGmRequest            *request;
    iWidget               *header; /* mobile only */
    iLabelWidget          *back;
    iLabelWidget          *newTab;
    iSimpleDocumentWidget *doc;
    iWidget               *buttons; /* desktop only */
    iWidget               *footer; /* mobile only */
};

iDefineObjectConstructionArgs(DocumentDialog, (const iString *url, int flags), url, flags)

/* Matches the navigation bar of the mobile panels. */
static int headerFont_DocumentDialog_(iBool isBold) {
    switch (deviceType_App()) {
        case phone_AppDeviceType:
            return isBold ? uiLabelBigBold_FontId : uiLabelBig_FontId;
        case tablet_AppDeviceType:
            return isBold ? uiLabelMediumBold_FontId : uiLabelMedium_FontId;
        default:
            return isBold ? uiLabelBold_FontId : uiLabel_FontId;
    }
}

static iBool isFullScreen_DocumentDialog_(const iDocumentDialog *d) {
    return deviceType_App() != desktop_AppDeviceType && ~d->flags & popup_DocumentDialogFlag;
}

/* Full-screen slides in from the right like the Settings panels. */
static int transitionDir_DocumentDialog_(const iDocumentDialog *d) {
    if (deviceType_App() == desktop_AppDeviceType) {
        return top_TransitionDir;
    }
    return isFullScreen_DocumentDialog_(d) ? right_TransitionDir : bottom_TransitionDir;
}

/* Inset that keeps the page from covering the sheet frame. */
static int frameWidth_DocumentDialog_(void) {
    return iMax((int) (frame_UI / aspect_UI), gap_UI / 4);
}

static void requestFinished_DocumentDialog_(iAnyObject *obj, iGmRequest *req) {
    iUnused(req);
    postCommand_Widget(obj, "docdlg.loaded");
}

void init_DocumentDialog(iDocumentDialog *d, const iString *url, int flags) {
    iWidget *w = as_Widget(d);
    init_Widget(w);
    setId_Widget(w, "docdlg");
    initCopy_String(&d->url, url);
    d->flags = flags;
    useSheetStyle_Widget(w);
    setFlags2_Widget(w, arrowScrolling_WidgetFlag2, iTrue);
    /* The size is determined by the window, not the contents. */
    setFlags_Widget(w, arrangeSize_WidgetFlag | overflowScrollable_WidgetFlag, iFalse);
    setFlags_Widget(w,
                    moveToParentBottomEdge_WidgetFlag,
                    deviceType_App() != desktop_AppDeviceType && !isFullScreen_DocumentDialog_(d));
    /* Swiping from the left edge goes back, like in the Settings panels. */
    setFlags_Widget(w,
                    frameless_WidgetFlag | leftEdgeDraggable_WidgetFlag,
                    isFullScreen_DocumentDialog_(d));
    setPadding1_Widget(w, 0);
    d->header  = NULL;
    d->back    = NULL;
    d->newTab  = NULL;
    d->buttons = NULL;
    d->footer  = NULL;
    if (deviceType_App() != desktop_AppDeviceType) {
        /* Back and opening the page in a tab. Desktop uses dialog buttons instead. */
        d->header = addChildFlags_Widget(w, iClob(new_Widget()), 0);
        d->back   = addChildFlags_Widget(
            d->header,
            iClob(newKeyMods_LabelWidget(flags & popup_DocumentDialogFlag
                                             ? "${close}"
                                             : leftAngle_Icon " ${panel.back}",
                                         SDLK_ESCAPE,
                                         0,
                                         "docdlg.close")),
            frameless_WidgetFlag | noBackground_WidgetFlag | extraPadding_WidgetFlag |
                alignLeft_WidgetFlag | moveToParentLeftEdge_WidgetFlag |
                resizeToParentHeight_WidgetFlag);
        checkIcon_LabelWidget(d->back);
        setFont_LabelWidget(d->back, headerFont_DocumentDialog_(iFalse));
        setTextColor_LabelWidget(d->back, uiTextAction_ColorId);
        d->newTab = addChildFlags_Widget(
            d->header,
            iClob(new_LabelWidget(openInTab_Icon, "docdlg.newtab")),
            frameless_WidgetFlag | noBackground_WidgetFlag | extraPadding_WidgetFlag |
                moveToParentRightEdge_WidgetFlag | resizeToParentHeight_WidgetFlag);
        setFont_LabelWidget(d->newTab, headerFont_DocumentDialog_(iTrue));
        setTextColor_LabelWidget(d->newTab, uiTextAction_ColorId);
    }
    d->doc = addChildFlags_Widget(w,
                                  iClob(new_SimpleDocumentWidget()),
                                  isFullScreen_DocumentDialog_(d)
                                      ? drawBackgroundToHorizontalSafeArea_WidgetFlag
                                      : 0);
    setFlags_SimpleDocumentWidget(d->doc,
                                  (flags & uiTheme_DocumentDialogFlag
                                       ? dialog_SimpleDocumentWidgetFlag
                                       : reading_SimpleDocumentWidgetFlag) |
                                      newTabLinks_SimpleDocumentWidgetFlag |
                                      keyScrolling_SimpleDocumentWidgetFlag,
                                  iTrue);
    const iBool hasToggle = (flags & showAfterUpgradesToggle_DocumentDialogFlag) != 0;
    if (deviceType_App() == desktop_AppDeviceType) {
        iArray actions;
        init_Array(&actions, sizeof(iMenuItem));
        pushBack_Array(&actions, &(iMenuItem){ "${menu.opentab}", 0, 0, "docdlg.newtab" });
        if (hasToggle) {
            pushBack_Array(&actions, &(iMenuItem){ "${releasenotes.show}" });
            pushBack_Array(&actions, &(iMenuItem){ "!prefs.releasenotes" }); /* toggle */
        }
        pushBack_Array(&actions, &(iMenuItem){ "---" });
        pushBack_Array(&actions, &(iMenuItem){ "${close}", 0, 0, "docdlg.close" });
        d->buttons = addChild_Widget(
            w, iClob(makeDialogButtons_Widget(constData_Array(&actions), size_Array(&actions))));
        setPadding_Widget(d->buttons, 3 * gap_UI, 2 * gap_UI, 3 * gap_UI, 3 * gap_UI);
        addAction_Widget(w, SDLK_ESCAPE, 0, "docdlg.close");
        deinit_Array(&actions);
    }
    else if (hasToggle) {
        d->footer = addChildFlags_Widget(w,
                                         iClob(new_Widget()),
                                         arrangeVertical_WidgetFlag | arrangeHeight_WidgetFlag |
                                             resizeWidthOfChildren_WidgetFlag);
        makePanelItem_Mobile(
            d->footer, &(iMenuItem){ "toggle id:prefs.releasenotes text:${releasenotes.show}" });
        setFlags_Widget(lastChild_Widget(d->footer), borderBottom_WidgetFlag, iFalse);
    }
    if (hasToggle) {
        setToggle_Widget(findChild_Widget(w, "prefs.releasenotes"), prefs_App()->showReleaseNotes);
    }
    d->request = new_GmRequest(certs_App());
    setUrl_GmRequest(d->request, url);
    iConnect(GmRequest, d->request, finished, d, requestFinished_DocumentDialog_);
}

void deinit_DocumentDialog(iDocumentDialog *d) {
    if (d->request) {
        iDisconnectObject(GmRequest, d->request, finished, d);
        cancel_GmRequest(d->request);
        iReleasePtr(&d->request);
    }
    deinit_String(&d->url);
}

static void updateLayout_DocumentDialog_(iDocumentDialog *d) {
    iWidget    *w         = as_Widget(d);
    const iRect safe      = safeRect_Root(w->root);
    const int   headerHgt =
        d->header ? lineHeight_Text(headerFont_DocumentDialog_(iTrue)) + 4 * gap_UI : 0;
    iWidget    *doc       = as_Widget(d->doc);
    const iInt2 oldSize   = doc->rect.size;
    int         width, docHeight;
    if (deviceType_App() == desktop_AppDeviceType) {
        width      = iMin(width_Rect(safe), isTerminal_Platform() ? 80 : 140 * gap_UI);
        int height = iMini(height_Rect(safe), iMaxi(100 * gap_UI, height_Rect(safe) / 2));
        if (isTerminal_Platform()) {
            height = iMin(height, 25);
        }
        /* The page stays inside the frame. */
        const int frame = frameWidth_DocumentDialog_();
        setPadding_Widget(w, frame, frame, frame, 0);
        setFixedSize_Widget(w, init_I2(width, height));
        width -= w->padding[0] + w->padding[2];
        arrange_Widget(d->buttons);
        docHeight = height - w->padding[1] - height_Widget(d->buttons);
    }
    else if (!isFullScreen_DocumentDialog_(d)) {
        width = deviceType_App() == phone_AppDeviceType ? width_Rect(safe)
                                                        : iMin(width_Rect(safe), 140 * gap_UI);
        /* Extends under the bottom safe area. */
        const int height = bottom_Rect(rect_Root(w->root)) - top_Rect(safe) - 2 * gap_UI;
        const int frame  = frameWidth_DocumentDialog_();
        setPadding_Widget(w, frame, frame, frame, 0);
        setFixedSize_Widget(w, init_I2(width, height));
        width -= w->padding[0] + w->padding[2];
        docHeight = height - w->padding[1] - headerHgt;
        if (d->footer) {
            setPadding_Widget(d->footer,
                              4 * gap_UI,
                              2 * gap_UI,
                              4 * gap_UI,
                              4 * gap_UI + bottom_Rect(rect_Root(w->root)) - bottom_Rect(safe));
            setFixedSize_Widget(d->footer, init_I2(width, -1));
            arrange_Widget(d->footer);
            docHeight -= height_Widget(d->footer);
        }
    }
    else {
        /* Covers the entire root so nothing underneath needs to be drawn. */
        const iRect root = rect_Root(w->root);
        width            = width_Rect(safe);
        setPadding_Widget(w,
                          left_Rect(safe) - left_Rect(root),
                          top_Rect(safe) - top_Rect(root),
                          right_Rect(root) - right_Rect(safe),
                          0);
        w->rect.pos = zero_I2();
        setFixedSize_Widget(w, root.size);
        docHeight = bottom_Rect(root) - top_Rect(safe) - headerHgt; /* under bottom safe area */
    }
    if (d->header) {
        setFixedSize_Widget(d->header, init_I2(width, headerHgt));
    }
    setFixedSize_Widget(doc, init_I2(width, docHeight));
    setFlags_Widget(w, arrangeVertical_WidgetFlag, iTrue);
    arrange_Widget(w);
    if (!isEqual_I2(oldSize, doc->rect.size)) {
        /* Resized before arranging, so the arrangement didn't notice. */
        class_Widget(doc)->sizeChanged(doc);
    }
}

static void dismiss_DocumentDialog_(iDocumentDialog *d) {
    iWidget *w = as_Widget(d);
    if (flags_Widget(w) & destroyPending_WidgetFlag) {
        return;
    }
    setupSheetTransition_Mobile(w, transitionDir_DocumentDialog_(d));
    destroy_Widget(w);
}

static void showContent_DocumentDialog_(iDocumentDialog *d) {
    const iGmRequest *req    = d->request;
    const int         status = status_GmRequest(req);
    iString          *source;
    if (isSuccess_GmStatusCode(status) &&
        startsWithCase_String(meta_GmRequest(req), "text/gemini")) {
        source = newBlock_String(body_GmRequest(req));
    }
    else {
        const iGmError *error = get_GmError(status);
        source = newFormat_String("# %s\n%s\n", error->title, cstr_String(meta_GmRequest(req)));
        translate_Lang(source);
    }
    setSource_SimpleDocumentWidget(d->doc, &d->url, source);
    delete_String(source);
}

static void show_DocumentDialog_(iDocumentDialog *d) {
    iWidget *w = as_Widget(d);
    setFlags_Widget(w, hidden_WidgetFlag | disabledWhenHidden_WidgetFlag, iFalse);
    setupSheetTransition_Mobile(w, incoming_TransitionFlag | transitionDir_DocumentDialog_(d));
    if (isTerminal_Platform()) {
        setFocus_Widget(findChild_Widget(d->buttons, "default"));
    }
    postRefresh_Window(get_Window());
}

static iBool processEvent_DocumentDialog_(iDocumentDialog *d, const SDL_Event *ev) {
    iWidget *w = as_Widget(d);
    if (isResize_UserEvent(ev)) {
        updateLayout_DocumentDialog_(d);
    }
    else if (isCommand_Widget(w, ev, "docdlg.show")) {
        remove_Periodic(periodic_App(), w); /* periodic commands repeat */
        show_DocumentDialog_(d);
        return iTrue;
    }
    else if (isCommand_Widget(w, ev, "docdlg.loaded")) {
        showContent_DocumentDialog_(d);
        return iTrue;
    }
    else if (isCommand_Widget(w, ev, "docdlg.close") || isCommand_Widget(w, ev, "swipe.back")) {
        dismiss_DocumentDialog_(d);
        return iTrue;
    }
    else if (isCommand_UserEvent(ev, "panel.close") && ~w->flags & hidden_WidgetFlag) {
        /* Android system Back. */
        dismiss_DocumentDialog_(d);
        return iTrue;
    }
    else if (isCommand_Widget(w, ev, "docdlg.newtab")) {
        postCommandf_Root(w->root, "open newtab:1 url:%s", cstr_String(&d->url));
        return iTrue;
    }
    else if (isCommand_UserEvent(ev, "open") && ~w->flags & hidden_WidgetFlag) {
        /* Links open in the main window, so everything over it is closed. */
        dismiss_DocumentDialog_(d);
        if (findWidget_App("prefs")) {
            postCommand_App("prefs.dismiss");
        }
        return iFalse;
    }
    return processEvent_Widget(w, ev);
}

iWidget *makeDocumentDialog_Widget(const iString *url, int flags) {
    iDocumentDialog *d = new_DocumentDialog(url, flags);
    iWidget         *w = as_Widget(d);
    addChild_Widget(get_Root()->widget, iClob(d));
    updateLayout_DocumentDialog_(d);
    submit_GmRequest(d->request);
    if (flags & delayed_DocumentDialogFlag) {
        /* The page loads while hidden. */
        setFlags_Widget(w, hidden_WidgetFlag | disabledWhenHidden_WidgetFlag, iTrue);
        addDelay_Periodic(periodic_App(), 1000, w, format_CStr("docdlg.show ptr:%p", w));
    }
    else {
        show_DocumentDialog_(d);
    }
    return w;
}

iBeginDefineSubclass(DocumentDialog, Widget)
    .processEvent = (iAny *) processEvent_DocumentDialog_,
    .draw         = draw_Widget,
iEndDefineSubclass(DocumentDialog)
