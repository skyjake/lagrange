# Lagrange - A Beautiful Gemini Client
# Copyright: 2020-2026 Jaakko Keränen <jaakko.keranen@iki.fi>
#
# This is the portable cross-platform GUI application. It uses SDL for
# input and rendering and implements its own custom UI widgets.
#
# Notes:
# - Required dependencies: SDL 3, OpenSSL 1.1.1 or later, libpcre,
#   GNU libunistring, zlib.
# - the_Foundation is built as a static library from 'lib/the_Foundation',
#   if it exists in that location. The Git repository has it as a submodule.
# - Windows builds require MSYS2. In theory, Clang could be set up on
#   Windows for compiling everything, but the_Foundation still lacks
#   native Win32 implementations for the Socket and Process classes.
# - Non-vcpkg Windows builds should use the SDL 3 library precompiled for
#   native Windows (MSVC variant) instead of the version from MSYS2 (get it
#   from https://libsdl.org/). To make configuration easier, consider writing
#   for your personal use a pkg-config sdl3.pc file that uses the Windows
#   version of the library.

cmake_minimum_required (VERSION 3.15)

#-------------------------------------------------------------------------------------------------
# App build options

# Defaults that depend on environment.
set (DEFAULT_RESIZE_DRAW ON)
if (HAIKU OR ANDROID)
    set (DEFAULT_RESIZE_DRAW OFF)
endif ()
set (DEFAULT_IDLE_SLEEP OFF)

option (ENABLE_APP_BUNDLE       "Build an app bundle instead of a Unix-style install (macOS)" ON)
option (ENABLE_CUSTOM_FRAME     "Draw a custom window frame (Windows)" OFF)
option (ENABLE_DOWNLOAD_EDIT    "Allow changing the Downloads directory" ON)
option (ENABLE_FILE_REVEAL      "Allow showing files using the system file manager" ON)
option (ENABLE_FRAME_TIMING     "Print statistics about frame timing" OFF)
option (ENABLE_GAMEPAD          "Allow UI to be controlled with a gamepad" ON)
option (ENABLE_IDLE_SLEEP       "While idle, sleep in the main thread instead of waiting for events" ${DEFAULT_IDLE_SLEEP})
option (ENABLE_IPC              "Use IPC to communicate between running instances" ON)
option (ENABLE_KERNING          "Enable kerning in font renderer (slower)" ON)
option (ENABLE_MAC_MENUS        "Use native context menus (macOS)" ON)
option (ENABLE_MOBILE_HANDHELD  "Use the phone mobile UI with tweaks for handheld consoles" OFF)
option (ENABLE_MOBILE_PHONE     "Use the phone mobile UI design instead of desktop UI" OFF)
option (ENABLE_MOBILE_TABLET    "Use the tablet mobile UI design instead of desktop UI" OFF)
option (ENABLE_POPUP_MENUS      "Use popup windows for context menus (if OFF, menus are confined inside main window)" ON)
option (ENABLE_RELATIVE_EMBED   "Resources should always be found via relative path" OFF)
option (ENABLE_RESIZE_DRAW      "Force window to redraw during resizing" ${DEFAULT_RESIZE_DRAW})
option (ENABLE_WINDOWPOS_FIX    "Set position after showing window (workaround for SDL bug)" OFF)
option (ENABLE_X11_SWRENDER     "Use software rendering (X11)" OFF)

set    (CACERT_PEM_PATH         "" CACHE FILEPATH "Root CA cacert.pem file to include as a built-in resource")
set    (RESOURCES_LGR_PATH      "" CACHE STRING "Additional location to check when searching 'resources.lgr'")

if (ENABLE_FREETYPE)
    if (NOT TARGET Freetype::Freetype) # Android: pre-built
        find_package (Freetype REQUIRED)
    endif ()
    # FontConfig is only needed on non-Windows systems.
    if (UNIX AND NOT APPLE AND NOT ANDROID AND PKG_CONFIG_FOUND)
        pkg_check_modules (FONTCONFIG IMPORTED_TARGET fontconfig)
        if (FONTCONFIG_FOUND)
            message (STATUS "Using fontconfig: ${FONTCONFIG_LIBRARIES}")
        endif ()
    endif ()
    message (STATUS "Using FreeType: ${FREETYPE_LIBRARIES}")
endif ()
if (ENABLE_MOBILE_HANDHELD)
    set (ENABLE_MOBILE_PHONE ON)    # phone UI implied
endif ()
if (IOS)
    set (ENABLE_APP_BUNDLE ON)      # required
endif ()
if (EMSCRIPTEN)
    # Features that are not available in web browsers.
    set (ENABLE_DOWNLOAD_EDIT   OFF)
    set (ENABLE_IPC             OFF)
    set (ENABLE_POPUP_MENUS     OFF)
    set (ENABLE_RESIZE_DRAW     OFF)
endif ()
if (HAIKU)
    set (ENABLE_POPUP_MENUS     OFF)    # no SDL popup window support
endif ()

#-------------------------------------------------------------------------------------------------

check_c_compiler_flag (-Werror=incompatible-pointer-types CFLAG_INCOMPATIBLE_POINTER_TYPES)
include (CheckCSourceCompiles)
include (CMakePushCheckState)

# Package resources.
message (STATUS "Preparing resources...")
include (PoCompile)
set (LANGUAGES
    cs de en eo es es_MX eu fi fr gl hu ia ie isv it ja nl pl ru sgs sk sr tok tr uk
    zh_Hans zh_Hant
)
set (LANG_DIR ${CMAKE_CURRENT_BINARY_DIR}/res/lang)
compile_lang_strings (${CMAKE_CURRENT_SOURCE_DIR}/po ${LANG_DIR} ${LANGUAGES})
set (RESOURCES
    res/about/about.gmi
    res/about/lagrange.gmi
    res/about/licenses.gmi
    res/about/protocols.gmi
    res/about/reference.gmi
    res/logo.png
    res/shadow.png
    res/fontpack.ini
    res/hyphen/en-us.txt
    res/macos-system-fonts.ini
)
foreach (lang ${LANGUAGES})
    list (APPEND RESOURCES ${LANG_DIR}/${lang}.bin)
    set_property (DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS po/${lang}.po)
endforeach ()
if (EXISTS ${CACERT_PEM_PATH})
    message (STATUS "  ${CACERT_PEM_PATH}")
    list (APPEND RESOURCES ${CACERT_PEM_PATH})
endif ()
file (GLOB FONTS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} res/fonts/*)
if (APPLE OR WIN32 OR MSYS OR NOT UNIX)
    list (FILTER FONTS EXCLUDE REGEX "MaterialSymbols") # UI icons on Android, Linux/BSD, and web
endif ()
if (ANDROID OR IOS)
    list (FILTER FONTS EXCLUDE REGEX "/(Roboto-[A-Za-z]+\\.ttf|LICENSE_Roboto\\.txt)$") # system font is used
endif ()
list (APPEND RESOURCES ${FONTS})
if (IOS)
    list (APPEND RESOURCES
        res/about/mobile-help.gmi
        res/about/ios-version.gmi
        res/about/ios-version-1.21.gmi
    )
elseif (ANDROID)
    list (APPEND RESOURCES
        res/about/mobile-help.gmi
        res/about/android-version.gmi
        res/about/android-version-1.21.gmi
    )
else ()
    list (APPEND RESOURCES
        res/about/help.gmi
        res/about/version-0.13.gmi
        res/about/version-1.5.gmi
        res/about/version-1.10.gmi
        res/about/version-1.15.gmi
        res/about/version-1.21.gmi
        res/about/version.gmi
        res/arg-help.txt
    )
    if (EMSCRIPTEN)
        list (APPEND RESOURCES res/about/web.gmi)
    endif ()
endif ()
if ((UNIX AND NOT APPLE) OR MSYS OR MINGW)
    list (APPEND RESOURCES res/lagrange-64.png)
endif ()
if (ENABLE_GAMEPAD)
    list (APPEND RESOURCES res/pointer.png)
endif ()
set (EMB_BIN ${CMAKE_CURRENT_BINARY_DIR}/resources.lgr)
if (EMSCRIPTEN)
    set (RESOURCES_ZIP_LEVEL -0) # the web server compresses the whole file better
endif ()
make_resources (${EMB_BIN} ${RESOURCES})
set_source_files_properties (${EMB_BIN} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
add_custom_target (resources DEPENDS ${EMB_BIN})
find_package (Git QUIET)
add_custom_target (gitcommit
    COMMAND ${CMAKE_COMMAND}
        -DGIT_EXECUTABLE=${GIT_EXECUTABLE}
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/..
        -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/gitcommit.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/../cmake/GitCommit.cmake
    BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/gitcommit.h
)
if (IOS)
    set (EMB_FONTS
        res/fonts/IosevkaFixed-Extended.ttf
    )
    set_source_files_properties (${EMB_FONTS}
        PROPERTIES MACOSX_PACKAGE_LOCATION Resources
    )
endif ()

#-------------------------------------------------------------------------------------------------
# Source files

set (AUDIO_SOURCES
    src/media/buf.c
    src/media/buf.h
    src/media/player.c
    src/media/player.h
    src/media/stb_vorbis.c
)
if (CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    set_source_files_properties (src/media/stb_vorbis.c PROPERTIES
        COMPILE_OPTIONS "-Wno-tautological-compare")
endif()
set (SOURCES
    src/main.c
    src/app.c
    src/app.h
    src/app/commands.c
    src/app/events.c
    src/app/impl.h
    src/app/paths.c
    src/app/prefs.c
    src/app/startup.c
    src/app/state.c
    src/app/windows.c
    src/bookmarks.c
    src/bookmarks.h
    src/books.c
    src/books.h
    src/color.c
    src/color.h
    src/defs.h
    src/export.c
    src/export.h
    src/feeds.c
    src/feeds.h
    src/fontpack.c
    src/fontpack.h
    src/gempub.c
    src/gempub.h
    src/gmdocument.c
    src/gmdocument.h
    src/gmdoc/documentstyle.c
    src/gmdoc/documentstyle.h
    src/gmdoc/footnote.c
    src/gmdoc/footnote.h
    src/gmdoc/impl.h
    src/gmdoc/layout.c
    src/gmdoc/layout.h
    src/gmdoc/markdown.c
    src/gmdoc/markdown.h
    src/gmdoc/paginate.c
    src/gmdoc/paginate.h
    src/gmdoc/palette.c
    src/gmdoc/palette.h
    src/gmdoc/parser.c
    src/gmdoc/parser.h
    src/gmdoc/typesetter.c
    src/gmdoc/typesetter.h
    src/gmutil.c
    src/gmutil.h
    src/history.c
    src/history.h
    src/input/impl.h
    src/lookup.c
    src/lookup.h
    src/misfin.c
    src/misfin.h
    src/periodic.c
    src/periodic.h
    src/sync.c
    src/sync.h
    src/syncdata.c
    src/syncdata.h
    src/tinylog.c
    src/tinylog.h
    src/tooljob.c
    src/tooljob.h
    src/updater.h
    # Multimedia:
    src/media/media.c
    src/media/media.h
    # Graphics:
    src/render/attributedtext.c
    src/render/attributedtext.h
    src/render/font.c
    src/render/font.h
    src/render/paint.c
    src/render/paint.h
    src/render/stb_truetype.h
    src/render/text.c
    src/render/text.h
    src/render/escape.c
    src/render/escape.h
    src/render/textlang.c
    src/render/textlang.h
    # Document:
    src/doc/banner.c
    src/doc/banner.h
    src/doc/book.c
    src/doc/book.h
    src/doc/documentview.c
    src/doc/documentview.h
    src/doc/draw.c
    src/doc/fetch.c
    src/doc/fetch.h
    src/doc/footnote.c
    src/doc/footnote.h
    src/doc/impl.h
    src/doc/inlinemedia.c
    src/doc/inlinemedia.h
    src/doc/contextmenu.c
    src/doc/contextmenu.h
    src/doc/query.c
    src/doc/query.h
    src/doc/reader.c
    src/doc/save.c
    src/doc/linkinfo.c
    src/doc/linkinfo.h
    src/doc/pageinfo.c
    src/doc/pageinfo.h
    src/doc/pagedview.c
    src/doc/pagedview.h
    src/doc/persistentstate.c
    src/doc/persistentstate.h
    src/doc/swipe.c
    src/doc/swipe.h
    src/doc/tools.c
    src/doc/viewtoolbar.c
    src/doc/viewtoolbar.h
    # Sidebar:
    src/sidebar/bookmarklist.c
    src/sidebar/bookshelf.c
    src/sidebar/feedlist.c
    src/sidebar/impl.h
    src/sidebar/item.c
    src/sidebar/multiselect.c
    src/sidebar/sitestructure.c
    # User interface:
    src/ui/bookmarkdialogs.c
    src/ui/bookmarkdialogs.h
    src/ui/command.c
    src/ui/command.h
    src/ui/dialog.c
    src/ui/dialog.h
    src/ui/filedialog.c
    src/ui/filedialog.h
    src/ui/gamepad.c
    src/ui/gamepad.h
    src/ui/importdialogs.c
    src/ui/importdialogs.h
    src/ui/keys.c
    src/ui/keys.h
    src/ui/menu.c
    src/ui/menu.h
    src/ui/metrics.c
    src/ui/metrics.h
    src/ui/root.c
    src/ui/root.h
    src/ui/mediaui.c
    src/ui/mediaui.h
    src/ui/miscdialogs.c
    src/ui/miscdialogs.h
    src/ui/mobile.c
    src/ui/mobile.h
    src/ui/prefsdialog.c
    src/ui/prefsdialog.h
    src/ui/scopedprefs.c
    src/ui/scopedprefs.h
    src/ui/tabs.c
    src/ui/tabs.h
    src/ui/touch.c
    src/ui/touch.h
    src/ui/translation.c
    src/ui/translation.h
    src/ui/util.c
    src/ui/util.h
    src/ui/visbuf.c
    src/ui/visbuf.h
    src/ui/wheelgesture.c
    src/ui/wheelgesture.h
    src/ui/window.c
    src/ui/window.h
    # Widgets:
    src/ui/widget.c
    src/ui/widget.h
    src/ui/bindingswidget.c
    src/ui/bindingswidget.h
    src/ui/certimportwidget.c
    src/ui/certimportwidget.h
    src/ui/certlistwidget.c
    src/ui/certlistwidget.h
    src/ui/documentdialog.c
    src/ui/documentdialog.h
    src/ui/documentwidget.c
    src/ui/documentwidget.h
    src/ui/indicatorwidget.c
    src/ui/indicatorwidget.h
    src/ui/inputwidget.c
    src/ui/inputwidget.h
    src/ui/keyboardwidget.c
    src/ui/keyboardwidget.h
    src/ui/labelwidget.c
    src/ui/labelwidget.h
    src/ui/listwidget.c
    src/ui/listwidget.h
    src/ui/lookupwidget.c
    src/ui/lookupwidget.h
    src/ui/scrollwidget.c
    src/ui/scrollwidget.h
    src/ui/sidebarwidget.c
    src/ui/sidebarwidget.h
    src/ui/simpledocumentwidget.c
    src/ui/simpledocumentwidget.h
    src/ui/sliderwidget.c
    src/ui/sliderwidget.h
    src/ui/snippetwidget.c
    src/ui/snippetwidget.h
    src/ui/uploadwidget.c
    src/ui/uploadwidget.h
    # Resources:
    res/about/about.gmi
    res/about/help.gmi
    res/about/lagrange.gmi
    res/about/licenses.gmi
    res/about/mobile-help.gmi
    res/about/protocols.gmi
    res/about/reference.gmi
    res/about/version.gmi
    ${EMB_BIN}
)
if (ENABLE_FRAME_TIMING)
    list (APPEND SOURCES src/app/frametiming.c src/app/frametiming.h)
endif ()
if (IOS OR NOT APPLE) # macos.m has Sparkle updater
    list (APPEND SOURCES src/updater.c)
endif ()
if (ENABLE_IPC)
    list (APPEND SOURCES
        src/ipc.c
        src/ipc.h
    )
endif ()

if (ANDROID OR IOS)
    list (APPEND SOURCES src/input/native.c)
else ()
    list (APPEND SOURCES
        src/input/editor.c
        src/input/textbuf.c
        src/input/textbuf.h
    )
endif ()

set (TUI_SOURCES
    ${SOURCES}
    src/render/text_terminal.c
    src/updater.c
)

# Now specify the GUI-only sources:
list (APPEND SOURCES
    ${AUDIO_SOURCES}
    src/media/stb_image.h
    src/media/stb_image_resize2.h
)
if (NOT ANDROID AND NOT IOS)
    list (APPEND SOURCES src/input/preedit.c)
endif ()
if (ENABLE_CORETEXT)
    list (APPEND SOURCES
        src/platform/apple_fontcache.c
        src/platform/apple_text.h
        src/platform/apple_text.c
        src/platform/apple_textrun.c
        src/platform/apple_sfsymbols.m
        src/platform/fontcache.h
        src/platform/fontcache.c
    )
elseif (ENABLE_FREETYPE)
    list (APPEND SOURCES
        src/platform/fontcache.h
        src/platform/fontcache.c
        src/platform/freetype_fontcache.h
        src/platform/freetype_fontcache.c
        src/platform/freetype_text.h
        src/platform/freetype_text.c
        src/render/text_backend.h
        src/render/text_backend.c
    )
else ()
    set (ENABLE_STB_TRUETYPE YES)
    list (APPEND SOURCES
        src/render/text_backend.h
        src/render/text_backend.c
        src/render/text_stb.c
        src/render/text_stb.h
    )
endif ()
if (ENABLE_JXL AND JXL_FOUND)
    list (APPEND SOURCES src/media/jpegxl.c src/media/jpegxl.h)
endif ()
if (ENABLE_X11_XLIB AND XLIB_FOUND AND NOT APPLE AND NOT MSYS)
    list (APPEND SOURCES
        src/platform/x11.c
        src/platform/x11.h
    )
endif ()
if (EMSCRIPTEN)
    list (APPEND SOURCES
        src/platform/web.c
        src/platform/web.h
    )
endif ()
if (ANDROID)
    set (MOBILE 1)
    add_definitions (-DiPlatformAndroidMobile=1)
    list (APPEND SOURCES
        src/platform/android.c
        src/platform/android.h
    )
endif ()
if (IOS)
    set (MOBILE 1)
    add_definitions (-DiPlatformAppleMobile=1)
    list (APPEND SOURCES
        src/platform/ios.m
        src/platform/ios.h
        res/Images.xcassets
        res/LaunchScreen.storyboard
        res/PrivacyInfo.xcprivacy
    )
    set_source_files_properties(
        res/Images.xcassets
        res/LaunchScreen.storyboard
        res/PrivacyInfo.xcprivacy
    PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources
    )
elseif (APPLE)
    list (APPEND SOURCES
        src/platform/macos.m
        src/platform/macos.h
    )
    list (APPEND RESOURCES "res/Lagrange.icns")
    set_source_files_properties ("res/Lagrange.icns" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif ()
if (HAIKU)
    list (APPEND SOURCES
        src/platform/haiku.c
        src/platform/haiku.h
    )
endif ()
if (MSYS OR MINGW OR WIN32)
    set (WINRC_VERSION_PATCH ${PROJECT_VERSION_PATCH})
    if (NOT WINRC_VERSION_PATCH)
        set (WINRC_VERSION_PATCH 0)
    endif ()
    set (WINRC_FILE_VERSION ${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${WINRC_VERSION_PATCH},0)
    set (WINRC_PRODUCT_VERSION ${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},0,0)
    configure_file (res/lagrange.rc.in ${CMAKE_CURRENT_BINARY_DIR}/lagrange.rc NEWLINE_STYLE WIN32)
    list (APPEND SOURCES
        src/platform/win32.c
        src/platform/win32.h
        ${CMAKE_CURRENT_BINARY_DIR}/lagrange.rc
    )
    list (APPEND TUI_SOURCES
        src/platform/win32.c
        src/platform/win32.h
    )
endif ()

#-------------------------------------------------------------------------------------------------

if (MOBILE)
    add_definitions (-DiPlatformMobile=1)
else ()
    add_definitions (-DiPlatformDesktop=1)
    if (MSYS OR MINGW OR WIN32 OR (UNIX AND NOT MOBILE AND NOT APPLE))
        add_definitions (-DiPlatformPcDesktop=1)
    endif ()
    # Forced UI design.
    if (ENABLE_MOBILE_PHONE OR ENABLE_MOBILE_TABLET)
        add_definitions (-DiPlatformMobile=1)
    endif ()
    if (ENABLE_MOBILE_PHONE)
        add_definitions (-DiPlatformMobilePhone=1)
    endif ()
    if (ENABLE_MOBILE_TABLET)
        add_definitions (-DiPlatformMobileTablet=1)
    endif ()
    if (ENABLE_MOBILE_HANDHELD)
        add_definitions (-DiPlatformMobileHandheld=1)
    endif ()
endif ()
# The core library is in another directory but needs the same platform definitions.
get_directory_property (PLATFORM_DEFINITIONS COMPILE_DEFINITIONS)
target_compile_definitions (core PRIVATE ${PLATFORM_DEFINITIONS})

# The OpenSSL license changed in version 3.0. Prebuilt mobile dependencies have no version
# information, so check the header instead.
set (_opensslVersion ${OPENSSL_VERSION})
if (NOT _opensslVersion)
    foreach (_dir ${OPENSSL_INCLUDE_DIRS} ${OPENSSL_INCLUDE_DIR} ${IOS_DIR}/include
                  ${ANDROID_DIR}/openssl-android/${ANDROID_ABI}/include ${WASM_DIR}/include)
        if (NOT _opensslVersion AND EXISTS ${_dir}/openssl/opensslv.h)
            file (STRINGS ${_dir}/openssl/opensslv.h _major
                  REGEX "^#[ \t]*define[ \t]+OPENSSL_VERSION_MAJOR[ \t]+[0-9]+")
            if (_major)
                string (REGEX REPLACE ".*[ \t]([0-9]+)$" "\\1" _opensslVersion "${_major}")
            else ()
                set (_opensslVersion 1)
            endif ()
        endif ()
    endforeach ()
endif ()
if (NOT _opensslVersion)
    message (WARNING "Could not determine the OpenSSL version, assuming 3.0 or later")
    set (_opensslVersion 3)
endif ()
message (STATUS "OpenSSL version: ${_opensslVersion}")
if (_opensslVersion VERSION_GREATER_EQUAL 3)
    set (OPENSSL_3_OR_LATER YES)
endif ()

macro (set_common_app_properties target)
    set_property (TARGET ${target} PROPERTY C_STANDARD 11)
    if (TARGET ext-deps)
        add_dependencies (${target} ext-deps)
    endif ()
    add_dependencies (${target} gitcommit)
    target_include_directories (${target} PUBLIC
        src
        ${CMAKE_CURRENT_BINARY_DIR}
    )
    if (MSVC)
        target_compile_options (${target} PUBLIC
            /utf-8 /std:c11 /experimental:c11atomics
            /W4 /WX
            /D_CRT_SECURE_NO_WARNINGS
            # undefined (method), assuming extern
            /wd4013
            # '<': signed/unsigned mismatch
            /wd4018
            # formal parameter is not referenced in the body
            /wd4100
            # unreferenced local variable
            /wd4101
            # 'void' function returning a value (bare `return expr;` in a void function)
            /wd4098
            # methods via function pointers
            /wd4152
            # unreferenced variable - common in widgets: `iWidget* widget = some_call()`
            /wd4189
            # disable float->int conversions
            /wd4244
            # disable int -> uint32 sig/unsig conversion coming mainly from stb vorbis
            /wd4245
            # disable size_t downcasts
            /wd4267
            # truncation from double to const float (ms being too eager)
            /wd4305
            # const object should be initialized (tentative definitions without an initializer)
            /wd4132
            # signed vs unsigned comparison
            /wd4389
            # temporarily disable shadowing warnings
            /wd4456 /wd4457
            # potentially uninitialized local variable `mid` (stb_vorbis), VS likely gets confused by gotos
            /wd4701
            # unreachable code, for some reason VS doesn't like iDeclareTypeConstruction macro in foundation/string.h
            /wd4702
            # operand are different enum types (iTransitionFlags vs iTransitionDir) - tbf, not sure why is vs reporting this in C mode
            /wd5287 /wd5286
        )
    else ()
        target_compile_options (${target} PUBLIC
            -Werror=implicit-function-declaration
            -Wno-deprecated-declarations
        )
    endif ()
    target_compile_definitions (${target} PUBLIC LAGRANGE_APP_VERSION="${PROJECT_VERSION}")
    if (CFLAG_INCOMPATIBLE_POINTER_TYPES)
        target_compile_options (${target} PUBLIC -Werror=incompatible-pointer-types)
    endif ()

    if (APPLE AND NOT IOS)
        if (CMAKE_OSX_DEPLOYMENT_TARGET)
            target_compile_options (${target} PUBLIC -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET})
            target_link_options (${target} PUBLIC -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET})
        endif ()
    endif ()

    # Build options that affect both GUI and TUI targets.
    if (ENABLE_DOWNLOAD_EDIT)
        target_compile_definitions (${target} PUBLIC LAGRANGE_ENABLE_DOWNLOAD_EDIT=1)
    endif ()
    if (ENABLE_FILE_REVEAL)
        target_compile_definitions (${target} PUBLIC LAGRANGE_ENABLE_FILE_REVEAL=1)
    endif ()
    if (ENABLE_IDLE_SLEEP)
        target_compile_definitions (${target} PUBLIC LAGRANGE_ENABLE_IDLE_SLEEP=1)
    endif ()
    if (ENABLE_IPC)
        target_compile_definitions (${target} PUBLIC LAGRANGE_ENABLE_IPC=1)
    endif ()
    if (ENABLE_GAMEPAD)
        target_compile_definitions (${target} PUBLIC LAGRANGE_ENABLE_GAMEPAD=1)
    endif ()
    if (ENABLE_FRAME_TIMING)
        target_compile_definitions (${target} PUBLIC LAGRANGE_ENABLE_FRAME_TIMING=1)
    endif ()
    if (OPENSSL_3_OR_LATER)
        target_compile_definitions (${target} PUBLIC LAGRANGE_OPENSSL_3_OR_LATER=1)
    endif ()

    # Common dependencies.
    target_link_libraries (${target} PUBLIC core)
    target_link_libraries (${target} PUBLIC the_Foundation::the_Foundation)
    if (HAIKU)
        target_link_libraries (${target} PUBLIC network bsd)
    endif ()
endmacro ()

if (ENABLE_GUI)
    if (NOT ANDROID)
        add_executable (app ${SOURCES} ${RESOURCES} ${EMB_FONTS})
    else ()
        # The whole app becomes one shared library, based on this static one.
        add_library (app SHARED ${SOURCES})
    endif ()
    add_dependencies (app resources)

    set_common_app_properties (app)
    set_target_properties (app PROPERTIES OUTPUT_NAME lagrange)
    target_compile_options (app PUBLIC
        -DLAGRANGE_ENABLE_AUDIO=1
        -DSTB_VORBIS_NO_STDIO=1
        -DSTB_VORBIS_NO_INTEGER_CONVERSION=1
    )
    if (APPLE AND NOT MOBILE)
        target_compile_definitions (app PUBLIC -DiPlatformAppleDesktop=1)
    endif ()
    if (ENABLE_CUSTOM_FRAME AND (MSYS OR MINGW OR WIN32))
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_CUSTOM_FRAME=1)
    endif ()
    if (ENABLE_KERNING)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_KERNING=1)
    endif ()
    if (ENABLE_MAC_MENUS)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_MAC_MENUS=1)
    endif ()
    if (ENABLE_POPUP_MENUS)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_POPUP_MENUS=1)
    endif ()
    if (ENABLE_RESIZE_DRAW)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_RESIZE_DRAW=1)
    endif ()
    if (ENABLE_STB_TRUETYPE)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_STB_TRUETYPE=1)
    endif ()
    if (ENABLE_MPG123 AND MPG123_FOUND)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_MPG123=1)
        target_link_libraries (app PUBLIC PkgConfig::MPG123)
    endif ()
    if (ENABLE_OPUS AND OPUSFILE_FOUND)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_OPUS=1)
        target_link_libraries (app PUBLIC PkgConfig::OPUSFILE)
    endif ()
    if (ENABLE_WEBP AND WEBP_FOUND)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_WEBP=1)
        if (TARGET PkgConfig::WEBP)
            target_link_libraries (app PUBLIC PkgConfig::WEBP)
        else ()
            target_link_libraries (app PUBLIC ${WEBP_LIBRARIES})
            target_include_directories (app PUBLIC ${WEBP_INCLUDE_DIRS})
        endif ()
    endif ()
    if (ENABLE_JXL AND JXL_FOUND)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_JXL=1)
        if (TARGET PkgConfig::JXL)
            target_link_libraries (app PUBLIC PkgConfig::JXL)
        else ()
            target_link_libraries (app PUBLIC ${JXL_LIBRARIES})
            target_include_directories (app PUBLIC ${JXL_INCLUDE_DIRS})
        endif ()
    endif ()
    if (ENABLE_WINDOWPOS_FIX)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_WINDOWPOS_FIX=1)
    endif ()
    if (TARGET x11-lib)
        target_link_libraries (app PUBLIC x11-lib)
    endif ()
    if (ENABLE_X11_SWRENDER)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_X11_SWRENDER=1)
    endif ()
    if (VCPKG_TOOLCHAIN)
        target_link_libraries (app
            PRIVATE
            $<TARGET_NAME_IF_EXISTS:SDL3::SDL3main>
            $<IF:$<TARGET_EXISTS:SDL3::SDL3>,SDL3::SDL3,SDL3::SDL3-static>
        )
    else ()
        if (TARGET SDL3::SDL3-static AND ENABLE_STATIC)
            target_link_libraries (app PUBLIC SDL3::SDL3-static)
        else ()
            target_include_directories (app PUBLIC ${SDL3_INCLUDE_DIRS})
            target_compile_options (app PUBLIC ${SDL3_CFLAGS})
            set (sdlLdFlags ${SDL3_LDFLAGS})
            if (APPLE AND NOT IOS)
                # BUILD_RPATH is set below; a second identical runpath makes ld warn.
                list (FILTER sdlLdFlags EXCLUDE REGEX "^-Wl,-rpath")
            endif ()
            target_link_libraries (app PUBLIC ${sdlLdFlags})
        endif ()
    endif ()

    # SDL3 always supports extended text editing (candidate list) events.
    target_compile_definitions (app PUBLIC LAGRANGE_HAVE_SDL_TEXTEDITING=1)
    if (ENABLE_HARFBUZZ AND HARFBUZZ_FOUND)
        if (ENABLE_FREETYPE AND HARFBUZZ_RASTER_FOUND)
            # Renders COLRv1 color glyphs. Must precede HarfBuzz itself when linking statically.
            if (TARGET PkgConfig::HARFBUZZ_RASTER)
                target_link_libraries (app PUBLIC PkgConfig::HARFBUZZ_RASTER)
            else ()
                target_link_libraries (app PUBLIC ${HARFBUZZ_RASTER_LDFLAGS})
            endif ()
            target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_HB_RASTER=1)
        endif ()
        if (VCPKG_TOOLCHAIN)
            target_link_libraries (app PRIVATE harfbuzz::harfbuzz-subset)
            target_link_libraries (app PRIVATE harfbuzz::harfbuzz)
        elseif (TARGET harfbuzz-lib)
            target_link_libraries (app PUBLIC harfbuzz-lib)
        else ()
            target_link_libraries (app PUBLIC ${HARFBUZZ_LDFLAGS})
            target_include_directories (app PUBLIC ${HARFBUZZ_INCLUDE_DIRS})
        endif ()
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_HARFBUZZ=1)
    endif ()
    if (ENABLE_FRIBIDI AND FRIBIDI_FOUND)
        if (TARGET fribidi-lib)
            target_link_libraries (app PUBLIC fribidi-lib)
        else ()
            target_link_libraries (app PUBLIC ${FRIBIDI_LDFLAGS})
            target_include_directories (app PUBLIC ${FRIBIDI_INCLUDE_DIRS})
        endif ()
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_FRIBIDI=1)
    endif ()
    if (ENABLE_FREETYPE AND Freetype_FOUND)
        target_link_libraries (app PUBLIC Freetype::Freetype)
        target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_FREETYPE=1)
        if (UNIX AND NOT APPLE AND FONTCONFIG_FOUND)
            if (TARGET PkgConfig::FONTCONFIG)
                target_link_libraries (app PUBLIC PkgConfig::FONTCONFIG)
            else ()
                target_link_libraries (app PUBLIC ${FONTCONFIG_LIBRARIES})
                target_include_directories (app PUBLIC ${FONTCONFIG_INCLUDE_DIRS})
            endif ()
            target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_FONTCONFIG=1)
        endif ()
        if (WIN32 OR MINGW)
            target_link_libraries (app PUBLIC dwrite)
            target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_DIRECTWRITE=1)
        endif ()
    endif ()
    if (APPLE)
        if (IOS)
            target_link_libraries (app PUBLIC "-framework UIKit")
        else ()
            target_link_libraries (app PUBLIC "-framework AppKit")
        endif ()
        if (ENABLE_CORETEXT)
            target_link_libraries (app PUBLIC
                "-framework CoreText"
                "-framework CoreGraphics"
            )
            target_compile_definitions (app PUBLIC LAGRANGE_ENABLE_CORETEXT=1)
        endif ()
        if (ENABLE_SPARKLE)
            target_link_libraries (app PUBLIC sparkle)
        endif ()
        if (SDL3_LIBRARY_DIRS AND NOT IOS)
            # On iOS, the runpath is set to @executable_path/Frameworks below.
            set_property (TARGET app PROPERTY BUILD_RPATH ${SDL3_LIBRARY_DIRS})
        endif ()
        if (ENABLE_APP_BUNDLE)
            set_target_properties (app PROPERTIES OUTPUT_NAME "Lagrange")
        endif ()
        set_target_properties (app PROPERTIES
            MACOSX_BUNDLE ${ENABLE_APP_BUNDLE}
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_LIST_DIR}/res/MacOSXBundleInfo.plist.in"
            MACOSX_BUNDLE_BUNDLE_NAME "Lagrange"
            MACOSX_BUNDLE_INFO_STRING "${PROJECT_VERSION}"
            MACOSX_BUNDLE_ICON_FILE "Lagrange.icns"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
            MACOSX_BUNDLE_GUI_IDENTIFIER "fi.skyjake.lagrange"
            MACOSX_BUNDLE_COPYRIGHT "© ${COPYRIGHT_YEAR} Jaakko Keränen"
            XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "fi.skyjake.lagrange"
        )
        if (IOS)
            target_compile_definitions (app PUBLIC
                LAGRANGE_IOS_VERSION="${IOS_BUNDLE_VERSION}"
                LAGRANGE_IOS_BUILD_DATE="${IOS_BUILD_DATE}"
            )
            set_target_properties (app PROPERTIES
                MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_LIST_DIR}/res/iOSBundleInfo.plist.in"
                MACOSX_BUNDLE_BUNDLE_VERSION "${IOS_BUNDLE_VERSION}"
                XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_CURRENT_LIST_DIR}/res/iOS.entitlements"
                XCODE_ATTRIBUTE_SKIP_INSTALL "NO"
                XCODE_ATTRIBUTE_INSTALL_PATH "$(LOCAL_APPS_DIR)"
                XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
                XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
                XCODE_ATTRIBUTE_CONFIGURATION_BUILD_DIR "$(inherited)" # fix missing dSYM issue
                XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS[variant=Release] "YES"
                XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT[variant=Release] "dwarf-with-dsym"
                MACOSX_BUNDLE_ICON_FILE "AppIcon"
            )
            # Embed (and sign) the dynamic SDL3 in the app bundle.
            set_target_properties (app PROPERTIES
                XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/Frameworks"
                XCODE_EMBED_FRAMEWORKS
                    "${IOS_DIR}/SDL3.framework"
                XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY      YES
                XCODE_EMBED_FRAMEWORKS_REMOVE_HEADERS_ON_COPY YES
            )
            # Copy the SDL dSYM into BUILT_PRODUCTS_DIR so Xcode includes it in
            # the xcarchive for App Store / TestFlight crash symbolication.
            set (_sdl_dsym_script "${CMAKE_CURRENT_BINARY_DIR}/copy-sdl-dsyms.sh")
            file (WRITE "${_sdl_dsym_script}"
"#!/bin/sh
dsym='${IOS_DIR}/SDL3.framework.dSYM'
if [ -d \"\$dsym\" ]; then cp -r \"\$dsym\" \"\$BUILT_PRODUCTS_DIR/\"; fi
")
            add_custom_command (TARGET app POST_BUILD
                COMMAND /bin/sh "${_sdl_dsym_script}"
                COMMENT "Copying SDL dSYMs to build products"
            )
        endif ()
        if (XCODE_DEVELOPMENT_TEAM)
            set_property (TARGET app PROPERTY
                XCODE_ATTRIBUTE_DEVELOPMENT_TEAM ${XCODE_DEVELOPMENT_TEAM}
            )
        endif ()
    endif ()
    if (EMSCRIPTEN)
        target_link_options (app PUBLIC
            -sWASMFS
            -sALLOW_MEMORY_GROWTH
            -sPTHREAD_POOL_SIZE=24
            -sSTACK_SIZE=2MB
            -sDEFAULT_PTHREAD_STACK_SIZE=1MB
            -sENVIRONMENT=web,worker
            -sFORCE_FILESYSTEM         # SDL uses the JS file API for dropped files
            -sEXPORTED_FUNCTIONS=_main,_malloc,_free
            -sEXPORTED_RUNTIME_METHODS=ccall,FS,addRunDependency,removeRunDependency
            --preload-file ${EMB_BIN}@/resources.lgr
        )
        set_property (TARGET app APPEND PROPERTY LINK_DEPENDS ${EMB_BIN})
        # The UI variant: desktop at the site root, phone and tablet in subdirectories.
        if (ENABLE_MOBILE_PHONE)
            set (WEB_VARIANT phone)
        elseif (ENABLE_MOBILE_TABLET)
            set (WEB_VARIANT tablet)
        else ()
            set (WEB_VARIANT desktop)
        endif ()
        file (SIZE ${EMB_BIN} WEB_DATA_SIZE) # for load progress
        configure_file (res/web/index.html ${CMAKE_CURRENT_BINARY_DIR}/index.html @ONLY)
        configure_file (res/web/storage.js ${CMAKE_CURRENT_BINARY_DIR}/storage.js COPYONLY)
        configure_file (res/web/shell.js ${CMAKE_CURRENT_BINARY_DIR}/shell.js COPYONLY)
        configure_file (res/web/shell.css ${CMAKE_CURRENT_BINARY_DIR}/shell.css COPYONLY)
    endif ()
    if (ANDROID)
        if (CMAKE_SIZEOF_VOID_P EQUAL 4)
            target_compile_options (app PUBLIC -mfpu=neon-vfpv4) # 32-bit stb_image_resize2
        endif ()
        # Don't export the symbols of the statically linked dependencies.
        target_link_options (app PRIVATE -Wl,--exclude-libs,ALL)
        target_compile_definitions (app PUBLIC
            LAGRANGE_ANDROID_VERSION="${ANDROID_BUILD_VERSION}"
            LAGRANGE_ANDROID_BUILD_DATE="${ANDROID_BUILD_DATE}"
        )
    endif ()
    if (MSYS OR MINGW OR WIN32)
        target_link_libraries (app PUBLIC d2d1 uuid dwmapi) # querying DPI
        target_link_libraries (app PUBLIC shell32 ole32) # revealing files
        if (ENABLE_WINSPARKLE)
            target_link_libraries (app PUBLIC winsparkle)
        endif ()
    endif ()
endif ()

if (ENABLE_TUI)
    # TUI is its own target that links with SEALCurses instead of SDL3.
    add_executable (tuiapp ${TUI_SOURCES} ${RESOURCES})
    add_dependencies (tuiapp resources)
    target_compile_definitions (tuiapp PUBLIC -DiPlatformTerminal=1)
    set_target_properties (tuiapp PROPERTIES OUTPUT_NAME clagrange)
    if (TARGET sealcurses-static)
        target_link_libraries (tuiapp PUBLIC sealcurses-static)
    elseif (TARGET sealcurses)
        target_link_libraries (tuiapp PUBLIC sealcurses)
    else ()
        target_include_directories (tuiapp PUBLIC ${SEALCURSES_INCLUDE_DIRS})
        target_compile_options (tuiapp PUBLIC ${SEALCURSES_CFLAGS})
        target_link_libraries (tuiapp PUBLIC ${SEALCURSES_LDFLAGS})
    endif ()
    set_common_app_properties (tuiapp)
    if (NOT ENABLE_IDLE_SLEEP)
        # SEALCurses does not have a waiting event getter, so ease the CPU load by sleeping
        # when nothing is happening.
        target_compile_definitions (tuiapp PUBLIC LAGRANGE_ENABLE_IDLE_SLEEP=1)
    endif ()
endif ()

# Deployment.
if (MSYS)
    if (TARGET app)
        install (TARGETS app DESTINATION .)
        find_file (SDL3_DLL SDL3.dll PATHS ${SDL3_LIBDIR} ${SDL3_LIBDIR}/../bin NO_DEFAULT_PATH)
        install (PROGRAMS ${SDL3_DLL} DESTINATION .)
    endif ()
    if (TARGET PkgConfig::MPG123)
        install (PROGRAMS ${MPG123_LIBDIR}/../bin/msys-mpg123-0.dll DESTINATION .)
    endif ()
    install (FILES ${EMB_BIN} DESTINATION .)
    install (PROGRAMS res/urlopen.bat DESTINATION .)
    if (INSTALL_THE_FOUNDATION)
        install (PROGRAMS $<TARGET_FILE:the_Foundation::the_Foundation> DESTINATION .)
    endif ()
elseif (MINGW)
    if (TARGET app)
        install (TARGETS app DESTINATION .)
        find_file (SDL3_DLL SDL3.dll PATHS ${SDL3_LIBDIR} ${SDL3_LIBDIR}/../bin NO_DEFAULT_PATH)
        install (PROGRAMS ${SDL3_DLL} DESTINATION .)
    endif ()
    install (FILES ${EMB_BIN} DESTINATION .)
    install (PROGRAMS res/urlopen.bat DESTINATION .)
    if (INSTALL_THE_FOUNDATION)
        install (PROGRAMS $<TARGET_FILE:the_Foundation::the_Foundation> DESTINATION .)
    endif ()
elseif (HAIKU)
    if (TARGET app)
        install (TARGETS app DESTINATION .)
        target_compile_definitions (app PUBLIC
            LAGRANGE_EMB_BIN="${CMAKE_INSTALL_PREFIX}/resources.lgr")
    endif ()
    install (FILES ${EMB_BIN} DESTINATION .)
elseif (ANDROID)
    # Gradle packages the assets after the native build (see build.gradle).
    set (_assetBin ${CMAKE_SOURCE_DIR}/../src/main/assets/resources.lgr)
    add_custom_command (OUTPUT ${_assetBin}
        COMMAND ${CMAKE_COMMAND} -E copy ${EMB_BIN} ${_assetBin}
        DEPENDS ${EMB_BIN}
    )
    add_custom_target (android-assets DEPENDS ${_assetBin})
    add_dependencies (app android-assets) # Gradle only builds the library targets
elseif ((UNIX AND NOT APPLE) OR (APPLE AND NOT ENABLE_APP_BUNDLE))
    include (GNUInstallDirs)
    if (TARGET app)
        set_target_properties (app PROPERTIES
            INSTALL_RPATH_USE_LINK_PATH YES
        )
        install (TARGETS app DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT app)
        if (NOT APPLE)
            set (desktop ${CMAKE_CURRENT_BINARY_DIR}/fi.skyjake.Lagrange.desktop)
            file (WRITE ${desktop} "[Desktop Entry]
Name=Lagrange
GenericName=Gemini Client
Comment=${PROJECT_DESCRIPTION}
Categories=Network;
Exec=${CMAKE_INSTALL_PREFIX}/bin/lagrange %U
Terminal=false
Type=Application
StartupWMClass=lagrange
Icon=fi.skyjake.Lagrange
MimeType=x-scheme-handler/gemini;x-scheme-handler/gopher;x-scheme-handler/spartan;x-scheme-handler/misfin;x-scheme-handler/nex;
")
            install (FILES ${desktop} DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications COMPONENT app)
            install (FILES res/lagrange-256.png
                DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/256x256/apps
                RENAME fi.skyjake.Lagrange.png
                COMPONENT app
            )
            install (FILES res/fi.skyjake.Lagrange.appdata.xml
                DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/metainfo
                COMPONENT app
            )
        endif ()
        install (FILES res/lagrange.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1 COMPONENT app)
        if (NOT ENABLE_RELATIVE_EMBED)
            target_compile_definitions (app PUBLIC
                    LAGRANGE_EMB_BIN="${CMAKE_INSTALL_FULL_DATADIR}/lagrange/resources.lgr")
        endif ()
    endif ()
    install (FILES ${EMB_BIN} DESTINATION ${CMAKE_INSTALL_DATADIR}/lagrange COMPONENT resources)
elseif (WIN32)
    # Native (non-MSYS/MinGW) Windows build, e.g. MSVC with vcpkg.
    if (CMAKE_VERSION VERSION_LESS 3.21)
        message (FATAL_ERROR "Installing a native Windows build requires CMake 3.21 or newer (found ${CMAKE_VERSION}). Please upgrade CMake.")
    endif ()
    if (POLICY CMP0207)
        cmake_policy (SET CMP0207 NEW)
    endif ()
    if (TARGET app)
        install (TARGETS app
            # requires CMake 3.21+
            RUNTIME_DEPENDENCY_SET appRuntimeDeps
            DESTINATION .
        )
        install (RUNTIME_DEPENDENCY_SET appRuntimeDeps
            PRE_EXCLUDE_REGEXES "api-ms-" "ext-ms-"
            POST_EXCLUDE_REGEXES ".*[Ww][Ii][Nn][Dd][Oo][Ww][Ss].*[Ss][Yy][Ss][Tt][Ee][Mm]32.*\\.dll"
            DIRECTORIES $<TARGET_FILE_DIR:app>
            DESTINATION .
        )
    endif ()
    install (FILES ${EMB_BIN} DESTINATION .)
endif ()

if (TARGET tuiapp)
    if (MSYS)
        install (TARGETS tuiapp DESTINATION .)
    else ()
        include (GNUInstallDirs)
        install (TARGETS tuiapp DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT tui)

        if (NOT APPLE)
            set (desktop ${CMAKE_CURRENT_BINARY_DIR}/fi.skyjake.clagrange.desktop)
            file (WRITE ${desktop} "[Desktop Entry]
Name=clagrange
GenericName=Gemini Client
Comment=${PROJECT_DESCRIPTION}
Categories=Network;
Exec=${CMAKE_INSTALL_PREFIX}/bin/clagrange %U
Terminal=true
Type=Application
StartupWMClass=clagrange
Icon=fi.skyjake.clagrange
MimeType=x-scheme-handler/gemini;x-scheme-handler/gopher;x-scheme-handler/spartan;x-scheme-handler/misfin;x-scheme-handler/nex;
")
            install (FILES ${desktop} DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications COMPONENT tui)
            install (FILES res/lagrange-256.png
                DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/256x256/apps
                RENAME fi.skyjake.clagrange.png
                COMPONENT tui
            )
        endif ()
    endif ()
    if (RESOURCES_LGR_PATH)
        target_compile_definitions (tuiapp PUBLIC
                LAGRANGE_EMB_BIN="${RESOURCES_LGR_PATH}/resources.lgr")
    elseif (NOT ENABLE_RELATIVE_EMBED)
        target_compile_definitions (tuiapp PUBLIC
                LAGRANGE_EMB_BIN="${CMAKE_INSTALL_FULL_DATADIR}/lagrange/resources.lgr")
    endif ()
endif ()

# gmget is installed next to the app executable. In a macOS app bundle, it is copied
# into the bundle during packaging instead.
if (INSTALL_GMGET AND TARGET gmget)
    if (MSYS OR WIN32 OR HAIKU)
        install (TARGETS gmget DESTINATION .)
    elseif (NOT APPLE OR NOT ENABLE_APP_BUNDLE OR TARGET tuiapp)
        include (GNUInstallDirs)
        set_target_properties (gmget PROPERTIES
            INSTALL_RPATH_USE_LINK_PATH YES
        )
        install (TARGETS gmget DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT gmget)
    endif ()
endif ()

print_summary (
    ENABLE_APP_BUNDLE
    ENABLE_CORETEXT
    ENABLE_CUSTOM_FRAME
    ENABLE_DOWNLOAD_EDIT
    ENABLE_FILE_REVEAL
    ENABLE_FRAME_TIMING
    ENABLE_FREETYPE
    ENABLE_FRIBIDI
    ENABLE_FRIBIDI_BUILD
    ENABLE_GAMEPAD
    ENABLE_GUI
    ENABLE_GUPPY
    ENABLE_HARFBUZZ
    ENABLE_HARFBUZZ_MINIMAL
    ENABLE_IDLE_SLEEP
    ENABLE_IPC
    ENABLE_JXL
    ENABLE_KERNING
    ENABLE_MAC_MENUS
    ENABLE_MOBILE_HANDHELD
    ENABLE_MOBILE_PHONE
    ENABLE_MOBILE_TABLET
    ENABLE_MPG123
    ENABLE_OPUS
    ENABLE_POPUP_MENUS
    ENABLE_RELATIVE_EMBED
    ENABLE_RESIZE_DRAW
    ENABLE_SPARKLE
    ENABLE_STATIC
    ENABLE_TUI
    ENABLE_WEBP
    ENABLE_WINDOWPOS_FIX
    ENABLE_WINSPARKLE
    ENABLE_X11_SWRENDER
    ENABLE_X11_XLIB
    INSTALL_GMGET
)
