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

#include "defs.h"
#include <the_Foundation/string.h>
#include <the_Foundation/time.h>

/* Syncing user data with a Lagrange sync server. Sync settings are in Prefs. */

void            init_Sync           (const char *dataDir);
void            deinit_Sync         (void);
iBool           handleCommand_Sync  (const char *cmd);

iBool           isEnabled_Sync      (void);
iBool           isRunning_Sync      (void); /* may be called in any thread */
iTime           lastCheckTime_Sync  (void); /* last time the server was successfully contacted */
void            enterBackground_Sync(void); /* the app may be suspended soon */
iString *       statusText_Sync     (void);

/* Recent changes can be synced while the app is in the background, for example to find out
   what has been read on other devices. `setCancelled_Feeds` interrupts these. */
void            syncRecentAndWait_Sync  (void); /* no event loop needed */
iBool           syncRecentSuspended_Sync(void); /* notifies "sync.recent.finished" if started */
