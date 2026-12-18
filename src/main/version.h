// The playable versions (src/main/main.cpp): the 1.0 release, Aidyn Patch, Aidyn Plus and Action Edition; and the window.
#pragma once

#include "settings.h"
#include <string>
#include <vector>

namespace aidyn {
    bool version_available(settings::RomPatch version);  // its ROM is stored (the player's own, checked by its hash)
    void switch_version(settings::RomPatch version);     // remember it and restart into it (returns only if that fails)
    // The files in the ROMs folder that look like Aidyn Chronicles but are none of the four ROMs (their names), found at
    // start while a version's ROM was still missing; the title screen's version list says so under a missing version.
    const std::vector<std::string>& rejected_roms();
    float window_aspect();                               // the window's width / height (0 before it exists)
    bool menu_shown_4_3();  // a full-screen menu is shown in 4:3 now (menus_4_3; src/main/rt64_context.cpp)
    // Windowed or borderless, covering the screen (the Display page's Window row, F11 / Alt+Enter), remembered in
    // settings.json unless `save` is false.
    void set_borderless(bool on, bool save = true);
    // MSAA (0, 2, 4, 8) and supersampling (1 to 4), applied on the next frame and remembered in settings.json (the
    // Display page's Anti-aliasing row).
    void set_antialiasing(int msaa, int supersampling);
    void set_render_height(int lines);  // 0 = auto (the window's height, at most 2160); the Display page's Resolution
    // The frame rate RT64 aims for: settings.json's fps_limit, or 1000 for 0 (unlimited; the display's rate holds it
    // anyway, except under gamescope). set_fps_limit (the Display page's Frame rate row) applies and remembers one.
    int fps_target();
    void set_fps_limit(int fps);
    // Closes the game as the window's close button does (the title screen's Quit Game).
    void request_quit();
}
