/* Copyright 2025 Jaakko Keränen <jaakko.keranen@iki.fi>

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

#include "gamepad.h"

#if defined (LAGRANGE_USE_GAMEPAD)

#include "app.h"
#include "command.h"
#include "documentwidget.h"
#include "inputwidget.h"
#include "keyboardwidget.h"
#include "labelwidget.h"
#include "render/paint.h"
#include <lagrange/resources.h>
#include "util.h"
#include "window.h"

#include <the_Foundation/ptrset.h>
#include <SDL3/SDL.h>

int actions_Gamepad[max_GamepadAction] = {
    SDL_GAMEPAD_BUTTON_SOUTH,
    SDL_GAMEPAD_BUTTON_WEST,
    SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_START,
    SDL_GAMEPAD_BUTTON_NORTH | triggerMod_Gamepad,
    SDL_GAMEPAD_BUTTON_BACK,
    SDL_GAMEPAD_BUTTON_EAST | triggerMod_Gamepad,
    SDL_GAMEPAD_BUTTON_NORTH,
};

int findAction_Gamepad(int button, iBool trigger) {
    for (int i = 0; i < max_GamepadAction; i++) {
        if (actions_Gamepad[i] == (button | (trigger ? triggerMod_Gamepad : 0))) {
            return i;
        }
    }
    return unassigned_Gamepad;
}

/*----------------------------------------------------------------------------------------------*/

struct Impl_Gamepad {
    SDL_Gamepad *ctl;
    SDL_JoystickID joyIndex; /* instance ID; 0 when no gamepad is open */
    iWindow *window; /* TODO: we assume there is one window and it won't change; must fix! */
    iPtrSet *openMenus;
    float    scrollSpeed;
    float    scrollAccum; /* pixels */
    iBool    isScrollCancelled;
    float    pointerSpeed[2]; /* pixels */
    iAnim    pointerf[2];     /* pixels */
    iInt2    pointer;         /* points (for SDL event) */
    iInt2    lastPointer;     /* points (for SDL event) */
    iAnim    opacity;
    uint32_t buttons; /* currently down; bits */
    iBool    rightTrigger;
    /* Graphics: */
    SDL_Texture *pointerTexture;
};

iDefineTypeConstruction(Gamepad);

static iBool wasInited_;

static void ticker_Gamepad_ (void *);
static void animate_Gamepad_(void *);

static iRoot *root_Gamepad_(const iGamepad *d) {
    return d->window->roots[0];
}

static void open_Gamepad_(iGamepad *d, SDL_JoystickID instanceId) {
    iAssert(d->joyIndex == 0);
    d->joyIndex = instanceId;
    d->ctl      = SDL_OpenGamepad(instanceId);
    char guid[64];
    SDL_GUIDToString(SDL_GetGamepadGUIDForID(instanceId), guid, sizeof(guid));
    const int type = SDL_GetGamepadType(d->ctl);
    fprintf(stderr,
            "[Gamepad] using controller: %s (type:%d, GUID:%s)\n",
            SDL_GetGamepadNameForID(instanceId),
            type,
            guid);
    d->isScrollCancelled = iFalse;
}

static void close_Gamepad_(iGamepad *d) {
    if (d->ctl) {
        SDL_CloseGamepad(d->ctl);
        d->ctl      = NULL;
        d->joyIndex = 0;
        fprintf(stderr, "[Gamepad] controller disconnected\n");
    }
}

static void updateHover_Gamepad_(iGamepad *d) {
    const iRoot *root = root_Gamepad_(d);
    iWidget *w = hitChild_Widget(root->widget, coord_Window(d->window, d->pointer.x, d->pointer.y));
    if (isHoverable_Widget(w)) {
        setHover_Widget(w);
    }
}

static void addTicker_Gamepad_(iGamepad *d) {
    addTickerRoot_App(ticker_Gamepad_, root_Gamepad_(d), d);
}

void movePointer_Gamepad(iGamepad *d, iInt2 coord, int span) {
    if (!isConnected_Gamepad(d) || !d->window) return;
    setValue_Anim(&d->pointerf[0], coord.x, span);
    setValue_Anim(&d->pointerf[1], coord.y, span);
    d->pointer = divf_I2(coord, d->window->pixelRatio);
    const iInt2 delta = sub_I2(d->pointer, d->lastPointer);
    SDL_PushEvent((SDL_Event *) &(SDL_MouseMotionEvent) {
        .type      = SDL_EVENT_MOUSE_MOTION,
        .which     = mouseId_Gamepad,
        .windowID  = id_Window(d->window),
        .x         = d->pointer.x,
        .y         = d->pointer.y,
        .xrel      = delta.x,
        .yrel      = delta.y,
    });
    d->lastPointer = d->pointer;
    animate_Gamepad_(d);
}

void movePointerOntoWidget_Gamepad(iGamepad *d, iWidget *widget, int span) {
    if (isConnected_Gamepad(d) && widget) {
        const iInt2 mid = mid_Rect(boundsWithoutVisualOffset_Widget(widget));
        movePointer_Gamepad(d, mid, span);
        setHover_Widget(widget);
    }
}

static void pointerOntoFocus_Gamepad_(iGamepad *d) {
    if (isConnected_Gamepad(d)) {
        movePointerOntoWidget_Gamepad(d, focus_Widget(), 100);
    }
}

static void ticker_Gamepad_(void *context) {
    iGamepad *d = context;
    const float elapsed = elapsedSinceLastTicker_App() / 1000.0f;
    if (d->isScrollCancelled) {
        d->scrollSpeed = 0;
    }
    d->scrollAccum += d->scrollSpeed * 250 * gap_UI * elapsed;
    const float maxPointer[2] = { d->window->size.x, d->window->size.y };
    iForIndices(i, d->pointerf) {
        iAnim *pf = &d->pointerf[i];
        float val = targetValue_Anim(pf);
        val += d->pointerSpeed[i] * 100 * gap_UI * elapsed;
        val = iClamp(val, 0, maxPointer[i]);
        if (isFinished_Anim(pf)) {
            setValue_Anim(pf, val, 0);
        }
        else {
            pf->to = val;
        }
    }
    /* Post a wheel scroll event. */ {
        const int pixels = (int)(fabs(d->scrollAccum)) * iSign(d->scrollAccum);
        if (pixels) {
            updateHover_Gamepad_(d);
            SDL_PushEvent((SDL_Event *) &(SDL_MouseWheelEvent) {
                .type      = SDL_EVENT_MOUSE_WHEEL,
                .which     = mouseId_Gamepad,
                .windowID  = id_Window(d->window),
                .direction = (SDL_MouseWheelDirection) perPixel_MouseWheelFlag,
                .y         = -pixels,
                .mouse_x   = d->pointer.x,
                .mouse_y   = d->pointer.y,
            });
            d->scrollAccum -= pixels;
        }
    }
    /* Post pointer movement. */ {
        d->pointer.x = (int) (value_Anim(&d->pointerf[0]) / d->window->pixelRatio);
        d->pointer.y = (int) (value_Anim(&d->pointerf[1]) / d->window->pixelRatio);
        const iInt2 delta = sub_I2(d->lastPointer, d->pointer);
        if (delta.x || delta.y) {
            SDL_PushEvent((SDL_Event *) &(SDL_MouseMotionEvent) {
                .type      = SDL_EVENT_MOUSE_MOTION,
                .which     = mouseId_Gamepad,
                .windowID  = id_Window(d->window),
                .x         = d->pointer.x,
                .y         = d->pointer.y,
                .xrel      = delta.x,
                .yrel      = delta.y,
            });
            d->lastPointer = d->pointer;
            postRefresh_Window(d->window);
        }
    }
    if (d->scrollSpeed || d->pointerSpeed[0] || d->pointerSpeed[1]) {
        /* Keep scrolling. */
        addTicker_Gamepad_(d);
    }
}

static void animate_Gamepad_(void *context) {
    iGamepad *d = context;
    postRefresh_Window(d->window);
    if (!isFinished_Anim(&d->opacity) || !isFinished_Anim(&d->pointerf[0]) ||
        !isFinished_Anim(&d->pointerf[1])) {
        addTickerRoot_App(animate_Gamepad_, root_Gamepad_(d), context);
    }
}

static void showPointer_Gamepad_(iGamepad *d) {
    if (targetValue_Anim(&d->opacity) < 1) {
        setValue_Anim(&d->opacity, 1, 160);
        animate_Gamepad_(d);
    }
    /* TODO: Fade the pointer away after some time .*/
}

static void hidePointer_Gamepad_(iGamepad *d, iBool completely) {
    if (targetValue_Anim(&d->opacity) > 0) {
        setValue_Anim(&d->opacity, completely ? 0.f : 0.25f, 320);
        animate_Gamepad_(d);
    }
}

/*-----------------------------------------------------------------------------------------------*/

static iBool sdlInit_(void) {
    if (!wasInited_) {
        SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "0"); /* sensor data is not needed */
        SDL_SetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "0");     /* don't wake every 1 ms */
        if (!SDL_Init(SDL_INIT_GAMEPAD)) {
            fprintf(stderr, "[Gamepad] failed to initialize: %s\n", SDL_GetError());
            return iFalse;
        }
        wasInited_ = iTrue;
    }
    return iTrue;
}

void init_Gamepad(iGamepad *d) {
    d->ctl            = NULL;
    d->joyIndex       = 0;
    d->scrollSpeed    = 0;
    d->scrollAccum    = 0;
    d->rightTrigger   = iFalse;
    d->window         = (iWindow *) constFront_PtrArray(mainWindows_App());
    d->openMenus      = new_PtrSet();
    init_Anim(&d->opacity, 0);
    /* Place the soft pointer at the center of the window. */
    d->pointer     = mid_Rect(initSize_Rect(d->window->size.x / d->window->pixelRatio,
                                            d->window->size.y / d->window->pixelRatio));
    d->lastPointer = d->pointer;
    init_Anim(&d->pointerf[0], d->pointer.x * d->window->pixelRatio);
    init_Anim(&d->pointerf[1], d->pointer.y * d->window->pixelRatio);
    setFlags_Anim(&d->pointerf[0], easeOut_AnimFlag, iTrue);
    setFlags_Anim(&d->pointerf[1], easeOut_AnimFlag, iTrue);
    d->buttons = 0;
    if (!sdlInit_()) {
        d->pointerTexture = NULL;
        return;
    }
    SDL_SetGamepadEventsEnabled(true);
    d->pointerTexture = makeTextureFromImageData_Window(d->window, &imagePointer_Resources);
    /* Look for gamepads. */
    int numGamepads = 0;
    SDL_JoystickID *gamepads = SDL_GetGamepads(&numGamepads);
    if (gamepads) {
        if (numGamepads > 0) {
            open_Gamepad_(d, gamepads[0]);
        }
        SDL_free(gamepads);
    }
}

void deinit_Gamepad(iGamepad *d) {
    close_Gamepad_(d);
    delete_PtrSet(d->openMenus);
    if (wasInited_) {
        SDL_SetGamepadEventsEnabled(false);
        SDL_DestroyTexture(d->pointerTexture);
    }
}

iBool isAvailable_Gamepad(void) {
    if (!sdlInit_()) return iFalse;
    SDL_UpdateGamepads();
    int numGamepads = 0;
    SDL_JoystickID *gamepads = SDL_GetGamepads(&numGamepads);
    if (gamepads) {
        SDL_free(gamepads);
    }
    return numGamepads > 0;
}

iBool isConnected_Gamepad(const iGamepad *d) {
    return d && d->ctl != NULL;
}

int pollInterval_Gamepad(const iGamepad *d) {
    if (!d || !wasInited_) {
        return 0;
    }
    return isConnected_Gamepad(d) ? 16 : 1000;
}

void update_Gamepad(iGamepad *d) {
    if (d && wasInited_) {
        SDL_UpdateGamepads();
    }
}

iBool isPointing_Gamepad(const iGamepad *d) {
    return isConnected_Gamepad(d) && targetValue_Anim(&d->opacity) > 0.5f;
}

iInt2 pointerCoord_Gamepad(const iGamepad *d) {
    return isConnected_Gamepad(d) ? coord_Window(d->window, d->pointer.x, d->pointer.y) : zero_I2();
}

int modState_Gamepad(const iGamepad *d) {
    return isConnected_Gamepad(d) && d->rightTrigger ? SDL_KMOD_SHIFT : 0;
}

const char *buttonName_Gamepad(const iGamepad *d, int sdlGameControllerButton) {
    iUnused(d);
    iString bstr;
    initCStr_String(&bstr, SDL_GetGamepadStringForButton(sdlGameControllerButton));
    iString *name = upper_String(&bstr);
    deinit_String(&bstr);
    return cstrCollect_String(name);
}

static iBool moveFocusToDirection_Gamepad_(iGamepad *d, int button) {
    if (focus_Widget() && isInstance_Object(focus_Widget(), &Class_DocumentWidget)) {
        setFocus_Widget(NULL);
    }
    if (!focus_Widget()) {
        /* If a dialog or sidebar is open, place the focus there. */
        iWidget *focusable =
            !isEmpty_PtrSet(d->openMenus) ? front_PtrSet(d->openMenus) : NULL;
        if (focusable) {
            iConstForEach(ObjectList, k, children_Widget(focusable)) {
                if (flags_Widget(k.object) & focusable_WidgetFlag) {
                    setFocus_Widget((iWidget *) k.object);
                    return iTrue;
                }
            }
            return iTrue;
        }
        if (!focusable) {
            iForEach(ObjectList, j, children_Widget(root_Gamepad_(d)->widget)) {
                const iWidget *child = j.object;
                if (isVisible_Widget(child) && flags_Widget(child) & focusRoot_WidgetFlag) {
                    focusable = j.object;
                    break;
                }
            }
        }
        if (focusable) {
            setFocus_Widget(findFocusable_Widget(focusable,
                                                 button == SDL_GAMEPAD_BUTTON_DPAD_DOWN ||
                                                         button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT
                                                     ? forward_WidgetFocusDir
                                                     : backward_WidgetFocusDir));
            return iTrue;
        }
        return iFalse;
    }
    int key   = 0;
    int kmods = d->rightTrigger ? SDL_KMOD_SHIFT : 0;
    switch (button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            key = SDLK_UP;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            key = SDLK_DOWN;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            key = SDLK_LEFT;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            key = SDLK_RIGHT;
            break;
    }
    if (key) {
        emulateKeyPress_Window(d->window, key, kmods);
        return iTrue;
    }
    return iFalse;
}

static iBool isInputFocused_(void) {
    return focus_Widget() && isInstance_Object(focus_Widget(), &Class_InputWidget);
}

static iBool isPointerOnKeyboard_Gamepad_(const iGamepad *d) {
    if (isInputFocused_() && isHandheld_Platform()) {
        return contains_Widget(
            findWidget_App("keyboard"),
            init_I2(targetValue_Anim(&d->pointerf[0]), targetValue_Anim(&d->pointerf[1])));
    }
    return iFalse;
}

iBool processEvent_Gamepad(iGamepad *d, const void *sdlEvent) {
    if (!d) {
        return iFalse;
    }
    const SDL_Event *event = sdlEvent;
    switch (event->type) {
        case SDL_EVENT_GAMEPAD_ADDED: {
            const SDL_GamepadDeviceEvent *dev = &event->gdevice;
            if (!d->ctl) {
                open_Gamepad_(d, dev->which);
            }
            return iTrue;
        }
        case SDL_EVENT_GAMEPAD_REMOVED: {
            const SDL_GamepadDeviceEvent *dev = &event->gdevice;
            if (dev->which == d->joyIndex) {
                close_Gamepad_(d);
            }
            return iTrue;
        }
        default:
            break;
    }
    if (isCommand_UserEvent(sdlEvent, "menu.opened")) {
        insert_PtrSet(d->openMenus, pointer_Command(command_UserEvent(sdlEvent)));
        return iFalse;
    }
    else if (isCommand_UserEvent(sdlEvent, "menu.closed")) {
        remove_PtrSet(d->openMenus, pointer_Command(command_UserEvent(sdlEvent)));
        return iFalse;
    }
    if (!isConnected_Gamepad(d)) {
        return iFalse;
    }
    if (isCommand_UserEvent(sdlEvent, "focus.gained")) {
        pointerOntoFocus_Gamepad_(d);
        return iFalse;
    }
    switch (event->type) {
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            const SDL_GamepadAxisEvent *axis = &event->gaxis;
            // printf("[Gamepad] axis:%d value:%d\n", axis->axis, axis->value);
            if (axis->axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
                const iBool isDown = axis->value > (SDL_JOYSTICK_AXIS_MAX / 2);
                if (d->rightTrigger != isDown) {
                    d->rightTrigger = isDown;
                    SDL_PushEvent((SDL_Event *) &(SDL_KeyboardEvent) {
                        .type     = isDown ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP,
                        .key      = SDLK_LSHIFT,
                        .mod      = 0,
                        .windowID = id_Window(d->window),
                    });
                }
                return iTrue;
            }
            const float deadZone = 0.1f;
            float norm = axis->value / (float) SDL_JOYSTICK_AXIS_MAX;
            const int pointerAxis = (axis->axis == SDL_GAMEPAD_AXIS_LEFTY ? 1 : 0);
            if (fabs(norm) < deadZone) {
                if (axis->axis == SDL_GAMEPAD_AXIS_RIGHTY &&
                    !(d->buttons & ((1 << SDL_GAMEPAD_BUTTON_DPAD_UP) |
                                    (1 << SDL_GAMEPAD_BUTTON_DPAD_DOWN)))) {
                    /* A resting stick sends a stream of small changes. */
                    if (d->scrollSpeed != 0) {
                        updateHover_Gamepad_(d);
                    }
                    d->scrollSpeed = 0;
                    d->isScrollCancelled = iFalse;
                }
                else if (axis->axis == SDL_GAMEPAD_AXIS_LEFTX ||
                         axis->axis == SDL_GAMEPAD_AXIS_LEFTY) {
                    d->pointerSpeed[pointerAxis] = 0;
                }
                return iTrue;
            }
            norm = iClamp((norm - iSign(norm) * deadZone) / (1.0f - deadZone), -1.0f, 1.0f);
            if (axis->axis == SDL_GAMEPAD_AXIS_RIGHTY) {
                d->scrollSpeed = norm * norm * iSignf(norm);
                hidePointer_Gamepad_(d, iTrue);
                addTicker_Gamepad_(d);
                updateHover_Gamepad_(d);
            }
            else if (axis->axis == SDL_GAMEPAD_AXIS_LEFTX ||
                     axis->axis == SDL_GAMEPAD_AXIS_LEFTY) {
                d->pointerSpeed[pointerAxis] = norm;
                /* Moving the pointer resets focus unless we're on an input field, in which
                   case the keyboard is visible. */
                if (focus_Widget() && !isInstance_Object(focus_Widget(), &Class_InputWidget)) {
                    setFocus_Widget(NULL);
                }
                showPointer_Gamepad_(d);
                addTicker_Gamepad_(d);
            }
            return iTrue;
        }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            const SDL_GamepadButtonEvent *but = &event->gbutton;
            const int   modButton = but->button | (d->rightTrigger ? triggerMod_Gamepad : 0);
            const iBool isPress   = but->down;
            iChangeFlags(d->buttons, 1 << but->button, isPress);
            if (but->button == SDL_GAMEPAD_BUTTON_DPAD_LEFT && isPress) {
                if (isPointerOnKeyboard_Gamepad_(d)) {
                    if (moveHover_KeyboardWidget(findWidget_App("keyboard"), left_Direction)) {
                        return iTrue;
                    }
                }
                if (moveFocusToDirection_Gamepad_(d, but->button)) return iTrue;
                postCommand_Root(root_Gamepad_(d), "navigate.back");
            }
            else if (but->button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT && isPress) {
                if (isPointerOnKeyboard_Gamepad_(d)) {
                    if (moveHover_KeyboardWidget(findWidget_App("keyboard"), right_Direction)) {
                        return iTrue;
                    }
                }
                if (moveFocusToDirection_Gamepad_(d, but->button)) return iTrue;
                postCommand_Root(root_Gamepad_(d), "navigate.forward");
            }
            else if (but->button == SDL_GAMEPAD_BUTTON_DPAD_UP) {
                if (isPress) {
                    if (isInputFocused_()) {
                        if (isPointerOnKeyboard_Gamepad_(d)) {
                            iKeyboardWidget *keyboard = findWidget_App("keyboard");
                            if (keyboard) {
                                const iRect target = keyRectAtX_KeyboardWidget(
                                    keyboard, targetValue_Anim(&d->pointerf[0]), iInvalidPos, -1);
                                if (!isEmpty_Rect(target)) {
                                    movePointer_Gamepad(
                                        d, addY_I2(mid_Rect(target), height_Rect(target) / 4), 100);
                                }
                                else {
                                    movePointerOntoWidget_Gamepad(d, focus_Widget(), 100);
                                }
                            }
                        }
                        return iTrue;
                    }
                    if (d->rightTrigger) {
                        postCommand_Root(root_Gamepad_(d), "zoom.delta arg:10");
                        return iTrue;
                    }
                    if (moveFocusToDirection_Gamepad_(d, but->button)) return iTrue;
                }
                d->scrollSpeed = (isPress ? -0.75f : 0);
                addTicker_Gamepad_(d);
            }
            else if (but->button == SDL_GAMEPAD_BUTTON_DPAD_DOWN) {
                if (isPress) {
                    if (isInputFocused_()) {
                        iKeyboardWidget *keyboard = findWidget_App("keyboard");
                        if (keyboard) {
                            const size_t fromRow =
                                isPointerOnKeyboard_Gamepad_(d) ? iInvalidPos : 0;
                            const int   offset = isPointerOnKeyboard_Gamepad_(d) ? +1 : 0;
                            const iRect target = keyRectAtX_KeyboardWidget(
                                keyboard, targetValue_Anim(&d->pointerf[0]), fromRow, offset);
                            if (!isEmpty_Rect(target)) {
                                movePointer_Gamepad(
                                    d, addY_I2(mid_Rect(target), height_Rect(target) / 4), 100);
                            }
                            return iTrue;
                        }
                    }
                    if (d->rightTrigger) {
                        postCommand_Root(root_Gamepad_(d), "zoom.delta arg:-10");
                        return iTrue;
                    }
                    if (moveFocusToDirection_Gamepad_(d, but->button)) return iTrue;
                }
                d->scrollSpeed = (isPress ? 0.75f : 0);
                addTicker_Gamepad_(d);
            }
            else if (but->button == SDL_GAMEPAD_BUTTON_RIGHT_STICK && isPress) {
                if (d->scrollSpeed < 0) {
                    postCommand_Root(root_Gamepad_(d), "scroll.top smooth:1");
                    d->isScrollCancelled = iTrue;
                }
                else if (d->scrollSpeed > 0) {
                    postCommand_Root(root_Gamepad_(d), "scroll.bottom smooth:1");
                    d->isScrollCancelled = iTrue;
                }
            }
            else if (but->button == SDL_GAMEPAD_BUTTON_NORTH && isPress && isInputFocused_() &&
                     isPointerOnKeyboard_Gamepad_(d)) {
                SDL_PushEvent((SDL_Event *) &(SDL_TextInputEvent) {
                    .type     = SDL_EVENT_TEXT_INPUT,
                    .windowID = id_Window(d->window),
                    .text     = " ",
                });
                return iTrue;
            }
            else if ((but->button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER ||
                      but->button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) &&
                     isPress) {
                iKeyboardWidget *keyboard = findWidget_App("keyboard");
                if (isVisible_Widget(keyboard)) {
                    cyclePage_KeyboardWidget(
                        keyboard, but->button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER ? -1 : +1);
                }
                else if (isVisible_Widget(findWidget_App("sidebar"))) {
                    postCommandf_Root(root_Gamepad_(d),
                                      "sidebar.cycle arg:%d",
                                      but->button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER ? -1 : +1);
                }
                else {
                    postCommand_Root(root_Gamepad_(d),
                                     but->button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER
                                         ? "tabs.prev"
                                         : "tabs.next");
                }
            }
            else if (modButton == actions_Gamepad[primary_GamepadAction] ||
                     modButton == actions_Gamepad[secondary_GamepadAction]) {
                if (value_Anim(&d->opacity) < 0.5f) {
                    /* If the pointer is invisible, it must appear first. */
                    if (!focus_Widget()) {
                        showPointer_Gamepad_(d);
                        return iTrue;
                    }
                }
                d->isScrollCancelled = iFalse;
                const int mouseButton =
                    (modButton == actions_Gamepad[primary_GamepadAction] ? SDL_BUTTON_LEFT
                                                                         : SDL_BUTTON_RIGHT);
                SDL_PushEvent((SDL_Event *) &(SDL_MouseButtonEvent) {
                    .type     = (isPress ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP),
                    .which    = mouseId_Gamepad,
                    .windowID = id_Window(d->window),
                    .button   = mouseButton,
                    .down     = (isPress ? true : false),
                    .clicks   = 1,
                    .x        = d->pointer.x,
                    .y        = d->pointer.y,
                });
                updateHover_Gamepad_(d);
            }
            else if (modButton == actions_Gamepad[openNavMenu_GamepadAction] && isPress) {
                iRoot *root = root_Gamepad_(d);
                setValue_Anim(&d->opacity, 0.25f, 0);
                showToolbar_Root(root, iTrue);
                iWidget *nav = findChild_Widget(root->widget, "toolbar.navmenu");
                if (nav) {
                    emulateMouseClick_Widget(nav, SDL_BUTTON_LEFT);
                }
                else {
                    /* Show the desktop main menu? */
                }
            }
            else if (modButton == actions_Gamepad[openSidebar_GamepadAction] && isPress) {
                hidePointer_Gamepad_(d, iFalse);
                postCommand_Root(root_Gamepad_(d), "sidebar.toggle");
            }
            else if (modButton == actions_Gamepad[reloadPage_GamepadAction] && isPress) {
                postCommand_Root(root_Gamepad_(d), "document.reload");
            }
            else if (modButton == actions_Gamepad[cancel_GamepadAction] && isPress) {
                emulateKeyPress_Window(d->window, SDLK_ESCAPE, 0);
            }
            else if (modButton == actions_Gamepad[openPageMenu_GamepadAction] && isPress) {
                iRoot *root = root_Gamepad_(d);
                showToolbar_Root(root, iTrue);
                iWidget *button = findChild_Widget(root->widget, "pagemenubutton");
                if (button) {
                    emulateMouseClick_Widget(button, SDL_BUTTON_LEFT);
                }
            }
            else if (modButton == actions_Gamepad[focusUrl_GamepadAction] && isPress) {
                postCommand_Root(root_Gamepad_(d), "navigate.focus");
            }
            return iTrue;
        }
#if SDL_VERSION_ATLEAST(2, 0, 14)
        case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION: {
            /* Touchpad can be used to move cursor and perform clicks. */
            const SDL_GamepadTouchpadEvent *pad = &event->gtouchpad;
            fprintf(stderr, "[Gamepad] touchpad type:%d x:%f y:%f\n", pad->type, pad->x, pad->y);
            return iTrue;
        }
#endif
    }
    return iFalse;
}

void draw_Gamepad(const iGamepad *d) {
    if (!isConnected_Gamepad(d) || !d->pointerTexture) {
        return;
    }
    /* Draw the pointer. */
    iPaint p;
    init_Paint(&p);
    SDL_Renderer *render = renderer_Window(get_Window());
    uint8_t       alpha  = value_Anim(&d->opacity) * 255;
    const iInt2   pos    = init_I2(value_Anim(&d->pointerf[0]), value_Anim(&d->pointerf[1]));
    const iInt2   size = mulf_I2(size_SDLTexture(d->pointerTexture), 0.5f * d->window->pixelRatio);
    SDL_SetTextureAlphaMod(d->pointerTexture, alpha);
    SDL_RenderTexture(render, d->pointerTexture, NULL, &(SDL_FRect) { pos.x, pos.y, size.x, size.y });
    /* TODO: Draw button help overlay? */
}

#else

/*- Dummy --------------------------------------------------------------------------------------*/

struct Impl_Gamepad {};

iDefineTypeConstruction(Gamepad);

iBool isAvailable_Gamepad(void) {
    return iFalse;
}

void init_Gamepad   (iGamepad *d) { iUnused(d); }
void deinit_Gamepad (iGamepad *d) { iUnused(d); }
void draw_Gamepad   (const iGamepad *d) { iUnused(d); }

void movePointerOntoWidget_Gamepad(iGamepad *d, iWidget *widget, int span) {
    iUnused(d, widget, span);
}

void movePointer_Gamepad(iGamepad *d, iInt2 coord, int span) {
    iUnused(d, coord, span);
}

iBool isConnected_Gamepad(const iGamepad *d) {
    iUnused(d);
    return iFalse;
}

iBool isPointing_Gamepad(const iGamepad *d) {
    iUnused(d);
    return iFalse;
}

iInt2 pointerCoord_Gamepad(const iGamepad *d) {
    iUnused(d);
    return zero_I2();
}

int modState_Gamepad(const iGamepad *d) {
    iUnused(d);
    return 0;
}

const char *buttonName_Gamepad(const iGamepad *d, int sdlGameControllerButton) {
    iUnused(d, sdlGameControllerButton);
    return "";
}

int pollInterval_Gamepad(const iGamepad *d) {
    iUnused(d);
    return 0;
}

void update_Gamepad(iGamepad *d) {
    iUnused(d);
}

iBool processEvent_Gamepad(iGamepad *d, const void *event) {
    iUnused(d, event);
    return iFalse;
}

#endif /* LAGRANGE_USE_GAMEPAD */
