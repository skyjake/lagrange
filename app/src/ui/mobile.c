/* Copyright 2021 Jaakko Keränen <jaakko.keranen@iki.fi>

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

#include "mobile.h"
#include "gmutil.h"

#include "app.h"
#include "certlistwidget.h"
#include "command.h"
#include "defs.h"
#include "gamepad.h"
#include "inputwidget.h"
#include "labelwidget.h"
#include "root.h"
#include "sidebarwidget.h"
#include "sliderwidget.h"
#include "snippetwidget.h"
#include "render/text.h"
#include "widget.h"
#include "window.h"

#if defined (iPlatformAppleMobile)
#   include "platform/ios.h"
#endif

const iToolbarActionSpec toolbarActions_Mobile[max_ToolbarAction] = {
    { backArrow_Icon, "${menu.back}", "navigate.back" },
    { forwardArrow_Icon, "${menu.forward}", "navigate.forward" },
    { home_Icon, "${menu.home}", "navigate.home" },
    { upArrow_Icon, "${menu.parent}", "navigate.parent" },
    { reload_Icon, "${menu.reload}", "navigate.reload" },
    { add_Icon, "${menu.newtab}", "tabs.new append:1" },
    { close_Icon, "${menu.closetab}", "tabs.close" },
    { bookmark_Icon, "${menu.page.bookmark}", "bookmark.add" },
    { globe_Icon, "${menu.page.translate}", "document.translate" },
    { upload_Icon, "${menu.page.upload}", "document.upload" },
    { edit_Icon, "${menu.page.upload.edit}", "document.upload copy:1" },
    { magnifyingGlass_Icon, "${menu.find}", "focus.set id:find.input" },
    { gear_Icon, "${menu.settings}", "preferences" },
    { leftHalf_Icon, "${menu.sidebar.left}", "sidebar.toggle" },
    { rightHalf_Icon, "${menu.sidebar.right}", "sidebar2.toggle" },
    { upArrowBar_Icon, "${keys.top}", "scroll.top smooth:1" },
    { downArrowBar_Icon, "${keys.bottom}", "scroll.bottom smooth:1" },
};

iBool isUsingPanelLayout_Mobile(void) {
    return deviceType_App() != desktop_AppDeviceType;
}

#define topPanelMinWidth_Mobile     (80 * gap_UI)

static iBool isSideBySideLayout_(void) {
    /* Minimum is an even split. */
    const int safeWidth = safeRect_Root(get_Root()).size.x;
    if (safeWidth / 2 < topPanelMinWidth_Mobile) {
        return iFalse;
    }
    if (deviceType_App() == phone_AppDeviceType) {
        return isLandscape_App();
    }
    /* Tablet may still be too narrow. */
    return numRoots_Window(get_Window()) == 1;
}

iBool isSideBySideLayout_Mobile(void) {
    return isUsingPanelLayout_Mobile() && isSideBySideLayout_();
}

static enum iFontId labelFont_(void) {
    return deviceType_App() == phone_AppDeviceType ? uiLabelBig_FontId : uiLabelMedium_FontId;
}

static enum iFontId labelBoldFont_(void) {
    return deviceType_App() == phone_AppDeviceType ? uiLabelBigBold_FontId : uiLabelMediumBold_FontId;
}

iBool isFullSizePanel_Mobile(const iWidget *panels) {
    /* TODO: Set panel type as a creation parameter. */
    const char *id = cstr_String(id_Widget(panels));
    if (deviceType_App() == tablet_AppDeviceType) {
        return !iCmpStr(id, "prefs") || !iCmpStr(id, "upload");
    }
    return !iCmpStr(id, "prefs") || startsWith_CStr(id, "bmed") || startsWith_CStr(id, "sitespec ")
        || !iCmpStr(id, "upload") || !iCmpStr(id, "certimport") || !iCmpStr(id, "ident")
        || !iCmpStr(id, "snip");
}

iLocalDef iBool isFullSizePanel_(const iWidget *panels) {
    return isFullSizePanel_Mobile(panels);
}

static void updatePanelSheetMetrics_(iWidget *sheet) {
    iWidget *navi       = findChild_Widget(sheet, "panel.navi");
    int      naviHeight = lineHeight_Text(labelFont_()) + 4 * gap_UI;
    if (isMobile_Platform()) {
        float left = 0.0f, right = 0.0f, top = 0.0f, bottom = 0.0f;
#if defined (iPlatformMobile)
        safeAreaInsets_Mobile(&left, &top, &right, &bottom);
#endif
        const iBool isFullSize = isFullSizePanel_(sheet);
        if (isFullSize) {
            setPadding_Widget(sheet, left, 0, right, 0);
            navi->rect.pos = init_I2(left, top);
        }
        else {
            setPadding_Widget(sheet, 0, top, 0, bottom);
            /* Panels are clipped below the navigation bar. */
            iWidget *mdsplit = findChild_Widget(sheet, "mdsplit");
            mdsplit->rect.pos.y = naviHeight;
        }
        iConstForEach(PtrArray, i, findChildren_Widget(sheet, "panel.toppad")) {
            iWidget *pad = *i.value;
            setFixedSize_Widget(pad, init1_I2(isFullSize ? naviHeight : 0));
        }
    }
    setFixedSize_Widget(navi, init_I2(-1, naviHeight));
}

static iWidget *findDetailStack_(iWidget *topPanel) {
    return findChild_Widget(parent_Widget(topPanel), "detailstack");
}

static iBool forEachPanelButton_(iWidget *topPanel,
                                iBool (*callback)(void *context, iAnyObject *object),
                                void *context) {
    iForEach(ObjectList, i, children_Widget(topPanel)) {
        if (isInstance_Object(i.object, &Class_LabelWidget)) {
            if (!cmp_String(command_LabelWidget(i.object), "panel.open")) {
                if (!callback(context, i.object)) {
                    return iFalse;
                }
            }
        }
    }
    return iTrue;
}

static iBool focusSelectedPanelButton_(void *context, iAnyObject *object) {
    iUnused(context);
    if (isSelected_Widget(object)) {
        if (flags_Widget(object) & focusable_WidgetFlag) {
            setFocus_Widget(object);
        }
        else {
            iWidget *w = findFocusable_Widget(object, forward_WidgetFocusDir);
            if (w) {
                setFocus_Widget(w);
            }
        }
        return iFalse;
    }
    return iTrue;
}

static iBool unselectPanelButton_(void *context, iAnyObject *object) {
    iUnused(context);
    if (isSelected_Widget(object)) {
        setFlags_Widget(object, selected_WidgetFlag, iFalse);
        refresh_Widget(object);
    }
    return iTrue;
}

static iWidget *findTitleLabel_(iWidget *panel) {
    iForEach(ObjectList, i, children_Widget(panel)) {
        iWidget *child = i.object;
        if (flags_Widget(child) & collapse_WidgetFlag &&
            isInstance_Object(child, &Class_LabelWidget)) {
            return child;
        }
    }
    return NULL;
}

static void updateListHeights_(iWidget *detailStack) {
    iWidget *certList = findChild_Widget(detailStack, "certlist");
    if (certList) {
        setFixedSize_Widget(certList,
                            init_I2(-1,
                                    -1 * gap_UI + bottom_Rect(safeRect_Root(certList->root)) -
                                        top_Rect(boundsWithoutVisualOffset_Widget(certList))));
    }
    iWidget *snippetList = findChild_Widget(detailStack, "sniped");
    if (snippetList) {
        setFixedSize_Widget(snippetList,
                            init_I2(-1,
                                    -1 * gap_UI + bottom_Rect(safeRect_Root(snippetList->root)) -
                                    top_Rect(boundsWithoutVisualOffset_Widget(snippetList))));
    }
}

static iBool mainDetailSplitHandler_(iWidget *mainDetailSplit, const char *cmd) {
    iWidget *sheet = parent_Widget(mainDetailSplit);
    if (equal_Command(cmd, "window.resized")) {
        const iBool   isPortrait   = (deviceType_App() == phone_AppDeviceType && isPortrait_App());
        const iRect   safeRoot     = safeRect_Root(mainDetailSplit->root);
        const iBool   isFullSize   = isFullSizePanel_(sheet);
        iWidget      *navi         = findChild_Widget(sheet, "panel.navi");
        iLabelWidget *naviTitle    = findChild_Widget(navi, "navi.title");
        iWidget      *detailStack  = findChild_Widget(mainDetailSplit, "detailstack");
        const size_t  numPanels    = childCount_Widget(detailStack);
        const iBool   isSideBySide = isSideBySideLayout_() && numPanels > 0;
        if (isFullSize) {
            setPos_Widget(mainDetailSplit,
                          sub_I2(topLeft_Rect(safeRoot),
                                 topLeft_Rect(rect_Root(mainDetailSplit->root))));
            setFixedSize_Widget(mainDetailSplit, safeRoot.size);
        }
        setFlags_Widget(mainDetailSplit, arrangeHorizontal_WidgetFlag, isSideBySide);
        setFlags_Widget(detailStack, expand_WidgetFlag, isSideBySide);
        setFlags_Widget(detailStack, hidden_WidgetFlag, numPanels == 0);
        iWidget *topPanel = findChild_Widget(mainDetailSplit, "panel.top");
        const int pad  = isPortrait ? 0 : 3 * gap_UI;
        const int hPad = 4 * gap_UI;
        if (isSideBySide) {
            iAssert(topPanel);
            topPanel->rect.size.x = iMax(topPanelMinWidth_Mobile,
                                         (deviceType_App() == phone_AppDeviceType ?
                                          safeRoot.size.x * 2 / 5 : safeRoot.size.x / 3));
        }
        setTextOffset_LabelWidget(
            naviTitle, init_I2(isFullSize && isSideBySide ? topPanel->rect.size.x / 2 : 0, 0));
        if (deviceType_App() == tablet_AppDeviceType) {
            setPadding_Widget(topPanel, hPad + pad, 0, hPad + pad, pad);
        }
        else {
            setPadding_Widget(topPanel, hPad, 0, hPad, 0);
        }
        iForEach(ObjectList, i, children_Widget(detailStack)) {
            iWidget *panel = i.object;
            setFlags_Widget(panel, leftEdgeDraggable_WidgetFlag, !isSideBySide);
            setFlags_Widget(panel, focusRoot_WidgetFlag, !isSideBySide);
            if (isSideBySide) {
                setVisualOffset_Widget(panel, 0, 0, 0);
            }
            setPadding_Widget(panel, hPad + pad, 0, hPad + pad, pad + bottomSafeInset_Mobile());
        }
        arrange_Widget(mainDetailSplit);
        updateListHeights_(detailStack);
    }
    else if (deviceType_App() == tablet_AppDeviceType && equal_Command(cmd, "keyboard.changed")) {
        if (arg_Command(cmd) > 0 && !isFullSizePanel_(sheet)) {
            /* Softare keyboard shown. */
            animateToRootVisibleTop_Widget(sheet, 300);
            postCommand_Root(sheet->root, "input.overflow");
        }
        return iFalse;
    }
    else if (equal_Command(cmd, "mouse.clicked") && arg_Command(cmd)) {
        if (focus_Widget() && class_Widget(focus_Widget()) == &Class_InputWidget) {
            setFocus_Widget(NULL);
            return iTrue;
        }
    }
    return iFalse;
}

size_t currentPanelIndex_Mobile(const iWidget *panels) {
    size_t index = 0;
    iConstForEach(ObjectList, i, children_Widget(findChild_Widget(panels, "detailstack"))) {
        const iWidget *child = i.object;
        if (isVisible_Widget(child)) {
            return index;
        }
        index++;
    }
    return iInvalidPos;
}

iWidget *panel_Mobile(const iWidget *panels, size_t index) {
    return child_Widget(findChild_Widget(panels, "detailstack"), index);
}

static void updateNaviActionVisibility_(iWidget *sheet, iWidget *curPanel) {
    iWidget      *navi        = findChild_Widget(sheet, "panel.navi");
    iWidget      *naviActions = findChild_Widget(navi, "navi.actions");
    iForEach(ObjectList, i, children_Widget(naviActions)) {
        if (userData_Object(i.object)) {
            setFlags_Widget(i.object, hidden_WidgetFlag, userData_Object(i.object) != curPanel);
        }
    }
    arrange_Widget(navi);
    refresh_Widget(navi);
    iForEach(ObjectList, j, children_Widget(naviActions)) {
        iWidget *menu = findChild_Widget(j.object, "menu");
        if (menu && flags_Widget(menu) & nativeMenu_WidgetFlag) {
            updateAfterBoundsChange_SystemMenu(menu);
        }
    }
}

static iBool topPanelHandler_(iWidget *topPanel, const char *cmd) {
    const iBool isPortrait = !isSideBySideLayout_();
    // sheet > mdsplit > panel.top
    iWidget *sheet = parent_Widget(parent_Widget(topPanel));
    if (equal_Command(cmd, "panel.open")) {
        /* This command is sent by the button that opens the panel. */
        iWidget *button = pointer_Command(cmd);
        iWidget *panel = userData_Object(button);
        forEachPanelButton_(topPanel, unselectPanelButton_, NULL);
        int panelIndex = -1;
        size_t childIndex = 0;
        iForEach(ObjectList, i, children_Widget(findDetailStack_(topPanel))) {
            iWidget *child = i.object;
            setFlags_Widget(child, hidden_WidgetFlag | disabled_WidgetFlag, child != panel);
            /* Animate the current panel in. */
            if (child == panel && isPortrait) {
                setupSheetTransition_Mobile(panel, incoming_TransitionFlag | right_TransitionDir);
                panelIndex = (int) childIndex;
            }
            childIndex++;
        }
        /* Update the navigation bar. */ {
            iLabelWidget *naviTitle = findChild_Widget(sheet, "navi.title");
            updateText_LabelWidget(naviTitle, text_LabelWidget((iLabelWidget *) findTitleLabel_(panel)));
            updateNaviActionVisibility_(sheet, panel);
        }
        setFlags_Widget(button, selected_WidgetFlag, iTrue);
        refresh_Widget(button);
        postCommand_Widget(topPanel, "panel.changed arg:%d", panelIndex);
        updateListHeights_(findDetailStack_(topPanel));
        if (isPointerHidden_Gamepad(gamepad_App())) {
            setFocus_Widget(findFocusable_Widget(panel, forward_WidgetFocusDir));
        }
        return iTrue;
    }
    if (equal_Command(cmd, "swipe.back")) {
        postCommand_App("panel.close");
        return iTrue;
    }
    if (equal_Command(cmd, "panel.close")) {
        iBool wasClosed = iFalse;
        if (isPortrait) {
            iForEach(ObjectList, i, children_Widget(findDetailStack_(topPanel))) {
                iWidget *child = i.object;
                if (!cmp_String(id_Widget(child), "panel") && isVisible_Widget(child)) {
    //                closeMenu_Widget(child);
                    setupSheetTransition_Mobile(child, right_TransitionDir);
                    setFlags_Widget(child, hidden_WidgetFlag | disabled_WidgetFlag, iTrue);
                    setFocus_Widget(NULL);
                    setTextCStr_LabelWidget(findWidget_App("panel.back"), "Back");
                    updateTextCStr_LabelWidget(findWidget_App("navi.title"), "");
                    wasClosed = iTrue;
                    postCommand_Widget(topPanel, "panel.changed arg:-1");
                }
            }
        }
        updateNaviActionVisibility_(sheet, topPanel);
        if (isPointerHidden_Gamepad(gamepad_App())) {
            forEachPanelButton_(topPanel, focusSelectedPanelButton_, NULL);
        }
        forEachPanelButton_(topPanel, unselectPanelButton_, NULL);
        if (!wasClosed) {
            iWidget *widget = NULL;
            /* TODO: Should come up with a more general-purpose approach here. */
            if (findWidget_App("ident")) {
                postCommand_App("ident.cancel");
            }
            else if ((widget = findWidget_App("certimport")) != NULL ||
                     (widget = findWidget_App("snip")) != NULL) {
                postCommand_Widget(widget, "cancel");
            }
            else if (findWidget_App("prefs")) {
                postCommand_App("prefs.dismiss");
            }
            else if (findWidget_App("upload")) {
                postCommand_App("upload.cancel");
            }
            else if (findWidget_App("bmed.title")) {
                postCommand_App("bmed.cancel");
            }
            else if (findWidget_App("ident")) {
                postCommand_Widget(topPanel, "ident.cancel");
            }
            else if (findWidget_App("xlt")) {
                postCommand_Widget(topPanel, "translation.cancel");
            }
            else {
                postCommand_Widget(topPanel, "cancel");
            }
            if (isHandheld_Platform()) {
                postCommand_App("keyboard.hide");
            }
        }
        return iTrue;
    }
    else if (equal_Command(cmd, "document.changed")) {
        if (argLabel_Command(cmd, "urlchanged")) {
            postCommand_App("prefs.dismiss"); /* not just reloaded */
        }
        return iFalse;
    }
    else if (equal_Command(cmd, "window.resized") || equal_Command(cmd, "keyboard.changed")) {
        updatePanelSheetMetrics_(sheet);
    }
    else if (equalWidget_Command(cmd, sheet, "input.resized")) {
        const int rev = arg_Command(cmd);
        if (sheet->root->pendingArrange < rev) {
            sheet->root->pendingArrange = rev;
            /* Arranging resets the overflow scroll position. */
            const int oldTop = top_Rect(boundsWithoutVisualOffset_Widget(sheet));
            arrange_Widget(sheet);
            scrollOverflow_Widget(sheet, oldTop - top_Rect(boundsWithoutVisualOffset_Widget(sheet)));
            refresh_Widget(pointer_Command(cmd)); /* may be on a buffered panel */
        }
        return iTrue;
    }
    return iFalse;
}

static iLabelWidget *makePanelButton_(const char *text, const char *command) {
    iLabelWidget *btn = new_LabelWidget(text, command);
    setFlags_Widget(btn,
                    /*borderTop_WidgetFlag |*/ borderBottom_WidgetFlag |
                    alignLeft_WidgetFlag | frameless_WidgetFlag | extraPadding_WidgetFlag,
                    iTrue);
    checkIcon_LabelWidget(btn);
    setFont_LabelWidget(btn, labelFont_());
    /* Separators are aligned with the text. */
    as_Widget(btn)->borderPad[0] = as_Widget(btn)->borderPad[2] = textOffset_LabelWidget(btn);
    as_Widget(btn)->borderPad[1] = as_Widget(btn)->borderPad[3] = 4 * gap_UI;
    setTitleCase_LabelWidget(btn, iTrue);
    setTextColor_LabelWidget(btn, uiTextStrong_ColorId);
    setBackgroundColor_Widget(as_Widget(btn), uiBackgroundSidebar_ColorId);
    setFlags2_Widget(btn, groupItem_WidgetFlag2, iTrue);
    return btn;
}

static iWidget *makeValuePadding_(iWidget *value) {
    iInputWidget *input = isInstance_Object(value, &Class_InputWidget) ? (iInputWidget *) value : NULL;
    if (input) {
        setFont_InputWidget(input, labelFont_());
        setContentPadding_InputWidget(input, 2 * gap_UI, 3 * gap_UI);
    }
    iWidget *pad = new_Widget();
    setBackgroundColor_Widget(pad, uiBackgroundSidebar_ColorId);
    setFlags2_Widget(pad, groupItem_WidgetFlag2, iTrue);
    setPadding_Widget(pad, 0, 1 * gap_UI, 0, 1 * gap_UI);
    addChild_Widget(pad, iClob(value));
    setFlags_Widget(pad,
                    /*borderTop_WidgetFlag |*/ borderBottom_WidgetFlag | arrangeVertical_WidgetFlag |
                        resizeToParentWidth_WidgetFlag | resizeWidthOfChildren_WidgetFlag |
                        arrangeHeight_WidgetFlag,
                    iTrue);
    return pad;
}

static iWidget *makeValuePaddingWithHeading_(iLabelWidget *heading, iWidget *value) {
    const iBool isInput = isInstance_Object(value, &Class_InputWidget);
    iWidget *div = new_Widget();
    setFlags_Widget(div,
                    /*borderTop_WidgetFlag |*/ borderBottom_WidgetFlag | arrangeHeight_WidgetFlag |
                    resizeWidthOfChildren_WidgetFlag |
                    arrangeHorizontal_WidgetFlag, iTrue);
    div->borderPad[2] = div->borderPad[3] = 4 * gap_UI;
    setBackgroundColor_Widget(div, uiBackgroundSidebar_ColorId);
    setFlags2_Widget(div, groupItem_WidgetFlag2, iTrue);
    setPadding_Widget(div, gap_UI, gap_UI, !isInput ? 4 * gap_UI : (2 * gap_UI), gap_UI);
    addChildFlags_Widget(div, iClob(heading), 0);
    setPadding1_Widget(as_Widget(heading), 0);
    setFont_LabelWidget(heading, labelFont_());
    setTextColor_LabelWidget(heading, uiTextStrong_ColorId);
    if (isInput && ~value->flags & fixedWidth_WidgetFlag) {
        addChildFlags_Widget(div, iClob(value), expand_WidgetFlag);
    }
    else if (isInstance_Object(value, &Class_LabelWidget) &&
             cmp_String(command_LabelWidget((iLabelWidget *) value), "toggle")) {
        addChildFlags_Widget(div, iClob(value), expand_WidgetFlag);
        /* TODO: This doesn't work? */
//        setCommand_LabelWidget(heading,
//                               collectNewFormat_String("!%s ptr:%p",
//                                           cstr_String(command_LabelWidget((iLabelWidget *) value)),
//                                           value));
    }
    else {
        setFlags_Widget(heading,
                        fixedHeight_WidgetFlag /* for automatic wrap height */ |
                        expand_WidgetFlag, iTrue);
        setWrap_LabelWidget(heading, iTrue);
        addChild_Widget(div, iClob(value));
    }
//    printTree_Widget(div);
    return div;
}

static iWidget *addChildPanel_(iWidget *parent, iLabelWidget *panelButton,
                               const iString *titleText) {
    iWidget *panel = new_Widget();
    setId_Widget(panel, "panel");
    setUserData_Object(panelButton, panel);
    setBackgroundColor_Widget(panel, uiBackground_ColorId);
    setDrawBufferEnabled_Widget(panel, iTrue);
    setId_Widget(addChild_Widget(panel, iClob(makePadding_Widget(0))), "panel.toppad");
    if (titleText) {
        iLabelWidget *title =
            addChildFlags_Widget(panel,
                                 iClob(new_LabelWidget(cstr_String(titleText), NULL)),
                                 alignLeft_WidgetFlag | frameless_WidgetFlag);
        setFont_LabelWidget(title, uiLabelLargeBold_FontId);
        setTextColor_LabelWidget(title, uiHeading_ColorId);
    }
    addChildFlags_Widget(parent,
                         iClob(panel),
                         focusRoot_WidgetFlag | hidden_WidgetFlag | disabled_WidgetFlag |
                             arrangeVertical_WidgetFlag | resizeWidthOfChildren_WidgetFlag |
                             arrangeHeight_WidgetFlag | overflowScrollable_WidgetFlag |
                             drawBackgroundToBottom_WidgetFlag |
                             horizontalOffset_WidgetFlag | commandOnClick_WidgetFlag);
    iAssert(~flags_Widget(panel) & unhittable_WidgetFlag);
    return panel;
}

size_t count_MenuItem(const iMenuItem *itemsNullTerminated) {
    size_t num = 0;
    for (; itemsNullTerminated->label; num++, itemsNullTerminated++) {}
    return num;
}

iBool checkDevice_MenuItem(const iMenuItem *d) {
    if (d->kmods & KMOD_NODEVICE) {
        return iFalse;
    }
    if (d->kmods & (KMOD_DESKTOP | KMOD_TABLET | KMOD_PHONE)) {
        return (d->kmods & KMOD_DESKTOP && deviceType_App() == desktop_AppDeviceType) ||
               (d->kmods & KMOD_TABLET && deviceType_App() == tablet_AppDeviceType) ||
               (d->kmods & KMOD_PHONE && deviceType_App() == phone_AppDeviceType);
    }
    return iTrue;
}

iBool checkScheme_MenuItem(const iMenuItem *d, const char *scheme) {
    if (hasLabel_Command(d->label, "except") &&
        equalCase_Rangecc(range_Command(d->label, "except"), scheme)) {
        return iFalse;
    }
    if (!hasLabel_Command(d->label, "scheme")) {
        return iTrue;
    }
    const iRangecc required = range_Command(d->label, "scheme");
    return equalCase_Rangecc(required, scheme) ||
           (isGopherScheme_Rangecc(required) && isGopherScheme_Rangecc(range_CStr(scheme)));
}

static iBool dropdownHeadingHandler_(iWidget *d, const char *cmd) {
    if (isVisible_Widget(d) &&
        equal_Command(cmd, "mouse.clicked") && contains_Widget(d, coord_Command(cmd)) &&
        arg_Command(cmd)) {
        postCommand_Widget(userData_Object(d),
                           cstr_String(command_LabelWidget(userData_Object(d))));
        return iTrue;
    }
    return iFalse;
}

static iBool inputHeadingHandler_(iWidget *d, const char *cmd) {
    if (isVisible_Widget(d) &&
        equal_Command(cmd, "mouse.clicked") && contains_Widget(d, coord_Command(cmd)) &&
        arg_Command(cmd)) {
        setFocus_Widget(userData_Object(d));
        return iTrue;
    }
    return iFalse;
}

static void removeBorderFromLastChild_(iWidget *d) {
    iWidget *last = lastChild_Widget(d);
    if (last) last->flags &= ~borderBottom_WidgetFlag;
}

/* A preceding padding is replaced by the heading's own padding. */
static void addHeadingPadding_(iWidget *panel) {
    removeBorderFromLastChild_(panel);
    const int height = lineHeight_Text(labelFont_());
    iWidget  *last   = lastChild_Widget(panel);
    if (last && !cmp_String(id_Widget(last), "padding")) {
        setFixedSize_Widget(last, init1_I2(height));
        return;
    }
    addChild_Widget(panel, iClob(makePadding_Widget(height)));
}

void makePanelItem_Mobile(iWidget *panel, const iMenuItem *item) {
    iWidget *     widget  = NULL;
    iLabelWidget *heading = NULL;
    iWidget *     value   = NULL;
    const char *  spec    = item->label;
    const char *  id      = cstr_Command(spec, "id");
    const char *  label   = hasLabel_Command(spec, "text")
                                ? suffixPtr_Command(spec, "text")
                                : format_CStr("${%s}", id);
    if (hasLabel_Command(spec, "device") && deviceType_App() != argLabel_Command(spec, "device")) {
        return;
    }
    if (hasLabel_Command(spec, "android")) {
        const int requireAndroid = argLabel_Command(spec, "android");
#if defined (iPlatformAndroid)
        if (!requireAndroid) return;
#else
        if (requireAndroid) return;
#endif
    }
    if (equal_Command(spec, "title")) {
        iLabelWidget *title =
            addChildFlags_Widget(panel,
                                 iClob(new_LabelWidget(label, NULL)),
                                 alignLeft_WidgetFlag | frameless_WidgetFlag | collapse_WidgetFlag);
        if (cmp_String(id_Widget(panel), "panel.top")) {
            /* Child panel titles are shown in the navi bar. */
            setFlags_Widget(title, hidden_WidgetFlag, iTrue);
        }
        setFont_LabelWidget(title, uiLabelLargeBold_FontId);
        setTextColor_LabelWidget(title, uiHeading_ColorId);
        setId_Widget(as_Widget(title), id);
    }
    else if (equal_Command(spec, "heading")) {
        addHeadingPadding_(panel);
        heading = makeHeading_Widget(label);
        setAllCaps_LabelWidget(heading, iTrue);
        setRemoveTrailingColon_LabelWidget(heading, iTrue);
        addChild_Widget(panel, iClob(heading));
        setId_Widget(as_Widget(heading), id);
    }
    else if (equal_Command(spec, "toggle")) {
        iLabelWidget *toggle = (iLabelWidget *) makeToggle_Widget(id);
        setFont_LabelWidget(toggle, labelFont_());
        widget = makeValuePaddingWithHeading_(heading = makeHeading_Widget(label),
                                              as_Widget(toggle));
    }
    else if (equal_Command(spec, "scopebar")) {
        /* Protocol dropdown, and a toggle for enabling the page in the selected scope. */
        if (item->data) {
            makePanelItem_Mobile(panel,
                                 &(iMenuItem){ format_CStr("dropdown id:%s text:${prefs.scope}", id),
                                               0, 0, item->data });
        }
        iLabelWidget *toggle = (iLabelWidget *) makeToggle_Widget(format_CStr("%s.toggle", id));
        setFont_LabelWidget(toggle, labelFont_());
        widget = makeValuePaddingWithHeading_(heading = makeHeading_Widget(""), as_Widget(toggle));
        setId_Widget(as_Widget(heading), format_CStr("%s.label", id));
    }
    else if (equal_Command(spec, "dropdown")) {
        const iMenuItem *dropItems = item->data;
        iLabelWidget *drop = makeMenuButton_LabelWidget(dropItems[0].label,
                                                        dropItems, count_MenuItem(dropItems));
        value = as_Widget(drop);
        setFont_LabelWidget(drop, labelFont_());
        setFlags_Widget(drop,
                        alignRight_WidgetFlag | noBackground_WidgetFlag |
                            frameless_WidgetFlag, iTrue);
        if (startsWith_CStr(id, "prefs.gamepad.")) {
            /* Special case: we are using this ID for identifying the button and trigger
               as well during command handling. */
            setId_Widget(as_Widget(drop),
                         format_CStr("gamepad.set trig:%c button:%c", id[16], id[14]));
        }
        else {
            setId_Widget(as_Widget(drop), id);
        }
        if (argLabel_Command(spec, "noheading")) {
            widget = makeValuePadding_(as_Widget(drop));
        }
        else {
            widget = makeValuePaddingWithHeading_(heading = makeHeading_Widget(label), as_Widget(drop));
        }
        setCommandHandler_Widget(widget, dropdownHeadingHandler_);
        widget->padding[2] = gap_UI;
        setUserData_Object(widget, drop);
    }
    else if (equal_Command(spec, "radio") || equal_Command(spec, "buttons")) {
        const iBool isRadio      = equal_Command(spec, "radio");
        const iBool isHorizontal = argLabel_Command(spec, "horizontal");
        const iBool noHeading    = argLabel_Command(spec, "noheading");
        const int   rowLen       = argLabel_Command(spec, "rowlen");
        addHeadingPadding_(panel);
        if (!noHeading) {
            iLabelWidget *head = makeHeading_Widget(label);
            setAllCaps_LabelWidget(head, iTrue);
            setRemoveTrailingColon_LabelWidget(head, iTrue);
            addChild_Widget(panel, iClob(head));
        }
        widget = new_Widget();
        iWidget *subDiv = widget;
        setBackgroundColor_Widget(widget, uiBackgroundSidebar_ColorId);
        setFlags2_Widget(widget, groupItem_WidgetFlag2, iTrue);
        widget->borderPad[2] = widget->borderPad[3] = 4 * gap_UI;
        setFlags_Widget(widget,
                        borderBottom_WidgetFlag |
                            (isHorizontal && !rowLen ? arrangeHorizontal_WidgetFlag : arrangeVertical_WidgetFlag) |
                            arrangeHeight_WidgetFlag |
                            resizeToParentWidth_WidgetFlag |
                            resizeWidthOfChildren_WidgetFlag,
                        iTrue);
        if (rowLen) {
            subDiv = new_Widget();
            addChildFlags_Widget(widget, iClob(subDiv),
                                 arrangeHorizontal_WidgetFlag |
                                 arrangeHeight_WidgetFlag |
                                 resizeToParentWidth_WidgetFlag |
                                 resizeWidthOfChildren_WidgetFlag);
        }
        setId_Widget(widget, id);
        iBool isFirst = iTrue;
        int numCols = 0;
        for (const iMenuItem *radioItem = item->data; radioItem->label; radioItem++) {
            if (!isHorizontal && !isFirst) {
                /* The separator is padded from the left so we need two. */
                iWidget *sep = new_Widget();
                iWidget *sep2 = new_Widget();
                addChildFlags_Widget(sep, iClob(sep2), 0);
                setFlags_Widget(sep, arrangeHeight_WidgetFlag | resizeWidthOfChildren_WidgetFlag, iTrue);
                setBackgroundColor_Widget(sep2, uiSeparator_ColorId);
                setFixedSize_Widget(sep2, init_I2(-1, gap_UI / 4));
                setPadding_Widget(sep, 4 * gap_UI, 0, 4 * gap_UI, 0);
                addChildFlags_Widget(widget, iClob(sep), 0);
            }
            isFirst = iFalse;
            const char *  radId = cstr_Command(radioItem->label, "id");
            int64_t       flags = noBackground_WidgetFlag| frameless_WidgetFlag;
            if (!isHorizontal) {
                flags |= alignLeft_WidgetFlag;
            }
            iLabelWidget *button;
            if (isRadio) {
                const char *radLabel =
                    hasLabel_Command(radioItem->label, "label")
                        ? format_CStr("${%s}",
                                      cstr_Command(radioItem->label, "label"))
                        : suffixPtr_Command(radioItem->label, "text");
                button = new_LabelWidget(radLabel, radioItem->command);
                flags |= radio_WidgetFlag;
            }
            else {
                button = (iLabelWidget *) makeToggle_Widget(radId);
                setTextCStr_LabelWidget(button, format_CStr("${%s}", radId));
                setFlags_Widget(button, fixedWidth_WidgetFlag, iFalse);
            }
            setId_Widget(as_Widget(button), radId);
            setTitleCase_LabelWidget(button, iTrue);
            setFont_LabelWidget(button, deviceType_App() == phone_AppDeviceType ?
                                (isHorizontal ? uiLabelMedium_FontId : uiLabelBig_FontId) : labelFont_());
            setCheckMark_LabelWidget(button, !isHorizontal);
            setPadding_Widget(as_Widget(button), gap_UI, 1 * gap_UI, 0, 1 * gap_UI);
            updateSize_LabelWidget(button);
            addChildFlags_Widget(subDiv, iClob(button), flags);
            if (rowLen && ++numCols == rowLen) {
                numCols = 0;
                subDiv = new_Widget();
                addChildFlags_Widget(widget, iClob(subDiv),
                                     arrangeHorizontal_WidgetFlag |
                                     arrangeHeight_WidgetFlag |
                                     resizeToParentWidth_WidgetFlag |
                                     resizeWidthOfChildren_WidgetFlag);
            }
        }
    }
    else if (equal_Command(spec, "input")) {
        iInputWidget *input = new_InputWidget(argU32Label_Command(spec, "maxlen"));
        if (hasLabel_Command(spec, "hint")) {
            setHint_InputWidget(input, cstr_Lang(cstr_Command(spec, "hint")));
        }
        setSensitiveContent_InputWidget(input, argLabel_Command(spec, "sensitive") != 0);
        setId_Widget(as_Widget(input), id);
        setUrlContent_InputWidget(input, argLabel_Command(spec, "url"));
        setLineBreaksEnabled_InputWidget(input, !argLabel_Command(spec, "nolinebreaks"));
        setSelectAllOnFocus_InputWidget(input, argLabel_Command(spec, "selectall"));
        setFont_InputWidget(input, labelFont_());
        if (argLabel_Command(spec, "noheading")) {
            widget = makeValuePadding_(as_Widget(input));
            setFlags_Widget(widget, expand_WidgetFlag, iTrue);
        }
        else {
            setFlags_Widget(input, alignRight_WidgetFlag, iTrue);
            setContentPadding_InputWidget(input, 0 * gap_UI, 0);
            if (hasLabel_Command(spec, "unit")) {
                iWidget *unit = addChildFlags_Widget(
                    as_Widget(input),
                    iClob(new_LabelWidget(
                        format_CStr("${%s}", cstr_Command(spec, "unit")), NULL)),
                    frameless_WidgetFlag | moveToParentRightEdge_WidgetFlag |
                        resizeToParentHeight_WidgetFlag);
                setContentPadding_InputWidget(input, -1, width_Widget(unit) - 4 * gap_UI);
            }
            widget = makeValuePaddingWithHeading_(heading = makeHeading_Widget(label),
                                                  as_Widget(input));
            setCommandHandler_Widget(widget, inputHeadingHandler_);
            setUserData_Object(widget, input);
        }
    }
    else if (equal_Command(spec, "slider")) {
        /* The slider spans the full width below its heading. */
        iSliderWidget *slider = newMenuItem_SliderWidget(item);
        setFont_SliderWidget(slider, labelFont_());
        setHeightScale_SliderWidget(slider, 1.5f);
        heading = makeHeading_Widget(label);
        setPadding1_Widget(as_Widget(heading), 0);
        setFont_LabelWidget(heading, labelFont_());
        setTextColor_LabelWidget(heading, uiTextStrong_ColorId);
        removeBorderFromLastChild_(panel);
        widget = new_Widget();
        setBackgroundColor_Widget(widget, uiBackgroundSidebar_ColorId);
        setFlags2_Widget(widget, groupItem_WidgetFlag2, iTrue);
        setPadding_Widget(widget, gap_UI, gap_UI, gap_UI, 2 * gap_UI);
        addChild_Widget(widget, iClob(heading));
        /* Side margins match the toggles. */
        iWidget *margins = new_Widget();
        setPadding_Widget(margins, 3 * gap_UI, gap_UI, 3 * gap_UI, 0);
        addChildFlags_Widget(margins, iClob(slider), resizeToParentWidth_WidgetFlag);
        addChildFlags_Widget(widget,
                             iClob(margins),
                             arrangeVertical_WidgetFlag | arrangeHeight_WidgetFlag |
                                 resizeToParentWidth_WidgetFlag);
        setFlags_Widget(widget,
                        arrangeVertical_WidgetFlag | arrangeHeight_WidgetFlag |
                            resizeToParentWidth_WidgetFlag,
                        iTrue);
    }
    else if (equal_Command(spec, "certlist")) {
        iCertListWidget *certList = new_CertListWidget();
        iListWidget *list = (iListWidget *) certList;
        setBackgroundColor_Widget(as_Widget(list), uiBackgroundSidebar_ColorId);
        widget = as_Widget(certList);
        setFlags_Widget(widget, borderTop_WidgetFlag | borderBottom_WidgetFlag, iTrue);
        setSortOrder_CertListWidget(certList, identSort_SidebarWidget(findWidget_App("sidebar")));
        updateItems_CertListWidget(certList);
        invalidate_ListWidget(list);
    }
    else if (equal_Command(spec, "snippetlist")) {
        iSnippetWidget *snipList = new_SnippetWidget();
        setBackgroundColor_Widget(as_Widget(list_SnippetWidget(snipList)),
                                  uiBackgroundSidebar_ColorId);
        widget = as_Widget(snipList);
        iRelease(removeChild_Widget(widget, findChild_Widget(widget, "sniped.new")));
        setFlags_Widget(widget, borderTop_WidgetFlag | borderBottom_WidgetFlag, iTrue);
    }
    else if (equal_Command(spec, "button")) {
        widget = as_Widget(heading = makePanelButton_(label, item->command));
        setFlags_Widget(widget, selected_WidgetFlag, argLabel_Command(spec, "selected") != 0);
    }
    else if (equal_Command(spec, "navi.action") ||
             equal_Command(spec, "navi.menubutton")) {
        iLabelWidget *action = equal_Command(spec, "navi.action")
            ? new_LabelWidget(label, item->command)
            : makeMenuButton_LabelWidget(label, item->data, iInvalidSize);
        setId_Widget(as_Widget(action), id);
        setFlags_Widget(action,
                        hidden_WidgetFlag | collapse_WidgetFlag | frameless_WidgetFlag |
                            noBackground_WidgetFlag | extraPadding_WidgetFlag,
                        iTrue);
        setFont_LabelWidget(action, labelBoldFont_());
        setTextColor_LabelWidget(action, uiTextAction_ColorId);
        setUserData_Object(action, panel); /* visible on this panel */
        iWidget *naviActions = findChild_Widget(parent_Widget(findParent_Widget(panel, "mdsplit")),
                                                "navi.actions");
        iAssert(naviActions);
        addChild_Widget(naviActions, iClob(action));
    }
    else if (equal_Command(spec, "label")) {
        iLabelWidget *lab = new_LabelWidget(label, NULL);
        widget = as_Widget(lab);
        setId_Widget(widget, id);
        setWrap_LabelWidget(lab, !argLabel_Command(spec, "nowrap"));
        setFlags_Widget(widget,
                        fixedHeight_WidgetFlag |
                            (!argLabel_Command(spec, "frame") ? frameless_WidgetFlag : 0),
                        iTrue);
        if (argLabel_Command(spec, "font")) {
            setFont_LabelWidget(lab, argLabel_Command(spec, "font"));
        }
    }
    else if (equal_Command(spec, "padding")) {
        float height = 1.5f;
        if (hasLabel_Command(spec, "arg")) {
            height *= argfLabel_Command(spec, "arg");
        }
        widget = makePadding_Widget(lineHeight_Text(labelFont_()) * height);
//        setBackgroundColor_Widget(widget, hasLabel_Command(spec, "arg") ? green_ColorId : red_ColorId);
    }
    /* Apply common styling to the heading. */
    if (heading) {
        setRemoveTrailingColon_LabelWidget(heading, iTrue);
        setTitleCase_LabelWidget(heading, iTrue);
        const iChar icon = toInt_String(string_Command(item->label, "icon"));
        if (icon) {
            setIcon_LabelWidget(heading, icon);
        }
        if (value && as_Widget(heading) != value) {
            as_Widget(heading)->sizeRef = value; /* heading height matches value widget */
        }
    }
    if (widget) {
        setFlags_Widget(widget,
                        collapse_WidgetFlag | hidden_WidgetFlag,
                        argLabel_Command(spec, "collapse") != 0);
        iWidget *last = lastChild_Widget(panel);
        //const iBool lastHasBorder = (last->flags & borderBottom_WidgetFlag) != 0;
        //if (!(widget->flags & (borderTop_WidgetFlag | borderBottom_WidgetFlag))) {
         //   last->borderPad[2] = last->borderPad[3] = 0;
        //}*/
        if (!cmp_String(id_Widget(last), "padding")) {
            widget->flags &= ~borderTop_WidgetFlag;
        }
        addChild_Widget(panel, iClob(widget));
        if (!cmp_String(id_Widget(widget), "padding")) {
            last->flags &= ~borderBottom_WidgetFlag;
        }
    }
}

void makePanelItems_Mobile(iWidget *panel, const iMenuItem *itemsNullTerminated) {
    for (const iMenuItem *item = itemsNullTerminated; item->label; item++) {
        makePanelItem_Mobile(panel, item);
    }
}

static iBool isCancelAction_(const iMenuItem *item) {
    return !iCmpStr(item->label, "${cancel}") || !iCmpStr(item->label, "${close}");
}

static const iMenuItem *findDialogCancelAction_(const iMenuItem *items, size_t n) {
    if (n == 0) {
        return NULL;
    }
//    if (n == 1) {
//        return isCancelAction_(&items[0]) ? &items[0] : NULL;
//    }
    for (size_t i = 0; i < n; i++) {
        if (isCancelAction_(&items[i])) {
            return &items[i];
        }
    }
    return NULL;
}

iWidget *makePanels_Mobile(const char *id,
                           const iMenuItem *itemsNullTerminated,
                           const iMenuItem *actions, size_t numActions) {
    return makePanelsParent_Mobile(get_Root()->widget, id, itemsNullTerminated, actions, numActions);
}

iWidget *makePanelsParent_Mobile(iWidget *parentWidget,
                                 const char *id,
                                 const iMenuItem *itemsNullTerminated,
                                 const iMenuItem *actions, size_t numActions) {
    iWidget *panels = new_Widget();
    setId_Widget(panels, id);
    initPanels_Mobile(panels, parentWidget, itemsNullTerminated, actions, numActions);
    removeBorderFromLastChild_(panels);
    return panels;
}

void initPanels_Mobile(iWidget *panels, iWidget *parentWidget,
                       const iMenuItem *itemsNullTerminated,
                       const iMenuItem *actions, size_t numActions) {
    /* A multipanel widget has a top panel and one or more detail panels. In a horizontal layout,
       the detail panels slide in from the right and cover the top panel. In a landscape layout,
       the detail panels are always visible on the side. */
    setBackgroundColor_Widget(panels, uiBackground_ColorId);
    const iBool isFullHeight = isFullSizePanel_(panels);
    setFlags_Widget(panels,
                    resizeToParentWidth_WidgetFlag |
                        (isFullHeight
                             ? hittable_WidgetFlag |
                                   resizeToParentHeight_WidgetFlag | leftEdgeDraggable_WidgetFlag |
                                   horizontalOffset_WidgetFlag
                             : (arrangeHeight_WidgetFlag | moveToParentBottomEdge_WidgetFlag)) |
                        frameless_WidgetFlag | focusRoot_WidgetFlag | commandOnClick_WidgetFlag,
                    iTrue);
    if (!isFullHeight) {
        panels->minSize.y = 60 * gap_UI;
        if (deviceType_App() == tablet_AppDeviceType) {
            setFlags_Widget(panels, resizeToParentWidth_WidgetFlag, iFalse);
            setFlags_Widget(panels, centerHorizontal_WidgetFlag, iTrue);
            const iRect safe = safeRect_Root(panels->root);
            setFixedSize_Widget(panels, init_I2(iMin(safe.size.x, safe.size.y), -1));
            //panels->maxHeight = safe.size.y;
        }
        else if (isLandscapePhone_App()) {
            setFlags_Widget(panels, resizeToParentWidth_WidgetFlag, iFalse);
            setFlags_Widget(panels, centerHorizontal_WidgetFlag, iTrue);
            const iRect safe = safeRect_Root(panels->root);
            setFixedSize_Widget(panels, init_I2(safe.size.x * 0.8, -1));
            //panels->maxHeight = safe.size.y;
        }
    }
    setFlags2_Widget(panels, fadeBackground_WidgetFlag2 | sheet_WidgetFlag2, iTrue);
    if (!isFullHeight) {
        setFlags2_Widget(panels, roundFreeEdges_WidgetFlag2, iTrue);
    }
    setFlags_Widget(panels, overflowScrollable_WidgetFlag, iFalse);
    /* The top-level split between main and detail panels. */
    iWidget *mainDetailSplit = makeHDiv_Widget(); {
        setCommandHandler_Widget(mainDetailSplit, mainDetailSplitHandler_);
        setFlags_Widget(mainDetailSplit, resizeHeightOfChildren_WidgetFlag, iFalse);
        if (!isFullHeight) {
            setFlags_Widget(
                mainDetailSplit, resizeToParentWidth_WidgetFlag | arrangeHeight_WidgetFlag, iTrue);
            setFlags2_Widget(mainDetailSplit, clipChildren_WidgetFlag2, iTrue);
        }
        setId_Widget(mainDetailSplit, "mdsplit");
        addChild_Widget(panels, iClob(mainDetailSplit));
    }
    /* The panel roots. */
    iWidget *topPanel = new_Widget(); {
        setId_Widget(topPanel, "panel.top");
        setDrawBufferEnabled_Widget(topPanel, iTrue);
        setCommandHandler_Widget(topPanel, topPanelHandler_);
        setFlags_Widget(topPanel,
                        arrangeVertical_WidgetFlag | resizeWidthOfChildren_WidgetFlag |
                            arrangeHeight_WidgetFlag | overflowScrollable_WidgetFlag |
                            commandOnClick_WidgetFlag,
                        iTrue);
        addChild_Widget(mainDetailSplit, iClob(topPanel));
        setId_Widget(addChild_Widget(topPanel, iClob(makePadding_Widget(0))), "panel.toppad");
    }
    if (!isFullHeight) {
        /* Scroll the entire dialog. */
        setFlags_Widget(topPanel, overflowScrollable_WidgetFlag, iFalse);
        setFlags_Widget(panels, overflowScrollable_WidgetFlag | drawBackgroundToBottom_WidgetFlag, iTrue);
    }
    iWidget *detailStack = new_Widget(); {
        setId_Widget(detailStack, "detailstack");
        setFlags_Widget(detailStack, collapse_WidgetFlag | resizeWidthOfChildren_WidgetFlag, iTrue);
        addChild_Widget(mainDetailSplit, iClob(detailStack));
    }
    /* Slide top panel with detail panels. */ {
        setFlags_Widget(topPanel, refChildrenOffset_WidgetFlag, iTrue);
        topPanel->offsetRef = detailStack;
    }
    /* Navigation bar at the top. */
    iLabelWidget *naviBack;
    iWidget *naviActions;
    iWidget *navi = new_Widget(); {
        setId_Widget(navi, "panel.navi");
        setBackgroundColor_Widget(navi, uiBackground_ColorId);
        iLabelWidget *naviTitle = addChildFlags_Widget(
            navi,
            iClob(new_LabelWidget("", NULL)),
            noBackground_WidgetFlag | frameless_WidgetFlag | resizeToParentWidth_WidgetFlag |
                resizeToParentHeight_WidgetFlag | moveToParentLeftEdge_WidgetFlag);
        setId_Widget(as_Widget(naviTitle), "navi.title");
        setFont_LabelWidget(naviTitle, labelBoldFont_());
        //setTextColor_LabelWidget(naviTitle, uiTextStrong_ColorId);
        naviBack = addChildFlags_Widget(
            navi,
            iClob(newKeyMods_LabelWidget(
                isFullHeight ? leftAngle_Icon " ${panel.back}" : "${close}",
                SDLK_ESCAPE, 0, "panel.close")),
            noBackground_WidgetFlag | frameless_WidgetFlag | alignLeft_WidgetFlag |
                extraPadding_WidgetFlag);
        checkIcon_LabelWidget(naviBack);
        setId_Widget(as_Widget(naviBack), "panel.back");
        setFont_LabelWidget(naviBack, labelFont_());
        setTextColor_LabelWidget(naviBack, uiTextAction_ColorId);
        naviActions = addChildFlags_Widget(
            navi,
            iClob(new_Widget()),
            noBackground_WidgetFlag | frameless_WidgetFlag | moveToParentRightEdge_WidgetFlag |
                arrangeSize_WidgetFlag | arrangeHorizontal_WidgetFlag);
        setId_Widget(naviActions, "navi.actions");
        addChildFlags_Widget(panels, iClob(navi),
                             (isFullHeight ? drawBackgroundToVerticalSafeArea_WidgetFlag : 0) |
                                 arrangeHeight_WidgetFlag | //resizeWidthOfChildren_WidgetFlag |
                                 resizeToParentWidth_WidgetFlag | arrangeVertical_WidgetFlag);
    }
    iBool haveDetailPanels = iFalse;
    iBool previousWasPanel = iFalse;
    /* Create panel contents based on provided items. */
    for (size_t i = 0; itemsNullTerminated[i].label; i++) {
        const iMenuItem *item = &itemsNullTerminated[i];
        /* Subpanels need a special button to go with the detail panel. */
        if (equal_Command(item->label, "panel")) {
            haveDetailPanels = iTrue;
            const char    *id       = cstr_Command(item->label, "id");
            const int      collapse = argLabel_Command(item->label, "collapse");
            const iString *label    = hasLabel_Command(item->label, "text")
                                          ? collect_String(suffix_Command(item->label, "text"))
                                          : collectNewFormat_String("${%s}", id);
            iLabelWidget *button =
                addChildFlags_Widget(topPanel,
                                     iClob(makePanelButton_(cstr_String(label), "panel.open")),
                                     (previousWasPanel ? borderTop_WidgetFlag : 0) |
                                     (collapse ? collapse_WidgetFlag : 0));
            setId_Widget((iWidget *) button, format_CStr("%s.button", id));
            setChevron_LabelWidget(button, iTrue);
            const iChar icon = toInt_String(string_Command(item->label, "icon"));
            if (icon) {
                setIcon_LabelWidget(button, icon);
                as_Widget(button)->borderPad[0] = as_Widget(button)->borderPad[2] =
                    textOffset_LabelWidget(button);
            }
            if (hasLabel_Command(item->label, "iconcolor")) {
                setIconColor_LabelWidget(button, argLabel_Command(item->label, "iconcolor"));
            }
            iWidget *panel = addChildPanel_(detailStack, button, NULL);
            if (argLabel_Command(item->label, "noscroll")) {
                setFlags_Widget(panel, overflowScrollable_WidgetFlag, iFalse);
            }
            if (hasLabel_Command(item->label, "buttonid")) {
                setId_Widget(as_Widget(button), cstr_Command(item->label, "buttonid"));
            }
            makePanelItems_Mobile(panel, item->data);
            removeBorderFromLastChild_(panel);
            previousWasPanel = iTrue;
        }
        else {
            makePanelItem_Mobile(topPanel, item);
            previousWasPanel = iFalse;
        }
    }
    removeBorderFromLastChild_(topPanel);
    /* Actions. */
    if (numActions) {
        /* Some actions go in the navigation bar and some go on the top panel. */
        const iMenuItem *cancelItem = findDialogCancelAction_(actions, numActions);
        const iMenuItem *defaultItem = &actions[numActions - 1];
        iAssert(defaultItem);
        if (defaultItem && !cancelItem) {
            setTextCStr_LabelWidget(naviBack, defaultItem->label);
            setCommand_LabelWidget(naviBack, collectNewCStr_String(defaultItem->command));
            setFlags_Widget(naviBack, alignLeft_WidgetFlag, iFalse);
            setFlags_Widget(naviBack, alignRight_WidgetFlag, iTrue);
            setIcon_LabelWidget(naviBack, 0);
            setFont_LabelWidget(naviBack, labelBoldFont_());
        }
        else if (defaultItem && defaultItem != cancelItem) {
            if (!haveDetailPanels) {
                setTextCStr_LabelWidget(naviBack, cancelItem->label);
                setCommand_LabelWidget(naviBack, collectNewCStr_String(cancelItem->command
                                                                       ? cancelItem->command
                                                                       : "cancel"));
            }
            iLabelWidget *defaultButton = new_LabelWidget(defaultItem->label, defaultItem->command);
            setFont_LabelWidget(defaultButton, labelBoldFont_());
            setFlags_Widget(defaultButton,
                            frameless_WidgetFlag | extraPadding_WidgetFlag |
                                noBackground_WidgetFlag | collapse_WidgetFlag,
                            iTrue);
            addChildFlags_Widget(naviActions, iClob(defaultButton), 0);
            updateSize_LabelWidget(defaultButton);
        }
        /* All other actions are added as buttons. */
        iBool needPadding = iTrue;
        for (size_t i = 0; i < numActions; i++) {
            const iMenuItem *act = &actions[i];
            if (act == cancelItem || act == defaultItem) {
                continue;
            }
            const char *label = act->label;
            if (*label == '*' || *label == '&') {
                continue; /* Special value selection items for a Question dialog. */
            }
            if (!iCmpStr(label, "---")) {
                continue; /* Separator. */
            }
            if (needPadding) {
                makePanelItem_Mobile(topPanel, &(iMenuItem){ "padding" });
                needPadding = iFalse;
            }
            const iBool isToggle = startsWith_CStr(label, "!");
            if (act->command || isToggle) {
                makePanelItem_Mobile(
                    topPanel,
                    &(iMenuItem){ isToggle
                                      ? format_CStr("toggle id:%s", act->label + 1)
                                      : format_CStr("button text:" uiTextAction_ColorEscape "%s",
                                                    act->label),
                                  0,
                                  0,
                                  isToggle ? act->label + 1 : act->command });
            }
        }
    }
    removeBorderFromLastChild_(topPanel);
    /* Finalize the layout. */
    if (parentWidget) {
        addChild_Widget(parentWidget, iClob(panels));
    }
    mainDetailSplitHandler_(mainDetailSplit, "window.resized"); /* make it resize the split */
    updatePanelSheetMetrics_(panels);
    arrange_Widget(panels);
    if (!isFullHeight) {
        arrange_Widget(panels);
    }
//    printTree_Widget(panels);
}

/*
         Landscape Layout                 Portrait Layout

┌─────────┬──────Detail─Stack─────┐    ┌─────────┬ ─ ─ ─ ─ ┐
│         │┌───────────────────┐  │    │         │Detail
│         ││┌──────────────────┴┐ │    │         │Stack    │
│         │││┌──────────────────┴┐│    │         │┌──────┐
│         ││││                   ││    │         ││┌─────┴┐│
│         ││││                   ││    │         │││      │
│Top Panel││││                   ││    │Top Panel│││      ││
│         ││││      Panels       ││    │         │││Panels│
│         ││││                   ││    │         │││      ││
│         │└┤│                   ││    │         │││      │
│         │ └┤                   ││    │         │└┤      ││
│         │  └───────────────────┘│    │         │ └──────┘
└─────────┴───────────────────────┘    └─────────┴ ─ ─ ─ ─ ┘
                                                  underneath

In portrait, top panel and detail stack are all stacked together.
*/

void setupMenuTransition_Mobile(iWidget *sheet, iBool isIncoming) {
    if (!isUsingPanelLayout_Mobile()) {
        return;
    }
    const iBool isHorizPanel = (flags_Widget(sheet) & horizontalOffset_WidgetFlag) != 0;
    if (isHorizPanel && isLandscape_App()) {
        return;
    }
    const int maxOffset = isHorizPanel            ? width_Widget(sheet)
                          : isPortraitPhone_App() ? height_Widget(sheet)
                                                  : (4 * gap_UI);
    setFlags2_Widget(sheet,
                     fadeWithVisualOffset_WidgetFlag2,
                     !isHorizPanel && !isPortraitPhone_App());
    if (isIncoming) {
        setVisualOffset_Widget(sheet, maxOffset, 0, 0);
        setVisualOffset_Widget(sheet, 0, 330, easeOut_AnimFlag | softer_AnimFlag);
    }
    else {
        const iBool wasDragged = iAbs(value_Anim(&sheet->visualOffset) - 0) > 1;
        setVisualOffset_Widget(sheet,
                               maxOffset,
                               wasDragged ? 100 : 200,
                               wasDragged ? 0 : easeIn_AnimFlag | softer_AnimFlag);
    }
}

void setupSheetTransition_Mobile(iWidget *sheet, int flags) {
    if (isPromoted_Widget(sheet) && isExtraWindowSizeInfluencer_Widget(sheet)) {
        /* This has been promoted to a window, shouldn't animate it. */
        return;
    }
    const iBool isIncoming = (flags & incoming_TransitionFlag) != 0;
    const int   dir        = flags & dirMask_TransitionFlag;
    if (isIncoming && sheet->root && parent_Widget(sheet) == sheet->root->widget) {
        showReadingBars_Root(sheet->root, iFalse);
    }
    if (!isUsingPanelLayout_Mobile()) {
        if (prefs_App()->uiAnimations) {
            setFlags_Widget(sheet, horizontalOffset_WidgetFlag, iFalse);
            const int offscreenShift = (dir == top_TransitionDir ? -height_Widget(sheet)
                                                                 : height_Widget(sheet));
            if (isIncoming) {
                setVisualOffset_Widget(sheet, offscreenShift, 0, 0);
                setVisualOffset_Widget(sheet, 0, 200, easeOut_AnimFlag | softer_AnimFlag);
            }
            else {
                setVisualOffset_Widget(sheet, offscreenShift, 200, easeIn_AnimFlag);
            }
        }
        return;
    }
    setFlags_Widget(sheet,
                    horizontalOffset_WidgetFlag,
                    dir == right_TransitionDir || dir == left_TransitionDir);
    if (isIncoming) {
        switch (dir) {
            case right_TransitionDir:
                setVisualOffset_Widget(sheet, size_Root(sheet->root).x, 0, 0);
                break;
            case left_TransitionDir:
                setVisualOffset_Widget(sheet, -size_Root(sheet->root).x, 0, 0);
                break;
            case top_TransitionDir:
                setVisualOffset_Widget(
                    sheet, -bottom_Rect(boundsWithoutVisualOffset_Widget(sheet)), 0, 0);
                break;
            case bottom_TransitionDir:
                setVisualOffset_Widget(sheet, height_Widget(sheet), 0, 0);
                break;
        }
        setVisualOffset_Widget(sheet, 0, deviceType_App() == tablet_AppDeviceType ? 350 : 275,
                               easeOut_AnimFlag | softer_AnimFlag);
    }
    else {
        switch (dir) {
            case right_TransitionDir: {
                const iBool wasDragged = iAbs(value_Anim(&sheet->visualOffset)) > 0;
                setVisualOffset_Widget(sheet, size_Root(sheet->root).x, wasDragged ? 100 : 200,
                                       wasDragged ? 0 : easeIn_AnimFlag);
                break;
            }
            case left_TransitionDir:
                setVisualOffset_Widget(sheet, -size_Root(sheet->root).x, 200, easeIn_AnimFlag);
                break;
            case top_TransitionDir:
                setVisualOffset_Widget(sheet,
                                       -bottom_Rect(boundsWithoutVisualOffset_Widget(sheet)),
                                       200,
                                       easeIn_AnimFlag);
                break;
            case bottom_TransitionDir:
                setVisualOffset_Widget(sheet, height_Widget(sheet), 200, easeIn_AnimFlag);
                break;
        }
    }
}

#if !defined (iPlatformAppleMobile) && !defined (iPlatformAndroidMobile)
void safeAreaInsets_Mobile(float *left, float *top, float *right, float *bottom) {
    if (left) *left = 0;
    if (top) *top = 0;
    if (right) *right = 0;
    if (bottom) *bottom = 0;
}
#endif

int leftSafeInset_Mobile(void) {
#if defined (iPlatformMobile)
    float left;
    safeAreaInsets_Mobile(&left, NULL, NULL, NULL);
    return iRound(left);
#else
    return 0;
#endif
}

int rightSafeInset_Mobile(void) {
#if defined (iPlatformMobile)
    float right;
    safeAreaInsets_Mobile(NULL, NULL, &right, NULL);
    return iRound(right);
#else
    return 0;
#endif
}

int topSafeInset_Mobile(void) {
#if defined (iPlatformMobile)
    float top;
    safeAreaInsets_Mobile(NULL, &top, NULL, NULL);
    return iRound(top);
#else
    return 0;
#endif
}

int bottomSafeInset_Mobile(void) {
#if defined (iPlatformMobile)
    float bot;
    safeAreaInsets_Mobile(NULL, NULL, NULL, &bot);
    return iRound(bot);
#else
    return 0;
#endif
}

#if !defined (iPlatformAppleMobile)
iBool isSupported_SystemMenu(void) {
    return iFalse;
}

iBool makePopup_SystemMenu(iWidget *owner) {
    iUnused(owner);
    return iFalse;
}

void setRect_SystemMenu(iWidget *owner, iRect anchorRect) {
    iUnused(owner, anchorRect);
}

void setHidden_SystemMenu(iWidget *owner, iBool hide) {
    iUnused(owner, hide);
}

void updateItems_SystemMenu(iWidget *owner, const iMenuItem *items, size_t n) {
    iUnused(owner);
}

void releasePopup_SystemMenu(iWidget *owner) {
    iUnused(owner);
}
#endif /* !iPlatformAppleMobile */

static iBool isCoveredOnTop_SystemMenu_(const iWidget *button) {
    /* Native buttons are above everything, so a custom popup drawn over the button blocks it. */
    const iPtrArray *onTop = onTop_Root(button->root);
    size_t           first = 0;
    for (const iWidget *w = button; w; w = w->parent) {
        if (w->flags & keepOnTop_WidgetFlag) {
            const size_t pos = indexOf_PtrArray(onTop, w);
            if (pos != iInvalidPos) {
                first = pos + 1;
                break;
            }
        }
    }
    const iRect bounds = bounds_Widget(button);
    for (size_t i = first; i < size_PtrArray(onTop); i++) {
        const iWidget *top = constAt_PtrArray(onTop, i);
        if (isVisible_Widget(top) && isOverlapping_Rect(bounds, bounds_Widget(top))) {
            return iTrue;
        }
    }
    return iFalse;
}

static iBool isNonModalSheet_(const iWidget *d) {
    /* For example, an input prompt that has been tapped outside of. */
    return (d->flags2 & sheet_WidgetFlag2) && (~d->flags & mouseModal_WidgetFlag) &&
           (~d->flags2 & fadeBackground_WidgetFlag2);
}

void updateAfterBoundsChange_SystemMenu(iWidget *owner) {
    iAssert(isSupported_SystemMenu());
    //printf("updating bounds of sysmenu owner %p\n", owner);
    iAssert(flags_Widget(owner) & nativeMenu_WidgetFlag);
    iWidget *parent = parent_Widget(owner);
    if (isInstance_Object(parent, &Class_LabelWidget)) {
        const iWidget *menuFocusRoot   = focusRoot_Widget(parent);
        const iWidget *activeFocusRoot = focusRoot_Widget(root_Widget(parent));
//        printf("--- menuFocusRoot: ");
//        identify_Widget(menuFocusRoot);
//        printf("--- activeFocusRoot: ");
//        identify_Widget(activeFocusRoot);
        if (!isVisible_Widget(parent) || isDisabled_Widget(parent) ||
            isCoveredOnTop_SystemMenu_(parent) ||
            /* other focus root blocks the parent? */
            (menuFocusRoot != activeFocusRoot && !isNonModalSheet_(activeFocusRoot) &&
             !(hasParent_Widget(menuFocusRoot, activeFocusRoot) ||
               userData_Object(parent) == activeFocusRoot /* navigation bar buttons */))) {
            setHidden_SystemMenu(owner, iTrue);
        }
        else {
            setRect_SystemMenu(owner, bounds_Widget(parent));
            setHidden_SystemMenu(owner, iFalse);
        }
    }
    else {
        /* This is probably a submenu so it's not attached to any onscreen button. */
    }
}
