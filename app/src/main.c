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

#include "app.h"
#include "bookmarks.h"
#include "feeds.h"
#include "updater.h"

#if defined (iPlatformAppleDesktop)
#  include "platform/macos.h"
#endif
#if defined (iPlatformAppleMobile)
#  include "platform/ios.h"
#endif
#if defined (iPlatformMsys) || defined (iPlatformWindows)
#  include "platform/win32.h"
#  define SDL_MAIN_HANDLED
#endif
#if defined (LAGRANGE_ENABLE_MPG123)
#  include <mpg123.h>
#endif

#include "lagrange/core.h"
#include <the_Foundation/commandline.h>
#include <the_Foundation/tlsrequest.h>
#include <SDL3/SDL.h>
#if !defined (iPlatformTerminal)
#  include <SDL3/SDL_main.h>
#endif
#include <stdio.h>
#include <signal.h>

#if !defined (iPlatformMobile)
static void printFeedEntries_(const iPtrArray *entries) {
    iConstForEach(PtrArray, i, entries) {
        const iFeedEntry *entry = i.ptr;
        const iBookmark  *feed  = get_Bookmarks(bookmarks_App(), entry->bookmarkId);
        printf("=> %s %s %s: %s\n",
               cstr_String(&entry->url),
               cstrCollect_String(format_Time(&entry->posted, "%Y-%m-%d")),
               feed ? cstr_String(&feed->title) : "",
               cstr_String(&entry->title));
    }
}
#endif

int main(int argc, char **argv) {
#if !defined (iPlatformWindows)
    signal(SIGPIPE, SIG_IGN);
#endif
#if !defined (iPlatformTerminal)
#   if defined (iPlatformAppleDesktop)
    enableMomentumScroll_MacOS();
    registerURLHandler_MacOS();
#   endif
#   if defined (iPlatformMsys) || defined (iPlatformWindows)
    init_Win32(); /* DPI awareness, dark mode */
    SDL_SetMainReady(); /* MSYS runtime takes care of WinMain. */
#   endif
#endif
    /* Initialize libraries. */
#if defined (LAGRANGE_ENABLE_MPG123)
    mpg123_init();
#endif
#if defined (iPlatformAppleMobile)
    waitForForeground_iOS();
#endif
    initLibraries_App();
#if !defined (iPlatformMobile)
    /* SDL isn't needed for refreshing feeds. */ {
        iCommandLine *args = new_CommandLine(argc, argv);
        const iBool isRefreshing = contains_CommandLine(args, refreshFeeds_CommandLineOption);
        iRelease(args);
        if (isRefreshing) {
            const iBool ok = refreshFeeds_App(argc, argv, printFeedEntries_);
            if (!ok) {
                fprintf(stderr, "Lagrange is running; cannot access user data\n");
            }
            deinit_Core();
            deinit_Foundation();
            return ok ? 0 : 1;
        }
    }
#endif
    /* SDL configures per-monitor DPI awareness automatically. */
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
    SDL_EnableScreenSaver();
    SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
    SDL_SetHint(SDL_HINT_MAC_CTRL_CLICK_EMULATE_RIGHT_CLICK, "1");
#if defined (iPlatformAndroidMobile)
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1"); /* we want SDLK_AC_BACK */
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0"); /* don't block event loop or audio on pause */
#endif
#if SDL_VERSION_ATLEAST(2, 0, 8)
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
#endif
#if defined (iPlatformLinux) && !defined (iPlatformAndroid) && !defined (iPlatformTerminal) && \
    SDL_VERSION_ATLEAST(2, 0, 22)
    /* Use the real Wayland backend when available. */
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "wayland,x11");
#endif
#if defined (iPlatformHaiku)
    /* Close requests from Command+W may be ignored (see window.c). */
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
#endif
#if 0
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1"); /* debugging! */
#endif
#if !defined (iPlatformTerminal)
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_AddGamepadMapping(
        "19009b4d4b4800000111000000010000,retrogame_joypad,a:b1,b:b0,x:b2,y:b3,back:b8,start:b9,"
        "guide:b10,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b7,leftstick:b11,"
        "rightstick:b12,dpup:b13,dpdown:b14,dpleft:b15,dpright:b16,leftx:a0,lefty:a1,righty:a3,"
        "rightx:a2");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "[SDL] init failed: %s\n", SDL_GetError());
        deinit_Foundation();
        return -1;
    }
    init_Updater();
    run_App(argc, argv);
    SDL_Quit();
#if defined (LAGRANGE_ENABLE_MPG123)
    mpg123_exit();
#endif
    deinit_Updater();
    deinit_Core();
    deinit_Foundation();
    return 0;
}
