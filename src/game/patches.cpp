// Game functions replaced by hand-written C (listed in aidyn.us.toml's `ignored` and in README.md).
#include "ultramodern/ultra64.h"
#include "ultramodern/ultramodern.hpp"

#include "recomp.h"
#include "librecomp/helpers.hpp"

#include "platform.h"
#include "settings.h"

namespace {
    constexpr int32_t gGfxManager = (int32_t)0x800D7ED8;
    constexpr int kHres1 = 0x192;   // gGfxManager.Hres[1]: width of the frame being built
    constexpr int kVres1 = 0x196;   // gGfxManager.Vres[1]
    constexpr int kUnk19C = 0x19C;  // gGfxManager.unk0x19c, cleared at the end of every frame

    void put(uint8_t* rdram, gpr& g, uint32_t w0, uint32_t w1) {
        MEM_W(0, g) = w0;
        MEM_W(4, g) = w1;
        g += 8;
    }

    // gDPFillRectangle(ulx, uly, lrx, lry)
    void fill_rect(uint8_t* rdram, gpr& g, uint32_t ulx, uint32_t uly, uint32_t lrx, uint32_t lry) {
        put(rdram, g, 0xF6000000 | ((lrx & 0x3FF) << 14) | ((lry & 0x3FF) << 2), ((ulx & 0x3FF) << 14) | ((uly & 0x3FF) << 2));
    }
}

// Graphics::EndList(Gfx* g) -> Gfx*: ends each frame's display list. The original first paints black bars over
// the TV overscan area (16 px at the sides, 12 at the top and bottom; 20 at the sides in 640-wide mode), which a
// CRT hid but a modern display shows as a frame, and which widescreen moves into the middle of the picture.
// They are drawn only when settings.json has "overscan_borders": true; everything else is as the original.
gpr aidyn_ff_marker(uint8_t* rdram, gpr g);  // "Fast-forward", below
gpr aidyn_prompts(uint8_t* rdram, gpr g);    // "Button prompts", below
void portrait_states_frame(uint8_t* rdram, recomp_context* ctx);  // "Portrait states", below
void portrait_states_widget(uint8_t* rdram, gpr widget);
std::string help_keys_text();               // "Keys on the prompts", below
std::string pad_name(const char* xbox_name);  // "Keys on the prompts", below
gpr draw_key_slots(uint8_t* rdram, gpr g, size_t index, float x, float y, float sx, float sy);  // "Keys on the prompts", below
gpr draw_button_cap(uint8_t* rdram, gpr g, const char* button, float x, float y, float sx, float sy, float w, float h, bool cover, bool text_state = false);
gpr draw_dialogue_hint(uint8_t* rdram, recomp_context* ctx, gpr g);  // "Conversation hint", below
gpr aidyn_rc_page(uint8_t* rdram, recomp_context* ctx, gpr g);  // "ReChronicled page", below
gpr draw_combat_log(uint8_t* rdram, recomp_context* ctx, gpr g, float card_top, bool menu_open);  // "Combat log"
gpr draw_spell_info(uint8_t* rdram, recomp_context* ctx, gpr g);  // "Spell descriptions in combat", below
bool aidyn_restored_samples_available();  // "Restored instrument samples", below
gpr draw_fps_counter(uint8_t* rdram, recomp_context* ctx, gpr g);  // "FPS counter", below
gpr draw_save_notice(uint8_t* rdram, recomp_context* ctx, gpr g);  // "Quick and auto saves", below
void frame_grab(uint8_t* rdram);  // tools/dev/pad.sh frame: after picture_extra, below
gpr treasure_sparkle(uint8_t* rdram, recomp_context* ctx, gpr g);   // "Treasure sparkle", below
void all_props_frame_end();  // "Every prop considered", below
void heap_trace_frame(uint8_t* rdram);  // "Heap trace", below
void free_spill_frame(uint8_t* rdram, recomp_context* ctx);  // "Free queue overflow", below
void combat_log_new_battle();
gpr column_effects(uint8_t* rdram, recomp_context* ctx, gpr g, gpr widget, gpr p);  // "Spell effects on the combat portraits", below
gpr message_box_effects(uint8_t* rdram, recomp_context* ctx, gpr g);               // the same
void spell_icons_forget();                                                          // the same
gpr field_portrait_extras(uint8_t* rdram, recomp_context* ctx, gpr g, const float (&win)[4][4], float bar_below,
                          float plate_above);  // "Life bars and spells on the field portraits", below
void combat_move_log(uint8_t* rdram);  // "Stuck checks per tick", below: AIDYN_COMBAT_MOVE_LOG
bool combat_log_frame = false;     // aidyn_prompts: in combat this frame, the log to be drawn
float combat_card_top = 240.0f;    // the combat controls card's top this frame (240: not shown)
bool combat_menu_open = false;     // a held X / Y menu was drawn this frame (aidyn_combat_menu_drawn)

namespace aidyn {
    void set_gap_fill_horizon(int row);  // src/main/rt64_context.cpp
}
extern int aidyn_sky_horizon;  // "Below the horizon", below: this frame's horizon row, or -1

// The display lists' size. The game gives each of its two lists 0x32000 bytes with the Expansion Pak (0x19000
// without), from its heap. The widescreen picture (more characters and props in view), the far map cells at draw
// distance 2-3 and this edition's HUD already fill a forest frame to three quarters of that, and a frame that runs
// past the end stops the game ("GLIST OVERWRITE!!": appProc checks after Graphics::EndList). Graphics::initGfx is
// hooked where the size is chosen ($s3, before the two HALLOCs) for twice the room, and appProc's check (its limit
// in commands, $a3, 0x6400) follows it.
constexpr uint32_t kDisplayListBytes = 0x64000;

extern "C" void aidyn_display_list_size(uint8_t* rdram, recomp_context* ctx) {
    fprintf(stderr, "Display lists: 2 x %u bytes (the game's own: %u)\n", kDisplayListBytes, (uint32_t)ctx->r19);
    ctx->r19 = kDisplayListBytes;
}

extern "C" void aidyn_display_list_limit(uint8_t* rdram, recomp_context* ctx) {
    ctx->r7 = kDisplayListBytes / 8;
}

void update_glyph_widths(uint8_t* rdram, recomp_context* ctx);  // "Keys in the game's text", below
recomp_context* frame_ctx = nullptr;  // this frame's context, for the key caps drawn inside picture draws

bool handler_big_seen = false, prompts_early = false, popup_rendering = false;
const char* key_slot_only = nullptr;  // a keyed picture's right-stick slot (RSH) draws just this key (RSL / RSR) while set: the page arrow's two ends
bool party_z_next = false;  // the pause page's party switch on the N64 pad: its Z is the next party member there (src/main/input.cpp), so the picture that stands for C-right (CR) shows Z
int popup_frame = 0;  // frames drawn (the pop-ups' chosen row is the one whose colour moves)  // WidgetHandler::Render: the pause menu's widget has been drawn / the overlays were drawn before a popup

extern "C" void Graphics__EndList(uint8_t* rdram, recomp_context* ctx) {
    frame_ctx = ctx;
    update_glyph_widths(rdram, ctx);
    aidyn::set_gap_fill_horizon(aidyn_sky_horizon);
    aidyn_sky_horizon = -1;
    gpr g = ctx->r4;
    g = aidyn_ff_marker(rdram, g);
    all_props_frame_end();
    heap_trace_frame(rdram);
    free_spill_frame(rdram, ctx);
    g = treasure_sparkle(rdram, ctx, g);
    portrait_states_frame(rdram, ctx);
    if (!prompts_early) g = aidyn_prompts(rdram, g);  // (in a pause menu with a pop-up over it they were drawn under the pop-up: aidyn_handler_widget)
    handler_big_seen = prompts_early = popup_rendering = false;
    popup_frame++;
    g = draw_dialogue_hint(rdram, ctx, g);
    if (combat_log_frame) {
        combat_move_log(rdram);
        g = draw_combat_log(rdram, ctx, g, combat_card_top, combat_menu_open);
    }
    combat_menu_open = false;
    g = draw_spell_info(rdram, ctx, g);
    g = aidyn_rc_page(rdram, ctx, g);
    g = draw_fps_counter(rdram, ctx, g);
    g = draw_save_notice(rdram, ctx, g);
    if (aidyn::settings::graphics().overscan_borders) {
        const uint32_t h = MEM_HU(kHres1, (gpr)gGfxManager);
        const uint32_t v = MEM_HU(kVres1, (gpr)gGfxManager);
        const uint32_t side = (h == 320) ? 16 : 20;
        put(rdram, g, 0xE7000000, 0);          // gDPPipeSync
        put(rdram, g, 0xE3000A01, 0x00300000); // gDPSetCycleType(G_CYC_FILL)
        put(rdram, g, 0xE200001C, 0);          // gDPSetRenderMode(0, 0)
        put(rdram, g, 0xF7000000, 0);          // gDPSetFillColor(0)
        fill_rect(rdram, g, 0, 0, side - 1, v - 1);
        fill_rect(rdram, g, 0, 0, h - 1, 11);
        fill_rect(rdram, g, h - side, 0, h - 1, v - 1);
        fill_rect(rdram, g, 0, v - 12, h - 1, v - 1);
    }
    put(rdram, g, 0xE9000000, 0);              // gDPFullSync
    put(rdram, g, 0xDF000000, 0);              // gSPEndDisplayList
    // How full the frame's display list got (aidyn_display_list_size; gGfxManager.GfxLists[bufferChoice] at +4 /
    // +0x19A). Each new most is logged from three quarters of the game's own size on (past 100% there, the game's own
    // list would have run out).
    {
        constexpr uint32_t kGameListBytes = 0x32000;
        static uint32_t most = 0;
        const gpr start = MEM_W(4 + 4 * MEM_BU(0x19A, (gpr)gGfxManager), (gpr)gGfxManager);
        const uint32_t used = (uint32_t)(g - start);
        if (used > most && used < 0x1000000) {
            most = used;
            if (used > kGameListBytes * 3 / 4) {
                fprintf(stderr, "Display list: %u bytes, %u%% of the game's own size, %u%% of this one's%s\n", used,
                        used * 100 / kGameListBytes, used * 100 / kDisplayListBytes,
                        used > kDisplayListBytes ? ": PAST ITS END" : "");
            }
        }
    }
    MEM_B(kUnk19C, (gpr)gGfxManager) = 0;
    frame_grab(rdram);
    // osWritebackDCacheAll: nothing to write back on the runtime.
    ctx->r2 = g;
}

// AIDYN_UI_LOG=<folder>: every 2D image the game draws goes through N64BorgImageDraw(g, Borg8Header* img, ...)
// (menus, HUD, fonts, portraits). aidyn.us.toml hooks its first instruction to call this, which saves each image
// once, whole, as <folder>/<pixel address>.bin (+ .pal for palettes) with a line in <folder>/images.jsonl.
// tools/hdui uses these to know which RT64 textures are UI, and to upscale each image in one piece. Off unless set.
#include <atomic>
#include <cstdio>
#include <unordered_map>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>

// AIDYN_PAGE_LOG=1: every full-screen picture's draw (pause page backgrounds) with its position and clip, printed
// when they change, and its pixels' address for src/main/rt64_context.cpp, which reports when they lie in memory
// RT64 tracks as a framebuffer. For finding why a page sometimes shows its original picture. Off unless set.
std::atomic_uint32_t aidyn_page_log_image_start{0}, aidyn_page_log_image_end{0};

static void log_page_draw(uint8_t* rdram, recomp_context* ctx) {
    const gpr img = ctx->r5;
    if (img == 0 || MEM_HU(0x0A, img) != 320 || MEM_HU(0x0C, img) != 240) {
        return;
    }
    static const uint32_t bpp[] = { 0, 32, 16, 16, 8, 8, 8, 4, 4, 4 };
    const uint32_t format = MEM_HU(0x08, img);
    const uint32_t pixels = (uint32_t)MEM_W(0x14, img) & 0x3FFFFFF;
    if (format < 1 || format > 9) {
        return;
    }
    aidyn_page_log_image_start = pixels;
    aidyn_page_log_image_end = pixels + 320 * 240 * bpp[format] / 8;
    // N64BorgImageDraw(g, img, float x, float y, u16 xOff, u16 yOff, u16 h, u16 v, float xScale, float yScale, ...):
    // x and y arrive in a2 and a3, the rest on the stack from sp+0x10.
    const gpr sp = ctx->r29;
    float x, y, xs, ys;
    uint32_t w;
    w = (uint32_t)ctx->r6; std::memcpy(&x, &w, 4);
    w = (uint32_t)ctx->r7; std::memcpy(&y, &w, 4);
    w = (uint32_t)MEM_W(0x20, sp); std::memcpy(&xs, &w, 4);
    w = (uint32_t)MEM_W(0x24, sp); std::memcpy(&ys, &w, 4);
    char line[160];
    snprintf(line, sizeof(line), "page draw: fmt %u pixels %06X at %.2f,%.2f off %u,%u to %u,%u scale %.3f,%.3f",
             format, pixels, x, y, MEM_W(0x10, sp) & 0xFFFF, MEM_W(0x14, sp) & 0xFFFF, MEM_W(0x18, sp) & 0xFFFF,
             MEM_W(0x1C, sp) & 0xFFFF, xs, ys);
    static std::mutex mutex;
    static std::set<std::string> printed;
    std::lock_guard lock(mutex);
    if (printed.insert(line).second) {
        fprintf(stdout, "%s\n", line);
        fflush(stdout);
    }
}

void normalize_big_draw(uint8_t* rdram, recomp_context* ctx);  // below, "Big pictures"

void note_page_arrow(uint8_t* rdram, recomp_context* ctx);  // "Button prompts", below

void aidyn_save_picture_drawn(uint8_t* rdram, gpr img);  // src/game/save_pictures.cpp
void aidyn_frame_grab(uint8_t* rdram, float extra);      // src/game/save_pictures.cpp: tools/dev/pad.sh frame
void aidyn_page_words_drawn(uint8_t* rdram, gpr img);    // src/game/page_words.cpp

void aidyn_hud_frames_image(uint8_t* rdram, recomp_context* ctx);  // "Portrait frames", near the end

bool glyph_as_key(uint8_t* rdram, recomp_context* ctx);  // "Keys in the game's text", below

extern "C" int aidyn_ui_image_seen(uint8_t* rdram, recomp_context* ctx) {
    if (glyph_as_key(rdram, ctx)) {
        return 1;  // a button symbol in the game's text, drawn as a key cap: the font's own is skipped
    }
    aidyn_hud_frames_image(rdram, ctx);
    note_page_arrow(rdram, ctx);
    if (ctx->r5 != 0) {
        aidyn_save_picture_drawn(rdram, ctx->r5);
        aidyn_page_words_drawn(rdram, ctx->r5);
    }
    static const bool page_log = std::getenv("AIDYN_PAGE_LOG") != nullptr;
    if (page_log) {
        log_page_draw(rdram, ctx);
    }
    normalize_big_draw(rdram, ctx);
    const gpr img = ctx->r5;
    static const char* dir = std::getenv("AIDYN_UI_LOG");
    if (dir == nullptr || *dir == '\0' || img == 0) {
        return 0;
    }
    static std::mutex mutex;
    static std::set<uint64_t> seen;
    const uint32_t format = MEM_HU(0x08, img);
    const uint32_t width = MEM_HU(0x0A, img);
    const uint32_t height = MEM_HU(0x0C, img);
    const uint32_t palette = (uint32_t)MEM_W(0x10, img);
    const uint32_t pixels = (uint32_t)MEM_W(0x14, img);
    // Bits per pixel for Borg8Format 1..9: RGBA32 RGBA16 IA16 CI8 IA8 I8 CI4 IA4 I4.
    static const uint32_t bpp[] = { 0, 32, 16, 16, 8, 8, 8, 4, 4, 4 };
    if (format < 1 || format > 9 || width == 0 || height == 0 || width > 1024 || height > 1024) {
        return 0;
    }
    // The game reuses memory: a page's background can later load where another picture used to be. Images are told
    // apart by address and content (FNV-1a over pixels and palette), so each distinct picture is saved once.
    const uint32_t bytes = width * height * bpp[format] / 8;
    const uint32_t palette_entries = (format == 4) ? 256 : (format == 7) ? 16 : 0;
    uint64_t hash = 0xCBF29CE484222325ULL;
    auto mix = [&](uint32_t address, uint32_t count) {
        for (uint32_t i = 0; i < count; i++) {
            hash = (hash ^ MEM_BU(i, (gpr)(int32_t)address)) * 0x100000001B3ULL;
        }
    };
    mix(pixels, bytes);
    if (palette_entries != 0 && palette != 0) {
        mix(palette, palette_entries * 2);
    }
    std::lock_guard lock(mutex);
    if (!seen.insert(hash ^ pixels).second) {
        return 0;
    }
    std::filesystem::create_directories(dir);
    char name[48];
    snprintf(name, sizeof(name), "%08X_%016llX", pixels, (unsigned long long)hash);
    auto save = [&](const std::string& path, uint32_t address, uint32_t count) {
        FILE* f = fopen(path.c_str(), "wb");
        if (f == nullptr) {
            return;
        }
        for (uint32_t i = 0; i < count; i++) {
            fputc(MEM_BU(i, (gpr)(int32_t)address), f);
        }
        fclose(f);
    };
    save(std::string(dir) + "/" + name + ".bin", pixels, bytes);
    if (palette_entries != 0 && palette != 0) {
        save(std::string(dir) + "/" + name + ".pal", palette, palette_entries * 2);
    }
    if (FILE* log = fopen((std::string(dir) + "/images.jsonl").c_str(), "a")) {
        fprintf(log, "{\"pixels\": \"%08X\", \"file\": \"%s\", \"format\": %u, \"width\": %u, \"height\": %u, \"palette\": \"%08X\", \"borg\": %d}\n",
                pixels, name, format, width, height, palette, (int)MEM_W(0x00, img));
        fclose(log);
    }
    return 0;
}

// Menus drawn this frame. RT64's widescreen keeps some 2D draws centred and stretches others, which pulls apart menus
// that mix both (the equipment page's slot frames slid away from their icons; Level/Gold went missing). The pause menu
// (PauseWidget::Render, every page, also the combat inventory) and the equipment doll in shops (WidgetDollMenu's
// Render, 0x80030430 from its vtable at 0x800CF3D0) call this through aidyn.us.toml hooks; rt64_context.cpp shows
// those frames in 4:3.
#include <atomic>
std::atomic_bool aidyn_menu_frame{ false };

extern "C" void aidyn_menu_drawn(void) {
    aidyn_menu_frame.store(true, std::memory_order_relaxed);
}

// The pause menu opens with a reveal: bigAssOpenCallback_1 widens gGlobals.scrollLocation, the clip every page is
// drawn through, towards 0..320 in step with the 3D frame animation, and marks the menu open when that animation ends.
// It ends a few steps early, leaving the clip at 17..303 when the menu opens on the equipment page (other pages
// similar) until the menu closes. A TV's overscan and the game's black borders hid those edges. Here they showed as a
// narrower page, and the journal slid in under that clip was cut into texture strips the HD pack doesn't have, so it
// fell back to the original parchment. aidyn.us.toml hooks the "menu open" store to finish the reveal at 0..320.
gpr pause_scroll_base = 0;  // &gGlobals.scrollLocation - 0x18 (the hook's s7): the clip the pages are drawn through is the s16 pair at +0x18

extern "C" void aidyn_menu_opened(uint8_t* rdram, gpr scroll) {
    pause_scroll_base = scroll;
    MEM_H(0x18, scroll) = 0;    // gGlobals.scrollLocation[0]
    MEM_H(0x1A, scroll) = 320;  // gGlobals.scrollLocation[1]
}

// Right-stick camera. Walking uses Camera::Mode0 (ProcessGameCamera_mode0, 0x800A6E64). Each frame it puts the
// camera's target position (Camera_struct.posTarget, +0x18) on the line from the player (aim, +0xC) through the
// camera (pos, +0x0) at the follow distance (+0x5C) and the height angle (+0x48, degrees), with func_800A681C; then
// eases that target towards a second point, behind the player's facing turned by +0x58 degrees (func_800A68E0); and
// eases the camera towards the target. So turning the target alone was undone the next frame, and the game resets
// +0x58 whenever the player moves (func_800A67FC).
//
// Actor::Move (aidyn.us.toml hook at 0x8001532C) calls aidyn_camera_stick for every actor with s3 = the player handler
// (camera pointer at +4) and s2 = the actor. For the player, the right stick's x turns the camera itself (pos and
// posTarget) around the player, and y changes the height angle (+0x48 and the resting angle +0x4C it is reset to),
// both at the same rate, by game ticks (not the host clock, so each shown frame turns evenly). The height angle goes
// the same distance up and down from where the camera rests (walking: 15 degrees, so -15 to 45; the game itself only
// allowed 0 to 45, a third of the way up and two thirds down). graphics.camera_sensitivity (the ReChronicled page's
// Walking camera sensitivity, 0.5x to 2x) scales the stick's speed, not the mouse's (the Controls page has its own);
// in a fight (gGlobals.gameStateA 2, or 3 paused) graphics.battle_camera_sensitivity does (Battle camera sensitivity,
// 0.25x to 2x, 0.5x by default: spitzdano found 1x too quick there);
// graphics.camera_invert_x / camera_invert_y flip them. Once the camera has been turned, func_800A68E0 (replaced below) keeps
// the camera's own direction as its "behind" point, so the camera stays where it was put and follows at the same
// distance; pressing the right stick (R3) puts it back behind the player at its resting height, as the original. Movement is relative to
// the camera, so an angle relative to the player's facing would make the camera chase itself round in circles.
#include "controls.h"
#include "input.h"
#include "updater.h"
#include "watch.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace {
    float read_f32(uint8_t* rdram, gpr addr) {
        uint32_t bits = (uint32_t)MEM_W(0, addr);
        float f;
        std::memcpy(&f, &bits, sizeof(f));
        return f;
    }
    void write_f32(uint8_t* rdram, gpr addr, float f) {
        uint32_t bits;
        std::memcpy(&bits, &f, sizeof(f));
        MEM_W(0, addr) = (int32_t)bits;
    }

    constexpr float kTurnSpeed = 150.0f;   // degrees a second at full tilt, both axes
    constexpr float kTiltRange = 30.0f;    // degrees up and down from the resting height angle
    float rest_angle = NAN;                // the camera's resting height angle before the stick moved it
    constexpr float kDegToRad = 3.14159265f / 180.0f;
    std::atomic_bool free_camera{ false };  // turned by the right stick since the last recentre
}

extern "C" void aidyn_camera_stick(uint8_t* rdram, gpr handler, gpr actor) {
    if (!aidyn::settings::graphics().right_stick_camera || (MEM_HU(0x1E, actor) & 1) == 0) {
        return;  // not the player character
    }
    gpr cam = (gpr)(int32_t)MEM_W(4, handler);
    if (cam == 0) {
        return;
    }
    const float dt = 1.0f / 60.0f;  // called once per game tick, which is 1/60 s of game time

    static bool was_clicked = false;
    const bool clicked = aidyn::input::right_stick_click();
    if (clicked && !was_clicked) {
        free_camera = false;  // back behind the player (the original follow camera)
        if (!std::isnan(rest_angle)) {
            write_f32(rdram, cam + 0x48, rest_angle);
            write_f32(rdram, cam + 0x4C, rest_angle);
            rest_angle = NAN;
        }
    }
    was_clicked = clicked;

    float rx, ry;
    aidyn::input::right_stick(&rx, &ry);
    if (aidyn::settings::graphics().camera_invert_x) {
        rx = -rx;
    }
    if (aidyn::settings::graphics().camera_invert_y) {
        ry = -ry;
    }
    // The mouse (src/main/controls.cpp): degrees turned and tilted since the last tick, on top of the stick's.
    float mouse_turn = 0.0f, mouse_tilt = 0.0f;
    aidyn::controls::look(&mouse_turn, &mouse_tilt);
    if (aidyn::settings::graphics().camera_invert_x) {
        mouse_turn = -mouse_turn;
    }
    const uint8_t state = MEM_BU(0, (gpr)(int32_t)0x800D80C8);  // gGlobals.gameStateA: 2 a fight, 3 paused in one
    const float speed = kTurnSpeed * (state == 2 || state == 3 ? aidyn::settings::graphics().battle_camera_sensitivity
                                                               : aidyn::settings::graphics().camera_sensitivity);
    const float turn = rx * speed * dt + mouse_turn;   // right positive
    const float tilt = ry * speed * dt + mouse_tilt;   // up positive
    if (turn != 0.0f) {
        const float a = turn * kDegToRad;  // stick right: the view turns right
        const float c = std::cos(a), s = std::sin(a);
        const float ax = read_f32(rdram, cam + 0x0C), az = read_f32(rdram, cam + 0x14);
        for (int point : { 0x00, 0x18 }) {  // pos, posTarget
            const float dx = read_f32(rdram, cam + point) - ax, dz = read_f32(rdram, cam + point + 8) - az;
            write_f32(rdram, cam + point, ax + dx * c - dz * s);
            write_f32(rdram, cam + point + 8, az + dx * s + dz * c);
        }
        free_camera = true;
    }
    if (tilt != 0.0f) {
        if (std::isnan(rest_angle)) {
            rest_angle = read_f32(rdram, cam + 0x4C);
        }
        const float lo = rest_angle - kTiltRange, hi = rest_angle + kTiltRange;
        float angle = read_f32(rdram, cam + 0x48) - tilt;  // stick up: the camera dips, looking up
        angle = std::clamp(angle, lo, hi);
        write_f32(rdram, cam + 0x48, angle);
        write_f32(rdram, cam + 0x4C, angle);
        static const bool log = std::getenv("AIDYN_CAMERA_LOG") != nullptr;
        if (log) {
            fprintf(stderr, "camera: height angle %.1f (limits %.1f..%.1f), distance %.1f\n", angle, lo, hi,
                    read_f32(rdram, cam + 0x5C));
        }
    }
}

// func_800A68E0(Camera_struct* cam, vec3f* out, vec3f* facing): Mode0's "behind the player" point, the player's facing
// turned by cam+0x58 degrees at the follow distance and height angle. Same, except after the right stick has turned the
// camera: then the direction is the camera's own (Camera_struct.rotationXZ, +0x30, player minus camera), as
// func_800A681C uses, so Mode0 has nothing to swing back to.
extern "C" void func_800317E0(uint8_t* rdram, recomp_context* ctx);  // DollMenuLists::ShowEXPCosts (recompiled)
extern "C" void func_800A68E0(uint8_t* rdram, recomp_context* ctx) {
    const gpr cam = ctx->r4, out = ctx->r5, facing = ctx->r6;
    const float dtor = read_f32(rdram, (gpr)(int32_t)0x800D5828);   // the game's degrees-to-radians constant
    const float deg180 = read_f32(rdram, (gpr)(int32_t)0x800D582C); // 180.0
    const float dist = read_f32(rdram, cam + 0x5C);
    float dx, dz;
    if (free_camera && aidyn::settings::graphics().right_stick_camera) {
        dx = -read_f32(rdram, cam + 0x30);
        dz = -read_f32(rdram, cam + 0x34);
    } else {
        const float a = read_f32(rdram, cam + 0x58) * dtor;
        const float s = std::sin(a), c = std::cos(a);
        const float fx = read_f32(rdram, facing + 0), fz = read_f32(rdram, facing + 8);
        dx = c * fx + s * fz;
        dz = c * fz - s * fx;
    }
    write_f32(rdram, out + 0, read_f32(rdram, cam + 0x0C) + dx * dist);
    write_f32(rdram, out + 4, read_f32(rdram, cam + 0x10) +
                              std::sin((deg180 - read_f32(rdram, cam + 0x48)) * dtor) * dist);
    write_f32(rdram, out + 8, read_f32(rdram, cam + 0x14) + dz * dist);
}

// Big pictures. N64BorgImageDraw(g, img, x, y, xOff, yOff, h, v, xScale, yScale, ...) draws the part [xOff, h) x
// [yOff, v) of an image. One that doesn't fit TMEM in one load (page backgrounds, title cards, the Controller Pak
// screen, map pieces, clouds) goes in strips of whole rows of that part, so every crop (a page sliding in, a reveal,
// a list redrawing behind a line of text) loads differently shaped strips, and a texture pack, which matches strips
// by their exact contents, only had the crops someone happened to capture. Here, on entry, such a draw is widened to
// the image's full width and the rows from the strip grid line at or above yOff to the image's bottom, moved so the
// requested part stays where it was; on exit (aidyn.us.toml hook before the return), each texture rectangle the
// game wrote is clipped back to the requested area, its texture coordinates moved to match, and rectangles left
// with nothing are turned into no-ops. Every draw of an image then loads the same few strips, which tools/hdui
// makes for every such image in the ROM. The two font sheets (36x414) are left alone: they are drawn a glyph at a
// time and the pack covers every glyph crop.
namespace {
    struct BigDraw {
        bool active = false;
        gpr g_in = 0, sp = 0;
        uint16_t xoff = 0, yoff = 0, h = 0, v = 0;
        int32_t cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;  // requested area, screen pixels in 10.2 fixed point
        bool title_card = false;                      // the title screen's card (188x174 RGBA16): add the branding
        float ox = 0, oy = 0, sx = 1, sy = 1;         // where the image's texel (0, 0) lands, and its scale (pixels)
    };
    BigDraw big_draw;

    // Rows between strips for a full-width load: N64BorgImageDraw's own rule (TMEM size over the padded row size, less
    // the extra row each strip loads for filtering).
    int strip_step(uint32_t format, uint32_t w) {
        auto pad = [](uint32_t n, uint32_t m) { return (n + m - 1) / m * m; };
        switch (format) {
            case 1: return (int)(0x1000 / (pad(w, 2) * 4)) - 1;                       // RGBA32
            case 2: case 3: return (int)(0x1000 / (pad(w, 4) * 2)) - 1;               // RGBA16, IA16
            case 4: return (int)(0x800 / pad(w, 8)) - 1;                              // CI8
            case 5: case 6: return (int)(0x1000 / pad(w, 8)) - 1;                     // IA8, I8
            case 7: return (int)(0x800 / (pad(w, 16) / 2)) - 1;                       // CI4
            default: return (int)(0x1000 / (pad(w, 16) / 2)) - 1;                    // IA4, I4
        }
    }
}

void normalize_big_draw(uint8_t* rdram, recomp_context* ctx) {
    big_draw.active = false;
    const gpr img = ctx->r5;
    if (img == 0) {
        return;
    }
    static const uint32_t bpp[] = { 0, 32, 16, 16, 8, 8, 8, 4, 4, 4 };
    const uint32_t format = MEM_HU(0x08, img), w = MEM_HU(0x0A, img), h_img = MEM_HU(0x0C, img);
    if (format < 1 || format > 9 || w == 0 || h_img == 0 || (w == 36 && h_img == 414)) {
        return;
    }
    const uint32_t capacity = (format == 4 || format == 7) ? 0x800 : 0x1000;
    if (w * h_img * bpp[format] / 8 <= capacity) {
        return;
    }
    const gpr sp = ctx->r29;
    const uint16_t xoff = MEM_HU(0x12, sp), yoff = MEM_HU(0x16, sp), h = MEM_HU(0x1A, sp), v = MEM_HU(0x1E, sp);
    const int step = strip_step(format, w);
    if (h <= xoff || v <= yoff || h > w || v > h_img || step < 1) {
        return;
    }
    const float hs = read_f32(rdram, (gpr)(int32_t)0x800E49A0), vs = read_f32(rdram, (gpr)(int32_t)0x800E49A4);
    const float xs = read_f32(rdram, sp + 0x20), ys = read_f32(rdram, sp + 0x24);
    float x, y;
    uint32_t bits = (uint32_t)ctx->r6;
    std::memcpy(&x, &bits, 4);
    bits = (uint32_t)ctx->r7;
    std::memcpy(&y, &bits, 4);
    // The title card: the game puts it at x 54 to 242, centred on 148 (an N64 TV's overscan hid that); it goes 12 units
    // right, to the middle of the screen, under Press Start and the line above it (spitzdano, 2026-10-30). Its
    // "Rechronicled" (draw_title_branding) follows from d.ox.
    if (format == 2 && w == 188 && h_img == 174) {
        x += 12.0f;
    }
    // The requested area, worked out as N64BorgImageDraw does.
    const int32_t left = (int32_t)(x * hs * 4.0f);
    const int32_t top = (int32_t)(y * vs * 4.0f);
    BigDraw d;
    d.active = true;
    d.g_in = ctx->r4;
    d.sp = sp;
    d.xoff = xoff; d.yoff = yoff; d.h = h; d.v = v;
    d.cx0 = left;
    d.cx1 = left + (int32_t)((float)(int)(h - xoff) * xs * hs * 4.0f);
    d.cy0 = top;
    d.cy1 = (int32_t)(y * vs * 4.0f + (float)(int)(v - yoff) * ys * vs * 4.0f);
    d.title_card = format == 2 && w == 188 && h_img == 174;
    if (d.title_card && std::getenv("AIDYN_BOX_LOG") != nullptr) {
        static float logged = -1.0f;
        if (logged != x) {
            logged = x;
            fprintf(stdout, "Title card: x %g (xoff %u, scale %g) to %g of 320, y %g (moved 12 right)\n", x, xoff, xs, x + (h - xoff) * xs, y);
        }
    }
    d.ox = (x - (float)xoff * xs) * hs;
    d.oy = (y - (float)yoff * ys) * vs;
    d.sx = xs * hs;
    d.sy = ys * vs;
    // Widen to the full width, from the strip grid line at or above yOff to the bottom.
    const uint16_t yoff2 = (uint16_t)(yoff / step * step);
    x -= (float)xoff * xs;
    y -= (float)(yoff - yoff2) * ys;
    std::memcpy(&bits, &x, 4);
    ctx->r6 = (int32_t)bits;
    std::memcpy(&bits, &y, 4);
    ctx->r7 = (int32_t)bits;
    MEM_H(0x12, sp) = 0;
    MEM_H(0x16, sp) = yoff2;
    MEM_H(0x1A, sp) = (uint16_t)w;
    MEM_H(0x1E, sp) = (uint16_t)h_img;
    big_draw = d;
}

gpr draw_title_branding(uint8_t* rdram, gpr g, float ox, float oy, float sx, float sy, uint32_t rgba);  // "Title screen"
gpr title_versions_panel(uint8_t* rdram, gpr g);  // the list of versions Y opens (the title screen)

extern "C" void aidyn_image_draw_done(uint8_t* rdram, recomp_context* ctx) {
    if (!big_draw.active) {
        return;
    }
    const BigDraw d = big_draw;
    big_draw.active = false;
    // The caller's stack arguments go back as they were (a caller may draw again with the same ones).
    MEM_H(0x12, d.sp) = d.xoff;
    MEM_H(0x16, d.sp) = d.yoff;
    MEM_H(0x1A, d.sp) = d.h;
    MEM_H(0x1E, d.sp) = d.v;
    const gpr end = ctx->r2;
    for (gpr g = d.g_in; g + 16 < end; g += 8) {
        const uint32_t w0 = (uint32_t)MEM_W(0, g);
        if ((w0 >> 24) != 0xE4 || ((uint32_t)MEM_W(8, g) >> 24) != 0xE1 || ((uint32_t)MEM_W(16, g) >> 24) != 0xF1) {
            continue;
        }
        // gSPTextureRectangle: E4 xh yh | tile xl yl, E1 s t, F1 dsdx dtdy (screen 10.2, s/t S10.5, dsdx/dtdy S5.10).
        const uint32_t w1 = (uint32_t)MEM_W(4, g), st = (uint32_t)MEM_W(12, g), dd = (uint32_t)MEM_W(20, g);
        const int32_t xh = (w0 >> 12) & 0xFFF, yh = w0 & 0xFFF, xl = (w1 >> 12) & 0xFFF, yl = w1 & 0xFFF;
        int32_t s = (int16_t)(st >> 16), t = (int16_t)(st & 0xFFFF);
        const int32_t dsdx = (int16_t)(dd >> 16), dtdy = (int16_t)(dd & 0xFFFF);
        const int32_t nxl = std::max(xl, d.cx0), nyl = std::max(yl, d.cy0);
        const int32_t nxh = std::min(xh, d.cx1), nyh = std::min(yh, d.cy1);
        if (nxl >= nxh || nyl >= nyh) {
            for (int i = 0; i < 3; i++) {  // G_SPNOOP
                MEM_W(i * 8, g) = 0;
                MEM_W(i * 8 + 4, g) = 0;
            }
        } else {
            // (pixels / 4) * (texels per pixel / 1024) * 32 = 10.2 pixels * dsdx / 128.
            s += ((nxl - xl) * dsdx + 64) >> 7;
            t += ((nyl - yl) * dtdy + 64) >> 7;
            MEM_W(0, g) = (int32_t)(0xE4000000u | ((uint32_t)nxh << 12) | (uint32_t)nyh);
            MEM_W(4, g) = (int32_t)((w1 & 0x07000000u) | ((uint32_t)nxl << 12) | (uint32_t)nyl);
            MEM_W(12, g) = (int32_t)(((uint32_t)(s & 0xFFFF) << 16) | (uint32_t)(t & 0xFFFF));
        }
        g += 16;
    }
    if (d.title_card) {
        // The card's colour and fade: N64BorgImageDraw's r, g, b, a (stack words at +0x28..+0x34).
        const uint32_t rgba = (uint32_t)MEM_BU(0x2B, d.sp) << 24 | (uint32_t)MEM_BU(0x2F, d.sp) << 16 |
                              (uint32_t)MEM_BU(0x33, d.sp) << 8 | MEM_BU(0x37, d.sp);
        ctx->r2 = draw_title_branding(rdram, ctx->r2, d.ox, d.oy, d.sx, d.sy, rgba);
    }
}

// Draw distance. The field keeps a 3x3 block of map cells loaded around the player (100 units each outdoors; world
// space has its origin at the centre cell's corner) and draws them with a far clip of 180 units (RenderZones,
// aidyn.us.toml hook), so with the fog at the far end of the depth range the loaded ground ends 100 to 280 units away.
// settings.json draw_distance (1..3) is used three ways (and a fourth further down: monsters, people and items):
// - The far clip follows the loaded ground: each frame it goes to where the view (the whole picture's width) leaves
//   the 3x3 block, never under the original 180 nor over 180 x draw_distance, eased so it doesn't jump when turning.
//   The game's fog still thickens into it, so the edge of the loaded world never shows.
// - Props (trees, rocks, objects: RenderVoxelScenes) measure their distance from the player as 1/draw_distance of it
//   (aidyn.us.toml hook after its Vec3Dist), so their cut-off and level-of-detail bands move out together.
// - The views the game culls with were made for 4:3: map cells outside a 42.5-degree wedge 200 units long
//   (func_8000D270: 0x800CD6F4 length, 0x800CD6F8 margin, 0x800CD6FC angle) and props outside a cone fading from
//   37.5 to 42.5 degrees (RenderVoxelScenes: 0x800CD6A0, 0x800CD6A4, radians). Each constant is read only there; they
//   are rewritten each frame for the picture's width (the field's vertical field of view is 45 degrees) and the far
//   clip, so nothing is cut at the sides of a 16:9 or 21:9 picture.
namespace {
    constexpr int32_t kGlobals = 0x800D8088;
    constexpr float kPi = 3.14159265f;

    float view_aspect() {
        const auto& gfx = aidyn::settings::graphics();
        switch (gfx.aspect) {
            case aidyn::settings::Aspect::Ratio: return (float)gfx.aspect_ratio;
            case aidyn::settings::Aspect::Window: return 2.4f;  // assume an ultrawide window
            default: return 4.0f / 3.0f;
        }
    }

    // Half the horizontal field of view, degrees.
    float half_view_degrees() {
        return std::atan(std::tan(22.5f * kPi / 180.0f) * view_aspect()) * 180.0f / kPi;
    }

    int far_ring_radius();  // below, "Far map cells": 1 = only the game's 3x3 block
    float far_clip_now = 180.0f;  // the field's far clip this frame (aidyn_field_far_plane)

    // Depth (along the view) at which the picture first leaves the loaded block of cells.
    float loaded_edge_depth(uint8_t* rdram) {
        const gpr g = (gpr)kGlobals;
        const float px = read_f32(rdram, g + 0x214), pz = read_f32(rdram, g + 0x21C);  // gCamera.pos
        const float ax = read_f32(rdram, g + 0x220), az = read_f32(rdram, g + 0x228);  // gCamera.aim
        const float cx = read_f32(rdram, (gpr)(int32_t)0x800D8404), cz = read_f32(rdram, (gpr)(int32_t)0x800D8408);
        float fx = ax - px, fz = az - pz;
        const float len = std::sqrt(fx * fx + fz * fz);
        if (len < 1e-4f || cx <= 0.0f || cz <= 0.0f) {
            return 1e9f;
        }
        fx /= len;
        fz /= len;
        const float half = half_view_degrees() * kPi / 180.0f;
        const float r = (float)far_ring_radius();
        float depth = 1e9f;
        for (int k = -4; k <= 4; k++) {
            const float a = half * (float)k / 4.0f, c = std::cos(a), sn = std::sin(a);
            const float dx = fx * c - fz * sn, dz = fx * sn + fz * c;
            float t = 1e9f;
            if (dx > 1e-5f) t = std::min(t, ((r + 1.0f) * cx - px) / dx);
            if (dx < -1e-5f) t = std::min(t, (-r * cx - px) / dx);
            if (dz > 1e-5f) t = std::min(t, ((r + 1.0f) * cz - pz) / dz);
            if (dz < -1e-5f) t = std::min(t, (-r * cz - pz) / dz);
            depth = std::min(depth, std::max(t, 0.0f) * c);
        }
        return depth;
    }

    void write_f32_at(uint8_t* rdram, int32_t address, float f) {
        write_f32(rdram, (gpr)address, f);
    }
}

extern "C" void get_memFree(uint8_t* rdram, recomp_context* ctx);  // the game's free heap bytes (0x8008E980)

// AIDYN_FAR_LOG also counts, per second, the props tried and how many are near enough to draw by the original rule
// and by the scaled one.
static int props_tried = 0, props_original = 0, props_scaled = 0;

// AIDYN_FAR_LOG=1: once a second, the far clip, the loaded ground's edge and the game's free heap.
static void log_far(uint8_t* rdram, recomp_context* ctx, float clip, float edge) {
    static const bool enabled = std::getenv("AIDYN_FAR_LOG") != nullptr;
    static int frames = 0;
    if (!enabled || ++frames % 60 != 0) {
        return;
    }
    recomp_context saved = *ctx;  // mid-function: every register is someone's
    get_memFree(rdram, ctx);
    const uint32_t free_bytes = (uint32_t)ctx->r2;
    *ctx = saved;
    fprintf(stdout, "far %.0f edge %.0f free heap %u KB, props a frame: tried %d, near enough %d originally, %d now\n",
            clip, std::min(edge, 9999.0f), free_bytes / 1024, props_tried / 60, props_original / 60, props_scaled / 60);
    props_tried = props_original = props_scaled = 0;
    fflush(stdout);
}

extern "C" uint32_t aidyn_field_far_plane(uint8_t* rdram, recomp_context* ctx, uint32_t far_bits) {
    float original;
    std::memcpy(&original, &far_bits, sizeof(original));
    const float scale = aidyn::settings::graphics().draw_distance;
    const float edge = loaded_edge_depth(rdram);
    const float target = std::clamp(edge, original, original * scale);
    static float current = 0.0f;
    current = current <= 0.0f ? target : current + (target - current) * 0.12f;
    const float clip = std::clamp(current, original, original * scale);
    far_clip_now = clip;
    const float half = half_view_degrees();
    write_f32_at(rdram, 0x800CD6F4, clip * (200.0f / 180.0f));                  // cell wedge length (200 at 180)
    write_f32_at(rdram, 0x800CD6FC, std::max(42.5f, half + 13.6f));            // cell wedge angle, degrees
    write_f32_at(rdram, 0x800CD6A0, std::max(37.5f, half + 8.6f) * kPi / 180.0f);   // props: fading from
    write_f32_at(rdram, 0x800CD6A4, std::max(42.5f, half + 13.6f) * kPi / 180.0f);  // props: gone at
    log_far(rdram, ctx, clip, edge);
    uint32_t bits;
    std::memcpy(&bits, &clip, sizeof(clip));
    return bits;
}

// Monsters, people and items farther away. Props are drawn to about 40 units (their typical cut-off) x draw_distance,
// but the field shows characters only within 20 units of the camera's aim and moves them only within 30, and the
// items lying about (the models loot containers show: chests, bags, herb patches, gem veins...) have cut-offs of 5 to
// 30. With draw_distance above 1 they reach twice as far as the props: the original x draw_distance at least, and
// 80 x draw_distance from draw_distance 2 up (160 units at 2, 240 at 3; the far clip there is 180 or more, the fog
// clear), so one in view doesn't vanish as you back away. They exist only in the game's own 3x3 map cells (100 units
// each, the party in the middle one), so past those there are none to show. Their footsteps and other animation
// sounds still fade out at 15 units ("Sound falloff"): the game skips a sound at volume 0, so far ones cost nothing.
namespace {
    float reach(float original) {
        const float dd = aidyn::settings::graphics().draw_distance;
        const float scaled = original * dd;
        return std::max(scaled, scaled + (80.0f * dd - scaled) * std::clamp(dd - 1.0f, 0.0f, 1.0f));
    }

    // Every model a loot container's linked scene object shows, in any map (Borg9 Container voxel objects -> their
    // Scene link -> its Borg5 models): LootChestClosed, LootBagClosed, LootCloverPatch, LootPepperPlant, LootGemVein,
    // LootKendallsHat, crates and barrels and the odd one-off; the chest and bag once opened or blown open
    // (LootChestOpened 0x909, LootChestExploded 0x905, LootBagOpened 0xBAC, LootBagExploded 0xBA8: the game swaps the
    // model); and the teleporters (BORG5_Teleporter 0xC54). Not the glowing lights you follow through the first forest
    // (0x1910, unnamed in the decomp): drawn farther they vanished before you reached them, so they stay props. Where
    // the same model stands as plain decoration it reaches as far too, so seeing one from afar doesn't tell it holds
    // loot.
    bool item_model(uint32_t model) {
        static constexpr uint32_t kItems[] = { 1969, 2032, 2072, 2218, 2246, 2309, 2311, 2313, 2339, 2508, 2546, 2598,
                                               2947, 2952, 2984, 2986, 2988, 3007, 3033, 3156, 3219, 3221, 3223, 14342 };
        return std::find(std::begin(kItems), std::end(kItems), model) != std::end(kItems);
    }

    // PlayerHandler (gGlobals.gameVars.PlayerHandler, 0x800D8440): characters are drawn within shadowDist (+0x64) of
    // the camera's aim and moved, animated and kept loaded within +0x68. ZoneEngineInit sets them to 20 and 30 for the
    // field (128 in combat, 0 on the title screen).
    constexpr int32_t kActorDraw = (int32_t)0x800D84A4;
    constexpr int32_t kActorMove = (int32_t)0x800D84A8;

    // AIDYN_ACTOR_LOG=1: every 2 s, how many characters a frame are drawn (fade checks) and the farthest.
    bool actor_log() {
        static const bool on = std::getenv("AIDYN_ACTOR_LOG") != nullptr;
        return on;
    }
    int actor_checks = 0, actor_frames = 0, items_seen = 0, items_before = 0, items_now = 0;
    float actor_farthest = 0.0f;
}

// A pathlight: a scene object whose second model is BORG5_OrianaLight (RenderVoxelScenes' own test).
static bool pathlight(uint8_t* rdram, gpr voxel) {
    return MEM_HU(0x68, voxel) >= 2 && (uint32_t)MEM_W(0x28 + 12 + 4, voxel) == 0x374A;
}

extern "C" void aidyn_prop_distance(uint8_t* rdram, recomp_context* ctx) {
    const float scale = aidyn::settings::graphics().draw_distance;
    float prox;
    uint32_t bits = ctx->f0.u32l;
    std::memcpy(&prox, &bits, sizeof(prox));
    const gpr prop = ctx->r19;  // s3: the prop's voxel object (header.size +0xC, models from +0x28, count +0x68)
    const float size = read_f32(rdram, prop + 0xC);  // the prop's cut-off distance
    props_tried++;
    props_original += prox < size;
    const uint16_t models = MEM_HU(0x68, prop);
    if ((MEM_HU(0x6A, prop) & 2) == 0 && models >= 1 && models <= 3 && item_model((uint32_t)MEM_W(0x2C, prop))) {
        // An item: its cut-off (the nearer of size and its farthest level of detail) moves out to reach(). Within its
        // own cut-off the game gets the real distance, so its levels of detail switch where they always did; beyond
        // it, out to reach(), a distance inside its farthest level of detail.
        const float far_lod = read_f32(rdram, prop + 0x28 + 12 * (models - 1));
        const float own = std::min(size, far_lod);
        const float nearer = models >= 2 ? read_f32(rdram, prop + 0x28 + 12 * (models - 2)) : 0.0f;
        items_seen++;
        items_before += prox / scale < own;
        // The game fades its farthest level of detail out over the last unit before far_lod (RenderVoxelScenes); with
        // the reach drawn past it, that unit would show the item half see-through between two solid stretches (the
        // chests in Gwernia's barracks, #22), so the reach takes over from the start of that unit.
        const float start = (far_lod <= size && reach(own) > own + 1.0f) ? own - 1.0f : own;
        if (prox >= start && prox < reach(own)) {
            // Fading in over the last 15% of the reach (it popped in at full strength): the game fades a model in
            // over the last unit of its farthest level of detail, so the band is mapped there.
            const float r = reach(own), band = 0.15f * r;
            prox = (prox > r - band && far_lod <= size) ? far_lod - 1.0f + (prox - (r - band)) / band
                                                       : (nearer + own) * 0.5f;
        }
        items_now += prox < own;
    } else if (pathlight(rdram, prop)) {
        // Oriana's pathlights (the glowing lights through the first forest): the game turns one off for good (and
        // notes it in the save's voxel chart) once its nearer model is chosen, at 5 units. Scaled like the other
        // props that happened at 5 x draw_distance, so they went out while still far off. Within 23 units they get
        // the real distance; beyond, out to 24 x draw_distance, a distance in the unit where the light fades.
        const float far_lod = read_f32(rdram, prop + 0x28 + 12);  // 24
        if (prox >= far_lod - 1.0f) {
            const float r = far_lod * scale;
            prox = prox >= r ? r : far_lod - 1.0f + (prox - (far_lod - 1.0f)) / std::max(r - (far_lod - 1.0f), 1.0f);
        }
    } else {
        prox /= scale;
        // Fading in over the last 20% of the range instead of the game's last unit, which at draw_distance's longer
        // ranges, out of the fog, showed as trees popping in whole (the title flyover's valley, spitzdano): that band of
        // the distance is mapped onto the unit where the game fades the farthest level of detail. Kept inside that
        // level's own band (above the nearer level's fade) and only where the level, not size, is the cut-off.
        if (models >= 1 && models <= 3) {
            const float far_lod = read_f32(rdram, prop + 0x28 + 12 * (models - 1));
            const float nearer = models >= 2 ? read_f32(rdram, prop + 0x28 + 12 * (models - 2)) : 0.0f;
            const float band = std::min(0.2f * far_lod, far_lod - nearer - 3.0f);
            if (far_lod <= size && band > 1.0f && prox > far_lod - band && prox < far_lod) {
                prox = far_lod - 1.0f + (prox - (far_lod - band)) / band;
            }
        }
    }
    props_scaled += prox < size;
    std::memcpy(&bits, &prox, sizeof(prox));
    ctx->f0.u32l = bits;
}

// ProcessPlayers' entry, each frame: the field's own character distances (20 and 30) become reach(20) and 10 more.
extern "C" void aidyn_actor_reach(uint8_t* rdram) {
    if (read_f32(rdram, kActorDraw) == 20.0f && read_f32(rdram, kActorMove) == 30.0f) {
        const float draw = reach(20.0f);
        if (draw != 20.0f) {
            write_f32_at(rdram, kActorDraw, draw);
            write_f32_at(rdram, kActorMove, std::max(30.0f, draw + 10.0f));
            fprintf(stderr, "Characters: drawn within %.0f units, moving within %.0f (draw_distance %.1f)\n", draw,
                    std::max(30.0f, draw + 10.0f), aidyn::settings::graphics().draw_distance);
        }
    }
    if (actor_log() && ++actor_frames >= 120) {
        fprintf(stderr, "actors: %.1f drawn a frame, farthest %.0f units (limit %.0f); items in view a frame: %.1f, "
                "near enough %.1f (was %.1f)\n", actor_checks / 120.0f, actor_farthest, read_f32(rdram, kActorDraw),
                items_seen / 120.0f, items_now / 120.0f, items_before / 120.0f);
        actor_checks = actor_frames = items_seen = items_before = items_now = 0;
        actor_farthest = 0.0f;
    }
}

// PlayerShadowAlpha(handler, actor, dist, alpha), replaced: the game fades a character out over the last 2 units
// before shadowDist; farther out that is a pop, so the fade takes the last tenth of it once that is wider.
extern "C" uint32_t aidyn_actor_alpha(uint8_t* rdram, recomp_context* ctx) {
    const float limit = read_f32(rdram, ctx->r4 + 0x64);
    float dist;
    const uint32_t bits = (uint32_t)ctx->r6;
    std::memcpy(&dist, &bits, sizeof(dist));
    const float fade = std::max(2.0f, limit * 0.1f);
    actor_checks++;
    actor_farthest = std::max(actor_farthest, dist);
    uint32_t a = (uint32_t)ctx->r7 & 0xFF;
    if (limit - fade < dist) {
        a = (uint32_t)std::clamp((limit - dist) / fade * 255.0f, 0.0f, 255.0f);
    }
    const uint32_t own = MEM_BU(0x70C, ctx->r5);  // the actor's shadowAlpha
    return std::min(a, own);
}

// RenderVoxelScenes puts props that are fading (or drawn see-through) in a 32-entry table drawn after the rest
// (0x800E6710, count at 0x800DA38E), without checking it is full. With props drawn farther more can fade at once; when
// it is full the prop is drawn at once instead (aidyn.us.toml hook where an entry is taken).
extern "C" int aidyn_prop_table_full(uint8_t* rdram) {
    return MEM_HU(0, (gpr)(int32_t)0x800DA38E) >= 32;
}

// Far map cells. Outdoors the game keeps only the 3x3 block of map cells around the player, so the ground ends 100 to
// 280 units away. With settings.json draw_distance above 1, rings of cells around that block are loaded and drawn too
// (their ground; within three cells their props too, "Far props" below; no people or collision), out to radius R
// (5x5 at R = 2 ... 9x9 at R = 4, so the far clip, which follows the loaded edge, can reach 180 x draw_distance):
// - Each frame (aidyn.us.toml hook in RenderZones after the game's own cells, display list at sp+0x64): cells that left
//   the radius are freed through the game's free queue; missing cells are loaded, nearest first (two a frame, six
//   while more than 12 are missing: an area just loaded), with the game's BorgAnimLoadScene, while its heap's largest
//   free block stays over 512 KB;
//   each is placed as the game places its neighbours (ZoneMoveSceneDat: flags 0x10, fog, 0x8, 0x4, identity matrices,
//   matrixA at (dx, 0, dz) cells from the centre cell's origin) and drawn, when in view, with SetSceneColors +
//   BorgAnimDrawScene, as the game draws a cell.
// - The 3x3's own neighbours get a copy too, drawn whenever the game has none there. The centre cell's map hides some
//   neighbours on purpose (its Borg9 byte 0x1a, a bit each, cleared by loadGameBorgScenes: the N64's short view mostly
//   couldn't see them), and the game loads a new neighbour over a few frames. Without the copies a cell vanished when
//   the centre moved (the castle across the bay in the title flyover) and nothing past a hidden neighbour showed.
//   Hidden neighbours still have no props or people (the game doesn't load their map).
// - In view (far_cell_visible): a corner or edge midpoint within the picture's half-angle plus 15 degrees, widened for
//   a tilted camera, whose corners reach wider (the flyover's cliffs popped in at the picture's edge), and the far clip.
// - The game is told it has 15 MB of RAM, not 8 (aidyn.us.toml hook in MemoryCheck): its heap grows from 6.2 to 13 MB
//   and its framebuffers move up to just under 15 MB. Nothing in the game assumes 8 MB; RT64 sees 16 MB of addresses.
// - FreeZoneEngine and FreeZoneEngineMemory (leaving the field) free every ring cell.
// The ring cells' scene pointers live in RDRAM (kFarTable) so the game's free queue can clear them.
extern "C" void BorgAnimLoadScene(uint8_t* rdram, recomp_context* ctx);
extern "C" void BorgAnimDrawScene(uint8_t* rdram, recomp_context* ctx);
extern "C" void SetSceneColors(uint8_t* rdram, recomp_context* ctx);
extern "C" void get_memFree_2(uint8_t* rdram, recomp_context* ctx);
extern "C" void AllocFreeQueueItem(uint8_t* rdram, recomp_context* ctx);
extern "C" void loadBorg9(uint8_t* rdram, recomp_context* ctx);
extern "C" void remove_borg_9(uint8_t* rdram, recomp_context* ctx);
extern "C" void RenderVoxelScenes(uint8_t* rdram, recomp_context* ctx);

namespace {
    constexpr uint32_t kGameMemory = 15u << 20;
    constexpr int32_t kFarTable = 0x80F80000;     // RDRAM above the game's 15 MB, above the branding pictures
    constexpr int32_t kQueueA = 0x800D96B0;       // gGlobals.QueueA, the free queue
    constexpr int32_t kMapIndices = 0x800DCBD0;   // gLoadedMapIndecies[22][30][3]: borg5, borg9, borg5 ALT
    constexpr int32_t kZoneDatMtx = 0x800D8168;   // ZoneDat[3][3], 0x20 each, rows of 0x60
    constexpr int kMaxRing = 4, kSide = 2 * kMaxRing + 1;

    struct FarCell {
        int gx = 0, gy = 0;       // map grid cell
        uint16_t borg5 = 0;
        bool used = false;
    };
    FarCell far_cells[kSide * kSide];  // slot k's scene pointer is at kFarTable + 4k
    gpr far_maps[kSide * kSide];       // slot k's map (Borg9Header) for its props, near cells only (see "Far props")
    constexpr int kPropRing = 3;       // props are drawn out to their own reach x draw_distance: big trees to ~240 units
    int far_center_x = -1000, far_center_y = -1000;
    int far_radius_now = 1;

    uint32_t call_game(uint8_t* rdram, recomp_context* ctx, void (*fn)(uint8_t*, recomp_context*),
                       uint32_t a0 = 0, uint32_t a1 = 0, uint32_t a2 = 0, uint32_t a3 = 0) {
        recomp_context saved = *ctx;  // mid-function in the game: every register is someone's
        ctx->r4 = (int32_t)a0;
        ctx->r5 = (int32_t)a1;
        ctx->r6 = (int32_t)a2;
        ctx->r7 = (int32_t)a3;
        fn(rdram, ctx);
        const uint32_t v0 = (uint32_t)ctx->r2;
        *ctx = saved;
        return v0;
    }

    gpr far_slot(int k) {
        return (gpr)(kFarTable + 4 * k);
    }

    bool outdoors(uint8_t* rdram) {
        return MEM_HU(0, (gpr)(int32_t)0x800D8414) == 0  // gGlobals.gameVars.mapDatA: MAPA_Overworld
               && read_f32(rdram, (gpr)(int32_t)0x800D8404) == 100.0f;
    }

    int wanted_radius() {
        const float dd = aidyn::settings::graphics().draw_distance;
        if (dd <= 1.0f) {
            return 1;
        }
        return std::clamp((int)std::ceil(180.0f * dd / 100.0f), 2, kMaxRing);
    }

    uint16_t map_index(uint8_t* rdram, int gx, int gy, int k) {
        if (gx < 1 || gx > 21 || gy < 1 || gy > 29) {
            return 0;
        }
        return MEM_HU(((gx * 30 + gy) * 3 + k) * 2, (gpr)kMapIndices);
    }

    void free_far_map(uint8_t* rdram, recomp_context* ctx, int k);  // "Far props", below

    void free_far_cell(uint8_t* rdram, recomp_context* ctx, int k) {
        if (!far_cells[k].used) {
            return;
        }
        far_cells[k].used = false;
        free_far_map(rdram, ctx, k);
        const uint32_t scene = (uint32_t)MEM_W(0, far_slot(k));
        if (scene == 0) {
            return;
        }
        // Through the game's free queue, which frees at the start of the next frame (the renderer may still be
        // reading this frame's display list) and clears the slot now.
        call_game(rdram, ctx, AllocFreeQueueItem, (uint32_t)kQueueA, (uint32_t)far_slot(k), 1 /* QueueType_Scene */, 0);
    }

    void place_far_cell(uint8_t* rdram, int k, int dx, int dz) {
        const gpr scene = (gpr)(int32_t)MEM_W(0, far_slot(k));
        const float cx = read_f32(rdram, (gpr)(int32_t)0x800D8404), cz = read_f32(rdram, (gpr)(int32_t)0x800D8408);
        MEM_W(0x1F4, scene) = 0x10 | 0x100 | 0x8 | 0x4;  // ZoneMoveSceneDat: SetFlag10, SetFogFlag, SetFlag8, SetFlag4
        for (int m : { 0x88, 0xC8 }) {                    // matrixA, matrixB = identity
            for (int i = 0; i < 16; i++) {
                write_f32(rdram, scene + m + i * 4, (i % 5 == 0) ? 1.0f : 0.0f);
            }
        }
        write_f32(rdram, scene + 0x88 + 48, dx * cx);     // MatrixASetPos: matrixA[3][0..2]
        write_f32(rdram, scene + 0x88 + 56, dz * cz);
    }

    // In view: some corner of the cell within the picture's width (plus a margin) and the far clip.
    bool far_cell_visible(uint8_t* rdram, int dx, int dz, float clip) {
        const gpr g = (gpr)kGlobals;
        const float px = read_f32(rdram, g + 0x214), pz = read_f32(rdram, g + 0x21C);
        float fx = read_f32(rdram, g + 0x220) - px, fz = read_f32(rdram, g + 0x228) - pz;
        const float len = std::sqrt(fx * fx + fz * fz);
        if (len < 1e-4f) {
            return true;
        }
        fx /= len;
        fz /= len;
        const float cx = read_f32(rdram, (gpr)(int32_t)0x800D8404), cz = read_f32(rdram, (gpr)(int32_t)0x800D8408);
        // The picture's corners reach wider than its horizontal half-angle when the camera is tilted (up or down): a
        // corner ray (tan h, tan v, 1) pitched by p has horizontal angle atan(tan h / (cos p - sin |p| tan v)); past
        // straight down (the denominator 0) it covers every direction. The field's vertical half-angle is 22.5.
        const float dy = read_f32(rdram, g + 0x224) - read_f32(rdram, g + 0x218);
        const float pitch = std::atan2(std::fabs(dy), len);
        const float denom = std::cos(pitch) - std::sin(pitch) * std::tan(22.5f * kPi / 180.0f);
        if (denom <= 0.05f) {
            return true;
        }
        const float half = std::atan2(std::tan(half_view_degrees() * kPi / 180.0f), denom);
        const float cosv = std::cos(std::min(half + 15.0f * kPi / 180.0f, kPi));
        for (int i = 0; i <= 2; i++) {
            for (int j = 0; j <= 2; j++) {  // corners and edge midpoints
                const float x = (dx + i * 0.5f) * cx - px, z = (dz + j * 0.5f) * cz - pz;
                const float d = std::sqrt(x * x + z * z);
                if (d < 1.0f) {
                    return true;
                }
                if ((x * fx + z * fz) / d >= cosv && d * ((x * fx + z * fz) / d) <= clip + 10.0f) {
                    return true;
                }
            }
        }
        return false;
    }

}

namespace {
    int far_ring_radius() {
        return far_radius_now;
    }
}

// Far props. The trees, rocks, buildings and chests' models of a map cell (its Borg9 map's scene objects) are drawn by
// RenderVoxelScenes only for the game's 3x3 block; the far cells above are ground only. With draw_distance above 1,
// props reach past the 3x3 (to about 40 x draw_distance), so whole groups of trees popped in each time the camera's
// cell changed and the next cells' maps arrived (the title flyover's valley before the castle, spitzdano). So the cells
// within kPropRing of the centre get their map too, loaded with loadBorg9 alone (no collision, wanderers, sounds or
// containers: loading_map_data's other steps), their scene objects marked active as VoxelObjects_Activate would with
// the Expansion Pak (all but VOXEL_JumperPak ones; the voxel chart's few changed objects aren't looked up), and drawn
// with the game's RenderVoxelScenes, as it draws its own neighbours: from the camera's place in that cell's
// coordinates, with the collision section the camera is in or the edge nearest it (its lists say which objects to
// consider) and the cell's offset. A cell in the 3x3 keeps its own copy only while the game has none (a neighbour the
// centre hides); otherwise the game draws it and ours is freed. Freeing a map frees its props' models through the
// game's free queue first (they may be in this frame's display list).
namespace {
    bool heap_pointer(gpr p);  // defined further down
    uint32_t f32_bits(float f);
    uint32_t call_game_stack(uint8_t* rdram, recomp_context* ctx, void (*fn)(uint8_t*, recomp_context*), uint32_t a0,
                             uint32_t a1, uint32_t a2, uint32_t a3, std::initializer_list<uint32_t> stack);

    // voxelObject: 0x6C bytes (RenderVoxelScenes indexes them x 108), its header 0x28 (Bitfeild +0x14, type +0x16),
    // then a scene's three models (renderProx, borgIndex, scene / Borg7 pointer: 12 bytes each), BorgCount, sceneflags.
    constexpr int kVoxelSize = 0x6C, kVoxelBits = 0x14, kVoxelType = 0x16, kSceneModels = 0x28, kSceneCount = 0x68,
                  kSceneFlags = 0x6A;
    constexpr int kB9VoxelCount = 0x28, kB9Voxels = 0x44;  // Borg9Data, at Borg9Header +8

    // The game's free queue holds 256 entries (QueueA, its count at +0x800; more is a crash), and a map's props can
    // need hundreds: maps to free wait in far_maps_pending and are freed a few a frame, keeping the queue under 200.
    std::vector<gpr> far_maps_pending;

    int far_map_models(uint8_t* rdram, gpr map, bool queue, recomp_context* ctx) {
        const gpr dat = map + 8, voxels = MEM_W(kB9Voxels, dat);
        const int count = MEM_HU(kB9VoxelCount, dat);
        int n = 0;
        for (int i = 0; heap_pointer(voxels) && i < count; i++) {
            const gpr v = voxels + kVoxelSize * i;
            if (MEM_HU(kVoxelType, v) != 0) {  // VOXEL_Scene
                continue;
            }
            const uint32_t type = (MEM_HU(kSceneFlags, v) & 2) ? 0 /* QueueType_Borg7 */ : 1 /* QueueType_Scene */;
            for (int j = 0; j < 3 && j < MEM_HU(kSceneCount, v); j++) {
                const gpr slot = v + kSceneModels + 12 * j + 8;
                if (MEM_W(0, slot) != 0) {
                    n++;
                    if (queue) {
                        call_game(rdram, ctx, AllocFreeQueueItem, (uint32_t)kQueueA, (uint32_t)slot, type, 0);
                    }
                }
            }
        }
        return n;
    }

    void free_far_map(uint8_t* rdram, recomp_context* ctx, int k) {
        if (far_maps[k] != 0) {
            far_maps_pending.push_back(far_maps[k]);
            far_maps[k] = 0;
        }
    }

    void free_pending_far_maps(uint8_t* rdram, recomp_context* ctx) {
        while (!far_maps_pending.empty()) {
            const gpr map = far_maps_pending.back();
            const int used = MEM_HU(0x800, (gpr)kQueueA);
            if (used + far_map_models(rdram, map, false, ctx) > 200) {
                if (used > 0) {
                    return;  // next frame, once the queue has emptied
                }
            }
            far_map_models(rdram, map, true, ctx);  // (a map with more than 200 models alone still goes: never seen)
            call_game(rdram, ctx, remove_borg_9, (uint32_t)map);
            far_maps_pending.pop_back();
        }
    }

    gpr load_far_map(uint8_t* rdram, recomp_context* ctx, uint16_t borg9) {
        const gpr map = (gpr)(int32_t)call_game(rdram, ctx, loadBorg9, borg9);
        if (!heap_pointer(map)) {
            return 0;
        }
        const gpr dat = map + 8, voxels = MEM_W(kB9Voxels, dat);
        const int count = MEM_HU(kB9VoxelCount, dat);
        for (int i = 0; heap_pointer(voxels) && i < count; i++) {
            const gpr v = voxels + kVoxelSize * i;
            uint16_t bits = MEM_HU(kVoxelBits, v);
            // a scene, not "only without the pak", and not a pathlight: one turned off here would be noted in the
            // voxel chart against the map the party is on (RenderVoxelScenes uses the current map's ids)
            const bool active = MEM_HU(kVoxelType, v) == 0 && !(bits & 0x20) && !pathlight(rdram, v);
            bits = active ? (bits | 0x8000) : (bits & ~0x8000);
            MEM_H(kVoxelBits, v) = (int16_t)bits;
        }
        return map;
    }

    // Whether the game has its own map in this 3x3 place.
    bool game_has_map(uint8_t* rdram, int dx, int dz) {
        return MEM_W(0xC, (gpr)(kZoneDatMtx + (dx + 1) * 0x60 + (dz + 1) * 0x20)) != 0;
    }

    bool wants_props(uint8_t* rdram, int dx, int dz) {
        if (std::abs(dx) > kPropRing || std::abs(dz) > kPropRing || (dx == 0 && dz == 0)) {
            return false;
        }
        return std::abs(dx) > 1 || std::abs(dz) > 1 || !game_has_map(rdram, dx, dz);
    }

    gpr draw_far_props(uint8_t* rdram, recomp_context* ctx, gpr g, int k, int dx, int dz, gpr cam) {
        const gpr dat = far_maps[k] + 8;
        const float cx = read_f32(rdram, (gpr)(int32_t)0x800D8404), cz = read_f32(rdram, (gpr)(int32_t)0x800D8408);
        const float ox = -dx * cx, oz = -dz * cz;  // the camera's place in that cell = its place here + (ox, oz)
        const float fx = read_f32(rdram, dat + 0xC), fz = read_f32(rdram, dat + 0x10);
        const float lx = (read_f32(rdram, cam) + ox - read_f32(rdram, dat)) / std::max(fx, 1.0f);
        const float lz = (read_f32(rdram, cam + 8) + oz - read_f32(rdram, dat + 8)) / std::max(fz, 1.0f);
        const int sx = (int)std::clamp(std::floor(lx), -1000.0f, 1000.0f), sz = (int)std::clamp(std::floor(lz), -1000.0f, 1000.0f);
        return (gpr)(int32_t)call_game_stack(rdram, ctx, RenderVoxelScenes, (uint32_t)g, (uint32_t)dat, (uint32_t)cam,
                                             (uint32_t)(int32_t)sx, { (uint32_t)(int32_t)sz, f32_bits(ox), f32_bits(oz) });
    }
}

// Every prop considered. A map's props are listed per collision section (about 5 x 5 units, some 20 x 20 to a cell):
// each section lists the scene objects to consider from there (20 to 40 of a cell's 30 to 80), made for the N64's
// short view. With draw_distance above 1 trees beyond those lists were in range, and whole groups appeared the moment
// the camera crossed into the next section (the title flyover, spitzdano). Outdoors, with draw_distance above 1, every
// RenderVoxelScenes (the game's own cells' and the far cells') is handed a section listing all of the map's scene
// objects instead (aidyn.us.toml hook right after its getCollideSection): each object still checks its own distance
// and view, and is drawn once a frame (its timestamp). The lists are made each frame in RDRAM above the game's 15 MB
// (kAllPropsBase on, reset at the end of the frame).
namespace {
    constexpr uint32_t kAllPropsBase = 0x80FA0000, kAllPropsEnd = 0x81000000;
    uint32_t all_props_next = kAllPropsBase;
}

void all_props_frame_end() {
    all_props_next = kAllPropsBase;
}

extern "C" void aidyn_all_props(uint8_t* rdram, recomp_context* ctx) {
    const gpr section = ctx->r2;
    if (aidyn::settings::graphics().draw_distance <= 1.0f || !outdoors(rdram) || !heap_pointer(section)) {
        return;
    }
    const gpr dat = MEM_W(0x1DC, ctx->r29);  // RenderVoxelScenes' Borg9Data argument
    if (!heap_pointer(dat)) {
        return;
    }
    const gpr voxels = MEM_W(kB9Voxels, dat);
    const int count = MEM_HU(kB9VoxelCount, dat);
    if (!heap_pointer(voxels) || count == 0) {
        return;
    }
    const uint32_t need = 0x14 + 2 * (uint32_t)count + 4;
    if (all_props_next + need > kAllPropsEnd) {
        return;  // (never: some 20 KB a frame)
    }
    const gpr out = (gpr)(int32_t)all_props_next, list = out + 0x14;
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (MEM_HU(kVoxelType, voxels + kVoxelSize * i) == 0) {  // VOXEL_Scene
            MEM_H(2 * n++, list) = (int16_t)i;
        }
    }
    for (int k = 0; k < 0x14; k += 4) {
        MEM_W(k, out) = MEM_W(k, section);
    }
    MEM_W(8, out) = (int32_t)list;     // voxelIndecies
    MEM_H(0x10, out) = (int16_t)n;     // voxelSceneCount
    all_props_next += (need + 7) & ~7u;
    ctx->r2 = out;
}

extern "C" uint32_t aidyn_game_memory(uint32_t reported) {
    return std::max(reported, kGameMemory);
}

extern "C" void aidyn_far_cells_free_all(uint8_t* rdram, recomp_context* ctx) {
    for (int k = 0; k < kSide * kSide; k++) {
        free_far_cell(rdram, ctx, k);
    }
    far_center_x = far_center_y = -1000;
    far_radius_now = 1;
}

#define F3DEX_GBI_2
#include "rt64_extended_gbi.h"

// Crossing a map cell. The field's coordinates are relative to the centre cell, so when the party walks into the next
// cell the game moves everything (camera, cells, characters) by 100 units in one frame. RT64 blends each transform
// between game frames to show 100 Hz from the game's 60, and blending across that jump draws one in-between frame
// slightly out of place: a one-frame flicker each time a boundary is crossed (spitzdano). So on the frame the centre cell
// changes, the display list tells RT64 not to interpolate into it (gEXSkipInterpolation, tools/patches/
// rt64-save-pictures.patch): that frame is shown as it is. AIDYN_RECENTRE_LOG=1 prints each one.
namespace {
    gpr put_cmds(uint8_t* rdram, gpr g, const GfxCommand* cmds, int n);  // "Widescreen clouds", below

    gpr skip_interpolation_on_recentre(uint8_t* rdram, gpr g, int sx, int sy) {
        static int last_x = INT32_MIN, last_y = INT32_MIN;
        const bool moved = (last_x != INT32_MIN) && (sx != last_x || sy != last_y);
        last_x = sx;
        last_y = sy;
        if (!moved) {
            return g;
        }
        static const bool log = std::getenv("AIDYN_RECENTRE_LOG") != nullptr;
        if (log) {
            fprintf(stderr, "recentre: cell %d,%d, no interpolation into this frame\n", sx, sy);
        }
        GfxCommand c[2];
        gEXEnable(&c[0]);
        gEXSkipInterpolation(&c[1]);
        return put_cmds(rdram, g, c, 2);
    }
}

extern "C" void aidyn_far_cells(uint8_t* rdram, recomp_context* ctx) {
    free_pending_far_maps(rdram, ctx);
    const int radius = outdoors(rdram) ? wanted_radius() : 1;
    const int sx = MEM_H(0, (gpr)(int32_t)0x800D83FA), sy = MEM_H(0, (gpr)(int32_t)0x800D83FC);  // mapShort1/2
    // Free cells no longer within the radius (and the centre cell: the game always has its own).
    for (int k = 0; k < kSide * kSide; k++) {
        if (!far_cells[k].used) {
            continue;
        }
        const int dx = far_cells[k].gx - sx, dz = far_cells[k].gy - sy;
        if (std::abs(dx) > radius || std::abs(dz) > radius || (dx == 0 && dz == 0) || radius <= 1) {
            free_far_cell(rdram, ctx, k);
        }
    }
    const bool moved = sx != far_center_x || sy != far_center_y;
    far_center_x = sx;
    far_center_y = sy;
    if (radius <= 1) {
        far_radius_now = 1;
        return;
    }
    // Place the loaded ones again after the centre moved, and find the missing ones, nearest first.
    struct Want { int gx, gy, dx, dz; };
    Want missing[kSide * kSide];
    int n_missing = 0;
    bool complete = true;
    for (int dz = -radius; dz <= radius; dz++) {
        for (int dx = -radius; dx <= radius; dx++) {
            if (dx == 0 && dz == 0) {
                continue;
            }
            const int gx = sx + dx, gy = sy + dz;
            const uint16_t borg5 = map_index(rdram, gx, gy, 0);
            if (borg5 == 0) {
                continue;
            }
            int found = -1;
            for (int k = 0; k < kSide * kSide; k++) {
                if (far_cells[k].used && far_cells[k].gx == gx && far_cells[k].gy == gy) {
                    found = k;
                    break;
                }
            }
            if (found >= 0) {
                if (moved) {
                    place_far_cell(rdram, found, dx, dz);
                }
            } else {
                missing[n_missing++] = { gx, gy, dx, dz };
                complete = false;
            }
        }
    }
    far_radius_now = complete ? radius : std::max(1, radius - 1);
    std::sort(missing, missing + n_missing, [](const Want& a, const Want& b) {
        return std::max(std::abs(a.dx), std::abs(a.dz)) * 100 + std::abs(a.dx) + std::abs(a.dz) <
               std::max(std::abs(b.dx), std::abs(b.dz)) * 100 + std::abs(b.dx) + std::abs(b.dz);
    });
    // Two a frame; more when many are missing (an area just loaded, its first frames fading in).
    const int max_loads = n_missing > 12 ? 6 : 2;
    for (int i = 0, loads = 0; i < n_missing && loads < max_loads; i++) {
        if (call_game(rdram, ctx, get_memFree_2) < 0x80000) {
            break;  // keep room for the game's own loads
        }
        int k = 0;
        while (k < kSide * kSide && far_cells[k].used) {
            k++;
        }
        if (k == kSide * kSide || MEM_W(0, far_slot(k)) != 0) {
            break;  // (a slot still waiting in the free queue)
        }
        const uint16_t borg5 = map_index(rdram, missing[i].gx, missing[i].gy, 0);
        const uint32_t scene = call_game(rdram, ctx, BorgAnimLoadScene, borg5);
        if (scene == 0) {
            break;
        }
        MEM_W(0, far_slot(k)) = (int32_t)scene;
        far_cells[k] = { missing[i].gx, missing[i].gy, borg5, true };
        place_far_cell(rdram, k, missing[i].dx, missing[i].dz);
        loads++;
    }
    // Far props: the near cells' maps, one a frame (and ours freed where the game has its own).
    bool map_loaded = false;
    for (int k = 0; k < kSide * kSide; k++) {
        if (!far_cells[k].used) {
            continue;
        }
        const int dx = far_cells[k].gx - sx, dz = far_cells[k].gy - sy;
        const bool want = wants_props(rdram, dx, dz);
        if (!want && far_maps[k] != 0) {
            free_far_map(rdram, ctx, k);
        }
        else if (want && far_maps[k] == 0 && !map_loaded && call_game(rdram, ctx, get_memFree_2) >= 0x100000) {
            const uint16_t borg9 = map_index(rdram, far_cells[k].gx, far_cells[k].gy, 1);
            if (borg9 != 0) {
                far_maps[k] = load_far_map(rdram, ctx, borg9);
                map_loaded = true;
            }
        }
    }
    // Draw the ones in view, after the game's own cells (display list pointer at sp+0x64 in RenderZones).
    const gpr sp = ctx->r29;
    uint32_t g = (uint32_t)MEM_W(0x64, sp);
    g = (uint32_t)skip_interpolation_on_recentre(rdram, (gpr)(int32_t)g, sx, sy);
    for (int k = 0; k < kSide * kSide; k++) {
        if (!far_cells[k].used || MEM_W(0, far_slot(k)) == 0) {
            continue;
        }
        const int dx = far_cells[k].gx - sx, dz = far_cells[k].gy - sy;
        if (std::abs(dx) <= 1 && std::abs(dz) <= 1 && MEM_W(4, (gpr)(kZoneDatMtx + (dx + 1) * 0x60 + (dz + 1) * 0x20)) != 0) {
            continue;  // in the 3x3 and the game has it: drawn by the game
        }
        if (!far_cell_visible(rdram, dx, dz, far_clip_now)) {
            continue;
        }
        const uint32_t scene = (uint32_t)MEM_W(0, far_slot(k));
        call_game(rdram, ctx, SetSceneColors, scene, 0xFF, 1, 0);
        g = call_game(rdram, ctx, BorgAnimDrawScene, g, scene);
    }
    // Their props (each object checks its own distance and view, as the game's do), from RenderZones' camera place
    // (its pos argument, at sp+0xB4).
    const gpr cam = MEM_W(0xB4, sp);
    for (int k = 0; heap_pointer(cam) && k < kSide * kSide; k++) {
        if (!far_cells[k].used || far_maps[k] == 0) {
            continue;
        }
        const int dx = far_cells[k].gx - sx, dz = far_cells[k].gy - sy;
        if (wants_props(rdram, dx, dz)) {  // (each object checks its own distance and view)
            g = (uint32_t)draw_far_props(rdram, ctx, (gpr)(int32_t)g, k, dx, dz, cam);
        }
    }
    MEM_W(0x64, sp) = (int32_t)g;
}

// Widescreen clouds. Clouds::Draw positions each cloud (a 2D image) from the 3D camera, so in 16:9 some belong outside
// the 4:3 picture, but the game's scissor (0..320) and gSPScisTextureRectangle's clamp at x = 0 cut them off at the
// 4:3 edges. Three aidyn.us.toml hooks: on entry to the outdoor branch, aidyn_clouds_begin writes RT64 extended-GBI
// commands into the display list (scissor to the full window; every rectangle moved left by kCloudShift);
// before each cloud's Borg8_DrawSimple, aidyn_cloud_x moves the cloud right by kCloudShift (so its left edge is never
// below 0 and nothing gets clamped); on exit, aidyn_clouds_end restores the scissor and the rectangle offset.
// (F3DEX_GBI_2 and rt64_extended_gbi.h are included above, at "Crossing a map cell".)
namespace {
    // Texels. At 21:9 a cloud (up to 173 wide) can start ~293 left of the 4:3 edge; rectangle x stays under 1024 (12-bit
    // 10.2 coordinates), which leaves room up to 639 on the right (4:3 ends at 320).
    constexpr int kCloudShift = 384;
    bool clouds_open = false;

    gpr put_cmds(uint8_t* rdram, gpr g, const GfxCommand* cmds, int n) {
        for (int i = 0; i < n; i++) {
            MEM_W(0, g) = (int32_t)cmds[i].values.word0;
            MEM_W(4, g) = (int32_t)cmds[i].values.word1;
            g += 8;
        }
        return g;
    }
}

extern "C" gpr aidyn_clouds_begin(uint8_t* rdram, gpr g) {
    if (aidyn::settings::graphics().aspect == aidyn::settings::Aspect::Original) {
        return g;
    }
    GfxCommand c[5];
    gEXEnable(&c[0]);
    gEXSetScissor(&c[1], 0 /* G_SC_NON_INTERLACE */, G_EX_ORIGIN_LEFT, G_EX_ORIGIN_RIGHT, 0, 0, 0, 240);
    gEXSetRectAlign(&c[3], G_EX_ORIGIN_NONE, G_EX_ORIGIN_NONE, -kCloudShift * 4, 0, -kCloudShift * 4, 0);
    clouds_open = true;
    return put_cmds(rdram, g, c, 5);
}

extern "C" void aidyn_cloud_x(recomp_context* ctx) {
    if (!clouds_open) {
        return;
    }
    uint32_t bits = (uint32_t)ctx->r6;  // Borg8_DrawSimple's x (a float, passed in a2)
    float x;
    std::memcpy(&x, &bits, sizeof(x));
    x += kCloudShift;
    std::memcpy(&bits, &x, sizeof(x));
    ctx->r6 = (gpr)(int32_t)bits;
}

extern "C" gpr aidyn_clouds_end(uint8_t* rdram, gpr g) {
    if (!clouds_open) {
        return g;
    }
    clouds_open = false;
    const uint32_t h = MEM_HU(kHres1, (gpr)gGfxManager);
    const uint32_t v = MEM_HU(kVres1, (gpr)gGfxManager);
    GfxCommand c[3];
    gEXSetRectAlign(&c[0], G_EX_ORIGIN_NONE, G_EX_ORIGIN_NONE, 0, 0, 0, 0);
    c[2].values.word0 = 0xED000000;                                   // gDPSetScissor(G_SC_NON_INTERLACE, 0, 0, h, v)
    c[2].values.word1 = ((h * 4) & 0xFFF) << 12 | ((v * 4) & 0xFFF);
    return put_cmds(rdram, g, c, 3);
}

// Font::GetButtonColor(u8 button, u8* r, u8* g, u8* b) (func_800AA2B0, ignored in aidyn.us.toml): the tint of the
// controller-button icons in text (A blue, B green, C yellow, Start red, the rest grey; table D_800E4B2C, 3 bytes
// each). With the HD UI pack the icons are drawn as full-colour Xbox buttons (tools/hdui/buttons.py), so the tint is
// white; without it, the game's colours.
#include <algorithm>

extern "C" void func_800AA2B0(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t button = (uint32_t)ctx->r4 & 0xFF;
    const auto& packs = aidyn::settings::graphics().texture_packs;
    const bool xbox = std::find(packs.begin(), packs.end(), "hd-ui") != packs.end();
    for (int i = 0; i < 3; i++) {
        const gpr out = i == 0 ? ctx->r5 : (i == 1 ? ctx->r6 : ctx->r7);
        MEM_B(0, out) = xbox ? 0xFF : MEM_BU(button * 3 + i, (gpr)(int32_t)0x800E4B2C);
    }
}

// Frame interpolation. Above 60 frames a second (settings.json fps_limit) RT64 draws in-between frames by pairing each
// matrix of one game frame with one of the next and interpolating. Left to itself it pairs them by guesswork, and an
// occasional wrong pair stretched a polygon across the screen for a frame. Every model node the game draws goes through
// BorgAnimDrawSceneRaw, which loads the node's world matrix with gSPMatrix; aidyn.us.toml hooks it so each node's
// matrix is tagged with an RT64 matrix group whose ID is the scene and node (stable while the model is loaded), matched
// exactly between frames. On entry the extended GBI is switched on (RT64 switches it off after every frame); before
// each node's matrix the group (2 commands, the display list has room: it peaks around 6400 of its 25600); on return,
// RT64's automatic group again for whatever is drawn after.
namespace {
    bool interpolating() {
        const int limit = aidyn::settings::graphics().fps_limit;
        return limit == 0 || limit > 60;
    }
}

bool scene_intact(uint8_t* rdram, gpr scene);  // "Heap trace", below
void skinned_draw(uint8_t* rdram, gpr scene);   // "Skinned models", below

// Returns false to skip the model (the hook returns the display list unchanged): one whose memory was overwritten
// (its Borg5 pointer no longer one), which the function would read through and crash on (see "Heap trace").
extern "C" int aidyn_scene_draw_begin(uint8_t* rdram, recomp_context* ctx) {
    if (!scene_intact(rdram, ctx->r5)) {
        return 0;
    }
    skinned_draw(rdram, ctx->r5);
    if (!interpolating()) {
        return 1;
    }
    GfxCommand c[1];
    gEXEnable(&c[0]);
    ctx->r4 = put_cmds(rdram, ctx->r4, c, 1);  // a0 = the display list pointer, before the function copies it
    return 1;
}

extern "C" void aidyn_scene_node_matrix(uint8_t* rdram, recomp_context* ctx) {
    if (!interpolating()) {
        return;
    }
    const uint32_t scene = (uint32_t)MEM_W(0, (gpr)(int32_t)0x800E6A40);  // the scene being drawn
    const uint32_t node = (uint32_t)MEM_W(8, (gpr)(int32_t)0x800E6A40);   // its current node
    uint32_t id = (scene * 0x9E3779B1u) ^ node;
    if (id == G_EX_ID_IGNORE || id == G_EX_ID_AUTO) {
        id = 1;
    }
    GfxCommand c[2];
    gEXMatrixGroupDecomposed(&c[0], id, G_EX_NOPUSH, 0, G_EX_COMPONENT_INTERPOLATE, G_EX_COMPONENT_INTERPOLATE,
                             G_EX_COMPONENT_INTERPOLATE, G_EX_COMPONENT_SKIP, G_EX_COMPONENT_SKIP, G_EX_COMPONENT_SKIP,
                             G_EX_COMPONENT_AUTO, G_EX_ORDER_LINEAR, G_EX_EDIT_NONE, G_EX_COMPONENT_SKIP,
                             G_EX_COMPONENT_AUTO);
    // s4 = where the gSPMatrix goes, s7 = s4 + 8 (the pointer after it): both move past the group.
    ctx->r20 = put_cmds(rdram, ctx->r20, c, 2);
    ctx->r23 += 16;
}

extern "C" void aidyn_scene_draw_end(uint8_t* rdram, recomp_context* ctx) {
    if (!interpolating()) {
        return;
    }
    // RT64's default group (rt64_transform_group.h): automatic ID, decomposed, components automatic.
    GfxCommand c[2];
    gEXMatrixGroup(&c[0], G_EX_ID_AUTO, G_EX_INTERPOLATE_DECOMPOSE, G_EX_NOPUSH, 0, G_EX_COMPONENT_AUTO,
                   G_EX_COMPONENT_AUTO, G_EX_COMPONENT_AUTO, G_EX_COMPONENT_AUTO, G_EX_COMPONENT_AUTO,
                   G_EX_COMPONENT_SKIP, G_EX_COMPONENT_AUTO, G_EX_ORDER_AUTO, G_EX_EDIT_NONE, G_EX_ASPECT_AUTO,
                   G_EX_COMPONENT_SKIP, G_EX_COMPONENT_AUTO);
    ctx->r2 = put_cmds(rdram, ctx->r2, c, 2);  // v0 = the display list pointer returned
}

// Animation loops. func_80096570 advances a model's animation one tick (1/60 s): Actor animations call it once per
// tick. When an animation ends it picks the next one (a walk cycle picks itself again: takeBranch 0x800962B4, set up by
// 0x80096A38) and skips Scene::Tick for that tick, so the last pose is shown twice; and the root motion that moves the
// character (+0x2C..+0x34, root position now minus last tick's +0x20) is zeroed that tick and, through the counter
// +0x12, the next two. On the N64, at 15-20 frames a second, that vanished inside one frame; at 60 a walking character
// stopped dead for 50 ms every stride. With settings.json's smooth_animation_loops (default), aidyn.us.toml hooks:
// after the new animation is set up, Scene::Tick runs in the same tick (aidyn_anim_loop_tick); then the motion keeps
// last tick's value instead of being zeroed, with no countdown (aidyn_anim_loop_motion, which skips to the end where
// the new root position is stored).
// AIDYN_ANIM_LOG=1 prints each animation tick's switch flag and z motion, for measuring.
extern "C" void Scene__Tick(uint8_t* rdram, recomp_context* ctx);  // the recompiled Scene::Tick (0x80097098)

// Ticking the new animation at once skips its first frame (aniTime 1) for everything that reads the frame number.
// ProcessPlayers notes which animation an actor is playing for its sounds only on frame 1 (pDat->unk16 = ani_type), and
// player_audiokey plays footsteps, swings, hits and spell sounds on given frames of that animation, so without frame 1
// every sound keyed to an animation was silent. early_switch remembers the models ticked early (Borg7 -> aniTime after
// the tick); aidyn_anim_first_frame (ProcessPlayers' aniTime == 1 check) and aidyn_anim_first_frame_sound (its
// player_audiokey call) give the actor its frame 1 back: the animation is noted, and frame 1's sounds play just before
// frame 2's, in the same tick.
namespace {
    std::unordered_map<uint32_t, uint16_t> early_switch;
    uint32_t first_frame_actor = 0;
}

extern "C" void aidyn_anim_loop_tick(uint8_t* rdram, recomp_context* ctx) {
    if (!aidyn::settings::graphics().smooth_animation_loops) {
        return;
    }
    const gpr borg7 = ctx->r17;
    ctx->r4 = MEM_W(8, borg7);  // the model's scene
    Scene__Tick(rdram, ctx);
    early_switch[(uint32_t)borg7] = MEM_HU(0x1F8, MEM_W(8, borg7));  // SceneData.aniTime
}

// ProcessPlayers before 0x800132A4 (bne a0, v0): s1 = the actor, a0 = its aniTime, v0 = 1. Returns the aniTime to test.
extern "C" gpr aidyn_anim_first_frame(uint8_t* rdram, gpr actor, gpr ani_time) {
    const uint32_t borg7 = (uint32_t)MEM_W(4, actor);
    auto it = early_switch.find(borg7);
    if (it == early_switch.end()) {
        return ani_time;
    }
    const bool now = it->second == (uint16_t)ani_time;
    early_switch.erase(it);
    if (!now) {
        return ani_time;
    }
    first_frame_actor = (uint32_t)actor;
    return 1;
}

extern "C" void player_audiokey(uint8_t* rdram, recomp_context* ctx);  // the recompiled player_audiokey (0x80053560)

// ProcessPlayers before 0x8001341C (jal player_audiokey; its delay slot sets a0 = s1): a1 animation, a2 frame, a3 length.
extern "C" void aidyn_anim_first_frame_sound(uint8_t* rdram, recomp_context* ctx) {
    if (first_frame_actor == 0) {
        return;
    }
    const bool mine = first_frame_actor == (uint32_t)ctx->r17;
    first_frame_actor = 0;
    if (!mine || (uint32_t)(ctx->r6 & 0xFFFF) <= 1) {
        return;
    }
    recomp_context saved = *ctx;
    ctx->r4 = ctx->r17;
    ctx->r6 = 1;
    player_audiokey(rdram, ctx);
    *ctx = saved;
}

extern "C" int aidyn_anim_loop_motion(uint8_t* rdram, gpr anim, int branched) {
    if (!aidyn::settings::graphics().smooth_animation_loops || !branched) {
        return 0;
    }
    MEM_H(0x12, anim) = 0;  // no countdown; aidyn_anim_loop_speed puts last tick's motion back
    return 1;
}

// The two fixes move a walking character on 2 more ticks a cycle and make the cycle a tick shorter (18 ticks for the
// walk, not 19), about 18% faster. To keep the original speed, each animation instance measures its last cycle (a cycle
// ends when it switches animation): D = the motion the fixes give over its n ticks, x = what they added (the switch tick
// and the one after, which the original zeroed), and scales every tick's motion by the original speed over the new one:
// ((D - x) / (n + 1)) / (D / n). Runs at the end of every tick (aidyn.us.toml hook at 0x8009676C).
namespace {
    struct LoopState {
        float raw[3] = { 0.0f, 0.0f, 0.0f };  // last tick's motion before scaling
        float scale = 1.0f;
        float distance = 0.0f, added = 0.0f;
        int ticks = 0;
    };
    std::unordered_map<uint32_t, LoopState> loop_states;
}

extern "C" void aidyn_anim_loop_speed(uint8_t* rdram, gpr anim, int branched) {
    static const bool log = std::getenv("AIDYN_ANIM_LOG") != nullptr;
    if (aidyn::settings::graphics().smooth_animation_loops) {
        LoopState& st = loop_states[(uint32_t)anim];
        float raw[3];
        for (int i = 0; i < 3; i++) {
            raw[i] = branched ? st.raw[i] : read_f32(rdram, anim + 0x2C + i * 4);
        }
        if (branched) {
            if (st.ticks > 2 && st.distance > 0.05f) {
                const float n = (float)st.ticks;
                st.scale = std::clamp((st.distance - st.added) / (n + 1.0f) * n / st.distance, 0.7f, 1.0f);
            }
            st.distance = st.added = 0.0f;
            st.ticks = 0;
        }
        const float step = std::sqrt(raw[0] * raw[0] + raw[2] * raw[2]);
        st.distance += step;
        if (st.ticks < 2) {
            st.added += step;
        }
        st.ticks++;
        for (int i = 0; i < 3; i++) {
            st.raw[i] = raw[i];
            write_f32(rdram, anim + 0x2C + i * 4, raw[i] * st.scale);
        }
    }
    if (log) {
        fprintf(stdout, "anim %08X branch %d countdown %d motion z %.4f\n", (uint32_t)anim, branched,
                (int)MEM_H(0x12, anim), read_f32(rdram, anim + 0x34));
    }
}

// Startup logos. load_splashscreen_data (TitleSplash::Load) starts the boot sequence at state 5 (gGlobals.
// titleSplashVars.state, 0x800D80A8): Expansion Pak notice, copyright, Nintendo logo, THQ, H2O, then 0 = done, on to
// the title screen. With settings.json game.skip_intro (default) an aidyn.us.toml hook at its return sets 0.
//
// The intro music starts with the logos (load_intro_music) and plays on into the title screen, so with the logos
// skipped the title screen opened on the part written for them. It is moved on to where it was when the title screen
// used to appear (aidyn_dcm_tick).
namespace {
    std::atomic_bool intro_seek{ false };
}

extern "C" void aidyn_splash_loaded(uint8_t* rdram) {
    if (aidyn::settings::game().skip_intro) {
        MEM_B(0, (gpr)(int32_t)0x800D80A8) = 0;
        intro_seek = true;
    }
}

// The game's music player (decomp dcm.cpp, DCM::VoiceHandler 0x80090C94, run by the audio thread once per tick) plays
// up to 32 tracks (gDCMManager 0x800E41F0: DCM_struct* at +0x14, 0x20 each: channel states +0x00, Borg12Sub* +0x04,
// end tick +0x08, ticks played +0x0C, read offset +0x10, id +0x14, active +0x18 (2: playing), tempo divider +0x19 and
// its count +0x1A, loops +0x1D). A track is one command stream for all its channels (Borg12Sub: channel count low byte
// at +0x03, length +0x08, loop offset +0x0C, data +0x14); each channel (0x10 bytes: voice id +0x00, unk4 +0x04, pitch
// +0x08, voice +0x0A, instrument +0x0B, volume +0x0C, pan +0x0D, wait +0x0E) reads its next command when its wait is
// 0. DcmTrack is a copy of one track's state, and tick() is one handler call on it with the sound left out: reading
// the stream ahead moves the music on without playing it.
namespace {
    constexpr uint32_t kDcmManager = 0x800E41F0;
    constexpr uint32_t kIntroIndex = 0x800D80A0, kIntroId = 0x800D80A4, kSplashState = 0x800D80A8;
    // Ticks of the intro music played before the title screen appears when the logos run: measured with
    // AIDYN_INTRO_LOG=1 and game.skip_intro false.
    constexpr uint32_t kIntroTitleTick = 12947;

    struct DcmTrack {
        struct Channel {
            uint32_t unk4 = 0;
            uint16_t pitch = 0;
            uint8_t instrument = 0, volume = 0, pan = 0, wait = 0;
        };
        uint32_t played = 0, offset = 0;
        uint8_t divider = 0, count = 0;
        Channel ch[32];
        bool ended = false;

        static gpr address(uint8_t* rdram, uint32_t index) {
            return (gpr)(int32_t)((uint32_t)MEM_W(0x14, (gpr)(int32_t)kDcmManager) + index * 0x20);
        }
        void load(uint8_t* rdram, gpr t) {
            played = (uint32_t)MEM_W(0xC, t);
            offset = (uint32_t)MEM_W(0x10, t);
            divider = MEM_BU(0x19, t);
            count = MEM_BU(0x1A, t);
            const gpr c = MEM_W(0, t);
            for (uint32_t i = 0; i < 32; i++) {
                Channel& k = ch[i];
                k.unk4 = (uint32_t)MEM_W(4 + i * 0x10, c);
                k.pitch = (uint16_t)MEM_HU(8 + i * 0x10, c);
                k.instrument = MEM_BU(0xB + i * 0x10, c);
                k.volume = MEM_BU(0xC + i * 0x10, c);
                k.pan = MEM_BU(0xD + i * 0x10, c);
                k.wait = MEM_BU(0xE + i * 0x10, c);
            }
        }
        void store(uint8_t* rdram, gpr t) const {
            MEM_W(0xC, t) = (int32_t)played;
            MEM_W(0x10, t) = (int32_t)offset;
            MEM_B(0x19, t) = divider;
            MEM_B(0x1A, t) = count;
            const gpr c = MEM_W(0, t);
            for (uint32_t i = 0; i < 32; i++) {
                const Channel& k = ch[i];
                MEM_W(4 + i * 0x10, c) = (int32_t)k.unk4;
                MEM_H(8 + i * 0x10, c) = (int16_t)k.pitch;
                MEM_B(0xB + i * 0x10, c) = k.instrument;
                MEM_B(0xC + i * 0x10, c) = k.volume;
                MEM_B(0xD + i * 0x10, c) = k.pan;
                MEM_B(0xE + i * 0x10, c) = k.wait;
            }
        }
        bool same(const DcmTrack& o, uint32_t channels) const {
            if (played != o.played || offset != o.offset || divider != o.divider || count != o.count) {
                return false;
            }
            for (uint32_t i = 0; i < channels; i++) {
                const Channel &a = ch[i], &b = o.ch[i];
                if (a.unk4 != b.unk4 || a.pitch != b.pitch || a.instrument != b.instrument || a.volume != b.volume
                    || a.pan != b.pan || a.wait != b.wait) {
                    return false;
                }
            }
            return true;
        }
        void tick(uint8_t* rdram, gpr sub, uint8_t loops) {
            const uint32_t channels = MEM_BU(3, sub) & 31, length = (uint32_t)MEM_W(8, sub);
            const gpr data = MEM_W(0x14, sub);
            auto byte = [&]() { return (uint8_t)MEM_BU(offset++, data); };
            if (count < divider) {
                count++;
            }
            else {
                for (uint32_t i = 0; i < channels; i++) {
                    Channel& k = ch[i];
                    if (k.wait != 0) {
                        k.wait--;
                        continue;
                    }
                    const uint8_t cmd = byte();
                    if (cmd & 0x80) {
                        k.wait = (cmd & 0x7F) + 1;
                        continue;
                    }
                    if (cmd & 0x40) {
                        const uint16_t lo = byte(), hi = byte(), raw = lo | (hi << 8), shift = raw >> 14;
                        static constexpr uint16_t base[4] = { 0, 0x4000, 0xC000, 0xC000 };
                        k.pitch = (uint16_t)(base[shift] + ((raw & 0x3FFF) << shift));
                    }
                    if (cmd & 0x20) {
                        k.volume = (uint8_t)std::sqrt((float)byte());
                    }
                    if (cmd & 0x10) {
                        k.pan = byte();
                    }
                    if (cmd & 0x08) {
                        k.instrument = byte();
                    }
                    k.unk4 = (cmd & 0x04) ? (uint32_t)byte() << 8 : 0;
                    if (cmd & 0x01) {
                        const uint8_t sub_cmd = byte();
                        if (sub_cmd & 0x40) {
                            uint8_t t = byte();
                            if (t != 0) {
                                t = (uint8_t)(125000u / ((uint32_t)t * 50u)) - 1;
                            }
                            divider = t;
                        }
                        if (sub_cmd & 0x20) {
                            offset++;
                        }
                    }
                }
                if (offset >= length) {
                    if (loops == 0) {
                        ended = true;
                    }
                    offset = (uint32_t)MEM_W(0xC, sub);
                    for (Channel& k : ch) {
                        k.wait = 0;
                    }
                }
                count = 0;
            }
            played++;
        }
    };
    DcmTrack intro_start;  // AIDYN_INTRO_LOG: the intro music's state on its first tick
    bool intro_start_seen = false, intro_logged = false;
}

extern "C" void func_8008FAB0(uint8_t* rdram, recomp_context* ctx);  // the recompiled DCM::StopVoice(voice, id)

extern "C" void aidyn_music_tick(uint8_t* rdram, recomp_context* ctx);  // src/game/music_log.cpp

// DCM::VoiceHandler's entry (audio thread).
extern "C" void aidyn_dcm_tick(uint8_t* rdram, recomp_context* ctx) {
    aidyn_music_tick(rdram, ctx);
    static const bool log = std::getenv("AIDYN_INTRO_LOG") != nullptr;
    if (!log && !intro_seek) {
        return;
    }
    const uint32_t index = (uint32_t)MEM_W(0, (gpr)(int32_t)kIntroIndex), id = (uint32_t)MEM_W(0, (gpr)(int32_t)kIntroId);
    if (index >= 32) {
        return;
    }
    const gpr t = DcmTrack::address(rdram, index);
    if (MEM_BU(0x18, t) != 2 || (uint32_t)MEM_W(0x14, t) != id) {
        return;  // not playing (yet)
    }
    const gpr sub = MEM_W(4, t);
    if (log) {
        if (!intro_start_seen && MEM_W(0xC, t) == 0) {
            intro_start.load(rdram, t);
            intro_start_seen = true;
        }
        if (intro_start_seen && !intro_logged && MEM_BU(0, (gpr)(int32_t)kSplashState) == 0) {
            intro_logged = true;
            DcmTrack now, sim = intro_start;
            now.load(rdram, t);
            while (sim.played < now.played) {
                sim.tick(rdram, sub, MEM_BU(0x1D, t));
            }
            fprintf(stderr, "intro music: title screen at tick %u (offset %u); reading ahead %s\n", now.played,
                    now.offset, sim.same(now, MEM_BU(3, sub) & 31) ? "matches" : "DIFFERS");
        }
    }
    if (intro_seek.exchange(false)) {
        DcmTrack track;
        track.load(rdram, t);
        while (track.played < kIntroTitleTick && !track.ended) {
            track.tick(rdram, sub, MEM_BU(0x1D, t));
        }
        track.store(rdram, t);
        const recomp_context saved = *ctx;
        const gpr channels = MEM_W(0, t);
        for (uint32_t i = 0; i < (MEM_BU(3, sub) & 31u); i++) {  // notes started before the jump
            ctx->r4 = MEM_BU(0xA + i * 0x10, channels);
            ctx->r5 = MEM_W(i * 0x10, channels);
            func_8008FAB0(rdram, ctx);
        }
        *ctx = saved;
    }
}

// Title screen. The project is Aidyn ReChronicled: "Rechronicled" goes on the title card under THE FIRST MAGE, and
// "Enhanced by SPITZDANO" at the bottom right. Both are drawn right after the card (aidyn_image_draw_done), with the
// card's colour and fade still set. The pictures (src/game/branding_images.h, generated by tools/branding/
// make_branding.py, which also makes the "rechronicled" texture pack with their full-resolution versions) are copied
// once to RDRAM above the 8 MB the game uses, and each is loaded with one RGBA16 LoadTile and drawn 1:1.
#include "branding_images.h"

namespace {
    constexpr uint32_t kBrandingBase = 0x80F00000;  // RDRAM the game never touches (it is told it has 15 MB, "Far map cells")
    constexpr uint32_t kBrandingEnd = 0x80F80000;   // where the small fixed slots start (far cells, quiet sample, page entry)
    gpr branding_address[std::size(aidyn::branding::kImages)];

    void copy_branding(uint8_t* rdram) {
        static bool done = false;
        if (done) {
            return;
        }
        done = true;
        uint32_t address = kBrandingBase;
        for (size_t i = 0; i < std::size(aidyn::branding::kImages); i++) {
            const auto& img = aidyn::branding::kImages[i];
            if (address + (uint32_t)img.w * img.h * 2 > kBrandingEnd) {
                fprintf(stderr, "The branding pictures don't fit below the fixed slots (patches.cpp kBrandingEnd)\n");
                std::abort();
            }
            branding_address[i] = (gpr)(int32_t)address;
            for (uint32_t k = 0; k < (uint32_t)img.w * img.h; k++) {
                MEM_H(k * 2, (gpr)(int32_t)address) = img.rgba16[k];
            }
            address += ((uint32_t)img.w * img.h * 2 + 7) & ~7u;
        }
    }

    // The image's texel (0, 0) at pixel (x, y), sx and sy pixels a texel.
    // A picture of w x h texels already in RDRAM at `address`, drawn at (x, y) pixels, sx and sy pixels a texel.
    gpr draw_rgba16_at(uint8_t* rdram, gpr g, uint32_t address, uint32_t w, uint32_t h, float x, float y, float sx, float sy) {
        // A rectangle's corners are 12 bits (10.2): 0 to 1023 pixels. A picture off the screen (the pause pages slide in and out, taking the port's
        // lists with them) would wrap round and be stretched over the page, with its last column smeared: it is cut to the screen instead, its
        // texture coordinates moved on by what was cut (10.5), and not drawn at all when none of it is left.
        constexpr float kMaxPx = 1023.0f;
        const float x1 = x + (float)w * sx, y1 = y + (float)h * sy;
        if (x1 <= 0.0f || y1 <= 0.0f || x >= kMaxPx || y >= kMaxPx) return g;
        const float cx0 = std::max(x, 0.0f), cy0 = std::max(y, 0.0f), cx1 = std::min(x1, kMaxPx), cy1 = std::min(y1, kMaxPx);
        const uint32_t s0 = (uint32_t)(int)std::lround((cx0 - x) / sx * 32.0f) & 0xFFFF, t0 = (uint32_t)(int)std::lround((cy0 - y) / sy * 32.0f) & 0xFFFF;
        const uint32_t line = (w * 2 + 7) / 8;
        auto cmd = [&](uint32_t w0, uint32_t w1) { MEM_W(0, g) = (int32_t)w0; MEM_W(4, g) = (int32_t)w1; g += 8; };
        const uint32_t clamp = (2u << 18) | (2u << 8);                                  // cmt, cms = G_TX_CLAMP
        cmd(0xE7000000, 0);                                                              // gDPPipeSync
        cmd(0xFD000000 | (0u << 21) | (2u << 19) | (w - 1), address); // SetTextureImage RGBA16
        cmd(0xF5000000 | (0u << 21) | (2u << 19) | (line << 9), (7u << 24) | clamp);      // SetTile G_TX_LOADTILE
        cmd(0xE6000000, 0);                                                              // gDPLoadSync
        cmd(0xF4000000, (7u << 24) | (((w - 1) << 2) << 12) | ((h - 1) << 2));          // LoadTile
        cmd(0xE7000000, 0);                                                              // gDPPipeSync
        cmd(0xF5000000 | (0u << 21) | (2u << 19) | (line << 9), (0u << 24) | clamp);      // SetTile G_TX_RENDERTILE
        cmd(0xF2000000, (0u << 24) | (((w - 1) << 2) << 12) | ((h - 1) << 2));          // SetTileSize
        const uint32_t xl = (uint32_t)(int)(cx0 * 4.0f), yl = (uint32_t)(int)(cy0 * 4.0f);
        const uint32_t xh = (uint32_t)(int)(cx1 * 4.0f), yh = (uint32_t)(int)(cy1 * 4.0f);
        const uint32_t dsdx = (uint32_t)(int)(1024.0f / sx) & 0xFFFF, dtdy = (uint32_t)(int)(1024.0f / sy) & 0xFFFF;
        cmd(0xE4000000 | ((xh & 0xFFF) << 12) | (yh & 0xFFF), (0u << 24) | ((xl & 0xFFF) << 12) | (yl & 0xFFF));
        cmd(0xE1000000, (s0 << 16) | t0);                                                // s, t: 0 unless the picture's left or top was cut
        cmd(0xF1000000, (dsdx << 16) | dtdy);
        return g;
    }

    gpr draw_rgba16(uint8_t* rdram, gpr g, size_t index, float x, float y, float sx, float sy) {
        const auto& img = aidyn::branding::kImages[index];
        g = draw_rgba16_at(rdram, g, (uint32_t)branding_address[index], img.w, img.h, x, y, sx, sy);
        const size_t n = std::strlen(img.name);
        if (n > 2 && img.name[n - 2] == '_' && img.name[n - 1] == 'k') {  // a keyboard twin: its slots get key caps
            g = draw_key_slots(rdram, g, index, x, y, sx, sy);
        }
        return g;
    }

    // Button prompts (a word and its button: Unequip A, Lists, Change, Back, the conversations' Continue...) are drawn at
    // 85% (spitzdano, 2026-10-28: a bit smaller all round), each kept centred on the row the full-size one filled.
    constexpr float kPromptScale = 0.85f;
    gpr draw_prompt(uint8_t* rdram, gpr g, size_t index, float x, float y, float sx, float sy) {
        const float drop = aidyn::branding::kImages[index].h * (1.0f - kPromptScale) / 2.0f;
        // At whole pixels: RT64 snaps a rectangle's top and left edges to them, and a picture starting between pixels
        // lost its top row (the button's rim, cut flat).
        return draw_rgba16(rdram, g, index, std::round(x), std::round(y + drop * sy), sx * kPromptScale, sy * kPromptScale);
    }
}

// The version, bottom left of the title screen: the one running (aidyn::settings::game().rom_patch) with a copper
// marker, and under it "Versions" with Y (N64 C-up; keyboard I): Y opens the list of versions (title_versions_panel,
// further down: Original first, then the mods), where the player picks one and the game restarts into it
// (src/main/main.cpp aidyn::switch_version). A version whose ROM isn't stored (each is the player's own, checked by its
// hash) is dimmed and says "not found". The pictures are make_branding.py's ver_*, tinted with the primitive colour
// and faded with the card.
#include "version.h"

namespace {
    uint32_t ink_width(int index);  // "Button prompts", below

    using aidyn::settings::RomPatch;
    constexpr int kVersionCount = 4;
    constexpr RomPatch kVersions[kVersionCount] = { RomPatch::None, RomPatch::AidynPatch, RomPatch::AidynPlus,
                                                    RomPatch::ActionEdition };
    constexpr const char* kVersionImages[kVersionCount] = { "ver_original", "ver_patch", "ver_plus", "ver_action" };

    // A picture by its name, from a table made once.
    int find_image(const std::string& name) {
        static const std::unordered_map<std::string, int> by_name = [] {
            std::unordered_map<std::string, int> m;
            for (size_t i = 0; i < std::size(aidyn::branding::kImages); i++) m[aidyn::branding::kImages[i].name] = (int)i;
            return m;
        }();
        const auto it = by_name.find(name);
        return it == by_name.end() ? -1 : it->second;
    }

    // The picture to show: a prompt's keyboard twin (its button icons left as blank slots, which draw_rgba16 fills with
    // key caps, "Keys on the prompts") while the keyboard or mouse was used last, else the picture itself.
    int title_image(const char* name) {
        if (aidyn::input::icon_style() != aidyn::input::IconStyle::Xbox) {
            const int twin = find_image(std::string(name) + "_k");
            if (twin >= 0) return twin;
        }
        return find_image(name);
    }

    // Stored ROMs don't change while the game runs: looked up once.
    bool version_here(int i) {
        static const std::array<bool, kVersionCount> here = [] {
            std::array<bool, kVersionCount> h{};
            for (int k = 0; k < kVersionCount; k++) h[k] = aidyn::version_available(kVersions[k]);
            return h;
        }();
        return here[i];
    }

    int running_version() {
        for (int i = 0; i < kVersionCount; i++) {
            if (kVersions[i] == aidyn::settings::game().rom_patch) return i;
        }
        return 0;
    }

    // Y on the card: opens the list (title_versions_panel, below).
    void title_versions_open();

    void title_version_switch() {
        static bool first = true, y_was = false;
        const bool y = aidyn::input::c_up_held();
        if (first) {
            first = false;  // still held from the press that got us here: wait for the next one
            y_was = y;
        }
        if (y && !y_was) {
            title_versions_open();
        }
        y_was = y;
    }

    // The redesigned title card names the running mod under THE FIRST MAGE (the original game gets no line): AIDYN PATCH,
    // AIDYN PLUS or ACTION EDITION, in the gold serif (art/titles/source/edition-*.png, tools/branding/make_branding.py:
    // 70x12 texel pictures whose top left is at card texel (61, 143), the same for all three). ox, oy the card's texel
    // (0, 0) on screen, sx, sy pixels a texel; card_rgba the card's colour (its alpha fades the line with it).
    gpr edition_line(uint8_t* rdram, gpr g, float ox, float oy, float sx, float sy, uint32_t card_rgba) {
        static const char* const kEditionImages[kVersionCount] = { nullptr, "edition_patch", "edition_plus", "edition_action" };
        const char* name = kEditionImages[running_version()];
        const int image = name != nullptr ? find_image(name) : -1;
        if (image < 0) return g;
        put(rdram, g, 0xFA000000, 0xFFFFFF00u | (card_rgba & 0xFF));  // gDPSetPrimColor: white, the card's fade
        return draw_rgba16(rdram, g, (size_t)image, ox + 61.0f * sx, oy + 143.0f * sy, sx, sy);
    }

    // The two lines from (10, 194), 12 texels apart; hs, vs pixels a texel; card_rgba the card's colour (its alpha
    // fades them in with it).
    gpr version_list(uint8_t* rdram, gpr g, float hs, float vs, uint32_t card_rgba) {
        const float fade = (card_rgba & 0xFF) / 255.0f;
        auto tint = [&](uint32_t rgb, float alpha) {
            put(rdram, g, 0xFA000000, rgb << 8 | (uint32_t)std::lround(255.0f * alpha * fade));  // gDPSetPrimColor
        };
        const int run = running_version();
        const int mark = title_image("ver_mark"), label = title_image(kVersionImages[run]);
        // The Y button's picture is centred under the arrow (both 10 texels wide, so they line up; the keyboard's key cap is
        // 15, and hung out to the right, into "Versions"), and both lines' text start at the same x, three texels past the
        // wider of the two (spitzdano, 2026-11-01).
        const int y_icon = title_image("ver_y");
        const float mark_w = mark >= 0 ? (float)aidyn::branding::kImages[mark].w : 10.0f;
        const float icon_w = y_icon >= 0 ? (float)aidyn::branding::kImages[y_icon].w : 10.0f;
        const float centre = 10.0f + mark_w / 2.0f;
        const float icon_x = centre - icon_w / 2.0f;
        const float text_x = centre + std::max(mark_w, icon_w) / 2.0f + 3.0f;
        tint(0xFFFFFF, 1.0f);
        if (mark >= 0) {
            g = draw_rgba16(rdram, g, mark, 10.0f * hs, 194.0f * vs, hs, vs);
        }
        if (label >= 0) {
            g = draw_rgba16(rdram, g, label, text_x * hs, 194.0f * vs, hs, vs);
        }
        tint(0xD2CDC3, 0.95f);
        const int icon = title_image("ver_y"), word = title_image("ver_versions");
        if (icon >= 0) {
            g = draw_rgba16(rdram, g, icon, icon_x * hs, 206.0f * vs, hs, vs);
        }
        if (word >= 0) {
            g = draw_rgba16(rdram, g, word, text_x * hs, 206.0f * vs, hs, vs);
        }
        put(rdram, g, 0xFA000000, card_rgba);  // the card's own again
        return g;
    }
}

// The version number, bottom right above the credit: the build's (aidyn_version.h, written by tools/version.cmake:
// "v0.4.0" for a release, "v0.4.0 dev" for a build after its tag, "v0.8.2 beta.1" for a test build, "v0.9.1 patch1" for a patch, "dev" without either) put together from
// make_branding.py's verno_* pictures (a character each, and the words "dev", "beta" and "patch"), right-aligned at x 309 (320x240), dimmed
// and faded with the card like the version list.
#include "aidyn_version.h"

namespace {
    gpr version_number(uint8_t* rdram, gpr g, float hs, float vs, uint32_t card_rgba) {
        std::vector<int> pieces;  // picture indices, -1 for a space
        const std::string text = AIDYN_VERSION_TEXT;
        for (size_t i = 0; i < text.size(); i++) {
            if (text.compare(i, 3, "dev") == 0) {
                pieces.push_back(title_image("verno_dev"));
                i += 2;
            } else if (text.compare(i, 4, "beta") == 0) {  // a test build: "0.8.2-beta.1"
                pieces.push_back(title_image("verno_beta"));
                i += 3;
            } else if (text.compare(i, 5, "patch") == 0) {  // a patch: "0.9.1-patch1"
                pieces.push_back(title_image("verno_patch"));
                i += 4;
            } else if (text[i] == ' ' || text[i] == '-') {
                pieces.push_back(-1);
            } else {
                const char name[] = { 'v', 'e', 'r', 'n', 'o', '_', text[i], '\0' };
                pieces.push_back(text[i] == '.' ? title_image("verno_dot") : title_image(name));
            }
        }
        // Each picture's ink includes its dark edge and shadow (about a texel past the letter): the next one overlaps it.
        auto advance = [](int i) { return i < 0 ? 2.5f : ink_width(i) - 1.0f; };
        float width = 0.0f;
        for (int i : pieces) {
            width += advance(i);
        }
        float x = 309.0f - width;
        put(rdram, g, 0xFA000000, 0xD2CDC300u | (uint32_t)std::lround(0.85f * (card_rgba & 0xFF)));  // gDPSetPrimColor
        for (int i : pieces) {
            if (i >= 0) {
                g = draw_rgba16(rdram, g, i, x * hs, 206.0f * vs, hs, vs);
            }
            x += advance(i);
        }
        put(rdram, g, 0xFA000000, card_rgba);  // the card's own again
        return g;
    }
}

// Back to the title card. The title screen's menu (New Game, Load Game, Options) had no way back: its B handler
// (IntroMenu_BFunc, func_800440D8) only plays the back sound there, and the version list is on the card. So B in that
// menu goes back to the card, as Start came from it: aidyn.us.toml hooks the handler after the sound (0x80044134, before
// its switch on the menu's state: s0 the IntroMenu's substruct, s2 the IntroMenu), and in that state calls the game's
// IntroMenu::InitTitleCard (func_800432B4; made for the first showing, it reuses the card and its Press Start). It
// leaves the menu's dark backing panel both as the one fading out (+0x80) and as the current one (+0x84), and frees the
// first once faded: the current one is cleared. Then the menu fades out over the card fading in (alpha1 +0x7F 255, the
// menu's alpha 255), as the game's other menu changes do. The handler then returns as from its switch.
extern "C" void func_800432B4(uint8_t* rdram, recomp_context* ctx);  // IntroMenu::InitTitleCard
extern "C" void Utilities__SetAlpha(uint8_t* rdram, recomp_context* ctx);

extern "C" int aidyn_title_back(uint8_t* rdram, recomp_context* ctx) {
    const gpr sub = ctx->r16, menu = ctx->r18;
    if (MEM_BU(0x24, sub) != 1) {  // IntroM_processIntoMenu: the New Game / Load Game / Options menu
        return 0;
    }
    call_game(rdram, ctx, func_800432B4, (uint32_t)menu);
    MEM_W(0x84, menu) = 0;
    MEM_B(0x7F, menu) = (int8_t)0xFF;
    const gpr leaving = MEM_W(0x20, sub);
    if (leaving != 0) {
        call_game(rdram, ctx, Utilities__SetAlpha, (uint32_t)leaving, 0xFF);
    }
    return 1;
}

namespace aidyn {
    bool redrawn_art();            // src/main/rt64_context.cpp: false while F2 has the redrawn art pack off
    bool redrawn_art_available();  // ... and whether the pack is there at all (listed and found)
}

// The redrawn title card (art/titles, tools/branding/make_logo.py: spitzdano's redesign) has RECHRONICLED in it: on screen
// while textures are on, the art pack was really loaded (listed in settings.json and found) and F2 hasn't turned it off.
bool redesigned_card() {
    return aidyn::settings::graphics().textures && aidyn::redrawn_art() && aidyn::redrawn_art_available();
}

gpr draw_title_branding(uint8_t* rdram, gpr g, float ox, float oy, float sx, float sy, uint32_t rgba) {
    copy_branding(rdram);
    title_version_switch();
    // The two pictures are found by name (a picture added to make_branding.py's IMAGES ahead of them moves their positions: #76, #77).
    static const int rechronicled_image = find_image("rechronicled"), credit_image = find_image("credit");
    // "Rechronicled": centred under THE FIRST MAGE (card texels 26..172, rows 120..138) on the card's lower parchment
    // (the redesigned card has its own).
    if (!redesigned_card()) {
        if (rechronicled_image >= 0) g = draw_rgba16(rdram, g, (size_t)rechronicled_image, ox + (97 - 48) * sx, oy + 139 * sy, sx, sy);
    } else {
        g = edition_line(rdram, g, ox, oy, sx, sy, rgba);
    }
    // "Enhanced by SPITZDANO": bottom right of the whole picture, 10 texels in from the edge and the bottom. RT64
    // extended GBI: with the right edge as origin RT64 adds the frame width (320) to x, so the rectangle, drawn where it
    // would sit in 320x240, is moved back 320 by the alignment's offsets (texture rectangles can't take negative x).
    const float hs = read_f32(rdram, (gpr)(int32_t)0x800E49A0), vs = read_f32(rdram, (gpr)(int32_t)0x800E49A4);
    // The game's scissor ends at the 4:3 edge, so it is widened to the whole window meanwhile (as for the clouds).
    if (aidyn::settings::graphics().aspect == aidyn::settings::Aspect::Original) {
        if (credit_image >= 0) g = draw_rgba16(rdram, g, (size_t)credit_image, (310 - 140) * hs, (230 - 14) * vs, hs, vs);
        g = version_number(rdram, g, hs, vs, rgba);
        g = version_list(rdram, g, hs, vs, rgba);
        return title_versions_panel(rdram, g);
    }
    GfxCommand c[5];  // gEXEnable: 1 command; gEXSetScissor, gEXSetRectAlign: 2 each
    gEXEnable(&c[0]);
    gEXSetScissor(&c[1], 0 /* G_SC_NON_INTERLACE */, G_EX_ORIGIN_LEFT, G_EX_ORIGIN_RIGHT, 0, 0, 0, 240);
    gEXSetRectAlign(&c[3], G_EX_ORIGIN_RIGHT, G_EX_ORIGIN_RIGHT, -320 * 4, 0, -320 * 4, 0);
    g = put_cmds(rdram, g, c, 5);
    if (credit_image >= 0) g = draw_rgba16(rdram, g, (size_t)credit_image, (310 - 140) * hs, (230 - 14) * vs, hs, vs);
    g = version_number(rdram, g, hs, vs, rgba);
    // The version list: bottom left, from the left edge of the whole picture.
    gEXSetRectAlign(&c[0], G_EX_ORIGIN_LEFT, G_EX_ORIGIN_LEFT, 0, 0, 0, 0);
    g = put_cmds(rdram, g, c, 2);
    g = version_list(rdram, g, hs, vs, rgba);
    const uint32_t h = MEM_HU(kHres1, (gpr)gGfxManager), v = MEM_HU(kVres1, (gpr)gGfxManager);
    gEXSetRectAlign(&c[0], G_EX_ORIGIN_NONE, G_EX_ORIGIN_NONE, 0, 0, 0, 0);
    c[2].values.word0 = 0xED000000;                                   // gDPSetScissor(G_SC_NON_INTERLACE, 0, 0, h, v)
    c[2].values.word1 = ((h * 4) & 0xFFF) << 12 | ((v * 4) & 0xFFF);
    g = put_cmds(rdram, g, c, 3);
    return title_versions_panel(rdram, g);
}

// Field HUD at the screen edges. draw_hud_elements draws the time-of-day dial (Sundial::Draw) at the bottom left, the
// party portraits (Portraits::Draw) centred and the compass (Compass::Draw) at the bottom right, in 320x240
// coordinates, which RT64 keeps in the middle 4:3 of a widescreen picture. With settings.json hud_at_edges (default)
// the dial and the compass are drawn with RT64's rectangle alignment set to the picture's left or right edge (aidyn.us.toml hooks on entry, display list
// in a0, and before the return, display list in v0), so they keep their place relative to that edge: the dial 19
// texels from the left, the compass ring 19 from the right. The scissor is widened meanwhile and put back after.
namespace {
    bool hud_wide() {
        const auto& gfx = aidyn::settings::graphics();
        return gfx.hud_at_edges && gfx.aspect != aidyn::settings::Aspect::Original;
    }

    // The picture's real width / height: view_aspect() assumes an ultrawide window, which put the combat log in the
    // corner of a 16:9 window too, over the message box's portrait.
    float picture_aspect() {
        if (aidyn::settings::graphics().aspect == aidyn::settings::Aspect::Window && aidyn::window_aspect() > 0.0f) {
            return aidyn::window_aspect();
        }
        return view_aspect();
    }
    // Units each side of the middle 4:3 (320 wide): 0 at 4:3, about 53 at 16:9, 120 at 21:9.
    float picture_extra() { return std::max(0.0f, (240.0f * picture_aspect() - 320.0f) / 2.0f); }

    // Combat's bottom (spitzdano, 2026-10-30): with the HUD at the edges, the message box's portrait and text slide
    // right into the picture's extra width, just far enough for the combat log to fit in the bottom left corner (at
    // 16:9 about 50 units; nothing at 21:9, where it fits, or 4:3, where there is no room). AIDYN_CARD_RIGHT=1 puts the
    // combat controls card on the right above the radar (developers: it overlaps the last party portrait).
    bool combat_slide() { return hud_wide(); }
    bool card_right() { static const bool on = std::getenv("AIDYN_CARD_RIGHT") != nullptr; return on && hud_wide(); }
    constexpr float kLogNeeds = 129.0f;  // the log's corner: 6 margin, 3 gap, 120 of text
    float message_shift() {
        if (!combat_slide()) return 0.0f;
        const float room = 25.0f + picture_extra();  // left of the message box's portrait (x 25 of the middle 4:3)
        return std::clamp(kLogNeeds - room, 0.0f, picture_extra());
    }

    gpr hud_begin(uint8_t* rdram, gpr g, bool right) {
        GfxCommand c[5];
        gEXEnable(&c[0]);
        gEXSetScissor(&c[1], 0 /* G_SC_NON_INTERLACE */, G_EX_ORIGIN_LEFT, G_EX_ORIGIN_RIGHT, 0, 0, 0, 240);
        const int off = right ? -320 * 4 : 0;  // RIGHT adds the frame width to x
        gEXSetRectAlign(&c[3], right ? G_EX_ORIGIN_RIGHT : G_EX_ORIGIN_LEFT, right ? G_EX_ORIGIN_RIGHT : G_EX_ORIGIN_LEFT,
                        off, 0, off, 0);
        return put_cmds(rdram, g, c, 5);
    }

    gpr hud_end(uint8_t* rdram, gpr g) {
        const uint32_t h = MEM_HU(kHres1, (gpr)gGfxManager), v = MEM_HU(kVres1, (gpr)gGfxManager);
        GfxCommand c[3];
        gEXSetRectAlign(&c[0], G_EX_ORIGIN_NONE, G_EX_ORIGIN_NONE, 0, 0, 0, 0);
        c[2].values.word0 = 0xED000000;                                   // gDPSetScissor(G_SC_NON_INTERLACE, 0, 0, h, v)
        c[2].values.word1 = ((h * 4) & 0xFFF) << 12 | ((v * 4) & 0xFFF);
        return put_cmds(rdram, g, c, 3);
    }
}

// A test run's frame grab (tools/dev/pad.sh frame NAME; src/game/save_pictures.cpp): the whole picture, out to its
// widescreen edges, or the middle 320 while a menu is shown in 4:3 or the picture is 4:3.
void frame_grab(uint8_t* rdram) {
    static const bool test_run = std::getenv("AIDYN_PAD_FILE") != nullptr;  // (players: nothing at all)
    if (!test_run) return;
    const bool narrow = aidyn::settings::graphics().aspect == aidyn::settings::Aspect::Original || aidyn::menu_shown_4_3();
    aidyn_frame_grab(rdram, narrow ? 0.0f : picture_extra());
}

// CombatTextboxWidget_Tick: before its Render the message box's portrait (its frame, +0x9C, and the picture, +0x98)
// and its text (+0x7C) move right by message_shift(), and before its return they are put back. Only those: the band
// behind them (+0x80, and its gradient +0x84) stays across the whole picture.
namespace {
    constexpr int kTextboxMoved[3] = { 0x7C, 0x98, 0x9C };
    constexpr int kTextboxPosX = 0x60;  // BaseWidget.posX
    gpr textbox_moved[3] = {};
    int16_t textbox_shift = 0;
}

extern "C" void aidyn_message_box_begin(uint8_t* rdram, recomp_context* ctx) {
    textbox_shift = (int16_t)std::lround(message_shift());
    const gpr box = MEM_W(0, (gpr)(int32_t)0x800E3160);  // gWidgetCombatTextboxP
    for (int k = 0; k < 3; k++) {
        textbox_moved[k] = 0;
        const gpr w = textbox_shift > 0 && heap_pointer(box) ? MEM_W(kTextboxMoved[k], box) : 0;
        if (!heap_pointer(w)) continue;
        textbox_moved[k] = w;
        MEM_H(kTextboxPosX, w) = (int16_t)(MEM_H(kTextboxPosX, w) + textbox_shift);
    }
}

extern "C" void aidyn_message_box_end(uint8_t* rdram, recomp_context* ctx) {
    ctx->r2 = message_box_effects(rdram, ctx, ctx->r2);  // the acting fighter's spells under its message (#85), where the box was drawn
    for (int k = 0; k < 3; k++) {
        if (heap_pointer(textbox_moved[k])) MEM_H(kTextboxPosX, textbox_moved[k]) = (int16_t)(MEM_H(kTextboxPosX, textbox_moved[k]) - textbox_shift);
        textbox_moved[k] = 0;
    }
}

// The compass's east and west (#83, the original game's): Compass::Draw puts N at (-x, z) from the ring's middle for a
// camera looking along (x, z), S opposite, and E at (z, x), W at (-z, -x): E a quarter turn anticlockwise from N on the
// screen, a mirror image. The world's +x is east and +z south (the overworld's cells: past +x the next cell to the right
// on the map, past +z the one below), so N and S are right and E and W swapped. Each letter's place and brightness go
// together, so the pictures are swapped while it draws (gCompass: E +0x10, W +0x14) and put back after.
namespace {
    constexpr gpr kCompassPtr = (gpr)(int32_t)0x800DB160;  // gCompass
    gpr compass_swapped = 0;
    void compass_swap_ew(uint8_t* rdram, gpr compass) {
        const int32_t e = MEM_W(0x10, compass);
        MEM_W(0x10, compass) = MEM_W(0x14, compass);
        MEM_W(0x14, compass) = e;
    }
}

extern "C" void aidyn_hud_begin(uint8_t* rdram, recomp_context* ctx, int right) {
    if (right != 0 && compass_swapped == 0) {  // (Compass::Draw's entry; the dial's is right 0)
        const gpr compass = MEM_W(0, kCompassPtr);
        if (heap_pointer(compass)) {
            compass_swap_ew(rdram, compass);
            compass_swapped = compass;
        }
    }
    if (hud_wide()) {
        ctx->r4 = hud_begin(rdram, ctx->r4, right != 0);
    }
}

extern "C" void aidyn_hud_end(uint8_t* rdram, recomp_context* ctx) {
    if (compass_swapped != 0) {  // (the dial's end too: nothing swapped then)
        if (heap_pointer(compass_swapped)) compass_swap_ew(rdram, compass_swapped);
        compass_swapped = 0;
    }
    if (hud_wide()) {
        ctx->r2 = hud_end(rdram, ctx->r2);
    }
}

// Skill icons for the weapon skills and Shield (#24). The skills lists (WidgetSkillInfo's constructor, func_80036E10:
// this in s3, the subtype in s4, the kind in s6: 0 a skill, 1 a weapon skill, 2 Shield) give only the 12 skills an
// icon (the game's table at 0x800DEF7C); the weapon rows and Shield had none, a gap at the left of the row. Before
// the icon is linked (0x80037028, aidyn.us.toml hook) those rows get one of the game's own item icons (painted in the
// redrawn art pack) for their kind of weapon, shown at the skill icons' 10x10.
extern "C" void new_(uint8_t* rdram, recomp_context* ctx);
extern "C" void loadBorg8(uint8_t* rdram, recomp_context* ctx);
extern "C" void WidgetBorg8__WidgetBorg8(uint8_t* rdram, recomp_context* ctx);

extern "C" void aidyn_weapon_skill_icon(uint8_t* rdram, recomp_context* ctx) {
    const gpr self = ctx->r19;
    const int kind = (int)(ctx->r22 & 0xFF), sub = (int)(ctx->r20 & 0xFFFF);
    if (!heap_pointer(self) || MEM_W(0x80, self) != 0 || (kind != 1 && kind != 2)) {
        return;
    }
    // WeaponClassEnum: 3 Hafted, 4 Missile, 5 Pole, 8 Sword, 9 Thrown (the rest are monsters' attacks).
    uint32_t icon = 0;
    if (kind == 2) {
        icon = 0x35EB;  // IconItemShield1
    } else {
        switch (sub) {
            case 3: icon = 0x35C5; break;  // IconItemAxe (axes, maces, clubs)
            case 4: icon = 0x35CA; break;  // IconItemBowArrow
            case 5: icon = 0x35E3; break;  // IconItemPike
            case 8: icon = 0x35EE; break;  // IconItemSword2
            case 9: icon = 0x35F0; break;  // IconItemThrowIron
            default: return;
        }
    }
    const gpr memory = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
    if (!heap_pointer(memory)) {
        return;
    }
    const gpr borg = (gpr)(int32_t)call_game(rdram, ctx, loadBorg8, icon);
    const gpr widget = (gpr)(int32_t)call_game(rdram, ctx, WidgetBorg8__WidgetBorg8, (uint32_t)memory, (uint32_t)borg);
    if (!heap_pointer(widget)) {
        return;
    }
    MEM_H(0x74, widget) = 10;  // width, height: the skill icons' size
    MEM_H(0x72, widget) = 10;
    MEM_W(0x80, self) = (int32_t)widget;
}

// Potion colours (#25). Every potion has the same icon (IconItemPotion 0x35E5, 16x16 CI8: a bottle of red liquid).
// Each potion but Healing gets a copy of it with its palette's red recoloured to the potion's own colour
// (tools/hdui/potions.py has the colours and the same recolour; the redrawn art pack replaces each copy with the
// painted bottle recoloured alike). Which potion an icon is for is noted where the game asks for one:
// GetItemImage's potion case (0x80044F50, the item ID in a2: inventory, shops, treasure, details) and the combat item
// menu's rows (0x800892BC, the potion in s1); the loadBorg8 that follows (hooked at its entry) recolours the palette of
// the picture it loads. Every loadBorg8 gives its caller a fresh copy on the heap (getBorgItem with the borg flag set:
// index -1, freed with the widget), so changing it touches no other icon.
namespace {
    constexpr int kPotionCount = 17, kHealing = 4;
    constexpr uint32_t kPotionIcon = 0x35E5;
    constexpr uint8_t kPotionColours[kPotionCount][3] = {
        { 255, 140, 30 }, { 255, 60, 20 }, { 190, 150, 255 }, { 170, 255, 40 }, { 0, 0, 0 }, { 255, 230, 60 },
        { 255, 110, 190 }, { 60, 220, 90 }, { 225, 235, 255 }, { 205, 110, 45 }, { 40, 230, 230 }, { 255, 200, 80 },
        { 150, 255, 150 }, { 110, 180, 255 }, { 240, 80, 255 }, { 120, 140, 210 }, { 95, 75, 140 } };
    int potion_pending = -1;
    // Scrolls and wands (#25): their spell's school colour on the icon's blue (tools/hdui/potions.py's "blue" mode).
    constexpr uint32_t kScrollIcon = 0x35E9, kWandIcon = 0x35F1;
    constexpr uint8_t kSchoolColours[6][3] = { { 235, 45, 45 }, { 255, 150, 30 }, { 60, 210, 90 }, { 150, 60, 210 },
                                               { 0, 0, 0 }, { 70, 120, 255 } };  // Chaos, Elemental, Naming, Necro, -, Star
    int school_pending = -1;
    // Item icons (#25): an item that shares its icon with others (item_icons.h, from tools/hdui/item_icons.py) gets a
    // copy of it that draws the same but is a texture of its own, which the redrawn art pack replaces with its own
    // painted icon: for its variant j, the j-th palette entry the picture doesn't use takes the colour of its middle
    // texel, and the middle texel points at that entry (item_icons.py's variant(), the same change).
    int item_icon_variant = -1;
    uint32_t item_icon_base = 0;
}

#include "item_icons.h"

// GetItemImage's entry (a0 the item ID): a scroll (type 17) or wand (13) notes its spell's school. The item database
// (gItemDBp 0x800E2980: total +0, Gear_RAM* +0x18, 0x30 bytes each, ID +0, spell index +0x25) and the spell database
// (gSpellDBp 0x800E2B30: SpellRAM* +0x10, 0x26 bytes each, school +0x1A).
extern "C" void aidyn_item_image(uint8_t* rdram, recomp_context* ctx) {
    school_pending = -1;
    potion_pending = -1;  // a call that never loaded its icon leaves no colour for the next bottle
    item_icon_variant = -1;
    const uint32_t id = (uint32_t)ctx->r4 & 0xFFFF, type = id >> 8;
    for (const ItemIcon& e : kItemIcons) {
        if (e.item == id) {
            item_icon_variant = e.variant;
            item_icon_base = e.icon;
        }
    }
    if (type != 13 && type != 17) {
        return;
    }
    const gpr items = MEM_W(0, (gpr)(int32_t)0x800E2980), spells_db = MEM_W(0, (gpr)(int32_t)0x800E2B30);
    if (!heap_pointer(items) || !heap_pointer(spells_db)) return;
    const gpr gear = MEM_W(0x18, items), spells = MEM_W(0x10, spells_db);
    if (!heap_pointer(gear) || !heap_pointer(spells)) return;
    const uint32_t total = MEM_BU(0, items);
    for (uint32_t i = 0; i < total; i++) {
        const gpr g = gear + 0x30 * i;
        if (MEM_HU(0, g) != id) continue;
        const uint32_t spell = MEM_BU(0x25, g), count = MEM_BU(0, spells_db);
        if (spell >= count) return;
        const uint32_t school = MEM_BU(0x1A, spells + 0x26 * spell);
        if (school < 6 && school != 4) school_pending = (int)school;
        return;
    }
}

extern "C" void aidyn_potion_from_id(uint8_t* rdram, recomp_context* ctx) {
    potion_pending = (int)(ctx->r6 & 0xFF);
}

extern "C" void aidyn_potion_from_combat(uint8_t* rdram, recomp_context* ctx) {
    potion_pending = (int)(ctx->r17 & 0xFF);
}

extern "C" int aidyn_potion_borg(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t icon = (uint32_t)ctx->r4 & 0xFFFF;
    const int k = potion_pending, school = school_pending;
    const bool item = item_icon_variant >= 0 && icon == item_icon_base;
    const int variant = item_icon_variant;
    potion_pending = -1;
    school_pending = -1;
    item_icon_variant = -1;
    const bool blue = school >= 0 && (icon == kScrollIcon || icon == kWandIcon);
    static const bool log = std::getenv("AIDYN_ICON_LOG") != nullptr;
    if (log && (icon == kScrollIcon || icon == kWandIcon)) fprintf(stderr, "scroll/wand icon %04X: school %d blue %d\n", icon, school, (int)blue);
    if (!item && !blue && (k < 0 || k >= kPotionCount || k == kHealing || icon != kPotionIcon)) {
        return 0;
    }
    const gpr real = (gpr)(int32_t)call_game(rdram, ctx, loadBorg8, icon);
    ctx->r2 = real;
    if (!heap_pointer(real) || MEM_W(0, real) != -1 || MEM_HU(0x08, real) != 4 || !heap_pointer(MEM_W(0x10, real))) {
        return 1;  // not a private copy: handed out as it is
    }
    const gpr palette = MEM_W(0x10, real), src = palette;
    if (item) {
        // The variant's change (item_icons.py's variant()): CI8 pixels at +0x14, width +0x0A, height +0x0C.
        const gpr pixels = MEM_W(0x14, real);
        const uint32_t w = MEM_HU(0x0A, real), h = MEM_HU(0x0C, real);
        if (!heap_pointer(pixels) || w * h > 4096 || w * h == 0) {
            return 1;
        }
        bool used[256] = {};
        for (uint32_t i = 0; i < w * h; i++) used[MEM_BU(i, pixels)] = true;
        int left = variant;
        for (int e = 0; e < 256; e++) {
            if (used[e]) continue;
            if (left-- == 0) {
                const uint32_t mid = (h / 2) * w + w / 2;
                MEM_H(2 * e, palette) = (int16_t)MEM_HU(2 * MEM_BU(mid, pixels), palette);
                MEM_B(mid, pixels) = (int8_t)e;
                break;
            }
        }
        return 1;
    }
    const uint8_t* t = blue ? kSchoolColours[school] : kPotionColours[k];
    for (int i = 0; i < 256; i++) {
        uint32_t v = MEM_HU(2 * i, src);
        const int r = (v >> 11) & 31, g = (v >> 6) & 31, b = (v >> 1) & 31, a = v & 1;
        const int grey = blue ? std::min(r, g) : std::min(g, b), amt = (blue ? b : r) - grey;
        if (amt > 0) {
            const int nr = std::min(31, (blue ? r : grey) + (amt * (t[0] >> 3) + 15) / 31);
            const int ng = std::min(31, g + (amt * (t[1] >> 3) + 15) / 31);
            const int nb = std::min(31, (blue ? grey : b) + (amt * (t[2] >> 3) + 15) / 31);
            v = (uint32_t)(nr << 11 | ng << 6 | nb << 1 | a);
        }
        MEM_H(2 * i, palette) = (int16_t)v;
    }
    return 1;
}

// What's in view, for a widescreen picture. renderPlayers draws a character only within 5 units of the camera's aim
// or within 42.5 degrees of its direction (the cosine of that angle, kept in f24); RenderVoxelScenes draws a scene
// prop within 37.5 degrees and fades it out by 42.5 (f24, f22). Those angles fit the N64's 4:3 picture: a 16:9
// one reaches about 51 degrees to the side and a 21:9 one about 58, so characters and props at its edges vanished
// (#29). Both are widened by the picture's aspect, atan(tan(angle) * aspect / (4/3)), right after the game takes the
// cosines (aidyn.us.toml hooks); at 4:3 they stay the game's.
namespace {
    float in_view_cos(float radians) {
        float aspect = view_aspect();
        if (aidyn::settings::graphics().aspect == aidyn::settings::Aspect::Window && aidyn::window_aspect() > 0.0f) {
            aspect = aidyn::window_aspect();
        }
        const float k = std::max(aspect / (4.0f / 3.0f), 1.0f);
        return std::cos(std::atan(std::tan(radians) * k));
    }
}

extern "C" void aidyn_actors_in_view(uint8_t* rdram, recomp_context* ctx) {
    ctx->f24.fl = in_view_cos(0.7417525f);
}

// The ground cells too (#10): the zone engine draws a map cell only if it touches a triangle from the camera out
// 200 units at 42.5 degrees either side of its direction (func_8000D270, FUN_80010598 in the decomp: the angle in
// f20 for its two Vec2Rot calls), so at 21:9 the picture's sides showed no ground, the dark below-horizon fill
// in its place. Widened the same way, in degrees.
extern "C" void aidyn_cells_in_view(uint8_t* rdram, recomp_context* ctx) {
    ctx->f20.fl = std::acos(in_view_cos(0.7417525f)) * 57.29578f;
}

extern "C" void aidyn_props_in_view(uint8_t* rdram, recomp_context* ctx) {
    ctx->f24.fl = in_view_cos(0.6544875f);
    ctx->f22.fl = in_view_cos(0.7417525f);
}

// The indoor minimap (MiniMap::Render: this in a0, the display list in a1; returns it in v0) is drawn in the corner
// above the compass (x 237 to 297 of 320) or, with B, big in the middle. With hud_at_edges the corner one moves with the
// compass to the picture's right edge, as the dial and compass do (RT64's rectangle alignment); the big one stays
// centred. Its left edge (mapX, +0x78) tells them apart: 237 in the corner, 52 when big (MiniMap::LoadData).
namespace {
    bool minimap_wide = false;  // this Render call is aligned right
}

extern "C" void aidyn_minimap_begin(uint8_t* rdram, recomp_context* ctx) {
    const gpr map = ctx->r4;
    minimap_wide = hud_wide() && MEM_W(0, map) != 0 && read_f32(rdram, map + 0x78) > 160.0f;
    if (minimap_wide) {
        ctx->r5 = hud_begin(rdram, ctx->r5, true);
    }
}

extern "C" void aidyn_minimap_end(uint8_t* rdram, recomp_context* ctx) {
    if (minimap_wide) {
        ctx->r2 = hud_end(rdram, ctx->r2);
        minimap_wide = false;
    }
}

// Fast-forward. Every mode of the game (walking, combat, menus, cutscenes) measures its frame's time step by counting
// the controller samples queued since the last frame: Controller::GetInput pops one and returns 1, and the frame calls
// it until it returns 0, then steps that many ticks of 1/60 s (capped at 6: made for the N64's 10 to 20 frames a
// second). aidyn.us.toml hooks GetInput's entry (the port) and its return: while fast-forward is on, every real sample
// is followed by (speed - 1) quiet ones, copies of it without its new presses (same stick, held buttons and hold
// times), so the game runs that many ticks a frame and no press is handled twice. Fast-forward is toggled by L3 or Tab
// (src/main/input.cpp), at game.fast_forward_speed; turns in combat get their own: combat_controls (the combat frame's
// sample loop) is hooked on entry and looks at gCombatP->current_Ent->aiP (set for enemies and the AI-led Sholeh):
// enemies' turns at game.combat_enemy_speed, the party's at game.combat_party_speed while they move and act (not while
// the player chooses: aiming (9, 10, 11, 18), the X / Y menus (22, 23), Perform's (25) and the pause menu (14, 27),
// where the cursors would race). A fraction (1.5) alternates ticks between frames. While the player's fast-forward is
// on, a marker shows at the top right.
namespace {
    constexpr gpr kQuietSample = (gpr)(int32_t)0x80F81000;  // one ControllerFull (0x34 bytes), above the game's 15 MB
    constexpr int kControllerFull = 0x34;
    constexpr int kPressed = 0x8;                            // controller_aidyn.pressed
    constexpr gpr kCombatP = (gpr)(int32_t)0x800E0BF0;       // gCombatP
    constexpr int kCurrentEnt = 0x2C, kAiP = 0x44;           // CombatStruct.current_Ent, CombatEntity.aiP
    int ff_port = 0;
    int ff_pending = 0;   // quiet samples still to hand out this frame
    int ff_combat = 1;    // speed for the combat_controls call under way (an enemy's turn)
    float ff_combat_carry = 0.0f;  // a fractional speed's ticks carried to the next frame
}

std::atomic_uint32_t aidyn_game_ticks{ 0 };  // samples handed out on port 1: game ticks (AIDYN_FPS prints the rate)

extern "C" void aidyn_ff_input_begin(int port) {
    ff_port = port;
}

// a0 (the caller's controller_aidyn**) was kept in s3; popped is GetInput's result.
extern "C" uint32_t aidyn_ff_input_end(uint8_t* rdram, gpr input_ptr, uint32_t popped) {
    if (ff_port != 0) {
        return popped;
    }
    const int speed = std::max(aidyn::input::fast_forward() ? aidyn::settings::game().fast_forward_speed : 1, ff_combat);
    if (popped) {
        if (speed > 1) {
            const gpr sample = (gpr)(int32_t)MEM_W(0, input_ptr);
            for (int i = 0; i < kControllerFull; i += 2) {
                MEM_H(i, kQuietSample) = MEM_H(i, sample);
            }
            MEM_W(kPressed, kQuietSample) = 0;
            ff_pending += speed - 1;
        }
        aidyn_game_ticks.fetch_add(1, std::memory_order_relaxed);
        return 1;
    }
    if (ff_pending > 0) {
        ff_pending--;
        MEM_W(0, input_ptr) = (int32_t)kQuietSample;
        aidyn_game_ticks.fetch_add(1, std::memory_order_relaxed);
        return 1;
    }
    ff_combat = 1;  // the queue is empty: the combat frame's sample loop (if that is where we are) is over
    return 0;
}

extern "C" void aidyn_ff_combat(uint8_t* rdram) {
    float speed = 1.0f;
    const gpr combat = (gpr)(int32_t)MEM_W(0, kCombatP);
    if (combat != 0) {
        const gpr ent = (gpr)(int32_t)MEM_W(kCurrentEnt, combat);
        if (ent != 0 && MEM_W(kAiP, ent) != 0) {
            speed = aidyn::settings::game().combat_enemy_speed;
        } else if (ent != 0) {
            switch (MEM_BU(0, (gpr)(int32_t)0x800D9454)) {  // gGlobals.combatBytes[0]
                case 9: case 10: case 11: case 14: case 18: case 22: case 23: case 25: case 27: break;  // choosing
                default: speed = aidyn::settings::game().combat_party_speed; break;
            }
        }
    }
    speed = std::clamp(speed, 1.0f, 6.0f) + ff_combat_carry;
    ff_combat = (int)speed;
    ff_combat_carry = speed - (float)ff_combat;
}

// Graphics__EndList (the end of every frame's display list) draws this: the chevrons (branding image "fast_forward",
// by name: 1.0.0's title-card edition lines moved the pictures along, and the fixed index 4 showed ACTION EDITION here,
// #76), 8 texels in from the top right of the picture, while the player's fast-forward is on.
gpr aidyn_ff_marker(uint8_t* rdram, gpr g) {
    if (!aidyn::input::fast_forward()) {
        return g;
    }
    const int ff = find_image("fast_forward");
    if (ff < 0) {
        return g;
    }
    copy_branding(rdram);
    const auto& img = aidyn::branding::kImages[ff];
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    auto cmd = [&](uint32_t w0, uint32_t w1) { MEM_W(0, g) = (int32_t)w0; MEM_W(4, g) = (int32_t)w1; g += 8; };
    g = hud_begin(rdram, g, true);
    cmd(0xE7000000, 0);                  // gDPPipeSync
    cmd(0xE3000A01, 0x00000000);         // gDPSetCycleType(G_CYC_1CYCLE)
    cmd(0xE3000C00, 0x00000000);         // gDPSetTexturePersp(G_TP_NONE)
    cmd(0xE3001001, 0x00000000);         // gDPSetTextureLUT(G_TT_NONE)
    cmd(0xE3001201, 0x00002000);         // gDPSetTextureFilter(G_TF_BILERP)
    cmd(0xE2001E01, 0x00000000);         // gDPSetAlphaCompare(G_AC_NONE)
    cmd(0xE200001C, 0x00504240);         // gDPSetRenderMode(G_RM_XLU_SURF, G_RM_XLU_SURF2)
    cmd(0xFCFFFFFF, 0xFFFCF279);         // gDPSetCombineMode(G_CC_DECALRGBA, G_CC_DECALRGBA)
    g = draw_rgba16(rdram, g, (size_t)ff, (320 - 8 - img.w) * hs, 8 * vs, hs, vs);
    return hud_end(rdram, g);
}

// Combat HUD at the screen edges. The combat screen draws the enemies' column at the left (slots at x 21 to 47) and the
// party's at the right (x 270 to 298) in 320x240 coordinates, which RT64 keeps in the middle 4:3 of a widescreen
// picture: each slot a WidgetBorg8Combat frame, each fighter's portrait a WidgetBorg8Combat that flies in from the
// centre to its slot (crossbones are its child), the health bars drawn beside the slots by CombatDrawHealthbar, and
// the radar (WidgetCombatRadar, func_8008DF04) at the bottom right. With hud_at_edges, aidyn.us.toml hooks the entry
// and return of the two Render functions and the bar drawing, and each piece is drawn with RT64's rectangle alignment
// on its side: a slot frame by where it stands, a portrait by the slot it goes to (so its fly-in ends at the edge
// instead of jumping sides halfway), a bar by its x, the radar on the right. The message box and menus stay centred.
// Target flash: the fighters the game marks as targeted (the ones whose models it pulses, CombatTargetVisuals::Render:
// gCombatP->substruct2[1].arrayB while a spell is aimed, combat state 10 or 11, else substruct2[0].arrayB; an int per
// combatEnts index) also pulse on their portraits: a white frame and a light flash over the picture, on the portrait
// in its column (the outermost WidgetBorg8Combat render of a portrait, gCombatPortraits' cEntIndex = the fighter) and
// in the turn order (below).
namespace {
    constexpr gpr kCombatPortraitCount = (gpr)(int32_t)0x800E3144;  // u8
    constexpr gpr kCombatPortraits = (gpr)(int32_t)0x800E3148;      // CombatPortrait* (0x18 each: widget, ..., blipIndex at 0x10)
    constexpr gpr kCombatRadarBlips = (gpr)(int32_t)0x800E314C;     // CombatRadarBlip* (0x18 each: widget, s16 x at 4)
    constexpr int kWidgetPosX = 0x60;                               // BaseWidget.posX
    int combat_depth = 0;
    bool combat_aligned[64];
    bool radar_aligned = false, bar_aligned = false;
    gpr combat_widget[64];  // the widget each nested render draws

    constexpr gpr kCombatState = (gpr)(int32_t)0x800D9454;          // gGlobals.combatBytes[0]
    constexpr int kTargetsAttack = 0x4EAC, kTargetsSpell = 0x4F54;  // gCombatP->substruct2[0 / 1].arrayB, int[18]

    bool combat_targeted(uint8_t* rdram, gpr combat, int index) {
        if (index < 0 || index >= 18) {
            return false;
        }
        // Not while the player moves (1) or browses the X / Y menus (22, 23): the game leaves a cancelled spell's
        // targets marked (cancel_combat_action doesn't clear them; only the next spell's aim does).
        const uint8_t state = MEM_BU(0, kCombatState);
        if (state == 1 || state == 22 || state == 23) {
            return false;
        }
        const int list = (uint8_t)(state - 10) < 2 ? kTargetsSpell : kTargetsAttack;
        return MEM_W(list + 4 * index, combat) != 0;
    }

    // 0 to 1 and back, about once a second, like the game's pulse on the models.
    float target_pulse() {
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        return 0.5f - 0.5f * (float)std::cos(t * 2.0 * 3.14159265 / 0.9);
    }

    // Flat colour rectangles: one-cycle, blended, the primitive colour.
    gpr rect_state(uint8_t* rdram, gpr g) {
        put(rdram, g, 0xE7000000, 0);           // gDPPipeSync
        put(rdram, g, 0xE3000A01, 0x00000000);  // gDPSetCycleType(G_CYC_1CYCLE)
        put(rdram, g, 0xE200001C, 0x00504240);  // gDPSetRenderMode(G_RM_XLU_SURF, G_RM_XLU_SURF2)
        put(rdram, g, 0xFCFFFFFF, 0xFFFDF6FB);  // gDPSetCombineMode(G_CC_PRIMITIVE, G_CC_PRIMITIVE)
        return g;
    }

    // x0..x1, y0..y1 in units of the 320x240 screen; hs, vs pixels a unit.
    gpr rect(uint8_t* rdram, gpr g, float x0, float y0, float x1, float y1, uint32_t rgba, float hs, float vs) {
        put(rdram, g, 0xFA000000, rgba);  // gDPSetPrimColor
        const uint32_t ulx = (uint32_t)std::max(0, (int)(x0 * hs * 4.0f)), uly = (uint32_t)std::max(0, (int)(y0 * vs * 4.0f));
        const uint32_t lrx = (uint32_t)(int)(x1 * hs * 4.0f), lry = (uint32_t)(int)(y1 * vs * 4.0f);
        put(rdram, g, 0xF6000000 | ((lrx & 0xFFF) << 12) | (lry & 0xFFF), ((ulx & 0xFFF) << 12) | (uly & 0xFFF));
        return g;
    }

    // The flash on a targeted fighter's portrait at x0..x1, y0..y1 (after the portrait is drawn).
    gpr target_flash(uint8_t* rdram, gpr g, float x0, float y0, float x1, float y1, float hs, float vs) {
        const float pulse = target_pulse();
        const uint32_t frame = 0xFFFFFF00u | (uint32_t)(90 + 165 * pulse), flash = 0xFFFFFF00u | (uint32_t)(80 * pulse);
        g = rect_state(rdram, g);
        g = rect(rdram, g, x0, y0, x1, y1, flash, hs, vs);
        g = rect(rdram, g, x0 - 1.0f, y0 - 1.0f, x1 + 1.0f, y0, frame, hs, vs);
        g = rect(rdram, g, x0 - 1.0f, y1, x1 + 1.0f, y1 + 1.0f, frame, hs, vs);
        g = rect(rdram, g, x0 - 1.0f, y0, x0, y1, frame, hs, vs);
        g = rect(rdram, g, x1, y0, x1 + 1.0f, y1, frame, hs, vs);
        return g;
    }

    // Which edge a combat widget belongs to: false left, true right.
    bool combat_right(uint8_t* rdram, gpr widget) {
        const gpr portraits = (gpr)(int32_t)MEM_W(0, kCombatPortraits);
        const gpr blips = (gpr)(int32_t)MEM_W(0, kCombatRadarBlips);
        const int count = MEM_BU(0, kCombatPortraitCount);
        for (int i = 0; portraits != 0 && i < count; i++) {
            const gpr p = portraits + i * 0x18;
            if ((gpr)(int32_t)MEM_W(0, p) == widget) {
                const int blip = MEM_BU(0x10, p);
                if (blip != 0xFF && blips != 0) {
                    return (int16_t)MEM_H(4, blips + blip * 0x18) >= 160;
                }
                break;
            }
        }
        return (int16_t)MEM_H(kWidgetPosX, widget) >= 160;
    }
}

extern "C" void borg8DlistInit(uint8_t* rdram, recomp_context* ctx);  // (g, flags, hres, vres): the 2D images' state

// Portrait frames (combat columns): spitzdano's ornate frames over each portrait in the combat columns, gold for the party
// and red and silver for enemies (branding images frame_party / frame_enemy, tools/branding/hud_frames.py), drawn
// after the portrait (its widget's render, below) while the redrawn art shows. The game's own slot frame under it
// (image 0x1C6) is hidden then (aidyn_hud_frames_image, below); its colour said something (in reach: green, the
// spell's: red, targeted: brighter), which shows instead as a soft band of that colour round the frame (frame_glow).
namespace {
    int branding_index(const char* name);  // "Button prompts", below

    gpr tinted_image_state(uint8_t* rdram, gpr g, uint32_t rgba) {
        auto cmd = [&](uint32_t w0, uint32_t w1) { MEM_W(0, g) = (int32_t)w0; MEM_W(4, g) = (int32_t)w1; g += 8; };
        cmd(0xE7000000, 0);                  // gDPPipeSync
        cmd(0xE3000A01, 0x00000000);         // gDPSetCycleType(G_CYC_1CYCLE)
        cmd(0xE3000C00, 0x00000000);         // gDPSetTexturePersp(G_TP_NONE)
        cmd(0xE3001001, 0x00000000);         // gDPSetTextureLUT(G_TT_NONE)
        cmd(0xE3001201, 0x00002000);         // gDPSetTextureFilter(G_TF_BILERP)
        cmd(0xE2001E01, 0x00000000);         // gDPSetAlphaCompare(G_AC_NONE)
        cmd(0xE200001C, 0x00504240);         // gDPSetRenderMode(G_RM_XLU_SURF, G_RM_XLU_SURF2)
        cmd(0xFC119623, 0xFF2FFFFF);         // gDPSetCombineMode(G_CC_MODULATEIA_PRIM, G_CC_MODULATEIA_PRIM)
        cmd(0xFA000000, rgba);               // gDPSetPrimColor
        return g;
    }

    // The frame (and the band, if the slot is coloured) round a column portrait's widget; p its CombatPortrait.
    gpr column_frame(uint8_t* rdram, gpr g, gpr widget, gpr p) {
        const int frame = branding_index(MEM_W(0x0C, p) != 0 ? "frame_party" : "frame_enemy");
        const int glow = branding_index("frame_glow");
        if (frame < 0 || glow < 0) {
            return g;
        }
        copy_branding(rdram);
        const float x = (int16_t)MEM_HU(kWidgetPosX, widget), y = (int16_t)MEM_HU(kWidgetPosX + 2, widget);
        const float fx = MEM_HU(0x74, widget) / 23.0f, fy = MEM_HU(0x72, widget) / 23.0f;  // the portrait is 23x23
        const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
        const gpr blips = MEM_W(0, kCombatRadarBlips);
        const int blip = MEM_BU(0x10, p);
        if (heap_pointer(blips) && blip != 0xFF) {
            const gpr slot = MEM_W(0, blips + blip * 0x18);
            if (heap_pointer(slot)) {
                const uint32_t r = MEM_BU(0x58, slot), gr = MEM_BU(0x59, slot), b = MEM_BU(0x5A, slot), a = MEM_BU(0x5B, slot);
                const bool plain = r < 40 && gr < 40;                                     // the usual black
                const bool gold = r > 150 && gr > 120 && b < 60 && std::abs((int)r - (int)gr) < 60;  // an ally's
                // The spell's red (in its range) stays on the slot after a cancelled spell (the game clears the
                // range list only at the next spell's aim): not while moving or in the X / Y menus, as the
                // target flash ("Target flash" above).
                const uint8_t state = MEM_BU(0, kCombatState);
                const bool stale_red = r > 150 && gr < 60 && (state == 1 || state == 22 || state == 23);
                if (!plain && !gold && !stale_red && a != 0) {
                    g = tinted_image_state(rdram, g, r << 24 | gr << 16 | b << 8 | std::min(255u, a + 60));
                    g = draw_rgba16(rdram, g, glow, (x - 6.0f * fx) * hs, (y - 6.0f * fy) * vs, fx * hs, fy * vs);
                }
            }
        }
        g = tinted_image_state(rdram, g, 0xFFFFFFFFu);
        return draw_rgba16(rdram, g, frame, (x - 4.0f * fx) * hs, (y - 4.0f * fy) * vs, fx * hs, fy * vs);
    }
}

// HP and stamina inside the portrait frames (spitzdano's pick over the game's bars hanging off the frames' sides):
// across the bottom of the picture, HP (the game's own colour for it, getHPColor) and a thin blue stamina bar under it,
// on a dark backing. HP is Entity::getHPCurrent / getHPMax (Endurance, Stamina and the level stat together); stamina
// CharStats::getModded(STAT_STAM) of its most, Base[STAT_STAM] (the stats' byte 5; checked: 25 of 30, 6 of 20). The
// game's own bars (CombatDrawHealthbar) aren't drawn while the frames show (aidyn_combat_bars_hidden). As the game's own,
// only for a fighter still in the fight (#85): the CombatPortrait's state (+0x0B) 2 (the party's) or 3 (an enemy's);
// draw_crossbones_2 makes it 1 or 4 when the fighter dies or flees (the crossbones), 0 is a reinforcement not yet in, 5 a spare.
extern "C" void Entity__getHPCurrent(uint8_t* rdram, recomp_context* ctx);
extern "C" void Entity__getHPMax(uint8_t* rdram, recomp_context* ctx);
extern "C" void getHPColor(uint8_t* rdram, recomp_context* ctx);
extern "C" void CharStats__getModded(uint8_t* rdram, recomp_context* ctx);

extern "C" int aidyn_combat_bars_hidden() {
    return redesigned_card() ? 1 : 0;
}

// ---- Portrait states ----
// A party member's portrait shows how hurt they are: the portrait picture the game keeps on each CharSheet (+0x44, the same one the pause menu,
// the combat columns and the turn-order strip draw) is changed in place, once a frame, to the picture of the state the hit points are in: more
// than 80 % the ordinary portrait, 61 to 80 % state 1, 41 to 60 % state 2, 21 to 40 % state 3, 20 % or less state 4. The art pack replaces a
// picture by the hash of its pixels, so each state is the same picture with a change that draws the same but hashes differently (the item
// icons' trick: tools/hdui/portrait_states.py): for state n the (n - 1)th palette entry the picture doesn't use takes the colour of its middle
// texel and the middle texel points at that entry. portrait_states.h says which portraits (by the hash of their pixels, middle texel
// left out) have which states painted: a state without its picture is never shown. AIDYN_PORTRAIT_STATE=n shows state n on everyone, to look at.
#include "portrait_states.h"
namespace {
    struct PortraitSlot {
        int state = 0;          // the state applied to this picture now
        int entry = -1;         // the palette entry it uses
        uint16_t saved_entry = 0;
        uint8_t saved_mid = 0;  // the middle texel's own index
    };
    std::map<gpr, PortraitSlot> portrait_slots;
    int portrait_hp_state(int hp, int hp_max) {
        if (hp_max <= 0) return 0;
        const int pct = hp * 100 / hp_max;
        return pct > 80 ? 0 : pct > 60 ? 1 : pct > 40 ? 2 : pct > 20 ? 3 : 4;
    }
}

namespace {
    int portrait_want[std::size(kPortraitStates)];  // each portrait's state as of the last frame: -1 not in the party
    bool portrait_want_init = false;

    // The picture `img` (any copy of a party portrait: the sheet's own, the pause page's, a combat column's) changed to `want`.
    // Returns which portrait it is (an index into kPortraitStates), or -1.
    int portrait_apply(uint8_t* rdram, gpr img, int forced, bool use_want, int want_in) {
        if (!heap_pointer(img) || MEM_HU(0x08, img) != 4) return -1;
        const uint32_t w = MEM_HU(0x0A, img), h = MEM_HU(0x0C, img);
        const gpr pixels = MEM_W(0x14, img), palette = MEM_W(0x10, img);
        if (w == 0 || h == 0 || w * h > 4096 || !heap_pointer(pixels) || !heap_pointer(palette)) return -1;
        PortraitSlot& slot = portrait_slots[img];
        const uint32_t mid = (h / 2) * w + w / 2;
        if (slot.state > 0 && MEM_BU(mid, pixels) != (uint32_t)slot.entry) slot.state = 0;  // (the picture was loaded afresh)
        uint64_t hash = 0xCBF29CE484222325ull;
        for (uint32_t k = 0; k < w * h; k++) hash = (hash ^ (k == mid ? 0u : MEM_BU(k, pixels))) * 0x100000001B3ull;
        int idx = -1;
        for (size_t i = 0; i < std::size(kPortraitStates); i++) {
            if (kPortraitStates[i].hash == hash && kPortraitStates[i].w == w && kPortraitStates[i].h == h) { idx = (int)i; break; }
        }
        if (idx < 0) return -1;
        int want = use_want ? want_in : (portrait_want_init ? portrait_want[idx] : 0);
        if (forced >= 0) want = std::min(forced, 4);
        if (want < 0) want = 0;
        while (want > 0 && !(kPortraitStates[idx].states & (1u << want))) want--;  // the nearest state that has a picture, fresher
        if (want == slot.state) return idx;
        if (slot.state > 0) {  // back to the ordinary picture first
            MEM_H(2 * slot.entry, palette) = (int16_t)slot.saved_entry;
            MEM_B(mid, pixels) = (int8_t)slot.saved_mid;
            slot.state = 0;
        }
        if (want > 0) {
            bool used[256] = {};
            for (uint32_t k = 0; k < w * h; k++) used[MEM_BU(k, pixels)] = true;
            int left = want - 1, entry = -1;
            for (int e = 0; e < 256; e++) {
                if (used[e]) continue;
                if (left-- == 0) { entry = e; break; }
            }
            if (entry < 0) return idx;
            slot.entry = entry;
            slot.saved_entry = (uint16_t)MEM_HU(2 * entry, palette);
            slot.saved_mid = (uint8_t)MEM_BU(mid, pixels);
            MEM_H(2 * entry, palette) = (int16_t)MEM_HU(2 * slot.saved_mid, palette);
            MEM_B(mid, pixels) = (int8_t)entry;
            slot.state = want;
        }
        return idx;
    }
    int portrait_forced() {
        static const int forced = std::getenv("AIDYN_PORTRAIT_STATE") ? std::atoi(std::getenv("AIDYN_PORTRAIT_STATE")) : -1;
        static const bool off = std::getenv("AIDYN_NO_PORTRAIT_STATES") != nullptr;
        static const bool cycle = std::getenv("AIDYN_PORTRAIT_CYCLE") != nullptr;  // every state in turn, two seconds each (to see the changes)
        if (cycle) return (popup_frame / 120) % 5;
        if (!aidyn::settings::graphics().damaged_portraits) return 0;  // the ReChronicled page's Damaged portraits off: every portrait fresh
        return off ? -2 : forced;
    }
}

// Once a frame (Graphics__EndList): each party member's state from their hit points, and their sheet's picture changed to it.
void portrait_states_frame(uint8_t* rdram, recomp_context* ctx) {
    const int forced = portrait_forced();
    if (forced == -2) return;
    const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);  // gGlobals.party
    for (int& v : portrait_want) v = -1;  // (no party, as at the title screen: every portrait is fresh)
    portrait_want_init = true;
    if (!heap_pointer(party)) return;
    const uint32_t size = std::min<uint32_t>(MEM_BU(0x24, party), 4);
    for (uint32_t i = 0; i < size; i++) {
        const gpr member = MEM_W(4 * i, party);
        const gpr img = heap_pointer(member) ? MEM_W(0x44, member) : 0;
        if (!heap_pointer(img)) continue;
        const int hp = (int)(int32_t)call_game(rdram, ctx, Entity__getHPCurrent, (uint32_t)member);
        const int hp_max = (int)(call_game(rdram, ctx, Entity__getHPMax, (uint32_t)member) & 0xFF);
        const int idx = portrait_apply(rdram, img, forced, true, portrait_hp_state(hp, hp_max));
        if (idx >= 0) portrait_want[idx] = portrait_hp_state(hp, hp_max);
        static const bool log = std::getenv("AIDYN_PORTRAIT_LOG") != nullptr;
        static int last[4] = { -9, -9, -9, -9 };
        if (log && last[i] != hp * 1000 + hp_max) {
            last[i] = hp * 1000 + hp_max;
            fprintf(stdout, "Portrait: member %u hp %d / %d -> state %d (%s)\n", i, hp, hp_max, portrait_hp_state(hp, hp_max), idx >= 0 ? kPortraitStates[idx].name : "no portrait");
            fflush(stdout);
        }
    }
}

namespace {
    // A save slot on the Load Game / Save Game screens (ControllerPakSliders, a child widget of the list) draws its four party portraits as
    // WidgetBorg8 children: they show how hurt each member was when the game was saved, not how hurt the party is now. The slot holds the
    // party's CharSheets bit-packed in its gameState (QuestData::Save, savefiles.h): 100 bits of time, gold and timers, then each member's
    // sheet (SaveBits_CharSheetEffects, 1280 bits; Alaron's name and spells, 356 bits, follow his): the sheet's id (8), experience (48),
    // base stats (stamina 8, endurance 6, level 6, four of 5: 40) and the current ones (stamina 8, endurance 6, level 6, ...).
    // Hit points are endurance + stamina + level, the current ones capped at the base ones (Entity::getHPCurrent / getHPMax).
    // Returns the portrait's state for the slot's member, or -1 if `widget` isn't one of a slot's portraits.
    constexpr uint32_t kSlotSheetBits = 1280, kSlotAlaronBits = 356, kSlotFirstBit = 100;
    uint32_t slot_bits(uint8_t* rdram, gpr data, uint32_t pos, int n) {
        uint32_t v = 0;
        for (int k = 0; k < n; k++) v |= ((uint32_t)MEM_BU((pos + k) >> 3, data) >> ((pos + k) & 7) & 1u) << k;
        return v;
    }
    int saved_slot_state(uint8_t* rdram, gpr widget) {
        const gpr slider = MEM_W(0x44, widget);  // BaseWidget.parent
        if (!heap_pointer(slider)) return -1;
        int member = -1;
        for (int i = 0; i < 4; i++) {
            if ((uint32_t)MEM_W(0x9C + 4 * i, slider) == (uint32_t)widget) member = i;  // ControllerPakSliders::PartyPortraits
        }
        const gpr dat = member >= 0 ? MEM_W(0x84, slider) : 0;  // ::saveDat (a SaveDatPointers)
        const gpr state = heap_pointer(dat) ? MEM_W(0x10, dat) : 0;  // its gamestate
        if (!heap_pointer(state)) return -1;
        const uint32_t sheet = kSlotFirstBit + (member > 0 ? kSlotSheetBits + kSlotAlaronBits + (member - 1) * kSlotSheetBits : 0);
        const uint32_t base = sheet + 8 + 48, health = base + 40;
        const int hp_max = (int)(slot_bits(rdram, state, base, 8) + slot_bits(rdram, state, base + 8, 6) + slot_bits(rdram, state, base + 14, 6)) & 0xFF;
        int hp = (int)(slot_bits(rdram, state, health, 8) + slot_bits(rdram, state, health + 8, 6) + slot_bits(rdram, state, health + 14, 6));
        hp = std::min(hp, hp_max);
        static const bool log = std::getenv("AIDYN_PORTRAIT_LOG") != nullptr;
        if (log) { fprintf(stdout, "Portrait: save slot member %d hp %d / %d -> state %d\n", member, hp, hp_max, portrait_hp_state(hp, hp_max)); fflush(stdout); }
        return portrait_hp_state(hp, hp_max);
    }
}

// Before a Borg8 widget draws (WidgetBorg8::Render, a0 the widget; its picture +0x6C): a copy of a party portrait is changed to its member's state.
void portrait_states_widget(uint8_t* rdram, gpr widget) {
    const int forced = portrait_forced();
    if (forced == -2 || !heap_pointer(widget)) return;
    const gpr img = MEM_W(0x6C, widget);
    if (!heap_pointer(img) || MEM_HU(0x0A, img) * MEM_HU(0x0C, img) != 1600) return;
    const int saved = saved_slot_state(rdram, widget);
    if (saved >= 0) portrait_apply(rdram, img, forced, true, saved);
    else portrait_apply(rdram, img, forced, false, 0);
}

gpr tired_mark(uint8_t* rdram, recomp_context* ctx, gpr g, float x, float y, float w, float fx, float fy,
               uint32_t alpha = 255);  // below

namespace {
    constexpr gpr kHpColorSlot = (gpr)(int32_t)0x80F81780;  // getHPColor's Color32 out (scratch above the game's 15 MB)

    // A member's or fighter's life and stamina (sheet: its CharSheet), as the bars show them.
    struct Vitals {
        bool ok = false;
        uint32_t hp = 0, hp_max = 0, hp_rgb = 0;  // hp_rgb: getHPColor's, 0xRRGGBB00
        int stam = 0, stam_max = 0;
        float hpf = 0.0f, stf = 0.0f;              // each filled, 0 to 1
    };

    Vitals vitals_of(uint8_t* rdram, recomp_context* ctx, gpr sheet) {
        Vitals v;
        const gpr stats = heap_pointer(sheet) ? MEM_W(0x18, sheet) : 0;
        if (!heap_pointer(stats)) return v;
        v.hp = (uint32_t)call_game(rdram, ctx, Entity__getHPCurrent, (uint32_t)sheet);
        v.hp_max = (uint32_t)call_game(rdram, ctx, Entity__getHPMax, (uint32_t)sheet) & 0xFF;
        if (v.hp_max == 0) return v;
        call_game(rdram, ctx, getHPColor, (uint32_t)kHpColorSlot, (uint32_t)sheet);
        v.hp_rgb = (uint32_t)MEM_BU(0, kHpColorSlot) << 24 | (uint32_t)MEM_BU(1, kHpColorSlot) << 16 |
                   (uint32_t)MEM_BU(2, kHpColorSlot) << 8;
        v.stam = (int)(int32_t)call_game(rdram, ctx, CharStats__getModded, (uint32_t)stats, 5);  // STAT_STAM
        v.stam_max = std::max<int>(MEM_BU(5, stats), v.stam);  // Base[STAT_STAM]: its most
        v.hpf = std::clamp((float)v.hp / (float)v.hp_max, 0.0f, 1.0f);
        v.stf = v.stam_max > 0 ? std::clamp((float)v.stam / (float)v.stam_max, 0.0f, 1.0f) : 0.0f;
        v.ok = true;
        return v;
    }

    // The two bars, life (y hy0..hy1) over stamina (sy0..sy1), from x0 to x1, on a black backing pad_x, pad_y wider;
    // every alpha taken down to alpha of 255 (the field row's fade). Leaves the flat-colour state on.
    gpr bar_pair(uint8_t* rdram, gpr g, const Vitals& v, float x0, float x1, float hy0, float hy1, float sy0, float sy1,
                 float pad_x, float pad_y, uint32_t alpha, float hs, float vs) {
        auto a = [&](uint32_t rgb, uint32_t al) { return rgb | al * alpha / 255; };
        g = rect_state(rdram, g);
        g = rect(rdram, g, x0 - pad_x, hy0 - pad_y, x1 + pad_x, sy1 + pad_y, a(0, 0xB4), hs, vs);  // backing
        g = rect(rdram, g, x0, hy0, x1, hy1, a(0x26262600, 0xFF), hs, vs);
        if (v.hpf > 0.0f) g = rect(rdram, g, x0, hy0, x0 + (x1 - x0) * v.hpf, hy1, a(v.hp_rgb, 0xFF), hs, vs);
        g = rect(rdram, g, x0, sy0, x1, sy1, a(0x26262600, 0xFF), hs, vs);
        if (v.stf > 0.0f) g = rect(rdram, g, x0, sy0, x0 + (x1 - x0) * v.stf, sy1, a(0x4A9CFF00, 0xFF), hs, vs);
        return g;
    }

    bool tired_test() {
        static const bool test = std::getenv("AIDYN_TIRED_TEST") != nullptr;  // the mark on everyone, to look at it
        return test;
    }

    gpr column_bars(uint8_t* rdram, recomp_context* ctx, gpr g, gpr widget, gpr p) {
        const gpr combat = MEM_W(0, kCombatP);
        const int ent_index = MEM_BU(0x0A, p);  // cEntIndex
        if (!heap_pointer(combat) || ent_index >= 18) return g;
        const gpr ent = MEM_W(0x52D0 + 4 * ent_index, combat);
        const Vitals v = vitals_of(rdram, ctx, heap_pointer(ent) ? MEM_W(0x40, ent) : 0);
        if (!v.ok) return g;
        const float x = (int16_t)MEM_HU(kWidgetPosX, widget), y = (int16_t)MEM_HU(kWidgetPosX + 2, widget);
        const float w = MEM_HU(0x74, widget), h = MEM_HU(0x72, widget), fx = w / 23.0f, fy = h / 23.0f;
        const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
        g = bar_pair(rdram, g, v, x + 1.5f * fx, x + w - 1.5f * fx, y + h - 4.7f * fy, y + h - 2.6f * fy, y + h - 2.2f * fy,
                     y + h - 1.3f * fy, 0.6f * fx, 0.6f * fy, 255, hs, vs);
        if ((v.stam <= 0 || tired_test()) && v.hp > 0) {
            g = tired_mark(rdram, ctx, g, x, y, w, fx, fy);
        }
        return g;
    }
}

// WidgetBorg8Combat::Render(this, g, ...): this in a0, g in a1; returns g in v0. Only the outermost of nested renders
// (a portrait and its crossbones) sets the alignment.
extern "C" void aidyn_combat_widget_begin(uint8_t* rdram, recomp_context* ctx) {
    const int d = combat_depth++;
    if (d >= (int)std::size(combat_aligned)) {
        return;
    }
    combat_widget[d] = ctx->r4;
    combat_aligned[d] = d == 0 && hud_wide();
    if (combat_aligned[d]) {
        ctx->r5 = hud_begin(rdram, ctx->r5, combat_right(rdram, ctx->r4));
    }
}

extern "C" void aidyn_combat_widget_end(uint8_t* rdram, recomp_context* ctx) {
    const int d = --combat_depth;
    const gpr combat = MEM_W(0, kCombatP), portraits = MEM_W(0, kCombatPortraits);
    if (d == 0 && combat != 0 && portraits != 0 && MEM_W(0x7C, combat_widget[0]) != 0) {  // WidgetBorg8Combat visible
        const gpr widget = combat_widget[0];
        for (int i = 0; i < MEM_BU(0, kCombatPortraitCount); i++) {
            const gpr p = portraits + i * 0x18;
            if (MEM_W(0, p) == widget) {
                // Dead or fled (crossbones) keeps its frame but no bars, zZ or flash (CombatDrawHealthbar and FUN_80090634 skip
                // all but 2 and 3); its cEntIndex stays set, and a reinforcement put in that place takes the same index.
                const uint8_t slot_state = MEM_BU(0x0B, p);
                const bool in_fight = slot_state == 2 || slot_state == 3;
                if (redesigned_card() && MEM_HU(0x74, widget) != 0 && heap_pointer(MEM_W(0x6C, widget))) {  // (a spare slot has no picture)
                    gpr g = column_frame(rdram, ctx->r2, widget, p);
                    if (in_fight) g = column_bars(rdram, ctx, g, widget, p);
                    ctx->r2 = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6,
                                                      MEM_HU(kHres1, (gpr)gGfxManager), MEM_HU(kVres1, (gpr)gGfxManager));
                }
                // The fighter's spells beside its frame (#85), with or without the redrawn frames.
                if (in_fight && aidyn::settings::graphics().spell_effects && MEM_HU(0x74, widget) != 0 && heap_pointer(MEM_W(0x6C, widget))) {
                    ctx->r2 = column_effects(rdram, ctx, ctx->r2, widget, p);
                }
                if (in_fight && combat_targeted(rdram, combat, MEM_BU(0x0A, p))) {  // cEntIndex
                    const float x = (int16_t)MEM_HU(kWidgetPosX, widget), y = (int16_t)MEM_HU(kWidgetPosX + 2, widget);
                    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
                    gpr g = target_flash(rdram, ctx->r2, x, y, x + MEM_HU(0x74, widget), y + MEM_HU(0x72, widget), hs, vs);
                    // Back to the combat HUD's own state (its RSPFUNC6 at the start): the widgets after this one
                    // (the other portraits, and the pause menu's pages in combat) draw with it, and would come out
                    // in flat colour.
                    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                                MEM_HU(kVres1, (gpr)gGfxManager));
                    ctx->r2 = g;
                }
                break;
            }
        }
    }
    if (d >= 0 && d < (int)std::size(combat_aligned) && combat_aligned[d]) {
        ctx->r2 = hud_end(rdram, ctx->r2);
    }
    if (combat_depth < 0) {
        combat_depth = 0;
    }
}

extern "C" void aidyn_combat_radar_begin(uint8_t* rdram, recomp_context* ctx) {
    radar_aligned = hud_wide();
    if (radar_aligned) {
        ctx->r5 = hud_begin(rdram, ctx->r5, true);
    }
}

extern "C" void aidyn_combat_radar_end(uint8_t* rdram, recomp_context* ctx) {
    if (radar_aligned) {
        ctx->r2 = hud_end(rdram, ctx->r2);
        radar_aligned = false;
    }
}

// CombatDrawHealthbar: each bar is two DrawRectangle calls; g in s6 and the bar's x in s4 before them, g in v0 after.
extern "C" gpr aidyn_combat_bar_begin(uint8_t* rdram, gpr g, int x) {
    bar_aligned = hud_wide();
    return bar_aligned ? hud_begin(rdram, g, x >= 160) : g;
}

extern "C" gpr aidyn_combat_bar_end(uint8_t* rdram, gpr g) {
    if (bar_aligned) {
        bar_aligned = false;
        return hud_end(rdram, g);
    }
    return g;
}

// HD text widths. The game measures every letter's width from the original font sheet when it loads a face
// (Font::LoadFace, func_800AA474, through Font::SetupBorg8) and both draws that many columns of the letter's cell
// and advances by it. The original pixel font is wide and loosely spaced, so the HD pack's letters (tools/hdui/font.py)
// have their own proportions and these widths (src/game/font_widths.h, generated with them). aidyn.us.toml hooks
// LoadFace right after SetupBorg8 (s4 = the face's Borg8 index, s0 = its FontSubstruct, widths at +0x10) and the two
// font sheets (BORG8_MainFont 28, BORG8_SlimFont 29) get them, only when the letters in use were drawn for them: the
// pack they come from holds the id of these widths in aidyn-text-widths.txt. That is rechronicled-text (letters and
// buttons only, tools/hdui/text_pack.py, shipped with every release so it always matches) or else the HD UI pack
// (build_pack.py), whichever comes later in texture_packs (later packs win). Letters drawn for other widths (an older
// pack) or the original letters would be cut off or spread out, so the original widths stay.
#include "font_widths.h"
#include "packs.h"

namespace {
    bool hd_text() {
        static const bool on = [] {
            const auto& packs = aidyn::settings::graphics().texture_packs;
            for (auto name = packs.rbegin(); name != packs.rend(); ++name) {
                if (*name != "rechronicled-text" && *name != "hd-ui") {
                    continue;
                }
                const std::filesystem::path pack = aidyn::packs::find(*name);  // its folder or its .rtz
                if (pack.empty()) {
                    continue;
                }
                const std::string id = aidyn::packs::first_word(*name, aidyn::font::kPackMarker);
                if (id == aidyn::font::kWidthsId) {
                    return true;
                }
                fprintf(stderr, "HD text: %s was drawn for other letter widths (%s): the game keeps its own. "
                        "rechronicled-text from this release (or a newer hd-ui pack) gives the HD text its "
                        "spacing.\n", pack.string().c_str(), id.empty() ? "an older pack" : id.c_str());
                return false;
            }
            return false;
        }();
        return on;
    }
}

// The two faces are loaded once, when the game starts (App's init), and kept: their widths are remembered as loaded,
// so textures off (the pause menu's ReChronicled page) can give the original letters their original widths back.
namespace {
    struct FaceWidths {
        gpr sizes;
        std::vector<uint16_t> original;  // per kWidths entry
    };
    std::vector<FaceWidths> font_faces;

    void apply_font_widths(uint8_t* rdram) {
        const bool hd = hd_text() && aidyn::settings::graphics().textures;
        for (const FaceWidths& f : font_faces) {
            size_t k = 0;
            for (const auto& w : aidyn::font::kWidths) {
                MEM_H(w.cell * 2, f.sizes) = hd ? w.width : f.original[k];
                k++;
            }
        }
    }
}

extern "C" void aidyn_font_widths(uint8_t* rdram, uint32_t borg, gpr face) {
    if ((borg != 28 && borg != 29) || !hd_text()) {
        return;
    }
    FaceWidths f{ (gpr)(int32_t)MEM_W(0x10, face), {} };
    for (const auto& w : aidyn::font::kWidths) {
        f.original.push_back(MEM_HU(w.cell * 2, f.sizes));
    }
    font_faces.push_back(std::move(f));
    apply_font_widths(rdram);
}

// ---- Sound log (AIDYN_SFX_LOG) ----
// What the game asks to play: DCM::Add (every sound voice: footsteps, swings, hits, spells), PlayAudioSound (menu
// and dialogue sounds, by Borg12 index) and player_audiokey's per-frame check with the actor's proximity volume.
namespace {
bool sfx_log() {
    static const bool on = std::getenv("AIDYN_SFX_LOG") != nullptr;
    return on;
}
}

// Sound falloff. A character's animation sounds (footsteps, swings, hits: player_audiokey) take their volume from
// func_8004EB90: 1 - distance / 15 from the camera's aim (Sound_Volume_proximity), times 255, stored as a byte with
// no clamp. Past 15 units that is negative and the byte wraps round: 20 units away gives 171 of 255, loud. The game
// skips a sound at volume 0, so 15 units was meant as the edge; it went unnoticed while characters only moved within
// 30 units, but with them moving farther (draw_distance) distant footsteps were loud. Outside combat the volume is
// clamped to 0..1 right after the call, so they fade out at 15 units as intended; combat keeps the old behaviour
// (its sounds were all heard as they are).
// Below the horizon. Outdoors the sky is a gradient drawn row by row down to the horizon, and everything below it is
// filled with the last row's colour (RenderSky's DrawRectangle at 0x8001DD50), meant to meet the fogged distant
// ground. Where two pieces of ground or a cliff and the ground don't quite meet, that fill shows through: hairline
// gaps the N64's own anti-aliasing blended away at 320x240 show as light blue lines at high resolution, and a hole
// near the camera as a blue triangle. So the fill keeps the horizon colour only in a band just below the horizon
// (where the distant ground meets it) and fades over 12 rows to a quarter of it: gaps nearer the camera read as dark
// creases. The horizon row also goes to RT64's gap filler (Graphics__EndList, aidyn::set_gap_fill_horizon): below it
// any background showing is a hole, so wider ones are filled there (tools/patches/rt64-save-pictures.patch,
// GapFillCS.hlsl). AIDYN_SKY_FILL=rrggbb (testing) fills it all with one colour instead (magenta shows every gap),
// =off keeps the game's own;
// AIDYN_SKY_LOG=1 prints the horizon row and colour.
extern "C" void DrawRectangle(uint8_t* rdram, recomp_context* ctx);

int aidyn_sky_horizon = -1;

extern "C" void aidyn_sky_fill(uint8_t* rdram, recomp_context* ctx) {
    static const char* fill = std::getenv("AIDYN_SKY_FILL");
    static const bool log = std::getenv("AIDYN_SKY_LOG") != nullptr;
    const gpr sp = ctx->r29;  // DrawRectangle(gfx, x0, y0, x1, y1, r, g, b, a): y1 and the colour on the stack
    const uint32_t horizon[3] = { (uint32_t)MEM_W(0x14, sp) & 0xFF, (uint32_t)MEM_W(0x18, sp) & 0xFF,
                                  (uint32_t)MEM_W(0x1C, sp) & 0xFF };
    if (ctx->r6 == 0 && (horizon[0] | horizon[1] | horizon[2]) == 0) {
        return;  // the black full-screen fill (indoors, or no sky), not the horizon's (which starts at row 0 too when
                 // the camera looks down past it)
    }
    aidyn_sky_horizon = (int)ctx->r6;  // for the gap filler (Graphics__EndList hands it to RT64)
    if (log) {
        static int frames = 0;
        if (++frames % 60 == 0) {
            fprintf(stderr, "sky: horizon row %u colour %02X%02X%02X\n", (uint32_t)ctx->r6, horizon[0], horizon[1],
                    horizon[2]);
        }
    }
    auto colour = [&](float t) {  // t 0: the horizon's, 1: a quarter of it
        for (int c = 0; c < 3; c++) {
            MEM_W(0x14 + 4 * c, sp) = (uint32_t)std::lround(horizon[c] * (1.0f - 0.75f * t));
        }
    };
    if (fill != nullptr && std::strcmp(fill, "off") == 0) {
        return;  // the game's own fill, for comparing
    }
    if (fill != nullptr) {
        const uint32_t rgb = (uint32_t)std::strtoul(fill, nullptr, 16);
        MEM_W(0x14, sp) = (rgb >> 16) & 0xFF;
        MEM_W(0x18, sp) = (rgb >> 8) & 0xFF;
        MEM_W(0x1C, sp) = rgb & 0xFF;
        return;
    }
    constexpr int kBands = 6, kBandRows = 2;
    const int bottom = (int)MEM_W(0x10, sp);
    int y = (int)ctx->r6;
    uint32_t gfx = (uint32_t)ctx->r4;
    for (int k = 0; k < kBands && y + kBandRows < bottom; k++, y += kBandRows) {
        MEM_W(0x10, sp) = y + kBandRows;
        colour((k + 0.5f) / kBands);
        gfx = call_game(rdram, ctx, DrawRectangle, gfx, 0, (uint32_t)y, (uint32_t)ctx->r7);  // a3: x1 (320)
    }
    MEM_W(0x10, sp) = bottom;  // the game's own call: the rest, dark
    colour(1.0f);
    ctx->r4 = (int32_t)gfx;
    ctx->r6 = y;
}

// Lightning. In a storm RenderSky counts a timer up each frame, modulo 20, and when it comes round to 0 a flash may
// come (a chance of the storm's strength / 4): the whole screen white for a frame, the sky white, and a thunderclap.
// The N64 drew about 20 frames a second, so that was a chance about once a second; the port draws 60, so storms
// flashed three times as often (a player reported "the sky flashes a lot"). The timer now comes round to 0 every
// third time and starts again at 1 otherwise: a chance every 58 frames, about once a second again.
// AIDYN_STORM_LOG=1 logs each chance with the storm's strength; AIDYN_STORM_TEST=<0..1> holds a storm (testing).
extern "C" void aidyn_storm_timer(uint8_t* rdram, recomp_context* ctx) {
    static const bool log = std::getenv("AIDYN_STORM_LOG") != nullptr;
    static const char* test = std::getenv("AIDYN_STORM_TEST");  // testing: the storm's strength held at this
    static uint32_t rounds = 0;
    const gpr terrain = (gpr)MEM_W(0, (gpr)(int32_t)0x800E303C);  // TerrainPointer
    if (test != nullptr && terrain != 0) {
        write_f32(rdram, terrain + 0x10, (float)std::atof(test));
    }
    if ((ctx->r6 + 1) % 20 != 0) {
        return;
    }
    if (++rounds % 3 != 0) {
        ctx->r6 = 0;  // counted up to 1, not 0
        return;
    }
    if (log) {
        fprintf(stderr, "storm: a lightning chance, thunder %.3f\n", terrain != 0 ? read_f32(rdram, terrain + 0x10) : 0.0f);
    }
}

extern "C" void aidyn_sound_falloff(uint8_t* rdram, recomp_context* ctx) {
    if (MEM_BU(0, (gpr)(int32_t)0x800D80C8) == 2) {  // gGlobals.gameStateA: 2 = combat
        return;
    }
    ctx->f0.fl = std::clamp(ctx->f0.fl, 0.0f, 1.0f);
}

extern "C" void aidyn_sfx_key(uint8_t* rdram, recomp_context* ctx) {
    if (!sfx_log()) {
        return;
    }
    uint8_t prox = MEM_BU(0x68, ctx->r29);
    fprintf(stderr, "sfx key: actor %08X anim %u frame %u/%u prox %u\n", (uint32_t)ctx->r16, (uint32_t)ctx->r17,
            (uint32_t)ctx->r18, (uint32_t)ctx->r19, prox);
}

// Sound test (AIDYN_SOUND_TEST=<Borg12 index>, for exporting the game's music and sounds with AIDYN_AUDIO_DUMP): the
// title screen plays that Borg12 in place of its theme (load_intro_music hook), and nothing else gets a voice: the
// title's flying camera loads map areas whose own music and ambient sounds would otherwise mix in.
namespace {
    int sound_test_track() {
        static const int track = [] {
            const char* v = std::getenv("AIDYN_SOUND_TEST");
            return (v != nullptr && *v != '\0') ? (int)std::strtol(v, nullptr, 0) : -1;
        }();
        return track;
    }
}

extern "C" gpr aidyn_sound_test_track(gpr index) {
    const int track = sound_test_track();
    if (track < 0) {
        return index;
    }
    fprintf(stderr, "sound test: Borg12 %d (0x%X) in place of the title theme %u\n", track, track, (uint32_t)index);
    return (gpr)track;
}

// DCM::Add's entry; returns 1 to refuse the sound (the hook returns 0 from DCM::Add).
extern "C" int aidyn_sfx_dcm(uint8_t* rdram, recomp_context* ctx) {
    if (sfx_log()) {
        fprintf(stderr, "sfx dcm add: sub %08X vol %u pan %d\n", (uint32_t)ctx->r6, (uint32_t)(ctx->r7 & 0xFF),
                (int8_t)MEM_BU(0x10, ctx->r29));
    }
    if (sound_test_track() < 0) {
        return 0;
    }
    const gpr music = MEM_W(0, (gpr)(int32_t)0x800D809C);  // gGlobals.titleSplashVars.introMusic (Borg12Header*)
    const uint32_t mine = music != 0 ? (uint32_t)MEM_W(8, music) + 8 : 0;  // &header->dat->sub
    return (uint32_t)ctx->r6 != mine;
}

extern "C" void aidyn_sfx_play(uint8_t* rdram, recomp_context* ctx) {
    if (sfx_log()) {
        fprintf(stderr, "sfx play: borg12 %u\n", (uint32_t)ctx->r5);
    }
}

extern "C" void aidyn_sfx_attack_vol(uint8_t* rdram, recomp_context* ctx) {
    if (sfx_log()) {
        uint32_t bits = (uint32_t)MEM_W(0, (gpr)(int32_t)0x800DA0E0);  // gGlobals.VolSFX (gGlobals + 0x2058)
        float vol;
        memcpy(&vol, &bits, 4);
        fprintf(stderr, "sfx attack: actor %08X anim %u frame %u/%u vol8 %u VolSFX %.2f\n", (uint32_t)ctx->r18,
                (uint32_t)(ctx->r12 & 0xFFFF), (uint32_t)(ctx->r11 & 0xFFFF), (uint32_t)(ctx->r10 & 0xFFFF),
                (uint32_t)(ctx->r17 & 0xFF), vol);
    }
}

extern "C" void aidyn_sfx_attack_pick(uint8_t* rdram, recomp_context* ctx) {
    if (sfx_log()) {
        fprintf(stderr, "sfx attack match: actor %08X sound %u\n", (uint32_t)ctx->r18, (uint32_t)ctx->r2);
    }
}

// ---- Button prompts ----
// Controls card: while walking the field (gGlobals.gameStateA 1) or in combat (2), a see-through dark card at the left
// edge lists what the buttons do there (top left in the field; bottom left in combat, clear of the enemies' column).
// View (N64 C-left; keyboard J) shows and hides it in those two modes and isn't passed to the game there (it only
// cycled combat targets, which the stick and RT still do), nor is LB (N64 L: it only turns the pause menu's pages; in
// combat it was a second End turn; in the field it quicksaves, and a tap of RB asks for a quick load, #85, on the
// card's line with it); src/main/input.cpp, saved as settings.json
// graphics.controls_card. Page prompts: the pause pages' arrows (SliderArrowL / LR / R, told apart by their pixels,
// at the bottom of the page, and the one painted into the map page's background) get LB and RB at the ends they
// point to. Both are drawn at the end of the frame (Graphics__EndList) with their own
// render state, from the pictures in src/game/branding_images.h (tools/branding/make_branding.py, which also puts
// their full-resolution versions in the rechronicled pack).
namespace {
    constexpr uint32_t kGameStateA = 0x800D80C8;  // gGlobals.gameStateA (u8)

    int branding_index(const char* name) {
        return title_image(name);
    }

    // Texels from the left edge to the last column with any opaque texel.
    uint32_t ink_width(int index) {
        const auto& img = aidyn::branding::kImages[index];
        uint32_t w = 0;
        for (uint32_t y = 0; y < img.h; y++) {
            for (uint32_t x = 0; x < img.w; x++) {
                if (img.rgba16[y * img.w + x] & 1) {
                    w = std::max(w, x + 1);
                }
            }
        }
        // A keyboard twin's blank slots are part of it (a cap is drawn in each): to the last slot's end.
        for (const auto& k : aidyn::branding::kKeyed) {
            if (std::strcmp(k.name, img.name) == 0) {
                for (int n = 0; n < k.n; n++) w = std::max<uint32_t>(w, k.slots[n].x + k.slots[n].w);
            }
        }
        return w;
    }

    // One-cycle, filtered, blended; texture colour, texture alpha times the primitive colour's alpha.
    uint8_t prompt_alpha_now = 255;  // the last prompt_state's alpha: the key caps drawn into a picture's slots use it
    gpr prompt_state(uint8_t* rdram, gpr g, uint8_t alpha) {
        prompt_alpha_now = alpha;
        auto cmd = [&](uint32_t w0, uint32_t w1) { MEM_W(0, g) = (int32_t)w0; MEM_W(4, g) = (int32_t)w1; g += 8; };
        cmd(0xE7000000, 0);                  // gDPPipeSync
        cmd(0xE3000A01, 0x00000000);         // gDPSetCycleType(G_CYC_1CYCLE)
        cmd(0xE3000C00, 0x00000000);         // gDPSetTexturePersp(G_TP_NONE)
        cmd(0xE3001001, 0x00000000);         // gDPSetTextureLUT(G_TT_NONE)
        cmd(0xE3001201, 0x00002000);         // gDPSetTextureFilter(G_TF_BILERP)
        cmd(0xE2001E01, 0x00000000);         // gDPSetAlphaCompare(G_AC_NONE)
        cmd(0xE200001C, 0x00504240);         // gDPSetRenderMode(G_RM_XLU_SURF, G_RM_XLU_SURF2)
        cmd(0xFC119623, 0xFF2FFFFF);         // gDPSetCombineMode(G_CC_MODULATEIA_PRIM, G_CC_MODULATEIA_PRIM)
        cmd(0xFA000000, 0xFFFFFF00u | alpha); // gDPSetPrimColor(0, 0, 255, 255, 255, alpha)
        return g;
    }

    struct PageArrow {
        bool left, right;
        float x, y, w, h, scale;  // screen pixels; pixels per texel
        uint8_t alpha;
    };
    std::vector<PageArrow> page_arrows;  // drawn this frame (game thread)

    // Treasure hints: the treasure screen (a chest, sack or pile: WidgetBarter with invType 1) shows what A and B do
    // and how to switch lists, under its "Found: ... gold" line, like the inventory page's own "DETAILS [X]". The
    // screen is up while its title (BORG8_TitleTreasure) is drawn; the hints follow the title's place, scale and fade.
    // A takes the item from the treasure list and puts one back from the party's inventory: which list is active is
    // the barter widget's description pointer (+0x88) being its item list (+0x80); the widget is the one most
    // recently made (constructor func_8003CB68, aidyn.us.toml hook).
    struct TitleSeen {
        bool seen = false;
        bool shop = false;  // the barter title: a shop's (Buy) rather than treasure
        float x = 0, y = 0, sx = 0, sy = 0;  // screen pixels; pixels per texel
        uint8_t alpha = 0;
    };
    TitleSeen treasure_title;  // this frame (game thread)
    gpr barter_widget = 0;
    gpr treasure_taken = 0;  // the ItemInstance last taken on this Treasure screen (aidyn_treasure_taken, "Inventory page lists"), or 0
    bool barter_new = false;  // a WidgetBarter was made since a shop's list was last drawn: a shop (or a treasure screen) has just opened (#85)
    // A shop (the barter screen's invType 0; a treasure pile is invType 1, left as the game draws it): its two lists, Buy (the keeper's
    // stock, WidgetBarter itemWidget +0x80) and Sell (the party's, unk84 +0x84), are drawn by the port as one list with two tabs
    // (list_overlay, "Inventory page lists"). description +0x88 is the one the cursor is in. 0 when no shop is up.
    gpr shop_barter(uint8_t* rdram) {
        if (!aidyn::settings::graphics().tabbed_lists || MEM_BU(0, (gpr)(int32_t)0x800D9550) != 6) return 0;
        const gpr b = barter_widget;
        if (!heap_pointer(b) || MEM_BU(0x8C, b) != 0) return 0;
        if (!heap_pointer(MEM_W(0x80, b)) || !heap_pointer(MEM_W(0x84, b)) || !heap_pointer(MEM_W(0x88, b))) return 0;
        return b;
    }
    // A trainer (pause state 4; WidgetMenuSpells, the dollmenu's spells_widget +0x8C): two lists, the spells it teaches (SpellSkills[0] +0x7C) and
    // its skills (+0x80), selected +0x84 the one in front; the port draws them as one list with two tabs, like a shop's. 0 when none is up.
    gpr trainer_menu(uint8_t* rdram) {
        if (!aidyn::settings::graphics().tabbed_lists || MEM_BU(0, (gpr)(int32_t)0x800D9550) != 4) return 0;
        const gpr big = MEM_W(0, (gpr)(int32_t)0x800D9558);
        const gpr sub = heap_pointer(big) ? MEM_W(0x40, big) : 0;
        const gpr dm = heap_pointer(sub) ? MEM_W(4, sub) : 0;
        const gpr tw = heap_pointer(dm) ? MEM_W(0x8C, dm) : 0;
        if (!heap_pointer(tw) || !heap_pointer(MEM_W(0x7C, tw)) || !heap_pointer(MEM_W(0x80, tw))) return 0;
        return tw;
    }
    std::vector<std::pair<std::string, std::string>> trainer_card_facts;  // the trainer's costs, added to the card's lines while one is up
    int shop_card_price = -2;       // the Details card's price line while a shop list is up (-2: none); set by list_overlay
    bool shop_card_buying = true;
    bool list_frozen = false;       // a popup is over the shop's list: it takes no keys, pointer or clicks

    // Inventory page hints: the pause menu's inventory page (its background, PauseBGInventory, told by the texels of its
    // painted DETAILS) gets a row at its bottom left: what A does to the highlighted item (Equip, Unequip or Use, read
    // from the inventory list) and the D-pad switching the right-hand list (Inventory, Spells, Skills, Stats); and,
    // with more than one in the party, View and RT beside the portraits (previous / next member). After a battle the
    // page trains with experience instead: "Train [A]" and the lists inside the Train panel. The lists widget
    // (DollMenuLists) is the one most recently set up (func_80030C50, aidyn.us.toml hook): menus[4] +0x7C, menuIndex
    // +0x90, menuCount +0x92, invMenu +0x94, expCost +0xA8 (only after a battle). An inventory list's highlighted row:
    // scrollMenu +0x80 -> substruct +0x40 -> items +0x18, highlight +0x1E, numChoices +0x20; a row (SMIItem): item ID
    // +0x5E, the portrait of whoever has it equipped +0x84; the item's type is the ID's upper byte (itemIDList.h).
    TitleSeen inventory_page;  // the page's texel (0, 0) on screen, this frame
    gpr doll_lists = 0;
    gpr draw_details_card(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& page, gpr list);  // "Details card", below
    gpr inventory_highlighted_item(uint8_t* rdram, gpr list);
    gpr draw_spell_card(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& page, gpr list);
    gpr draw_skill_card(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& page, gpr list);
    gpr draw_details_state(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& page, bool on, int sort_mode);
    gpr list_overlay(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& page, int kind, gpr list, uint32_t keys, gpr shop = 0, gpr trainer = 0);  // "Inventory page lists", below
    // After a battle (gGlobals.pauseMenuState 5, the Train panel over the page's left side): the port's lists are drawn at the right as in the pause
    // menu, but there is no Details card (the panel is where the doll goes) and X is the game's own.
    bool post_battle_ui = false;
    gpr stats_page_after_battle(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o, gpr lists);  // below, with the Character page's pieces
    bool after_battle(uint8_t* rdram, gpr lists) {
        return heap_pointer(lists) && MEM_BU(0, (gpr)(int32_t)0x800D9550) == 5 && MEM_W(0xA8, lists) != 0;
    }
    // The Treasure screen (a chest, or what a fight dropped; gGlobals.pauseMenuState 6 with a WidgetBarter whose invType +0x8C is not 0): the loot is
    // a list in the panel at the left, the party's is the Inventory page's own list (barter +0x84 is that page's list) at the right. This is the
    // party's list, or 0 when no treasure is up.
    bool treasure_ui = false;       // the port's list is being drawn for it (no Details card, no page words: left / right switch lists)
    bool list_inactive = false;     // the list is drawn but the cursor is in the other one (the loot): no wash, no violet
    gpr treasure_party_list(uint8_t* rdram, gpr lists) {
        if (!aidyn::settings::graphics().tabbed_lists || !heap_pointer(lists) || !heap_pointer(barter_widget)) return 0;
        if (MEM_BU(0, (gpr)(int32_t)0x800D9550) != 6 || MEM_BU(0x8C, barter_widget) == 0) return 0;
        const gpr inv = MEM_W(0x94, lists), party = MEM_W(0x84, barter_widget);
        if (!heap_pointer(inv) || party != inv) return 0;
        return inv;
    }
    gpr bestiary_ui(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o);  // "Bestiary", below
    bool bestiary_wants_journal_unchosen(gpr widget);
    bool bestiary_page_open();
    // The Character page's attributes row: Up from the list's first row moves onto it, left / right choose an attribute, A trains it (the
    // experience the game keeps for training, CharExp +8, the cost the game's own: get_stat_train_price) after a confirm, Down goes back.
    struct CharUi {
        bool strip = false;
        int stat = 0;           // 0..5: Int, Wil, Dex, End, Str, Sta
        int confirm = -1;       // the attribute waiting for its confirming A
        std::string msg;        // what was refused, for a while
        int msg_frames = 0;
        uint32_t keys = 0;      // the buttons the row keeps for itself (swallowed from the game) while it is chosen
    } chr_ui;
    gpr hide_list_a = 0, hide_list_b = 0, hide_list_c = 0;  // the game's own inventory / spells / skills lists (scroll menu widgets) while the port draws them
    int hide_list_ttl = 0;
    void card_icons_free(uint8_t* rdram, recomp_context* ctx);
    bool card_icons_empty();
    int card_icon_idle = 0;  // frames since an icon was last asked for

    // Combat menu hints. In combat the items (Y) and spells and skills (X) are menus held open: the game keeps one
    // while its button is held (combat_control_case_0x16 / 0x17) and, when it is let go, uses the highlighted entry
    // (the menu's destructor calls its A function); A itself does nothing there. So under the box: "Choose" (D-pad or
    // stick) and "Release to use [Y]" or "[X]". The menu is gCombatCVertMenu (0x800E3170); a real list, not the "No
    // potions..." message stored there too, is the one Combat_menu_C_Up / combat_menu_C_down just made (aidyn.us.toml
    // hooks where they store it). Its place is the widget's: posX +0x60, posY +0x62, width +0x74, height +0x72.
    gpr combat_menu = 0;
    int combat_menu_kind = 0;  // 1 items (Y), 0 spells and skills (X)
    struct { bool seen; int x, y, w, h; } combat_menu_box{};
    struct { bool seen; int x, y, w, h; } spell_info_box{};  // the held menu's box this frame, for draw_spell_info

    bool heap_pointer(gpr p) {
        const uint32_t u = (uint32_t)p;
        return u >= 0x80000400u && u < 0x80E6A000u && (u & 3) == 0;
    }

    // The A hint for the inventory list's highlighted item, or -1 (nothing A does to it: misc and key items).
    int inventory_a_hint(uint8_t* rdram, gpr list) {
        const gpr menu = MEM_W(0x80, list);
        if (!heap_pointer(menu)) return -1;
        const gpr sub = MEM_W(0x40, menu);
        if (!heap_pointer(sub)) return -1;
        const gpr items = MEM_W(0x18, sub);
        const uint32_t highlight = MEM_HU(0x1E, sub), count = MEM_HU(0x20, sub);
        if (!heap_pointer(items) || highlight >= count) return -1;
        const gpr row = MEM_W(4 * highlight, items);
        if (!heap_pointer(row)) return -1;
        if (MEM_W(0x84, row) != 0) return branding_index("hint_unequip");
        switch (MEM_HU(0x5E, row) >> 8) {
            case 16: return branding_index("hint_use");  // DB_POTION
            case 5: case 6: case 7: case 9: case 10: case 11: case 12: case 13: case 14: case 15: case 17: case 19:
                return branding_index("hint_equip");      // armour, shield, weapon, gear, scroll, amulet
            default: return -1;
        }
    }

    // Draws a row of hint pictures from page texel (x, y), 6 texels apart; returns the screen x after it.
    // A picture stretched over a rectangle of a page's texels (the page at origin: its screen pixels and pixels a texel).
    gpr page_pic(uint8_t* rdram, gpr g, const TitleSeen& o, int image, float x0, float y0, float x1, float y1) {
        if (image < 0) return g;
        const auto& img = aidyn::branding::kImages[image];
        const float px0 = std::round(o.x + x0 * o.sx), py0 = std::round(o.y + y0 * o.sy), px1 = std::round(o.x + x1 * o.sx), py1 = std::round(o.y + y1 * o.sy);
        return draw_rgba16(rdram, g, (size_t)image, px0, py0, (px1 - px0) / (float)img.w, (py1 - py0) / (float)img.h);
    }

    gpr draw_hint_row(uint8_t* rdram, gpr g, const TitleSeen& origin, const int* row, int n, float x, float y,
                      bool centred, bool plate = false) {
        float width = 0.0f;
        for (int k = 0; k < n; k++) width += row[k] < 0 ? 0.0f : ink_width(row[k]) * kPromptScale + 6.0f;
        if (centred) x -= (width - 6.0f) / 2.0f;
        if (plate && width > 0.0f) {  // Codex's hint plate behind the prompts: 8 texel caps, the plain middle stretched (v2)
            const float x0 = x - 5.0f, x1 = x + width - 6.0f + 5.0f, y0 = y - 1.5f, y1 = y0 + 12.0f;
            g = prompt_state(rdram, g, origin.alpha);
            g = page_pic(rdram, g, origin, branding_index("mc_hint_l"), x0, y0, x0 + 8.0f, y1);
            g = page_pic(rdram, g, origin, branding_index("mc_hint_m"), x0 + 8.0f, y0, x1 - 8.0f, y1);
            g = page_pic(rdram, g, origin, branding_index("mc_hint_r"), x1 - 8.0f, y0, x1, y1);
        }
        g = prompt_state(rdram, g, origin.alpha);
        for (int k = 0; k < n; k++) {
            if (row[k] < 0) continue;
            g = draw_prompt(rdram, g, row[k], origin.x + x * origin.sx, origin.y + y * origin.sy, origin.sx, origin.sy);
            x += ink_width(row[k]) * kPromptScale + 6.0f;
        }
        return g;
    }

    struct Card {
        const char* rows[9];
        bool bottom;
    };
    const Card kFieldCard = { { "ctl_walk", "ctl_camera", "ctl_talk", "ctl_party", "ctl_sneak", "ctl_ff", "ctl_quicksave",
                              "ctl_menu", nullptr },
                              false };
    const Card kCombatCard = { { "ctl_move", "ctl_attack", "ctl_magic", "ctl_endturn", "ctl_combatcam", "ctl_ff",
                                 "ctl_hide", nullptr }, true };

    gpr draw_card(uint8_t* rdram, gpr g, const Card& card) {
        constexpr float kMargin = 6.0f, kPad = 2.0f, kMessagePortraitX = 25.0f, kMessageTop = 178.0f;
        int rows[9], n = 0;
        uint32_t width = 0, height = 0;
        for (const char* name : card.rows) {
            if (name == nullptr) {
                break;
            }
            const int i = branding_index(name);
            if (i < 0) {
                continue;
            }
            rows[n++] = i;
            width = std::max(width, ink_width(i));
            height += aidyn::branding::kImages[i].h;
        }
        const int panel = branding_index("ctl_panel");
        if (n == 0 || panel < 0) {
            return g;
        }
        const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
        const bool right = card.bottom && card_right();
        // On the right (AIDYN_CARD_RIGHT): above the radar (its ring centred at x 274, y 199, about 37 across), against
        // the picture's right edge.
        const float x0 = right ? 320.0f - kMargin - width - 2 * kPad : kMargin;
        float y0 = right ? 199.0f - 19.0f - 3.0f - height - 2 * kPad
                 : card.bottom ? 240.0f - kMargin - height - 2 * kPad : kMargin;
        // Combat's message box (centred, its portrait from x 25 to y 179 of the middle 4:3) leaves the bottom left
        // corner free on a wide picture only; on a narrower one the card goes above the box.
        const float room = kMessagePortraitX + picture_extra() + message_shift();
        if (card.bottom && !right && x0 + width + 2 * kPad + 3.0f > room) {
            y0 = kMessageTop - 3.0f - height - 2 * kPad;
        }
        const auto& p = aidyn::branding::kImages[panel];
        if (card.bottom && !right) {
            combat_card_top = y0;  // the combat log goes above it
        }
        (void)p;  // no backing (spitzdano): the rows' letters have their own dark edge
        g = hud_begin(rdram, g, right);
        g = prompt_state(rdram, g, 255);
        float y = y0 + kPad;
        for (int k = 0; k < n; k++) {
            g = draw_rgba16(rdram, g, rows[k], (x0 + kPad) * hs, y * vs, hs, vs);
            y += aidyn::branding::kImages[rows[k]].h;
        }
        return hud_end(rdram, g);
    }

    int play_mode(uint8_t* rdram) {
        const uint8_t state = MEM_BU(0, (gpr)(int32_t)kGameStateA);
        static const bool log = std::getenv("AIDYN_MODE_LOG") != nullptr;
        static uint8_t last = 0xFF;
        if (log && state != last) {
            fprintf(stderr, "game state %u\n", state);
            last = state;
        }
        return state == 1 ? 1 : state == 2 ? 2 : 0;
    }
}

// N64BorgImageDraw's entry: note a pause page arrow (a1 the image, a2/a3 x/y, sp+0x10.. xOff yOff h v xScale yScale r
// g b a).
// The map page's arrow is painted into its background (PauseBGMap, 320x240 CI8: a left arrow at texels 142..177,
// 196..203, told by those texels): noted at that place when the visible part of the picture includes it.
// The journal (Camp > Journal on the map page) is a book over the map page, whose painted arrow is still drawn under
// it: told by its own background (JournalBG, 320x240 CI8, the FNV hash of its rows 100..103), so that arrow gets no LB.
static bool journal_frame = false;
// The journal's book (the Help book too: a conversation drawn on the same page) was drawn in the last few frames.
static int book_frames = 0;
// The map page's and the journal's texel (0, 0) on screen, scale and fade, this frame (their button hints, #11).
// ---- World map pieces ----
// The map page's land (#26): 18 grey drawings, one per region whose map the party has found, that the game tints brown
// (WidgetMenuWorldMap::ShowMap: SetColor(130, 80, 80)). The redrawn art pack paints them in colour, in place on the
// painted page (tools/hdui/map_pieces.py; it lists MapPieces in the pack's aidyn-pages.txt): while that pack is on,
// they're drawn untinted. Hooked at WidgetMenuWorldMap::Tick's entry (a0 the page: its pieces +0x8C, 8 bytes each,
// the WidgetBorg8 first; their count +0x90; a widget's colour at +0x58), every frame the page shows, so F2 brings the
// game's own tint back at once.
extern "C" void aidyn_world_map_tick(uint8_t* rdram, recomp_context* ctx) {
    static const bool painted = [] {
        std::vector<uint8_t> bytes;
        return aidyn::packs::read("rechronicled-art", "aidyn-pages.txt", bytes) &&
               std::string(bytes.begin(), bytes.end()).find("MapPieces") != std::string::npos;
    }();
    const gpr map = ctx->r4;
    // Where you are (#83): the game puts the marker (+0x88, a 9x9 star) at the overworld cell's own place only
    // (WidgetMenuWorldMap::Init: x 35 + (mapShort1 - 1) * 6.15, y 29 + (mapShort2 - 4) * 6.68), so it jumps a cell
    // at a time and shows the same spot wherever you are in it. It is moved here by the party's place in the cell
    // (the player's position over mapCellSize: x and z run from 0 to the cell's size in it, ZoneEngine's cell change), at most half a cell either side
    // of the game's, so it stays inside the cell the game shows. The world's +x is the map's right and +z its down.
    if (heap_pointer(map) && heap_pointer(MEM_W(0x88, map))) {
        const gpr marker = MEM_W(0x88, map);
        const int c1 = MEM_H(0, (gpr)(int32_t)0x800D83FA), c2 = MEM_H(0, (gpr)(int32_t)0x800D83FC);  // mapShort1, mapShort2
        const float cw = read_f32(rdram, (gpr)(int32_t)0x800D8404), ch = read_f32(rdram, (gpr)(int32_t)0x800D8408);  // mapCellSize
        const gpr player = MEM_W(0, (gpr)(int32_t)0x800D8130);  // gGlobals.playerCharStruct.playerDat: its collision.pos +0x68
        const float px = heap_pointer(player) ? read_f32(rdram, player + 0x68) : 0.0f, pz = heap_pointer(player) ? read_f32(rdram, player + 0x70) : 0.0f;
        if (heap_pointer(player) && cw > 1.0f && ch > 1.0f) {
            const float fx = std::clamp(px / cw, 0.0f, 1.0f), fz = std::clamp(pz / ch, 0.0f, 1.0f);
            const float x = 35.0f + ((float)(c1 - 1) + fx - 0.5f) * 6.15f, y = 29.0f + ((float)(c2 - 4) + fz - 0.5f) * 6.68f;
            static const bool log = std::getenv("AIDYN_MAP_LOG") != nullptr;
            static int last_x = -1, last_y = -1;
            const int ix = (int)std::lround(x), iy = (int)std::lround(y);
            if (log && (ix != last_x || iy != last_y)) {
                fprintf(stdout, "Map marker: cell %d,%d (game's %d,%d), in it %.0f,%.0f of %.0f,%.0f -> %d,%d; camera looks %.2f,%.2f\n", c1, c2,
                        (int)MEM_H(0x60, marker), (int)MEM_H(0x62, marker), px, pz, cw, ch, ix, iy,
                        read_f32(rdram, (gpr)(int32_t)0x800D82CC), read_f32(rdram, (gpr)(int32_t)0x800D82D0));
                last_x = ix;
                last_y = iy;
            }
            MEM_H(0x60, marker) = (int16_t)ix;
            MEM_H(0x62, marker) = (int16_t)iy;
        }
    }
    const gpr pieces = heap_pointer(map) ? MEM_W(0x8C, map) : 0;
    if (!heap_pointer(pieces)) {
        return;
    }
    const bool on = painted && redesigned_card();
    const uint32_t count = std::min<uint32_t>(MEM_HU(0x90, map), 32);
    for (uint32_t i = 0; i < count; i++) {
        const gpr img = MEM_W(8 * i, pieces);
        if (heap_pointer(img)) {
            MEM_B(0x58, img) = (int8_t)(on ? 255 : 130);
            MEM_B(0x59, img) = (int8_t)(on ? 255 : 80);
            MEM_B(0x5A, img) = (int8_t)(on ? 255 : 80);
        }
    }
}

static TitleSeen map_page, journal_page;

// A 320x240 page's texel (0, 0) on screen, scale and fade, from N64BorgImageDraw's arguments.
static TitleSeen page_origin(uint8_t* rdram, recomp_context* ctx) {
    const gpr sp = ctx->r29;
    const float hs = read_f32(rdram, (gpr)(int32_t)0x800E49A0), vs = read_f32(rdram, (gpr)(int32_t)0x800E49A4);
    float x, y;
    uint32_t bits = (uint32_t)ctx->r6;
    std::memcpy(&x, &bits, 4);
    bits = (uint32_t)ctx->r7;
    std::memcpy(&y, &bits, 4);
    const float xs = read_f32(rdram, sp + 0x20), ys = read_f32(rdram, sp + 0x24);
    TitleSeen o;
    o.seen = true;
    o.x = (x - (float)(int)MEM_HU(0x12, sp) * xs) * hs;
    o.y = (y - (float)(int)MEM_HU(0x16, sp) * ys) * vs;
    o.sx = xs * hs;
    o.sy = ys * vs;
    o.alpha = MEM_BU(0x37, sp);
    return o;
}

static void note_journal(uint8_t* rdram, recomp_context* ctx, gpr img) {
    const gpr pixels = MEM_W(0x14, img);
    uint64_t hash = 0xCBF29CE484222325ULL;
    for (uint32_t i = 100 * 320; i < 104 * 320; i++) {
        hash = (hash ^ MEM_BU(i, pixels)) * 0x100000001B3ULL;
    }
    if (hash == 0x5E583A6EAD9F819CULL) {
        journal_frame = true;
        if (!journal_page.seen) {
            journal_page = page_origin(rdram, ctx);  // the first (whole) draw: the game redraws strips of it after
        }
    }
}

static void note_map_page_arrow(uint8_t* rdram, recomp_context* ctx, gpr img) {
    constexpr uint32_t kX = 142, kY = 196, kW = 36, kH = 8;
    const gpr pixels = MEM_W(0x14, img);
    uint64_t hash = 0xCBF29CE484222325ULL;
    for (uint32_t y = kY; y < kY + kH; y++) {
        for (uint32_t x = kX; x < kX + kW; x++) {
            hash = (hash ^ MEM_BU(y * 320 + x, pixels)) * 0x100000001B3ULL;
        }
    }
    const gpr sp = ctx->r29;
    const uint32_t xoff = MEM_HU(0x12, sp), yoff = MEM_HU(0x16, sp), h = MEM_HU(0x1A, sp), v = MEM_HU(0x1E, sp);
    if (hash != 0x0D50127AE284254EULL || xoff > kX || h < kX + kW || yoff > kY || v < kY + kH) {
        return;
    }
    const float hs = read_f32(rdram, (gpr)(int32_t)0x800E49A0), vs = read_f32(rdram, (gpr)(int32_t)0x800E49A4);
    float x, y;
    uint32_t bits = (uint32_t)ctx->r6;
    std::memcpy(&x, &bits, 4);
    bits = (uint32_t)ctx->r7;
    std::memcpy(&y, &bits, 4);
    const float xs = read_f32(rdram, sp + 0x20), ys = read_f32(rdram, sp + 0x24);
    PageArrow a{};
    a.left = true;
    a.x = (x + (float)(int)(kX - xoff) * xs) * hs;
    a.y = (y + (float)(int)(kY - yoff) * ys) * vs;
    a.w = kW * xs * hs;
    a.h = kH * ys * vs;
    a.scale = xs * hs;
    a.alpha = MEM_BU(0x37, sp);
    if (a.alpha != 0 && page_arrows.size() < 8) {
        page_arrows.push_back(a);
    }
    map_page = page_origin(rdram, ctx);
}

void note_treasure_title(uint8_t* rdram, recomp_context* ctx, gpr img) {
    const gpr pixels = MEM_W(0x14, img);
    uint64_t hash = 0xCBF29CE484222325ULL;
    for (uint32_t i = 0; i < 84 * 17; i++) {
        hash = (hash ^ MEM_BU(i, pixels)) * 0x100000001B3ULL;
    }
    if (hash != 0xB8766FCFAC94A81BULL) {  // BORG8_TitleTreasure (CI8, 84x17)
        return;
    }
    treasure_title.shop = false;
    const gpr sp = ctx->r29;
    const float hs = read_f32(rdram, (gpr)(int32_t)0x800E49A0), vs = read_f32(rdram, (gpr)(int32_t)0x800E49A4);
    float x, y;
    uint32_t bits = (uint32_t)ctx->r6;
    std::memcpy(&x, &bits, 4);
    bits = (uint32_t)ctx->r7;
    std::memcpy(&y, &bits, 4);
    treasure_title.seen = true;
    treasure_title.x = x * hs;
    treasure_title.y = y * vs;
    treasure_title.sx = read_f32(rdram, sp + 0x20) * hs;
    treasure_title.sy = read_f32(rdram, sp + 0x24) * vs;
    treasure_title.alpha = MEM_BU(0x37, sp);
}

// PauseBGInventory being drawn (CI8 320x240, told by its painted DETAILS, texels 242..274 x 211..217): the page's
// texel (0, 0) on screen, its scale and fade.
void note_inventory_page(uint8_t* rdram, recomp_context* ctx, gpr img) {
    constexpr uint32_t kX = 242, kY = 211, kW = 33, kH = 7;
    // The picture's pixels once it has been told by its word: a page sliding in from the Menu page shows its left part first, which does not
    // include the word (a page sliding in from the map shows its right part first, which does). The same pixels are the same page.
    static gpr known_pixels = 0;
    const gpr sp = ctx->r29;
    const uint32_t xoff = MEM_HU(0x12, sp), yoff = MEM_HU(0x16, sp), h = MEM_HU(0x1A, sp), v = MEM_HU(0x1E, sp);
    const gpr pixels = MEM_W(0x14, img);
    if (xoff > kX || h < kX + kW || yoff > kY || v < kY + kH) {
        if (known_pixels == 0 || pixels != known_pixels) {
            return;  // only the part of the picture with the word in it identifies it
        }
    } else {
        uint64_t hash = 0xCBF29CE484222325ULL;
        for (uint32_t y = kY; y < kY + kH; y++) {
            for (uint32_t x = kX; x < kX + kW; x++) {
                hash = (hash ^ MEM_BU(y * 320 + x, pixels)) * 0x100000001B3ULL;
            }
        }
        if (hash != 0x2E5ED04143174A58ULL) {
            if (pixels == known_pixels) known_pixels = 0;  // (something else is in that place now)
            return;
        }
        known_pixels = pixels;
    }
    const float hs = read_f32(rdram, (gpr)(int32_t)0x800E49A0), vs = read_f32(rdram, (gpr)(int32_t)0x800E49A4);
    float x, y;
    uint32_t bits = (uint32_t)ctx->r6;
    std::memcpy(&x, &bits, 4);
    bits = (uint32_t)ctx->r7;
    std::memcpy(&y, &bits, 4);
    const float xs = read_f32(rdram, sp + 0x20), ys = read_f32(rdram, sp + 0x24);
    inventory_page.seen = true;
    inventory_page.x = (x - (float)(int)xoff * xs) * hs;
    inventory_page.y = (y - (float)(int)yoff * ys) * vs;
    inventory_page.sx = xs * hs;
    inventory_page.sy = ys * vs;
    inventory_page.alpha = MEM_BU(0x37, sp);
}

// Combat_menu_C_Up / combat_menu_C_down: 0 at their entry, then the list they made (v0) as they store it in
// gCombatCVertMenu (the "No potions..." path never stores one, so its message gets no hints).
extern "C" void aidyn_combat_menu_made(gpr menu, int items) {
    combat_menu = menu;
    combat_menu_kind = items;
}

// Combat_RenderCVertMenu's entry: the held menu is drawn this frame. Its own place says nothing (0 by 0): the box
// is the menu's nine frame pieces (WidgetChoiceDia: WidgetBorg8 pointers +0x80..+0xA0, each placed on screen), their
// union; failing those, its scroll list (+0x7C: posX +0x60, posY +0x62, boundX1 +0x66, boundY1 +0x6A).
extern gpr combat_menu_last;  // "Pop-ups in the parchment style": the held menu, kept while it fades out
extern "C" void aidyn_combat_menu_drawn(uint8_t* rdram) {
    const gpr menu = MEM_W(0, (gpr)(int32_t)0x800E3170);
    if (heap_pointer(menu)) combat_menu_last = menu;
    if (menu == 0 || menu != combat_menu) {
        return;
    }
    int x0 = 10000, y0 = 10000, x1 = -10000, y1 = -10000;
    for (int k = 0; k < 9; k++) {
        const gpr piece = MEM_W(0x80 + 4 * k, menu);
        if (!heap_pointer(piece)) continue;
        const int px = (int16_t)MEM_HU(0x60, piece), py = (int16_t)MEM_HU(0x62, piece);
        const int pw = MEM_HU(0x74, piece), ph = MEM_HU(0x72, piece);
        if (pw == 0 || ph == 0) continue;
        x0 = std::min(x0, px); y0 = std::min(y0, py); x1 = std::max(x1, px + pw); y1 = std::max(y1, py + ph);
    }
    const gpr list = MEM_W(0x7C, menu);
    if (x1 <= x0 && heap_pointer(list)) {
        x0 = (int16_t)MEM_HU(0x60, list); y0 = (int16_t)MEM_HU(0x62, list);
        x1 = (int16_t)MEM_HU(0x66, list); y1 = (int16_t)MEM_HU(0x6A, list);
    }
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    combat_menu_box = { true, x0, y0, x1 - x0, y1 - y0 };
    combat_menu_open = true;
    spell_info_box = { true, x0, y0, x1 - x0, y1 - y0 };
    static const bool log = std::getenv("AIDYN_HINT_LOG") != nullptr;
    static int last[4] = {};
    const int now[4] = { x0, y0, x1 - x0, y1 - y0 };
    if (log && std::memcmp(now, last, sizeof(now)) != 0) {
        fprintf(stderr, "combat menu (%s): box x %d y %d w %d h %d; list", combat_menu_kind ? "items" : "spells", now[0],
                now[1], now[2], now[3]);
        if (heap_pointer(list)) {
            fprintf(stderr, " x %d y %d to %d %d", (int16_t)MEM_HU(0x60, list), (int16_t)MEM_HU(0x62, list),
                    (int16_t)MEM_HU(0x66, list), (int16_t)MEM_HU(0x6A, list));
        }
        fprintf(stderr, "\n");
        std::memcpy(last, now, sizeof(now));
    }
}

// Aiming marker. Aiming a bow or a thrown weapon (combat state 18) or an area spell (11), the stick moves a marker on
// the ground (gCombatP->SpellMarkerPos) and whoever stands within 1 unit of it is the target. Its step (func_8008465C,
// FUN_8008dcfc in the decomp: the stick's direction scaled by 0.8, once a frame, however far the stick is pushed) was
// paced for the N64's combat at about 20 frames a second; at 60 it crossed a target in two or three frames.
// aidyn.us.toml hooks the function's entry (the controller sample, a0) and its Vec2Scale call (the step, a1): a third
// of it, times how far the stick is pushed (at least a fifth), so a light push aims finely. In state 18 the D-pad's
// left / right also jump to the previous / next target, as C-left / C-right do there (combat_control_case_0x12,
// func_80084BA0, a0 = the sample, pressed at +8; RT is C-right, and View, the C-left, doesn't reach the game in
// combat).
namespace {
    gpr marker_input = 0;
}

extern "C" void aidyn_marker_input(gpr cont) {
    marker_input = cont;
}

extern "C" uint32_t aidyn_marker_step(uint8_t* rdram, uint32_t step_bits) {
    float step;
    std::memcpy(&step, &step_bits, 4);
    float push = 1.0f;
    if (heap_pointer(marker_input)) {
        const float x = read_f32(rdram, marker_input), y = read_f32(rdram, marker_input + 4);  // joy_x, joy_y
        push = std::clamp(std::sqrt(x * x + y * y), 0.2f, 1.0f);
    }
    step *= push / 3.0f;
    std::memcpy(&step_bits, &step, 4);
    return step_bits;
}

extern "C" void aidyn_ranged_dpad(uint8_t* rdram, gpr cont) {
    uint32_t pressed = (uint32_t)MEM_W(8, cont);
    if (pressed & 0x0200) pressed |= 0x0002;  // D-left: C-left
    if (pressed & 0x0100) pressed |= 0x0001;  // D-right: C-right
    MEM_W(8, cont) = (int32_t)pressed;
}

// DollMenuLists::InitMenu (func_80030C50; a0 = this): the inventory page's lists, just set up.
extern "C" void aidyn_doll_lists(gpr lists) {
    doll_lists = lists;
}

// WidgetBarter's constructor (func_8003CB68; s2 = this): the treasure or shop screen just made.
extern "C" void aidyn_barter_made(gpr widget) {
    barter_widget = widget;
    barter_new = true;
    treasure_taken = 0;  // (a new screen: nothing taken on it yet)
}

// A shop's title (BORG8_TitleBuy, CI8 33x17) over the same panel: the barter hints as a shop's. Placed like the
// treasure title (centred on x 90, its bottom at y 85), so the row is laid out from the treasure title's place.
void note_shop_title(uint8_t* rdram, recomp_context* ctx, gpr img) {
    const gpr pixels = MEM_W(0x14, img);
    uint64_t hash = 0xCBF29CE484222325ULL;
    for (uint32_t i = 0; i < 33 * 17; i++) {
        hash = (hash ^ MEM_BU(i, pixels)) * 0x100000001B3ULL;
    }
    if (hash != 0x79F2EBA0EF7D2C2AULL) {
        return;
    }
    const gpr sp = ctx->r29;
    const float hs = read_f32(rdram, (gpr)(int32_t)0x800E49A0), vs = read_f32(rdram, (gpr)(int32_t)0x800E49A4);
    float x, y;
    uint32_t bits = (uint32_t)ctx->r6;
    std::memcpy(&x, &bits, 4);
    bits = (uint32_t)ctx->r7;
    std::memcpy(&y, &bits, 4);
    const float sx = read_f32(rdram, sp + 0x20) * hs;
    treasure_title.seen = true;
    treasure_title.shop = true;
    treasure_title.x = x * hs - (84.0f - 33.0f) / 2.0f * sx;  // where an 84-wide treasure title would start
    treasure_title.y = y * vs;
    treasure_title.sx = sx;
    treasure_title.sy = read_f32(rdram, sp + 0x24) * vs;
    treasure_title.alpha = MEM_BU(0x37, sp);
}

void note_page_arrow(uint8_t* rdram, recomp_context* ctx) {
    const gpr img = ctx->r5;
    if (img != 0 && MEM_HU(0x08, img) == 4 && MEM_HU(0x0A, img) == 84 && MEM_HU(0x0C, img) == 17) {
        note_treasure_title(rdram, ctx, img);
        return;
    }
    if (img != 0 && MEM_HU(0x08, img) == 4 && MEM_HU(0x0A, img) == 33 && MEM_HU(0x0C, img) == 17) {
        note_shop_title(rdram, ctx, img);
        return;
    }
    if (img != 0 && MEM_HU(0x08, img) == 4 && MEM_HU(0x0A, img) == 320 && MEM_HU(0x0C, img) == 240) {
        note_map_page_arrow(rdram, ctx, img);
        note_inventory_page(rdram, ctx, img);
        note_journal(rdram, ctx, img);
        return;
    }
    if (img == 0 || MEM_HU(0x08, img) != 5 || MEM_HU(0x0C, img) != 8) {
        return;
    }
    const uint32_t w = MEM_HU(0x0A, img);
    if (w != 36 && w != 47) {
        return;
    }
    const gpr pixels = MEM_W(0x14, img);
    uint64_t hash = 0xCBF29CE484222325ULL;
    for (uint32_t i = 0; i < w * 8; i++) {
        hash = (hash ^ MEM_BU(i, pixels)) * 0x100000001B3ULL;
    }
    PageArrow a{};
    if (hash == 0xB250FD36B7D00719ULL) a.left = true;                          // SliderArrowL
    else if (hash == 0x46AC41CADC3C3186ULL) a.left = a.right = true;           // SliderArrowLR
    else if (hash == 0x30B0CB2D5BAD17CDULL) a.right = true;                    // SliderArrowR
    else return;
    const gpr sp = ctx->r29;
    const float hs = read_f32(rdram, (gpr)(int32_t)0x800E49A0), vs = read_f32(rdram, (gpr)(int32_t)0x800E49A4);
    float x, y;
    uint32_t bits = (uint32_t)ctx->r6;
    std::memcpy(&x, &bits, 4);
    bits = (uint32_t)ctx->r7;
    std::memcpy(&y, &bits, 4);
    const float xs = read_f32(rdram, sp + 0x20), ys = read_f32(rdram, sp + 0x24);
    a.x = x * hs;
    a.y = y * vs;
    a.w = (float)(int)(MEM_HU(0x1A, sp) - MEM_HU(0x12, sp)) * xs * hs;
    a.h = (float)(int)(MEM_HU(0x1E, sp) - MEM_HU(0x16, sp)) * ys * vs;
    a.scale = xs * hs;
    a.alpha = MEM_BU(0x37, sp);
    // Only a page's own arrow, at its bottom: the Controller Pak screens use the same arrows on their save slots
    // (y 77), which aren't turned with LB / RB.
    if (y < 180.0f) {
        return;
    }
    if (a.alpha != 0 && page_arrows.size() < 8) {
        page_arrows.push_back(a);
    }
}

namespace aidyn {
    bool redrawn_art();  // src/main/rt64_context.cpp: false while F2 has the redrawn art pack off
}

int conversation_state(uint8_t* rdram);  // "Conversation hint", below
bool help_book_loaded = false;           // the last dialogue the game loaded was the Help book (aidyn_help_book)

gpr aidyn_prompts(uint8_t* rdram, gpr g) {
    book_frames = journal_frame ? 10 : std::max(0, book_frames - 1);
    aidyn::input::set_dialogue(book_frames > 0 ? 0 : conversation_state(rdram));  // the Help book has its own hints
    if (!aidyn::redrawn_art()) {  // say so, top right under the fast-forward marker
        copy_branding(rdram);
        const int label = branding_index("art_off");
        if (label >= 0) {
            const auto& img = aidyn::branding::kImages[label];
            const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
            g = hud_begin(rdram, g, true);
            g = prompt_state(rdram, g, 255);
            g = draw_rgba16(rdram, g, label, (320 - 8 - img.w) * hs, 22 * vs, hs, vs);
            g = hud_end(rdram, g);
        }
    }
    const int mode = play_mode(rdram);
    aidyn::input::set_card_mode(mode);
    const uint8_t state_a = MEM_BU(0, (gpr)(int32_t)kGameStateA);
    const bool paused = heap_pointer(MEM_W(0, (gpr)(int32_t)0x800D9558));  // gGlobals.BigAssMenu: the pause menu is up
    aidyn::input::set_menu_mode(paused || state_a == 5 || state_a == 7);    // the pause menu, a trainer, a shop
    combat_card_top = 240.0f;
    combat_log_frame = mode == 2 && !aidyn::input::start_held();
    const bool journal = journal_frame;
    if (journal_frame) {
        journal_frame = false;
        page_arrows.clear();  // the map page's arrow, under the journal
        map_page.seen = false;
    }
    uint32_t menu_keys = 0;       // the buttons the pause menu's lists keep for themselves this frame (aidyn::input::set_menu_keys)
    if (mode == 0 && page_arrows.empty() && !treasure_title.seen && !inventory_page.seen && !combat_menu_box.seen &&
        !map_page.seen && !journal_page.seen) {
        aidyn::input::set_menu_keys(0);
        hide_list_ttl = 0;
        return g;
    }
    copy_branding(rdram);
    // Not while Menu is held: pausing keeps a picture of the screen as the pause menu's background. Nor while a
    // panel covers the screen: after a fight the game is still in combat while its Train and treasure screens are up,
    // and the combat card showed at the bottom left under them.
    if (mode != 0 && aidyn::input::controls_card() && !aidyn::input::start_held() && !inventory_page.seen &&
        !treasure_title.seen) {
        g = draw_card(rdram, g, mode == 1 ? kFieldCard : kCombatCard);
    }
    if (!aidyn::settings::graphics().button_prompts) {  // the ReChronicled page's Button prompts: off, only the card
        page_arrows.clear();
        treasure_title.seen = false;
        inventory_page.seen = false;
        combat_menu_box.seen = false;
        map_page.seen = false;
        journal_page.seen = false;
        return g;
    }
    // The right stick turns the menu's pages (spitzdano, 2026-11-03; LB and RB are the lists' tabs): its icon at each end of the arrow.
    const int lb = title_image("prompt_rs"), rb = lb;
    for (const PageArrow& a : page_arrows) {
        if (lb < 0 || rb < 0) {
            break;
        }
        const auto& icon = aidyn::branding::kImages[lb];
        const float iw = icon.w * a.scale, ih = icon.h * a.scale, y = a.y + (a.h - ih) / 2.0f, gap = a.scale;
        g = prompt_state(rdram, g, a.alpha);
        // With the keyboard each end shows its own key (the camera keys turn the page left and right), not both on both.
        if (a.left) {
            key_slot_only = "RSL";
            g = draw_rgba16(rdram, g, lb, a.x - iw - gap, y, a.scale, a.scale);
        }
        if (a.right) {
            key_slot_only = "RSR";
            g = draw_rgba16(rdram, g, rb, a.x + a.w + gap, y, a.scale, a.scale);
        }
        key_slot_only = nullptr;
    }
    page_arrows.clear();
    if (treasure_title.seen && treasure_title.alpha != 0) {
        // Under "Found: ... gold" (y 169): the row centred on the treasure panel (x 80; its title sits at 48, 68),
        // 6 texels between hints.
        // A shop: A buys from its list and sells from the party's; Y appraises (the shop's list only); B leaves. Four
        // don't fit the panel's width, so a shop has two rows: what A (and Y) do, then Switch and Leave.
        const bool loot_list = barter_widget == 0 || MEM_W(0x88, barter_widget) == MEM_W(0x80, barter_widget);
        const bool shop = treasure_title.shop;
        const TitleSeen& t = treasure_title;
        auto draw_row = [&](std::initializer_list<int> row, float row_y) {
            float width = 0.0f;
            for (int i : row) {
                width += i < 0 ? 0.0f : ink_width(i) * kPromptScale + 6.0f;
            }
            float x = t.x + (80.0f - 48.0f - (width - 6.0f) / 2.0f) * t.sx;
            const float y = t.y + (row_y - 68.0f) * t.sy;
            for (int i : row) {
                if (i >= 0) {
                    g = draw_prompt(rdram, g, i, x, y, t.sx, t.sy);
                    x += (ink_width(i) * kPromptScale + 6.0f) * t.sx;
                }
            }
        };
        g = prompt_state(rdram, g, t.alpha);
        if (shop) {
            draw_row({ branding_index(loot_list ? "hint_buy" : "hint_sell"),
                       loot_list ? branding_index("hint_appraise") : -1 }, 184.0f);
            draw_row({ branding_index("hint_switch"), branding_index("hint_leave") }, 197.0f);
        } else {
            draw_row({ branding_index(loot_list ? "hint_take" : "hint_drop"), branding_index("hint_leave"),
                       branding_index("hint_switch") }, 192.0f);
        }
    }
    // Treasure: the party's list at the right in the port's way (tabs, headings, sort); the loot's stays the game's, in its panel.
    if (treasure_title.seen && treasure_title.alpha != 0 && !treasure_title.shop && frame_ctx != nullptr && inventory_page.seen && inventory_page.alpha != 0 && heap_pointer(doll_lists)) {
        const gpr inv = treasure_party_list(rdram, doll_lists);
        if (inv != 0) {
            // A pop-up over the loot screen (Put Back's "Are you sure you wish to drop...?": the handler's last widget isn't the pause menu) has the
            // keys, the pointer and the clicks: the list is drawn as it is and does nothing (as in a shop or a trainer).
            const gpr handler = MEM_W(0, (gpr)(int32_t)0x800D9690);
            const bool popup = heap_pointer(handler) && MEM_W(4, handler) != MEM_W(0, (gpr)(int32_t)0x800D9558);
            const bool party_active = MEM_W(0x88, barter_widget) == MEM_W(0x84, barter_widget);
            hide_list_ttl = 3;
            menu_keys = (party_active && !popup) ? (0x0008u | 0x0800u | 0x0400u | 0x0020u | 0x0010u) : 0u;  // (X and the D-pad's left / right stay the game's)
            const uint32_t edges = aidyn::input::take_menu_keys();
            post_battle_ui = true;
            treasure_ui = true;
            list_inactive = !party_active;
            list_frozen = popup;
            g = list_overlay(rdram, frame_ctx, g, inventory_page, 0, inv, (party_active && !popup) ? edges : 0u);
            if (popup) aidyn::controls::set_click_zones(nullptr, -1);
            list_frozen = false;
            post_battle_ui = false;
            treasure_ui = false;
            list_inactive = false;
        }
    }
    bool page_clipped = false;
    if (inventory_page.seen && inventory_page.alpha != 0 && !treasure_title.seen && heap_pointer(doll_lists)) {
        const gpr lists = doll_lists;
        // What the port draws on the page is clipped as the page is, to the scroll's window (gGlobals.scrollLocation: while the page slides
        // in or out, the lists and the card would otherwise show beyond the parchment's edge, over the roller and the next page).
        if (heap_pointer(pause_scroll_base)) {
            const int l0 = std::clamp((int)(int16_t)MEM_HU(0x18, pause_scroll_base), 0, 320), l1 = std::clamp((int)(int16_t)MEM_HU(0x1A, pause_scroll_base), 0, 320);
            const float hsu = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vsu = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
            // ...and to the page itself (its 320 texels from the page's own origin), so what slides past the roller isn't drawn over it
            const float cx0 = std::max(l0 * hsu, inventory_page.x), cx1 = std::min(l1 * hsu, inventory_page.x + 320.0f * inventory_page.sx);
            GfxCommand c[1];
            c[0].values.word0 = 0xED000000 | (((uint32_t)std::max(0.0f, cx0 * 4.0f) & 0xFFF) << 12);
            c[0].values.word1 = (((uint32_t)std::max(0.0f, cx1 * 4.0f) & 0xFFF) << 12) | ((uint32_t)(240.0f * vsu * 4.0f) & 0xFFF);
            g = put_cmds(rdram, g, c, 1);
            page_clipped = true;
        }
        const uint32_t index = MEM_BU(0x90, lists), count = MEM_BU(0x92, lists);
        const gpr shown = index < 4 ? MEM_W(0x7C + 4 * index, lists) : 0, inventory = MEM_W(0x94, lists);
        const int lists_hint = count > 1 ? branding_index("hint_lists") : -1;
        const gpr shop_now = shop_barter(rdram), trainer_now = trainer_menu(rdram);
        if (trainer_now != 0) {
            // A trainer: spells and skills as two tabs of one list (LB / RB), the card for the highlighted one at the left with what it costs.
            // A trains (the game's confirm), B leaves.
            hide_list_ttl = 3;
            if (frame_ctx != nullptr && inventory_page.alpha != 0) {
                const gpr handler = MEM_W(0, (gpr)(int32_t)0x800D9690);
                const bool popup = heap_pointer(handler) && MEM_W(4, handler) != MEM_W(0, (gpr)(int32_t)0x800D9558);
                list_frozen = popup;
                menu_keys = popup ? 0u : (0x0800u | 0x0400u | 0x0020u | 0x0010u);
                const uint32_t edges = aidyn::input::take_menu_keys();
                const uint32_t selected = std::min<uint32_t>(MEM_BU(0x84, trainer_now), 1);
                g = list_overlay(rdram, frame_ctx, g, inventory_page, selected == 0 ? 1 : 2, MEM_W(0x7C + 4 * selected, trainer_now), popup ? 0u : edges, 0, trainer_now);
                if (popup) aidyn::controls::set_click_zones(nullptr, -1);
                list_frozen = false;
                const int row[] = { branding_index("hint_train"), branding_index("hint_leave") };
                g = draw_hint_row(rdram, g, inventory_page, row, 2, 8.0f, 204.0f, false, true);
            }
        } else if (shop_now != 0) {
            // A shop: one list with two tabs, Buy and Sell (LB / RB), the card for the highlighted item at the left. A buys or sells, Y appraises
            // (the keeper's stock), B leaves, left / right still switch lists in the game's own way. The game's panel, titles and lists aren't drawn.
            hide_list_ttl = 3;
            if (frame_ctx != nullptr && inventory_page.alpha != 0) {
                // A popup over the shop (the quantity to sell: DollBarterConfirm; the handler's last widget isn't the pause menu) has the keys, the
                // pointer and the clicks: the list is drawn as it is and does nothing.
                const gpr handler = MEM_W(0, (gpr)(int32_t)0x800D9690);
                const bool popup = heap_pointer(handler) && MEM_W(4, handler) != MEM_W(0, (gpr)(int32_t)0x800D9558);
                list_frozen = popup;
                menu_keys = popup ? 0u : (0x0800u | 0x0400u | 0x0020u | 0x0010u);
                aidyn::input::set_stick_keys(!popup);  // the right stick turns between Buy and Sell, not the pages
                const uint32_t edges = aidyn::input::take_menu_keys();
                const gpr active = MEM_W(0x88, shop_now);
                g = list_overlay(rdram, frame_ctx, g, inventory_page, 0, active, popup ? 0u : edges, shop_now);
                if (popup) aidyn::controls::set_click_zones(nullptr, -1);
                list_frozen = false;
                const bool buy = active == MEM_W(0x80, shop_now);
                std::vector<int> row = { branding_index(buy ? "hint_buy" : "hint_sell") };
                if (buy) row.push_back(branding_index("hint_appraise"));
                row.push_back(branding_index("hint_leave"));
                g = draw_hint_row(rdram, g, inventory_page, row.data(), (int)row.size(), 8.0f, 204.0f, false, true);
            }
        } else if (MEM_W(0xA8, lists) != 0) {
            // After a battle: inside the Train panel (x 0..160), above its experience lines (y 187 on).
            const int row[] = { branding_index("hint_train"), lists_hint };
            g = draw_hint_row(rdram, g, inventory_page, row, 2, 80.0f, 174.0f, true);
        }
        else {
            // Near the row of the page arrow (y 207), 4 texels higher, with the repainted page's DETAILS (art/pages):
            // at y 208 they hung off its torn bottom edge. A at the bottom left, under the paper doll and clear of the
            // LB prompt (x 114 on); the lists between the RB prompt (to x 185) and DETAILS (x 242 on).
            int a = shown != 0 && shown == inventory && heap_pointer(inventory) ? inventory_a_hint(rdram, inventory) : -1;
            // The skills list: A on Alchemist, Healer or Mechanic opens its menu (potions, healing, armour), in the
            // pause menu only (gGlobals.pauseMenuState 7; a trainer's A trains). Those rows' value (WidgetSkillInfo
            // skillVal +0x84) has the A function (get_crafting_menu).
            const gpr skills = MEM_W(0x9C, lists);
            if (a < 0 && shown != 0 && shown == skills && MEM_BU(0, (gpr)(int32_t)0x800D9550) == 7) {
                const gpr scroll = MEM_W(0x80, skills);
                const gpr sub = heap_pointer(scroll) ? MEM_W(0x40, scroll) : 0;
                const gpr rows = heap_pointer(sub) ? MEM_W(0x18, sub) : 0;
                const uint32_t hl = heap_pointer(sub) ? MEM_HU(0x1E, sub) : 0, n = heap_pointer(sub) ? MEM_HU(0x20, sub) : 0;
                const gpr row = heap_pointer(rows) && hl < n ? MEM_W(4 * hl, rows) : 0;
                const gpr value = heap_pointer(row) ? MEM_W(0x84, row) : 0;
                if (heap_pointer(value) && MEM_W(0x18, value) != 0) {
                    a = branding_index("hint_use");
                }
            }
            g = draw_hint_row(rdram, g, inventory_page, &a, 1, 8.0f, 204.0f, false, a >= 0);
            // (the game's own words for the other lists, Spells and Character, start where the pad's prompt ends: the keyboard's two
            // caps are wider, so the row starts that much earlier, in the room the page arrow leaves)
            g = draw_hint_row(rdram, g, inventory_page, &lists_hint, 1, aidyn::input::icon_style() != aidyn::input::IconStyle::Xbox ? 186.0f : 193.0f, 204.0f, false);
        }
        // Details (X) on the inventory list: a switch, remembered (settings.json graphics.details; off in a new game). On, a
        // card for the highlighted item takes the paper doll's place (draw_details_card). Not after a battle (the Train
        // panel) and not on the other lists, where X still opens the game's own details.
        const gpr spells_list = MEM_W(0x98, lists), skills_list = MEM_W(0x9C, lists);
        const bool on_inventory = shown != 0 && shown == inventory && heap_pointer(inventory);
        const bool on_spells = shown != 0 && shown == spells_list && heap_pointer(spells_list);
        const bool on_skills = shown != 0 && shown == skills_list && heap_pointer(skills_list);
        // The inventory and spells lists are drawn by the port (list_overlay, "Inventory page lists"): tabs, headings, sorting. Their
        // keys (X Details, Y sort, the D-pad, LB / RB) are the port's, and the game's own list is hidden under them. The skills list
        // is the game's, with X as the Details switch. Not after a battle (the Train panel).
        const uint32_t pause_state = MEM_BU(0, (gpr)(int32_t)0x800D9550);  // gGlobals.pauseMenuState: 7 the pause menu, 3 its fight form, 4 a trainer, 5 after a battle, 6 a shop
        const bool battle_over = after_battle(rdram, lists);
        const bool trained = !battle_over && (MEM_W(0xA8, lists) != 0 || (pause_state != 7 && pause_state != 3 && pause_state != 12));  // (the game's own lists there: shops and trainers are not redone yet)
        const bool own_lists = aidyn::settings::graphics().tabbed_lists && frame_ctx != nullptr && !trained && inventory_page.alpha != 0;
        hide_list_ttl = std::max(0, hide_list_ttl - 1);
        bool own_drawn = false;
        if (frame_ctx != nullptr && battle_over && shown != 0 && heap_pointer(shown) && shown == MEM_W(0xA0, lists) && inventory_page.alpha != 0) {
            own_drawn = true;  // (the Stats page: drawn by the port; the game's cursor, A and the pages are still the game's)
            menu_keys = 0;
            g = stats_page_after_battle(rdram, frame_ctx, g, inventory_page, lists);
        }
        if (frame_ctx != nullptr && !trained && (on_inventory || on_spells || on_skills)) {
            uint32_t edges = 0;
            if (own_lists) {
                own_drawn = true;
                // A pop-up over the page (the Alchemy menu A opens on the skills list, a quantity or a question) has the keys, the left stick
                // and the pointer, as in a shop: the list is drawn as it is and does nothing, so the pop-up's own rows can be chosen.
                const gpr handler = MEM_W(0, (gpr)(int32_t)0x800D9690);
                const bool popup = heap_pointer(handler) && MEM_W(4, handler) != MEM_W(0, (gpr)(int32_t)0x800D9558);
                menu_keys = popup ? 0u : (battle_over ? 0u : 0x0004u) | 0x0008 | 0x0800 | 0x0400 | 0x0020 | 0x0010;  // (X is the game's after a battle)
                edges = aidyn::input::take_menu_keys();
                if (popup) edges = 0u;
                post_battle_ui = battle_over;
                list_frozen = popup;
                g = list_overlay(rdram, frame_ctx, g, inventory_page, on_inventory ? 0 : on_spells ? 1 : 2, on_inventory ? inventory : on_spells ? spells_list : skills_list, edges);
                list_frozen = false;
                if (popup) aidyn::controls::set_click_zones(nullptr, -1);
                post_battle_ui = false;
                if (on_skills && !popup) menu_keys |= chr_ui.keys;  // the attributes row, while it is chosen, keeps left / right and A (and B to refuse)
            } else {
                menu_keys = 0x0004;
                edges = aidyn::input::take_menu_keys();
                if (edges & 0x0004) {
                    const bool on = !aidyn::settings::graphics().details;
                    aidyn::settings::graphics_rw().details = on;
                    aidyn::settings::save_bool("graphics", "details", on);
                }
                const bool on = aidyn::settings::graphics().details;
                if (on) {
                    g = on_inventory ? draw_details_card(rdram, frame_ctx, g, inventory_page, inventory)
                      : on_spells ? draw_spell_card(rdram, frame_ctx, g, inventory_page, spells_list)
                                  : draw_skill_card(rdram, frame_ctx, g, inventory_page, skills_list);
                }
                if (on) g = draw_details_state(rdram, frame_ctx, g, inventory_page, on, -1);  // (the game's own lists: no word saying Off)
                g = prompt_state(rdram, g, inventory_page.alpha);
            }
        }
        // DETAILS and its X are no longer painted into the page: where the port's lists have their Details chip they would be twice, and
        // elsewhere (the Stats list, a trainer, after a battle, the game's own lists) the hint is drawn here, like the others.
        if (!own_drawn && shop_now == 0 && trainer_now == 0) {
            const int row[] = { branding_index("hint_details") };
            g = draw_hint_row(rdram, g, inventory_page, row, 1, 232.0f, 204.0f, false);
        }
        // The party switch beside the portraits (their frames span x 21..150, y 25..66). The pictures take the last colour set: after the
        // lists' words that was a highlighted row's violet (the plates turned purple on the last rows), so the tint is set white first.
        g = prompt_state(rdram, g, inventory_page.alpha);
        const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);  // gGlobals.party
        if (heap_pointer(party) && MEM_BU(0x24, party) > 1) {     // PartySize
            const int prev = branding_index("party_prev"), next = branding_index("party_next");
            const TitleSeen& o = inventory_page;
            if (prev >= 0 && next >= 0) {
                // The N64 pad has one party button in the pause menu (Z: the next member, src/main/input.cpp): its picture only, with Z on it.
                const bool one = aidyn::input::icon_style() == aidyn::input::IconStyle::Nintendo64;
                if (!one) g = draw_rgba16(rdram, g, prev, o.x + 8.0f * o.sx, o.y + 40.0f * o.sy, o.sx, o.sy);
                party_z_next = one;
                g = draw_rgba16(rdram, g, next, o.x + 153.0f * o.sx, o.y + 40.0f * o.sy, o.sx, o.sy);
                party_z_next = false;
            }
        }
    }
    if (page_clipped) {  // the whole picture again
        const uint32_t hh = MEM_HU(kHres1, (gpr)gGfxManager), vv = MEM_HU(kVres1, (gpr)gGfxManager);
        GfxCommand c[1];
        c[0].values.word0 = 0xED000000;
        c[0].values.word1 = ((hh * 4) & 0xFFF) << 12 | ((vv * 4) & 0xFFF);
        g = put_cmds(rdram, g, c, 1);
    }
    if (combat_menu_box.seen) {
        // Under the box, centred on it.
        const float hs = read_f32(rdram, (gpr)(int32_t)0x800E49A0), vs = read_f32(rdram, (gpr)(int32_t)0x800E49A4);
        const TitleSeen origin{ true, false, 0.0f, 0.0f, hs, vs, 255 };
        const int row[] = { branding_index("chint_choose"),
                            branding_index(combat_menu_kind ? "chint_use_items" : "chint_use_spells") };
        g = draw_hint_row(rdram, g, origin, row, 2, combat_menu_box.x + combat_menu_box.w / 2.0f,
                          (float)(combat_menu_box.y + combat_menu_box.h + 3), true);
    }
    // The map page: what A does with Camp and Journal (page texels 191..257, y 160..188), under them, clear of the LB
    // arrow (x 142..177). The journal: up / down scroll it, B closes it; at the foot of the book's page (its text
    // ends at y 210, the page spans x 62..245).
    if (map_page.seen && map_page.alpha != 0 && !journal) {
        if (frame_ctx != nullptr) g = bestiary_ui(rdram, frame_ctx, g, map_page);  // Bestiary under Journal, and its page
        const int row[] = { branding_index("hint_open") };
        if (!bestiary_page_open()) g = draw_hint_row(rdram, g, map_page, row, 1, 190.0f, 154.5f, true);  // (left of Camp, under the calendar)
    }
    if (journal && journal_page.seen && journal_page.alpha != 0) {
        // The map page's Journal and the pause menu's Help close with B. A book in the world (Becan's Journal: a
        // conversation, gameStateA 12; not the Help book) doesn't: its list is chosen from with A ("Leave the Journal." closes it) and an
        // entry's page goes back to the list with A (spitzdano, 2026-10-31: the hint said B closes).
        if (state_a == 12 && !paused && !help_book_loaded) {  // (the Help book is a conversation too, and B closes it)
            const bool list = conversation_state(rdram) == 2;
            const int row[] = { branding_index("hint_scroll"), branding_index(list ? "hint_choose" : "hint_return") };
            g = draw_hint_row(rdram, g, journal_page, list ? row : row + 1, list ? 2 : 1, 153.0f, 222.0f, true);
        } else {
            const int row[] = { branding_index("hint_scroll"), branding_index("hint_close") };
            g = draw_hint_row(rdram, g, journal_page, row, 2, 153.0f, 222.0f, true);
        }
    }
    aidyn::input::set_menu_keys(menu_keys);
    // The icons are freed once they have not been wanted for a few frames, not on the first one without keys: a pop-up over a list takes the keys
    // (menu_keys 0) while the list's rows are still drawn, and an icon freed under a frame still on its way to the screen shows another picture
    // (the item icons flickering as the appraise pop-up fades in and out).
    card_icon_idle++;
    if (menu_keys == 0 && card_icon_idle > 6 && frame_ctx != nullptr && !card_icons_empty()) card_icons_free(rdram, frame_ctx);
    if (!inventory_page.seen) hide_list_ttl = 0;
    treasure_title.seen = false;
    inventory_page.seen = false;
    combat_menu_box.seen = false;
    map_page.seen = false;
    journal_page.seen = false;
    return g;
}

// ---- Turn order ----
// Combat's turn order across the top of the screen, like Divinity: Original Sin's and Baldur's Gate 3's. The game
// lists each round's turns when the round starts (CombatTurn::Init, func_8006A16C) in gCombatP->turn (+0x30: count,
// the turn under way, the round's alternate flag at +4, the combatEnts indices at +8; combatEnts at +0x52D0). Every
// living fighter able to act gets turns by base DEX (CombatEntity::DEXCheck, func_8005F4D0, which reads the alternate
// flag): 0 or less one turn every other round; 1 to 17 one; 18 to 24 one, or two every other round; 25 to 29 two;
// 30 to 34 two, or three every other round; 35 and up three. The list is four groups in turn: the DEX 0 fighters, the
// three-turn fighters' first turns, the two- and three-turn fighters' (next) turns, then everyone's last turn; within a
// group the order is rolled. CombatTurn::FUN_8007381c (func_8006A62C) starts the next round when the last turn ends.
// The strip is an ornate bar of pieces cut from spitzdano's concept (tools/branding/turn_order.py; branding_images.h has
// each piece's picture, the bar's middle row and a slot's portrait window): the left end with this round's plate
// ("Round" and its number written on it), the rest of the round from the fighter whose turn it is (a glowing gold
// frame, the others bronze; anyone dead or fled since is left out), the divider, the next round's plate and turns
// (a little darker), the right end. The fighters targeted get a silver frame and flash ("Target flash", above). The next round's order
// is shown exactly: the order within each group is
// rolled a round ahead (turn_rank) and, right after Init lists that round, its groups are put in that order (Init's
// own rolls still happen, so the game's random numbers are unchanged). A crowded round shrinks the bar, then
// ends with "+N" (on a plate) for the turns that still don't fit. aidyn.us.toml hooks Init's two calls (the battle's start in
// Combat_InitEncounter: round 1; FUN_8007381c: the next) and the end of the combat HUD (func_800863E4 after
// CombatDrawHealthbar, so menus and the pause menu cover it). The portraits are the combat portraits' images
// (gCombatPortraits) drawn with the game's Borg8_DrawSimple, so the redrawn art replaces them. In widescreen with
// hud_at_edges the strip may span the picture between the two columns at its edges, else the middle 4:3 between them.
// settings.json graphics.turn_order (off: no strip and Init's own order). AIDYN_TURN_LOG=1 prints each round's list,
// the turn, the combat state and the targets; AIDYN_TURN_TEST=n repeats the shown turns up to n (to look at a crowded strip).
extern "C" void Entity__isDead(uint8_t* rdram, recomp_context* ctx);
extern "C" void CombatEntity__Flag6(uint8_t* rdram, recomp_context* ctx);
extern "C" void func_8005F024(uint8_t* rdram, recomp_context* ctx);  // CombatEntity::Flag1: takes turns
extern "C" void func_8005F4D0(uint8_t* rdram, recomp_context* ctx);  // CombatEntity::DEXCheck
extern "C" void Borg8_DrawSimple(uint8_t* rdram, recomp_context* ctx);

#include <numeric>
#include <random>

namespace {
    constexpr int kEntCount = 0x01, kPartyCount = 0x03, kTurn = 0x30, kCombatEnts = 0x52D0;  // CombatStruct
    constexpr int kCharSheet = 0x40;  // CombatEntity.charSheetP
    constexpr int kMaxEnts = 32;
    int turn_round = 0;               // this battle's round, from 1
    uint8_t turn_rank[kMaxEnts];      // the next round's order within each group: lower first

    // The groups (0..3) a DEXCheck type's turns go in, in order: -1 ends.
    constexpr int kTurnGroups[4][4] = { { 0, -1 }, { 3, -1 }, { 2, 3, -1 }, { 1, 2, 3, -1 } };

    // Units of the 320x240 screen: the bar's middle row; the pieces are drawn kScale units a texel (a portrait slot 18
    // wide), down to kSmallestScale for a crowded round.
    constexpr float kCentreY = 16.0f, kScale = 1.0f, kSmallestScale = 0.72f;

    struct TurnEntry {
        gpr ent, image;
        bool party, current, next;
        int index;  // into combatEnts
    };

    void roll_turn_rank() {
        static std::mt19937 rng{ std::random_device{}() };
        std::iota(std::begin(turn_rank), std::end(turn_rank), 0);
        std::shuffle(std::begin(turn_rank), std::end(turn_rank), rng);
    }

    uint32_t f32_bits(float f) {
        uint32_t b;
        std::memcpy(&b, &f, 4);
        return b;
    }

    // A game function with arguments past a3: those go at sp+0x10 on, below the hooked function's frame.
    uint32_t call_game_stack(uint8_t* rdram, recomp_context* ctx, void (*fn)(uint8_t*, recomp_context*), uint32_t a0,
                             uint32_t a1, uint32_t a2, uint32_t a3, std::initializer_list<uint32_t> stack) {
        const gpr sp = ctx->r29;
        ctx->r29 = sp - 0x40;
        int k = 0;
        for (uint32_t v : stack) {
            MEM_W(0x10 + 4 * k++, ctx->r29) = (int32_t)v;
        }
        const uint32_t v0 = call_game(rdram, ctx, fn, a0, a1, a2, a3);
        ctx->r29 = sp;
        return v0;
    }

    bool fighting(uint8_t* rdram, recomp_context* ctx, gpr ent) {
        const gpr sheet = MEM_W(kCharSheet, ent);
        return heap_pointer(sheet) && (call_game(rdram, ctx, Entity__isDead, (uint32_t)sheet) & 0xFF) == 0 &&
               (call_game(rdram, ctx, CombatEntity__Flag6, (uint32_t)ent) & 0xFF) == 0;
    }

    int dex_type(uint8_t* rdram, recomp_context* ctx, gpr ent) {
        return std::min(3, (int)(call_game(rdram, ctx, func_8005F4D0, (uint32_t)ent) & 0xFF));
    }

    // The combat portrait image of combatEnts[index]: the one made for its entity ID, else (a reinforcement, given
    // one of the two spare portraits, whose owner stays 0) the one given its index.
    gpr turn_image(uint8_t* rdram, int index, gpr ent) {
        const gpr portraits = MEM_W(0, kCombatPortraits);
        const int count = MEM_BU(0, kCombatPortraitCount);
        const gpr sheet = MEM_W(kCharSheet, ent);
        const uint32_t id = heap_pointer(sheet) ? MEM_HU(0, sheet) : 0;
        gpr by_index = 0;
        for (int i = 0; heap_pointer(portraits) && i < count; i++) {
            const gpr p = portraits + i * 0x18, widget = MEM_W(0, p);
            const gpr img = heap_pointer(widget) ? MEM_W(0x6C, widget) : 0;  // BaseWidget.borg8
            if (!heap_pointer(img) || MEM_HU(0x0A, img) == 0 || MEM_HU(0x0C, img) == 0) {
                continue;
            }
            if (id != 0 && MEM_HU(0x08, p) == id) {
                return img;
            }
            if (by_index == 0 && MEM_BU(0x0A, p) == index) {
                by_index = img;
            }
        }
        return by_index;
    }

    // The next round's turns as Init will list them (in turn_rank's order within each group): the alternate flag
    // flipped, which DEXCheck reads from gCombatP.
    void next_round(uint8_t* rdram, recomp_context* ctx, gpr combat, std::vector<TurnEntry>& out) {
        const int ents = std::min<int>(MEM_BU(kEntCount, combat), kMaxEnts), party = MEM_BU(kPartyCount, combat);
        const int32_t alternate = MEM_W(kTurn + 4, combat);
        MEM_W(kTurn + 4, combat) = alternate ? 0 : 1;
        std::vector<int> groups[4];
        for (int i = 0; i < ents; i++) {
            const gpr ent = MEM_W(kCombatEnts + 4 * i, combat);
            if (!heap_pointer(ent) || !fighting(rdram, ctx, ent) || (call_game(rdram, ctx, func_8005F024, (uint32_t)ent) & 0xFF) == 0) {
                continue;
            }
            const int type = dex_type(rdram, ctx, ent);
            if (type == 0 && alternate != 0) {
                continue;  // DEX 0 or less: every other round
            }
            for (const int* g = kTurnGroups[type]; *g >= 0; g++) {
                groups[*g].push_back(i);
            }
        }
        MEM_W(kTurn + 4, combat) = alternate;
        for (auto& group : groups) {
            std::sort(group.begin(), group.end(), [](int a, int b) { return turn_rank[a] < turn_rank[b]; });
            for (int i : group) {
                const gpr ent = MEM_W(kCombatEnts + 4 * i, combat);
                out.push_back({ ent, turn_image(rdram, i, ent), i < party, false, true, i });
            }
        }
    }

    int digit_image(char c) {
        const char name[] = { 't', 'u', 'r', 'n', '_', 'd', c, '\0' };
        return branding_index(name);
    }

    int label_image(char c) {
        return c == '+' ? branding_index("turn_plus") : digit_image(c);
    }

    // A number (or "+N") in texels: each figure's ink, a little closer than its picture's margin.
    float label_texels(const std::string& text) {
        float w = 0.0f;
        for (char c : text) {
            const int i = label_image(c);
            w += i < 0 ? 0.0f : ink_width(i) - 0.5f;
        }
        return w;
    }

    // The figures from x (units, the first one's ink at x), their pictures' tops at y; s units a texel.
    gpr draw_label(uint8_t* rdram, gpr g, const std::string& text, float x, float y, float s, float hs, float vs) {
        x -= 0.5f * s;  // the pictures' left margin
        for (char c : text) {
            const int i = label_image(c);
            if (i < 0) {
                continue;
            }
            g = draw_rgba16(rdram, g, i, x * hs, y * vs, s * hs, s * vs);
            x += (ink_width(i) - 0.5f) * s;
        }
        return g;
    }

    // The strip's pieces, cut from spitzdano's concept (tools/branding/turn_order.py): their pictures (branding_images.h)
    // and, in texels, the bar's middle row and a slot's portrait window.
    struct Piece {
        int image = -1;
        float w = 0.0f, h = 0.0f, mid = 0.0f, x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    };

    const Piece& piece(const char* name) {
        static std::unordered_map<std::string, Piece> pieces;
        if (auto it = pieces.find(name); it != pieces.end()) {
            return it->second;
        }
        Piece p;
        p.image = branding_index(name);
        if (p.image >= 0) {
            p.w = aidyn::branding::kImages[p.image].w;
            p.h = aidyn::branding::kImages[p.image].h;
        }
        for (const auto& t : aidyn::branding::kTurnPieces) {
            if (std::strcmp(t.name, name) == 0) {
                p.mid = t.bar_mid;
                p.x0 = t.x0, p.y0 = t.y0, p.x1 = t.x1, p.y1 = t.y1;
            }
        }
        return pieces.emplace(name, p).first->second;
    }

    // One piece of the strip, left to right: the left end with this round's plate, a portrait slot per turn, "+N" on
    // a plate for the turns that don't fit, the divider, the next round's plate and slots, the right end.
    struct StripItem {
        enum Kind { EndL, Slot, More, Divider, Plate, EndR } kind;
        const TurnEntry* e = nullptr;
        int number = 0;      // EndL, Plate: the round; More: the turns left out
        bool dim = false;    // the next round
        float x = 0.0f;      // left edge, texels from the strip's left
    };

    const Piece& item_piece(const StripItem& it, bool targeted) {
        switch (it.kind) {
            case StripItem::EndL: return piece("to_end_l");
            case StripItem::More:
            case StripItem::Plate: return piece("to_plate");
            case StripItem::Divider: return piece("to_divider");
            case StripItem::EndR: return piece("to_end_r");
            case StripItem::Slot:
            default: return it.e->current ? piece("to_gold") : piece(targeted ? "to_silver" : "to_slot");
        }
    }

    float strip_texels(std::vector<StripItem>& items) {
        float w = 0.0f;
        for (StripItem& it : items) {
            it.x = w;
            w += item_piece(it, false).w;
        }
        return w;
    }

    // The strip within `room` texels; false if not every turn of this round fits (it then has "+N"). The next round
    // follows only if this one fits, with as many of its turns as fit.
    bool lay_out_strip(std::vector<StripItem>& items, const std::vector<TurnEntry>& now,
                       const std::vector<TurnEntry>& later, float room) {
        auto this_round = [&](size_t n) {
            items.clear();
            items.push_back({ StripItem::EndL, nullptr, turn_round });
            for (size_t k = 0; k < n; k++) {
                items.push_back({ StripItem::Slot, &now[k] });
            }
            if (n < now.size()) {
                items.push_back({ StripItem::More, nullptr, (int)(now.size() - n) });
            }
        };
        auto with_end = [&]() {
            items.push_back({ StripItem::EndR });
            const float w = strip_texels(items);
            items.pop_back();
            return w;
        };
        size_t n = now.size();
        this_round(n);
        while (with_end() > room && n > 1) {
            this_round(--n);
        }
        const bool all = n == now.size();
        if (all) {
            const size_t keep = items.size();
            auto next_round_part = [&](size_t m) {
                items.resize(keep);
                items.push_back({ StripItem::Divider });
                items.push_back({ StripItem::Plate, nullptr, turn_round + 1, true });
                for (size_t k = 0; k < m; k++) {
                    items.push_back({ StripItem::Slot, &later[k], 0, true });
                }
                if (m < later.size()) {
                    items.push_back({ StripItem::More, nullptr, (int)(later.size() - m), true });
                }
            };
            size_t m = later.size();
            next_round_part(m);
            while (with_end() > room && m > 0) {
                next_round_part(--m);
            }
            if (m == 0) {
                items.resize(keep);  // no room for any of the next round
            }
        }
        items.push_back({ StripItem::EndR });
        strip_texels(items);
        return all;
    }
}

extern "C" void aidyn_turn_round(int next) {
    turn_round = next ? turn_round + 1 : 1;
    if (!next) {
        roll_turn_rank();
        combat_log_new_battle();
        spell_icons_forget();
    }
}

// Right after Init listed the next round (func_8006A62C, 0x8006A758): its groups in turn_rank's order, as the strip
// showed them, then the following round rolled.
extern "C" void aidyn_turn_listed(uint8_t* rdram, recomp_context* ctx) {
    const gpr combat = MEM_W(0, kCombatP);
    const gpr list = heap_pointer(combat) ? MEM_W(kTurn + 8, combat) : 0;
    const int count = heap_pointer(list) ? MEM_BU(kTurn, combat) : 0;
    if (aidyn::settings::graphics().turn_order && count > 1 && count <= 3 * kMaxEnts) {
        const int ents = std::min<int>(MEM_BU(kEntCount, combat), kMaxEnts);
        std::vector<int> index(count), group(count);
        int seen[kMaxEnts] = {};
        bool ok = true;
        for (int p = 0; p < count && ok; p++) {
            index[p] = MEM_BU(p, list);
            const gpr ent = index[p] < ents ? MEM_W(kCombatEnts + 4 * index[p], combat) : 0;
            ok = heap_pointer(ent);
            if (ok) {
                const int type = dex_type(rdram, ctx, ent), n = seen[index[p]]++;
                ok = n < 3 && kTurnGroups[type][n] >= 0;
                group[p] = ok ? kTurnGroups[type][n] : 0;
                ok = ok && (p == 0 || group[p] >= group[p - 1]);
            }
        }
        if (ok) {
            for (int a = 0; a < count;) {
                int b = a + 1;
                while (b < count && group[b] == group[a]) b++;
                std::sort(index.begin() + a, index.begin() + b, [](int x, int y) { return turn_rank[x] < turn_rank[y]; });
                a = b;
            }
            for (int p = 0; p < count; p++) {
                MEM_B(p, list) = (int8_t)index[p];
            }
            MEM_W(kCurrentEnt, combat) = MEM_W(kCombatEnts + 4 * index[0], combat);
        }
        else {
            static bool told = false;
            if (!told) {
                fprintf(stderr, "turn order: round %d's list isn't in the groups expected; left in the game's order\n",
                        turn_round);
                told = true;
            }
        }
    }
    roll_turn_rank();
}

extern "C" gpr aidyn_turn_strip(uint8_t* rdram, recomp_context* ctx, gpr g) {
    const gpr combat = MEM_W(0, kCombatP);
    if (!aidyn::settings::graphics().turn_order || !heap_pointer(combat) || turn_round < 1) {
        return g;
    }
    const int count = MEM_BU(kTurn, combat), turn = MEM_BU(kTurn + 1, combat), ents = MEM_BU(kEntCount, combat);
    const gpr list = MEM_W(kTurn + 8, combat), current = MEM_W(kCurrentEnt, combat);
    if (!heap_pointer(list) || turn >= count) {
        return g;
    }
    copy_branding(rdram);
    std::vector<TurnEntry> now;
    for (int k = turn; k < count; k++) {
        const int i = MEM_BU(k, list);
        const gpr ent = i < ents ? MEM_W(kCombatEnts + 4 * i, combat) : 0;
        if (!heap_pointer(ent) || (k > turn && !fighting(rdram, ctx, ent))) {
            continue;
        }
        now.push_back({ ent, turn_image(rdram, i, ent), i < MEM_BU(kPartyCount, combat), k == turn, false, i });
    }
    std::vector<TurnEntry> later;
    next_round(rdram, ctx, combat, later);
    static const bool log = std::getenv("AIDYN_TURN_LOG") != nullptr;
    if (log) {
        static std::string last;
        std::string text = "turn order: round " + std::to_string(turn_round) + ", turn " + std::to_string(turn + 1) +
                           " of " + std::to_string(count) + (MEM_W(kTurn + 4, combat) ? " (alternate)" : "") + ":";
        for (int k = 0; k < count; k++) {
            const int i = MEM_BU(k, list);
            const gpr ent = i < ents ? MEM_W(kCombatEnts + 4 * i, combat) : 0;
            const gpr sheet = heap_pointer(ent) ? MEM_W(kCharSheet, ent) : 0;
            char item[48];
            snprintf(item, sizeof(item), " %s%d:%04X", k == turn ? (ent == current ? "*" : "?") : "", i,
                     heap_pointer(sheet) ? MEM_HU(0, sheet) : 0);
            text += item;
        }
        text += " | state " + std::to_string(MEM_BU(0, kCombatState)) + ", targets";
        for (int list : { kTargetsAttack, kTargetsSpell }) {
            text += list == kTargetsAttack ? " [" : " spell [";
            for (int i = 0; i < 18; i++) {
                if (MEM_W(list + 4 * i, combat) != 0) text += " " + std::to_string(i);
            }
            text += " ]";
        }
        text += " | next:";
        for (const TurnEntry& e : later) {
            char item[16];
            snprintf(item, sizeof(item), " %04X", MEM_HU(0, MEM_W(kCharSheet, e.ent)));
            text += item;
        }
        if (text != last) {
            fprintf(stderr, "%s\n", text.c_str());
            last = text;
        }
    }
    if (now.empty()) {
        return g;
    }
    static const int test = std::getenv("AIDYN_TURN_TEST") ? std::atoi(std::getenv("AIDYN_TURN_TEST")) : 0;
    for (auto* part : { &now, &later }) {
        for (size_t k = 1; !part->empty() && (int)part->size() < test; k++) {
            TurnEntry copy = (*part)[k % part->size()];
            copy.current = false;
            part->push_back(copy);
        }
    }

    // What fits: the room between the two columns (enemies x 21 to 47, the party 270 to 298 of the 4:3; at the
    // picture's edges with hud_at_edges). A crowded round first gets a smaller strip.
    const bool wide = hud_wide();
    float aspect = view_aspect();
    if (aidyn::settings::graphics().aspect == aidyn::settings::Aspect::Window && aidyn::window_aspect() > 0.0f) {
        aspect = aidyn::window_aspect();
    }
    const float room = wide ? std::max(216.0f, 240.0f * aspect - 2.0f * 56.0f) : 216.0f;
    std::vector<StripItem> items;
    float sc = kScale;
    while (!lay_out_strip(items, now, later, room / sc) && sc > kSmallestScale + 0.001f) {
        sc = std::max(kSmallestScale, sc - 0.04f);
    }
    const float width = strip_texels(items) * sc;
    const float left = 160.0f - width / 2.0f;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    // Widescreen: drawn from the picture's centre, every x moved right by shift (rectangle x can't be negative).
    const float shift = wide ? std::max(0.0f, std::ceil(width / 2.0f - 160.0f) + 8.0f) : 0.0f;
    if (wide) {
        GfxCommand c[5];
        gEXEnable(&c[0]);
        gEXSetScissor(&c[1], 0 /* G_SC_NON_INTERLACE */, G_EX_ORIGIN_LEFT, G_EX_ORIGIN_RIGHT, 0, 0, 0, 240);
        const int off = -(int)std::lround((160.0f + shift) * hs * 4.0f);
        gEXSetRectAlign(&c[3], G_EX_ORIGIN_CENTER, G_EX_ORIGIN_CENTER, off, 0, off, 0);
        g = put_cmds(rdram, g, c, 5);
    }
    // Where each piece goes (units, shift included), and a slot's portrait: filling its window, centred, and a texel
    // larger all round so its soft edges go under the frame (the gold frame's window is a little taller than wide: the
    // portrait's sides go under it too).
    struct Placed {
        const StripItem* it;
        const Piece* p;
        float x, y;            // the piece's top left
        float wx0, wy0, wx1, wy1, ps;
        bool targeted;
    };
    std::vector<Placed> placed;
    for (const StripItem& it : items) {
        const bool targeted = it.kind == StripItem::Slot && combat_targeted(rdram, combat, it.e->index);
        const Piece& pc = item_piece(it, targeted);
        Placed q{ &it, &pc, left + it.x * sc + shift, kCentreY - pc.mid * sc };
        q.wx0 = q.x + pc.x0 * sc, q.wy0 = q.y + pc.y0 * sc, q.wx1 = q.x + pc.x1 * sc, q.wy1 = q.y + pc.y1 * sc;
        q.ps = std::max(q.wx1 - q.wx0, q.wy1 - q.wy0) + 1.0f * sc;
        q.targeted = targeted;
        placed.push_back(q);
    }

    // Every window backed solid dark (the portraits' see-through edges, a slot without a picture), a texel into the
    // frame all round.
    g = rect_state(rdram, g);
    for (const Placed& q : placed) {
        if (q.it->kind == StripItem::Slot) {
            g = rect(rdram, g, q.wx0 - sc, q.wy0 - sc, q.wx1 + sc, q.wy1 + sc, 0x141414FF, hs, vs);
        }
    }
    // The portraits, in their windows (the game's Borg8_DrawSimple, so the redrawn art replaces them).
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    for (const Placed& q : placed) {
        if (q.it->kind != StripItem::Slot || q.it->e->image == 0) {
            continue;
        }
        const gpr img = q.it->e->image;
        const float sx = q.ps / MEM_HU(0x0A, img), sy = q.ps / MEM_HU(0x0C, img);
        const float px = q.wx0 + (q.wx1 - q.wx0 - q.ps) / 2.0f, py = q.wy0 + (q.wy1 - q.wy0 - q.ps) / 2.0f;
        const uint32_t shade = q.it->dim ? 175 : 255;
        g = (gpr)(int32_t)call_game_stack(rdram, ctx, Borg8_DrawSimple, (uint32_t)g, (uint32_t)img, f32_bits(px),
                                          f32_bits(py), { f32_bits(sx), f32_bits(sy), shade, shade, shade, 255 });
    }
    // The bar itself: every piece over the portraits (their windows are clear), the next round's a little darker.
    copy_branding(rdram);
    for (const Placed& q : placed) {
        if (q.p->image < 0) {
            continue;
        }
        g = prompt_state(rdram, g, 255);
        put(rdram, g, 0xFA000000, q.it->dim ? 0xBEBEBEFF : 0xFFFFFFFF);
        g = draw_rgba16(rdram, g, q.p->image, q.x * hs, q.y * vs, sc * hs, sc * vs);
    }
    // The targets' pulse.
    g = rect_state(rdram, g);
    for (const Placed& q : placed) {
        if (q.it->kind == StripItem::Slot && q.targeted) {
            g = rect(rdram, g, q.wx0, q.wy0, q.wx1, q.wy1, 0xFFFFFF00u | (uint32_t)(70 * target_pulse()), hs, vs);
        }
    }
    // The words: "Round" over its number on each plate, "+N" on a plate of its own.
    const int word = branding_index("turn_round");
    for (const Placed& q : placed) {
        float centre = 0.0f;
        if (q.it->kind == StripItem::EndL) {
            centre = q.x + 12.4f * sc;
        }
        else if (q.it->kind == StripItem::Plate || q.it->kind == StripItem::More) {
            centre = q.x + 7.2f * sc;
        }
        else {
            continue;
        }
        g = prompt_state(rdram, g, 255);
        put(rdram, g, 0xFA000000, q.it->dim ? 0xC4C4C4FF : 0xFFFFFFFF);
        if (q.it->kind == StripItem::More) {
            const std::string text = "+" + std::to_string(q.it->number);
            g = draw_label(rdram, g, text, centre - label_texels(text) * sc / 2.0f, kCentreY - 5.4f * sc, sc, hs, vs);
            continue;
        }
        if (word >= 0) {
            const float ww = (ink_width(word) - 0.5f) * sc;
            g = draw_rgba16(rdram, g, word, (centre - ww / 2.0f - 0.5f * sc) * hs, (kCentreY - 8.4f * sc) * vs,
                            sc * hs, sc * vs);
        }
        const std::string number = std::to_string(q.it->number);
        g = draw_label(rdram, g, number, centre - label_texels(number) * sc / 2.0f, kCentreY - 3.9f * sc, sc, hs, vs);
    }
    if (wide) {
        g = hud_end(rdram, g);
    }
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}

// ---- Party portraits (field) ----
// While walking about the game draws the party's portraits in a row at the bottom (Portraits::DrawParty, func_8002583C:
// a white glow frame at x 84, 122, 160, 198 and each portrait 30 units square 6 inside it, half see-through; the row
// slides up into place, screen_bottom 0x800DB180 going from 240 to 185 by 4 a frame, and fades with the screen,
// gGlobals.brightness +0x2040). With the redrawn art (spitzdano: like the turn order bar) the row is drawn here instead:
// the turn bar's style at field size (tools/branding/turn_order.py pr_*: Codex's painted ends and slots, art/hud/source/
// party-row, else the bar's own pieces cut larger; a slot per member, 38 units each, so each portrait keeps its place,
// the leader's gold), the portraits opaque in their windows on a dark backing, an empty place an empty slot. gGlobals.party (0x800D9684) Members[0..3], each CharSheet's portrait at +0x44.
namespace {
    constexpr gpr kScreenBottom = (gpr)(int32_t)0x800DB180;  // u16
}

extern "C" int aidyn_party_row(uint8_t* rdram, recomp_context* ctx) {
    if (!redesigned_card()) return 0;
    const Piece& slot = piece("pr_slot");
    const Piece& end_l = piece("pr_end_l");
    const Piece& end_r = piece("pr_end_r");
    if (slot.image < 0 || end_l.image < 0 || end_r.image < 0) return 0;
    // The game's slide (its a1: 1 rising, 0 going down).
    uint16_t bottom = MEM_HU(0, kScreenBottom);
    if (ctx->r5 == 1 && bottom >= 0xBA) bottom -= 4;
    else if (ctx->r5 == 0 && bottom < 0xF0) bottom += 4;
    MEM_H(0, kScreenBottom) = (int16_t)bottom;
    gpr g = ctx->r4;
    // Slid all the way down: nothing drawn. The game's row is then just below the screen (y 240; an N64 TV's overscan
    // hid its edge anyway), but the redrawn slots are taller and centred on its portraits, so their tops would still
    // show as a sliver along the bottom edge (spitzdano, 2026-10-30).
    if (bottom >= 0xF0) {
        ctx->r2 = g;
        return 1;
    }
    const float bright = std::clamp(read_f32(rdram, (gpr)kGlobals + 0x2040), 0.0f, 1.0f);
    const uint32_t shade = (uint32_t)std::lround(255.0f * bright);
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    // Each slot centred where the game's portrait is: x 90 + 38 i, y bottom + 6, 30 square.
    const float wcx = (slot.x0 + slot.x1) / 2.0f, wcy = (slot.y0 + slot.y1) / 2.0f;
    const float cy = bottom + 6.0f + 15.0f, top = cy - wcy;
    auto slot_x = [&](int i) { return 90.0f + 38.0f * i + 15.0f - wcx; };
    const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
    g = rect_state(rdram, g);
    for (int i = 0; i < 4; i++) {
        const float x = slot_x(i);
        g = rect(rdram, g, x + slot.x0 - 1.0f, top + slot.y0 - 1.0f, x + slot.x1 + 1.0f, top + slot.y1 + 1.0f,
                 0x14141400u | shade, hs, vs);
    }
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    for (int i = 0; i < 4 && heap_pointer(party); i++) {
        const gpr member = MEM_W(4 * i, party);
        const gpr img = heap_pointer(member) ? MEM_W(0x44, member) : 0;
        if (!heap_pointer(img) || MEM_HU(0x0A, img) == 0 || MEM_HU(0x0C, img) == 0) continue;
        // filling the window and a unit more all round, so its soft edges go under the frame
        const float ps = std::max(slot.x1 - slot.x0, slot.y1 - slot.y0) + 1.0f;
        const float x = slot_x(i), px = x + wcx - ps / 2.0f, py = top + wcy - ps / 2.0f;
        g = (gpr)(int32_t)call_game_stack(rdram, ctx, Borg8_DrawSimple, (uint32_t)g, (uint32_t)img, f32_bits(px), f32_bits(py),
                                          { f32_bits(ps / MEM_HU(0x0A, img)), f32_bits(ps / MEM_HU(0x0C, img)), shade, shade,
                                            shade, 255 });
    }
    copy_branding(rdram);
    auto draw_piece = [&](const Piece& pc, float x, float y) {
        g = prompt_state(rdram, g, 255);
        put(rdram, g, 0xFA000000, shade << 24 | shade << 16 | shade << 8 | 0xFF);
        g = draw_rgba16(rdram, g, pc.image, x * hs, y * vs, hs, vs);
    };
    const float bar_y = top + slot.mid;  // the bar's middle row, for the ends
    draw_piece(end_l, slot_x(0) - end_l.w, bar_y - end_l.mid);
    const Piece& leader = piece("pr_slot_leader");  // the party's leader in gold, if painted (Codex)
    for (int i = 0; i < 4; i++) {
        draw_piece(i == 0 && leader.image >= 0 ? leader : slot, slot_x(i), top);
    }
    draw_piece(end_r, slot_x(3) + slot.w, bar_y - end_r.mid);
    // Life and stamina on the slots' bottom rails, the spells on their top rails (#85): the rails are the slot art's
    // rows 2 to 5 units under its window and the 7 over it.
    float win[4][4];
    for (int i = 0; i < 4; i++) {
        const float x = slot_x(i);
        win[i][0] = x + slot.x0, win[i][1] = top + slot.y0, win[i][2] = x + slot.x1, win[i][3] = top + slot.y1;
    }
    g = field_portrait_extras(rdram, ctx, g, win, 2.25f, 3.5f);
    ctx->r2 = g;
    return 1;
}

// DrawParty's return (0x80025C5C, aidyn.us.toml), the game's own row just drawn (g in v0; only reached when the redrawn
// row above isn't drawn): the life bars and spells (#85) inside its glow frames, under each portrait (x 90 + 38 i,
// y screen_bottom + 6, 30 square) and over it.
extern "C" void aidyn_party_row_end(uint8_t* rdram, recomp_context* ctx) {
    const uint16_t bottom = MEM_HU(0, kScreenBottom);
    if (bottom >= 0xF0) return;
    float win[4][4];
    for (int i = 0; i < 4; i++) {
        win[i][0] = 90.0f + 38.0f * i, win[i][1] = bottom + 6.0f, win[i][2] = win[i][0] + 30.0f, win[i][3] = bottom + 36.0f;
    }
    ctx->r2 = field_portrait_extras(rdram, ctx, ctx->r2, win, 1.25f, 3.6f);
}

// ---- ReChronicled page ----
// The pause menu's Menu page (WidgetOptionsMenu::MakeScrollList, func_8003F8C4: Load Game, Save Game, Options, Theater,
// Credits, Help; in a battle Options and Flee) gets one more entry, "ReChronicled", below Theater (in a battle at the
// end): aidyn.us.toml hooks the list's making after Theater is appended (0x8003FB0C) and where every list ends
// (0x8003FBC8, added there unless it already is; the list is made with room for eight instead of six), where it is
// made the game's way (new, WidgetClipText(text, 400), its id at +0x5E, then
// WidgetScrollMenu::Append; the list's colours are set after). A on it reaches PauseMenuSelectCallback
// (func_800403AC), which would stop the game on an id it doesn't know: hooked where it reads the id (0x80040438), ours
// opens the page and returns through the callback's own exit. The page is ours, drawn at the end of the frame on the
// pause menu's parchment: the list stays the menu's page but fades out under it (Utilities::SetAlpha) and back in when
// it closes, and the game gets no input meanwhile (aidyn::input::set_capture), so nothing it does with a button can
// reach a list that isn't there. Up / down choose a row, A or left / right change it, B (or Start) goes back. Each
// change is applied at once and written into settings.json: the sound (audio.enhanced), textures (every pack, HD save pictures, redrawn page
// words, the HD letters' widths; off: as the N64), vsync, the turn order, varied battle starts, the controls card, the other button prompts
// (menu hints, LB / RB at the page arrows, the party switch), the HUD at the screen
// edges, the draw distance, smooth walk cycles and the camera's right stick and its directions. The words are
// make_branding.py's rc_* pictures, tinted with the list's own colours (red-brown; the highlight pulsing brown to
// purple); the title is two halves (one picture would be more than a load of TMEM).
extern "C" void new_(uint8_t* rdram, recomp_context* ctx);  // the game's operator new (0x8008EEDC)
extern "C" void WidgetClipText__WidgetClipText(uint8_t* rdram, recomp_context* ctx);
extern "C" void WidgetScrollMenu__Apppend(uint8_t* rdram, recomp_context* ctx);
extern "C" void PlayAudioSound(uint8_t* rdram, recomp_context* ctx);

namespace aidyn {
    void refresh_textures();  // src/main/rt64_context.cpp
    void refresh_vsync();
    void refresh_aspect();
}

void report_problem(uint8_t* rdram, recomp_context* ctx);  // "Report a problem", below
void controls_open(uint8_t* rdram, recomp_context* ctx);     // "Controls page", below
void ach_open(uint8_t* rdram, recomp_context* ctx);          // "Achievements page and toast", below
gpr achievements_page(uint8_t* rdram, recomp_context* ctx, gpr g, uint32_t b, uint32_t pressed, uint32_t act);
bool ach_shown();
gpr controls_page(uint8_t* rdram, recomp_context* ctx, gpr g, uint32_t b, uint32_t pressed, uint32_t act);
void title_controls_open(uint8_t* rdram, recomp_context* ctx);
gpr title_controls_page(uint8_t* rdram, recomp_context* ctx, gpr g);
void title_ach_open(uint8_t* rdram, recomp_context* ctx);      // "Achievements page and toast", below
gpr title_ach_page(uint8_t* rdram, recomp_context* ctx, gpr g);
void title_updates_open(uint8_t* rdram, recomp_context* ctx);   // "Updates", below
bool title_panel_up();  // Controls, Achievements or Updates over the title menu (end of the file)
gpr title_updates_page(uint8_t* rdram, recomp_context* ctx, gpr g);
void title_display_open(uint8_t* rdram, recomp_context* ctx);   // "Display (title menu)", below
gpr title_display_page(uint8_t* rdram, recomp_context* ctx, gpr g);
bool fair_panel_open(uint8_t* rdram, recomp_context* ctx);       // "Fair play", below
gpr fair_panel(uint8_t* rdram, recomp_context* ctx, gpr g);
void fair_show(uint8_t* rdram, recomp_context* ctx);
void fair_fix_stats(uint8_t* rdram, recomp_context* ctx);
bool fair_rule_kept(int i);
void better_shops_tick(uint8_t* rdram);                            // "Better shops"
bool sparkle_on();                                                // "Treasure sparkle": this playthrough has it
void sparkle_turn_on(uint8_t* rdram, recomp_context* ctx);
bool stay_won_on();                                               // "Fights stay won": this playthrough has it
void stay_won_turn_off(uint8_t* rdram, recomp_context* ctx);

namespace {
    // The mouse pointer over one of the port's own lists (#44): when it has moved since this list last looked
    // (seen), the row under it (rows `step` apart from `top`, between `left` and `right`), or -1; x is where it is.
    struct PointerPick { bool moved = false; int row = -1; float x = 0.0f; };
    PointerPick pointer_pick(float top, float step, int count, float left, float right, uint32_t& seen) {
        PointerPick p;
        float x = 0.0f, y = 0.0f;
        uint32_t moves = 0;
        if (!aidyn::controls::pointer(&x, &y, &moves) || moves == seen) return p;
        seen = moves;
        p.moved = true;
        p.x = x;
        if (x < left || x > right) return p;
        const int i = (int)std::floor((y - top + 2.0f) / step);
        if (i >= 0 && i < count) p.row = i;
        return p;
    }
}

namespace {
    // Our entries' ids (the game's are 0xA0..0x17A and 9999), their texts and their pages' titles.
    constexpr uint16_t kRcId = 0x7A11, kDisplayId = 0x7A12, kAchMenuId = 0x7A16;
    constexpr gpr kRcText = (gpr)(int32_t)0x80F81100;           // the entries' texts (above the game's 15 MB), 0x20 each
    enum RcKind { kRcGameplay = 0, kRcDisplay = 1, kRcControls = 2, kRcAchievements = 3 };
    constexpr const char* kRcEntryText[] = { "ReChronicled", "Display" };
    constexpr uint16_t kRcEntryId[] = { kRcId, kDisplayId };
    constexpr gpr kBigAssMenu = (gpr)(int32_t)0x800D9558;       // gGlobals.BigAssMenu (the pause menu)
    constexpr gpr kSfx = (gpr)(int32_t)0x800D9380;              // gGlobals.SFXStruct
    // The list's colours (MakeScrollList: SetColor(COLOR_RED1), SetScrollMenuColors(COLOR_BROWN2, COLOR_PURPLE1, 0x14)):
    // red-brown, the highlighted entry pulsing from dark brown to purple and back over 20 frames each way.
    constexpr uint32_t kMenuInk = 0x825050, kMenuHighlight0 = 0x442A22, kMenuHighlight1 = 0x978DBF;
    constexpr float kRowsLeft = 76.0f, kRowsRight = 286.0f, kRowsTop = 54.0f, kRowStep = 16.0f;  // N64 pixels, 4:3

    // A row of steps (the draw distance, the walk speed): the setting, its steps and their words.
    struct RcSteps {
        float* value;
        const float* steps;
        const char* const* words;
        int n;
    };

    struct RcRow {
        const char* label;
        bool* flag;           // a switch; nullptr: steps
        const char* key;      // in settings.json's section (graphics unless the row says)
        void (*applied)(uint8_t* rdram);
        bool (*shown)() = nullptr;  // what the row shows when not just *flag (Widescreen: the picture really wide)
        const RcSteps* steps = nullptr;
        void (*action)(uint8_t* rdram, recomp_context* ctx) = nullptr;  // a row that does something (A), no value
        const char* on_word = "rc_on";    // a switch's values
        const char* off_word = "rc_off";
        const char* section = "graphics";
    };

    constexpr float kDistances[] = { 1.0f, 1.5f, 2.0f, 2.5f, 3.0f };
    constexpr const char* kDistanceWords[] = { "rc_dd_1", "rc_dd_15", "rc_dd_2", "rc_dd_25", "rc_dd_3" };
    // Anti-aliasing (MSAA) and Supersampling, two rows (spitzdano, 2026-10-30; one row of four levels before, which tied
    // MSAA 4x to supersampling 2x): the Ally X's Radeon 890M holds 120 with MSAA 4x alone and drops to the game's own 60
    // with supersampling 2x (RT64 skips every in-between frame it can't finish in time). Each row sets its own half
    // (src/main/main.cpp set_antialiasing). Supersampling stops at 2x: 3x took an RTX 3090 at 3440x1440 to 16-20 frames
    // a second in the pause menu (the game's picture behind the scroll is copied at the full supersampled size).
    constexpr float kMsaaSteps[] = { 0.0f, 2.0f, 4.0f, 8.0f };
    constexpr const char* kMsaaWords[] = { "rc_off", "rc_dd_2", "rc_x4", "rc_x8" };
    constexpr float kSupersamplingSteps[] = { 1.0f, 2.0f };
    constexpr const char* kSupersamplingWords[] = { "rc_off", "rc_dd_2" };
    // Resolution (2026-11-02): settings.json's render_height, 0 = auto (the window's own height, at most 2160). The steps
    // are the usual screen heights; a value written by hand shows as the nearest (0 stays Auto).
    constexpr float kResolutionSteps[] = { 0.0f, 720.0f, 1080.0f, 1440.0f, 2160.0f };
    constexpr const char* kResolutionWords[] = { "rc_res_auto", "rc_res_720", "rc_res_1080", "rc_res_1440", "rc_res_2160" };
    float resolution_step = 1080.0f;
    float msaa_step = 4.0f, supersampling_step = 2.0f;  // the rows' values, from settings.json when the page lists its rows
    // Frame rate (spitzdano, 2026-10-30): settings.json's fps_limit, 0 unlimited (aidyn::set_fps_limit). Nothing below
    // 60: the game makes 60 frames a second and the limit only holds back RT64's in-between ones (30 still showed 60).
    constexpr float kFpsSteps[] = { 60.0f, 90.0f, 100.0f, 120.0f, 144.0f, 175.0f, 240.0f, 0.0f };
    constexpr const char* kFpsWords[] = { "rc_fr_60", "rc_fr_90", "rc_fr_100", "rc_fr_120", "rc_fr_144", "rc_fr_175",
                                          "rc_fr_240", "rc_fr_unlimited" };
    float fps_step = 240.0f;  // the row's value, from settings.json when the page lists its rows
    constexpr float kWalkSpeeds[] = { 1.0f, 1.25f, 1.5f, 1.75f, 2.0f };
    constexpr float kPartySpeeds[] = { 1.0f, 1.5f, 2.0f, 3.0f };
    constexpr const char* kPartySpeedWords[] = { "rc_dd_1", "rc_dd_15", "rc_dd_2", "rc_dd_3" };
    constexpr float kEnemySpeeds[] = { 1.0f, 2.0f, 3.0f, 4.0f };
    constexpr const char* kEnemySpeedWords[] = { "rc_dd_1", "rc_dd_2", "rc_dd_3", "rc_x4" };
    constexpr const char* kWalkWords[] = { "rc_dd_1", "rc_ws_125", "rc_dd_15", "rc_ws_175", "rc_dd_2" };
    constexpr float kCameraSensitivities[] = { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f };
    constexpr const char* kCameraSensitivityWords[] = { "rc_cs_05", "rc_cs_075", "rc_cs_1", "rc_ws_125", "rc_dd_15",
                                                        "rc_ws_175", "rc_dd_2" };
    constexpr float kBattleCameraSensitivities[] = { 0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f };
    constexpr const char* kBattleCameraSensitivityWords[] = { "rc_cs_025", "rc_cs_05", "rc_cs_075", "rc_cs_1", "rc_ws_125",
                                                              "rc_dd_15", "rc_ws_175", "rc_dd_2" };

    std::vector<RcRow> rc_rows(int kind) {
        auto& gfx = aidyn::settings::graphics_rw();
        static const RcSteps distance = { &gfx.draw_distance, kDistances, kDistanceWords, (int)std::size(kDistances) };
        static const RcSteps walk = { &gfx.walk_speed, kWalkSpeeds, kWalkWords, (int)std::size(kWalkSpeeds) };
        static const RcSteps camera_sensitivity = { &gfx.camera_sensitivity, kCameraSensitivities, kCameraSensitivityWords,
                                                    (int)std::size(kCameraSensitivities) };
        static const RcSteps battle_camera_sensitivity = { &gfx.battle_camera_sensitivity, kBattleCameraSensitivities,
                                                           kBattleCameraSensitivityWords, (int)std::size(kBattleCameraSensitivities) };
        auto& game = aidyn::settings::game_rw();
        static const RcSteps party = { &game.combat_party_speed, kPartySpeeds, kPartySpeedWords, (int)std::size(kPartySpeeds) };
        static const RcSteps enemy = { &game.combat_enemy_speed, kEnemySpeeds, kEnemySpeedWords, (int)std::size(kEnemySpeeds) };
        if (kind == kRcDisplay) {
            static const RcSteps msaa = { &msaa_step, kMsaaSteps, kMsaaWords, (int)std::size(kMsaaSteps) };
            static const RcSteps supersampling = { &supersampling_step, kSupersamplingSteps, kSupersamplingWords,
                                                   (int)std::size(kSupersamplingSteps) };
            msaa_step = (float)gfx.msaa;  // shown as the nearest step (settings.json may hold 3x or 4x supersampling)
            supersampling_step = (float)gfx.supersampling;
            static const RcSteps resolution = { &resolution_step, kResolutionSteps, kResolutionWords,
                                                (int)std::size(kResolutionSteps) };
            resolution_step = gfx.render_height == 0 ? 0.0f : (float)gfx.render_height;
            if (gfx.render_height != 0) {  // not "near": a macro in windows.h
                int pick = 1;
                for (int i = 2; i < (int)std::size(kResolutionSteps); i++) {
                    if (std::fabs(kResolutionSteps[i] - gfx.render_height) < std::fabs(kResolutionSteps[pick] - gfx.render_height)) pick = i;
                }
                resolution_step = kResolutionSteps[pick];
            }
            static const RcSteps fps = { &fps_step, kFpsSteps, kFpsWords, (int)std::size(kFpsSteps) };
            {  // the step nearest settings.json's fps_limit (it may hold any rate)
                const int have = gfx.fps_limit;
                int pick = (int)std::size(kFpsSteps) - 1;  // not "near": a macro in windows.h
                for (int i = 0; have != 0 && i < (int)std::size(kFpsSteps) - 1; i++) {
                    if (pick == (int)std::size(kFpsSteps) - 1 || std::abs(kFpsSteps[i] - have) < std::abs(kFpsSteps[pick] - have)) pick = i;
                }
                fps_step = kFpsSteps[pick];
            }
            return {
                { "rc_widescreen", &gfx.widescreen, "widescreen",
                  [](uint8_t*) { aidyn::settings::apply_widescreen(); aidyn::refresh_aspect(); },
                  [] { return aidyn::settings::graphics().aspect != aidyn::settings::Aspect::Original; } },
                { "rc_textures", &gfx.textures, "textures", [](uint8_t* rdram) { aidyn::refresh_textures(); apply_font_widths(rdram); } },
                { "rc_vsync", &gfx.vsync, "vsync", [](uint8_t*) { aidyn::refresh_vsync(); } },
                { "rc_window", &gfx.fullscreen, "fullscreen", nullptr, nullptr, nullptr, nullptr, "rc_borderless", "rc_windowed" },
                { "rc_frame_rate", nullptr, "", [](uint8_t*) { aidyn::set_fps_limit((int)fps_step); }, nullptr, &fps },
                { "rc_fps", &gfx.fps_counter, "fps_counter", nullptr },
                { "rc_hud_edges", &gfx.hud_at_edges, "hud_at_edges", nullptr },
                { "rc_draw_distance", nullptr, "draw_distance", nullptr, nullptr, &distance },
                { "rc_resolution", nullptr, "", [](uint8_t*) { aidyn::set_render_height((int)resolution_step); }, nullptr,
                  &resolution },
                { "rc_anti_aliasing", nullptr, "", [](uint8_t*) {
                      aidyn::set_antialiasing((int)msaa_step, aidyn::settings::graphics().supersampling);
                  }, nullptr, &msaa },
                { "rc_supersampling", nullptr, "", [](uint8_t*) {
                      aidyn::set_antialiasing(aidyn::settings::graphics().msaa, (int)supersampling_step);
                  }, nullptr, &supersampling },
            };
        }
        auto& sound = aidyn::settings::audio_rw();
        std::vector<RcRow> rows = {
            { "rc_sound", &sound.enhanced, "enhanced", nullptr, nullptr, nullptr, nullptr, "rc_enhanced", "rc_dd_1", "audio" },
            { "rc_turn_order", &gfx.turn_order, "turn_order", nullptr },
            { "rc_walk_speed", nullptr, "walk_speed", nullptr, nullptr, &walk },
            { "rc_combat_speed", nullptr, "combat_party_speed", nullptr, nullptr, &party, nullptr, "rc_on", "rc_off", "game" },
            { "rc_enemy_turns", nullptr, "combat_enemy_speed", nullptr, nullptr, &enemy, nullptr, "rc_on", "rc_off", "game" },
            { "rc_battle_starts", &game.varied_battle_starts, "varied_battle_starts", nullptr, nullptr, nullptr, nullptr, "rc_on",
              "rc_off", "game" },
            { "rc_controls_card", &gfx.controls_card, "controls_card", nullptr },
            { "rc_button_prompts", &gfx.button_prompts, "button_prompts", nullptr },
            { "rc_tabbed_lists", &gfx.tabbed_lists, "tabbed_lists", nullptr },
            { "rc_combat_log", &gfx.combat_log, "combat_log", nullptr },
            { "rc_combat_info", &gfx.combat_descriptions, "combat_descriptions", nullptr },
            { "rc_damaged_portraits", &gfx.damaged_portraits, "damaged_portraits", nullptr },
            { "rc_field_bars", &gfx.field_bars, "field_bars", nullptr },
            { "rc_spell_effects", &gfx.spell_effects, "spell_effects", nullptr },
            { "rc_smooth_loops", &gfx.smooth_animation_loops, "smooth_animation_loops", nullptr },
            { "rc_stick_camera", &gfx.right_stick_camera, "right_stick_camera", nullptr },
            { "rc_camera_sensitivity", nullptr, "camera_sensitivity", nullptr, nullptr, &camera_sensitivity },
            { "rc_battle_camera", nullptr, "battle_camera_sensitivity", nullptr, nullptr, &battle_camera_sensitivity },
            { "rc_invert_x", &gfx.camera_invert_x, "camera_invert_x", nullptr },
            { "rc_invert_y", &gfx.camera_invert_y, "camera_invert_y", nullptr },
            { "rc_controls", nullptr, "", nullptr, nullptr, nullptr, controls_open },
            { "rc_fair_play", nullptr, "", nullptr, nullptr, nullptr, fair_show },
            { "rc_sparkle", nullptr, "", nullptr, sparkle_on, nullptr, sparkle_turn_on },
            { "rc_stay_won", nullptr, "", nullptr, stay_won_on, nullptr, stay_won_turn_off },
            { "rc_report", nullptr, "", nullptr, nullptr, nullptr, report_problem },
        };
        if (aidyn_restored_samples_available()) {  // the rechronicled-samples pack ("Restored instrument samples")
            rows.insert(rows.begin() + 1, { "rc_instruments", &sound.restored_samples, "restored_samples", nullptr,
                                            nullptr, nullptr, nullptr, "rc_restored", "rc_dd_1", "audio" });
        }
        return rows;
    }

    bool rc_on(const RcRow& r) {
        return r.shown != nullptr ? r.shown() : *r.flag;
    }

    int step_index(const RcSteps& s) {
        int best = 0;
        for (int i = 0; i < s.n; i++) {
            if (std::fabs(s.steps[i] - *s.value) < std::fabs(s.steps[best] - *s.value)) best = i;
        }
        return best;
    }

    struct RcPage {
        bool open = false, closing = false;
        gpr menu = 0, sub = 0, list = 0;  // the WidgetOptionsMenu, its substruct and its list
        int fade = 0;                     // 0..255, like the menu's own fades (60 a frame)
        int kind = kRcGameplay;
        uint32_t held = 0;                // last frame's buttons (N64 bits; the stick as D-pad bits)
        int repeat = 0;                   // frames up / down / left / right have been held
        int pulse = 0;                    // frames since opening: the highlight's colour
    } rc;
    int rc_row[3] = { 0, 0, 0 };             // each page's highlighted row, kept between visits
    int rc_top[3] = { 0, 0, 0 };             // and its first row shown
    // A page shows ten rows, 14 apart (spitzdano: the page had filled up, 8 apart); more scroll, with a bar at the right.
    constexpr int kRcVisible = 10;
    constexpr float kRcStep = 14.0f;

    uint32_t rc_highlight() {
        const int k = rc.pulse % 40;
        const float t = (k < 20 ? k : 40 - k) / 20.0f;
        uint32_t out = 0;
        for (int shift = 0; shift < 24; shift += 8) {
            const float a = (float)((kMenuHighlight0 >> shift) & 0xFF), b = (float)((kMenuHighlight1 >> shift) & 0xFF);
            out |= (uint32_t)(a + (b - a) * t + 0.5f) << shift;
        }
        return out;
    }

    void rc_sound(uint8_t* rdram, recomp_context* ctx, uint32_t id, uint32_t volume) {
        call_game_stack(rdram, ctx, PlayAudioSound, (uint32_t)kSfx, id, 0, 0x3F800000u /* 1.0f */, { volume, 0 });
    }

    void rc_change(uint8_t* rdram, const RcRow& r, int step) {
        auto& gfx = aidyn::settings::graphics_rw();
        if (r.flag != nullptr) {
            *r.flag = !rc_on(r);
            if (r.flag == &gfx.controls_card) {
                aidyn::input::set_controls_card(*r.flag);  // its own state in input.cpp, and saved
            } else if (r.flag == &gfx.fullscreen) {
                aidyn::set_borderless(*r.flag);  // through RT64, and saved (src/main/main.cpp)
            } else {
                aidyn::settings::save_bool(r.section, r.key, *r.flag);
            }
        } else {
            const RcSteps& s = *r.steps;
            *s.value = s.steps[(step_index(s) + step + s.n) % s.n];
            if (*r.key != '\0') {  // (Anti-aliasing, Supersampling and Resolution save through their own setters)
                aidyn::settings::save_number(r.section, r.key, *s.value);
            }
        }
        if (r.applied != nullptr) {
            r.applied(rdram);
        }
    }

    // Still on the pause menu's Menu page, with the list we hid?
    bool rc_still_there(uint8_t* rdram) {
        const gpr big = MEM_W(0, kBigAssMenu);
        const gpr pause = heap_pointer(big) ? MEM_W(0x40, big) : 0;
        return heap_pointer(pause) && MEM_W(0, pause) == rc.menu && heap_pointer(rc.sub) && MEM_W(0x10, rc.sub) == rc.list;
    }

    void rc_end() {
        rc = RcPage{};
        aidyn::input::set_capture(false);
    }
}

namespace {
    bool rc_entry_added = false;  // this MakeScrollList has added ours (after Theater)
}

// MakeScrollList: after Theater is appended, and where the list ends (s1 the substruct, list at +0): Display, then
// ReChronicled.
extern "C" void aidyn_rc_entry(uint8_t* rdram, recomp_context* ctx) {
    const gpr list = MEM_W(0, ctx->r17);
    if (!heap_pointer(list)) {
        return;
    }
    rc_entry_added = true;
    for (int kind : { kRcDisplay, kRcGameplay }) {
        const gpr text = kRcText + 0x20 * kind;
        for (size_t i = 0; i <= std::strlen(kRcEntryText[kind]); i++) {
            MEM_B(i, text) = (int8_t)kRcEntryText[kind][i];
        }
        const gpr memory = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
        if (!heap_pointer(memory)) {
            return;
        }
        const gpr entry = (gpr)(int32_t)call_game(rdram, ctx, WidgetClipText__WidgetClipText, (uint32_t)memory, (uint32_t)text, 400);
        MEM_H(0x5E, entry) = (int16_t)kRcEntryId[kind];
        call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)entry);
    }
}

void quit_entry(uint8_t* rdram, recomp_context* ctx, gpr list);      // "Quit to Title", below
void ach_menu_entry(uint8_t* rdram, recomp_context* ctx, gpr list);  // the same place: Achievements, after Help

extern "C" void aidyn_rc_entry_end(uint8_t* rdram, recomp_context* ctx) {
    if (!rc_entry_added) {
        aidyn_rc_entry(rdram, ctx);  // a battle's list: Theater isn't in it
    }
    rc_entry_added = false;
    ach_menu_entry(rdram, ctx, MEM_W(0, ctx->r17));
    quit_entry(rdram, ctx, MEM_W(0, ctx->r17));
}

// PauseMenuSelectCallback, the Menu page's entry chosen: v1 its id, s0 the substruct, s2 the WidgetOptionsMenu.
// 1: ours, the menu stays; 2: ours, the menu closes (the hook returns s2, as Help and Flee do).
bool quick_load_chosen(uint8_t* rdram, recomp_context* ctx, uint32_t id);  // "Quick and auto saves", below
int quit_chosen(uint8_t* rdram, recomp_context* ctx, uint32_t id);         // "Quit to Title", below

extern "C" int aidyn_rc_select(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t id = ctx->r3 & 0xFFFF;
    if (!rc.open && quick_load_chosen(rdram, ctx, id)) {
        return 1;
    }
    if (!rc.open) {
        if (const int quit = quit_chosen(rdram, ctx, id)) {
            return quit;
        }
    }
    if ((id != kRcId && id != kDisplayId && id != kAchMenuId) || rc.open) {
        return 0;
    }
    rc.open = true;
    rc.kind = id == kDisplayId ? kRcDisplay : kRcGameplay;
    rc.closing = false;
    rc.menu = ctx->r18;
    rc.sub = ctx->r16;
    rc.list = MEM_W(0x10, rc.sub);
    rc.fade = 0;
    rc.held = 0xFFFFFFFF;  // the A that chose it is still down: wait for it to come up
    aidyn::input::set_capture(true);
    if (id == kAchMenuId) ach_open(rdram, ctx);  // the list, straight from the Menu page
    return 1;
}

// Graphics__EndList: the page, over everything.
gpr aidyn_rc_page(uint8_t* rdram, recomp_context* ctx, gpr g) {
    g = title_controls_page(rdram, ctx, g);
    g = title_ach_page(rdram, ctx, g);
    g = title_updates_page(rdram, ctx, g);
    g = title_display_page(rdram, ctx, g);
    {  // the title menu's list under a panel: see-through meanwhile (its last entries showed below the panel)
        extern gpr title_menu_list;
        static bool hidden = false;
        const gpr title_screen = MEM_W(0, (gpr)(int32_t)0x800D9590);  // gGlobals.titleScreen (kTitleScreen, below)
        const bool up = title_panel_up() && heap_pointer(title_screen) && heap_pointer(title_menu_list);
        if (up) {
            call_game(rdram, ctx, Utilities__SetAlpha, (uint32_t)title_menu_list, 0);
            hidden = true;
        } else if (hidden) {
            if (heap_pointer(title_screen) && heap_pointer(title_menu_list)) {
                call_game(rdram, ctx, Utilities__SetAlpha, (uint32_t)title_menu_list, 0xFF);
            }
            hidden = false;
        }
    }
    g = fair_panel(rdram, ctx, g);
    if (!rc.open) {
        return g;
    }
    if (!rc_still_there(rdram)) {
        rc_end();
        return g;
    }
    // Input (the game gets none while capturing).
    uint32_t b = 0;
    float sx = 0.0f, sy = 0.0f;
    aidyn::input::captured(&b, &sx, &sy);
    if (sy > 0.5f) b |= 0x0800;
    if (sy < -0.5f) b |= 0x0400;
    if (sx < -0.5f) b |= 0x0200;
    if (sx > 0.5f) b |= 0x0100;
    const uint32_t pressed = rc.held == 0xFFFFFFFF ? 0 : (b & ~rc.held);
    rc.held = (rc.held == 0xFFFFFFFF && (b & 0x8000)) ? 0xFFFFFFFF : b;
    const uint32_t dirs = b & 0x0F00;
    rc.repeat = dirs != 0 ? rc.repeat + 1 : 0;
    const uint32_t repeated = (rc.repeat > 24 && rc.repeat % 6 == 0) ? dirs : 0;
    const uint32_t act = pressed | repeated;
    if (rc.kind == kRcControls) {
        return controls_page(rdram, ctx, g, b, pressed, act);
    }
    if (rc.kind == kRcAchievements) {
        return achievements_page(rdram, ctx, g, b, pressed, act);
    }
    const std::vector<RcRow> rows = rc_rows(rc.kind);
    const int n = (int)rows.size(), shown = std::min(n, kRcVisible);
    int& row = rc_row[rc.kind];
    int& top = rc_top[rc.kind];
    row = std::min(row, n - 1);
    top = std::clamp(top, 0, n - shown);
    if (!rc.closing && rc.fade == 255) {  // the pointer over a row highlights it (A, or a click, then acts on it)
        static uint32_t seen = 0;
        const PointerPick p = pointer_pick(kRowsTop, kRcStep, shown, kRowsLeft - 8.0f, kRowsRight + 4.0f, seen);
        if (p.row >= 0 && top + p.row != row) { row = top + p.row; rc_sound(rdram, ctx, 0x73B, 30); }
    }
    if (!rc.closing && rc.fade == 255) {
        if (act & 0x0800) { row = (row + (int)rows.size() - 1) % (int)rows.size(); rc_sound(rdram, ctx, 0x73B, 30); }
        if (act & 0x0400) { row = (row + 1) % (int)rows.size(); rc_sound(rdram, ctx, 0x73B, 30); }
        if (rows[row].action != nullptr) {
            if (pressed & 0x8000) rows[row].action(rdram, ctx);
        }
        else if (act & 0x8000) { rc_change(rdram, rows[row], 1); rc_sound(rdram, ctx, 0x740, 60); }
        else if (act & 0x0300) { rc_change(rdram, rows[row], (act & 0x0200) ? -1 : 1); rc_sound(rdram, ctx, 0x740, 60); }
        if (pressed & (0x4000 | 0x1000)) {  // B, Start: back to the list
            rc.closing = true;
            rc_sound(rdram, ctx, 0x741, 60);
        }
    }
    if (row < top) top = row;
    if (row >= top + shown) top = row - shown + 1;
    // Fades: the page in over the list, or out.
    rc.fade = std::clamp(rc.fade + (rc.closing ? -60 : 60), 0, 255);
    call_game(rdram, ctx, Utilities__SetAlpha, (uint32_t)rc.list, (uint32_t)(255 - rc.fade));
    if (rc.closing && rc.fade == 0) {
        // The game gets input back once every button is up: the B still held would be a new press to it (and leave
        // the pause menu).
        if (b == 0) {
            rc_end();
        }
        return g;
    }
    // Draw: the title, a row each (its name at the left, its value at the right), the hints.
    copy_branding(rdram);
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    auto ink = [&](uint32_t rgb) {
        g = prompt_state(rdram, g, (uint8_t)rc.fade);
        put(rdram, g, 0xFA000000, rgb << 8 | (uint32_t)rc.fade);  // gDPSetPrimColor: the tint
    };
    auto word = [&](const char* name, float x, float y, bool right) {
        const int i = branding_index(name);
        if (i >= 0) {
            g = draw_rgba16(rdram, g, i, (right ? x - ink_width(i) : x) * hs, y * vs, hs, vs);
        }
    };
    // Centred on the parchment right of the scroll's roller (the rows), like the Menu page's title and list.
    const float centre = (kRowsLeft + kRowsRight) / 2.0f;
    rc.pulse++;
    g = prompt_state(rdram, g, (uint8_t)rc.fade);
    if (rc.kind == kRcDisplay) {
        const int title = branding_index("rc_title_display");
        if (title >= 0) {
            word("rc_title_display", centre - aidyn::branding::kImages[title].w / 2.0f, kRowsTop - 31.0f, false);
        }
    } else {
        const int title_l = branding_index("rc_title_l"), title_r = branding_index("rc_title_r");  // halves: 4 KB of TMEM each
        if (title_l >= 0 && title_r >= 0) {
            const float w = aidyn::branding::kImages[title_l].w, x = centre - w;
            word("rc_title_l", x, kRowsTop - 31.0f, false);
            word("rc_title_r", x + w, kRowsTop - 31.0f, false);
        }
    }
    for (int k = top; k < top + shown; k++) {
        const RcRow& r = rows[k];
        const float y = kRowsTop + kRcStep * (k - top);
        ink(k == row ? rc_highlight() : kMenuInk);
        word(r.label, kRowsLeft, y, false);
        if (r.action == nullptr || r.shown != nullptr) {  // (an action row with a value: Treasure sparkle)
            word(r.flag != nullptr || r.steps == nullptr ? (rc_on(r) ? r.on_word : r.off_word) : r.steps->words[step_index(*r.steps)],
                 kRowsRight, y, true);
        }
    }
    if (n > shown) {  // the scroll bar: the track the rows' height, the thumb where the shown rows are
        const int bar = branding_index("ach_bar");
        if (bar >= 0) {
            const auto& img = aidyn::branding::kImages[bar];
            const float x = kRowsRight + 6.0f, y0 = kRowsTop + 1.0f, h = kRcStep * shown - 4.0f, w = 2.0f;
            const float th = std::max(8.0f, h * shown / n), ty = y0 + (h - th) * top / (float)(n - shown);
            g = tinted_image_state(rdram, g, 0xC8B494u << 8 | (uint32_t)(rc.fade * 7 / 8));
            g = draw_rgba16(rdram, g, bar, x * hs, y0 * vs, w / img.w * hs, h / img.h * vs);
            g = tinted_image_state(rdram, g, (uint32_t)kMenuInk << 8 | (uint32_t)rc.fade);
            g = draw_rgba16(rdram, g, bar, x * hs, ty * vs, w / img.w * hs, th / img.h * vs);
        }
    }
    g = prompt_state(rdram, g, (uint8_t)rc.fade);
    const int change = branding_index("rc_hint_change"), back = branding_index("rc_hint_back");
    if (change >= 0 && back >= 0) {
        const float gap = 24.0f, x = centre - (ink_width(change) + ink_width(back)) * kPromptScale / 2.0f - gap / 2.0f;
        const float y = kRowsTop + kRcStep * shown + 6.0f;
        g = draw_prompt(rdram, g, change, x * hs, y * vs, hs, vs);
        g = draw_prompt(rdram, g, back, (x + ink_width(change) * kPromptScale + gap) * hs, y * vs, hs, vs);
    }
    return g;
}

// ---- Graphics option ----
// The game's Options screen (title and pause menu) had a Graphics row: Normal Resolution or, with the Expansion Pak,
// High Resolution (a 512-wide frame; a third mode, 32-bit colour, is never offered). Here the renderer already draws
// at render_height in full colour, and the wide frame only stretched the HUD and menus off the picture, so the row is
// gone and the mode is always normal (aidyn.us.toml: Graphics::SetGfxMode and ResolutionSelect, and up / down skip
// the row as the game does without an Expansion Pak). The constructor is hooked after it links its rows: the Graphics
// title and its value move below the screen, and the Game title and Rename Character (pause menu only) move up into
// their place. OptionsConfigSubstruct: AudioTitle +0, GraphicsTitle +4, GameTitle +8, optionTitles[4] +0xC.
extern "C" void BaseWidget__SetCoords(uint8_t* rdram, recomp_context* ctx);

extern "C" void aidyn_options_no_graphics(uint8_t* rdram, recomp_context* ctx) {
    const gpr widget = ctx->r20;  // s4: the WidgetOptionsConfig
    const gpr sub = heap_pointer(widget) ? MEM_W(0x40, widget) : 0;
    if (!heap_pointer(sub)) {
        return;
    }
    const gpr graphics = MEM_W(0x4, sub), value = MEM_W(0x14, sub), game = MEM_W(0x8, sub), rename = MEM_W(0x18, sub);
    if (!heap_pointer(graphics) || !heap_pointer(value)) {
        return;
    }
    auto move = [&](gpr w, int dy) {
        call_game(rdram, ctx, BaseWidget__SetCoords, (uint32_t)w, (uint32_t)(int32_t)MEM_H(0x60, w),
                  (uint32_t)(int32_t)(MEM_H(0x62, w) + dy));
    };
    const int up = heap_pointer(game) ? MEM_H(0x62, game) - MEM_H(0x62, graphics) : 0;
    move(graphics, 600);
    move(value, 600);
    if (heap_pointer(game)) {
        move(game, -up);
    }
    if (heap_pointer(rename)) {
        move(rename, -up);
    }
}

// ---- Pause scroll ----
// The pause pages are one long parchment (PauseBGOptions, PauseBGStats, PauseBGMap) drawn through that clip, and the
// scroll's wooden rollers are a 3D model (the pause substruct's borg7) moved sideways per page (scrollSpeed, +0x2C:
// 27 on the Menu page, 0 on the equipment page, -26 on the map; scroll_floats). On the Menu page the left roller sits
// at x 22..64 and the parchment still ran on to the screen's edge behind it; on the map page, the same past the right
// roller. PauseWidget::Render is hooked before it draws its children (aidyn.us.toml) to keep the clip between the
// rollers' middles, measured in game: x 42.9 for the left one at 27, 292.3 for the right one at -26, moving 11 px a
// unit (so they follow the page turns; on the equipment page both are off the screen). Only with the pause menu at
// 4:3 (menus_4_3, the default), where the 3D and the pages share a frame. Past the rollers the screen's picture shows:
// draw_screenshot_background drew only its top and bottom 40 rows once the menu was open (black between, where the
// parchment covered it), and now always draws it whole (aidyn.us.toml).
extern "C" void aidyn_pause_clip(uint8_t* rdram, recomp_context* ctx) {
    const auto& gfx = aidyn::settings::graphics();
    if (!gfx.menus_4_3 && gfx.aspect != aidyn::settings::Aspect::Original) {
        return;
    }
    const gpr sub = MEM_W(0x40, ctx->r16);  // s0: the PauseWidget
    if (!heap_pointer(sub)) {
        return;
    }
    const float s = read_f32(rdram, sub + 0x2C);
    const int left = (int)std::lround(42.9f + (s - 27.0f) * 11.0f), right = (int)std::lround(292.3f + (s + 26.0f) * 11.0f);
    const int x0 = (int16_t)ctx->r6, x1 = (int16_t)MEM_W(0x10, ctx->r29);
    ctx->r6 = std::max(x0, left);
    MEM_W(0x10, ctx->r29) = std::min(x1, right);
}

// ---- Help book ----
// The pause menu's Help is a dialogue (BORG13_HelpMenu, asset 0x54B): commands of 0x38 bytes (text at +0x20, an s16
// offset into the text block, its length a u16 at +0x22; next command +0x28; a menu's other choices +0x29..+0x2F
// with its own index at +0x30; +0x31 0x8 for a menu, 0x1 otherwise; ops at +0: {u16 value, u8 command}, 2 = go to
// command `value`, 34 = end). Its words were written for the N64: "the \x7F BUTTON" (the text's escapes become the
// button icons, now the Xbox ones: the BUTTON after them is dropped), "the Control Stick" (the left stick here), and
// C-left to pick a target (View shows the controls card here: RT does it). The L and R icons (\x88, \x89)
// don't show in the book's text, so LB and RB are written as words. get_borg13 is hooked as it returns
// the loaded book: its commands and text are copied above the game's 15 MB with those words changed and a
// ReChronicled topic added before Exit Help (this edition's camera, fast-forward, controls card, menus, saving, combat and
// keyboard), and the book points at the copies. Only the book as the 1.0 ROM has it (229 commands) is changed.
namespace {
    constexpr gpr kHelpCmds = (gpr)(int32_t)0x80F90000;  // up to 255 commands
    constexpr gpr kHelpText = (gpr)(int32_t)0x80F94000;  // up to 0xC000 bytes
    constexpr int kCmdSize = 0x38;

    struct HelpNode {
        std::string text;
        int next = 255;           // +0x28
        int choices[7] = { 255, 255, 255, 255, 255, 255, 255 };
        bool menu = false;
        int go_to = -1;           // an op "go to" (Back)
    };

    std::string replace_all(std::string s, const std::string& from, const std::string& to) {
        for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) {
            s.replace(at, from.size(), to);
        }
        return s;
    }

    std::string help_words(std::string s) {
        s = replace_all(s, "\\x82 BUTTON", "\\x81");  // pick a target: RT (C-right), not View
        for (const char* code : { "7F", "80", "81", "83", "84", "85", "86", "87", "88", "89" }) {
            s = replace_all(s, std::string("\\x") + code + " BUTTON", std::string("\\x") + code);
        }
        s = replace_all(s, "the Control Stick", "the left stick");
        return replace_all(s, "Control Stick", "left stick");
    }

    // The ReChronicled topic: a menu of subjects, each one or more pages, then Back to the topics.
    struct HelpSubject {
        const char* name;
        std::vector<const char*> pages;
    };
    const HelpSubject kHelpSubjects[] = {
        { "Camera", {
            "Turn the camera around the party with the right stick, and tilt it up or down. Once turned, the camera "
            "keeps that direction while you walk. Click the right stick to bring it back behind the party.",
            "Holding RB and moving the left stick still works the game's own camera. The right-stick camera can be "
            "turned off, made faster or slower (Walking and Battle camera sensitivity, each its own), and either of its "
            "directions inverted, on the ReChronicled page of the Menu." } },
        { "Fast-Forward", {
            "Click the left stick to make everything run three times faster: long walks, fights and scenes. Click it "
            "again to go back to normal speed. Two chevrons at the top right of the screen show when it is on. "
            "In a conversation, \\x85 skips it until you are asked something.",
            "In combat, Combat speed and Enemy turns on the ReChronicled page make each side's turns faster on "
            "their own. They don't add up with fast-forward: whichever is faster is used, so with Enemy turns at "
            "4x, fast-forward (3x) doesn't speed up the enemies any more." } },
        { "Controls Card", {
            "While you walk and in combat, a card at the left edge of the screen lists what the buttons do there. "
            "Press \\x82 to hide it or show it again; your choice is remembered.",
            "The menus also show button hints, such as \\x7F Equip or Lists. The card and the hints can each be "
            "turned off on the ReChronicled page of the Menu." } },
        { "Menus", {
            "In the pause menu, flick the right stick left or right to turn the scroll to the previous or next page. "
            "On the equipment page, in shops and with trainers, \\x87 and \\x81 choose the previous or next member of your party.",
            "The pause menu's lists are the Inventory, Spells and Character. \\x86 left and right moves between them.",
            "The Inventory and Spells lists have tabs: \\x88 and \\x89 change them. \\x83 changes the order (the game's own, by type "
            "or by name) and \\x84 switches Details on or off: with it on, what the highlighted item, spell or skill is and does "
            "shows on the left, in place of the paper doll, and what your party member wears is compared with it. "
            "With a mouse, point at a row to highlight it and click a tab.",
            "The Character page has the six attributes above the skills, with what equipment adds or takes away. "
            "Press \\x86 up from the first skill to move onto the attributes and choose one with left and right: \\x7F "
            "shows what the next point costs, and \\x7F again raises it, using the experience you have unspent. "
            "\\x86 down goes back to the skills.",
            "The Menu page's Display and ReChronicled entries hold this edition's options: widescreen, the new "
            "textures, the draw distance, the turn order and more. Each change takes effect at once." } },
        { "Saving", {
            "Press LB while walking about to quicksave, and RB twice to load the newest quicksave or autosave (what "
            "you haven't saved is lost). The game also saves by itself when you arrive in another "
            "area and after every ten minutes of walking about, keeping the last two of these autosaves.",
            "Quick Load on the Menu page loads the newest quicksave or autosave; Continue on the title screen loads "
            "your newest save of any kind. They are kept apart from the Controller Pak, which still holds the saves "
            "made with Save Game.",
            "Load Game and Quick Load work during a fight too. Quit to Title, last on the Menu page, ends the game "
            "without closing it: choose it twice, as anything not saved is lost. Quit Game on the title screen "
            "closes it." } },
        { "Combat", {
            "A strip across the top of the screen shows the order of the round's turns, from whoever acts now, then "
            "the next round, dimmed. Quick fighters act two or three times a round. Whoever you are targeting flashes "
            "on their portrait and in the strip.",
            "Hold \\x84 for spells and skills, or \\x83 for items, choose with the left stick and let go to use it; a "
            "quick tap uses the last one again. \\x87 ends a character's turn.",
            "With a bow or a thrown weapon, \\x86 left and right step through the targets in reach, and the aiming "
            "marker follows how far you push the left stick. A blue zZ on a portrait means that fighter is out of "
            "stamina: they take more damage, hit more weakly and can't cast until they rest." } },
        { "Keyboard and PC", {
            "@KEYS@",
            "F1 opens this edition's manual in your web browser. F11, or Alt and Enter, switches between a window and "
            "the full screen (borderless), as does Window on the Display page; it's remembered." } },
    };
}

extern "C" void aidyn_help_book(uint8_t* rdram, uint32_t index, gpr header) {
    help_book_loaded = index == 0x54B;  // each dialogue loaded: is it the Help book (aidyn_prompts: B closes that one)
    if (index != 0x54B || !heap_pointer(header)) {
        return;
    }
    const gpr book = MEM_W(0x10, header);  // Borg13Data
    if (!heap_pointer(book) || MEM_W(0, book) == kHelpCmds || MEM_BU(0x12, book) != 229) {
        return;
    }
    const gpr cmds = MEM_W(0, book), text = MEM_W(8, book);
    auto text_of = [&](gpr cmd) {
        std::string s;
        const int at = MEM_H(0x20, cmd), len = MEM_HU(0x22, cmd);
        for (int i = 0; at >= 0 && i < len; i++) {
            s += (char)MEM_B(at + i, text);
        }
        return s;
    };
    if (text_of(cmds) != "Select a help topic:") {
        return;
    }
    std::vector<std::string> texts;
    for (int i = 0; i < 229; i++) {
        const gpr from = cmds + kCmdSize * i, to = kHelpCmds + kCmdSize * i;
        for (int k = 0; k < kCmdSize; k += 4) {
            MEM_W(k, to) = MEM_W(k, from);
        }
        texts.push_back(help_words(text_of(from)));
    }
    // The topic: its choice in the topics (before Exit Help), its menu, each subject's choice and pages, Back.
    std::vector<HelpNode> added;
    const int first = 229;
    auto add = [&](HelpNode n) { added.push_back(n); return first + (int)added.size() - 1; };
    const int choice = add({ "ReChronicled" });
    const int menu = add({ "ReChronicled Help:" });
    added[menu - first].menu = true;
    added[choice - first].next = menu;
    std::vector<int> subject_choices;
    for (const HelpSubject& s : kHelpSubjects) {
        const int c = add({ s.name });
        subject_choices.push_back(c);
        int prev = c;
        for (const char* page : s.pages) {
            const int p = add({ std::strcmp(page, "@KEYS@") == 0 ? help_keys_text() : std::string(page) });
            added[prev - first].next = p;
            prev = p;
        }
    }
    const int back = add({ "Back" });
    added[back - first].next = 0;
    added[back - first].go_to = 0;
    added[menu - first].next = subject_choices[0];
    for (size_t k = 1; k < subject_choices.size(); k++) {
        added[menu - first].choices[k - 1] = subject_choices[k];
    }
    added[menu - first].choices[subject_choices.size() - 1] = back;
    const int total = first + (int)added.size();
    if (total > 255) {  // the book's links are bytes: a page too many and the whole topic is left out
        fprintf(stderr, "Help book: %d commands, more than the 255 a link can reach: the ReChronicled topic is left out\n", total);
        return;
    }
    for (int k = 0; k < (int)added.size(); k++) {
        const HelpNode& n = added[k];
        const gpr c = kHelpCmds + kCmdSize * (first + k);
        for (int b = 0; b < kCmdSize; b += 4) {
            MEM_W(b, c) = 0;
        }
        if (n.go_to >= 0) {
            MEM_H(0x0, c) = (int16_t)n.go_to;
            MEM_B(0x2, c) = 2;
        }
        MEM_B(0x28, c) = (int8_t)n.next;
        for (int i = 0; i < 7; i++) {
            MEM_B(0x29 + i, c) = (int8_t)n.choices[i];
        }
        MEM_B(0x30, c) = (int8_t)(first + k);
        MEM_B(0x31, c) = n.menu ? 0x8 : 0x1;
        texts.push_back(n.text);
    }
    // The topics menu (command 0): Standard Controls (next), Trek, Combat, ReChronicled, Exit Help.
    const gpr topics = kHelpCmds;
    MEM_B(0x29 + 2, topics) = (int8_t)choice;
    MEM_B(0x29 + 3, topics) = (int8_t)227;
    // The text block: every command's text again, one after another (NUL after each, as the game's).
    int at = 0;
    for (int i = 0; i < total; i++) {
        const gpr c = kHelpCmds + kCmdSize * i;
        const std::string& s = texts[i];
        if (at + (int)s.size() + 1 > 0xC000) {
            return;  // never: the book points at the game's own still
        }
        if (i == 228) {  // the end marker: no text
            MEM_H(0x20, c) = 0;
            MEM_H(0x22, c) = 0;
            continue;
        }
        MEM_H(0x20, c) = (int16_t)at;
        MEM_H(0x22, c) = (int16_t)s.size();
        for (char ch : s) {
            MEM_B(at++, kHelpText) = (int8_t)ch;
        }
        MEM_B(at++, kHelpText) = 0;
    }
    MEM_W(0, book) = (int32_t)kHelpCmds;
    MEM_W(8, book) = (int32_t)kHelpText;
    MEM_H(0x10, book) = (int16_t)at;
    MEM_B(0x12, book) = (int8_t)total;
}

// ---- Combat log ----
// A log of the fight at the bottom left, in the game's own letters: every message the game writes in combat's
// message box (turns, attacks, hits, misses, damage, kills, spells, healing, potions, fleeing), many of which it shows
// only for a moment or replaces at once, and "Round N" when a round begins. They all go through
// copy_string_to_textbox (0x8005E604: a0 gCombatP, a1 the text; aidyn.us.toml hooks its entry). "X begins action" is
// written more than once a turn: a line the same as the last one, in the same turn of the same round, is left out.
// Each message is split into coloured parts (the party's names blue, enemies' red, hit points lost orange and gained
// green, the rest parchment) and wrapped to the log's width, measured with the game's font (Font::GetWidthScaled);
// the last kLogShown lines are drawn at the end of the frame with Font::printSimple (func_800AA6E8), with a soft
// shadow and no backing, older lines dimmer: in the corner when the picture is wide enough to clear the
// message box, else above it right of the enemies' column (hidden there while a held X / Y menu covers it), and above
// the controls card when that is shown. The latest fight is also written to
// combat-log.txt in the data folder. settings.json graphics.combat_log (the ReChronicled page). AIDYN_COMBAT_LOG_DEBUG=1
// prints each message.
extern "C" void func_800AA6E8(uint8_t* rdram, recomp_context* ctx);  // Font::printSimple(font, Gfx**, txt, x, y, sx, sy)
extern "C" void Font__GetWidthScaled(uint8_t* rdram, recomp_context* ctx);
extern "C" void N64BorgImageDraw(uint8_t* rdram, recomp_context* ctx);  // (g, img, x, y, xOff, yOff, h, v, sx, sy, r, g, b, a)
extern "C" void Font__SetFace(uint8_t* rdram, recomp_context* ctx);

#include <deque>

namespace {
    constexpr gpr kFontPtr = (gpr)(int32_t)0x800D968C;  // gGlobals.font
    constexpr gpr kLogText = (gpr)(int32_t)0x80F81200;  // a part's text for the font (256 bytes)
    constexpr gpr kLogGfx = (gpr)(int32_t)0x80F81300;   // printSimple's Gfx**
    constexpr uint32_t kMainFont = 28;
    constexpr float kLogScale = 0.62f, kLogLine = 7.0f, kLogPad = 2.5f;
    constexpr int kLogShown = 7;
    constexpr uint32_t kLogInk = 0xEADFC8, kLogParty = 0x8CBCFF, kLogEnemy = 0xFF8A78, kLogHurt = 0xFFA040,
                       kLogHeal = 0x86DC86, kLogRound = 0xD8B070;

    struct LogPart {
        std::string text;
        uint32_t rgb;
    };
    struct LogLine {
        std::vector<LogPart> parts;
    };
    std::deque<LogLine> combat_log;
    std::string log_last_text;
    int log_last_turn = -1, log_last_round = -1, log_round_shown = 0;
    float log_width = 140.0f;  // units: the log's text width (set by the draw from the room there is)
    FILE* log_file = nullptr;

    // The font set to the main face and the log's scale meanwhile; put back after.
    struct FontState {
        uint32_t w[8];
    };
    FontState font_save(uint8_t* rdram, gpr font) {
        FontState st;
        for (int k = 0; k < 8; k++) st.w[k] = (uint32_t)MEM_W(4 + 4 * k, font);
        return st;
    }
    void font_restore(uint8_t* rdram, gpr font, const FontState& st) {
        for (int k = 0; k < 8; k++) MEM_W(4 + 4 * k, font) = (int32_t)st.w[k];
    }

    void put_text(uint8_t* rdram, const std::string& text) {
        const size_t n = std::min<size_t>(text.size(), 250);
        for (size_t i = 0; i < n; i++) MEM_B(i, kLogText) = (int8_t)text[i];
        MEM_B(n, kLogText) = 0;
    }

    // Font::printSimple advances by each letter's width scaled and cut to whole units: at these small scales every
    // letter loses up to a unit and the words come out crammed. print_text places the letters one by one, each moving
    // on by its own width at this scale and kTracking, rounded to a whole unit (a letter's own: the same letter always
    // leaves the same gap). Whole units: the game's text routine draws at whole units, and an HD letter drawn between
    // them comes out cut (RT64 shifts its picture by the fraction). Letter widths: Font::GetWidthScaled of each alone.
    constexpr float kTracking = 0.3f;  // units of the 320x240 screen
    float letter_width(uint8_t* rdram, recomp_context* ctx, gpr font, char c) {
        put_text(rdram, std::string(1, c));
        return (float)(int32_t)call_game(rdram, ctx, Font__GetWidthScaled, (uint32_t)font, (uint32_t)kLogText,
                                         f32_bits(1.0f));
    }

    // A letter's advance at this scale: whole units.
    float letter_advance(uint8_t* rdram, recomp_context* ctx, gpr font, char c, float scale) {
        return std::max(1.0f, std::round(letter_width(rdram, ctx, font, c) * scale + kTracking));
    }

    float text_width(uint8_t* rdram, recomp_context* ctx, gpr font, const std::string& text) {
        float w = 0.0f;
        for (char c : text) w += letter_advance(rdram, ctx, font, c, kLogScale);
        return w;
    }

    // Draws text at (x, y) at this scale in the font's colour; returns where the next text goes.
    float print_text(uint8_t* rdram, recomp_context* ctx, gpr font, gpr& g, const std::string& text, float x, float y,
                     float scale) {
        x = std::round(x);
        for (char c : text) {
            const float advance = letter_advance(rdram, ctx, font, c, scale);
            put_text(rdram, std::string(1, c));
            MEM_W(0, kLogGfx) = (int32_t)g;
            call_game_stack(rdram, ctx, func_800AA6E8, (uint32_t)font, (uint32_t)kLogGfx, (uint32_t)kLogText,
                            (uint32_t)(int)x, { (uint32_t)(int)std::lround(y), f32_bits(scale), f32_bits(scale) });
            g = (gpr)(int32_t)MEM_W(0, kLogGfx);
            x += advance;
        }
        return x;
    }

    // The fighters' names, longest first, with their side.
    std::vector<std::pair<std::string, bool>> fighter_names(uint8_t* rdram, gpr combat) {
        std::vector<std::pair<std::string, bool>> names;
        const int ents = std::min<int>(MEM_BU(kEntCount, combat), kMaxEnts), party = MEM_BU(kPartyCount, combat);
        for (int i = 0; i < ents; i++) {
            const gpr ent = MEM_W(kCombatEnts + 4 * i, combat);
            const gpr sheet = heap_pointer(ent) ? MEM_W(kCharSheet, ent) : 0;
            const gpr name = heap_pointer(sheet) ? MEM_W(4, sheet) : 0;
            if (!heap_pointer(name & ~(gpr)3)) continue;  // a string: any byte
            std::string s;
            for (int k = 0; k < 40; k++) {
                const char c = (char)MEM_B(k, name);
                if (c == 0) break;
                s += c;
            }
            if (!s.empty()) names.push_back({ s, i < party });
        }
        std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
        return names;
    }

    // A message in coloured parts.
    std::vector<LogPart> colour_parts(const std::string& text, const std::vector<std::pair<std::string, bool>>& names) {
        const bool hurt = text.find(" loses ") != std::string::npos, heal = text.find(" gains ") != std::string::npos;
        std::vector<LogPart> parts;
        auto add = [&](const std::string& t, uint32_t rgb) {
            if (t.empty()) return;
            if (!parts.empty() && parts.back().rgb == rgb) parts.back().text += t;
            else parts.push_back({ t, rgb });
        };
        size_t i = 0;
        while (i < text.size()) {
            bool matched = false;
            for (const auto& [name, party] : names) {
                if (text.compare(i, name.size(), name) == 0) {
                    add(name, party ? kLogParty : kLogEnemy);
                    i += name.size();
                    matched = true;
                    break;
                }
            }
            if (matched) continue;
            if (std::isdigit((unsigned char)text[i])) {
                size_t j = i;
                while (j < text.size() && std::isdigit((unsigned char)text[j])) j++;
                add(text.substr(i, j - i), hurt ? kLogHurt : heal ? kLogHeal : kLogRound);
                i = j;
                continue;
            }
            add(std::string(1, text[i]), kLogInk);
            i++;
        }
        return parts;
    }

    // Wrapped to log_width: words kept whole (a part may end mid-line and the next start there).
    void push_wrapped(uint8_t* rdram, recomp_context* ctx, gpr font, const std::vector<LogPart>& parts) {
        struct Word { std::string text; uint32_t rgb; bool space_before; };
        std::vector<Word> words;
        bool space = false;
        for (const LogPart& p : parts) {
            std::string cur;
            for (char c : p.text) {
                if (c == ' ') {
                    if (!cur.empty()) { words.push_back({ cur, p.rgb, space }); cur.clear(); }
                    space = true;
                }
                else {
                    if (cur.empty() && !words.empty() && !space && words.back().rgb != p.rgb) {
                        // a new colour right after the last word (no space): the same word, another part
                    }
                    cur += c;
                }
            }
            if (!cur.empty()) { words.push_back({ cur, p.rgb, space }); space = false; }
        }
        const float space_w = std::max(1.0f, text_width(rdram, ctx, font, "a a") - text_width(rdram, ctx, font, "aa"));
        LogLine line;
        float x = 0.0f;
        for (const Word& w : words) {
            const float ww = text_width(rdram, ctx, font, w.text);
            const float gap = (w.space_before && x > 0.0f) ? space_w : 0.0f;
            if (x > 0.0f && x + gap + ww > log_width) {
                combat_log.push_back(line);
                line = LogLine{};
                x = 0.0f;
            }
            const std::string t = (w.space_before && x > 0.0f) ? " " + w.text : w.text;
            if (!line.parts.empty() && line.parts.back().rgb == w.rgb) line.parts.back().text += t;
            else line.parts.push_back({ t, w.rgb });
            x += (x > 0.0f ? gap : 0.0f) + ww;
        }
        if (!line.parts.empty()) combat_log.push_back(line);
        while (combat_log.size() > 64) combat_log.pop_front();
    }

    void log_to_file(const std::string& text) {
        if (log_file != nullptr) {
            fprintf(log_file, "%s\n", text.c_str());
            fflush(log_file);
        }
    }
}

// A new battle (aidyn_turn_round with next 0): the log starts empty, and so does combat-log.txt.
void combat_log_new_battle() {
    combat_log.clear();
    log_last_text.clear();
    log_last_turn = log_last_round = -1;
    log_round_shown = 0;
    if (log_file != nullptr) fclose(log_file);
    std::error_code ec;
    log_file = std::fopen((aidyn::settings::folder() / "combat-log.txt").string().c_str(), "w");
}

extern "C" void aidyn_combat_message(uint8_t* rdram, recomp_context* ctx) {
    std::string text;
    for (int i = 0; i < 200; i++) {
        const char c = (char)MEM_B(i, ctx->r5);
        if (c == 0) break;
        text += c;
    }
    static const bool debug = std::getenv("AIDYN_COMBAT_LOG_DEBUG") != nullptr;
    if (debug) {
        static int n = 0;
        fprintf(stderr, "combat message %d: \"%s\"\n", n++, text.c_str());
    }
    const gpr combat = ctx->r4, font = MEM_W(0, kFontPtr);
    if (text.find_first_not_of(' ') == std::string::npos || !heap_pointer(combat) || !heap_pointer(font)) {
        return;
    }
    const int turn = MEM_BU(kTurn + 1, combat);
    if (text == log_last_text && turn == log_last_turn && turn_round == log_last_round) {
        return;  // the same message again in the same turn
    }
    log_last_text = text;
    log_last_turn = turn;
    log_last_round = turn_round;
    const FontState st = font_save(rdram, font);
    call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
    if (turn_round > 0 && turn_round != log_round_shown) {
        log_round_shown = turn_round;
        const std::string r = "Round " + std::to_string(turn_round);
        push_wrapped(rdram, ctx, font, { { r, kLogRound } });
        log_to_file("-- " + r + " --");
    }
    const auto names = fighter_names(rdram, combat);
    const auto parts = colour_parts(text, names);
    if (debug) {
        std::string d = "  names:";
        for (const auto& [n, party] : names) d += " [" + n + (party ? " party]" : " enemy]");
        d += " | parts:";
        for (const auto& pt : parts) { char c[16]; snprintf(c, sizeof(c), " %06X:", pt.rgb); d += c + ("\"" + pt.text + "\""); }
        fprintf(stderr, "%s\n", d.c_str());
    }
    push_wrapped(rdram, ctx, font, parts);
    font_restore(rdram, font, st);
    log_to_file(text);
}

// Drawn after the controls card (aidyn_prompts), in combat; card_top: the card's top (240 if not shown).
gpr draw_combat_log(uint8_t* rdram, recomp_context* ctx, gpr g, float card_top, bool menu_open) {
    const gpr font = MEM_W(0, kFontPtr);
    if (!aidyn::settings::graphics().combat_log || combat_log.empty() || !heap_pointer(font)) {
        return g;
    }
    constexpr float kMargin = 6.0f, kMessagePortraitX = 25.0f, kMessageTop = 178.0f;
    // The room left of the message box's portrait (its x 25 of the middle 4:3, plus the picture's extra width).
    const float room = kMessagePortraitX + (hud_wide() ? picture_extra() + message_shift() : 0.0f);
    const bool corner = room - kMargin - 3.0f >= 120.0f;
    if (!corner && menu_open) {
        return g;  // above the message box is where the held X / Y menu opens: out of its way while it's held
    }
    log_width = corner ? std::min(150.0f, room - kMargin - 3.0f - 2 * kLogPad) : 140.0f;
    const int shown = std::min<int>(kLogShown, (int)combat_log.size());
    const float height = shown * kLogLine + 2 * kLogPad;
    float bottom = corner ? 240.0f - kMargin : kMessageTop - 3.0f;
    bottom = std::min(bottom, card_top - 3.0f);
    // Above the message box it starts right of the enemies' column (portraits and bars, x 21 to 50), clear of it, and
    // with Spell effects on clear of the spells' plates beside the column too (two columns of them, to x 70, #85). The log's x is from the
    // screen's left edge (hud_begin), but with a wide picture and the HUD not at the edges the column stays in the
    // middle 4:3, so the plates' clearance takes that 4:3's offset too: the 4th enemy's lowest plate and its tab reach
    // down past the log's top (#85).
    const auto& gfx = aidyn::settings::graphics();
    const float column_x = !hud_wide() && gfx.aspect != aidyn::settings::Aspect::Original ? picture_extra() : 0.0f;
    const float x0 = corner ? kMargin : gfx.spell_effects ? 71.0f + column_x : 53.0f, y0 = bottom - height;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    g = hud_begin(rdram, g, false);
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    const FontState st = font_save(rdram, font);
    call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
    const int first = (int)combat_log.size() - shown;
    // No backing: each line has a soft dark shadow, the same text drawn first a little down and right (RT64's rectangle
    // alignment offsets, in quarter units).
    for (int pass = 0; pass < 2; pass++) {
        GfxCommand a[2];
        const int d = pass == 0 ? 2 : 0;
        gEXSetRectAlign(&a[0], G_EX_ORIGIN_LEFT, G_EX_ORIGIN_LEFT, d, d, d, d);
        g = put_cmds(rdram, g, a, 2);
        for (int k = 0; k < shown; k++) {
            const LogLine& line = combat_log[first + k];
            const int age = shown - 1 - k;  // 0 the newest
            const uint32_t alpha = age < 4 ? 255 : (uint32_t)std::max(90, 255 - (age - 3) * 50);
            float x = x0 + kLogPad;
            const float y = y0 + kLogPad + k * kLogLine;
            for (const LogPart& part : line.parts) {
                MEM_W(0x1C, font) = (int32_t)(pass == 0 ? (alpha * 7 / 8) : (part.rgb << 8 | alpha));
                x = print_text(rdram, ctx, font, g, part.text, x, y, kLogScale);
            }
        }
    }
    font_restore(rdram, font, st);
    g = hud_end(rdram, g);
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}
// ---- HP parts on the character page ----
// A character's HP is three parts (Entity::getHPCurrent / getHPMax): Endurance, Stamina and a pool that grows with
// their level, which the game shows nowhere. Damage takes the level pool first, then Stamina, then Endurance; healing
// refills them the other way round. The character page (the pause menu's doll page) shows the total under HitPoints
// (WidgetHealthGold); these three lines go beside its Level and Gold, in the game's red and lettering a little smaller:
// END, STA and VIG (Vigour: the level pool; spitzdano's short names, the words crowded the page), each its current of its most (CharStats::getModded / getBase
// of STAT_END 3, STAT_STAM 5, STAT_LV 6: the three add up to the total). The character is the one the page shows
// (gPartyPicker, 0x800DE9F0, of gGlobals.party's Members); the lines follow the Gold text's place and fade (+0x80).
// They are clipped like the page's own text (Font::PrintWrapperA with the bounds WidgetHealthGold::Render was given),
// so they close with the scroll instead of staying on the screen as it rolls up.
// The Gold text (WidgetClipText at x 223, y 69, scale 1) shares its line with VIG: past 29 units wide (five wide
// digits, any six: issue #85) it ran into the labels at x + 32. aidyn_hp_parts_begin measures it each frame (it
// changes while the page is open: a sale, a trainer, !bingo) in the letters in use (the HD widths or the original
// ones, as the face has them); one that doesn't fit is written by aidyn_hp_parts_end instead, narrower and a little
// shorter on the same baseline, letter by letter in whole units as the lines beside it, and the game's own is skipped
// (aidyn_popup_text, at WidgetClipText::Render's entry).
extern "C" void CharStats__getBase(uint8_t* rdram, recomp_context* ctx);
extern "C" void Font__PrintWrapperA(uint8_t* rdram, recomp_context* ctx);
namespace {
    gpr hp_parts_widget = 0;
    uint32_t hp_parts_clip[4] = { 0, 0, 320, 240 };  // x0, y0, x1, y1
    constexpr float kGoldRoom = 29.0f;   // units from the Gold text's x: 3 short of the labels (x + 32)
    constexpr float kGoldNarrowest = 0.45f;
    gpr hp_gold_fit = 0;                 // the Gold text written by the port this frame (its game draw skipped)
    std::string hp_gold_text;
    float hp_gold_sx = 1.0f;

    // The Gold text's width in the main face, and the narrowing that keeps it within kGoldRoom (1: it fits as it is).
    void hp_gold_measure(uint8_t* rdram, recomp_context* ctx, gpr gold) {
        hp_gold_fit = 0;
        const gpr font = MEM_W(0, kFontPtr);
        const gpr sub = MEM_W(0x40, gold), str = heap_pointer(sub) ? MEM_W(0, sub) : 0;  // its substruct: str +0
        if (!heap_pointer(font) || !heap_pointer(str)) return;
        std::string text;
        for (int i = 0; i < 12; i++) {  // "%ld" of the party's gold (10 at most)
            const char c = (char)MEM_BU(i, str);
            if (c < '!' || c > '~') break;
            text += c;
        }
        if (text.empty()) return;
        const FontState st = font_save(rdram, font);
        call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
        std::vector<float> w;
        float natural = 0.0f;  // the game's own: each letter its whole width
        for (char c : text) {
            w.push_back(letter_width(rdram, ctx, font, c));
            natural += w.back();
        }
        font_restore(rdram, font, st);
        if (natural <= kGoldRoom) return;
        const auto extent = [&](float s) {  // letter_advance's whole units, the last letter its own width
            float e = w.back() * s;
            for (size_t i = 0; i + 1 < w.size(); i++) e += std::max(1.0f, std::round(w[i] * s + kTracking));
            return e;
        };
        float s = 1.0f;
        while (s > kGoldNarrowest && extent(s) > kGoldRoom) s -= 0.01f;
        hp_gold_text = text;
        hp_gold_sx = s;
        hp_gold_fit = gold;
    }

    // The narrowed Gold text at its own place, colour and fade, through the page's clip. 8 texels: a digit's height.
    gpr hp_gold_draw(uint8_t* rdram, recomp_context* ctx, gpr font, gpr gold, gpr g) {
        const float sx = hp_gold_sx, sy = std::min(1.0f, sx + 0.2f);
        const int y = (int16_t)MEM_HU(kWidgetPosX + 2, gold) + (int)std::lround(8.0f * (1.0f - sy));
        float x = (int16_t)MEM_HU(kWidgetPosX, gold);
        const FontState st = font_save(rdram, font);
        call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
        MEM_W(0x1C, font) = MEM_W(0x58, gold);  // its col: COLOR_RED1, its alpha the page's fade (as the lines below)
        for (char c : hp_gold_text) {
            put_text(rdram, std::string(1, c));
            MEM_W(0, kLogGfx) = (int32_t)g;
            call_game_stack(rdram, ctx, Font__PrintWrapperA, (uint32_t)font, (uint32_t)kLogGfx, (uint32_t)kLogText,
                            (uint32_t)(int)x,
                            { (uint32_t)y, hp_parts_clip[0], hp_parts_clip[1], hp_parts_clip[2], hp_parts_clip[3],
                              f32_bits(sx), f32_bits(sy) });
            g = (gpr)(int32_t)MEM_W(0, kLogGfx);
            x += letter_advance(rdram, ctx, font, c, sx);
        }
        font_restore(rdram, font, st);
        return g;
    }
}

// The rope (the HP bar, HPBar +0x8C) 3 units higher than the game puts it (y 27 to 37): the redrawn page keeps a faint
// trace of its painted rope at y 25 to 32 (art/pages/PauseBGStats.png), which showed above the game's.
extern "C" void aidyn_hp_parts_begin(uint8_t* rdram, recomp_context* ctx) {
    const gpr widget = ctx->r4;
    hp_parts_widget = widget;
    hp_parts_clip[0] = (uint32_t)ctx->r6 & 0xFFFF;
    hp_parts_clip[1] = (uint32_t)ctx->r7 & 0xFFFF;
    hp_parts_clip[2] = (uint32_t)MEM_W(0x10, ctx->r29) & 0xFFFF;
    hp_parts_clip[3] = (uint32_t)MEM_W(0x14, ctx->r29) & 0xFFFF;
    const gpr bar = heap_pointer(widget) ? MEM_W(0x8C, widget) : 0, gold = heap_pointer(widget) ? MEM_W(0x80, widget) : 0;
    if (heap_pointer(bar) && heap_pointer(gold)) {
        const int16_t y = (int16_t)(MEM_H(0x62, gold) - 69 + 24);  // the Gold text's y (69) tells the page's own place
        MEM_H(0x62, bar) = y;          // posY
        MEM_H(0x68, bar) = y;          // boundY0
        MEM_H(0x6A, bar) = y + 10;     // boundY1
    }
    hp_gold_fit = 0;
    if (heap_pointer(gold)) hp_gold_measure(rdram, ctx, gold);
}

extern "C" gpr aidyn_hp_parts_end(uint8_t* rdram, recomp_context* ctx, gpr g) {
    const gpr widget = hp_parts_widget, gold_fit = hp_gold_fit;
    hp_parts_widget = 0;
    hp_gold_fit = 0;
    const gpr font = MEM_W(0, kFontPtr);
    if (!heap_pointer(widget) || !heap_pointer(font)) return g;
    const gpr gold = MEM_W(0x80, widget);
    if (gold_fit != 0 && gold_fit == gold && MEM_BU(0x5B, gold) != 0) g = hp_gold_draw(rdram, ctx, font, gold, g);
    const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
    const uint32_t picker = MEM_BU(0, (gpr)(int32_t)0x800DE9F0);
    if (!heap_pointer(gold) || !heap_pointer(party) || picker >= 4) return g;
    const gpr sheet = MEM_W(4 * picker, party);
    const gpr stats = heap_pointer(sheet) ? MEM_W(0x18, sheet) : 0;
    const uint32_t alpha = MEM_BU(0x5B, gold);
    if (!heap_pointer(stats) || alpha == 0) return g;
    constexpr float kScale = 0.75f, kRow = 7.5f;
    const float x = (int16_t)MEM_HU(kWidgetPosX, gold), y = (int16_t)MEM_HU(kWidgetPosX + 2, gold);
    const float label_x = x + 32.0f, right = x + 93.0f, top = y - 15.0f;  // beside Level (gold y - 14) and Gold
    static constexpr struct { const char* name; uint32_t stat; } kParts[] = { { "END", 3 }, { "STA", 5 }, { "VIG", 6 } };
    const FontState st = font_save(rdram, font);
    call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
    MEM_W(0x1C, font) = (int32_t)(0x82505000u | alpha);  // COLOR_RED1, as the page's values
    for (int k = 0; k < 3; k++) {
        const int now = (int)(int32_t)call_game(rdram, ctx, CharStats__getModded, (uint32_t)stats, kParts[k].stat);
        const int most = (int)(int32_t)call_game(rdram, ctx, CharStats__getBase, (uint32_t)stats, kParts[k].stat);
        const float row = top + k * kRow;
        const auto print = [&](const std::string& text, float tx) {
            tx = std::round(tx);
            for (char c : text) {
                put_text(rdram, std::string(1, c));
                MEM_W(0, kLogGfx) = (int32_t)g;
                call_game_stack(rdram, ctx, Font__PrintWrapperA, (uint32_t)font, (uint32_t)kLogGfx, (uint32_t)kLogText,
                                (uint32_t)(int)tx,
                                { (uint32_t)(int)std::lround(row), hp_parts_clip[0], hp_parts_clip[1], hp_parts_clip[2],
                                  hp_parts_clip[3], f32_bits(kScale), f32_bits(kScale) });
                g = (gpr)(int32_t)MEM_W(0, kLogGfx);
                tx += letter_advance(rdram, ctx, font, c, kScale);
            }
        };
        print(kParts[k].name, label_x);
        const std::string value = std::to_string(std::max(0, now)) + " / " + std::to_string(std::max(0, most));
        float w = 0.0f;
        for (char c : value) w += letter_advance(rdram, ctx, font, c, kScale);
        print(value, right - w);
    }
    font_restore(rdram, font, st);
    return g;
}

// The tired mark (#35; spitzdano picked a zZ over a TIRED label and a blue tint): a fighter with no stamina left takes
// 15% more damage, hits 10 to 20% weaker (CombatEntity's damage formulas) and can't cast, so its portrait gets a small
// light-blue "zZ" at its top right (the game's letters, small capitals, with the combat log's soft shadow) while its
// stamina is 0 and it is still standing. Drawn with the portrait's own HUD alignment, after its bars.
gpr tired_mark(uint8_t* rdram, recomp_context* ctx, gpr g, float x, float y, float w, float fx, float fy, uint32_t alpha) {
    const gpr font = MEM_W(0, kFontPtr);
    if (!heap_pointer(font)) return g;
    const float scale = 0.5f * fy;
    const std::string mark = "zZ";
    // The bars leave the flat-colour state on: back to the textured one the letters need.
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    const FontState st = font_save(rdram, font);
    call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
    float tw = 0.0f;
    for (char c : mark) tw += letter_advance(rdram, ctx, font, c, scale);
    const float tx = x + w - tw - 2.0f * fx, ty = y + 1.2f * fy;
    MEM_W(0x1C, font) = (int32_t)(0x10183000u | 0xC8u * alpha / 255);  // the shadow, a little down and right
    print_text(rdram, ctx, font, g, mark, tx + 0.7f, ty + 0.7f, scale);
    MEM_W(0x1C, font) = (int32_t)(0x9CCBFF00u | alpha);
    print_text(rdram, ctx, font, g, mark, tx, ty, scale);
    font_restore(rdram, font, st);
    return g;
}

// ---- Spell effects on the combat portraits (#85) ----
// The spells on each fighter, as spitzdano picked from the mock-ups (build/issue85-suggestions/mockups/combat-buffs: the
// side icons together with the card list). A CharSheet keeps them in effects (+0x34, 15 Temp_enchant*: the spell's place
// in the spell database +0, its school +2, the time left +8 in frames, 0xFFFFFFFF for one that lasts). In a fight that
// time goes down 10 seconds (600 frames) as each round begins (TempEnchant::IncTimer, from Entity::IncEffects), and a
// spell whose time is 0 stays the whole round, cleared only as the next one begins. So the rounds left, this one
// counted, are the timer / 600 rounded up, plus 1: "1" is its last round, never shown as one that lasts (#85).
//  - Beside each of the big combat slots (the four a side the game gives portraits: from the fifth enemy on it shows a
//    small marker, combat_gui_init_2, which gets none), outside the frame toward the screen's middle: a round dark plate
//    per spell (the branding image fx_plate), its rim green for a buff and red for a debuff, the spell's symbol on it and
//    the rounds left on a small dark tab at its outer lower corner. Up to six places, three down the slot and a second
//    column of three beside them (spitzdano: "up to 6 effects per portrait"): with seven or more spells the sixth is "+n". Only for a fighter still in the fight (the CombatPortrait's state 2 or 3, as the bars) and once its
//    portrait has reached its slot (not while it flies in), drawn with the portrait's own HUD alignment.
//  - On the turn's message box, under "<name> begins action": the acting fighter's spells, one a line (the symbol, the
//    spell's name, the rounds left in green or red), in the combat log's letters, four lines at most (the fourth "+n
//    more" for five or more), fading with the message's text. Web of Starlight's count is a most:
//    each round a Strength check may clear it early (entity.cpp), so it reads "at most".
// Buff or debuff goes by the spell's target in the spell database (SpellRAM +0x1E: Party, or outside combat, a buff; an
// enemy, an area or the battlefield a debuff), not by its symbol: Haste and Exhaustion share one, Stamina and Weakness
// another. The symbol is the game's own (SpellDB::GetIcon's kind, iconDictSpellSymbol's BORG8_IconSpellN), loaded once
// a fight and freed with the combat HUD (combatgui_free, aidyn.us.toml), drawn with Borg8_DrawSimple so the redrawn art
// pack paints it; its shade is the school's colour (kSchoolColours) taken 40% toward white, as the shade multiplies and
// Necromancy's purple and Star's blue left the symbols too dark. settings.json graphics.spell_effects (the ReChronicled
// page's Spell effects). AIDYN_EFFECTS_TEST=1 gives every fighter without spells some made-up ones, to look at them.
extern "C" void borg8_free(uint8_t* rdram, recomp_context* ctx);

namespace {
    constexpr gpr kSpellDb = (gpr)(int32_t)0x800E2B30;  // gSpellDBp: count +0, SpellRAM* +0x10 (0x26 each: name +2, school +0x1A, target +0x1E)
    constexpr int kEffects = 0x34, kEffectSlots = 15;   // CharSheet.effects, MAGIC_FXMAX
    constexpr uint32_t kRoundFrames = 600, kLasts = 0xFFFFFFFFu;
    constexpr int kWebOfStarlight = 57;
    // SpellDB::GetIcon (spelldb.cpp): each spell's symbol, by its place in the database (SpellEnum); the spells it leaves
    // out (Detecting Traps, Opening, the phases, Stealth) get its 0.
    constexpr uint8_t kSpellSymbol[59] = {
        0, 7, 4, 1, 6, 3, 0, 0, 0, 5, 7, 5, 3, 6, 6, 6, 6, 6, 0, 5,   // Immolation .. Endurance
        0, 6, 3, 5, 0, 2, 3, 6, 0, 2, 5, 5, 3, 3, 8, 1, 0, 4, 4, 4,   // Opening .. vs. Naming
        4, 4, 4, 4, 4, 4, 5, 2, 1, 0, 0, 5, 3, 8, 2, 0, 3, 8, 0 };    // vs. Necromancy .. Whitefire
    // iconDictSpellSymbol (menuimages.cpp): a symbol's picture, BORG8_IconSpell0..8 (0x1AA..0x1B2).
    constexpr uint16_t kSymbolBorg[9] = { 0x1B1, 0x1AB, 0x1AE, 0x1AC, 0x1AA, 0x1AD, 0x1AF, 0x1B0, 0x1B2 };
    gpr spell_icons[9] = {};
    gpr field_spell_icons[9] = {};  // the field row's own (#85): loaded while walking, freed with the walk's HUD (below)
    constexpr uint32_t kBuffRim = 0x86D45EFF, kDebuffRim = 0xE2463AFF;
    constexpr uint32_t kBuffWords = 0xA8E08C, kDebuffWords = 0xF29A88, kSpellNameInk = 0xD8D6CC;

    struct SpellEffect {
        int spell;
        int school;    // 0 to 5 (4: none)
        bool buff;
        int rounds;    // left, this one counted (1: its last); -1 for one that lasts (or past any fight: a field spell's hours)
        std::string name;
    };

    gpr spell_icon(uint8_t* rdram, recomp_context* ctx, int spell, gpr (&cache)[9] = spell_icons) {
        const int kind = spell >= 0 && spell < (int)std::size(kSpellSymbol) ? kSpellSymbol[spell] : 0;
        if (!heap_pointer(cache[kind])) {
            cache[kind] = (gpr)(int32_t)call_game(rdram, ctx, loadBorg8, kSymbolBorg[kind]);
        }
        return cache[kind];
    }

    // The shade a symbol is drawn with: its school's colour, 40% toward white (none: white).
    void spell_shade(int school, uint32_t rgb[3]) {
        for (int k = 0; k < 3; k++) {
            const uint32_t c = school >= 0 && school < 6 && school != 4 ? kSchoolColours[school][k] : 255;
            rgb[k] = c + (255 - c) * 2 / 5;
        }
    }

    // The fighter's spells (sheet: its CharSheet), in the order the sheet keeps them. index and party only for the test.
    std::vector<SpellEffect> spell_effects_of(uint8_t* rdram, gpr sheet, int index, bool party) {
        std::vector<SpellEffect> out;
        const gpr db = MEM_W(0, kSpellDb);
        const gpr spells = heap_pointer(db) ? MEM_W(0x10, db) : 0;
        const gpr list = heap_pointer(sheet) ? MEM_W(kEffects, sheet) : 0;
        if (!heap_pointer(spells) || !heap_pointer(list)) return out;
        const uint32_t count = MEM_BU(0, db);
        auto add = [&](uint32_t spell, uint32_t school, uint32_t timer) {
            if (spell >= count) return;
            const gpr rec = spells + 0x26 * spell;
            SpellEffect e;
            e.spell = (int)spell;
            e.school = (int)(school < 6 ? school : MEM_BU(0x1A, rec));
            e.buff = MEM_BU(0x1E, rec) <= 1;  // MTarget_Field, MTarget_Party
            // Timer 0 is still on for this round, cleared as the next begins (IncTimer), so this round counts too (#85).
            e.rounds = timer == kLasts || timer > 98 * kRoundFrames ? -1 : (int)((timer + kRoundFrames - 1) / kRoundFrames) + 1;
            for (int k = 0; k < 24; k++) {
                const char c = (char)MEM_B(2 + k, rec);
                if (c == 0) break;
                e.name += c;
            }
            out.push_back(e);
        };
        for (int i = 0; i < kEffectSlots; i++) {
            const gpr e = MEM_W(4 * i, list);
            if (heap_pointer(e)) add(MEM_BU(0, e), MEM_BU(2, e), (uint32_t)MEM_W(8, e));
        }
        static const bool test = std::getenv("AIDYN_EFFECTS_TEST") != nullptr;
        if (test && out.empty()) {
            // Air Shield, Strength, Haste, Dexterity; Weakness, Clumsiness, Exhaustion, Poison (lasting), Web of Starlight.
            constexpr int kBuffs[4][2] = { { 3, 7 }, { 10, 5 }, { 30, 4 }, { 51, 6 } };
            constexpr int kDebuffs[5][2] = { { 22, 4 }, { 52, 3 }, { 31, 2 }, { 36, -1 }, { kWebOfStarlight, 2 } };
            const int n = (2 * index + 1) % 9;  // 0 to 8 a fighter: the six places and the "+n" (#85)
            for (int k = 0; k < n; k++) {
                const int* s = party ? kBuffs[k % 4] : kDebuffs[k % 5];
                add((uint32_t)s[0], 6, s[1] < 0 ? kLasts : (uint32_t)(s[1] - 1) * kRoundFrames);  // shows s[1] rounds
            }
        }
        return out;
    }

    float effect_text_width(uint8_t* rdram, recomp_context* ctx, gpr font, const std::string& text, float scale) {
        float w = 0.0f;
        for (char c : text) w += letter_advance(rdram, ctx, font, c, scale);
        return w;
    }
}

// The plates beside a combat column's portrait (widget; p its CombatPortrait), after its frame and bars, with its alignment.
gpr column_effects(uint8_t* rdram, recomp_context* ctx, gpr g, gpr widget, gpr p) {
    const gpr combat = MEM_W(0, kCombatP), blips = MEM_W(0, kCombatRadarBlips), font = MEM_W(0, kFontPtr);
    const int index = MEM_BU(0x0A, p), blip = MEM_BU(0x10, p);  // cEntIndex, blipIndex
    if (!heap_pointer(combat) || !heap_pointer(blips) || !heap_pointer(font) || index >= 18 || blip == 0xFF) return g;
    // A big slot (23 units square; a small marker is 11 by 10) that the portrait has reached (CombatRadarBlip: y +6, width +8).
    const gpr slot = blips + blip * 0x18;
    const int slot_y = (int16_t)MEM_H(6, slot), slot_w = (int16_t)MEM_H(8, slot);
    const float x = (int16_t)MEM_HU(kWidgetPosX, widget), y = (int16_t)MEM_HU(kWidgetPosX + 2, widget);
    const float w = MEM_HU(0x74, widget), h = MEM_HU(0x72, widget);
    if (slot_w < 20 || std::fabs(w - (float)slot_w) > 0.5f || std::fabs(y - (float)slot_y) > 1.0f) return g;
    const gpr ent = MEM_W(kCombatEnts + 4 * index, combat);
    const gpr sheet = heap_pointer(ent) ? MEM_W(kCharSheet, ent) : 0;
    const std::vector<SpellEffect> all = spell_effects_of(rdram, sheet, index, index < MEM_BU(kPartyCount, combat));
    if (all.empty()) return g;
    const bool right = combat_right(rdram, widget);  // the party's column: the plates go left of it
    // Up to six places, three down the slot and a second column of three beside the first (spitzdano, #85: "up to 6
    // effects per portrait"); with seven or more the sixth is "+n".
    constexpr size_t kRows = 3, kPlaces = 6;
    const size_t shown = all.size() <= kPlaces ? all.size() : kPlaces - 1;
    const int more = (int)(all.size() - shown);
    const float fx = w / 23.0f, fy = h / 23.0f;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    // A plate 7.4 units across, 8.2 apart (three fill the slot's 23 and leave a gap before the next one's), 0.8 out from
    // the frame (4 units round the portrait: the redrawn frame's edge, or the game's own bar beside it).
    const float d = 7.4f * fy, pitch = 8.2f * fy, k = d / 8.0f;  // k: units a texel of fx_plate (8 texels across)
    // The second column 2.2 units past the first: a count's tab reaches only 1.2 past its own plate.
    const float cx0 = right ? x - 4.0f * fx - 0.8f * fx - d / 2.0f : x + w + 4.0f * fx + 0.8f * fx + d / 2.0f;
    const float col_pitch = (right ? -1.0f : 1.0f) * (d + 2.2f * fy);
    auto cxn = [&](size_t n) { return cx0 + col_pitch * (float)(n / kRows); };
    auto cy = [&](size_t n) { return y + d / 2.0f + pitch * (float)(n % kRows); };
    const int plate = branding_index("fx_plate");
    if (plate >= 0) {
        copy_branding(rdram);
        for (size_t n = 0; n < shown; n++) {
            g = tinted_image_state(rdram, g, all[n].buff ? kBuffRim : kDebuffRim);
            g = draw_rgba16(rdram, g, (size_t)plate, (cxn(n) - 4.5f * k) * hs, (cy(n) - 4.5f * k) * vs, k * hs, k * vs);
        }
    }
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    for (size_t n = 0; n < shown; n++) {
        const gpr icon = spell_icon(rdram, ctx, all[n].spell);
        if (!heap_pointer(icon) || MEM_HU(0x0A, icon) == 0 || MEM_HU(0x0C, icon) == 0) continue;
        uint32_t c[3];
        spell_shade(all[n].school, c);
        const float s = 0.74f * d;
        g = (gpr)(int32_t)call_game_stack(rdram, ctx, Borg8_DrawSimple, (uint32_t)g, (uint32_t)icon, f32_bits(cxn(n) - s / 2.0f),
                                          f32_bits(cy(n) - s / 2.0f),
                                          { f32_bits(s / MEM_HU(0x0A, icon)), f32_bits(s / MEM_HU(0x0C, icon)), c[0], c[1], c[2], 255 });
    }
    // The tabs: each count at its plate's outer lower corner, and "+n" in the sixth place (rect_state, then the letters).
    const FontState st = font_save(rdram, font);
    call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
    constexpr float kCountScale = 0.52f, kTabH = 4.6f;
    struct Tab { float x0, y0, x1, y1; std::string text; bool badge; };
    std::vector<Tab> tabs;
    for (size_t n = 0; n < shown; n++) {
        if (all[n].rounds <= 0) continue;  // lasts: no count
        const std::string t = std::to_string(all[n].rounds);
        const float tw = effect_text_width(rdram, ctx, font, t, kCountScale * fy) + 1.6f;
        const float y1 = cy(n) + d / 2.0f + 0.4f;
        const float cx = cxn(n);
        const float x0 = std::round(right ? cx - d / 2.0f - 1.2f : cx + d / 2.0f + 1.2f - tw);
        tabs.push_back({ x0, y1 - kTabH, x0 + tw, y1, t, false });
    }
    if (more > 0) {
        const std::string t = "+" + std::to_string(more);
        const float tw = effect_text_width(rdram, ctx, font, t, kCountScale * fy) + 2.0f;
        const float x0 = std::round(cxn(shown) - tw / 2.0f), y0 = cy(shown) - 2.7f;
        tabs.push_back({ x0, y0, x0 + tw, y0 + 5.4f, t, true });
    }
    g = rect_state(rdram, g);
    for (const Tab& t : tabs) {
        if (t.badge) {
            g = rect(rdram, g, t.x0, t.y0, t.x1, t.y1, 0x6B5A3AFF, hs, vs);  // its edge
            g = rect(rdram, g, t.x0 + 0.4f, t.y0 + 0.4f, t.x1 - 0.4f, t.y1 - 0.4f, 0x0E0A07F0, hs, vs);
        } else {
            g = rect(rdram, g, t.x0, t.y0, t.x1, t.y1, 0x0A0704EB, hs, vs);
        }
    }
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    for (const Tab& t : tabs) {
        MEM_W(0x1C, font) = (int32_t)(t.badge ? 0xF0E6CCFFu : 0xFFF2D2FFu);
        print_text(rdram, ctx, font, g, t.text, t.x0 + (t.badge ? 1.0f : 0.8f), t.y0 + (t.badge ? 0.9f : 0.5f), kCountScale * fy);
    }
    font_restore(rdram, font, st);
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}

// The card list: after the turn's message box is drawn (aidyn_message_box_end, the box's portrait and text still moved
// by message_shift), the acting fighter's spells under its "<name> begins action".
gpr message_box_effects(uint8_t* rdram, recomp_context* ctx, gpr g) {
    if (!aidyn::settings::graphics().spell_effects) return g;
    const gpr combat = MEM_W(0, kCombatP), box = MEM_W(0, (gpr)(int32_t)0x800E3160), font = MEM_W(0, kFontPtr);  // gWidgetCombatTextboxP
    const gpr ent = heap_pointer(combat) ? MEM_W(kCurrentEnt, combat) : 0;
    const gpr text_w = heap_pointer(box) ? MEM_W(0x7C, box) : 0;  // WidgetCinematicText's WidgetText
    if (!heap_pointer(ent) || !heap_pointer(text_w) || !heap_pointer(font)) return g;
    const gpr sub = MEM_W(0x40, text_w), str = heap_pointer(sub) ? MEM_W(0, sub) : 0;  // its substruct: str +0
    if (!heap_pointer(str)) return g;
    std::string text;
    for (int k = 0; k < 80; k++) {
        const char c = (char)MEM_B(k, str);
        if (c == 0) break;
        text += c;
    }
    static const std::string kBegins = " begins action";  // COMBATSTRING_XsTurn, "%s begins action"
    if (text.size() <= kBegins.size() || text.compare(text.size() - kBegins.size(), kBegins.size(), kBegins) != 0) return g;
    if (MEM_BU(0x5B, text_w) == 0) return g;  // the text hidden (BaseWidget.col: its alpha; 200 while shown)
    // Fades in and out with the text it sits under, full at the text's 200 (#85).
    const uint32_t alpha = std::min<uint32_t>(255, MEM_BU(0x5B, text_w) * 255u / 200u);
    int index = 0;
    const int ents = std::min<int>(MEM_BU(kEntCount, combat), kMaxEnts);
    while (index < ents && MEM_W(kCombatEnts + 4 * index, combat) != (int32_t)ent) index++;
    const std::vector<SpellEffect> all = spell_effects_of(rdram, MEM_W(kCharSheet, ent), index, index < MEM_BU(kPartyCount, combat));
    if (all.empty()) return g;
    // Four lines fit under the message, above the screen's bottom; past that the fourth says how many more.
    const size_t lines = all.size() <= 4 ? all.size() : 3;
    const float tx = (int16_t)MEM_HU(kWidgetPosX, text_w), ty = (int16_t)MEM_HU(kWidgetPosX + 2, text_w);
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    constexpr float kFirst = 11.0f, kPitch = 8.0f, kPlate = 6.2f, kNameX = 8.5f;
    auto row = [&](size_t n) { return ty + kFirst + kPitch * (float)n; };  // a line's top
    const float k = kPlate / 8.0f, pcx = tx + 2.4f;
    auto pcy = [&](size_t n) { return row(n) + 0.62f * 3.6f; };  // the middle of the letters' capitals
    const int plate = branding_index("fx_plate");
    if (plate >= 0) {
        copy_branding(rdram);
        for (size_t n = 0; n < lines; n++) {
            g = tinted_image_state(rdram, g, ((all[n].buff ? kBuffRim : kDebuffRim) & 0xFFFFFF00u) | alpha);
            g = draw_rgba16(rdram, g, (size_t)plate, (pcx - 4.5f * k) * hs, (pcy(n) - 4.5f * k) * vs, k * hs, k * vs);
        }
    }
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    for (size_t n = 0; n < lines; n++) {
        const gpr icon = spell_icon(rdram, ctx, all[n].spell);
        if (!heap_pointer(icon) || MEM_HU(0x0A, icon) == 0 || MEM_HU(0x0C, icon) == 0) continue;
        uint32_t c[3];
        spell_shade(all[n].school, c);
        const float s = 0.74f * kPlate;
        g = (gpr)(int32_t)call_game_stack(rdram, ctx, Borg8_DrawSimple, (uint32_t)g, (uint32_t)icon, f32_bits(pcx - s / 2.0f),
                                          f32_bits(pcy(n) - s / 2.0f),
                                          { f32_bits(s / MEM_HU(0x0A, icon)), f32_bits(s / MEM_HU(0x0C, icon)), c[0], c[1], c[2], alpha });
    }
    const FontState st = font_save(rdram, font);
    call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
    for (int pass = 0; pass < 2; pass++) {  // the combat log's soft shadow first, a little down and right
        const float d = pass == 0 ? 0.6f : 0.0f;
        auto ink = [&](uint32_t rgb) { MEM_W(0x1C, font) = (int32_t)(pass == 0 ? (0x10183000u | (alpha * 3 / 4)) : (rgb << 8 | alpha)); };
        for (size_t n = 0; n < lines; n++) {
            const SpellEffect& e = all[n];
            ink(kSpellNameInk);
            float x = print_text(rdram, ctx, font, g, e.name, tx + kNameX + d, row(n) + d, kLogScale);
            if (e.rounds <= 0) continue;
            std::string count = std::to_string(e.rounds) + (e.rounds == 1 ? " round" : " rounds");
            if (e.spell == kWebOfStarlight) count += " at most";
            ink(e.buff ? kBuffWords : kDebuffWords);
            print_text(rdram, ctx, font, g, count, x + 3.5f, row(n) + d, kLogScale);
        }
        if (lines < all.size()) {
            ink(kLogInk);
            print_text(rdram, ctx, font, g, "+" + std::to_string(all.size() - lines) + " more", tx + kNameX + d, row(lines) + d,
                       kLogScale);
        }
    }
    font_restore(rdram, font, st);
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}

// A new battle (aidyn_turn_round): icons from a fight whose HUD was never freed are dropped, not freed (its heap is gone).
void spell_icons_forget() {
    for (gpr& icon : spell_icons) icon = 0;
}

extern "C" void aidyn_spell_icons_free(uint8_t* rdram, recomp_context* ctx) {
    for (gpr& icon : spell_icons) {
        if (heap_pointer(icon)) call_game(rdram, ctx, borg8_free, (uint32_t)icon);
        icon = 0;
    }
}

// ---- Life bars and spells on the field portraits (#85) ----
// While walking about, each member's life and stamina and the spells on them show on the party row, as spitzdano picked
// from the mock-ups (build/issue85-suggestions/mockups/field-bars, field-all-always: the bars always on, "I find that very
// handy", with the spells). The bars and plates cover no pixel of a portrait, so the damaged pictures still tell most of
// it; only combat's zZ sits on the portrait, at its top right as in combat.
//  - On the frame's bottom rail under each portrait: life (getHPColor, as in combat) over a blue stamina bar on a black
//    backing, combat's bars (bar_pair) at the rail's size: life 1.25 units, stamina 1, a quarter unit apart, 1.5 in from
//    the window's sides. Combat's zZ (tired_mark) at the portrait's top right while stamina is 0. settings.json
//    graphics.field_bars (the ReChronicled page's Life bars).
//  - On the frame's top rail above each portrait: the spells on them as the combat columns' plates (fx_plate, its rim
//    green or red, the symbol in its school's shade), from the window's right corner leftward: three at most, then a
//    smaller gold-rimmed "+n" for the rest. No rounds count: outside a fight the time goes by the clock, not in rounds.
//    graphics.spell_effects, as in combat.
// With the redrawn row (aidyn_party_row) they sit on its slots' rails. With the game's own row (textures off, F2, or no
// art pack) they go under and above each portrait inside the game's glow frame (0.8 of PortraitHighlight's 52: 41.6 units
// square at x 84 + 38 i, y screen_bottom; the portrait 30 square, 6 in), drawn after it (DrawParty's return, below). Both
// slide with the row and fade with the screen; the game doesn't draw the row in menus, dialogue or cutscenes, so neither
// shows there. The row stays in the middle 4:3 with hud_at_edges, as the game's own does. The symbols are the field's own
// copies (field_spell_icons), freed with the walk's HUD (Portraits::FreeBorder's entry, aidyn.us.toml).
namespace {
    // A member's plates: the first centred at (cx, cy), the rest leftward.
    gpr field_plates(uint8_t* rdram, recomp_context* ctx, gpr g, const std::vector<SpellEffect>& all, float cx0, float cy,
                     uint32_t alpha, float hs, float vs) {
        if (all.empty()) return g;
        constexpr float d = 7.0f, pitch = 8.25f, k = d / 8.0f;     // k: units a texel of fx_plate (8 texels across)
        constexpr float chip = 0.85f * d, kc = chip / 8.0f;        // the "+n" chip, a little smaller
        constexpr uint32_t kChipRim = 0xC9A45C00u;
        const size_t shown = std::min<size_t>(all.size(), 3);
        const int more = (int)(all.size() - shown);
        auto cx = [&](size_t n) { return cx0 - pitch * (float)n; };
        const float chip_cx = cx(shown) + 0.8f;
        const int plate = branding_index("fx_plate");
        if (plate >= 0) {
            copy_branding(rdram);
            for (size_t n = 0; n < shown; n++) {
                g = tinted_image_state(rdram, g, ((all[n].buff ? kBuffRim : kDebuffRim) & 0xFFFFFF00u) | alpha);
                g = draw_rgba16(rdram, g, (size_t)plate, (cx(n) - 4.5f * k) * hs, (cy - 4.5f * k) * vs, k * hs, k * vs);
            }
            if (more > 0) {
                g = tinted_image_state(rdram, g, kChipRim | alpha);
                g = draw_rgba16(rdram, g, (size_t)plate, (chip_cx - 4.5f * kc) * hs, (cy - 4.5f * kc) * vs, kc * hs, kc * vs);
            }
        }
        g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                    MEM_HU(kVres1, (gpr)gGfxManager));
        for (size_t n = 0; n < shown; n++) {
            const gpr icon = spell_icon(rdram, ctx, all[n].spell, field_spell_icons);
            if (!heap_pointer(icon) || MEM_HU(0x0A, icon) == 0 || MEM_HU(0x0C, icon) == 0) continue;
            uint32_t c[3];
            spell_shade(all[n].school, c);
            const float s = 0.74f * d;
            g = (gpr)(int32_t)call_game_stack(rdram, ctx, Borg8_DrawSimple, (uint32_t)g, (uint32_t)icon, f32_bits(cx(n) - s / 2.0f),
                                              f32_bits(cy - s / 2.0f),
                                              { f32_bits(s / MEM_HU(0x0A, icon)), f32_bits(s / MEM_HU(0x0C, icon)), c[0], c[1], c[2],
                                                alpha });
        }
        const gpr font = MEM_W(0, kFontPtr);
        if (more > 0 && heap_pointer(font)) {
            constexpr float kScale = 0.52f;  // the combat badge's
            const FontState st = font_save(rdram, font);
            call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
            const std::string t = "+" + std::to_string(more);
            const float tw = effect_text_width(rdram, ctx, font, t, kScale);
            MEM_W(0x1C, font) = (int32_t)(0xF0E6CC00u | alpha);
            print_text(rdram, ctx, font, g, t, chip_cx - tw / 2.0f + 0.15f, cy - 1.8f, kScale);
            font_restore(rdram, font, st);
        }
        return g;
    }
}

// win: each place's portrait window (x0, y0, x1, y1, units); the bars start bar_below under its bottom and the plates are
// centred plate_above over its top. Ends in the 2D images' state.
gpr field_portrait_extras(uint8_t* rdram, recomp_context* ctx, gpr g, const float (&win)[4][4], float bar_below,
                          float plate_above) {
    const auto& gfx = aidyn::settings::graphics();
    if (!gfx.field_bars && !gfx.spell_effects) return g;
    const float bright = std::clamp(read_f32(rdram, (gpr)kGlobals + 0x2040), 0.0f, 1.0f);
    const uint32_t alpha = (uint32_t)std::lround(255.0f * bright);
    if (alpha == 0) return g;  // faded out (as when the walk's HUD is freed)
    const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);  // gGlobals.party: Members[0..3], its size +0x24
    if (!heap_pointer(party)) return g;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    const uint32_t size = std::min<uint32_t>(MEM_BU(0x24, party), 4);
    bool drawn = false;
    for (uint32_t i = 0; i < size; i++) {
        const gpr sheet = MEM_W(4 * i, party);
        if (!heap_pointer(sheet)) continue;
        const float x0 = win[i][0], y0 = win[i][1], x1 = win[i][2], y1 = win[i][3], w = x1 - x0, f = w / 23.0f;
        if (gfx.field_bars) {
            const Vitals v = vitals_of(rdram, ctx, sheet);
            if (v.ok) {
                const float ly = y1 + bar_below;
                g = bar_pair(rdram, g, v, x0 + 1.5f, x1 - 1.5f, ly, ly + 1.25f, ly + 1.5f, ly + 2.5f, 0.25f, 0.25f, alpha, hs, vs);
                if ((v.stam <= 0 || tired_test()) && v.hp > 0) {
                    g = tired_mark(rdram, ctx, g, x0, y0, w, f, f, alpha);
                }
                drawn = true;
            }
        }
        if (gfx.spell_effects) {
            const std::vector<SpellEffect> all = spell_effects_of(rdram, sheet, (int)i, true);
            if (!all.empty()) {
                g = field_plates(rdram, ctx, g, all, x1 - 3.75f, y0 - plate_above, alpha, hs, vs);
                drawn = true;
            }
        }
    }
    if (!drawn) return g;
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}

// Portraits::FreeBorder's entry (clear_HUD_elements: the walk's HUD goes, for a fight, a cutscene, a load or the title).
extern "C" void aidyn_field_spell_icons_free(uint8_t* rdram, recomp_context* ctx) {
    for (gpr& icon : field_spell_icons) {
        if (heap_pointer(icon)) call_game(rdram, ctx, borg8_free, (uint32_t)icon);
        icon = 0;
    }
}

// ---- Spell and item descriptions in combat ----
// While an entry is highlighted in combat's held menus, what it does shows beside the menu (#23): a spell (X), and in
// the item menu (Y) a potion or the spell an item holds (a wand, a ring...). The text is the pause menu's Details
// (WidgetItemDetail): the spells' romstrings at ROM 0xB1FCFE30 (0x13A0 bytes, indexed through the spell ID table), the
// potions' at 0xB1FD1960 (0xA80 bytes, without their crafting recipe), wrapped to 140 units in the game's letters,
// with the combat log's soft shadow. The menu (gCombatCVertMenu, its box from aidyn_combat_menu_drawn): its scroll
// list +0x7C, that list's substruct +0x40 (rows +0x18, highlight +0x1E, count +0x20); each row's kind and what it
// holds: combat_entry_key. Aidyn Patch and Aidyn Plus keep the 1.0's texts (the same bytes, even for the spells
// they change). settings.json graphics.combat_descriptions (the ReChronicled page's Combat descriptions) off hides it;
// it used to follow the combat log, which hid the descriptions for anyone who turned the log off.
extern "C" void func_romstrings(uint8_t* rdram, recomp_context* ctx);  // RomString::Load(rom, size)
extern "C" void Entity__CheckSpellWizard(uint8_t* rdram, recomp_context* ctx);
extern "C" void CharSkills__getModdedSkill(uint8_t* rdram, recomp_context* ctx);
extern "C" void get_stat_train_price(uint8_t* rdram, recomp_context* ctx);   // CharStats::GetTraningPrice(stats, stat)
extern "C" void func_8007B5A4(uint8_t* rdram, recomp_context* ctx);          // CharStats::isStatCapped(stats, stat)
extern "C" void func_8007B5D0(uint8_t* rdram, recomp_context* ctx);          // CharStats::GetBase2(stats, stat)
extern "C" void addBaseStat(uint8_t* rdram, recomp_context* ctx);            // CharStats::AddBase(stats, stat, delta)
extern "C" void WidgetHealthGold__Update(uint8_t* rdram, recomp_context* ctx);
extern "C" void func_8003159C(uint8_t* rdram, recomp_context* ctx);          // DollMenuLists::UpdateMenus(this, member)
extern "C" void RomString__Free(uint8_t* rdram, recomp_context* ctx);

namespace {
    constexpr uint32_t kSpellStrings = 0xB1FCFE30, kSpellStringsSize = 0x13A0, kSpellAFunc = 0x80088958;
    constexpr uint16_t kSpellText[][2] = {
        {0x0300, 0x00},{0x0301, 0x01},{0x0302, 0x02},{0x0303, 0x03},{0x0304, 0x04},{0x0305, 0x05},{0x0306, 0x06},
        {0x0308, 0x07},{0x0309, 0x08},{0x030a, 0x09},{0x030c, 0x0a},{0x030d, 0x0b},{0x0310, 0x0c},{0x0312, 0x0d},
        {0x0313, 0x0e},{0x0314, 0x0f},{0x0315, 0x10},{0x0316, 0x11},{0x0317, 0x12},{0x0318, 0x13},{0x0319, 0x14},
        {0x031a, 0x15},{0x031b, 0x16},{0x031c, 0x17},{0x031d, 0x18},{0x031e, 0x19},{0x031f, 0x1a},{0x0320, 0x1b},
        {0x0321, 0x1c},{0x0322, 0x1d},{0x0323, 0x1e},{0x0324, 0x1f},{0x0326, 0x20},{0x0329, 0x21},{0x032a, 0x22},
        {0x032b, 0x23},{0x032d, 0x24},{0x032e, 0x25},{0x032f, 0x26},{0x0330, 0x27},{0x0331, 0x28},{0x0332, 0x29},
        {0x0333, 0x2a},{0x0334, 0x2b},{0x0335, 0x2c},{0x0336, 0x2d},{0x0337, 0x2e},{0x0338, 0x2f},{0x0339, 0x30},
        {0x033a, 0x31},{0x033b, 0x32},{0x033c, 0x33},{0x033d, 0x34},{0x033e, 0x35},{0x033f, 0x36} };
    // The potions' Details texts (String/PotionDetails), in PotionEnum order without Aspect and Jumping (never in the
    // game): Fire, Inferno, Sleep, Acid, Healing, Stamina, Curing, Antidote, Restore, Strength, Dexterity, Clarity,
    // Charisma, Defence, Stealth (as the game's own table at 0x800CF760 maps them). Each ends with the Alchemist's
    // recipe ("Creating a Fire Flask requires..."), left out in combat.
    constexpr uint32_t kPotionStrings = 0xB1FD1960, kPotionStringsSize = 0xA80;
    constexpr int kPotionText[17] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, -1, -1, 11, 12, 13, 14 };
    constexpr uint32_t kPotionAFunc = 0x80089114, kItemSpellAFunc = 0x80089178;  // the item menu's two row kinds
    // The X menu's skill rows (WidgetCombatSkills): Lay On Hands, Heal With Herbs, Perform. Their texts are the Details
    // of their skills (String/SkillDetails, 0x790 bytes, between the spells' and the potions': indexed by SkillEnum,
    // Healer 2, Troubador 9).
    constexpr uint32_t kLayOnHandsAFunc = 0x800889E8, kHerbsAFunc = 0x80088A58, kPerformAFunc = 0x800889B0;
    constexpr uint32_t kSkillStrings = 0xB1FD11D0, kSkillStringsSize = 0x790;
    std::vector<std::string> skill_texts;   // by SkillEnum, read once
    std::vector<std::string> spell_texts;   // by romstring index, read once
    std::vector<std::string> potion_texts;  // likewise
    uint32_t text_shown = 0;                // the entry whose lines are below (combat_entry_key)
    float spell_width = 0.0f;               // and the width they're wrapped to
    std::vector<std::string> spell_lines;

    // A romstring table's first count strings: each is its length (the byte before it), then its decoded letters
    // (func_romstrings): not aligned, so read byte by byte.
    std::vector<std::string> load_romstrings(uint8_t* rdram, recomp_context* ctx, uint32_t rom, uint32_t size,
                                             int count) {
        std::vector<std::string> out;
        const gpr strings = (gpr)(int32_t)call_game(rdram, ctx, func_romstrings, rom, size);
        if (!heap_pointer(strings)) {
            return out;
        }
        for (int i = 0; i < count; i++) {
            const gpr str = MEM_W(4 * i, strings);
            const uint32_t u = (uint32_t)str;
            std::string text;
            if (u >= 0x80000400u && u < 0x80E6A000u) {
                const int len = MEM_BU(-1, str);
                for (int k = 0; k < len; k++) {
                    const char c = (char)MEM_BU(k, str);
                    if (c == 0) break;
                    text += c;
                }
            }
            out.push_back(text);
        }
        call_game(rdram, ctx, RomString__Free, (uint32_t)strings);
        return out;
    }

    // The highlighted entry of the held X or Y menu: 0x10000 | a spell's ID, 0x30000 | the spell an item holds (a wand,
    // a ring...: cast from its charges), 0x20000 | a potion (PotionEnum), 0x40000 | a skill row (0 Lay On Hands,
    // 1 Heal With Herbs, 2 Perform), else 0. Those are all the rows the two menus make. The menu's rows: A function +0x18, varU8 +0x5C,
    // varU16 +0x5E. A spell row (func_80088958): its spellbook index in varU8. A potion row (WidgetCombatItems,
    // func_80089114): its item ID in varU16. An item's spell (func_80089178): varU16 where (2 armour, 3 shield,
    // 4 weapon, 5 gear) and varU8 the gear slot; the item (CharSheet +0x20 armour[2], +0x24 weapon, +0x28 gear list
    // -> pItem[]) -> spellCharge (+0x10) -> Spell (+0) -> its ID (+0).
    uint32_t combat_entry_key(uint8_t* rdram, gpr* spell_out = nullptr) {
        const gpr menu = combat_menu;
        if (!heap_pointer(menu) || MEM_W(0, (gpr)(int32_t)0x800E3170) != menu) return 0;
        const gpr list = MEM_W(0x7C, menu);
        const gpr sub = heap_pointer(list) ? MEM_W(0x40, list) : 0;
        if (!heap_pointer(sub)) return 0;
        const gpr rows = MEM_W(0x18, sub);
        const uint32_t hl = MEM_HU(0x1E, sub), count = MEM_HU(0x20, sub);
        if (!heap_pointer(rows) || hl >= count) return 0;
        const gpr row = MEM_W(4 * hl, rows);
        if (!heap_pointer(row)) return 0;
        const uint32_t afunc = (uint32_t)MEM_W(0x18, row), var8 = MEM_BU(0x5C, row), var16 = MEM_HU(0x5E, row);
        const gpr combat = MEM_W(0, kCombatP);
        const gpr ent = heap_pointer(combat) ? MEM_W(kCurrentEnt, combat) : 0;
        const gpr sheet = heap_pointer(ent) ? MEM_W(0x40, ent) : 0;
        if (!heap_pointer(sheet)) return 0;
        auto spell_key = [&](gpr spell) -> uint32_t { return heap_pointer(spell) ? 0x10000u | MEM_HU(0, spell) : 0; };
        if (afunc == kSpellAFunc) {
            const gpr book = MEM_W(0x2C, sheet);
            if (!heap_pointer(book) || var8 >= MEM_BU(4, book)) return 0;
            const gpr spells = MEM_W(0, book);
            if (spell_out != nullptr && heap_pointer(spells)) *spell_out = MEM_W(4 * var8, spells);
            return heap_pointer(spells) ? spell_key(MEM_W(4 * var8, spells)) : 0;
        }
        if (afunc == kLayOnHandsAFunc) return 0x40000u;
        if (afunc == kHerbsAFunc) return 0x40001u;
        if (afunc == kPerformAFunc) return 0x40002u;
        if (afunc == kPotionAFunc) {
            return (var16 >> 8) == 16 && (var16 & 0xFF) < 17 ? 0x20000u | (var16 & 0xFF) : 0;
        }
        if (afunc == kItemSpellAFunc) {
            gpr item = 0;
            if (var16 == 2 || var16 == 3) {
                const gpr armour = MEM_W(0x20, sheet);
                item = heap_pointer(armour) ? MEM_W(4 * (var16 - 2), armour) : 0;
            } else if (var16 == 4) {
                item = MEM_W(0x24, sheet);
            } else if (var16 == 5) {
                const gpr gear = MEM_W(0x28, sheet);
                const gpr items = heap_pointer(gear) ? MEM_W(0, gear) : 0;
                item = heap_pointer(items) && var8 < 12 ? MEM_W(4 * var8, items) : 0;
            }
            const gpr charge = heap_pointer(item) ? MEM_W(0x10, item) : 0;
            const uint32_t k = heap_pointer(charge) ? spell_key(MEM_W(0, charge)) : 0;
            return k != 0 ? (k | 0x20000u) : 0;  // 0x30000 | the spell: cast from the item's charges
        }
        return 0;
    }

    // That entry's description, or "".
    std::string combat_entry_text(uint8_t* rdram, recomp_context* ctx, uint32_t key) {
        if (key >> 16 == 1 || key >> 16 == 3) {
            if (spell_texts.empty()) {
                spell_texts = load_romstrings(rdram, ctx, kSpellStrings, kSpellStringsSize, (int)std::size(kSpellText));
            }
            for (const auto& [id, at] : kSpellText) {
                if (id == (key & 0xFFFF)) return at < spell_texts.size() ? spell_texts[at] : "";
            }
        } else if (key >> 16 == 4) {
            if (skill_texts.empty()) {
                skill_texts = load_romstrings(rdram, ctx, kSkillStrings, kSkillStringsSize, 18);
            }
            const size_t at = (key & 0xFF) == 2 ? 9 : 2;  // Troubador for Perform, Healer for the heals
            return at < skill_texts.size() ? skill_texts[at] : "";
        } else if (key >> 16 == 2) {
            if (potion_texts.empty()) {
                potion_texts = load_romstrings(rdram, ctx, kPotionStrings, kPotionStringsSize, 15);
            }
            const int at = kPotionText[key & 0xFF];
            std::string text = at >= 0 && at < (int)potion_texts.size() ? potion_texts[at] : "";
            const size_t recipe = text.find(" Creating ");  // what it does, not how an Alchemist makes it
            return recipe == std::string::npos ? text : text.substr(0, recipe);
        }
        return "";
    }
}

// Under the description, what the entry takes from the party's pack, with its icon: a spell its ingredient (the spell
// database's SpellRAM +0x23: none, spice, herb or gemstone; a cast uses one, combatEntity.cpp's TakeItem(..., 1)) as
// "1 / <in the pack>", a potion how many there are. A spell cast from an item's charges takes nothing. The count is the
// party's inventory's own (party 0x800D9684 +0x10, its vtable's GetItemIndex +0x50 / +0x54 and GetItemQuantity +0x68 /
// +0x6C, called through get_function), read each frame (it changes as spells are cast). The icon is the game's
// (GetItemImage, then loadBorg8: the item icon hooks give it its own, which the art pack paints), loaded once per item and
// drawn with N64BorgImageDraw (g, img, x, y, xOff, yOff, w, h, xScale, yScale, r, g, b, a).
extern "C" void GetItemImage(uint8_t* rdram, recomp_context* ctx);
extern "C" void borg8_free(uint8_t* rdram, recomp_context* ctx);
extern "C" void N64BorgImageDraw(uint8_t* rdram, recomp_context* ctx);
extern "C" recomp_func_t* get_function(int32_t addr);

namespace {
    constexpr gpr kIconIndexSlot = (gpr)(int32_t)0x80F81700;  // GetItemImage's u32* out (scratch above the game's 15 MB)
    uint16_t footer_item = 0;
    gpr footer_icon = 0;

    // The party's inventory: how many of item there are (0 if none).
    int pack_count(uint8_t* rdram, recomp_context* ctx, uint16_t item) {
        const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
        const gpr inv = heap_pointer(party) ? MEM_W(0x10, party) : 0;
        const gpr vt = heap_pointer(inv) ? MEM_W(0, inv) : 0;
        if (vt == 0) return 0;
        recomp_func_t* index_of = get_function(MEM_W(0x54, vt));
        recomp_func_t* quantity = get_function(MEM_W(0x6C, vt));
        if (index_of == nullptr || quantity == nullptr) return 0;
        const int32_t index = (int32_t)call_game(rdram, ctx, index_of, (uint32_t)(inv + (int16_t)MEM_HU(0x50, vt)), item);
        if (index < 0) return 0;
        return (int32_t)call_game(rdram, ctx, quantity, (uint32_t)(inv + (int16_t)MEM_HU(0x68, vt)), (uint32_t)index);
    }

    // The item's icon, loaded once (the last one freed).
    gpr item_icon(uint8_t* rdram, recomp_context* ctx, uint16_t item) {
        if (item == footer_item && heap_pointer(footer_icon)) return footer_icon;
        if (heap_pointer(footer_icon)) call_game(rdram, ctx, borg8_free, (uint32_t)footer_icon);
        footer_icon = 0;
        footer_item = item;
        MEM_W(0, kIconIndexSlot) = 0;
        call_game(rdram, ctx, GetItemImage, item, (uint32_t)kIconIndexSlot);
        const uint32_t index = (uint32_t)MEM_W(0, kIconIndexSlot);
        if (index != 0) footer_icon = (gpr)(int32_t)call_game(rdram, ctx, loadBorg8, index);
        return footer_icon;
    }
}

gpr draw_spell_info(uint8_t* rdram, recomp_context* ctx, gpr g) {
    const auto box = spell_info_box;
    spell_info_box.seen = false;
    const gpr font = MEM_W(0, kFontPtr);
    if (!box.seen || !aidyn::settings::graphics().combat_descriptions || !heap_pointer(font)) {
        return g;
    }
    gpr spell = 0;
    const uint32_t key = combat_entry_key(rdram, &spell);
    if (key == 0) {
        return g;
    }
    constexpr float kScale = 0.72f, kLine = 8.0f, kWidth = 140.0f;
    // Right of the menu's box, centred on its height; in 4:3 (no room right, and the combat log and the controls list
    // on the left) above it instead, under the turn-order bar, wider (clear of the corner portraits). The text is
    // placed from the picture's left edge (hud_begin), the box in the middle 4:3: shift by the picture's extra width.
    float aspect = view_aspect();
    if (aidyn::settings::graphics().aspect == aidyn::settings::Aspect::Window && aidyn::window_aspect() > 0.0f) {
        aspect = aidyn::window_aspect();
    }
    const float shift = std::max(0.0f, (240.0f * aspect - 320.0f) / 2.0f);
    constexpr float kAboveWidth = 200.0f, kBarBottom = 28.0f;
    const float right_x = box.x + box.w + 3.0f, right_room = 320.0f + shift - 4.0f - right_x;
    const bool right = right_room >= kWidth;
    const float width = right ? kWidth : kAboveWidth;
    if (key != text_shown || width != spell_width) {
        text_shown = key;
        spell_width = width;
        spell_lines.clear();
        const std::string text = combat_entry_text(rdram, ctx, key);
        const FontState st = font_save(rdram, font);
        call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
        std::string line, word;
        auto flush_word = [&] {
            if (word.empty()) return;
            const std::string tried = line.empty() ? word : line + " " + word;
            float tried_w = 0.0f;  // as print_text draws it: each letter's advance at kScale (the log's widths scaled up came out short)
            for (char ch : tried) tried_w += letter_advance(rdram, ctx, font, ch, kScale);
            if (!line.empty() && tried_w > width) {
                spell_lines.push_back(line);
                line = word;
            } else {
                line = tried;
            }
            word.clear();
        };
        for (char c : text) {
            if (c == ' ' || c == '\n') {
                flush_word();
                if (c == '\n' && !line.empty()) { spell_lines.push_back(line); line.clear(); }
            } else {
                word += c;
            }
        }
        flush_word();
        if (!line.empty()) spell_lines.push_back(line);
        font_restore(rdram, font, st);
    }
    if (spell_lines.empty()) {
        return g;
    }
    // The pack line: the item, how many it uses (spells) and how many there are.
    uint16_t item = 0;
    std::string pack;
    if (key >> 16 == 1) {
        const gpr db = MEM_W(0, (gpr)(int32_t)0x800E2B30);
        const gpr spells = heap_pointer(db) ? MEM_W(0x10, db) : 0;
        const uint32_t total = heap_pointer(db) ? MEM_BU(0, db) : 0;
        for (uint32_t i = 0; heap_pointer(spells) && i < total; i++) {
            if (MEM_HU(0x26 * i, spells) != (key & 0xFFFF)) continue;
            static constexpr uint16_t kIngredient[] = { 0, 0x111, 0x112, 0x113 };  // none, spice, herb, gemstone
            static constexpr const char* kName[] = { "", "Spice", "Herb", "Gemstone" };
            const uint32_t use = MEM_BU(0x26 * i + 0x23, spells);
            if (use >= 1 && use <= 3) {
                item = kIngredient[use];
                pack = std::string(kName[use]) + "   1 / " + std::to_string(pack_count(rdram, ctx, item));
            }
            break;
        }
    } else if (key == 0x40001u) {  // Heal With Herbs takes a herb (Party::HerbHeal)
        item = 0x112;
        pack = std::string("Herb   1 / ") + std::to_string(pack_count(rdram, ctx, item));
    } else if (key >> 16 == 2) {
        item = (uint16_t)(0x1000 | (key & 0xFF));
        pack = "In your pack: " + std::to_string(pack_count(rdram, ctx, item));
    }
    // The stamina line (#39): what it costs the one acting, and how much stamina they have. A spell: its ST less the
    // caster's rank in it (Entity::CheckSpellWizard), at least 1, as the game charges it (gear with a stamina bonus pays
    // first); Lay On Hands 3 (Party::PrintHeal); Heal With Herbs 5 less the Healer rank, at least 1 (Party::HerbHeal);
    // Perform 1 each round it goes on (CombatTurn). Not for potions or an item's spell.
    std::string stamina;
    {
        const gpr combat = MEM_W(0, kCombatP);
        const gpr ent = heap_pointer(combat) ? MEM_W(kCurrentEnt, combat) : 0;
        const gpr sheet = heap_pointer(ent) ? MEM_W(0x40, ent) : 0;
        const gpr stats = heap_pointer(sheet) ? MEM_W(0x18, sheet) : 0, skills = heap_pointer(sheet) ? MEM_W(0x1C, sheet) : 0;
        int cost = -1;
        const char* each = "";
        if (key >> 16 == 1 && heap_pointer(spell) && heap_pointer(sheet)) {
            const int rank = (int)(call_game(rdram, ctx, Entity__CheckSpellWizard, (uint32_t)sheet, (uint32_t)spell) & 0xFF);
            cost = std::max(1, (int)MEM_BU(0x17, spell) - rank);  // SpellInstance stamina (after the 0x14-byte ItemInstance)
        } else if (key == 0x40000u) {
            cost = 3;
        } else if (key == 0x40001u && heap_pointer(skills)) {
            const int healer = (int)(int8_t)(call_game(rdram, ctx, CharSkills__getModdedSkill, (uint32_t)skills, 2) & 0xFF);
            cost = std::max(1, 5 - healer);
        } else if (key == 0x40002u) {
            cost = 1;
            each = " a round";
        }
        if (cost > 0 && heap_pointer(stats)) {
            const int have = (int)(int32_t)call_game(rdram, ctx, CharStats__getModded, (uint32_t)stats, 5);  // STAT_STAM
            stamina = "Stamina   " + std::to_string(cost) + each + " / " + std::to_string(std::max(0, have));
        }
    }
    constexpr float kIcon = 9.0f;  // the icon's size (its 16x16 texels drawn this many units across)
    const float footer_h = (pack.empty() ? 0.0f : kIcon + 3.0f) + (stamina.empty() ? 0.0f : kLine + (pack.empty() ? 3.0f : 0.0f));
    const float lines_h = spell_lines.size() * kLine + footer_h;
    const float x0 = right ? right_x
                           : std::clamp(box.x + box.w / 2.0f - width / 2.0f, 4.0f - shift, 316.0f + shift - width);
    // (right of the menu: moved up if a long text would run off the foot of the screen)
    const float y0 = right ? std::max(kBarBottom, std::min(box.y + std::max(0.0f, (box.h - lines_h) / 2.0f), 236.0f - lines_h))
                           : std::max(kBarBottom, box.y - 3.0f - lines_h);
    g = hud_begin(rdram, g, false);
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    const FontState st = font_save(rdram, font);
    call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
    for (int pass = 0; pass < 2; pass++) {
        GfxCommand a[2];
        const int d = pass == 0 ? 2 : 0;
        gEXSetRectAlign(&a[0], G_EX_ORIGIN_LEFT, G_EX_ORIGIN_LEFT, d, d, d, d);
        g = put_cmds(rdram, g, a, 2);
        for (size_t k = 0; k < spell_lines.size(); k++) {
            MEM_W(0x1C, font) = (int32_t)(pass == 0 ? 0x000000E0u : 0xF2E6C8FFu);
            print_text(rdram, ctx, font, g, spell_lines[k], x0 + shift, y0 + k * kLine, kScale);
        }
        if (!pack.empty()) {
            MEM_W(0x1C, font) = (int32_t)(pass == 0 ? 0x000000E0u : 0xD8B070FFu);  // the combat log's gold
            print_text(rdram, ctx, font, g, pack, x0 + shift + kIcon + 3.0f,
                       y0 + spell_lines.size() * kLine + 3.0f + (kIcon - kLine) / 2, kScale);
        }
        if (!stamina.empty()) {  // under the pack line, in the stamina bar's blue
            MEM_W(0x1C, font) = (int32_t)(pass == 0 ? 0x000000E0u : 0x8EC5FFFFu);
            const float sy = y0 + spell_lines.size() * kLine + 3.0f + (pack.empty() ? 0.0f : kIcon + 1.0f);
            print_text(rdram, ctx, font, g, stamina, x0 + shift + kIcon + 3.0f, sy, kScale);
        }
    }
    font_restore(rdram, font, st);
    const gpr icon = pack.empty() ? 0 : item_icon(rdram, ctx, item);
    if (heap_pointer(icon)) {
        const uint32_t iw = MEM_HU(0x0A, icon), ih = MEM_HU(0x0C, icon);
        if (iw != 0 && ih != 0) {
            g = (gpr)(int32_t)call_game_stack(rdram, ctx, N64BorgImageDraw, (uint32_t)g, (uint32_t)icon,
                                              f32_bits(x0 + shift), f32_bits(y0 + spell_lines.size() * kLine + 2.0f),
                                              { 0, 0, iw, ih, f32_bits(kIcon / iw), f32_bits(kIcon / ih), 255, 255, 255, 255 });
        }
    }
    g = hud_end(rdram, g);
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}

// ---- Asset files ----
// Any of the game's assets (a Borg: a mesh, a texture, a model...) can come from a file in place of the ROM's: getBorgItem
// reads the asset's listing (type, compression, compressed and uncompressed sizes, offset) to its stack (+0x18),
// allocates the uncompressed size and decompresses the ROM's data into it, then sets it up (its pointers) as usual. With
// a file for the asset, the listing's size becomes the file's (0x80098D98, after the listing is read: s3 the index) and
// decompressBorg (its entry: a2 the buffer, a3 the size) copies the file in instead of decompressing. Everything after
// is the game's own, so a file in the asset's own format works as the original would. A first test (tools/models/
// borg2_mesh.py: a new mesh for a model from an OBJ); developers only for now: AIDYN_ASSET_DIR=<folder> with
// <index in hex>.bin files (3533.bin: the Small Shield's mesh); AIDYN_ASSET_LOG=1 lists every asset as it loads.
//
// A model's own copy of a mesh: <model>-<mesh>.bin (25cb-203d.bin: Alaron's torso) replaces that mesh in that model only.
// Meshes are shared (Alaron's 17 body parts are in at least six other characters' models), and getBorgItem hands every
// model the same loaded copy unless borgFlag (0x800E4850) is set, when it makes a private one (freed with its model:
// the header's index -1, borg_2_free). InitBorgScene (0x80099B6C, a model's setup: a0 the Borg5Header, its mesh count
// at +0x18 and mesh indices at +0x3C; its own index still in getBorgItem's s3, the header's written after) notes the meshes the model has its own files for; when it asks for
// one, getBorgItem's entry sets borgFlag and the file is that one. The private path also clears the mesh's shared cache
// entry (gBorgpointers[index], gBorgBytes[index]: the arrays at 0x800E4984 / 0x800E4988), which the other models still
// use: they are saved first and put back, with borgFlag, as getBorgItem returns.
namespace {
    struct AssetFile {
        bool checked = false;
        std::vector<uint8_t> bytes;
    };
    std::map<uint32_t, AssetFile> asset_files;
    std::map<std::pair<uint32_t, uint32_t>, AssetFile> model_files;  // (model, mesh) -> its own copy
    uint32_t asset_pending = 0xFFFFFFFF;  // the index getBorgItem is loading from a file, until decompressBorg copies it
    const std::vector<uint8_t>* asset_pending_file = nullptr;

    constexpr gpr kBorgFlag = (gpr)(int32_t)0x800E4850, kBorgPointers = (gpr)(int32_t)0x800E4984,
                  kBorgBytes = (gpr)(int32_t)0x800E4988;
    std::vector<uint32_t> model_pending;  // meshes the model being set up has its own files for
    uint32_t model_current = 0xFFFFFFFF;
    std::map<uint32_t, uint32_t> model_of;  // Borg5Header -> its index, as set up (the header's own isn't kept)
    struct ModelOverride {
        bool active = false;
        uint32_t model = 0, mesh = 0;
        int32_t flag = 0, pointer = 0;
        uint8_t count = 0;
    } model_override;

    const std::vector<uint8_t>* read_asset(AssetFile& f, const char* name, uint32_t index) {
        static const char* dir = std::getenv("AIDYN_ASSET_DIR");
        if (!f.checked) {
            f.checked = true;
            std::ifstream in(std::filesystem::path(dir) / name, std::ios::binary);
            if (in) {
                f.bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                fprintf(stdout, "Asset files: %s (%zu bytes) for asset %#x\n", name, f.bytes.size(), index);
                fflush(stdout);
            }
        }
        return f.bytes.empty() ? nullptr : &f.bytes;
    }

    bool assets_on() {
        static const char* dir = std::getenv("AIDYN_ASSET_DIR");
        return dir != nullptr && *dir != '\0';
    }

    const std::vector<uint8_t>* model_file(uint32_t model, uint32_t mesh) {
        if (!assets_on()) return nullptr;
        char name[24];
        snprintf(name, sizeof name, "%04x-%04x.bin", model, mesh);
        return read_asset(model_files[{ model, mesh }], name, mesh);
    }

    const std::vector<uint8_t>* asset_file(uint32_t index) {
        if (!assets_on()) return nullptr;
        char name[16];
        snprintf(name, sizeof name, "%04x.bin", index);
        return read_asset(asset_files[index], name, index);
    }
}

// InitBorgScene's entry: the meshes this model has its own copies of.
extern "C" void aidyn_model_init(uint8_t* rdram, recomp_context* ctx) {
    model_pending.clear();
    if (!assets_on()) return;
    const gpr b5 = ctx->r4;
    if (!heap_pointer(b5)) return;
    // The header's index is only written once the setup is done; getBorgItem, which calls it, still has the index in s3.
    model_current = (uint32_t)ctx->r19;
    model_of[(uint32_t)b5] = model_current;
    const int count = MEM_W(0x18, b5);
    const gpr list = MEM_W(0x3C, b5);
    static const bool log = std::getenv("AIDYN_ASSET_LOG") != nullptr;
    if (log) {
        fprintf(stdout, "Asset files: model %#x set up, %d meshes at %08x\n", model_current, count, (uint32_t)list);
        fflush(stdout);
    }
    if (count <= 0 || count > 256 || !heap_pointer(list)) return;
    for (int k = 0; k < count; k++) {
        const uint32_t mesh = (uint32_t)MEM_W(4 * k, list);
        if (model_file(model_current, mesh) != nullptr) model_pending.push_back(mesh);
    }
}

// getBorgItem's entry (a0 the index): a mesh the model being set up has its own copy of is loaded privately.
extern "C" void aidyn_asset_request(uint8_t* rdram, recomp_context* ctx) {
    if (model_pending.empty() || model_override.active) return;
    const uint32_t index = (uint32_t)ctx->r4;
    const auto it = std::find(model_pending.begin(), model_pending.end(), index);
    if (it == model_pending.end()) return;
    model_pending.erase(it);
    const gpr pointers = MEM_W(0, kBorgPointers), counts = MEM_W(0, kBorgBytes);
    if (!heap_pointer(pointers) || !heap_pointer(counts)) return;
    model_override = { true, model_current, index, MEM_W(0, kBorgFlag), MEM_W(4 * index, pointers),
                       MEM_BU(index, counts) };
    MEM_W(0, kBorgFlag) = 1;
}

// As getBorgItem returns (from aidyn_borg_loaded): the shared entry and borgFlag back as they were.
void asset_request_done(uint8_t* rdram, uint32_t index) {
    if (!model_override.active || index != model_override.mesh) return;
    const gpr pointers = MEM_W(0, kBorgPointers), counts = MEM_W(0, kBorgBytes);
    MEM_W(4 * index, pointers) = model_override.pointer;
    MEM_B(index, counts) = (int8_t)model_override.count;
    MEM_W(0, kBorgFlag) = model_override.flag;
    static const bool log = std::getenv("AIDYN_ASSET_LOG") != nullptr;
    if (log) {
        fprintf(stdout, "Asset files: model %#x has its own copy of mesh %#x\n", model_override.model, index);
        fflush(stdout);
    }
    model_override = {};
}

extern "C" void aidyn_asset_listing(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t index = (uint32_t)ctx->r19;
    static const bool log = std::getenv("AIDYN_ASSET_LOG") != nullptr;  // every asset as it loads: which to replace
    if (log) {
        fprintf(stdout, "Asset files: loading %#x (type %u, %u bytes)\n", index, MEM_HU(0x18, ctx->r29),
                (uint32_t)MEM_W(0x20, ctx->r29));
        fflush(stdout);
    }
    const std::vector<uint8_t>* file = model_override.active && index == model_override.mesh
                                           ? model_file(model_override.model, index) : asset_file(index);
    asset_pending = file != nullptr ? index : 0xFFFFFFFF;
    asset_pending_file = file;
    if (file != nullptr) {
        MEM_W(0x20, ctx->r29) = (int32_t)file->size();  // BorgListing.uncompressed
    }
}

extern "C" int aidyn_asset_decompress(uint8_t* rdram, recomp_context* ctx) {
    if (asset_pending == 0xFFFFFFFF) return 0;
    const std::vector<uint8_t>* file = asset_pending_file;
    if (file == nullptr || (uint32_t)ctx->r7 != file->size()) return 0;
    asset_pending = 0xFFFFFFFF;
    const gpr dest = ctx->r6;
    for (size_t i = 0; i < file->size(); i++) {
        MEM_B(i, dest) = (int8_t)(*file)[i];
    }
    return 1;
}

// ---- Skinned models ----
// A skinned character in place of a rigid model (a test, with the asset files above; tools/models/skinned_model.py
// writes both from a GLB). The game draws a character as rigid parts, each a mesh with its own matrix; a skinned mesh
// bends at the joints, which its formats can't hold. So the model's torso mesh (the carrier) holds the whole skinned
// mesh, the other parts are emptied, and every time the model is drawn (BorgAnimDrawSceneRaw's entry) its vertices
// are skinned here from <model>.skin: the frame of the animation the scene plays (SceneData.borg6's index, aniTime at
// +0x1F8) gives each joint's matrix (mesh rest -> model space, the root transform's own motion left out), each vertex
// blends its four joints, and positions (in the carrier's units: v * scale / 16 is metres) and normals go into the
// carrier's vertices (Vtx +6, unused by the RSP, holds which skinned vertex each is). Two vertex buffers in turn (the
// blob carries a second): Borg2Data.vertlist2 (+0x34) is pointed at the one just filled. The carrier's transform (6) is
// then given the root's matrix (transform 2, mfs[1]: the Borg5Struct2 at transform +0xC, mfs[1] at +0xC0), the space
// the skinned vertices are in. An animation the file lacks shows its first one's first frame.
namespace {
    struct Skin {
        uint32_t verts = 0, joints = 0, slot = 0, off_vtx = 0, off_vtx2 = 0, blob_verts = 0;
        struct Vert { float pos[3], nrm[3]; uint8_t joint[4]; float weight[4]; };
        std::vector<Vert> vert;
        std::map<uint32_t, std::pair<uint32_t, std::vector<float>>> anims;  // borg6 -> (frames, 12 floats per joint)
        uint32_t first = 0;
        bool flip = false;
    };
    std::map<uint32_t, std::unique_ptr<Skin>> skins;  // model -> its skin, or null

    Skin* skin_for(uint32_t model) {
        auto it = skins.find(model);
        if (it != skins.end()) return it->second.get();
        std::unique_ptr<Skin> s;
        char name[24];
        snprintf(name, sizeof name, "%04x.skin", model);
        std::ifstream in(std::filesystem::path(std::getenv("AIDYN_ASSET_DIR")) / name, std::ios::binary);
        if (in) {
            std::vector<char> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            uint32_t h[10];
            if (b.size() >= sizeof h && std::memcmp(b.data(), "AKS1", 4) == 0) {
                std::memcpy(h, b.data(), sizeof h);
                s = std::make_unique<Skin>();
                s->verts = h[2], s->joints = h[3], s->slot = h[5], s->off_vtx = h[6], s->off_vtx2 = h[7],
                s->blob_verts = h[8];
                size_t o = sizeof h;
                s->vert.resize(s->verts);
                for (auto& v : s->vert) {
                    std::memcpy(v.pos, &b[o], 24), std::memcpy(v.joint, &b[o + 24], 4),
                        std::memcpy(v.weight, &b[o + 28], 16);
                    o += 44;
                }
                for (uint32_t a = 0; a < h[4] && o + 8 <= b.size(); a++) {
                    uint32_t idx, frames;
                    std::memcpy(&idx, &b[o], 4), std::memcpy(&frames, &b[o + 4], 4);
                    o += 8;
                    std::vector<float> k(size_t(frames) * s->joints * 12);
                    std::memcpy(k.data(), &b[o], k.size() * 4);
                    o += k.size() * 4;
                    if (a == 0) s->first = idx;
                    s->anims[idx] = { frames, std::move(k) };
                }
                fprintf(stdout, "Skinned models: %s, %u vertices, %u joints, %zu animations\n", name, s->verts,
                        s->joints, s->anims.size());
                fflush(stdout);
            }
        }
        return (skins[model] = std::move(s)).get();
    }
}

void skinned_draw(uint8_t* rdram, gpr scene) {
    if (!assets_on()) return;
    const gpr b5 = MEM_W(0, scene);
    if (!heap_pointer(b5)) return;
    const auto m = model_of.find((uint32_t)b5);
    if (m == model_of.end()) return;
    Skin* s = skin_for(m->second);
    if (s == nullptr) return;
    const gpr list = MEM_W(0x3C, b5);  // Borg5Data.borg2p
    if ((uint32_t)MEM_W(0x18, b5) <= s->slot || !heap_pointer(list)) return;
    const gpr b2 = MEM_W(4 * s->slot, list);
    if (!heap_pointer(b2)) return;
    const gpr dat = MEM_W(0x58, b2);  // Borg2Header.dat
    if (!heap_pointer(dat) || (uint32_t)MEM_W(0x38, dat) != s->blob_verts) return;  // not the carrier
    const gpr transforms = MEM_W(0x28, b5);
    if (!heap_pointer(transforms)) return;
    const gpr root = MEM_W(0xC, transforms + 2 * 0x40), carrier = MEM_W(0xC, transforms + 6 * 0x40);
    if (!heap_pointer(root) || !heap_pointer(carrier)) return;

    // The animation and frame.
    const gpr b6 = MEM_W(4, scene);
    auto it = heap_pointer(b6) ? s->anims.find((uint32_t)MEM_W(0, b6)) : s->anims.end();
    uint32_t frame = 0;
    if (it == s->anims.end()) {
        it = s->anims.find(s->first);
    } else {
        const uint32_t t = MEM_HU(0x1F8, scene);
        frame = std::min<uint32_t>(t > 0 ? t - 1 : 0, it->second.first - 1);
    }
    const float* k = it->second.second.data() + size_t(frame) * s->joints * 12;

    // Skin every vertex: position and normal, in model space.
    static std::vector<float> out;
    out.resize(size_t(s->verts) * 6);
    for (uint32_t i = 0; i < s->verts; i++) {
        const Skin::Vert& v = s->vert[i];
        float p[3] = {}, n[3] = {};
        for (int j = 0; j < 4; j++) {
            const float w = v.weight[j];
            if (w == 0.0f || v.joint[j] >= s->joints) continue;
            const float* m = k + v.joint[j] * 12;
            for (int r = 0; r < 3; r++) {
                p[r] += w * (m[4 * r] * v.pos[0] + m[4 * r + 1] * v.pos[1] + m[4 * r + 2] * v.pos[2] + m[4 * r + 3]);
                n[r] += w * (m[4 * r] * v.nrm[0] + m[4 * r + 1] * v.nrm[1] + m[4 * r + 2] * v.nrm[2]);
            }
        }
        const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int r = 0; r < 3; r++) out[size_t(i) * 6 + r] = p[r], out[size_t(i) * 6 + 3 + r] = l > 0 ? n[r] / l : 0;
    }

    // Into the buffer not drawn last time, in the carrier's units.
    const float unit = 16.0f / read_f32(rdram, dat + 8);  // Borg2Data.scale
    s->flip = !s->flip;
    const gpr vtx = dat + (s->flip ? s->off_vtx2 : s->off_vtx);
    for (uint32_t i = 0; i < s->blob_verts; i++) {
        const gpr a = vtx + 16 * i;
        const uint32_t id = MEM_HU(6, a);
        if (id >= s->verts) continue;
        const float* o = &out[size_t(id) * 6];
        for (int r = 0; r < 3; r++) {
            MEM_H(2 * r, a) = (int16_t)std::clamp(std::lround(o[r] * unit), -32768L, 32767L);
            MEM_B(12 + r, a) = (int8_t)std::clamp(std::lround(o[3 + r] * 127.0f), -127L, 127L);
        }
    }
    MEM_W(0x34, dat) = (int32_t)vtx;  // Borg2Data.vertlist2: segment A for this draw

    // The carrier draws with the root's matrix.
    for (int w = 0; w < 16; w++) MEM_W(0xC0 + 4 * w, carrier) = MEM_W(0xC0 + 4 * w, root);
}

// ---- Buckler ----
// The Buckler's model (BORG5_ShieldBuckler; its vertices and display list are BORG2 asset 0x3520) was exported with
// every texture coordinate inside a patch of about 5x5 of its texture's 32x32 texels, so in the game its face shows a
// flat dark red-brown, the N64's picture and the HD one alike: the red studded leather with its gold bands never
// shows (every other shield covers its texture at least half). getBorgItem is hooked as it returns the loaded asset:
// the 33 vertices of its display list (Borg2Data vertlist2 at +0x34, count at +0x38; Vtx s, t at +8, +10) are given
// coordinates projected flat on the shield (x across, y down), so the texture covers it once. Only the model as the 1.0 ROM has it is changed (checked
// by its first vertex); a model already done gets the same values again (the asset stays loaded between uses).
namespace {
    constexpr uint32_t kBucklerVerts = 0x3520;
    constexpr int kBorg2Dat = 0x58;  // Borg2Header: head 8, lookat[2] 8, MtxF 64, dlist, dlistSet, dat
}

void asset_request_done(uint8_t* rdram, uint32_t index);  // "Asset files", above

extern "C" void aidyn_borg_loaded(uint8_t* rdram, uint32_t index, gpr header) {
    asset_request_done(rdram, index);
    if (index != kBucklerVerts || !heap_pointer(header)) {
        return;
    }
    const gpr dat = MEM_W(kBorg2Dat, header);
    if (!heap_pointer(dat) || MEM_W(4, dat) != 1 || MEM_W(0x38, dat) != 33) {
        return;
    }
    const gpr verts = MEM_W(0x34, dat);
    if (!heap_pointer(verts) || MEM_H(0, verts) != -98 || MEM_H(2, verts) != 0) {
        return;
    }
    const int count = MEM_W(0x38, dat);
    int x0 = 0x7FFF, x1 = -0x8000, y0 = 0x7FFF, y1 = -0x8000;
    for (int i = 0; i < count; i++) {
        const gpr v = verts + 16 * i;
        x0 = std::min<int>(x0, MEM_H(0, v)), x1 = std::max<int>(x1, MEM_H(0, v));
        y0 = std::min<int>(y0, MEM_H(2, v)), y1 = std::max<int>(y1, MEM_H(2, v));
    }
    constexpr float kPerTexel = 64.0f;  // the vertex format's S10.5, under the game's gSPTexture scale of one half
    for (int i = 0; i < count; i++) {
        const gpr v = verts + 16 * i;
        const float u = (MEM_H(0, v) - x0) / (float)(x1 - x0), w = (y1 - MEM_H(2, v)) / (float)(y1 - y0);
        MEM_H(8, v) = (int16_t)std::lround(u * 32.0f * kPerTexel);
        MEM_H(10, v) = (int16_t)std::lround(w * 32.0f * kPerTexel);
    }
}
// ---- FPS counter ----
// settings.json graphics.fps_counter (the Display page): the frames shown a second at the picture's top right corner,
// over everything (drawn last in Graphics::EndList), in the game's font with its HD letters and the combat log's soft
// shadow. The number is RT64's present timing (aidyn::shown_fps, twice a second): the frames you see, above the game's
// own 60 when RT64 draws in-between frames.
namespace aidyn {
    float shown_fps();  // src/main/rt64_context.cpp
}

gpr draw_fps_counter(uint8_t* rdram, recomp_context* ctx, gpr g) {
    const gpr font = MEM_W(0, kFontPtr);
    if (!aidyn::settings::graphics().fps_counter || !heap_pointer(font)) {
        return g;
    }
    // Top right (the controls card is at the top left while walking): its right end 6 texels from the edge, or left
    // of the fast-forward marker (x 292..312) while that shows.
    constexpr float kY = 9.0f, kScale = 0.7f;
    const std::string text = std::to_string((int)std::lround(aidyn::shown_fps())) + " FPS";
    put_text(rdram, text);
    const float width = (float)(int32_t)call_game(rdram, ctx, Font__GetWidthScaled, (uint32_t)font, (uint32_t)kLogText,
                                                  f32_bits(kScale));
    const float kX = (aidyn::input::fast_forward() ? 288.0f : 314.0f) - width;
    g = hud_begin(rdram, g, true);
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    const FontState st = font_save(rdram, font);
    call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
    for (int pass = 0; pass < 2; pass++) {
        GfxCommand a[2];
        const int d = pass == 0 ? 2 : 0;  // the shadow: the same text a little down and right
        const int off = -320 * 4;          // from the picture's right edge, as hud_begin(right)
        gEXSetRectAlign(&a[0], G_EX_ORIGIN_RIGHT, G_EX_ORIGIN_RIGHT, off + d, d, off + d, d);
        g = put_cmds(rdram, g, a, 2);
        MEM_W(0x1C, font) = (int32_t)(pass == 0 ? 0x000000E0u : 0xF2E6C8FFu);  // ivory, as the page words
        put_text(rdram, text);
        MEM_W(0, kLogGfx) = (int32_t)g;
        call_game_stack(rdram, ctx, func_800AA6E8, (uint32_t)font, (uint32_t)kLogGfx, (uint32_t)kLogText,
                        (uint32_t)(int)kX, { (uint32_t)(int)kY, f32_bits(kScale), f32_bits(kScale) });
        g = (gpr)(int32_t)MEM_W(0, kLogGfx);
    }
    font_restore(rdram, font, st);
    g = hud_end(rdram, g);
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}

// ---- Stuck checks per tick ----
// Two of the game's checks that a character is stuck measure progress per frame, and the N64 ran a frame every 3 or
// so game ticks (15-20 a second); at 60 frames a second a frame is 1 or 2 ticks, the same walk covers a third as much
// ground in one, and the checks fire on characters that are walking normally: in crowded fights enemies stop short
// and give up (spitzdano: "they get stuck and run into each other"). Both thresholds are scaled by the frame's ticks
// over 3, so a frame of 3 or more ticks is judged exactly as on the N64:
//   Actor::MoveTo (func_800159C8): it re-aims at its waypoint only once it has come 0.01 closer since it last did
//   (else aiTravelTime grows by the frame's ticks, and in combat the move is given up at 30), the double in f0 at
//   0x80015A34 (from 0x800CDCC8), against f2;
//   CombatStateFunc_5: the move's waitTimer (240) counts down every frame the mover went under 0.03 (its distance x
//   100 as a byte in v0, compared with 3 at 0x800220B0; the frame's ticks are the delta in s7); at 0 the move ends
//   where it is. The measured distance is scaled up instead (so the byte's own wrap above 2.55 stays as it was).
namespace {
    float frame_ticks(uint8_t* rdram) {
        return read_f32(rdram, (gpr)(int32_t)0x800D8094);  // gGlobals' frame delta (MoveTo's own aiTravelTime step)
    }
}

// AIDYN_COMBAT_MOVE_LOG=<file>: every frame of a fight, the combat state, whose turn it is and the move's waitTimer,
// and per fighter its position, collision radius, flags, aiTravelTime and destination: to see why characters stop.
void combat_move_log(uint8_t* rdram) {
    static FILE* f = [] {
        const char* path = std::getenv("AIDYN_COMBAT_MOVE_LOG");
        return (path != nullptr && *path != '\0') ? std::fopen(path, "w") : nullptr;
    }();
    static uint32_t frame = 0;
    if (f == nullptr) return;
    frame++;
    const gpr combat = MEM_W(0, (gpr)(int32_t)0x800E0BF0);
    if (!heap_pointer(combat)) return;
    const gpr current = MEM_W(0x2C, combat);
    std::fprintf(f, "%u state %u turn %d wait %d", frame, MEM_BU(0, (gpr)(int32_t)0x800D9454),
                 heap_pointer(current) ? (int)MEM_BU(0x20, current) : -1, (int)MEM_W(0x4FBC, combat));
    const int ents = std::min<int>(MEM_BU(0x01, combat), 18);
    for (int i = 0; i < ents; i++) {
        const gpr ent = MEM_W(0x52D0 + 4 * i, combat);
        if (!heap_pointer(ent)) continue;
        const int index = MEM_BU(0x20, ent);
        const gpr actor = index < 14 ? MEM_W(4 * index, (gpr)(int32_t)0x800D9488) : 0;
        if (!heap_pointer(actor)) continue;
        std::fprintf(f, " | %d %.3f %.3f r%.3f s%.2f c%.3f f%04x t%d d%.3f,%.3f", index, read_f32(rdram, actor + 0x68),
                     read_f32(rdram, actor + 0x70), read_f32(rdram, actor + 0x64), read_f32(rdram, actor + 0x30),
                     read_f32(rdram, actor + 0x38), MEM_HU(0x1E, actor), (int)(int16_t)MEM_HU(0x25C, actor), read_f32(rdram, actor + 0x260),
                     read_f32(rdram, actor + 0x264));
    }
    std::fprintf(f, "\n");
    if (frame % 60 == 0) std::fflush(f);
}

// ---- Crowded fights: moving around each other ----
// In a crowd the original AI walks every attacker straight at its waypoint and pushes into whoever is in the way
// (characters are spheres pushed apart, and a mover touching two is put back where it was): it stalls until MoveTo's
// 30 ticks without progress run out (its aiTravelTime, which the game never resets within a move) and gives up where
// it stands; and a move planned onto a cell the grid thinks free often ends against a body there (a character's grid
// cell is its position rounded down, up to a cell from where it stands). spitzdano's wolves fight (four wolves on
// Rheda) logged every wolf move ending that way. In a fight's move (state 5, the fighter whose turn it is), at
// MoveTo's progress check:
//   - a fighter pressed against the mover and ahead of it (within their radii and 0.15, in front): the mover is
//     turned to slide along its side (keeping the same side, so it doesn't swing between them), for up to 2 seconds;
//   - one standing on the mover's waypoint (it can't be reached): the mover takes the nearest free spot touching its
//     target instead (16 round it; up to twice a move), and if there's none, or the one in the way is its target
//     (it has arrived), the move gives up at once (aiTravelTime past its limit), as the game's own give-up would
//     after its 30 ticks, the AI acting from where it stands (attacking, in reach);
//   - progress again resets aiTravelTime, so a few stalled frames early in a long move no longer end it later.
namespace {
    constexpr gpr kCombatActors = (gpr)(int32_t)0x800D9488;  // gGlobals.combatActors[14]
    struct Slide { uint32_t actor = 0; int side = 0; int frames = 0, retargets = 0; };
    Slide slide;  // the move under way (a new one: another mover, or half a second since the last step)
    std::chrono::steady_clock::time_point slide_seen;

    bool combat_mover(uint8_t* rdram, gpr actor) {
        if (MEM_BU(0, (gpr)(int32_t)0x800D9454) != 5) return false;  // combatBytes[0]: a move
        const gpr combat = MEM_W(0, (gpr)(int32_t)0x800E0BF0);
        if (!heap_pointer(combat)) return false;
        const gpr current = MEM_W(0x2C, combat);
        if (!heap_pointer(current)) return false;
        const int index = MEM_BU(0x20, current);
        return index < 14 && MEM_W(4 * index, kCombatActors) == (int32_t)actor;
    }

    // The fighter whose turn it is: its target's actor, or 0. An AI's is its CombatAIInfo's entIndex (aiP +0x44,
    // the s8 at +5), a party member's CombatEntity.TargetIndex (+0x10).
    gpr mover_target(uint8_t* rdram) {
        const gpr combat = MEM_W(0, (gpr)(int32_t)0x800E0BF0);
        const gpr current = heap_pointer(combat) ? MEM_W(0x2C, combat) : 0;
        if (!heap_pointer(current)) return 0;
        const gpr ai = MEM_W(0x44, current);
        const int32_t t = heap_pointer(ai) ? (int32_t)MEM_B(5, ai) : MEM_W(0x10, current);
        if (t < 0 || t >= std::min<int>(MEM_BU(0x01, combat), 18)) return 0;
        const gpr ent = MEM_W(0x52D0 + 4 * t, combat);
        if (!heap_pointer(ent)) return 0;
        const int index = MEM_BU(0x20, ent);
        return index < 14 ? MEM_W(4 * index, kCombatActors) : 0;
    }

    float actor_radius(uint8_t* rdram, gpr a) {
        return read_f32(rdram, a + 0x64) * read_f32(rdram, a + 0x30);
    }

    // A free spot touching the target (nobody else within their radii and 0.05 of it), nearest the mover.
    bool free_spot_by(uint8_t* rdram, gpr actor, gpr target, float* sx, float* sz) {
        const float px = read_f32(rdram, actor + 0x68), pz = read_f32(rdram, actor + 0x70), rm = actor_radius(rdram, actor);
        const float tx = read_f32(rdram, target + 0x68), tz = read_f32(rdram, target + 0x70);
        const float ring = rm + actor_radius(rdram, target) + 0.15f;
        float best = 1e9f;
        for (int k = 0; k < 16; k++) {
            const float a = (float)k * 3.14159265f / 8.0f, cx = tx + ring * std::cos(a), cz = tz + ring * std::sin(a);
            bool free = true;
            for (int i = 0; i < 14 && free; i++) {
                const gpr o = MEM_W(4 * i, kCombatActors);
                if (!heap_pointer(o) || o == actor || o == target || MEM_H(2, o) == 0 || (MEM_HU(0x1E, o) & 0x400) != 0) continue;
                free = std::hypot(read_f32(rdram, o + 0x68) - cx, read_f32(rdram, o + 0x70) - cz) >= rm + actor_radius(rdram, o) + 0.05f;
            }
            const float d = std::hypot(cx - px, cz - pz);
            if (free && d < best) best = d, *sx = cx, *sz = cz;
        }
        return best < 1e9f;
    }
}

extern "C" void aidyn_moveto_progress(uint8_t* rdram, recomp_context* ctx) {
    const float ticks = std::clamp(frame_ticks(rdram), 1.0f, 3.0f);
    ctx->f0.d *= ticks / 3.0;
    const gpr actor = ctx->r16, sp = ctx->r29;
    if (!heap_pointer(actor) || !combat_mover(rdram, actor)) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (slide.actor != (uint32_t)actor || now - slide_seen > std::chrono::milliseconds(500)) {
        slide = { (uint32_t)actor, 0, 0, 0 };
    }
    slide_seen = now;
    const bool progress = ctx->f0.d < ctx->f2.d;
    if (progress) {
        MEM_H(0x25C, actor) = 0;  // aiTravelTime: counts stalls since the last progress
    }
    // The way to the waypoint, as MoveTo has it at sp+0x10: (x, -z).
    const float px = read_f32(rdram, actor + 0x68), pz = read_f32(rdram, actor + 0x70);
    const float wx = read_f32(rdram, actor + 0x260), wz = read_f32(rdram, actor + 0x264);
    float dx = read_f32(rdram, sp + 0x10), dy = read_f32(rdram, sp + 0x14);
    const float dl = std::sqrt(dx * dx + dy * dy);
    if (dl < 1e-4f) return;
    dx /= dl, dy /= dl;
    const float rm = read_f32(rdram, actor + 0x64) * read_f32(rdram, actor + 0x30);
    gpr blocker = 0;
    float bx = 0, by = 0, best = 1e9f;
    for (int i = 0; i < 14; i++) {
        const gpr other = MEM_W(4 * i, kCombatActors);
        if (!heap_pointer(other) || other == actor || MEM_H(2, other) == 0 || (MEM_HU(0x1E, other) & 0x400) != 0) continue;
        const float ox = read_f32(rdram, other + 0x68), oz = read_f32(rdram, other + 0x70);
        const float ro = read_f32(rdram, other + 0x64) * read_f32(rdram, other + 0x30);
        const float vx = ox - px, vy = -(oz - pz), d = std::sqrt(vx * vx + vy * vy);
        if (d > rm + ro + 0.15f || d < 1e-4f || (vx * dx + vy * dy) / d < 0.3f) continue;
        if (std::hypot(ox - wx, oz - wz) < rm + ro) {  // on the waypoint: a free spot by the target, or give up
            const gpr target = mover_target(rdram);
            float sx = 0, sz = 0;
            if (heap_pointer(target) && other != target && slide.retargets < 2 && free_spot_by(rdram, actor, target, &sx, &sz)) {
                slide.retargets++;
                slide.side = 0, slide.frames = 0;
                write_f32(rdram, actor + 0x260, sx);
                write_f32(rdram, actor + 0x264, sz);
                const float nx = sx - px, ny = -(sz - pz), nl = std::max(1e-4f, std::sqrt(nx * nx + ny * ny));
                write_f32(rdram, sp + 0x10, nx / nl);
                write_f32(rdram, sp + 0x14, ny / nl);
                MEM_H(0x25C, actor) = 0;
                ctx->f0.d = -1e30;  // re-aim at the new spot this frame
                return;
            }
            MEM_H(0x25C, actor) = 0x7000;  // past its limit (30, or 300), with room for the frame's ticks
            ctx->f0.d = 1e30;  // the no-progress branch, which gives the move up
            return;
        }
        if (d < best) best = d, blocker = other, bx = vx / d, by = vy / d;
    }
    if (blocker == 0) {
        slide.side = 0, slide.frames = 0;  // (the retargets count for the whole move)
        return;
    }
    if (++slide.frames > 120) return;  // 2 seconds: the game's own stall and give-up take over
    if (slide.side == 0) {  // the side nearer the waypoint, kept from then on
        slide.side = (-by * dx + bx * dy) >= 0.0f ? 1 : -1;
    }
    float tx = -by * (float)slide.side, ty = bx * (float)slide.side;  // along the blocker's side
    tx = tx * 0.85f + dx * 0.15f, ty = ty * 0.85f + dy * 0.15f;
    const float tl = std::sqrt(tx * tx + ty * ty);
    write_f32(rdram, sp + 0x10, tx / tl);
    write_f32(rdram, sp + 0x14, ty / tl);
    ctx->f0.d = -1e30;  // re-aim this frame (MoveTo turns toward sp+0x10)
}

extern "C" void aidyn_combat_move_watch(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t moved = (uint32_t)ctx->r2 & 0xFF, ticks = std::clamp<uint32_t>((uint32_t)ctx->r23 & 0xFFFF, 1, 3);
    if (moved < 3 && ticks < 3) {
        ctx->r2 = (gpr)(moved * 3 / ticks);
    }
}

// ---- Restored instrument samples (#12) ----
// The game's instrument samples (Borg11 records: flag +0, BORG11_8bit 0x4 or BORG11_16BE 0x8; len in bytes +4;
// samples +8; wav +0xC) were filtered when they were made: half of the notes the music plays have nothing above
// about 3.3 kHz. The rechronicled-samples pack (<data folder>/sample-packs/rechronicled-samples, or beside the
// executable; made by tools/audio/sample_pack.py, kept in the sound/ submodule) has each one the music plays restored: redrawn whole by AudioSR (the lost treble back,
// the 8-bit hiss gone), at its own length and loop points, as 16-bit mono WAVs named by the key the sample's own data
// gives, "<samples>-<flag>-<FNV-1a of its first 256 bytes>". When the music starts a note (DCM AddVoice,
// func_8008F778's entry, through src/game/music_log.cpp) on a sample the pack has, the sample's record is pointed at
// a block of the game's heap (operator new) holding the restored one, 16-bit big-endian, its format and length
// changed to match: the game's own mixer plays it, with the same loop points, volumes and pans. The block goes with
// the sample (HeapFree on the record: the "Heap trace" hook below); switched off (settings.json
// audio.restored_samples, the ReChronicled page's Instruments row), each record gets its own data back on its next
// note and the block is freed a few seconds later (a voice still playing reads it until then). The audio microcode
// reaches only the first 16 MB (its DMA masks to 24 bits), hence the game's heap and not the port's.
extern "C" void new_(uint8_t* rdram, recomp_context* ctx);
extern "C" void delete_(uint8_t* rdram, recomp_context* ctx);

namespace {
    struct PatchedSample {
        uint32_t flag, len, wav;  // the record's own
        gpr block;                // ours
    };
    std::recursive_mutex samples_lock;  // (freeing a block goes through HeapFree, whose hook takes it again)
    std::unordered_map<std::string, std::vector<int16_t>> restored_pcm;  // by key, loaded once
    std::unordered_map<uint32_t, PatchedSample> patched_samples;         // by the record's address
    std::vector<std::pair<gpr, std::chrono::steady_clock::time_point>> pending_frees;
    std::once_flag restored_loaded;

    // <data folder>/sample-packs/rechronicled-samples, else sample-packs next to the executable (a release's copy, as
    // its texture packs).
    std::filesystem::path restored_pack() {
        const std::filesystem::path data = aidyn::settings::folder() / "sample-packs" / "rechronicled-samples";
        std::error_code ec;
        if (std::filesystem::is_directory(data, ec)) return data;
        return aidyn::platform::resources_dir() / "sample-packs" / "rechronicled-samples";
    }

    // A pack WAV: 16-bit mono PCM, the "data" chunk.
    std::vector<int16_t> read_wav16(const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        char riff[12];
        if (!in.read(riff, 12) || std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(riff + 8, "WAVE", 4) != 0) return {};
        uint16_t channels = 0, bits = 0;
        for (;;) {
            char id[4];
            uint32_t size = 0;
            if (!in.read(id, 4) || !in.read(reinterpret_cast<char*>(&size), 4)) return {};
            if (std::memcmp(id, "fmt ", 4) == 0) {
                std::vector<char> fmt(size);
                if (!in.read(fmt.data(), size) || size < 16) return {};
                std::memcpy(&channels, fmt.data() + 2, 2);
                std::memcpy(&bits, fmt.data() + 14, 2);
            } else if (std::memcmp(id, "data", 4) == 0) {
                if (channels != 1 || bits != 16) return {};
                std::vector<int16_t> pcm(size / 2);
                in.read(reinterpret_cast<char*>(pcm.data()), (std::streamsize)(pcm.size() * 2));
                return pcm;
            } else {
                in.seekg(size + (size & 1), std::ios::cur);
            }
        }
    }

    void load_restored() {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(restored_pack(), ec)) {
            if (e.path().extension() != ".wav") continue;
            std::vector<int16_t> pcm = read_wav16(e.path());
            if (!pcm.empty()) restored_pcm.emplace(e.path().stem().string(), std::move(pcm));
        }
        if (!restored_pcm.empty()) {
            fprintf(stderr, "Restored samples: %zu from %s\n", restored_pcm.size(), restored_pack().string().c_str());
        }
    }

    std::string restored_key(uint8_t* rdram, gpr sample) {
        const uint32_t len = (uint32_t)MEM_W(4, sample);
        const gpr wav = MEM_W(0xC, sample);
        uint32_t h = 0x811C9DC5u;
        for (uint32_t i = 0; i < len && i < 256; i++) {
            h = (h ^ MEM_BU(i, wav)) * 0x01000193u;
        }
        char key[48];
        std::snprintf(key, sizeof key, "%u-%u-%08x", (uint32_t)MEM_W(8, sample), (uint32_t)MEM_W(0, sample), h);
        return key;
    }

    void free_due(uint8_t* rdram, recomp_context* ctx, bool all) {
        const auto now = std::chrono::steady_clock::now();
        for (size_t i = 0; i < pending_frees.size();) {
            if (all || now - pending_frees[i].second > std::chrono::seconds(4)) {
                call_game(rdram, ctx, delete_, (uint32_t)pending_frees[i].first);
                pending_frees.erase(pending_frees.begin() + (long)i);
            } else {
                i++;
            }
        }
    }
}

bool aidyn_restored_samples_available() {
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(restored_pack(), ec)) {
        if (e.path().extension() == ".wav") return true;
    }
    return false;
}

// The sample's own format, length and data (as the game made it, restored or not), for the music log.
void aidyn_sample_original(uint8_t* rdram, gpr sample, uint32_t* flag, uint32_t* len, uint32_t* wav) {
    std::lock_guard g(samples_lock);
    const auto it = patched_samples.find((uint32_t)sample);
    if (it != patched_samples.end() && (uint32_t)MEM_W(0xC, sample) == (uint32_t)it->second.block) {
        *flag = it->second.flag, *len = it->second.len, *wav = it->second.wav;
    } else {
        *flag = (uint32_t)MEM_W(0, sample), *len = (uint32_t)MEM_W(4, sample), *wav = (uint32_t)MEM_W(0xC, sample);
    }
}

// AddVoice's entry: the note's sample (a2) restored, or its own again.
extern "C" void aidyn_samples_voice(uint8_t* rdram, recomp_context* ctx) {
    const gpr sample = ctx->r6;
    if (!heap_pointer(sample)) return;
    std::call_once(restored_loaded, load_restored);
    std::lock_guard g(samples_lock);
    free_due(rdram, ctx, false);
    if (restored_pcm.empty()) return;
    auto it = patched_samples.find((uint32_t)sample);
    if (it != patched_samples.end() && (uint32_t)MEM_W(0xC, sample) != (uint32_t)it->second.block) {
        patched_samples.erase(it);  // a record at a freed one's address: not ours
        it = patched_samples.end();
    }
    const bool on = aidyn::settings::audio().restored_samples;
    if (it != patched_samples.end()) {
        if (!on) {  // switched off: its own data back, the block freed once no voice can still be reading it
            MEM_W(0, sample) = (int32_t)it->second.flag;
            MEM_W(4, sample) = (int32_t)it->second.len;
            MEM_W(0xC, sample) = (int32_t)it->second.wav;
            pending_frees.push_back({ it->second.block, std::chrono::steady_clock::now() });
            patched_samples.erase(it);
        }
        return;
    }
    if (!on) return;
    const uint32_t flag = (uint32_t)MEM_W(0, sample), frames = (uint32_t)MEM_W(8, sample);
    const auto r = restored_pcm.find(restored_key(rdram, sample));
    if (r == restored_pcm.end() || r->second.size() != frames || (flag & 0xC) == 0) return;
    const gpr block = (gpr)(int32_t)call_game(rdram, ctx, new_, frames * 2);
    if (!heap_pointer(block)) return;
    for (uint32_t i = 0; i < frames; i++) MEM_H(2 * i, block) = r->second[i];
    patched_samples[(uint32_t)sample] = { flag, (uint32_t)MEM_W(4, sample), (uint32_t)MEM_W(0xC, sample), block };
    MEM_W(0, sample) = (int32_t)((flag & ~0x4u) | 0x8u);  // 16-bit big-endian
    MEM_W(4, sample) = (int32_t)(frames * 2);
    MEM_W(0xC, sample) = (int32_t)block;
}

namespace {
    // HeapFree's entry: a restored sample's record going (its Borg11 freed): our block with it.
    void restored_sample_freed(uint8_t* rdram, recomp_context* ctx, gpr p) {
        std::lock_guard g(samples_lock);
        const auto it = patched_samples.find((uint32_t)p);
        if (it == patched_samples.end()) return;
        const gpr block = it->second.block;
        const bool ours = (uint32_t)MEM_W(0xC, p) == (uint32_t)block;
        patched_samples.erase(it);
        if (ours) call_game(rdram, ctx, delete_, (uint32_t)block);
    }
}

// ---- Heap trace ----
// spitzdano's game crashed at draw distance 3 near the hut by the first forest (2026-10-19): a prop's model (a SceneData
// one of the game's own cells still pointed at, its second detail level) had been overwritten with zeros, and
// BorgAnimDrawSceneRaw read through its zeroed Borg5 pointer. Such a model is now skipped (aidyn_scene_draw_begin)
// and reported once on stdout. AIDYN_HEAP_TRACE=1 also finds what did it: the game's HeapAlloc, HeapFree, _bzero,
// memset and AllocFreeQueueItem (models are freed through its free queue: who queued one) are recorded in a ring
// with the host call stack, and at the end of every frame every prop model the maps point at (the game's 3x3 cells,
// the far props' maps) is checked: its heap block still in use (the size tag before it has bit 0 set) and its Borg5
// pointer intact. The first one that isn't goes to heap-trace.txt in the settings folder with every recorded event
// that touched its block.

namespace {
    bool heap_trace_on() {
        static const bool on = [] {
            const char* v = std::getenv("AIDYN_HEAP_TRACE");
            return v != nullptr && *v != '\0' && std::strcmp(v, "0") != 0;
        }();
        return on;
    }

    struct HeapEvent {
        uint32_t frame;
        char kind;  // A alloc, F free, Z bzero, M memset, Q queued to be freed
        uint32_t addr, size;
        int depth;
        void* stack[10];
    };
    constexpr size_t kHeapRing = 1 << 18;
    std::vector<HeapEvent> heap_ring;
    size_t heap_ring_next = 0;
    uint32_t heap_frame = 0;
    bool heap_reported = false;
    HeapEvent alloc_pending;

    void heap_record(char kind, uint32_t addr, uint32_t size, const HeapEvent* stack_from = nullptr) {
        if (heap_ring.empty()) {
            heap_ring.resize(kHeapRing);
        }
        HeapEvent& e = heap_ring[heap_ring_next++ % kHeapRing];
        e.frame = heap_frame;
        e.kind = kind;
        e.addr = addr;
        e.size = size;
        if (stack_from != nullptr) {
            e.depth = stack_from->depth;
            std::memcpy(e.stack, stack_from->stack, sizeof(e.stack));
        }
        else {
            e.depth = aidyn::platform::capture_stack(e.stack, 10);
        }
    }

    void heap_report(uint8_t* rdram, const char* where, int voxel, int model, gpr scene) {
        heap_reported = true;
        const uint32_t s = (uint32_t)scene, block = s - 4;
        const uint32_t tag = (uint32_t)MEM_W(-4, scene);
        std::string out;
        char line[256];
        std::snprintf(line, sizeof line, "frame %u: %s, voxel %d model %d: model %08x (block %08x, size tag %08x, %s), "
                      "Borg5 pointer %08x\n", heap_frame, where, voxel, model, s, block, tag,
                      (tag & 1) ? "in use" : "FREE", (uint32_t)MEM_W(0, scene));
        out += line;
        const uint32_t lo = block - 0x40, hi = block + std::max<uint32_t>(tag & ~1u, 0x120) + 0x40;
        const size_t n = std::min(heap_ring_next, kHeapRing);
        for (size_t i = 0; i < n; i++) {
            const HeapEvent& e = heap_ring[(heap_ring_next - n + i) % kHeapRing];
            const uint32_t a = e.kind == 'Q' ? e.addr : e.addr, end = a + std::max<uint32_t>(e.size, 4);
            if (end <= lo || a >= hi) {
                continue;
            }
            std::snprintf(line, sizeof line, "  frame %u %c %08x size %x\n", e.frame, e.kind, a, e.size);
            out += line;
            const std::vector<std::string> names = aidyn::platform::describe_stack(e.stack, e.depth);
            for (size_t k = 1; k < names.size(); k++) {
                out += "      ";
                out += names[k];
                out += "\n";
            }
        }
        std::fputs(out.c_str(), stdout);
        std::fflush(stdout);
        if (FILE* f = std::fopen((aidyn::settings::folder() / "heap-trace.txt").string().c_str(), "w")) {
            std::fputs(out.c_str(), f);
            std::fclose(f);
        }
    }

    void heap_check_map(uint8_t* rdram, gpr map, const char* where) {
        if (heap_reported || !heap_pointer(map)) {
            return;
        }
        const gpr dat = map + 8, voxels = MEM_W(kB9Voxels, dat);
        const int count = MEM_HU(kB9VoxelCount, dat);
        for (int i = 0; heap_pointer(voxels) && i < count && !heap_reported; i++) {
            const gpr v = voxels + kVoxelSize * i;
            if (MEM_HU(kVoxelType, v) != 0) {
                continue;
            }
            const bool b7 = (MEM_HU(kSceneFlags, v) & 2) != 0;
            for (int j = 0; j < 3 && j < MEM_HU(kSceneCount, v); j++) {
                const gpr scene = MEM_W(0, v + kSceneModels + 12 * j + 8);
                if (scene == 0) {
                    continue;
                }
                const bool used = heap_pointer(scene) && (MEM_W(-4, scene) & 1);
                if (!used || (!b7 && !scene_intact(rdram, scene))) {
                    heap_report(rdram, where, i, j, scene);
                    return;
                }
            }
        }
    }
}

bool scene_intact(uint8_t* rdram, gpr scene) {
    if (heap_pointer(scene) && heap_pointer(MEM_W(0, scene))) {
        return true;
    }
    static std::set<uint32_t> told;
    if (told.insert((uint32_t)scene).second) {
        std::fprintf(stdout, "Skipped a damaged prop model at %08x (its Borg5 pointer %08x)\n", (uint32_t)scene,
                     heap_pointer(scene) ? (uint32_t)MEM_W(0, scene) : 0u);
        std::fflush(stdout);
    }
    return false;
}

// func_80093CAC's entry (a0 = display list, a1 = a model's mesh): it loads the mesh's texture, whose header (a1 +0x10)
// starts with its type (0..8), a size looked up by func_80093748, which stops the game (Crash::ManualCrash) on any
// other value. A texture whose memory was overwritten (spitzdano's game, the first forest at draw distance 3, after
// opening the pause menu, 2026-10-23: the damage the "Skipped a damaged prop model" check finds in a model's own
// pointer, here in its texture) is skipped instead: the function returns the display list unchanged, so the mesh draws
// with the texture before it for that frame. Reported once on stdout, and with AIDYN_HEAP_TRACE=1 its block's history
// goes to heap-trace.txt.
extern "C" int aidyn_texture_intact(uint8_t* rdram, recomp_context* ctx) {
    const gpr mesh = ctx->r5;
    const gpr texture = heap_pointer(mesh) ? MEM_W(0x10, mesh) : 0;
    if (heap_pointer(texture) && (uint16_t)MEM_HU(0, texture) <= 8) {
        return 1;
    }
    static std::set<uint32_t> told;
    if (told.insert((uint32_t)texture).second) {
        std::fprintf(stdout, "Skipped a damaged texture at %08x (mesh %08x, type %d)\n", (uint32_t)texture,
                     (uint32_t)mesh, heap_pointer(texture) ? (int)(int16_t)MEM_HU(0, texture) : -1);
        std::fflush(stdout);
    }
    if (heap_trace_on() && !heap_reported && heap_pointer(texture)) {
        heap_report(rdram, "a damaged texture", -1, -1, texture);
    }
    return 0;
}

void heap_trace_frame(uint8_t* rdram) {
    if (!heap_trace_on()) {
        return;
    }
    heap_frame++;
    char where[32];
    for (int i = 0; i < 9; i++) {
        std::snprintf(where, sizeof where, "game cell %d", i);
        heap_check_map(rdram, MEM_W(0xC, (gpr)(kZoneDatMtx + 0x20 * i)), where);
    }
    for (int k = 0; k < kSide * kSide; k++) {
        std::snprintf(where, sizeof where, "far props slot %d", k);
        heap_check_map(rdram, far_maps[k], where);
    }
}

extern "C" void aidyn_heap_alloc_begin(uint8_t* rdram, recomp_context* ctx) {
    if (heap_trace_on()) {
        alloc_pending.depth = aidyn::platform::capture_stack(alloc_pending.stack, 10);
    }
}

extern "C" void aidyn_heap_alloc_end(uint8_t* rdram, recomp_context* ctx) {
    if (heap_trace_on() && heap_pointer(ctx->r2)) {
        heap_record('A', (uint32_t)ctx->r2 - 4, (uint32_t)MEM_W(-4, ctx->r2) & ~1u, &alloc_pending);
    }
}

extern "C" void aidyn_heap_free(uint8_t* rdram, recomp_context* ctx) {
    restored_sample_freed(rdram, ctx, ctx->r4);
    if (heap_trace_on() && heap_pointer(ctx->r4)) {
        heap_record('F', (uint32_t)ctx->r4 - 4, (uint32_t)MEM_W(-4, ctx->r4) & ~1u);
    }
}

extern "C" void aidyn_heap_zero(uint8_t* rdram, recomp_context* ctx, int memset_call) {
    if (heap_trace_on()) {
        heap_record(memset_call ? 'M' : 'Z', (uint32_t)ctx->r4, (uint32_t)(memset_call ? ctx->r6 : ctx->r5));
    }
}

static void heap_queued(uint8_t* rdram, recomp_context* ctx) {
    if (heap_trace_on() && heap_pointer(ctx->r5)) {
        const gpr item = MEM_W(0, ctx->r5);
        if (heap_pointer(item)) {
            heap_record('Q', (uint32_t)item - 4, (uint32_t)MEM_W(-4, item) & ~1u);
        }
    }
}

// ---- Borg holder counts ----
// A Borg item's holders are counted in a signed byte per item (*(0x800E4988) + index). The game loads at most a few
// dozen copies of any prop on a console; with draw_distance above 1 a forest has well over 127 trees sharing one
// texture. At 128 the byte goes negative, the release (func_80099274) ignores a count that isn't above 0, and later
// loads count up through 0, where the item reads as not loaded: a second copy is made, and when the holders of the
// first copy are released they free the second under the trees still using it ("Skipped a damaged texture", then a
// crash in the renderer; the first forest after changing the draw distance, 2026-10-27). So the byte stops at 127 and
// the holders past it are counted here.
namespace {
    std::unordered_map<uint32_t, uint32_t> borg_extra_holders;
}

// getBorgItem is about to add a holder to an item loaded `old` times: true when it's counted here instead.
extern "C" int aidyn_borg_holder_up(uint8_t* rdram, uint32_t index, uint32_t old) {
    if ((old & 0xFF) != 127) {
        return 0;
    }
    if (borg_extra_holders[index]++ == 0) {
        static int told = 0;
        if (told++ < 5) {
            std::fprintf(stdout, "Borg item %u has over 127 holders (counted past the game's byte)\n", index);
            std::fflush(stdout);
        }
    }
    return 1;
}

// func_80099274(index) releases one: true when it's one of the extra holders (the item stays loaded; v0 = 0, as for
// any release that doesn't free it).
extern "C" int aidyn_borg_holder_down(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t index = (uint32_t)ctx->r4;
    const auto it = borg_extra_holders.find(index);
    if (it == borg_extra_holders.end()) {
        return 0;
    }
    const gpr table = MEM_W(0, (gpr)(int32_t)0x800E4988);
    if ((int8_t)MEM_B(0, table + index) != 127) {
        borg_extra_holders.erase(it);  // the count was reset (an unshared load): the extras went with it
        return 0;
    }
    if (--it->second == 0) {
        borg_extra_holders.erase(it);
    }
    ctx->r2 = 0;
    return 1;
}

// ---- Free queue overflow ----
// The game frees models through a queue of 256 entries (QueueA, its count at +0x800), a few frames late so a display
// list still in flight can use them; one more is a crash (AllocFreeQueueItem calls Crash::ManualCrash: the black,
// frozen screen). With draw_distance above 1 far more prop models are loaded (all props considered, far cells), and an
// area change (into the hut by the first forest, 2026-10-21) frees every one at once. So past 240 entries an item
// waits here instead, taken out of its slot as the game would (the slot is set to NULL), and goes into the queue at the
// end of each frame while it has room (kept under 200). Each overflow is reported once on stdout.
namespace {
    struct SpilledFree { uint32_t queue, item; uint16_t type, pri; };
    std::vector<SpilledFree> free_spill;
    constexpr gpr kSpillSlot = (gpr)(int32_t)0x80F81400;  // the void* the game's function takes the item from
    bool spilling = false;
}

extern "C" int aidyn_free_queued(uint8_t* rdram, recomp_context* ctx) {
    heap_queued(rdram, ctx);
    const gpr q = ctx->r4, slot = ctx->r5;
    // (the slot may be outside the game's heap: the far cells' scene pointers live above its 15 MB, kFarTable)
    const uint32_t us = (uint32_t)slot;
    const bool slot_ok = us >= 0x80000400u && us < 0x81000000u && (us & 3) == 0;
    if (spilling || !heap_pointer(q) || !slot_ok || MEM_HU(0x800, q) < 240) {
        return 0;
    }
    free_spill.push_back({ (uint32_t)q, (uint32_t)MEM_W(0, slot), (uint16_t)ctx->r6, (uint16_t)ctx->r7 });
    MEM_W(0, slot) = 0;
    static size_t told = 0;
    if (free_spill.size() > told + 50 || told == 0) {
        told = free_spill.size();
        std::fprintf(stdout, "Free queue full: %zu item(s) waiting to be freed\n", free_spill.size());
        std::fflush(stdout);
    }
    return 1;
}

void free_spill_frame(uint8_t* rdram, recomp_context* ctx) {
    spilling = true;
    while (!free_spill.empty()) {
        const SpilledFree f = free_spill.back();
        if (MEM_HU(0x800, (gpr)(int32_t)f.queue) >= 200) {
            break;
        }
        MEM_W(0, kSpillSlot) = (int32_t)f.item;
        call_game(rdram, ctx, AllocFreeQueueItem, f.queue, (uint32_t)kSpillSlot, f.type, f.pri);
        free_spill.pop_back();
    }
    spilling = false;
}

// ---- Game crash report ----
// Crash::ManualCrash is the game's own "this must not happen" (heap exhausted or corrupt, free queue overflow, a bad
// asset index...). The release build keeps no cause and shows a black, frozen screen. Its entry is hooked: the caller
// (ra), the host call stack (the recompiled functions' names), the free queue's count and the heap's free bytes go to
// stdout and game-crash.txt in the data folder; then a problem report is written (src/main/report.cpp), a message
// says where, and the program ends rather than sit frozen.
#include "report.h"
extern "C" void get_MemFree(uint8_t* rdram, recomp_context* ctx);

extern "C" void aidyn_game_crash(uint8_t* rdram, recomp_context* ctx) {
    std::string out;
    char line[256];
    std::snprintf(line, sizeof line, "GAME CRASH (Crash::ManualCrash), called from %08x; free queue %u/256, %zu waiting; "
                  "heap free %u bytes\n", (uint32_t)ctx->r31, (uint32_t)MEM_HU(0x800, (gpr)kQueueA), free_spill.size(),
                  (uint32_t)MEM_W(0, (gpr)(int32_t)0x800E3D90 + 0x14));
    out += line;
    for (const std::string& frame : aidyn::platform::backtrace_lines(0)) {
        out += "    ";
        out += frame;
        out += "\n";
    }
    std::fputs(out.c_str(), stdout);
    std::fflush(stdout);
    if (FILE* f = std::fopen((aidyn::settings::folder() / "game-crash.txt").string().c_str(), "w")) {
        std::fputs(out.c_str(), f);
        std::fclose(f);
    }
    aidyn::report::game_crashed("The game stopped at its own crash check (game-crash.txt)");
}

// ---- Portrait frames (images) ----
// While the redrawn art shows, three HUD pictures the art pack replaces with spitzdano's (art/hud, tools/branding/hud_frames.py)
// are drawn opaque at N64BorgImageDraw's entry (aidyn_ui_image_seen): CompassRing (the time-of-day dial's, the compass's
// and the combat radar's ring; the game draws it at 80 or 164 of 255, for a faint white ring) and PortraitHighlight
// (the white frame of the field's party portraits, the dialogue's and the combat message box's; 128 in the field,
// where it stays at 128 like the portraits inside it). On
// an enemy's turn the message box's frame is drawn from a copy with its middle texel changed (a texture of its own,
// art/hud/PortraitHighlightEnemy: red and silver). And the combat columns' slot frames (image 0x1C6) are hidden: the
// ornate frames are drawn over the portraits ("Portrait frames (combat columns)"). Told by their size and pixels.
namespace {
    enum HudPic { kHudOther, kHudRing, kHudHighlight, kHudSlot, kHudLetter };
    constexpr gpr kEnemyFrame = (gpr)(int32_t)0x80F81500;        // the copy's Borg8 header (0x20 bytes)
    constexpr gpr kEnemyFramePixels = (gpr)(int32_t)0x80F81600;  // its 52x52 IA8 pixels (2704 bytes)

    uint64_t fnv_bytes(uint8_t* rdram, gpr p, uint32_t n) {
        uint64_t hash = 0xCBF29CE484222325ULL;
        for (uint32_t i = 0; i < n; i++) {
            hash = (hash ^ MEM_BU(i, p)) * 0x100000001B3ULL;
        }
        return hash;
    }

    HudPic hud_pic(uint8_t* rdram, gpr img) {
        if (!heap_pointer(img)) {
            return kHudOther;
        }
        const uint32_t fmt = MEM_HU(0x08, img), w = MEM_HU(0x0A, img), h = MEM_HU(0x0C, img);
        const gpr pixels = MEM_W(0x14, img);
        if (!heap_pointer(pixels)) {
            return kHudOther;
        }
        if (fmt == 5 && w == 60 && h == 60) {
            return fnv_bytes(rdram, pixels, 3600) == 0xA0FBA05E1D07A869ULL ? kHudRing : kHudOther;
        }
        if (fmt == 5 && w == 52 && h == 52) {
            return fnv_bytes(rdram, pixels, 2704) == 0xD6E3E1DCCD1E5C9AULL ? kHudHighlight : kHudOther;
        }
        if (fmt == 5 && w == 16 && h == 16) {
            const uint64_t f = fnv_bytes(rdram, pixels, 256);
            return (f == 0x4D42E5B5A2318E1AULL || f == 0x446893E88652D64AULL || f == 0x3E72B8418DD7E999ULL
                    || f == 0x25FB4DA75816DAD7ULL) ? kHudLetter : kHudOther;  // CompassWest, North, South, East
        }
        if (fmt == 4 && w == 28 && h == 26) {
            return fnv_bytes(rdram, pixels, 728) == 0xDEAF4656D90F8425ULL ? kHudSlot : kHudOther;
        }
        return kHudOther;
    }

    // Whose turn the combat message box shows (CombatTextboxWidget_Tick: gCombatP->current_Ent's portrait): an enemy's?
    bool speaker_enemy(uint8_t* rdram) {
        const gpr combat = MEM_W(0, kCombatP);
        const gpr ent = heap_pointer(combat) ? MEM_W(kCurrentEnt, combat) : 0;
        const gpr sheet = heap_pointer(ent) ? MEM_W(kCharSheet, ent) : 0;
        if (!heap_pointer(sheet)) {
            return false;
        }
        const uint32_t id = MEM_HU(0, sheet);
        const gpr portraits = MEM_W(0, kCombatPortraits);
        for (int i = 0; heap_pointer(portraits) && i < MEM_BU(0, kCombatPortraitCount); i++) {
            const gpr p = portraits + i * 0x18;
            if (MEM_HU(8, p) == id) {
                return MEM_W(0x0C, p) == 0;  // made for the enemies' column
            }
        }
        return MEM_W(kAiP, ent) != 0;
    }
}

void aidyn_hud_frames_image(uint8_t* rdram, recomp_context* ctx) {
    if (!redesigned_card()) {
        return;
    }
    const HudPic pic = hud_pic(rdram, ctx->r5);
    if (pic == kHudOther) {
        return;
    }
    const gpr sp = ctx->r29;
    const uint32_t alpha = MEM_BU(0x37, sp);
    if (pic == kHudSlot) {
        MEM_W(0x34, sp) = 0;
        return;
    }
    if (pic == kHudLetter) {
        // Compass::Draw's letters, drawn after the ring (in front of it), 25 units from its middle (271, 199): on the
        // gold ring's line here (22), and white rather than its blue (160, 160, 220).
        float x, y;
        uint32_t bits = (uint32_t)ctx->r6;
        std::memcpy(&x, &bits, 4);
        bits = (uint32_t)ctx->r7;
        std::memcpy(&y, &bits, 4);
        x = 271.0f + (x + 8.0f - 271.0f) * 0.88f - 8.0f;
        y = 199.0f + (y + 8.0f - 199.0f) * 0.88f - 8.0f;
        std::memcpy(&bits, &x, 4);
        ctx->r6 = (gpr)(int32_t)bits;
        std::memcpy(&bits, &y, 4);
        ctx->r7 = (gpr)(int32_t)bits;
        const uint32_t m = std::max({ MEM_BU(0x2B, sp), MEM_BU(0x2F, sp), MEM_BU(0x33, sp) });
        const int32_t v = (int32_t)std::min(255u, m * 255 / 220);
        MEM_W(0x28, sp) = v;
        MEM_W(0x2C, sp) = v;
        MEM_W(0x30, sp) = v;
        return;
    }
    // The field's party frames (Portraits::DrawParty: at x 84, 122, 160, 198) keep the game's own half strength, as
    // the portraits inside them are drawn (spitzdano: frames and portraits see-through alike); the others, opaque.
    bool party_frame = false;
    if (pic == kHudHighlight) {
        float fx;
        const uint32_t xb = (uint32_t)ctx->r6;
        std::memcpy(&fx, &xb, 4);
        for (float px : { 84.0f, 122.0f, 160.0f, 198.0f }) {
            party_frame = party_frame || std::abs(fx - px) < 0.5f;
        }
    }
    MEM_W(0x34, sp) = (int32_t)std::min(255u, pic == kHudRing ? alpha * 16 / 5 : party_frame ? alpha : alpha * 2);
    if (pic == kHudHighlight && heap_pointer(MEM_W(0, kCombatP))) {
        float x, y;
        uint32_t bits = (uint32_t)ctx->r6;
        std::memcpy(&x, &bits, 4);
        bits = (uint32_t)ctx->r7;
        std::memcpy(&y, &bits, 4);
        // the message box's, at x 20 plus its slide (textbox_shift: "Combat's bottom")
        if (std::abs(x - 20.0f - textbox_shift) < 1.5f && std::abs(y - 174.0f) < 1.5f && speaker_enemy(rdram)) {
            const gpr img = ctx->r5, pixels = MEM_W(0x14, img);
            for (int k = 0; k < 0x20; k += 4) {
                MEM_W(k, kEnemyFrame) = MEM_W(k, img);
            }
            for (int i = 0; i < 52 * 52; i++) {
                MEM_B(i, kEnemyFramePixels) = MEM_B(i, pixels);
            }
            MEM_B(26 * 52 + 26, kEnemyFramePixels) ^= 1;  // tools/hdui/romimages.py COPIES
            MEM_W(0x14, kEnemyFrame) = (int32_t)kEnemyFramePixels;
            ctx->r5 = kEnemyFrame;
        }
    }
}

// ---- Camera and walls ----
// The walking camera (Camera::Mode0) never kept itself out of walls: it only used the map's collision to decide
// when to swing back behind the player, and the right-stick camera (above) leaves it where it was turned, so it went
// through walls and showed the outside of the level. Before Mode0's last Orient the line from the player's head (the
// camera's aim, +0xC) to the camera (pos, +0x0) is checked with the game's own CheckCollision against the map
// (borg_9, +0x88), as the game's other camera mode does for its own move (Camera::Mode1): a wall on it puts the
// camera on the player's side of the wall, a little off it. Not while the camera is held (cutscenes: holdCamera).
extern "C" void CheckCollision(uint8_t* rdram, recomp_context* ctx);  // (borg9, from, to, radius, outPos, outNormal, s16)

namespace {
    constexpr gpr kCamHit = (gpr)(int32_t)0x80F81480, kCamNormal = (gpr)(int32_t)0x80F8148C;  // vec3f each
}

extern "C" void aidyn_camera_walls(uint8_t* rdram, recomp_context* ctx) {
    const gpr cam = ctx->r19;
    if (!heap_pointer(cam) || MEM_HU(0x6A, cam) != 0) {
        return;
    }
    const gpr borg = MEM_W(0x88, cam);
    if (!heap_pointer(borg)) {
        return;
    }
    const uint32_t hit = call_game_stack(rdram, ctx, CheckCollision, (uint32_t)borg, (uint32_t)(cam + 0xC), (uint32_t)cam,
                                         f32_bits(0.25f), { (uint32_t)kCamHit, (uint32_t)kCamNormal, 1 }) & 0xFF;
    if (hit == 0) {
        return;
    }
    // A wall right behind the head (backed against it) would put the camera on the aim itself, which the game takes
    // for a crash (handleZoneEngineFrame: "Focus, and Camera at same Spot!", under 0.05 apart; spitzdano's game froze so,
    // 2026-10-21): then the camera stays where the game put it.
    float to[3], d2 = 0.0f;
    for (int k = 0; k < 3; k++) {
        to[k] = read_f32(rdram, kCamHit + 4 * k) + 0.3f * read_f32(rdram, kCamNormal + 4 * k);
        const float d = to[k] - read_f32(rdram, cam + 0xC + 4 * k);
        d2 += d * d;
    }
    if (!(d2 >= 0.5f * 0.5f)) {
        return;
    }
    for (int k = 0; k < 3; k++) {
        write_f32(rdram, cam + 4 * k, to[k]);
    }
}

// And whatever else might bring them together: handleZoneEngineFrame before that check (0x8000EA44; the camera's pos
// and aim at s1 + 0x134 and + 0x140) lifts a camera within 0.06 of its aim half a unit above it, rather than
// the game freezing.
extern "C" void aidyn_camera_apart(uint8_t* rdram, gpr pos) {
    const gpr aim = pos + 0xC;
    float d2 = 0.0f;
    for (int k = 0; k < 3; k++) {
        const float d = read_f32(rdram, pos + 4 * k) - read_f32(rdram, aim + 4 * k);
        d2 += d * d;
    }
    if (d2 < 0.06f * 0.06f) {
        fprintf(stderr, "Camera: on its aim, lifted (the game would crash)\n");
        write_f32(rdram, pos + 4, read_f32(rdram, aim + 4) + 0.5f);
    }
}

// ---- Quick and auto saves ----
// Saves of their own beside the Controller Pak (spitzdano, 2026-10-21), which keeps the game's manual saves: files next to
// the pak, named after it (aidyn-patch.mpk: aidyn-patch-quicksave.sav, -autosave-1.sav, -autosave-2.sav), each the
// 7 KB SaveDatStruct the game writes to the pak, byte for byte.
//  - LB in the field quicksaves (src/main/input.cpp). Autosaves are made on arriving in another area (through a door
//    or any other map load; not walking from cell to cell outdoors) and after every 10 minutes of walking about, into
//    the older of the two files. Only while really walking about: gameStateA 1 (Trek), gameStateB 3, no screen fade,
//    no state change waiting (some_toggle), the walk set up (gTrekUninitted clear), a player. A door is only a screen
//    fade out and in with the map changed between (gameStateB stays 3): a map other than before after a fade (or
//    gameStateB 15, the game's teleport, or the walk set up again) is an arrival; mapLoadBool is no use (it stays
//    set), and walking from cell to cell outdoors changes the map's cell with no fade. Made as the pause menu's Save makes one:
//    QuestData::TakeSnapshot (the picture; save_pictures.cpp has RT64 copy it in full resolution, which it does
//    before the next frame, so the save is made a few frames later), then QuestData::InitSaveFile into a buffer above
//    the game's 15 MB (its checksum's table made for it: the pak screens keep one only while open), then the picture
//    freed again. Trek_GameState's entry (aidyn_trek_tick) runs all this.
//  - The pause menu's Menu page gets Quick Load after Load Game when there is a quicksave or an autosave: the newest
//    one, loaded as the Load screen loads (QuestData::LoadFromMemPak, then the pause menu's after-load callback,
//    func_80048E18: the menu closes and the game reloads).
//  - In the field a tap of RB (#85; src/main/input.cpp: held with the stick it stays the game's own camera) does the same
//    while really walking about with nothing of the game's up (IsPaused: no pop-up, menu or message). It asks first, as
//    Quit to Title does: the first tap says unsaved progress will be lost, a second within 3 seconds loads. The save is
//    read and checked then (read_newest), the walk fades out into gameStateB 4 (func_8001FF04, as Quit to Title's fade
//    into 0; 4 is what the pause menu's Load leaves: the walk cleared away, gTrekUninitted set), and the first frame
//    after loads it (QuestData::LoadFromMemPak, then Sky::ResetColors as the pause menu's callback does) before the walk
//    is set up again from it: the moment a load chosen in a fight is made in ("Quit to Title", below).
//  - The title screen's menu gets Continue first when there is any: the newest quicksave, autosave or manual save
//    (every pak save is also written as -lastsave.sav), then the title's after-load callback (func_80043958: fade
//    out, start). A damaged file (its checksum, QuestData::VerifyChecksum) is passed over for the next newest.
// A short notice at the top of the screen says what happened. AIDYN_SAVE_LOG=1 prints each step.
extern "C" void QuestData__TakeSnapshot(uint8_t* rdram, recomp_context* ctx);
extern "C" void Crash__ManualCrash(uint8_t* rdram, recomp_context* ctx);
extern "C" void func_8001A448(uint8_t* rdram, recomp_context* ctx);  // QuestData::FreeSnapshot
extern "C" void func_8001A08C(uint8_t* rdram, recomp_context* ctx);  // QuestData::InitSaveFile(SaveDatStruct*)
void aidyn_save_pictures_off_pak(bool on);  // src/game/save_pictures.cpp: a save that isn't for the Controller Pak
extern "C" void func_80019ED4(uint8_t* rdram, recomp_context* ctx);  // QuestData::VerifyChecksum(SaveDatStruct*)
extern "C" void func_8001A20C(uint8_t* rdram, recomp_context* ctx);  // QuestData::LoadFromMemPak(SaveDatStruct*)
extern "C" void func_80048E18(uint8_t* rdram, recomp_context* ctx);  // the pause menu's Load callback
extern "C" void func_80043958(uint8_t* rdram, recomp_context* ctx);  // the title's Load callback
extern "C" void func_8001FF04(uint8_t* rdram, recomp_context* ctx);  // the walk: fade out, then gameStateB a0
extern "C" void IsPaused(uint8_t* rdram, recomp_context* ctx);       // the walk: a pop-up, menu or message of the game's up
extern "C" void Sky__ResetColors(uint8_t* rdram, recomp_context* ctx);
extern "C" void WidgetText__WidgetText(uint8_t* rdram, recomp_context* ctx);
extern "C" void func_800CBC94(uint8_t* rdram, recomp_context* ctx);  // CRC table: made (if not there)
extern "C" void func_800CBD28(uint8_t* rdram, recomp_context* ctx);  // CRC table: freed

void bestiary_note_save(uint64_t hash);    // "Bestiary", below: the creatures met go with each save too
void bestiary_loaded_save(uint64_t hash);
void bestiary_tick(uint8_t* rdram, recomp_context* ctx);
void fair_note_save(uint64_t hash);  // "Fair play", below: the playthrough's rules go with each save the port writes
void fair_loaded_save(uint64_t hash);  // ... and come back with it

namespace {
    constexpr gpr kSaveBuffer = (gpr)(int32_t)0x80F84000;  // a SaveDatStruct (free up to 0x80F8FFFF)
    constexpr uint32_t kSaveSize = 0x1C00;
    constexpr gpr kPlayer = (gpr)(int32_t)0x800D8130;         // gGlobals.playerCharStruct.playerDat
    constexpr gpr kGameStateB = (gpr)(int32_t)0x800D8164;     // gGlobals.playerCharStruct.gameStateB
    constexpr gpr kTrekState = (gpr)(int32_t)0x800D80C8;      // gGlobals.gameStateA
    constexpr gpr kScreenFade = (gpr)(int32_t)0x800DA0D4;     // gGlobals.screenFadeMode
    constexpr gpr kSomeToggle = (gpr)(int32_t)0x800DB064;     // some_toggle: a state change after the fade, or -1
    constexpr gpr kTrekUninit = (gpr)(int32_t)0x800DB066;     // gTrekUninitted
    constexpr gpr kSnapshot = (gpr)(int32_t)0x800DA4F0;       // gQuestdataSnapshot
    constexpr gpr kCrcTable = (gpr)(int32_t)0x800E6560;       // the checksum's table: only while a pak screen is open
    constexpr gpr kMapShort1 = (gpr)(int32_t)0x800D83FC;      // gGlobals.gameVars.mapShort1, mapShort2 (the cell)
    constexpr gpr kMapDatA = (gpr)(int32_t)0x800D8414;        // gGlobals.gameVars.mapDatA (the map)
    constexpr uint16_t kQuickLoadId = 0x7A13;
    constexpr gpr kQuickLoadText = kRcText + 0x40, kContinueText = kRcText + 0x60;
    // Seconds of walking about between autosaves: 10 minutes (AIDYN_AUTOSAVE_EVERY=<seconds> for tests).
    const double kAutosaveEvery = [] {
        const char* v = std::getenv("AIDYN_AUTOSAVE_EVERY");
        return v != nullptr && std::atof(v) > 0.0 ? std::atof(v) : 600.0;
    }();
    constexpr double kArrived = 1.5;          // seconds walking about in a new area before its autosave

    enum SaveFile { kQuickFile, kAutoFile1, kAutoFile2, kLastFile };
    std::filesystem::path save_dir;
    std::string save_stem;

    struct SaveState {
        int pending = 0;            // 1 a quicksave, 2 an autosave, being made
        int wait = 0;               // frames until it is made
        bool own_snapshot = false;  // the picture is ours to free
        double explored = 0.0;      // seconds of walking about since the last save or load
        double safe_for = 0.0;      // seconds of walking about in a row
        std::chrono::steady_clock::time_point last{};
        int area[3] = { 0, 0, 0 };
        bool area_known = false;
        bool map_loaded = false;    // a map load since the last walking about
        bool save_loaded = false;   // a save loaded: its area is no new arrival
        bool continuing = false;    // Continue chosen on the title screen
        std::chrono::steady_clock::time_point load_armed_until{};  // RB tapped once: a second tap before this loads (#85)
    } saves;

    std::string notice_text;
    std::chrono::steady_clock::time_point notice_until{};

    // The game's checksum needs its table, which the Load and Save screens make and free: made for f if it isn't
    // there, then freed again.
    template <typename F>
    auto with_crc_table(uint8_t* rdram, recomp_context* ctx, F f) {
        const bool made = MEM_W(0, kCrcTable) == 0;
        if (made) {
            call_game(rdram, ctx, func_800CBC94);
        }
        auto result = f();
        if (made) {
            call_game(rdram, ctx, func_800CBD28);
        }
        return result;
    }

    bool save_log() {
        static const bool on = std::getenv("AIDYN_SAVE_LOG") != nullptr;
        return on;
    }

    std::filesystem::path save_path(SaveFile f) {
        static const char* const kSuffix[] = { "-quicksave.sav", "-autosave-1.sav", "-autosave-2.sav", "-lastsave.sav" };
        return save_dir / (save_stem + kSuffix[f]);
    }

    bool save_exists(SaveFile f) {
        std::error_code ec;
        return !save_dir.empty() && std::filesystem::file_size(save_path(f), ec) == kSaveSize && !ec;
    }

    void notice(const char* text, int ms = 2500) {
        notice_text = text;
        notice_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    }

    bool walking_about(uint8_t* rdram) {
        return MEM_BU(0, kTrekState) == 1 && MEM_BU(0, kGameStateB) == 3 && MEM_HU(0, kScreenFade) == 0 &&
               MEM_H(0, kSomeToggle) == -1 && MEM_BU(0, kTrekUninit) == 0 &&
               heap_pointer(MEM_W(0, kPlayer));
    }

    // Which version wrote each save (#31). Saves aren't interchangeable: Aidyn Plus has other spell and item databases,
    // and its loader reads a Patch save's bit-packed party wrong from the first difference on, then equips nonsense and
    // crashes. A save says nothing of its version, so the port keeps a record beside the saves (save-versions.txt:
    // FNV-1a of the 7 KB save, the version that wrote it): every save it writes (quick, auto, and each pak save's
    // -lastsave copy) is added, and on the first start the existing quick and auto saves by their file names (in the
    // order original, Aidyn Patch, Aidyn Plus, Action Edition, so a copy made under another version's name keeps its first). A save
    // recorded as another version's is refused (Continue and Quick Load pass over it, the Load screen says so); one
    // not in the record (older pak saves) loads as before.
    const char* version_name(aidyn::settings::RomPatch v) {
        return v == aidyn::settings::RomPatch::AidynPatch ? "aidyn-patch"
             : v == aidyn::settings::RomPatch::AidynPlus ? "aidyn-plus"
             : v == aidyn::settings::RomPatch::ActionEdition ? "action-edition" : "original";
    }
    const char* version_title(const std::string& v) {
        return v == "aidyn-patch" ? "Aidyn Patch" : v == "aidyn-plus" ? "Aidyn Plus"
               : v == "action-edition" ? "Action Edition" : "the original game";
    }
    std::map<uint64_t, std::string> save_versions;
    bool save_versions_loaded = false;
    std::string passed_over;  // read_newest: the version of a save it passed over, for the notice

    // A save's identity for the records kept beside the saves (versions, Fair play, the bestiary): the hash of everything but its last four
    // bytes, the checksum. The game verifies a save it reads from the pak by taking 8 off that checksum in place (CRC::VerifyChecksum), so the
    // same save hashed as written and as read differed there, and a pak save never found its records (the bestiary came back empty).
    // Records made before that were by the hash of all of it: `save_hash_old` gives those (as written, and as read back after the 8 came off).
    uint64_t save_hash(const uint8_t* bytes) {
        uint64_t h = 0xCBF29CE484222325ULL;
        for (uint32_t i = 0; i < kSaveSize - 4; i++) h = (h ^ bytes[i]) * 0x100000001B3ULL;
        return h;
    }
    void save_hash_old(const uint8_t* bytes, uint64_t out[2]) {
        uint64_t h = 0xCBF29CE484222325ULL;
        for (uint32_t i = 0; i < kSaveSize - 4; i++) h = (h ^ bytes[i]) * 0x100000001B3ULL;
        uint64_t full = h;
        for (uint32_t i = kSaveSize - 4; i < kSaveSize; i++) full = (full ^ bytes[i]) * 0x100000001B3ULL;
        uint8_t tail[4] = { bytes[kSaveSize - 4], bytes[kSaveSize - 3], bytes[kSaveSize - 2], bytes[kSaveSize - 1] };
        uint32_t word = (uint32_t)tail[0] << 24 | (uint32_t)tail[1] << 16 | (uint32_t)tail[2] << 8 | tail[3];
        word += 8;  // the checksum as it was before the game's verify took the 8 off
        uint64_t plus = h;
        for (int k = 0; k < 4; k++) plus = (plus ^ ((word >> (24 - 8 * k)) & 0xFF)) * 0x100000001B3ULL;
        out[0] = full;
        out[1] = plus;
    }
    uint64_t read_hash_old[2] = { 0, 0 };  // the save about to load, by the old kind of hash (see foreign_save)
    template <class M>
    typename M::const_iterator find_record(const M& records, uint64_t hash) {
        auto it = records.find(hash);
        for (int k = 0; it == records.end() && k < 2; k++) {
            if (read_hash_old[k] != 0) it = records.find(read_hash_old[k]);
        }
        return it;
    }
    uint64_t save_hash(uint8_t* rdram, gpr buffer) {
        std::vector<uint8_t> b(kSaveSize);
        for (uint32_t i = 0; i < kSaveSize; i++) b[i] = MEM_BU(i, buffer);
        return save_hash(b.data());
    }
    std::filesystem::path save_versions_path() { return save_dir / "save-versions.txt"; }

    // The records beside the saves (versions, Fair play, the bestiary) are text files the port adds a line to with each
    // save. A line can come out damaged: cut short, or zeros where its text should be, when the PC loses power or the
    // game is stopped while one is written; and the next line added then ran on from it. Read as a stream of words,
    // one such line put a word that wasn't a number where a hash belongs, std::stoull threw, and every load (Continue,
    // Quick Load, the Load screen) and every save after closed the game (#86). Now each line is read on its own, a
    // damaged one is passed over (its save loads as one without a record), and a new line always starts on its own.
    bool parse_hex(const std::string& s, uint64_t& out, size_t max_digits = 16) {
        if (s.empty() || s.size() > max_digits) return false;
        uint64_t v = 0;
        for (const char c : s) {
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0) return false;
            v = v << 4 | (uint64_t)d;
        }
        out = v;
        return true;
    }
    // Each line of a record file (zero bytes and the carriage return left out), its words to `use`, which says whether
    // the line was sound; the damaged ones are counted in the log.
    template <class F>
    void read_records(const std::filesystem::path& path, F use) {
        std::ifstream in(path, std::ios::binary);
        int damaged = 0;
        for (std::string line; std::getline(in, line);) {
            line.erase(std::remove_if(line.begin(), line.end(), [](char c) { return c == '\0' || c == '\r'; }), line.end());
            if (line.find_first_not_of(" \t") == std::string::npos) continue;
            std::istringstream words(line);
            if (!use(words)) damaged++;
        }
        if (damaged > 0) {
            fprintf(stdout, "Saves: %s has %d damaged line%s, passed over\n", path.filename().string().c_str(), damaged, damaged == 1 ? "" : "s");
            fflush(stdout);
        }
    }
    // A line added to a record file: on a line of its own even when the file's last line was cut short.
    void append_record(const std::filesystem::path& path, const std::string& line) {
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        bool own_line = true;
        if (!ec && size > 0) {
            std::ifstream in(path, std::ios::binary);
            char last = '\n';
            in.seekg(-1, std::ios::end);
            own_line = !in.get(last) || last == '\n';
        }
        std::ofstream(path, std::ios::app) << (own_line ? "" : "\n") << line << "\n";
    }
    bool known_version(const std::string& v) {
        return v == "original" || v == "aidyn-patch" || v == "aidyn-plus" || v == "action-edition";
    }

    void note_version(uint64_t h, const std::string& v, bool keep_first) {
        if (keep_first && save_versions.count(h)) return;
        save_versions[h] = v;
        char line[64];
        snprintf(line, sizeof(line), "%016llx %s", (unsigned long long)h, v.c_str());
        append_record(save_versions_path(), line);
    }

    void load_save_versions() {
        if (save_versions_loaded || save_dir.empty()) return;
        save_versions_loaded = true;
        read_records(save_versions_path(), [](std::istringstream& words) {
            std::string hex, v;
            uint64_t h = 0;
            if (!(words >> hex >> v) || !parse_hex(hex, h) || !known_version(v)) return false;
            save_versions[h] = v;  // later lines win
            return true;
        });
        if (std::filesystem::exists(save_versions_path())) return;
        for (const char* stem : { "aidyn", "aidyn-patch", "aidyn-plus", "action-edition" }) {  // the first start: what's there now
            const std::string v = std::string(stem) == "aidyn" ? "original" : stem;
            for (const char* suffix : { "-quicksave.sav", "-autosave-1.sav", "-autosave-2.sav", "-lastsave.sav" }) {
                std::ifstream f(save_dir / (std::string(stem) + suffix), std::ios::binary);
                std::vector<char> b(kSaveSize);
                if (f.read(b.data(), (std::streamsize)b.size())) {
                    note_version(save_hash(reinterpret_cast<uint8_t*>(b.data())), v, true);
                }
            }
        }
        if (!std::filesystem::exists(save_versions_path())) std::ofstream(save_versions_path()).flush();
    }

    // "" if the save may load here, else the version it belongs to.
    uint64_t read_hash = 0;  // the save about to load, hashed as read (the game changes its buffer before loading it)
    std::string foreign_save(uint8_t* rdram, gpr buffer) {
        load_save_versions();
        read_hash = save_hash(rdram, buffer);
        {
            std::vector<uint8_t> b(kSaveSize);
            for (uint32_t i = 0; i < kSaveSize; i++) b[i] = MEM_BU(i, buffer);
            save_hash_old(b.data(), read_hash_old);
        }
        const auto it = find_record(save_versions, read_hash);
        const std::string here = version_name(aidyn::settings::game().rom_patch);
        return it == save_versions.end() || it->second == here ? std::string() : it->second;
    }

    bool write_save(uint8_t* rdram, gpr buffer, SaveFile f) {
        std::vector<char> bytes(kSaveSize);
        for (uint32_t i = 0; i < kSaveSize; i++) {
            bytes[i] = (char)MEM_BU(i, buffer);
        }
        const std::filesystem::path path = save_path(f), tmp = path.string() + ".tmp";
        std::error_code ec;
        std::filesystem::create_directories(save_dir, ec);
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out.write(bytes.data(), (std::streamsize)bytes.size());
            if (!out) {
                fprintf(stderr, "Saves: could not write %s\n", tmp.string().c_str());
                return false;
            }
        }
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            fprintf(stderr, "Saves: could not replace %s: %s\n", path.string().c_str(), ec.message().c_str());
            return false;
        }
        if (save_log()) {
            fprintf(stdout, "Saves: wrote %s\n", path.string().c_str());
            fflush(stdout);
        }
        load_save_versions();
        note_version(save_hash(reinterpret_cast<const uint8_t*>(bytes.data())), version_name(aidyn::settings::game().rom_patch), false);
        fair_note_save(save_hash(reinterpret_cast<const uint8_t*>(bytes.data())));
        bestiary_note_save(save_hash(reinterpret_cast<const uint8_t*>(bytes.data())));
        return true;
    }

    // The newest of these files whose save is whole, read into kSaveBuffer: false if none.
    bool read_newest(uint8_t* rdram, recomp_context* ctx, std::initializer_list<SaveFile> files) {
        passed_over.clear();
        std::vector<std::pair<std::filesystem::file_time_type, SaveFile>> found;
        for (SaveFile f : files) {
            std::error_code ec;
            if (save_exists(f)) {
                found.emplace_back(std::filesystem::last_write_time(save_path(f), ec), f);
            }
        }
        std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& [time, f] : found) {
            std::ifstream in(save_path(f), std::ios::binary);
            std::vector<char> bytes(kSaveSize);
            if (!in.read(bytes.data(), (std::streamsize)bytes.size())) {
                continue;
            }
            for (uint32_t i = 0; i < kSaveSize; i++) {
                MEM_B(i, kSaveBuffer) = (int8_t)bytes[i];
            }
            if (const std::string other = foreign_save(rdram, kSaveBuffer); !other.empty()) {
                fprintf(stderr, "Saves: %s is from %s, passed over\n", save_path(f).string().c_str(), version_title(other));
                passed_over = other;
                continue;
            }
            if (with_crc_table(rdram, ctx, [&] { return call_game(rdram, ctx, func_80019ED4, (uint32_t)kSaveBuffer) & 0xFF; }) != 0) {
                if (save_log()) {
                    fprintf(stdout, "Saves: loading %s\n", save_path(f).string().c_str());
                }
                return true;
            }
            fprintf(stderr, "Saves: %s is damaged (its checksum), passed over\n", save_path(f).string().c_str());
        }
        return false;
    }

    void drop_snapshot(uint8_t* rdram, recomp_context* ctx) {
        if (saves.own_snapshot) {
            call_game(rdram, ctx, func_8001A448);
            saves.own_snapshot = false;
        }
    }

    void start_save(uint8_t* rdram, recomp_context* ctx, int kind) {
        if (saves.pending != 0) {
            saves.pending = std::min(saves.pending, kind);  // a quicksave asked while an autosave is on its way
            return;
        }
        saves.pending = kind;
        saves.wait = 3;
        saves.own_snapshot = MEM_W(0, kSnapshot) == 0;
        if (saves.own_snapshot) {
            call_game(rdram, ctx, QuestData__TakeSnapshot);
        }
    }

    void finish_save(uint8_t* rdram, recomp_context* ctx) {
        const bool quick = saves.pending == 1;
        saves.pending = 0;
        aidyn_save_pictures_off_pak(true);  // not shown on the Load and Save screens: no full-size picture kept
        with_crc_table(rdram, ctx, [&] { return call_game(rdram, ctx, func_8001A08C, (uint32_t)kSaveBuffer); });
        aidyn_save_pictures_off_pak(false);
        drop_snapshot(rdram, ctx);
        SaveFile f = kQuickFile;
        if (!quick) {  // the older autosave (a missing one first)
            std::error_code e1, e2;
            const bool has1 = save_exists(kAutoFile1), has2 = save_exists(kAutoFile2);
            f = !has1 ? kAutoFile1 : !has2 ? kAutoFile2
                : std::filesystem::last_write_time(save_path(kAutoFile1), e1) <= std::filesystem::last_write_time(save_path(kAutoFile2), e2)
                    ? kAutoFile1 : kAutoFile2;
        }
        if (!write_save(rdram, kSaveBuffer, f)) {
            notice("Could not save");
            return;
        }
        saves.explored = 0.0;
        notice(quick ? "Quicksaved" : "Autosaved");
        if (quick) {
            rc_sound(rdram, ctx, 0x740, 60);
        }
    }
}

namespace {
    bool fight_load_pending = false;  // a save chosen in a fight's pause, in kSaveBuffer: loaded once the fight is gone
    bool quit_pending = false;        // Quit to Title chosen in the field's pause: the walk fades out to the title
    bool field_load_pending = false;  // RB's quick load (#85): the save in kSaveBuffer, loaded once the walk is cleared away
}

void aidyn_quick_saves_set_pak(const std::filesystem::path& pak) {
    save_dir = pak.parent_path();
    save_stem = pak.stem().string();
}

// Trek_GameState's entry: the game walking about (or about to stop: a door, a fight, a menu), once a frame.
extern "C" void aidyn_trek_tick(uint8_t* rdram, recomp_context* ctx) {
    const auto now = std::chrono::steady_clock::now();
    const double dt = std::clamp(std::chrono::duration<double>(now - saves.last).count(), 0.0, 0.25);
    saves.last = now;
    saves.continuing = false;
    if (fight_load_pending) {  // the fight is cleared away: its save now, as the field's Load makes it (Quit to Title)
        fight_load_pending = false;
        call_game(rdram, ctx, func_8001A20C, (uint32_t)kSaveBuffer);
    }
    if (field_load_pending) {  // RB's quick load (#85): the walk faded out and was cleared away (gameStateB 4): its save now
        if (MEM_BU(0, kTrekUninit) != 0 && MEM_BU(0, kGameStateB) == 4) {
            field_load_pending = false;
            call_game(rdram, ctx, func_8001A20C, (uint32_t)kSaveBuffer);
            call_game(rdram, ctx, Sky__ResetColors);
        }
        else if (MEM_BU(0, kGameStateB) != 3 && MEM_BU(0, kGameStateB) != 4) {  // something else took the walk over: no load
            field_load_pending = false;
        }
    }
    const bool asked = aidyn::input::quicksave_asked();
    const bool load_asked = aidyn::input::quickload_asked();
    if (save_log()) {  // each change of the walk's states, for finding what a door or a fight looks like
        static uint32_t last = 0xFFFFFFFF;
        const uint32_t now_states = (uint32_t)MEM_BU(0, kGameStateB) | (uint32_t)MEM_BU(0, kTrekUninit) << 8 |
                                    (uint32_t)(MEM_HU(0, kScreenFade) & 0xFF) << 16 | (uint32_t)(MEM_BU(0, kSomeToggle) << 24);
        if (now_states != last) {
            fprintf(stdout, "Saves: walk state B %u, set up %u, fade %u, toggle %d; map %u cell %d,%d\n",
                    MEM_BU(0, kGameStateB), MEM_BU(0, kTrekUninit), MEM_HU(0, kScreenFade), MEM_H(0, kSomeToggle),
                    MEM_HU(0, kMapDatA), MEM_H(0, kMapShort1), MEM_H(0, kMapShort1 + 2));
            fflush(stdout);
            last = now_states;
        }
    }
    if (!walking_about(rdram)) {
        if (MEM_HU(0, kScreenFade) != 0 || MEM_BU(0, kGameStateB) == 15 || MEM_BU(0, kTrekUninit) != 0) {
            saves.map_loaded = true;
        }
        saves.safe_for = 0.0;
        if (saves.pending != 0) {
            if (saves.pending == 1) {
                notice("Can't save now");
            }
            saves.pending = 0;
            drop_snapshot(rdram, ctx);
        }
        if (asked) {
            notice("Can't save now");
            if (save_log()) {
                fprintf(stdout, "Saves: not walking about: state %u/%u fade %u toggle %d trek init %u player %08x\n",
                        MEM_BU(0, kTrekState), MEM_BU(0, kGameStateB), MEM_HU(0, kScreenFade), MEM_H(0, kSomeToggle),
                        MEM_BU(0, kTrekUninit), (uint32_t)MEM_W(0, kPlayer));
                fflush(stdout);
            }
        }
        if (load_asked && !field_load_pending) {
            notice("Can't load now");
        }
        return;
    }
    if (quit_pending) {  // Quit to Title: the walk fades out and ends (gameStateB 0), the game's way to the title
        quit_pending = false;
        saves.pending = 0;
        drop_snapshot(rdram, ctx);
        call_game(rdram, ctx, func_8001FF04, 0);
        return;
    }
    // RB tapped (#85): the pause menu's Quick Load from the field, asked first (above).
    if (load_asked) {
        if ((call_game(rdram, ctx, IsPaused) & 0xFF) != 0) {
            notice("Can't load now");
        }
        else if (!save_exists(kQuickFile) && !save_exists(kAutoFile1) && !save_exists(kAutoFile2)) {
            notice("No save to load");
            rc_sound(rdram, ctx, 0x741, 60);
        }
        else if (now >= saves.load_armed_until) {
            saves.load_armed_until = now + std::chrono::seconds(3);
            notice("Quick Load? Press again: unsaved progress will be lost", 3000);
            rc_sound(rdram, ctx, 0x741, 60);
        }
        else {
            saves.load_armed_until = {};
            if (!read_newest(rdram, ctx, { kQuickFile, kAutoFile1, kAutoFile2 })) {
                notice(passed_over.empty() ? "No save to load"
                                           : (std::string("That save is from ") + version_title(passed_over) + ": switch on the title screen").c_str());
                rc_sound(rdram, ctx, 0x741, 60);
            }
            else {
                saves.pending = 0;
                drop_snapshot(rdram, ctx);
                rc_sound(rdram, ctx, 0x740, 60);
                call_game(rdram, ctx, func_8001FF04, 4);
                field_load_pending = true;
                return;
            }
        }
    }
    saves.safe_for += dt;
    saves.explored += dt;
    // AIDYN_CRASH_TEST=1: after 10 seconds of walking about, the game's own crash check, to try the problem report's
    // way end to end (Steam launch options: AIDYN_CRASH_TEST=1 %command%); AIDYN_CRASH_TEST=native: a real crash
    // there instead (a write to address 0: the launcher's report on Linux, the crash handler's on Windows).
    static const char* crash_test_kind = std::getenv("AIDYN_CRASH_TEST");
    static const bool crash_test = crash_test_kind != nullptr;
    static double crash_test_time = 0.0;
    if (crash_test && std::strcmp(crash_test_kind, "native") == 0 && crash_test_time + dt >= 10.0) {
        *(volatile int*)nullptr = 1;
    }
    if (crash_test && (crash_test_time += dt) >= 10.0) {
        call_game(rdram, ctx, Crash__ManualCrash);
    }
    const int area[3] = { MEM_HU(0, kMapDatA), MEM_H(0, kMapShort1), MEM_H(0, kMapShort1 + 2) };
    const bool same = std::equal(area, area + 3, saves.area);
    if (!saves.area_known || saves.save_loaded) {
        std::copy(area, area + 3, saves.area);
        saves.area_known = true;
        saves.save_loaded = saves.map_loaded = false;
    }
    else if (!saves.map_loaded) {
        std::copy(area, area + 3, saves.area);  // outdoors, from cell to cell
    }
    else if (saves.safe_for >= kArrived) {
        saves.map_loaded = false;
        if (!same) {
            if (save_log()) {
                fprintf(stdout, "Saves: arrived in map %d cell %d,%d (from %d %d,%d)\n", area[0], area[1], area[2],
                        saves.area[0], saves.area[1], saves.area[2]);
                fflush(stdout);
            }
            std::copy(area, area + 3, saves.area);
            start_save(rdram, ctx, 2);
        }
    }
    if (saves.explored >= kAutosaveEvery) {
        start_save(rdram, ctx, 2);
    }
    if (asked) {
        start_save(rdram, ctx, 1);
    }
    if (saves.pending != 0 && --saves.wait <= 0) {
        finish_save(rdram, ctx);
    }
}

// QuestData::LoadFromMemPak's entry: a save is being loaded (the Load screens', Quick Load, Continue).
void ach_loaded_save();  // "Achievements", below
gpr ach_toast(uint8_t* rdram, recomp_context* ctx, gpr g);  // "Achievements page and toast", below

extern "C" int aidyn_save_loading(uint8_t* rdram, recomp_context* ctx) {
    if (MEM_BU(0, kTrekState) == 3 && (ctx->r4 == kSaveBuffer || heap_pointer(ctx->r4))) {  // a fight's pause ("Quit to Title")
        if (ctx->r4 != kSaveBuffer) {
            for (uint32_t i = 0; i < kSaveSize; i += 4) {
                MEM_W(i, kSaveBuffer) = MEM_W(i, ctx->r4);
            }
        }
        fight_load_pending = true;
        if (save_log()) {
            fprintf(stdout, "Saves: a load chosen in a fight, made once the fight is cleared away\n");
            fflush(stdout);
        }
        return 1;
    }
    quit_pending = false;
    ach_loaded_save();
    fair_loaded_save(read_hash);  // the hash of the bytes read (a file's, the pak's): its record in save-rules.txt
    bestiary_loaded_save(read_hash);  // ... and the book of creatures in save-bestiary.txt
    read_hash = 0;
    read_hash_old[0] = read_hash_old[1] = 0;
    saves.save_loaded = true;
    saves.explored = 0.0;
    saves.pending = 0;
    drop_snapshot(rdram, ctx);
    return 0;
}

// WidgetContPakDataLoad::LoadSaveFile (func_8007F220) before it loads the chosen save (s0 the widget, s1 its index:
// the save at +0x7C + 0x20 each): one recorded as another version's isn't loaded (#31). The screen stays, as after a
// pak error, with a notice and the game's error sound.
extern "C" int aidyn_pak_load_check(uint8_t* rdram, recomp_context* ctx) {
    const gpr save = MEM_W(0x7C + 0x20 * (ctx->r17 & 0xFF), ctx->r16);
    if (!heap_pointer(save)) return 0;
    const std::string other = foreign_save(rdram, save);
    if (other.empty()) return 0;
    notice((std::string("This save is from ") + version_title(other) + ": switch on the title screen").c_str());
    rc_sound(rdram, ctx, 0x741, 60);
    return 1;
}

// WidgetContPakDataSave::WriteSaveFile (func_8007EE34) once the pak took the save (s0 the widget, its buffer at +0x2C4):
// the newest manual save, for Continue.
extern "C" void aidyn_pak_saved(uint8_t* rdram, recomp_context* ctx) {
    const gpr buffer = MEM_W(0x2C4, ctx->r16);
    if (heap_pointer(buffer)) {
        write_save(rdram, buffer, kLastFile);
    }
    saves.explored = 0.0;
}

namespace {
    gpr put_menu_text(uint8_t* rdram, gpr at, const char* text) {
        for (size_t i = 0; i <= std::strlen(text); i++) {
            MEM_B(i, at) = (int8_t)text[i];
        }
        return at;
    }
}

// The pause menu's list (MakeScrollList) just after Load Game is appended (s1 the substruct, its list at +0): Quick Load.
extern "C" void aidyn_quick_load_entry(uint8_t* rdram, recomp_context* ctx) {
    const gpr list = MEM_W(0, ctx->r17);
    if (!heap_pointer(list) || (!save_exists(kQuickFile) && !save_exists(kAutoFile1) && !save_exists(kAutoFile2))) {
        return;
    }
    const gpr memory = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
    if (!heap_pointer(memory)) {
        return;
    }
    const gpr entry = (gpr)(int32_t)call_game(rdram, ctx, WidgetClipText__WidgetClipText, (uint32_t)memory,
                                              (uint32_t)put_menu_text(rdram, kQuickLoadText, "Quick Load"), 400);
    MEM_H(0x5E, entry) = (int16_t)kQuickLoadId;
    call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)entry);
}

// aidyn_rc_select: Quick Load chosen (its id): true if it was.
bool quick_load_chosen(uint8_t* rdram, recomp_context* ctx, uint32_t id) {
    if (id != kQuickLoadId) {
        return false;
    }
    if (!read_newest(rdram, ctx, { kQuickFile, kAutoFile1, kAutoFile2 })) {
        notice(passed_over.empty() ? "No save to load"
                                   : (std::string("That save is from ") + version_title(passed_over) + ": switch on the title screen").c_str());
        rc_sound(rdram, ctx, 0x741, 60);
        return true;
    }
    call_game(rdram, ctx, func_8001A20C, (uint32_t)kSaveBuffer);
    call_game(rdram, ctx, func_80048E18);
    return true;
}

// ---- Quit to Title ----
// The pause menu's Menu page ends with Quit to Title (spitzdano, 2026-10-25), in the field and in a fight; the title
// screen's menu ends with Quit Game, which closes the game as the window's close button does.
//  - Quit to Title asks first: chosen once, it reads "Really quit?" and a notice says unsaved progress is lost;
//    chosen again it quits; moving off it puts it back. In the field the pause menu closes as after Help (its
//    WidgetOptionsMenu returned, id 0: back to walking about), then the walk fades out into gameStateB 0, the game's
//    own way out of the walk to the title (Trek_GameState returns GameStateA 0: the game's data freed, the title
//    splash). In a fight it closes as Flee does, with CombatState 0 next instead of 20: CombatStateFunc_0 clears the
//    fight away and returns GameStateA 0.
//  - A fight's Menu page also gets Load Game and Quick Load (the game offers neither there). The load screen and
//    Quick Load end in QuestData::LoadFromMemPak and the pause menu's after-load callback, as in the field; in a fight
//    the load itself waits (the fight's characters still point into the party it would replace): the save is kept in
//    kSaveBuffer, the pause menu closes for a load (gameStateB 4, back to the walk), which the game turns into
//    CombatState 16 (the fight cleared away, as after one is won), and the first frame of the walk loads it.
namespace {
    constexpr uint16_t kQuitId = 0x7A14;
    constexpr uint16_t kLoadGameId = 0xA0;                     // the game's Load Game (OptionN_LoadGame)
    constexpr gpr kQuitText = kRcText + 0x80, kQuitGameText = kRcText + 0xA0, kControlsText = kRcText + 0xC0,
                  kAchText = kRcText + 0xE0;
    constexpr gpr kDisplayText = (gpr)(int32_t)0x80F81820;  // the title menu's Display
    constexpr gpr kUpdatesText = (gpr)(int32_t)0x80F81800;  // the title menu's Updates (kRcText's 0x100 bytes are full)
    constexpr gpr kCombatNext = (gpr)(int32_t)0x800D9455;      // gGlobals.combatBytes[1]: the fight's state after the pause
    constexpr gpr kCommonStrings = (gpr)(int32_t)0x800DA0D8;   // gGlobals.CommonStrings
    constexpr const char* kQuitLabel = "Quit to Title";
    constexpr const char* kQuitAsk = "Really Quit?";           // no longer than kQuitLabel: written over its copy

    struct QuitEntry {
        gpr list = 0;     // the Menu page's list, while the pause menu is up
        int index = -1;   // Quit to Title's place in it
        bool armed = false;
    } quit;

    gpr quit_widget(uint8_t* rdram) {
        const gpr sub = heap_pointer(quit.list) ? MEM_W(0x40, quit.list) : 0;
        const gpr items = heap_pointer(sub) ? MEM_W(0x18, sub) : 0;
        return heap_pointer(items) && quit.index >= 0 ? MEM_W(4 * quit.index, items) : 0;
    }

    void quit_label(uint8_t* rdram, const char* text) {
        const gpr w = quit_widget(rdram);
        const gpr sub = heap_pointer(w) ? MEM_W(0x40, w) : 0;
        const gpr str = heap_pointer(sub) ? MEM_W(0, sub) : 0;  // WidgetClipText's own copy of its text
        if (heap_pointer(str)) {
            put_menu_text(rdram, str, text);
        }
    }
}

void quit_entry(uint8_t* rdram, recomp_context* ctx, gpr list) {
    quit = QuitEntry{};
    const gpr sub = heap_pointer(list) ? MEM_W(0x40, list) : 0;
    if (!heap_pointer(sub)) {
        return;
    }
    const gpr memory = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
    if (!heap_pointer(memory)) {
        return;
    }
    const gpr entry = (gpr)(int32_t)call_game(rdram, ctx, WidgetClipText__WidgetClipText, (uint32_t)memory,
                                              (uint32_t)put_menu_text(rdram, kQuitText, kQuitLabel), 400);
    MEM_H(0x5E, entry) = (int16_t)kQuitId;
    quit.list = list;
    quit.index = MEM_HU(0x20, sub);  // numChoices: its place once appended
    call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)entry);
}

// The Menu page's Achievements (spitzdano: on the main pause page, beside Help), when achievements are on.
void ach_menu_entry(uint8_t* rdram, recomp_context* ctx, gpr list) {
    if (!ach_shown() || !heap_pointer(list)) {
        return;
    }
    const gpr memory = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
    if (!heap_pointer(memory)) {
        return;
    }
    const gpr entry = (gpr)(int32_t)call_game(rdram, ctx, WidgetClipText__WidgetClipText, (uint32_t)memory,
                                              (uint32_t)put_menu_text(rdram, kAchText, "Achievements"), 400);
    MEM_H(0x5E, entry) = (int16_t)kAchMenuId;
    call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)entry);
}

int quit_chosen(uint8_t* rdram, recomp_context* ctx, uint32_t id) {
    if (id != kQuitId) {
        return 0;
    }
    if (!quit.armed) {
        quit.armed = true;
        quit_label(rdram, kQuitAsk);
        notice("Unsaved progress will be lost");
        rc_sound(rdram, ctx, 0x741, 60);
        return 1;
    }
    quit.armed = false;
    rc_sound(rdram, ctx, 0x740, 60);
    if (MEM_BU(0, kTrekState) == 3) {
        MEM_B(0, kCombatNext) = 0;  // CombatState 0 once the pause menu is gone
    }
    else {
        MEM_H(0x5E, ctx->r18) = 0;  // back to walking about (Help leaves 3 here)
        quit_pending = true;
    }
    return 2;
}

// Each frame (Graphics::EndList): Quit to Title asks again once the cursor leaves it; the list is forgotten with the
// pause menu.
void quit_tick(uint8_t* rdram) {
    if (quit.list == 0) {
        return;
    }
    if (!heap_pointer(MEM_W(0, kBigAssMenu))) {
        quit = QuitEntry{};
        return;
    }
    const gpr sub = MEM_W(0x40, quit.list);
    if (quit.armed && heap_pointer(sub) && MEM_HU(0x1E, sub) != quit.index) {
        quit.armed = false;
        quit_label(rdram, kQuitLabel);
    }
}

// MakeScrollList where Options is made (s1 the substruct, its list at +0): in a fight, Load Game and Quick Load first.
extern "C" void aidyn_fight_load_entries(uint8_t* rdram, recomp_context* ctx) {
    const gpr list = MEM_W(0, ctx->r17);
    const gpr strings = MEM_W(0, kCommonStrings);
    if (MEM_BU(0, kTrekState) != 3 || !heap_pointer(list) || !heap_pointer(strings)) {
        return;
    }
    const gpr memory = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
    if (!heap_pointer(memory)) {
        return;
    }
    const gpr entry = (gpr)(int32_t)call_game(rdram, ctx, WidgetClipText__WidgetClipText, (uint32_t)memory,
                                              (uint32_t)MEM_W(0x280, strings), 400);  // the game's "Load Game"
    MEM_H(0x5E, entry) = (int16_t)kLoadGameId;
    call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)entry);
    aidyn_quick_load_entry(rdram, ctx);
}

namespace {
    constexpr int kTitleRow = 19;  // the title screen's entries: one every 19 units (the font, vSpace 8)

    int list_entries(uint8_t* rdram, gpr list) {
        const gpr sub = heap_pointer(list) ? MEM_W(0x40, list) : 0;
        return heap_pointer(sub) ? MEM_HU(0x20, sub) : 0;  // WSMSub numChoices
    }
}

// The title screen's menu (StartGameMenu) after Options is appended (s1 the list): Quit Game. The game's menu had three
// entries; with Continue and Quit Game the list and its title (the list's first child) move up half a row for each
// entry past three, so the menu stays centred.
extern "C" void aidyn_quit_game_entry(uint8_t* rdram, recomp_context* ctx) {
    const gpr list = ctx->r17;
    if (!heap_pointer(list)) {
        return;
    }
    const gpr memory = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
    if (!heap_pointer(memory)) {
        return;
    }
    const gpr memory_d = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
    if (heap_pointer(memory_d)) {  // Display (#66): the pause menu's Display page, before the game
        const gpr display = (gpr)(int32_t)call_game(rdram, ctx, WidgetText__WidgetText, (uint32_t)memory_d,
                                                    (uint32_t)put_menu_text(rdram, kDisplayText, "Display"), 400);
        call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)display);
    }
    const gpr controls = (gpr)(int32_t)call_game(rdram, ctx, WidgetText__WidgetText, (uint32_t)memory,
                                                 (uint32_t)put_menu_text(rdram, kControlsText, "Controls"), 400);
    call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)controls);
    if (ach_shown()) {
        const gpr memory_a = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
        if (heap_pointer(memory_a)) {
            const gpr ach_entry = (gpr)(int32_t)call_game(rdram, ctx, WidgetText__WidgetText, (uint32_t)memory_a,
                                                          (uint32_t)put_menu_text(rdram, kAchText, "Achievements"), 400);
            call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)ach_entry);
        }
    }
    if (!aidyn::updater::status().current.empty()) {  // a release build (src/main/updater.cpp): Updates
        const gpr memory_u = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
        if (heap_pointer(memory_u)) {
            const gpr upd_entry = (gpr)(int32_t)call_game(rdram, ctx, WidgetText__WidgetText, (uint32_t)memory_u,
                                                          (uint32_t)put_menu_text(rdram, kUpdatesText, "Updates"), 400);
            call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)upd_entry);
        }
    }
    const gpr memory2 = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
    if (!heap_pointer(memory2)) {
        return;
    }
    const gpr entry = (gpr)(int32_t)call_game(rdram, ctx, WidgetText__WidgetText, (uint32_t)memory2,
                                              (uint32_t)put_menu_text(rdram, kQuitGameText, "Quit Game"), 400);
    call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)entry);
    const int up = std::max(0, list_entries(rdram, list) - 3) * kTitleRow / 2;
    MEM_H(0x62, list) = (int16_t)(MEM_H(0x62, list) - up);
    gpr child = MEM_W(0x50, list);
    for (int i = 0; i < 8 && heap_pointer(child); i++, child = MEM_W(0x4C, child)) {
        MEM_H(0x62, child) = (int16_t)(MEM_H(0x62, child) - up);
    }
}

// IntroMenu::ShowStartGameMenu's backing box (IntroMenu_ShadowBG: a3 its bottom, shifted left 16; v1 the list): made
// for three entries, a row taller for each one more.
gpr title_menu_list = 0;  // the title menu's list (StartGameMenu's), hidden while a panel is over it (aidyn_rc_page)

extern "C" void aidyn_title_box_fit(uint8_t* rdram, recomp_context* ctx) {
    title_menu_list = ctx->r3;
    const int more = list_entries(rdram, ctx->r3) - 3;
    if (more > 0) {
        const int32_t bottom = ((int32_t)ctx->r7 >> 16) + more * kTitleRow;
        ctx->r7 = (gpr)(int32_t)((uint32_t)bottom << 16);
    }
}

// The title menu's backing box (#37): spitzdano's pick, in the combat turn order bar's style. Codex painted the pieces
// from the turn bar (art/hud/source/title-panel, tools/branding/title_panel.py): a bar across the top (end caps with
// their amber gems and the bar's middle repeated) behind the title "Menu", the bar's dark slate below it with bronze
// rails down its sides, and a slimmer bar closing it at the bottom. IntroMenu_ShadowBG's box (a stretched pixel with
// gradient edges and corners as children) isn't drawn: the panel takes its place and its size, and fades with it.
// Hooked at WidgetBorg8::Render's entry: the IntroMenu (gGlobals.titleScreen) keeps its box at +0x84 (and the one
// fading out at +0x80). The title's Options page gets the same panel.
namespace {
    constexpr gpr kTitleScreen = (gpr)(int32_t)0x800D9590;  // gGlobals.titleScreen (IntroMenu*)

    // A piece of the panel drawn w x h units at (x, y) (units of the 320x240 screen).
    gpr panel_piece(uint8_t* rdram, gpr g, const char* name, float x, float y, float w, float h, float hs, float vs) {
        const int i = branding_index(name);
        if (i < 0) return g;
        const auto& img = aidyn::branding::kImages[i];
        return draw_rgba16(rdram, g, (size_t)i, x * hs, y * vs, w / img.w * hs, h / img.h * vs);
    }

    // A bar from x0 to x1, h units tall, top at y: its end caps (the left one `left`) and its middle repeated between,
    // each repeat stretched a little so a whole number of them fill the gap (they join seamlessly).
    gpr panel_bar(uint8_t* rdram, gpr g, const char* left, float x0, float x1, float y, float h, float hs, float vs) {
        const float k = h / 30.0f;  // the pieces are 30 texels tall
        const int li = branding_index(left);
        const float lw = (li >= 0 ? aidyn::branding::kImages[li].w : 25) * k, rw = 25.0f * k;
        g = panel_piece(rdram, g, left, x0, y, lw, h, hs, vs);
        g = panel_piece(rdram, g, "tp_cap_r", x1 - rw, y, rw, h, hs, vs);
        const float mx0 = x0 + lw, mx1 = x1 - rw;
        const int n = std::max(1, (int)std::lround((mx1 - mx0) / (64.0f * k)));
        const float mw = (mx1 - mx0) / n;
        for (int i = 0; i < n; i++) g = panel_piece(rdram, g, "tp_bar_mid", mx0 + i * mw, y, mw, h, hs, vs);
        return g;
    }
}

// A title written over the panel's top bar (Fair Play, Controls): the letters' top this far down, so the 0.9 scale title
// sits in the bar's middle (at 26 it rode the bar's upper rail).
constexpr float kPanelTitleY = 33.0f;

// The panel from (x0, y0) to (x1, y1), faded by alpha: the slate body with its rails, the top bar (28 units, behind a
// title) and the closing bar (16).
gpr title_panel(uint8_t* rdram, recomp_context* ctx, gpr g, float x0, float y0, float x1, float y1, uint32_t alpha) {
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    g = tinted_image_state(rdram, g, 0xFFFFFF00u | alpha);
    // The bars: 28 units tall at the top (behind the title), 16 at the bottom; their painted part is rows 14..226
    // of 240, its rails at the top and bottom edges. The slate body runs from under the top bar's lower rail to
    // under the bottom bar's upper rail.
    constexpr float kTop = 28.0f, kFoot = 16.0f;
    const float ty = y0 + 7.0f, fy = y1 - kFoot + 1.0f;  // the top bar centred on the title
    const float bx0 = x0 + 3.0f, bx1 = x1 - 3.0f, by0 = ty + kTop * 207.0f / 240.0f, by1 = fy + kFoot * 30.0f / 240.0f;
    const int nx = std::max(1, (int)std::lround((bx1 - bx0) / 32.0f)), ny = std::max(1, (int)std::lround((by1 - by0) / 32.0f));
    for (int j = 0; j < ny; j++) {
        for (int i = 0; i < nx; i++) {
            g = panel_piece(rdram, g, "tp_body", bx0 + (bx1 - bx0) * i / nx, by0 + (by1 - by0) * j / ny,
                            (bx1 - bx0) / nx, (by1 - by0) / ny, hs, vs);
        }
    }
    const int nr = std::max(1, (int)std::lround((by1 - by0) / 64.0f));
    for (int j = 0; j < nr; j++) {
        const float ry = by0 + (by1 - by0) * j / nr, rh = (by1 - by0) / nr;
        g = panel_piece(rdram, g, "tp_rail_l", bx0 - 2.0f, ry, 5.0f, rh, hs, vs);
        g = panel_piece(rdram, g, "tp_rail_r", bx1 - 3.0f, ry, 5.0f, rh, hs, vs);
    }
    g = panel_bar(rdram, g, "tp_cap_l", x0 - 10.0f, x1 + 10.0f, ty, kTop, hs, vs);
    g = panel_bar(rdram, g, "tp_cap_l", x0 - 2.0f, x1 + 2.0f, fy, kFoot, hs, vs);
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}

// Just the panel's bar, from x0 to x1, h units tall with its top at y, faded by alpha: behind a single line (the title
// card's update line, "Updates").
gpr title_bar(uint8_t* rdram, recomp_context* ctx, gpr g, float x0, float x1, float y, float h, uint32_t alpha) {
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    g = tinted_image_state(rdram, g, 0xFFFFFF00u | alpha);
    g = panel_bar(rdram, g, "tp_cap_l", x0, x1, y, h, hs, vs);
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}

// The Options page over the title screen's panel (WidgetOptionsConfig::InitMenu's end): its title picture sat 1.3 units
// high in the panel's top bar, and its rows leaned left (AUDIO 14 units from the left rail, the bars ending 22 short of
// the right one). The title goes down a unit and the rows (AUDIO, Sound, Music, Graphics and their bars, which take the
// labels' x) 4 units right. Substruct: AudioTitle +0, GraphicsTitle +4, optionTitles[0..3] +0xC.., TitleImage +0x1C.
namespace {
    // The shifted page (s4) and its vtable word, to tell it is still the one open (the title screen's box, sized from
    // the page's rows, is moved back by the same 4 units: aidyn_title_box).
    gpr options_page = 0;
    uint32_t options_page_vtable = 0;
    bool options_box_shifted(uint8_t* rdram) {
        return heap_pointer(options_page) && (uint32_t)MEM_W(0x78, options_page) == options_page_vtable;
    }
}

extern "C" void aidyn_options_layout(uint8_t* rdram, recomp_context* ctx) {
    if (!heap_pointer(MEM_W(0, kTitleScreen))) return;  // the pause menu's page is on the parchment: left as it is
    const gpr sub = ctx->r19;
    if (!heap_pointer(sub)) return;
    options_page = ctx->r20;
    options_page_vtable = heap_pointer(options_page) ? (uint32_t)MEM_W(0x78, options_page) : 0;
    for (int off : { 0x0, 0x4, 0xC, 0x10, 0x14, 0x18 }) {
        const gpr w = MEM_W(off, sub);
        if (heap_pointer(w)) MEM_H(kWidgetPosX, w) = (int16_t)(MEM_H(kWidgetPosX, w) + 4);
    }
    const gpr title = MEM_W(0x1C, sub);
    if (heap_pointer(title)) MEM_H(kWidgetPosX + 2, title) = (int16_t)(MEM_H(kWidgetPosX + 2, title) + 1);
}

bool popup_borg8(uint8_t* rdram, recomp_context* ctx, gpr w);  // "Pop-ups in the parchment style", below
extern "C" int aidyn_title_box(uint8_t* rdram, recomp_context* ctx) {
    const gpr menu = MEM_W(0, kTitleScreen), w = ctx->r4;
    portrait_states_widget(rdram, w);
    if (heap_pointer(w) && popup_borg8(rdram, ctx, w)) return 1;  // a pop-up over a pause page: parchment, not black glass
    if (heap_pointer(w) && bestiary_wants_journal_unchosen(w)) {  // the cursor is on Bestiary: Journal's label isn't pulsing
        MEM_B(0x58, w) = (int8_t)130; MEM_B(0x59, w) = (int8_t)80; MEM_B(0x5A, w) = (int8_t)80; MEM_B(0x5B, w) = (int8_t)0xFF;
    }
    if (heap_pointer(w) && trainer_menu(rdram) != 0) {  // a trainer: the same pieces (the Train, Skills and Spells titles are 47, 51 and 42 wide)
        {  // the lists' own title widgets (TitleWidget +0x7C: the trainer's two, the party's four): the Spells one slid in over "Train" whatever its size
            const gpr tw = trainer_menu(rdram);
            gpr owners[8] = { (gpr)(int32_t)MEM_W(0x7C, tw), (gpr)(int32_t)MEM_W(0x80, tw), 0, 0, 0, 0, 0, 0 };
            if (heap_pointer(doll_lists)) for (int i = 0; i < 4; i++) owners[2 + i] = (gpr)(int32_t)MEM_W(0x94 + 4 * i, doll_lists);
            for (gpr owner : owners) {
                if (heap_pointer(owner) && w == MEM_W(0x7C, owner)) { ctx->r2 = ctx->r5; return 1; }
            }
        }
        const gpr b = MEM_W(0x6C, w);
        const uint32_t bw = heap_pointer(b) ? MEM_HU(0xA, b) : 0, bh = heap_pointer(b) ? MEM_HU(0xC, b) : 0;
        if ((bw == 162 && bh == 162) || (bw == 160 && bh == 160) || (bh == 17 && (bw == 47 || bw == 51 || bw == 42 || bw == 33 || bw == 39)) || (bw == 5 && bh == 8)) {
            ctx->r2 = ctx->r5;
            return 1;
        }
    }
    if (heap_pointer(w) && shop_barter(rdram) != 0) {  // a shop: its panel, shadow, titles and arrows (the card and the tabs stand for them)
        const gpr b = MEM_W(0x6C, w), bg = MEM_W(0x90, barter_widget);
        const uint32_t bw = heap_pointer(b) ? MEM_HU(0xA, b) : 0, bh = heap_pointer(b) ? MEM_HU(0xC, b) : 0;
        if (w == bg || (bw == 162 && bh == 162) || (bw == 33 && bh == 17) || (bw == 39 && bh == 17) || (bw == 5 && bh == 8)) {
            ctx->r2 = ctx->r5;
            return 1;
        }
    }
    // The pause menu's Skills page is the Character page: its "Skills" title is the port's "Character" (list_overlay).
    if (heap_pointer(w) && heap_pointer(doll_lists) && aidyn::settings::graphics().tabbed_lists) {
        const uint32_t state = MEM_BU(0, (gpr)(int32_t)0x800D9550);
        // (the Inventory and Spells titles too: they slid on the game's own clock, out of step with the lists: list_overlay draws all three)
        for (int off : { 0x94, 0x98, 0x9C, 0xA0 }) {
            const gpr page = MEM_W(off, doll_lists);
            if (off == 0xA0 && !after_battle(rdram, doll_lists)) continue;  // (the Stats page's title: only where the port draws its page)
            const bool treasure_title_here = off == 0x94 && treasure_party_list(rdram, doll_lists) != 0;  // (Treasure: the Inventory page's)
            if (heap_pointer(page) && (((state == 7 || state == 3 || state == 12) && MEM_W(0xA8, doll_lists) == 0) || after_battle(rdram, doll_lists) || treasure_title_here) && w == MEM_W(0x7C, page)) {
                ctx->r2 = ctx->r5;
                return 1;
            }
        }
    }
    if (!heap_pointer(menu) || !heap_pointer(w) || (w != MEM_W(0x84, menu) && w != MEM_W(0x80, menu))) {
        return 0;
    }
    if (title_panel_up()) {  // a panel over the menu: the menu's box isn't drawn (its foot showed below the panel)
        ctx->r2 = ctx->r5;
        return 1;
    }
    const uint32_t alpha = MEM_BU(0x5B, w);  // the box's colour: its alpha fades it in and out
    gpr g = ctx->r5;
    if (alpha != 0) {
        float x0 = (int16_t)MEM_HU(kWidgetPosX, w), y0 = (int16_t)MEM_HU(kWidgetPosX + 2, w);
        float x1 = x0 + MEM_HU(0x74, w), y1 = y0 + MEM_HU(0x72, w);
        static const bool box_log = std::getenv("AIDYN_BOX_LOG") != nullptr;  // each new box's size, for fitting
        static float logged[4] = {};
        if (box_log && (logged[0] != x0 || logged[1] != y0 || logged[2] != x1 || logged[3] != y1)) {
            fprintf(stdout, "Title box: %g,%g to %g,%g\n", x0, y0, x1, y1);
            fflush(stdout);
            logged[0] = x0, logged[1] = y0, logged[2] = x1, logged[3] = y1;
        }
        // The Options page's box is sized down to its Game row (Rename Character), which the title screen hides: it
        // ran off the bottom of the screen. A box that would leave the screen ends just under the Music slider
        // instead (the page's fixed layout: 116 units from the box's top, and room for the closing bar).
        // The Load Game page (a box of 51,24 to 270,216) has its picture and portrait up against the top bar and its
        // Load, Delete and Exit row on the closing one: the panel takes a little more room, up and down and at the sides.
        if (x0 == 51.0f && y0 == 24.0f && x1 == 270.0f && y1 == 216.0f) {
            x0 = 45.0f;
            y0 = 16.0f;  // the top bar behind the title picture (at 11 the picture hung over the bar's lower rail)
            x1 = 276.0f;
            y1 = 232.0f;
        }
        // The name entry (New Game: a box of 52,43 to 260,179) has its fourth row of letters where the closing bar goes:
        // the panel runs 13 units further down, and 4 wider each side for the grid's last column.
        if (x0 == 52.0f && y0 == 43.0f && x1 == 260.0f && y1 == 179.0f) {
            x0 = 48.0f;
            x1 = 264.0f;
            y1 = 192.0f;
        }
        if (x1 - x0 == 132.0f) {  // the menu's own box: nine entries (Continue and Updates too) end at the screen's foot
            y1 = std::min(y1, 238.0f);
        } else if (y1 > 232.0f) {
            y1 = std::min(y1, y0 + 140.0f);
        }
        if (options_box_shifted(rdram) && x1 - x0 == 208.0f) {  // the Options page's box follows its rows: kept centred
            x0 -= 4.0f;
            x1 -= 4.0f;
        }
        g = title_panel(rdram, ctx, g, x0, y0, x1, y1, alpha);
    }
    ctx->r2 = g;
    return 1;
}

// The Menu page's list once placed (s2 its title, s1 the substruct with the list at +0): ten entries (the field's,
// with Quick Load and Quit to Title) reach the page arrow under them; the title and list move up 8 units.
extern "C" void aidyn_menu_list_fit(uint8_t* rdram, recomp_context* ctx) {
    const gpr list = MEM_W(0, ctx->r17);
    if (list_entries(rdram, list) < 10 || !heap_pointer(ctx->r18)) {
        return;
    }
    MEM_H(0x62, list) = (int16_t)(MEM_H(0x62, list) - 8);
    MEM_H(0x62, ctx->r18) = (int16_t)(MEM_H(0x62, ctx->r18) - 8);
}

// The title screen's menu (IntroMenu::StartGameMenu, func_80043AE8) before its first entry is made (s1 the list; v0
// the first entry's memory, kept by call_game): Continue.
extern "C" void aidyn_continue_entry(uint8_t* rdram, recomp_context* ctx) {
    const gpr list = ctx->r17;
    if (!heap_pointer(list) || (!save_exists(kQuickFile) && !save_exists(kAutoFile1) && !save_exists(kAutoFile2) &&
                                !save_exists(kLastFile))) {
        return;
    }
    const gpr memory = (gpr)(int32_t)call_game(rdram, ctx, new_, 0x7C);
    if (!heap_pointer(memory)) {
        return;
    }
    const gpr entry = (gpr)(int32_t)call_game(rdram, ctx, WidgetText__WidgetText, (uint32_t)memory,
                                              (uint32_t)put_menu_text(rdram, kContinueText, "Continue"), 400);
    call_game(rdram, ctx, WidgetScrollMenu__Apppend, (uint32_t)list, (uint32_t)entry);
}

// IntroMenu::ProcessIntroMenu's entry (processIntroMenu: a1 the chosen text widget, its substruct at +0x40 with the
// string at +0): Continue, and nothing else once it is on its way. True: the game's own is skipped.
extern "C" int aidyn_title_choice(uint8_t* rdram, recomp_context* ctx) {
    if (saves.continuing) {
        return 1;
    }
    const gpr sub = heap_pointer(ctx->r5) ? MEM_W(0x40, ctx->r5) : 0;
    const gpr str = heap_pointer(sub) ? MEM_W(0, sub) : 0;
    if (str == 0) {
        return 0;
    }
    std::string text;
    for (int i = 0; i < 16 && MEM_B(i, str) != 0; i++) {
        text += (char)MEM_B(i, str);
    }
    if (text == "Controls") {
        rc_sound(rdram, ctx, 0x740, 60);
        title_controls_open(rdram, ctx);
        return 1;
    }
    if (text == "Achievements") {
        rc_sound(rdram, ctx, 0x740, 60);
        title_ach_open(rdram, ctx);
        return 1;
    }
    if (text == "Display") {
        rc_sound(rdram, ctx, 0x740, 60);
        title_display_open(rdram, ctx);
        return 1;
    }
    if (text == "Updates") {
        rc_sound(rdram, ctx, 0x740, 60);
        title_updates_open(rdram, ctx);
        return 1;
    }
    if (text == "New Game" && fair_panel_open(rdram, ctx)) {  // the Fair play panel first ("Fair play", below)
        rc_sound(rdram, ctx, 0x740, 60);
        return 1;
    }
    if (text == "Quit Game") {
        rc_sound(rdram, ctx, 0x740, 60);
        aidyn::request_quit();
        return 1;
    }
    if (text != "Continue") {
        return 0;
    }
    if (!read_newest(rdram, ctx, { kQuickFile, kAutoFile1, kAutoFile2, kLastFile })) {
        notice(passed_over.empty() ? "No save to load"
                                   : (std::string("That save is from ") + version_title(passed_over) + ": switch on the title screen").c_str());
        rc_sound(rdram, ctx, 0x741, 60);
        return 1;
    }
    saves.continuing = true;
    call_game(rdram, ctx, func_8001A20C, (uint32_t)kSaveBuffer);
    call_game(rdram, ctx, func_80043958);
    rc_sound(rdram, ctx, 0x740, 60);
    return 1;
}

// ---- The trail and the freeze watchdog ----
// Once a frame (Graphics::EndList, here): the freeze watchdog's heartbeat with what the game is doing
// (src/main/watch.cpp), a line in the log each time that changes (the trail: the last lines before a freeze or a crash
// say what led to it), and the notice about the last session's report. What it is doing: the title screen or the
// game's state (gGlobals.gameStateA, with gameStateB while walking and the fight's state in a fight), the map and its
// cell. The fight's state changes with every move, so it is in the watchdog's notes but not the trail.
namespace {
    std::string state_name(uint32_t a) {
        switch (a) {
            case 0: return "to the title";
            case 1: case 9: return "walking";
            case 2: return "fight";
            case 3: return "fight, paused";
            case 5: return "trainer";
            case 6: return "after a fight";
            case 7: return "shop or treasure";
            case 8: return "pause menu";
            case 12: return "conversation";
            case 14: return "scene";
            case 15: return "starting";
            case 17: return "Controller Pak";
            default: return "state " + std::to_string(a);
        }
    }
    std::string trail_last;
    const auto trail_start = std::chrono::steady_clock::now();
}

void watch_tick(uint8_t* rdram) {
    const uint32_t a = MEM_BU(0, kTrekState), b = MEM_BU(0, kGameStateB);
    std::string trail;
    if (heap_pointer(MEM_W(0, kTitleScreen))) {
        trail = "title screen";
    } else {
        trail = state_name(a);
        if (a == 1) trail += " (" + std::to_string(b) + ")";
        trail += ", map " + std::to_string(MEM_HU(0, kMapDatA)) + " cell " + std::to_string(MEM_H(0, kMapShort1)) + "," +
                 std::to_string(MEM_H(0, kMapShort1 + 2));
    }
    if (trail != trail_last) {
        trail_last = trail;
        const long s = (long)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - trail_start).count();
        fprintf(stdout, "Trail %ld:%02ld:%02ld %s\n", s / 3600, s / 60 % 60, s % 60, trail.c_str());
        fflush(stdout);
    }
    // The mouse looks around only while walking about (not in a menu, a conversation or a fight).
    aidyn::controls::want_capture(!heap_pointer(MEM_W(0, kTitleScreen)) && a == 1 && !quit_pending);
    aidyn::watch::frame(a == 2 || a == 3 ? trail + ", fight state " + std::to_string(MEM_BU(0, (gpr)(int32_t)0x800D9454)) : trail);
    // AIDYN_FREEZE_TEST=1: once, after 10 seconds of walking about, the game thread stops for 25 seconds, to try the
    // watchdog's notes and the next start's report end to end (Steam launch options: AIDYN_FREEZE_TEST=1 %command%);
    // =start: 20 seconds after the first frame, wherever it is (the title screen: no controller needed).
    static const char* freeze_test = std::getenv("AIDYN_FREEZE_TEST");
    static const bool at_start = freeze_test != nullptr && std::strcmp(freeze_test, "start") == 0;
    static double walked = 0.0;
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (freeze_test != nullptr && (a == 1 || at_start) && walked >= 0.0) {
        walked += std::chrono::duration<double>(now - last).count();
        if (walked >= (at_start ? 20.0 : 10.0)) {
            walked = -1.0;
            fprintf(stdout, "Freeze test: the game thread stops for 25 s\n");
            fflush(stdout);
            std::this_thread::sleep_for(std::chrono::seconds(25));
        }
    }
    last = now;
    if (const std::string n = aidyn::watch::take_notice(); !n.empty()) {
        notice(n.c_str(), 8000);
    }
}

// ---- Achievements (#42) ----
// Milestones read from the event flags the game keeps in its saves (decomp Flagindecies.h): the story's journal
// entries, the bosses' "killed" flags, each companion's "joined" flag, maps, keys, stats and skills; and a few the port
// counts itself (fights won, a flawless fight, a camp ambush survived, a fight fled, gold, levels, a full party). Kept
// per version (achievements-<pak stem>.txt beside the saves: not in a save), so they add up across playthroughs:
// "Every Companion" needs all 13, which one playthrough can't recruit (the party holds four; at Gwernia only 2 of
// Godric, Rheda and Abrecan go along). Every locked one is hidden (the page shows ???). Checked once a second while a
// game is loaded (getEventFlag); nothing unlocks while the game's own Cheater flag (3693) is set.
// Only what is done in play counts: when a game starts (the title screen goes) or a save is loaded, the first 3 seconds
// are its starting point (every flag it already has, its level, gold and party size), and a flag unlocks only when it
// comes on after that (the last of an achievement's flags, when it has several), a level, gold or party size only when
// it crosses its threshold. A late save never unlocks the story so far. Flawless: a fight won with a full party of
// four against four or more enemies and nobody in the party hit (Entity::DamageToLevel on a party member, hooked:
// a spell's stamina cost doesn't go through it). AIDYN_ACH_LOG=1 prints each unlock and count; AIDYN_ACHIEVEMENTS=0
// turns them off. Each unlock shows a toast at the top right (ach_toast: the medal on the turn bar's pieces), and the
// ReChronicled page's Achievements row lists them (achievements_page).
extern "C" void getEventFlag(uint8_t* rdram, recomp_context* ctx);
extern "C" void setEventFlag(uint8_t* rdram, recomp_context* ctx);

namespace {
    enum AchKind : uint8_t { kAchAll, kAchAny, kAchCount };
    struct Achievement {
        const char* id;
        const char* title;
        AchKind kind;
        std::vector<uint16_t> flags;  // kAchAll: every one set; kAchAny: one set; kAchCount: see ach_count
    };
    // The groups the page lists them in (the side quests are optional ones among the story's journal entries), and each
    // group's medal (Codex's: kind names of art/hud/source/achievements/medal_<kind>.png).
    enum AchCat : uint8_t { kCatStory, kCatSide, kCatBoss, kCatBossOpt, kCatCompanion, kCatExplore, kCatGrowth, kCatFeat, kCatCount };
    constexpr const char* kCatNames[kCatCount] = { "Story", "Side quests", "Bosses", "Optional bosses", "Companions",
                                                   "Exploration", "Growth", "Feats" };
    constexpr const char* kCatMedals[kCatCount] = { "story", "side", "boss", "boss", "companion", "explore", "growth", "feat" };
    AchCat ach_cat(const char* id) {
        const std::string s = id;
        // The side quests: Trahern's sword (a favour, the journal's 85/19/87; not in Prima's route), Pandara's amulet (234:
        // only for a courteous player) and the three "side_" ones the journal notes (a letter, a wild man, Elisheva's
        // tomb). Mago's house and Batrin's tale of the knight on the bridge (Arturo: recruiting him is "Joined by
        // Arturo") are on the story's road, not side quests. The lighthouse
        // (Captain Amann's boat needs the port open) and Yeraza's dinner (the Stormbreaker for the voyage) are the story's.
        if (s == "story_sword" || s == "story_forest" || s.rfind("side_", 0) == 0) return kCatSide;
        if (s.rfind("story_", 0) == 0) return kCatStory;
        // the three story bosses; the other eight (the journal doesn't mention them) are optional
        if (s == "boss_kitarak" || s == "boss_shamsuk" || s == "boss_lugash") return kCatBoss;
        if (s.rfind("boss_", 0) == 0) return kCatBossOpt;
        if (s.rfind("join_", 0) == 0 || s == "full_party" || s == "every_companion") return kCatCompanion;
        if (s == "cartographer" || s == "keymaster") return kCatExplore;
        if (s == "first_spell" || s == "brewer" || s == "peak_form" || s == "master" || s == "veteran" || s == "legend") return kCatGrowth;
        return kCatFeat;
    }

    const std::vector<Achievement>& achievements() {
        static const std::vector<Achievement> list = {
            // the story (journal entries' flags)
            { "story_spirit", "A Strange Spirit", kAchAll, { 9 } },
            { "story_poisoned", "Poisoned", kAchAll, { 50 } },
            { "story_errand", "The King's Errand", kAchAll, { 68 } },
            { "story_sword", "The Missing Sword", kAchAll, { 87 } },
            { "story_erromon", "City Under the Hills", kAchAll, { 122 } },
            { "story_promise", "A Broken Promise", kAchAll, { 166 } },
            { "story_dinner", "Dinner Guest", kAchAll, { 192 } },
            { "story_school", "Wizard's School", kAchAll, { 216 } },
            { "story_amaranth", "The Amaranth", kAchAll, { 222 } },
            { "story_forest", "Friend of the Forest", kAchAll, { 234 } },
            { "story_nameless", "Nameless", kAchAll, { 240 } },
            { "story_mago", "A Cure for Mago", kAchAll, { 390 } },  // Mago's house in Terminor: Fyrsil, the Jundar wizard
            { "story_light", "Let There Be Light", kAchAll, { 5017 } },
            { "story_sail", "Set Sail", kAchAll, { 297 } },
            { "story_isle", "Cradawgh's Isle", kAchAll, { 309 } },
            { "story_bog", "Into the Bog", kAchAll, { 414 } },
            { "story_trolls", "Troll Toll", kAchAll, { 399 } },
            { "story_tower", "The Tower", kAchAll, { 438 } },
            { "story_gate", "The Desert Gate", kAchAll, { 480 } },
            { "story_emperor", "The Emperor", kAchAll, { 518 } },
            { "story_fate", "Fate", kAchAll, { 548 } },
            { "story_whole", "Whole Again", kAchAll, { 566 } },
            { "story_named", "Named", kAchAll, { 601 } },
            // the side quests the journal notes (its entries' flags; Prima's guide: Elisheva's tomb is its "Side Quest"):
            // the strange letter (Shamsuk's journal, in the Saiid cave that also holds the lighthouse scroll), the wild
            // man of the bog (he gives directions to Shamsuk's tower), Elisheva's tomb
            { "side_letter", "A Strange Letter", kAchAll, { 295 } },
            { "side_wildman", "The Wild Man of the Bog", kAchAll, { 425 } },
            { "side_tomb", "Elisheva's Tomb", kAchAll, { 429 } },
            // bosses (their killed flags)
            { "boss_kitarak", "The Goblin King", kAchAll, { 154 } },
            { "boss_shamsuk", "The Necromancer", kAchAll, { 458 } },
            { "boss_lugash", "The Lich", kAchAll, { 533 } },
            { "boss_pochanargat", "Pochanargat", kAchAll, { 3204 } },
            { "boss_behrooz", "Behrooz", kAchAll, { 3733 } },
            { "boss_nasim", "Nasim", kAchAll, { 3734 } },
            { "boss_golnar", "Golnar", kAchAll, { 3735 } },
            { "boss_mehrdad", "Mehrdad", kAchAll, { 3736 } },
            { "boss_shatrevar", "Shatrevar", kAchAll, { 3737 } },
            { "boss_ksathra", "Ksathra", kAchAll, { 3738 } },
            { "boss_assim", "Assim", kAchAll, { 3739 } },
            // companions (their joined flags, which stay set after they leave)
            { "join_brenna", "Joined by Brenna", kAchAll, { 92 } },
            { "join_abrecan", "Joined by Abrecan", kAchAll, { 89 } },
            { "join_rheda", "Joined by Rheda", kAchAll, { 91 } },
            { "join_godric", "Joined by Godric", kAchAll, { 90 } },
            { "join_arturo", "Joined by Arturo", kAchAll, { 247 } },
            { "join_keelin", "Joined by Keelin", kAchAll, { 265 } },
            { "join_becan", "Joined by Becan", kAchAll, { 375 } },
            { "join_baird", "Joined by Baird", kAchAll, { 380 } },
            { "join_donovan", "Joined by Donovan", kAchAll, { 382 } },
            { "join_niesen", "Joined by Niesen", kAchAll, { 412 } },
            { "join_farris", "Joined by Farris", kAchAll, { 455 } },
            { "join_sholeh", "Joined by Sholeh", kAchAll, { 523 } },
            { "join_dougal", "Joined by Dougal", kAchAll, { 574 } },
            { "full_party", "A Full Party", kAchCount, {} },
            { "every_companion", "Every Companion", kAchCount, {} },
            // exploration
            { "cartographer", "Cartographer", kAchAll, { 3406, 3407, 3408, 3409, 3410, 3411, 3412, 3413, 3414, 3415, 3416,
                                                          3418, 3419, 3420, 3421, 3422, 3423, 3424 } },
            { "keymaster", "Keymaster", kAchAll, { 3425, 3426, 3427, 3428, 3429, 3430, 3431, 3432 } },
            // growth
            { "first_spell", "First Spell", kAchAll, { 3611 } },  // FLAG_LearnedFirstSpell: a new spell from a trainer
            // a potion brewed (aidyn_potion_brewed; flag 3612 is FLAG_GotFirstPotion, any potion taken, a chest's too)
            { "brewer", "Brewer", kAchCount, {} },
            { "peak_form", "Peak Form", kAchAny, { 5290, 5294, 5298, 5302, 5306 } },
            { "master", "Master", kAchAny, { 5346, 5336, 5316, 5326 } },
            { "veteran", "Veteran", kAchCount, {} },
            { "legend", "Legend", kAchCount, {} },
            // feats
            { "seasoned", "Seasoned", kAchCount, {} },
            { "flawless", "Flawless", kAchCount, {} },
            { "night_watch", "Night Watch", kAchCount, {} },
            { "discretion", "Discretion", kAchCount, {} },
            { "treasure_hoard", "Treasure Hoard", kAchCount, {} },
            // fair play: the game finished with a rule on all the way ("Fair play")
            { "fair_healer", "Honest Healer", kAchCount, {} },
            { "fair_trade", "Fair Trader", kAchCount, {} },
            { "fair_alchemy", "True Alchemist", kAchCount, {} },
            { "fair_stay_won", "Settled Scores", kAchCount, {} },
            { "fair_chests", "Fair Finder", kAchCount, {} },
            { "fair_fixed_loot", "Sealed Fate", kAchCount, {} },
            { "fair_keen_eye", "Keen Eye", kAchCount, {} },
            { "fair_shops", "Old Stock", kAchCount, {} },
        };
        return list;
    }

    // How each is earned: shown under the list for the highlighted one (a secret one's only once it is earned).
    const char* ach_how(const std::string& id) {
        static const std::unordered_map<std::string, const char*> kHow = {
            { "story_spirit", "Meet the strange spirit in the forest." },
            { "story_poisoned", "Wake in Oriana's hut, poisoned by the goblins." },
            { "story_errand", "Take the King's errand to the Mirari of Erromon." },
            { "story_sword", "Find the sword Trahern lost (Bowden hid it in a storeroom off the lab)." },
            { "story_erromon", "Reach Erromon, the Mirari city under the hills." },
            { "story_promise", "Learn that Txomin won't keep his promise." },
            { "story_dinner", "Have dinner with Yeraza in Erromon." },
            { "story_school", "Be let into the Wizard's School in Talewok." },
            { "story_amaranth", "Find the amaranth Ardra needs to cure you." },
            { "story_forest", "Win the favour of Pandara, the dryad queen, and her amulet." },
            { "story_nameless", "Learn from Ardra that you have no True Name." },
            { "story_mago", "Hear of Fyrsil, the wizard who may have a cure for Mago." },
            { "story_light", "Light the lighthouse and open the port of Saiid." },
            { "story_sail", "Set sail for Cradawgh's Isle." },
            { "story_isle", "Reach Cradawgh's Isle." },
            { "story_bog", "Reach the Darkling Bog." },
            { "story_trolls", "Defeat the trolls of the bog." },
            { "story_tower", "Reach Shamsuk's tower." },
            { "story_gate", "Solve the riddle of the Desert Gate." },
            { "story_emperor", "Speak with Zaratas, the Jundar Emperor." },
            { "story_fate", "Recover Loden's sword, Fate." },
            { "story_whole", "Join with your darker self." },
            { "story_named", "Finish the game: be given your True Name." },
            { "side_letter", "Find the strange letter in the cave under Saiid." },
            { "side_wildman", "Meet the wild man of the Darkling Bog." },
            { "side_tomb", "Find Elisheva's tomb in the Darkling Bog." },
            { "boss_kitarak", "Defeat Kitarak, the goblin king." },
            { "boss_shamsuk", "Defeat Shamsuk, the necromancer, in his tower." },
            { "boss_lugash", "Defeat Lugash, the lich under the Barrow." },
            { "full_party", "Have four in the party." },
            { "every_companion", "Have all 13 companions join you." },
            { "cartographer", "Collect all 18 maps." },
            { "keymaster", "Collect all eight keys." },
            { "first_spell", "Learn a new spell from a trainer." },
            { "brewer", "Brew a potion (Alchemist skill, the Alchemy menu)." },
            { "peak_form", "Have a stat at 29: Intelligence, Willpower, Endurance, Dexterity or Strength." },
            { "master", "Reach rank 10 in Wizard, Lore, Mechanic or Diplomat." },
            { "veteran", "Bring someone in the party to level 10." },
            { "legend", "Bring someone in the party to level 20." },
            { "seasoned", "Win 100 fights." },
            { "flawless", "With four in the party, beat four or more enemies without a scratch." },
            { "night_watch", "Win a fight that ambushed your camp." },
            { "discretion", "Flee from a fight." },
            { "treasure_hoard", "Hold 10,000 gold at once." },
            { "fair_healer", "Finish the game with the Healer rule on (Fair Play, at New Game)." },
            { "fair_trade", "Finish the game with Fair trade on (Fair Play, at New Game)." },
            { "fair_alchemy", "Finish the game with Honest alchemy on (Fair Play, at New Game)." },
            { "fair_stay_won", "Finish the game with Fights stay won on the whole way (Fair Play, at New Game; turning it off later gives it up)." },
            { "fair_chests", "Finish the game with Chests stay empty on (Fair Play, at New Game)." },
            { "fair_fixed_loot", "Finish the game with Fixed loot on (Fair Play, at New Game)." },
            { "fair_keen_eye", "Finish the game without the treasure sparkle (Fair Play, at New Game)." },
            { "fair_shops", "Finish the Original with its own shops: Better shops off (Fair Play, at New Game)." },
        };
        const auto it = kHow.find(id);
        if (it != kHow.end()) return it->second;
        static std::map<std::string, std::string> made;  // the companions' and the optional bosses'
        auto& m = made[id];
        if (m.empty()) {
            for (const Achievement& a : achievements()) {
                if (a.id != id) continue;
                const std::string t = a.title;
                if (id.rfind("join_", 0) == 0) m = "Have " + t.substr(10) + " join the party.";  // "Joined by X"
                else if (id.rfind("boss_", 0) == 0) m = "Defeat " + t + ".";
            }
        }
        return m.c_str();
    }

    // The secret kinds (spitzdano): the story, the side quests, the companions and the optional bosses show ??? until
    // earned; the rest (the story's bosses, exploration, growth, feats, fair play) show their names and how from the start.
    bool ach_secret(int cat) { return cat == kCatStory || cat == kCatSide || cat == kCatCompanion || cat == kCatBossOpt; }

    struct AchState {
        bool loaded = false;
        std::map<std::string, std::string> unlocked;  // id -> when
        int fights_won = 0;
        bool brewed = false;  // a potion brewed since the last check (aidyn_potion_brewed)
        // the fight in progress
        bool in_fight = false, fight_hit = false, fight_full = false, fight_fled = false, fight_from_camp = false;
        int fight_enemies = 0;
        uint32_t last_a = 0xFF, last_walk_b = 0xFF;
        std::vector<std::pair<std::string, int>> earned;  // (title, category) in this check, for the toasts
        // The game's starting point (a new game, a save loaded): see the comment above.
        bool base_started = false;
        std::chrono::steady_clock::time_point base_until{};
        std::set<uint16_t> base_flags;
        int last_level = -1, last_party = -1;
        uint32_t last_gold = 0;
        struct Toast { std::string head, title, medal; };
        std::deque<Toast> toasts;
        bool toast_on = false;
        std::chrono::steady_clock::time_point toast_start{};
        std::chrono::steady_clock::time_point next_check{};
    } ach;

    // On unless AIDYN_ACHIEVEMENTS=0 (nothing tracked, saved or shown then).
    bool ach_enabled() {
        static const bool on = [] { const char* v = std::getenv("AIDYN_ACHIEVEMENTS"); return v == nullptr || *v == '\0' || *v != '0'; }();
        return on;
    }
    bool ach_log() {
        static const bool on = std::getenv("AIDYN_ACH_LOG") != nullptr;
        return on;
    }
    std::filesystem::path ach_path() { return save_dir / ("achievements-" + save_stem + ".txt"); }

    void ach_load() {
        if (ach.loaded || save_dir.empty()) return;
        ach.loaded = true;
        std::ifstream in(ach_path());
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind("fights_won ", 0) == 0) ach.fights_won = std::atoi(line.c_str() + 11);
            else if (line.rfind("unlocked ", 0) == 0) {
                const std::string rest = line.substr(9);
                const size_t sp = rest.find(' ');
                ach.unlocked[rest.substr(0, sp)] = sp == std::string::npos ? "" : rest.substr(sp + 1);
            }
        }
    }
    void ach_save() {
        std::error_code ec;
        std::filesystem::create_directories(save_dir, ec);
        const std::filesystem::path tmp = ach_path().string() + ".tmp";
        {
            std::ofstream out(tmp, std::ios::trunc);
            out << "# Aidyn ReChronicled achievements (" << save_stem << ")\n";
            out << "fights_won " << ach.fights_won << "\n";
            for (const auto& [id, when] : ach.unlocked) out << "unlocked " << id << " " << when << "\n";
        }
        std::filesystem::rename(tmp, ach_path(), ec);
    }
    void ach_unlock(const std::string& id) {
        if (ach.unlocked.count(id)) return;
        char when[32];
        const std::time_t t = std::time(nullptr);
        std::strftime(when, sizeof when, "%Y-%m-%d %H:%M", std::localtime(&t));
        ach.unlocked[id] = when;
        if (id == "story_named") {  // the ending: the fair play rules kept all game
            static const char* kFair[8] = { "fair_healer", "fair_trade", "fair_alchemy", "fair_keen_eye", "fair_chests",
                                            "fair_stay_won", "fair_shops", "fair_fixed_loot" };
            for (int i = 0; i < 8; i++) {
                if (fair_rule_kept(i)) ach_unlock(kFair[i]);
            }
        }
        for (const Achievement& a : achievements()) {
            if (a.id == id) ach.earned.push_back({ a.title, (int)ach_cat(a.id) });
        }
        if (ach_log()) {
            fprintf(stdout, "Achievement: %s\n", id.c_str());
            fflush(stdout);
        }
    }
    bool flag_set(uint8_t* rdram, recomp_context* ctx, uint16_t f) {
        return (call_game(rdram, ctx, getEventFlag, f) & 0xFF) != 0;
    }
}

void ach_loaded_save() {
    if (!ach_enabled()) return;
    ach.base_started = false;  // what the save holds is its starting point, not earned
    ach.in_fight = false;
    ach.brewed = false;
}

// WidgetPotionCraft::AFunc after Party::CraftPotion (v0: the potion made, 0 for none): Brewer.
extern "C" void aidyn_potion_brewed(uint8_t* rdram, recomp_context* ctx) {
    if (ach_enabled() && (uint32_t)ctx->r2 != 0) ach.brewed = true;
}

namespace {
    // The game's cheat codes (typed as a name) were used in this game: !cheater (experience), !bingo (gold), !slashing
    // and !darkside (weapons). No achievement is earned in it then.
    bool ach_cheated(uint8_t* rdram, recomp_context* ctx) {
        return flag_set(rdram, ctx, 3693) || flag_set(rdram, ctx, 3694) || flag_set(rdram, ctx, 3673) || flag_set(rdram, ctx, 3675);
    }
}

// Entity::DamageToLevel's entry (a0 the character, a1 the damage): a hit on a party member in a fight spoils Flawless.
extern "C" void aidyn_ach_damage(uint8_t* rdram, recomp_context* ctx) {
    if (!ach_enabled() || !ach.in_fight || (int16_t)ctx->r5 <= 0) return;
    const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
    for (int i = 0; heap_pointer(party) && i < 4; i++) {
        if (MEM_W(4 * i, party) == ctx->r4) ach.fight_hit = true;
    }
}

// Once a frame (Graphics::EndList): the fight events every frame, the flags once a second, the notices when quiet.
void achievements_tick(uint8_t* rdram, recomp_context* ctx) {
    if (!ach_enabled()) return;
    const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
    const uint32_t a = MEM_BU(0, kTrekState), b = MEM_BU(0, kGameStateB);
    const bool playing = heap_pointer(party) && !heap_pointer(MEM_W(0, kTitleScreen)) && a != 0 && a != 15;
    if (heap_pointer(MEM_W(0, kTitleScreen))) ach.base_started = false;  // at the title: the next game starts afresh
    if (!playing) {
        ach.last_a = a;
        return;
    }
    ach_load();
    if (a == 1 && b != 0) ach.last_walk_b = b;
    // the fight: its start, a flight, its end
    if (a == 2 && !ach.in_fight) {
        const gpr combat = MEM_W(0, kCombatP);
        ach.in_fight = true;
        ach.fight_hit = ach.fight_fled = false;
        ach.fight_from_camp = ach.last_walk_b == 17;  // camping (gameStateB 17) when the fight began: an ambush
        ach.fight_full = MEM_BU(0x24, party) >= 4;     // Party::PartySize
        ach.fight_enemies = heap_pointer(combat) ? MEM_BU(kEntCount, combat) - MEM_BU(kPartyCount, combat) : 0;
    }
    if (ach.in_fight && (a == 2 || a == 3) && MEM_BU(0, (gpr)(int32_t)0x800D9454) == 20) ach.fight_fled = true;
    if (ach.in_fight && a != 2 && a != 3) {
        ach.in_fight = false;
        if (ach_cheated(rdram, ctx)) {
            // nothing counts
        } else if (a == 6) {  // after a fight: won
            ach.fights_won++;
            if (ach.fights_won >= 100) ach_unlock("seasoned");
            if (ach.fight_full && ach.fight_enemies >= 4 && !ach.fight_hit) ach_unlock("flawless");
            if (ach.fight_from_camp) ach_unlock("night_watch");
        }
        if (ach.fight_fled && !ach_cheated(rdram, ctx)) ach_unlock("discretion");
        ach_save();
    }
    ach.last_a = a;
    // the flags and the counts, once a second
    const auto now = std::chrono::steady_clock::now();
    if (now >= ach.next_check) {
        ach.next_check = now + std::chrono::seconds(1);
        if (!ach.base_started) {  // a game just began (or a save loaded): its first 3 seconds are its starting point
            ach.base_started = true;
            ach.base_until = now + std::chrono::seconds(3);
            ach.base_flags.clear();
            ach.last_level = ach.last_party = -1;
            ach.last_gold = 0;
            // developers: AIDYN_SET_FLAGS=f,f sets those event flags as a game begins (a cheat code's, to see the gate)
            if (const char* fl = std::getenv("AIDYN_SET_FLAGS")) {
                std::stringstream ids(fl);
                std::string id;
                while (std::getline(ids, id, ',')) call_game(rdram, ctx, setEventFlag, (uint32_t)std::atoi(id.c_str()), 1);
            }
        }
        const bool settling = now < ach.base_until;
        if (ach_cheated(rdram, ctx)) {
            ach.brewed = false;
        } else {
            const int party_size = MEM_BU(0x24, party);
            const uint32_t gold = (uint32_t)MEM_W(0x14, party);
            int top_level = 0;
            for (int i = 0; i < 4; i++) {
                const gpr sheet = MEM_W(4 * i, party);
                const gpr stats = heap_pointer(sheet) ? MEM_W(0x18, sheet) : 0;
                if (heap_pointer(stats)) {
                    top_level = std::max(top_level, (int)(int8_t)(call_game(rdram, ctx, CharStats__getBase, (uint32_t)stats, 6) & 0xFF));
                }
            }
            if (settling) {  // what the game starts with isn't earned
                for (const Achievement& x : achievements()) {
                    for (uint16_t f : x.flags) {
                        if (flag_set(rdram, ctx, f)) ach.base_flags.insert(f);
                    }
                }
            } else {
                for (const Achievement& x : achievements()) {
                    if (x.kind == kAchCount || ach.unlocked.count(x.id)) continue;
                    bool all = true, fresh = false;
                    for (uint16_t f : x.flags) {
                        const bool on = flag_set(rdram, ctx, f);
                        all = all && on;
                        fresh = fresh || (on && !ach.base_flags.count(f));  // came on during play
                    }
                    if (x.kind == kAchAll ? (all && fresh) : fresh) ach_unlock(x.id);
                }
                const auto crossed = [](int last, int now_value, int threshold) { return last >= 0 && last < threshold && now_value >= threshold; };
                if (crossed(ach.last_party, party_size, 4)) ach_unlock("full_party");
                if (ach.last_gold < 10000 && gold >= 10000) ach_unlock("treasure_hoard");
                if (crossed(ach.last_level, top_level, 10)) ach_unlock("veteran");
                if (crossed(ach.last_level, top_level, 20)) ach_unlock("legend");
                if (ach.brewed) ach_unlock("brewer");
                ach.brewed = false;
                int joined = 0;
                for (const Achievement& x : achievements()) joined += std::string(x.id).rfind("join_", 0) == 0 && ach.unlocked.count(x.id);
                if (joined >= 13) ach_unlock("every_companion");
                // developers: AIDYN_ACH_FORCE=id,id unlocks those once, to see their toasts and the list
                static bool forced = false;
                if (!forced) {
                    forced = true;
                    const char* f = std::getenv("AIDYN_ACH_FORCE");
                    std::stringstream ids(f != nullptr ? f : "");
                    std::string id;
                    while (std::getline(ids, id, ',')) ach_unlock(id);
                }
            }
            ach.last_party = party_size;
            ach.last_gold = gold;
            ach.last_level = top_level;
        }
        if (!ach.earned.empty()) {
            ach_save();
            for (const auto& [title, cat] : ach.earned) ach.toasts.push_back({ "Achievement unlocked", title, kCatMedals[cat] });
            ach.earned.clear();
        }
    }
    // one toast at a time, started while walking about (ach_toast draws it)
    if (!ach.toast_on && !ach.toasts.empty() && a == 1) {
        ach.toast_on = true;
        ach.toast_start = std::chrono::steady_clock::now();
        if (ach_log()) {
            fprintf(stdout, "Achievement toast: %s / %s\n", ach.toasts.front().head.c_str(), ach.toasts.front().title.c_str());
            fflush(stdout);
        }
    }
}

// Graphics::EndList: the notice, centred at the top, fading out over its last half second (not while Menu is held:
// the pause menu keeps a picture of the screen).
gpr draw_save_notice(uint8_t* rdram, recomp_context* ctx, gpr g) {
    quit_tick(rdram);
    watch_tick(rdram);
    achievements_tick(rdram, ctx);
    bestiary_tick(rdram, ctx);
    fair_fix_stats(rdram, ctx);
    better_shops_tick(rdram);
    g = ach_toast(rdram, ctx, g);
    const gpr font = MEM_W(0, kFontPtr);
    const auto now = std::chrono::steady_clock::now();
    if (notice_text.empty() || now >= notice_until || !heap_pointer(font) || aidyn::input::start_held()) {
        return g;
    }
    const double left = std::chrono::duration<double>(notice_until - now).count();
    const uint32_t alpha = (uint32_t)std::lround(255.0 * std::min(1.0, left / 0.5));
    constexpr float kY = 9.0f, kScale = 0.8f;
    put_text(rdram, notice_text);
    const float width = (float)(int32_t)call_game(rdram, ctx, Font__GetWidthScaled, (uint32_t)font, (uint32_t)kLogText,
                                                  f32_bits(kScale));
    const float x = 160.0f - width / 2.0f;
    g = hud_begin(rdram, g, false);
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    const FontState st = font_save(rdram, font);
    call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
    for (int pass = 0; pass < 2; pass++) {
        GfxCommand a[2];
        const int d = pass == 0 ? 2 : 0;  // the shadow: the same text a little down and right
        const int off = -160 * 4;          // CENTER adds half the frame width to x
        gEXSetRectAlign(&a[0], G_EX_ORIGIN_CENTER, G_EX_ORIGIN_CENTER, off + d, d, off + d, d);
        g = put_cmds(rdram, g, a, 2);
        MEM_W(0x1C, font) = (int32_t)(pass == 0 ? (alpha * 7 / 8) : (0xF2E6C800u | alpha));  // ivory, as the page words
        put_text(rdram, notice_text);
        MEM_W(0, kLogGfx) = (int32_t)g;
        call_game_stack(rdram, ctx, func_800AA6E8, (uint32_t)font, (uint32_t)kLogGfx, (uint32_t)kLogText,
                        (uint32_t)(int)x, { (uint32_t)(int)kY, f32_bits(kScale), f32_bits(kScale) });
        g = (gpr)(int32_t)MEM_W(0, kLogGfx);
    }
    font_restore(rdram, font, st);
    g = hud_end(rdram, g);
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}
// ---- Walk speed ----
// settings.json graphics.walk_speed (the ReChronicled page): the party walks faster in the field. The game moves a
// character by its walk or run cycle itself: ProcessPlayers steps each one's animation once per game tick, moving it
// forward by what the cycle's root moves that step (playerData's borg7, +0x2C), so there is no speed to change. For
// Alaron (the party's leader, the only one shown) walking or running (ani_type +0x14: 2, 3; not sneaking) while
// walking about (gameStateA 1, gameStateB 3), the loop is given walk_speed times the frame's ticks (fp), the fraction
// carried to the next frame, and fp put back after it: legs and pace quicken together, as with fast-forward, and
// nothing else does (the day's clock, the monsters, the camera). aidyn.us.toml hooks the loop's start (0x800130E4,
// s1 the character) and its end (0x8001343C).
namespace {
    int walk_saved_ticks = -1;
    double walk_carry = 0.0;
}

extern "C" void aidyn_walk_steps(uint8_t* rdram, recomp_context* ctx) {
    walk_saved_ticks = -1;
    const double k = aidyn::settings::graphics().walk_speed;
    const gpr p = ctx->r17;
    const int ticks = (int)(int32_t)ctx->r30, type = MEM_H(0x14, p);
    if (k <= 1.0 || ticks <= 0 || p != MEM_W(0, kPlayer) || MEM_BU(0, kTrekState) != 1 || MEM_BU(0, kGameStateB) != 3 ||
        (type != 2 && type != 3)) {
        return;
    }
    walk_carry += (k - 1.0) * ticks;
    const int extra = (int)walk_carry;
    walk_carry -= extra;
    if (extra > 0) {
        walk_saved_ticks = ticks;
        ctx->r30 = (gpr)(ticks + extra);
    }
}

extern "C" void aidyn_walk_steps_end(uint8_t* rdram, recomp_context* ctx) {
    if (walk_saved_ticks >= 0) {
        ctx->r30 = (gpr)walk_saved_ticks;
        walk_saved_ticks = -1;
    }
}

// ---- Controls page (#44) ----
// The pause menu's ReChronicled page ends with Controls (and the title menu has an entry for it): one row for each
// action with its two bindings (a key, a mouse button or a wheel step; src/main/controls.cpp), then the mouse's rows
// (look on / off, sensitivity, tilt inverted) and Reset to defaults. Up / down choose a row, left / right a binding of
// it, A listens for the next key, mouse button or wheel step (Esc, or the pad's B, cancels), Y clears the binding, B or
// Start goes back. A binding used by another action moves to this one. The words are the game's own letters printed
// at runtime (print_text): this is the first version, with plain text where the cards will have key pictures.
namespace {
    using aidyn::controls::Action;

    struct CtlRow {
        enum Kind { kBinding, kMouseLook, kSensitivity, kInvertTilt, kReset } kind;
        Action action = aidyn::controls::kA;
    };

    const std::vector<CtlRow>& ctl_rows() {
        static const std::vector<CtlRow> rows = [] {
            using namespace aidyn::controls;
            std::vector<CtlRow> r;
            for (Action a : { kMoveUp, kMoveDown, kMoveLeft, kMoveRight, kA, kB, kX, kY, kView, kLT, kRT, kLB, kRB, kMenu,
                              kCamUp, kCamDown, kCamLeft, kCamRight, kCamReset, kDpadUp, kDpadDown, kDpadLeft,
                              kDpadRight, kFastForward }) {
                r.push_back({ CtlRow::kBinding, a });
            }
            r.push_back({ CtlRow::kMouseLook });
            r.push_back({ CtlRow::kSensitivity });
            r.push_back({ CtlRow::kInvertTilt });
            r.push_back({ CtlRow::kReset });
            return r;
        }();
        return rows;
    }

    constexpr float kSensitivities[] = { 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f };
    constexpr int kCtlVisible = 12;
    constexpr float kCtlRowStep = 9.6f, kCtlScale = 0.6f;

    struct CtlPage {
        int row = 0, slot = 0, top = 0;
        bool listening = false;
        bool wait_release = false;  // after a binding: the click or key that made it isn't an action
        bool confirm_reset = false;
        std::string note;
        int note_frames = 0;
    } ctl;

    float ctl_width(uint8_t* rdram, recomp_context* ctx, gpr font, const std::string& text, float scale) {
        float w = 0.0f;
        for (char c : text) w += letter_advance(rdram, ctx, font, c, scale);
        return w;
    }

    // Text in the game's letters at (x, y) in the menu's units; right: x is its right end.
    gpr ctl_text(uint8_t* rdram, recomp_context* ctx, gpr g, const std::string& text, float x, float y, float scale,
                 uint32_t rgb, int alpha, bool right = false, bool centre = false) {
        const gpr font = MEM_W(0, kFontPtr);
        if (!heap_pointer(font) || text.empty()) return g;
        const FontState st = font_save(rdram, font);
        call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
        MEM_W(0x1C, font) = (int32_t)(rgb << 8 | (uint32_t)std::clamp(alpha, 0, 255));
        const float w = ctl_width(rdram, ctx, font, text, scale);
        print_text(rdram, ctx, font, g, text, right ? x - w : centre ? x - w / 2.0f : x, y, scale);
        font_restore(rdram, font, st);
        return g;
    }

    // Text's width as ctl_text draws it: in the main face, whichever face the font is on now.
    float main_width(uint8_t* rdram, recomp_context* ctx, const std::string& text, float scale) {
        const gpr font = MEM_W(0, kFontPtr);
        if (!heap_pointer(font) || text.empty()) return 0.0f;
        const FontState st = font_save(rdram, font);
        call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
        const float w = ctl_width(rdram, ctx, font, text, scale);
        font_restore(rdram, font, st);
        return w;
    }

    gpr ctl_state(uint8_t* rdram, recomp_context* ctx, gpr g) {
        return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                       MEM_HU(kVres1, (gpr)gGfxManager));
    }

    void ctl_note(const std::string& text) {
        ctl.note = text;
        ctl.note_frames = 180;
    }

    std::string ctl_label(const CtlRow& r) {
        switch (r.kind) {
        case CtlRow::kBinding: {
            // The actions are named after the Xbox pad's buttons ("LT  Sneak, end turn"); while a pad of another kind is in use its names
            // stand in, so the row says which of its buttons the key stands for.
            std::string label = aidyn::controls::info(r.action).label;
            const size_t gap = label.find("  ");
            if (gap != std::string::npos) label = pad_name(label.substr(0, gap).c_str()) + label.substr(gap);
            return label;
        }
        case CtlRow::kMouseLook: return "Mouse look";
        case CtlRow::kSensitivity: return "Mouse sensitivity";
        case CtlRow::kInvertTilt: return "Mouse tilt inverted";
        default: return "Reset to defaults";
        }
    }

    int ctl_sens_index() {
        const float s = aidyn::controls::mouse_sensitivity();
        int best = 0;
        for (int i = 0; i < (int)std::size(kSensitivities); i++) {
            if (std::fabs(kSensitivities[i] - s) < std::fabs(kSensitivities[best] - s)) best = i;
        }
        return best;
    }

    std::string ctl_value(const CtlRow& r) {
        char buf[16];
        switch (r.kind) {
        case CtlRow::kMouseLook: return aidyn::controls::mouse_look() ? "On" : "Off";
        case CtlRow::kSensitivity:
            std::snprintf(buf, sizeof buf, "%.2gx", aidyn::controls::mouse_sensitivity());
            return buf;
        case CtlRow::kInvertTilt: return aidyn::controls::mouse_invert_y() ? "On" : "Off";
        case CtlRow::kReset: return ctl.confirm_reset ? "A again to reset" : "";
        default: return "";
        }
    }

    // A / left / right on a row that isn't a binding.
    void ctl_change(const CtlRow& r, int step) {
        switch (r.kind) {
        case CtlRow::kMouseLook: aidyn::controls::set_mouse_look(!aidyn::controls::mouse_look()); break;
        case CtlRow::kSensitivity: {
            const int n = (int)std::size(kSensitivities);
            aidyn::controls::set_mouse_sensitivity(kSensitivities[std::clamp(ctl_sens_index() + step, 0, n - 1)]);
            break;
        }
        case CtlRow::kInvertTilt: aidyn::controls::set_mouse_invert_y(!aidyn::controls::mouse_invert_y()); break;
        default: break;
        }
    }

    void ctl_stop_listening() {
        ctl.listening = false;
        aidyn::controls::listen(false);
    }
}

namespace {
    // Where the page is shown: the pause menu's parchment (red-brown letters, the page fading the list under it) or
    // the title screen (ivory letters on the title panel).
    struct CtlHost {
        bool title;
        int fade;
        bool closing;
        int pulse;
        gpr list;  // the pause menu's list to fade (0: the title)
    };

    uint32_t ctl_highlight(const CtlHost& h) {
        if (!h.title) return rc_highlight();
        const int k = h.pulse % 40;
        const float t = (k < 20 ? k : 40 - k) / 20.0f;  // gold to white and back
        const uint32_t r = 0xE8 + (uint32_t)((0xFF - 0xE8) * t), g = 0xB8 + (uint32_t)((0xFF - 0xB8) * t), b = 0x50 + (uint32_t)((0xFF - 0x50) * t);
        return r << 16 | g << 8 | b;
    }

    std::string keys_of(aidyn::controls::Action a, bool all);  // "Keys on the prompts", below

    // One frame of the page: its input, its fade and its drawing. Returns true once it is closed (and input given back).
    bool controls_frame(uint8_t* rdram, recomp_context* ctx, gpr& g, CtlHost& h, uint32_t b, uint32_t pressed, uint32_t act) {
        const std::vector<CtlRow>& rows = ctl_rows();
        const int n = (int)rows.size();
        ctl.row = std::clamp(ctl.row, 0, n - 1);
        const bool ready = !h.closing && h.fade == 255;
        if (ready && !ctl.listening) {  // the pointer: its row, and on a binding row its column (first or second key)
            static uint32_t seen = 0;
            const float pleft = h.title ? 54.0f : kRowsLeft, pright = h.title ? 266.0f : kRowsRight;
            const float ptop = (h.title ? 52.0f : kRowsTop) - 2.0f, pcol1 = h.title ? 212.0f : 230.0f;
            const PointerPick p = pointer_pick(ptop, kCtlRowStep, std::min(kCtlVisible, n - ctl.top), pleft - 8.0f, pright + 4.0f, seen);
            if (p.row >= 0) {
                const int r = ctl.top + p.row;
                const int slot = (rows[r].kind == CtlRow::kBinding && p.x >= pcol1 - 4.0f) ? 1 : 0;
                if (r != ctl.row || slot != ctl.slot) {
                    ctl.row = r;
                    ctl.slot = slot;
                    ctl.confirm_reset = false;
                    rc_sound(rdram, ctx, 0x73B, 30);
                }
            }
        }
        if (ctl.wait_release) {
            if (b == 0) ctl.wait_release = false;
        } else if (ready && ctl.listening) {
            aidyn::controls::Input in;
            if (aidyn::input::pad_b_held() && (pressed & 0x4000)) {
                ctl_stop_listening();  // the pad's B
                ctl.wait_release = true;
            } else if (aidyn::controls::take_pressed(&in)) {
                ctl_stop_listening();
                ctl.wait_release = true;  // the key or click that bound it isn't an action
                if (aidyn::controls::is_escape(in)) {
                    ctl_note("Cancelled");
                } else if (aidyn::controls::reserved(in)) {
                    ctl_note(aidyn::controls::input_name(in) + " is the game's own key");
                } else {
                    const int from = aidyn::controls::set_binding(rows[ctl.row].action, ctl.slot, in);
                    ctl_note(aidyn::controls::input_name(in) +
                             (from >= 0 && from != rows[ctl.row].action
                                  ? " moved here from " + std::string(aidyn::controls::info((Action)from).label) : " bound"));
                    rc_sound(rdram, ctx, 0x740, 60);
                }
            }
        } else if (ready) {
            if (act & 0x0800) { ctl.row = (ctl.row + n - 1) % n; ctl.confirm_reset = false; rc_sound(rdram, ctx, 0x73B, 30); }
            if (act & 0x0400) { ctl.row = (ctl.row + 1) % n; ctl.confirm_reset = false; rc_sound(rdram, ctx, 0x73B, 30); }
            const CtlRow& cur = rows[ctl.row];
            if (cur.kind == CtlRow::kBinding) {
                if (pressed & 0x0200) { ctl.slot = 0; rc_sound(rdram, ctx, 0x73B, 30); }
                if (pressed & 0x0100) { ctl.slot = 1; rc_sound(rdram, ctx, 0x73B, 30); }
                if (pressed & 0x8000) {
                    ctl.listening = true;
                    aidyn::controls::listen(true);
                    ctl_note("");
                }
                if (pressed & 0x0008) {  // Y: clear
                    if (!aidyn::controls::binding(cur.action, ctl.slot).empty()) {
                        aidyn::controls::clear_binding(cur.action, ctl.slot);
                        ctl_note("Cleared");
                        rc_sound(rdram, ctx, 0x740, 60);
                    }
                }
            } else if (cur.kind == CtlRow::kReset) {
                if (pressed & 0x8000) {
                    if (ctl.confirm_reset) {
                        aidyn::controls::reset_defaults();
                        ctl.confirm_reset = false;
                        ctl_note("Back to the defaults");
                    } else {
                        ctl.confirm_reset = true;
                    }
                    rc_sound(rdram, ctx, 0x740, 60);
                }
            } else {
                if (pressed & 0x8000) { ctl_change(cur, 1); rc_sound(rdram, ctx, 0x740, 60); }
                else if (act & 0x0300) { ctl_change(cur, (act & 0x0200) ? -1 : 1); rc_sound(rdram, ctx, 0x740, 60); }
            }
            if (pressed & (0x4000 | 0x1000)) {  // B, Start: back
                h.closing = true;
                rc_sound(rdram, ctx, 0x741, 60);
            }
        }
        if (ctl.row < ctl.top) ctl.top = ctl.row;
        if (ctl.row >= ctl.top + kCtlVisible) ctl.top = ctl.row - kCtlVisible + 1;
        if (ctl.note_frames > 0) ctl.note_frames--;

        h.fade = std::clamp(h.fade + (h.closing ? -60 : 60), 0, 255);
        if (h.list != 0) call_game(rdram, ctx, Utilities__SetAlpha, (uint32_t)h.list, (uint32_t)(255 - h.fade));
        if (h.closing && h.fade == 0) {
            if (b == 0) {
                if (ctl.listening) ctl_stop_listening();
                return true;
            }
            return false;
        }
        h.pulse++;
        // Where things go.
        const float left = h.title ? 54.0f : kRowsLeft, right = h.title ? 266.0f : kRowsRight, top = h.title ? 58.0f : kRowsTop;
        const float col0 = h.title ? 152.0f : 168.0f, col1 = h.title ? 212.0f : 230.0f;
        const uint32_t ink_normal = h.title ? 0xF2E6C8 : kMenuInk, ink_empty = h.title ? 0x8C8470 : 0xA09090;
        const float centre = (left + right) / 2.0f;
        if (h.title) {
            g = title_panel(rdram, ctx, g, 40.0f, 20.0f, 280.0f, 200.0f, (uint32_t)h.fade);  // room for 12 rows and the hint
        }
        g = ctl_state(rdram, ctx, g);
        g = ctl_text(rdram, ctx, g, "Controls", centre, h.title ? kPanelTitleY : top - 30.0f, h.title ? 0.9f : 1.0f,
                     h.title ? 0xE8C060 : kMenuInk, h.fade, false, true);
        for (int i = 0; i < kCtlVisible && ctl.top + i < n; i++) {
            const int k = ctl.top + i;
            const CtlRow& r = rows[k];
            const float y = top - 2.0f + kCtlRowStep * i;
            const bool sel = k == ctl.row;
            const uint32_t ink = sel ? ctl_highlight(h) : ink_normal;
            g = ctl_text(rdram, ctx, g, ctl_label(r), left, y, kCtlScale, ink, h.fade);
            if (r.kind == CtlRow::kBinding) {
                for (int sl = 0; sl < aidyn::controls::kSlots; sl++) {
                    const aidyn::controls::Input in = aidyn::controls::binding(r.action, sl);
                    const bool here = sel && sl == ctl.slot;
                    const std::string text = (here && ctl.listening) ? "press a key" : aidyn::controls::input_name(in);
                    g = ctl_text(rdram, ctx, g, text, sl == 0 ? col0 : col1, y, kCtlScale,
                                 here ? ctl_highlight(h) : (in.empty() ? ink_empty : ink_normal), h.fade);
                }
            } else {
                g = ctl_text(rdram, ctx, g, ctl_value(r), right, y, kCtlScale, ink, h.fade, true);
            }
        }
        const float hint_y = top - 2.0f + kCtlRowStep * kCtlVisible + 3.0f;
        // The keys that do it while the keyboard or mouse is in use (the pad's buttons otherwise).
        const bool kb = aidyn::input::keyboard_last();
        const std::string a_key = kb ? keys_of(aidyn::controls::kA, false) : pad_name("A"), y_key = kb ? keys_of(aidyn::controls::kY, false) : pad_name("Y"),
                          b_key = kb ? keys_of(aidyn::controls::kB, false) : pad_name("B");
        const std::string hint = ctl.listening ? "Press a key, a mouse button or the wheel (Esc: cancel)"
                                 : ctl.note_frames > 0 && !ctl.note.empty() ? ctl.note
                                 : rows[ctl.row].kind == CtlRow::kBinding ? a_key + ": bind   " + y_key + ": clear   " + b_key + ": back"
                                                                          : a_key + " / left / right: change   " + b_key + ": back";
        g = ctl_text(rdram, ctx, g, hint, centre, hint_y, kCtlScale, ink_normal, h.fade, false, true);
        if (!kb) {  // a pad is in use: these are the keyboard's and the mouse's; its own buttons can't be changed
            g = ctl_text(rdram, ctx, g, "Keyboard and mouse controls. The pad's buttons are fixed.", centre, hint_y + 6.0f, kCtlScale * 0.85f, ink_empty, h.fade, false, true);
        }
        g = ctl_text(rdram, ctx, g, std::to_string(ctl.row + 1) + " / " + std::to_string(n), right, h.title ? kPanelTitleY + 2.0f : top - 30.0f,
                     0.55f, ink_normal, h.fade, true);
        return false;
    }

    // The title screen's host.
    struct TitleControls {
        bool open = false, closing = false;
        int fade = 0, pulse = 0, repeat = 0;
        uint32_t held = 0xFFFFFFFF;
    } tc;
}

void controls_open(uint8_t* rdram, recomp_context* ctx) {
    ctl = CtlPage{};
    rc.kind = kRcControls;
    rc.held = 0xFFFFFFFF;  // the A that opened it is still down
    ctl.wait_release = true;
}

gpr controls_page(uint8_t* rdram, recomp_context* ctx, gpr g, uint32_t b, uint32_t pressed, uint32_t act) {
    CtlHost h{ false, rc.fade, rc.closing, rc.pulse, rc.list };
    const bool done = controls_frame(rdram, ctx, g, h, b, pressed, act);
    rc.fade = h.fade;
    rc.closing = h.closing;
    rc.pulse = h.pulse;
    if (done) rc_end();
    return g;
}

// The title menu's Controls entry (aidyn_title_choice): the page over the title screen.
void title_controls_open(uint8_t* rdram, recomp_context* ctx) {
    ctl = CtlPage{};
    ctl.wait_release = true;
    tc = TitleControls{};
    tc.open = true;
    aidyn::input::set_capture(true);
}

gpr title_controls_page(uint8_t* rdram, recomp_context* ctx, gpr g) {
    if (!tc.open) return g;
    if (!heap_pointer(MEM_W(0, kTitleScreen))) {  // the title is gone (a version switch, a game starting)
        if (ctl.listening) ctl_stop_listening();
        tc = TitleControls{};
        aidyn::input::set_capture(false);
        return g;
    }
    uint32_t b = 0;
    float sx = 0.0f, sy = 0.0f;
    aidyn::input::captured(&b, &sx, &sy);
    if (sy > 0.5f) b |= 0x0800;
    if (sy < -0.5f) b |= 0x0400;
    if (sx < -0.5f) b |= 0x0200;
    if (sx > 0.5f) b |= 0x0100;
    const uint32_t pressed = tc.held == 0xFFFFFFFF ? 0 : (b & ~tc.held);
    tc.held = (tc.held == 0xFFFFFFFF && (b & 0x8000)) ? 0xFFFFFFFF : b;
    const uint32_t dirs = b & 0x0F00;
    tc.repeat = dirs != 0 ? tc.repeat + 1 : 0;
    const uint32_t act = pressed | ((tc.repeat > 24 && tc.repeat % 6 == 0) ? dirs : 0);
    CtlHost h{ true, tc.fade, tc.closing, tc.pulse, 0 };
    const bool done = controls_frame(rdram, ctx, g, h, b, pressed, act);
    tc.fade = h.fade;
    tc.closing = h.closing;
    tc.pulse = h.pulse;
    if (done) {
        tc = TitleControls{};
        aidyn::input::set_capture(false);
    }
    return g;
}

// ---- Updates ----
// The title menu's Updates (release builds only; src/main/updater.cpp does the work): a panel over the title screen
// with what the updater knows (looking, up to date, a newer release and its notes, the download's progress, ready),
// the rows that act on it (Update, Stop, Restart now, Check again; the release page where this computer can't
// download: no curl, or a release without a signed manifest), Check at start and Test builds (settings.json updates),
// and Undo update while the last update's old files are kept. LB / RB scroll the notes. On the title card itself a line
// at the top says when a newer release is out (and, once, "Updated to ..." after an update).
namespace {
    struct TitleUpdates {
        bool open = false, closing = false, confirm_undo = false;
        int fade = 0, pulse = 0, repeat = 0, row = 0, scroll = 0;
        uint32_t held = 0xFFFFFFFF;
        std::string wrapped_for;          // the notes the lines were wrapped from
        std::vector<std::string> lines;   // the notes, wrapped to the panel
    } tu;
    std::string tu_note;  // "Updated to ..." (shown for a while on the title)
    int tu_note_frames = 0;

    enum class UpdRow { Action, CheckAtStart, TestBuilds, Undo };

    // The notes in the game's letters: plain ASCII (the font has no others), common punctuation spelled out.
    std::string ascii_only(const std::string& s) {
        std::string out;
        for (size_t i = 0; i < s.size(); i++) {
            const unsigned char c = (unsigned char)s[i];
            if (c < 0x80) { out += (char)c; continue; }
            const std::string rest = s.substr(i, 3);
            if (rest == "\xE2\x80\x94" || rest == "\xE2\x80\x93") { out += "-"; i += 2; }
            else if (rest == "\xE2\x80\x99" || rest == "\xE2\x80\x98") { out += "'"; i += 2; }
            else if (rest == "\xE2\x80\x9C" || rest == "\xE2\x80\x9D") { out += "\""; i += 2; }
            else if (rest == "\xE2\x86\x92") { out += "->"; i += 2; }
            else if (rest == "\xE2\x80\xA6") { out += "..."; i += 2; }
            else if (c == 0xC3 && i + 1 < s.size() && (unsigned char)s[i + 1] == 0x97) { out += "x"; i += 1; }
            else { while (i + 1 < s.size() && ((unsigned char)s[i + 1] & 0xC0) == 0x80) i++; }
        }
        return out;
    }

    std::vector<std::string> wrap_lines(uint8_t* rdram, recomp_context* ctx, const std::string& text, float width, float scale) {
        std::vector<std::string> out;
        const gpr font = MEM_W(0, kFontPtr);
        if (!heap_pointer(font)) return out;
        // The same text wraps the same way while the letters' widths stay (HD or the game's own, apply_font_widths): the pages that try
        // several sizes each frame (#85: the Bestiary, the cards) ask again and again, and each letter measured is a call into the game.
        static std::map<std::string, std::vector<std::string>> wrapped;
        char head[48];
        std::snprintf(head, sizeof head, "%d|%.3f|%.3f|", (hd_text() && aidyn::settings::graphics().textures) ? 1 : 0, width, scale);
        const std::string key = head + text;
        if (const auto it = wrapped.find(key); it != wrapped.end()) return it->second;
        if (wrapped.size() > 1024) wrapped.clear();
        // measured in the main face, the one ctl_text draws in (the font can be on the slim face now, whose letters are narrower)
        const FontState st = font_save(rdram, font);
        call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
        std::istringstream in(ascii_only(text));
        std::string para;
        while (std::getline(in, para)) {
            if (para.empty()) { if (!out.empty() && !out.back().empty()) out.push_back(""); continue; }
            const bool bullet = para.rfind("- ", 0) == 0;
            std::istringstream words(para);
            std::string word, line;
            while (words >> word) {
                const std::string tryline = line.empty() ? word : line + " " + word;
                if (!line.empty() && ctl_width(rdram, ctx, font, tryline, scale) > width) {
                    out.push_back(line);
                    line = (bullet ? "  " : "") + word;
                } else {
                    line = tryline;
                }
            }
            if (!line.empty()) out.push_back(line);
        }
        font_restore(rdram, font, st);
        while (!out.empty() && out.back().empty()) out.pop_back();
        wrapped[key] = out;
        return out;
    }

    std::string mb(uint64_t bytes) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.1f MB", bytes / 1048576.0);
        return buf;
    }

    std::vector<UpdRow> upd_rows(const aidyn::updater::Status& s) {
        std::vector<UpdRow> r = { UpdRow::Action, UpdRow::CheckAtStart, UpdRow::TestBuilds };
        if (!s.undo_to.empty() && s.phase != aidyn::updater::Phase::Downloading) r.push_back(UpdRow::Undo);
        return r;
    }

    std::string action_label(const aidyn::updater::Status& s) {
        using P = aidyn::updater::Phase;
        switch (s.phase) {
        case P::Available: return s.can_download ? "Update to " + s.latest : "Open the release page";
        case P::Downloading: return "Stop the download";
        case P::Ready: return "Restart now";
        case P::Checking: return "Looking...";
        default: return "Check again";
        }
    }

    std::string status_line(const aidyn::updater::Status& s) {
        using P = aidyn::updater::Phase;
        switch (s.phase) {
        case P::Checking: return "Looking for updates...";
        case P::UpToDate: return "This is " + s.current + ", the newest" + (aidyn::settings::updates().test_builds ? "." : " full release.");
        case P::Available: return s.latest + (s.latest_test ? " (a test build)" : "") + " is out. This is " + s.current + ".";
        case P::Downloading:
            if (s.files_total == 0) return "Comparing your files with " + s.latest + "...";
            return "Downloading " + s.latest + ": " + mb(s.done) + " of " + mb(s.total) + " (" +
                   std::to_string(s.files_done) + " of " + std::to_string(s.files_total) + " files)";
        case P::Ready: return s.latest + " is ready: Restart now, or it goes in the next time you start.";
        case P::Failed: return s.error;
        default: return "This is " + s.current + ". Not checked yet.";
        }
    }
}

void title_updates_open(uint8_t* rdram, recomp_context* ctx) {
    tu = TitleUpdates{};
    tu.open = true;
    aidyn::input::set_capture(true);
    const aidyn::updater::Status s = aidyn::updater::status();
    if (s.phase == aidyn::updater::Phase::Off) aidyn::updater::check();  // checking at start is off: look now
}

gpr title_updates_page(uint8_t* rdram, recomp_context* ctx, gpr g) {
    using P = aidyn::updater::Phase;
    const bool title = heap_pointer(MEM_W(0, kTitleScreen));
    // The line on the title card: a newer release, or (for a while) what the last update did.
    if (title && !tu.open) {
        const aidyn::updater::Status s = aidyn::updater::status();
        const std::string done = aidyn::updater::take_just_updated();
        if (!done.empty()) {
            tu_note = done;
            tu_note_frames = 900;  // 15 seconds
        }
        std::string line;
        if (tu_note_frames > 0) {
            tu_note_frames--;
            line = tu_note;
        } else if (s.phase == P::Available) {
            line = "Update " + s.latest + " is out: Updates in the menu";
        } else if (s.phase == P::Ready) {
            line = "Update " + s.latest + " is ready: it goes in at the next start";
        }
        if (!line.empty()) {  // on a panel like the menu's, in "Enhanced by"'s light ivory (spitzdano, 2026-10-30)
            const gpr font = MEM_W(0, kFontPtr);
            const float w = heap_pointer(font) ? ctl_width(rdram, ctx, font, line, 0.6f) : 200.0f;
            g = title_bar(rdram, ctx, g, 160.0f - w / 2.0f - 22.0f, 160.0f + w / 2.0f + 22.0f, 3.0f, 24.0f, 240);
            g = ctl_state(rdram, ctx, g);
            g = ctl_text(rdram, ctx, g, line, 160.0f, 10.5f, 0.6f, 0xEFE6D4, 255, false, true);
        }
    }
    if (!tu.open) return g;
    if (!title) {  // the title is gone (a version switch, a game starting)
        tu = TitleUpdates{};
        aidyn::input::set_capture(false);
        return g;
    }
    const aidyn::updater::Status s = aidyn::updater::status();
    uint32_t b = 0;
    float sx = 0.0f, sy = 0.0f;
    aidyn::input::captured(&b, &sx, &sy);
    if (sy > 0.5f) b |= 0x0800;
    if (sy < -0.5f) b |= 0x0400;
    if (sx < -0.5f) b |= 0x0200;
    if (sx > 0.5f) b |= 0x0100;
    const uint32_t pressed = tu.held == 0xFFFFFFFF ? 0 : (b & ~tu.held);
    tu.held = (tu.held == 0xFFFFFFFF && (b & 0x8000)) ? 0xFFFFFFFF : b;
    const uint32_t dirs = b & 0x0F30;  // the stick and D-pad, LB / RB: repeat while held
    tu.repeat = dirs != 0 ? tu.repeat + 1 : 0;
    const uint32_t act = pressed | ((tu.repeat > 24 && tu.repeat % 6 == 0) ? dirs : 0);
    const std::vector<UpdRow> rows = upd_rows(s);
    const int n = (int)rows.size();
    tu.row = std::clamp(tu.row, 0, n - 1);

    // Where things go (the Controls page's panel).
    const float left = 54.0f, right = 266.0f, centre = 160.0f, scale = 0.55f, step = 8.8f;
    const float status_top = 54.0f, rows_top = 181.0f - 9.6f * n;  // the rows end above the closing bar
    const std::vector<std::string> head = wrap_lines(rdram, ctx, status_line(s), right - left, 0.6f);
    const int head_lines = std::min(2, (int)head.size());
    const float notes_top = status_top + 9.0f * head_lines + 4.0f;
    const int notes_visible = std::max(1, (int)((rows_top - 10.0f - notes_top) / step));
    const bool notes_shown = s.phase == P::Available || s.phase == P::Downloading || s.phase == P::Ready;
    if (notes_shown && tu.wrapped_for != s.notes) {
        tu.lines = wrap_lines(rdram, ctx, s.notes, right - left, scale);
        tu.wrapped_for = s.notes;
        tu.scroll = 0;
    }
    // The notes go by pages (LB / RB): scroll is the page, "Page 1 of 2" says where.
    const int pages = notes_shown ? std::max(1, ((int)tu.lines.size() + notes_visible - 1) / notes_visible) : 1;
    const int max_scroll = pages - 1;

    const bool ready = !tu.closing && tu.fade == 255;
    if (ready) {
        if (act & 0x0800) { tu.row = (tu.row + n - 1) % n; tu.confirm_undo = false; rc_sound(rdram, ctx, 0x73B, 30); }
        if (act & 0x0400) { tu.row = (tu.row + 1) % n; tu.confirm_undo = false; rc_sound(rdram, ctx, 0x73B, 30); }
        if ((pressed & 0x0020) && tu.scroll > 0) { tu.scroll--; rc_sound(rdram, ctx, 0x73B, 30); }                  // LB
        if ((pressed & 0x0010) && tu.scroll < max_scroll) { tu.scroll++; rc_sound(rdram, ctx, 0x73B, 30); }       // RB
        const UpdRow cur = rows[tu.row];
        const bool choose = (pressed & 0x8000) || (cur != UpdRow::Action && cur != UpdRow::Undo && (act & 0x0300));
        if (choose) {
            auto& upd = aidyn::settings::updates_rw();
            switch (cur) {
            case UpdRow::Action:
                switch (s.phase) {
                case P::Available:
                    if (s.can_download) aidyn::updater::download();
                    else aidyn::updater::open_page();
                    break;
                case P::Downloading: aidyn::updater::cancel(); break;
                case P::Ready:
                    aidyn::input::set_capture(false);
                    aidyn::updater::restart_now();  // returns only if it failed (the status says why)
                    aidyn::input::set_capture(true);
                    break;
                case P::Checking: break;
                default: aidyn::updater::check(); break;
                }
                break;
            case UpdRow::CheckAtStart:
                upd.check = !upd.check;
                aidyn::settings::save_bool("updates", "check", upd.check);
                break;
            case UpdRow::TestBuilds:
                upd.test_builds = !upd.test_builds;
                aidyn::settings::save_bool("updates", "test_builds", upd.test_builds);
                if (s.phase != P::Downloading && s.phase != P::Ready) aidyn::updater::check();  // what's offered changes
                break;
            case UpdRow::Undo:
                if (tu.confirm_undo) {
                    aidyn::input::set_capture(false);
                    aidyn::updater::undo_now();  // returns only if it failed
                    aidyn::input::set_capture(true);
                    tu.confirm_undo = false;
                } else {
                    tu.confirm_undo = true;
                }
                break;
            }
            rc_sound(rdram, ctx, 0x740, 60);
        }
        if (pressed & (0x4000 | 0x1000)) {  // B, Start: back (a download goes on)
            tu.closing = true;
            rc_sound(rdram, ctx, 0x741, 60);
        }
    }
    tu.fade = std::clamp(tu.fade + (tu.closing ? -60 : 60), 0, 255);
    if (tu.closing && tu.fade == 0) {
        if (b == 0) {
            tu = TitleUpdates{};
            aidyn::input::set_capture(false);
        }
        return g;
    }
    tu.pulse++;
    const CtlHost h{ true, tu.fade, tu.closing, tu.pulse, 0 };
    const uint32_t ink = 0xF2E6C8, dim = 0x8C8470;
    g = title_panel(rdram, ctx, g, 40.0f, 20.0f, 280.0f, 200.0f, (uint32_t)tu.fade);
    g = ctl_state(rdram, ctx, g);
    g = ctl_text(rdram, ctx, g, "Updates", centre, kPanelTitleY, 0.9f, 0xE8C060, tu.fade, false, true);
    // The status, wrapped to two lines at most.
    for (int i = 0; i < head_lines; i++) {
        g = ctl_text(rdram, ctx, g, head[i], left, status_top + 9.0f * i, 0.6f, s.phase == P::Failed ? 0xE89070 : ink, tu.fade);
    }
    if (notes_shown) {
        const int first_line = tu.scroll * notes_visible;
        for (int i = 0; i < notes_visible && first_line + i < (int)tu.lines.size(); i++) {
            g = ctl_text(rdram, ctx, g, tu.lines[first_line + i], left, notes_top + step * i, scale, dim + 0x303030, tu.fade);
        }
        if (pages > 1) {
            g = ctl_text(rdram, ctx, g, "Page " + std::to_string(tu.scroll + 1) + " of " + std::to_string(pages), right,
                         notes_top + step * notes_visible, 0.5f, dim, tu.fade, true);
        }
    }
    if (s.phase == P::Downloading && s.total > 0) {  // the progress bar
        const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
        const float x0 = left, x1 = right, y0 = rows_top - 9.0f, y1 = rows_top - 5.0f;
        const float f = std::clamp((float)s.done / (float)s.total, 0.0f, 1.0f);
        g = rect_state(rdram, g);
        g = rect(rdram, g, x0, y0, x1, y1, 0x3C342800u | (uint32_t)(tu.fade * 0.8f), hs, vs);
        g = rect(rdram, g, x0, y0, x0 + (x1 - x0) * f, y1, 0xE8C06000u | (uint32_t)tu.fade, hs, vs);
        g = ctl_state(rdram, ctx, g);
    }
    for (int i = 0; i < n; i++) {
        const float y = rows_top + 9.6f * i;
        const bool sel = i == tu.row;
        const uint32_t c = sel ? ctl_highlight(h) : ink;
        const auto& upd = aidyn::settings::updates();
        switch (rows[i]) {
        case UpdRow::Action: g = ctl_text(rdram, ctx, g, action_label(s), left, y, 0.6f, s.phase == P::Checking ? dim : c, tu.fade); break;
        case UpdRow::CheckAtStart:
            g = ctl_text(rdram, ctx, g, "Check at start", left, y, 0.6f, c, tu.fade);
            g = ctl_text(rdram, ctx, g, upd.check ? "On" : "Off", right, y, 0.6f, c, tu.fade, true);
            break;
        case UpdRow::TestBuilds:
            g = ctl_text(rdram, ctx, g, "Test builds too", left, y, 0.6f, c, tu.fade);
            g = ctl_text(rdram, ctx, g, upd.test_builds ? "On" : "Off", right, y, 0.6f, c, tu.fade, true);
            break;
        case UpdRow::Undo:
            g = ctl_text(rdram, ctx, g, tu.confirm_undo ? "A again: back to " + s.undo_to + " (restarts)" : "Undo the last update (back to " + s.undo_to + ")",
                         left, y, 0.6f, c, tu.fade);
            break;
        }
    }
    const bool kb = aidyn::input::keyboard_last();
    const std::string a_key = kb ? keys_of(aidyn::controls::kA, false) : pad_name("A"), b_key = kb ? keys_of(aidyn::controls::kB, false) : pad_name("B");
    const std::string hint = a_key + ": choose   " + (max_scroll > 0 ? std::string(kb ? keys_of(aidyn::controls::kLB, false) + " / " + keys_of(aidyn::controls::kRB, false) : pad_name("LB") + " / " + pad_name("RB")) + ": scroll   " : "") +
                             b_key + ": back";
    g = ctl_text(rdram, ctx, g, hint, centre, 190.0f, 0.55f, ink, tu.fade, false, true);
    return g;
}

// ---- Details card ----
// The pause menu's inventory with Details on (spitzdano, 2026-11-03: X is a switch, kept between items, off in a new game):
// the left half of the page, where the paper doll is, shows a card for the highlighted item: its icon, name and kind, then
// what the game's own details popup lists (WidgetItemDetail): strength needed, base hit and damage for a weapon, armour
// for armour, stat and skill changes, the spell it holds, and a potion's description. The row (SMIItem) holds the
// ItemInstance at +0x7C (id u16 +0, name char* +4, price u16 +0xA, statMod* +0xC, spellCharge* +0x10; a WeaponInstance
// continues with reqStr +0x17, SkillMod* +0x18, weaponType +0x24, hit +0x25, damage +0x26; an ArmorInstance with SkillMod
// +0x18, DEF +0x24, Protect +0x25, dex +0x26, stealth +0x27; a GearInstance with damage +0x14, Protection +0x15, STR +0x16,
// INT +0x17, skillMod +0x18) and who wears it as userIndex +0x81 (0xFF: nobody). The card is drawn over the doll, opaque.
// (A carried item's row holds the pack's Inventory_item, not a GearInstance: an ItemInstance, then its s32 quantity at +0x14 and the
// next slot at +0x18. Gear's numbers are therefore read from the item database for worn and carried alike: gear_effects, #85.)
namespace {
    std::string game_string(uint8_t* rdram, gpr p, size_t max = 60) {
        std::string out;
        const uint32_t u = (uint32_t)p;
        if (u < 0x80000400u || u >= 0x80E6A000u) return out;
        for (size_t i = 0; i < max; i++) {
            const char c = (char)MEM_BU(i, p);
            if (c == 0) break;
            out += c;
        }
        return out;
    }
}

namespace {
    // The card's icons (the item and what the character wears), loaded once each (GetItemImage, then loadBorg8) and freed
    // when the inventory page goes (a loaded game's heap is another one).
    std::map<uint16_t, gpr> card_icons;

    gpr card_icon(uint8_t* rdram, recomp_context* ctx, uint16_t item) {
        card_icon_idle = 0;
        auto it = card_icons.find(item);
        if (it != card_icons.end()) return it->second;
        MEM_W(0, kIconIndexSlot) = 0;
        call_game(rdram, ctx, GetItemImage, item, (uint32_t)kIconIndexSlot);
        const uint32_t index = (uint32_t)MEM_W(0, kIconIndexSlot);
        const gpr icon = index != 0 ? (gpr)(int32_t)call_game(rdram, ctx, loadBorg8, index) : 0;
        card_icons[item] = icon;
        return icon;
    }

    bool card_icons_empty() { return card_icons.empty(); }

    void card_icons_free(uint8_t* rdram, recomp_context* ctx) {
        for (auto& [id, icon] : card_icons) {
            if (heap_pointer(icon)) call_game(rdram, ctx, borg8_free, (uint32_t)icon);
        }
        card_icons.clear();
    }

    // The party member whose page it is (gPartyPicker 0x800DE9F0; party 0x800D9684, Members[] at +0): their CharSheet.
    gpr page_sheet(uint8_t* rdram) {
        const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
        const uint32_t who = MEM_BU(0, (gpr)(int32_t)0x800DE9F0);
        const gpr sheet = heap_pointer(party) && who < 4 ? MEM_W(4 * who, party) : 0;
        return heap_pointer(sheet) ? sheet : 0;
    }

    // What they wear in the item's slot (an ItemInstance, or 0): CharSheet armor** +0x20 (chest, shield), weapons* +0x24.
    gpr worn_in_slot(uint8_t* rdram, gpr sheet, uint32_t type) {
        gpr worn = 0;
        if (type == 5 || type == 6) {
            const gpr armour = MEM_W(0x20, sheet);
            worn = heap_pointer(armour) ? MEM_W(4 * (type - 5), armour) : 0;
        } else if (type == 7) {
            worn = MEM_W(0x24, sheet);
        }
        return heap_pointer(worn) ? worn : 0;
    }
}

namespace {
    // A list's highlighted row (any of the doll lists): scroll menu +0x80 -> substruct +0x40 -> rows +0x18, highlight +0x1E, count +0x20.
    gpr highlighted_row(uint8_t* rdram, gpr list) {
        const gpr menu = MEM_W(0x80, list);
        if (!heap_pointer(menu)) return 0;
        const gpr sub = MEM_W(0x40, menu);
        if (!heap_pointer(sub)) return 0;
        const gpr items = MEM_W(0x18, sub);
        const uint32_t highlight = MEM_HU(0x1E, sub), count = MEM_HU(0x20, sub);
        if (!heap_pointer(items) || highlight >= count) return 0;
        const gpr row = MEM_W(4 * highlight, items);
        return heap_pointer(row) ? row : 0;
    }

    gpr inventory_highlighted_item(uint8_t* rdram, gpr list) {
        const gpr menu = MEM_W(0x80, list);
        if (!heap_pointer(menu)) return 0;
        const gpr sub = MEM_W(0x40, menu);
        if (!heap_pointer(sub)) return 0;
        const gpr items = MEM_W(0x18, sub);
        const uint32_t highlight = MEM_HU(0x1E, sub), count = MEM_HU(0x20, sub);
        if (!heap_pointer(items) || highlight >= count) return 0;
        const gpr row = MEM_W(4 * highlight, items);
        if (!heap_pointer(row)) return 0;
        const gpr item = MEM_W(0x7C, row);
        return heap_pointer(item) ? row : 0;
    }

    // A weapon's, armour's or shield's entry in the game's database (WeaponDB weapons* +0x18, count +0; ArmorDB Armor* +4, count +2;
    // 0x34 bytes each, the item's ID in the first u16). An item only carried in the pack is a plain ItemInstance with none of
    // the type's fields (the game builds a temporary one to show its details): its numbers are read from here.
    //   weapon: class +0x18, strength +0x19, hit +0x1A, damage +0x1B, skill +0x26, skill amount +0x27
    //   armour: defence +0x1B, protection +0x1C, dexterity +0x1D, stealth +0x1F, skill +0x26, skill amount +0x27
    gpr database_entry(uint8_t* rdram, uint32_t type, uint32_t id) {
        gpr array = 0;
        uint32_t total = 0;
        if (type == 7) {
            const gpr db = MEM_W(0, (gpr)(int32_t)0x800E2B80);
            if (!heap_pointer(db)) return 0;
            array = MEM_W(0x18, db);
            total = MEM_BU(0, db);
        } else {
            const gpr db = MEM_W(0, (gpr)(int32_t)0x800E0C40);
            if (!heap_pointer(db)) return 0;
            array = MEM_W(4, db);
            total = MEM_BU(2, db);
        }
        if (!heap_pointer(array)) return 0;
        for (uint32_t i = 0; i < total && i < 255; i++) {
            if (MEM_HU(0x34 * i, array) == id) return array + 0x34 * i;
        }
        return 0;
    }

    // The items' description texts (the details popup's romstring_items: ROM 0xB1FCEF60, 0xED0 bytes, ending where the spells'
    // begin), by the ID table in ItemDetails.cpp (letters, ingredients, hides, scrolls, amulets): {item ID, text index}.
    std::vector<std::string> item_texts;
    std::string item_description(uint8_t* rdram, recomp_context* ctx, uint32_t id) {
        static const uint16_t kItemText[][2] = { {0x0100,0}, {0x0101,1}, {0x0102,2}, {0x0103,3}, {0x0104,4}, {0x010e,5}, {0x0111,6}, {0x0112,7}, {0x0113,8}, {0x0119,9}, {0x011e,10}, {0x0121,11}, {0x0122,12}, {0x0123,13}, {0x0124,14}, {0x1100,15}, {0x1101,16}, {0x1102,17}, {0x1103,18}, {0x1104,19}, {0x1105,20}, {0x1107,21}, {0x1108,22}, {0x1109,23}, {0x110a,24}, {0x110c,25}, {0x110d,26}, {0x110e,27}, {0x110f,28}, {0x1110,29}, {0x1111,30}, {0x112e,31}, {0x1132,32}, {0x1133,33}, {0x1134,34}, {0x1135,35}, {0x1136,36}, {0x1137,37}, {0x1138,38}, {0x1139,39}, {0x113b,40}, {0x113c,41}, {0x113d,42}, {0x113e,43}, {0x113f,44}, {0x1140,45}, {0x1143,46}, {0x1144,47}, {0x1145,48}, {0x1146,49}, {0x1147,50}, {0x1148,51}, {0x1149,52}, {0x114a,53}, {0x114c,54}, {0x114d,55}, {0x114e,56}, {0x1150,57}, {0x1151,58}, {0x1152,59}, {0x1153,60}, {0x1154,61}, {0x1155,62}, {0x1156,63}, {0x1157,64}, {0x1158,65}, {0x1159,66}, {0x115a,67}, {0x115b,68}, {0x115c,69}, {0x115d,70}, {0x115e,71}, {0x115f,72}, {0x1307,73}, {0x1300,74}, {0x1301,75}, {0x1302,76}, {0x1303,77}, {0x1304,78}, {0x1305,79}, {0x1306,80}, {0x1309,81} };
        int index = -1;
        for (const auto& e : kItemText) {
            if (e[0] == id) { index = e[1]; break; }
        }
        if (index < 0) return "";
        if (item_texts.empty()) item_texts = load_romstrings(rdram, ctx, 0xB1FCEC70u, 0xED0u, 82);
        return (size_t)index < item_texts.size() ? item_texts[index] : "";
    }

    int type_rank(uint32_t type) {
        switch (type) {
        case 7: return 0;   // weapons
        case 5: return 1;   // armour
        case 6: return 2;   // shields
        case 9: return 3;   // helmets
        case 10: return 4;  // cloaks
        case 11: return 5;  // gloves
        case 14: return 6;  // belts
        case 15: return 7;  // boots
        case 12: return 8;  // rings
        case 19: return 9;  // amulets
        case 13: return 10; // wands
        case 16: return 11; // potions
        case 17: return 12; // scrolls
        case 1: return 13;  // ingredients and other items
        case 18: return 14; // key items
        default: return 15;
        }
    }

    const char* item_kind(uint32_t type) {
        switch (type) {
        case 1: return "Item";
        case 5: return "Armour";
        case 6: return "Shield";
        case 7: return "Weapon";
        case 9: return "Helmet";
        case 10: return "Cloak";
        case 11: return "Gloves";
        case 12: return "Ring";
        case 13: return "Wand";
        case 14: return "Belt";
        case 15: return "Boots";
        case 16: return "Potion";
        case 17: return "Scroll";
        case 18: return "Key item";
        case 19: return "Amulet";
        default: return "Item";
        }
    }

    const char* stat_name(int stat) {
        static const char* const names[] = { "Intelligence", "Willpower", "Dexterity", "Endurance", "Strength", "Stamina" };
        return stat >= 0 && stat < 6 ? names[stat] : "";
    }
    const char* skill_name(int skill) {
        static const char* const names[] = { "Alchemist", "Diplomat", "Healer", "Loremaster", "Mechanic", "Merchant", "Ranger",
                                             "Stealth", "Thief", "Troubadour", "Warrior", "Wizard" };
        return skill >= 0 && skill < 12 ? names[skill] : "";
    }
    std::string signed_number(int v) { return (v > 0 ? "+" : "") + std::to_string(v); }
    // gGlobals.CommonStrings[i] (commonstrings 0x800D79E0): the game's own labels for the details popup (0x217 weapon type,
    // 0x219 strength needed, 0x21A base hit, 0x21B damage, 0x220 protection, 0x221 a shield's defence, 0x222 dexterity,
    // 0x223 stealth, 0x227 a wand's charges).
    std::string common_string(uint8_t* rdram, int index, const char* fallback) {
        const gpr table = MEM_W(0, (gpr)(int32_t)0x800D79E0);
        const std::string text = heap_pointer(table) ? game_string(rdram, MEM_W(4 * index, table)) : "";
        return text.empty() ? fallback : text;
    }

    // Gear (#85): helmets, cloaks, gloves, rings, wands, belts, boots and amulets. The game's own details popup (WidgetInvShop::CDownFunc)
    // builds every one of them alike from the item database (make_temp_item -> GearInstance), worn or carried, amulets too, and lists
    // INT and STR needed, damage, protection, the stat change, the skill change, its magic, its spell and a resistance. The row's own
    // instance is a GearInstance only while it is worn (CharSheet pItemList); a carried one is the pack's Inventory_item, whose +0x14 / +0x15
    // are its quantity's high bytes and +0x18 the next slot: read as gear, a carried Lunar Ring had no protection and a Witch Ring no
    // Wizard. So the fixed numbers come from the database for both: gItemDBp 0x800E2980 (total +0, Gear_RAM* +0x18, 0x30 bytes each):
    // ID +0, damage +0x1A, protection +0x1B, STR needed +0x1C, INT needed +0x1D, skill +0x23 (255 none), its change +0x24, magic +0x28
    // (a spell database index, 255 none), resisted element +0x2A (0 none), factor (float) +0x2C: the game shows (1 - factor) x 100.
    // The stat change (statMod +0xC) and the spell with its charges (spellCharge +0x10) are the instance's, as the game's popup takes them.
    bool is_gear(uint32_t type) { return (type >= 9 && type <= 15) || type == 19; }

    gpr gear_entry(uint8_t* rdram, uint32_t id) {
        const gpr db = MEM_W(0, (gpr)(int32_t)0x800E2980);
        if (!heap_pointer(db)) return 0;
        const gpr gear = MEM_W(0x18, db);
        if (!heap_pointer(gear)) return 0;
        const uint32_t total = MEM_BU(0, db);
        for (uint32_t i = 0; i < total; i++) {
            if (MEM_HU(0x30 * i, gear) == id) return gear + 0x30 * i;
        }
        return 0;
    }

    // A spell's name by its index in the spell database (gSpellDBp 0x800E2B30: total +0, SpellRAM* +0x10, 0x26 bytes each, name +2).
    std::string spell_db_name(uint8_t* rdram, uint32_t index) {
        const gpr db = MEM_W(0, (gpr)(int32_t)0x800E2B30);
        if (!heap_pointer(db) || index >= MEM_BU(0, db)) return "";
        const gpr spells = MEM_W(0x10, db);
        return heap_pointer(spells) ? game_string(rdram, spells + 0x26 * index + 2, 24) : "";
    }

    // A spell's school as the cards name it (SpellInstance +0x15; SCHOOL_NONE, 4, has no name), the ingredient casting it takes (+0x1D:
    // 0 none, 1 spice, 2 herb, 3 gemstone) and the game's line for the Wizard rank it needs (+0x1A; CommonStrings WinWizard 0x215,
    // "Min. Wizard Rank: %d", 0x216 being "Requires:"): the Spells page's card and a scroll's (#85) say them alike.
    const char* spell_school(uint32_t school) {
        static const char* const schools[] = { "Chaos", "Elemental", "Naming", "Necromancy", "", "Star" };
        return school < 6 ? schools[school] : "";
    }
    const char* spell_ingredient(uint32_t use) {
        static const char* const names[] = { "", "Spice", "Herb", "Gemstone" };
        return use <= 3 ? names[use] : "";
    }
    std::pair<std::string, std::string> wizard_rank_fact(uint8_t* rdram, uint32_t rank) {
        const std::string label = common_string(rdram, 0x215, "Min. Wizard Rank: %d");
        const size_t at = label.find("%d");
        if (at == std::string::npos) return { label, std::to_string(rank) };
        return { label.substr(0, at) + std::to_string(rank) + label.substr(at + 2), "" };
    }

    // An element's name (element_labels 0x800E0C00: a pointer into the common strings, ElementNone first).
    std::string element_name(uint8_t* rdram, uint32_t element) {
        static const char* const names[] = { "", "Earth", "Solar", "Physical", "Necromancy", "Fire", "Lunar", "Naming", "Water", "Magic",
                                             "Air", "Star", "Elemental", "Chaos", "Cutting", "Smashing", "Holy" };
        if (element == 0 || element > 16) return "";
        const gpr table = MEM_W(0, (gpr)(int32_t)0x800E0C00);
        const std::string text = heap_pointer(table) ? game_string(rdram, MEM_W(4 * element, table)) : "";
        return text.empty() ? names[element] : text;
    }

    struct GearEffect {
        std::string label, value;     // the card's line
        uint32_t colour;
        std::string tag, tag_short;   // the list row's words for it (empty: not on the row), and a shorter form
        int rank;                     // the row's order: bonuses, then spells, then protection, then penalties
    };

    // What a piece of gear does, in the game's popup's order (the card shows them all; the list's row as many as fit, by rank).
    std::vector<GearEffect> gear_effects(uint8_t* rdram, gpr item, uint32_t id) {
        static const char* const stat_short[] = { "Int", "Wil", "Dex", "End", "Str", "Sta" };
        static const char* const skill_short[] = { "Alc", "Dip", "Hea", "Lor", "Mec", "Mer", "Rng", "Stl", "Thf", "Trb", "War", "Wiz" };
        const uint32_t ink = 0x40386A, green = 0x2F6B3A, red = 0x8E2323;
        auto in_ram = [](gpr p) { const uint32_t u = (uint32_t)p; return u >= 0x80000400u && u < 0x80E6A000u; };
        std::vector<GearEffect> out;
        const gpr e = gear_entry(rdram, id);
        if (e != 0) {
            const int need_int = (int)MEM_BU(0x1D, e), need_str = (int)MEM_BU(0x1C, e);
            if (need_int != 0) out.push_back({ common_string(rdram, 0x226, "Intelligence needed"), std::to_string(need_int), ink, "", "", 99 });
            if (need_str != 0) out.push_back({ common_string(rdram, 0x219, "Strength needed"), std::to_string(need_str), ink, "", "", 99 });
            const int dmg = (int)MEM_BU(0x1A, e), prot = (int)MEM_BU(0x1B, e);
            if (dmg != 0) out.push_back({ common_string(rdram, 0x21B, "Damage"), signed_number(dmg), green, "Dmg " + signed_number(dmg), "Dmg " + signed_number(dmg), 5 });
            if (prot != 0) out.push_back({ common_string(rdram, 0x220, "Protection"), signed_number(prot), green, "Prot " + std::to_string(prot), "Prot " + std::to_string(prot), 4 });
        }
        const gpr mod = MEM_W(0xC, item);  // the stat change
        if (in_ram(mod)) {
            const int stat = (int)(int8_t)MEM_BU(0, mod), amount = (int)(int8_t)MEM_BU(1, mod);
            if (stat >= 0 && stat < 6 && amount != 0) {
                const std::string t = std::string(stat_short[stat]) + " " + signed_number(amount);
                out.push_back({ stat_name(stat), signed_number(amount), amount > 0 ? green : red, t, t, amount > 0 ? 1 : 7 });
            }
        }
        if (e != 0) {
            const int skill = (int)MEM_BU(0x23, e), amount = (int)(int8_t)MEM_BU(0x24, e);
            if (skill < 12 && amount != 0)
                out.push_back({ skill_name(skill), signed_number(amount), amount > 0 ? green : red, std::string(skill_name(skill)) + " " + signed_number(amount),
                                std::string(skill_short[skill]) + " " + signed_number(amount), amount > 0 ? 0 : 8 });
            const uint32_t magic = MEM_BU(0x28, e);  // a spell on the wearer while it is worn (Boots of Speed: Haste)
            const std::string name = magic != 0xFF ? spell_db_name(rdram, magic) : "";
            if (!name.empty()) out.push_back({ "Magic", name, ink, name, "Magic", 2 });
        }
        const gpr charges = MEM_W(0x10, item);  // a spell it casts, with its charges
        if (heap_pointer(charges)) {
            const gpr spell = MEM_W(0, charges);
            const std::string name = heap_pointer(spell) ? game_string(rdram, MEM_W(4, spell)) : "";
            const std::string n = std::to_string(MEM_BU(4, charges));
            const bool wand = (id >> 8) == 13;
            if (!name.empty())
                out.push_back({ wand ? common_string(rdram, 0x227, "Charges") : std::string("Casts"), wand ? name + " x" + n : name, ink,
                                wand ? name + " x" + n : name, wand ? "x" + n : "Spell", wand ? -1 : 3 });
        }
        if (e != 0) {
            const uint32_t element = MEM_BU(0x2A, e);
            const std::string el = element_name(rdram, element);
            if (!el.empty()) {
                const uint32_t bits = (uint32_t)MEM_W(0x2C, e);
                float factor = 1.0f;
                std::memcpy(&factor, &bits, sizeof factor);
                const int pct = (int)std::lround((1.0f - factor) * 100.0f);
                if (pct != 0)
                    out.push_back({ "Resists " + el, std::to_string(pct) + "%", pct > 0 ? green : red, (pct > 0 ? "Res " : "Weak ") + el,
                                    pct > 0 ? "Res" : "Weak", pct > 0 ? 6 : 9 });
            }
        }
        return out;
    }

    // A gear row's words for what it does (the regular page, #85): its effects by rank, each in a long and a short form.
    std::vector<std::pair<std::string, std::string>> gear_tags(uint8_t* rdram, gpr item, uint32_t id) {
        std::vector<GearEffect> fx = gear_effects(rdram, item, id);
        std::stable_sort(fx.begin(), fx.end(), [](const GearEffect& a, const GearEffect& b) { return a.rank < b.rank; });
        std::vector<std::pair<std::string, std::string>> out;
        for (const GearEffect& f : fx) {
            if (!f.tag.empty()) out.push_back({ f.tag, f.tag_short });
        }
        return out;
    }
}

namespace {
// The card's frame over the doll's place: Codex's MenuCard (art/menu, 132 x 138 texels from page texel (20, 72), its notch at the
// top left and its foot tab below the bottom) as 3 x 3 pictures of 44 x 46 texels (tools/branding/menu_art.py), laid edge to edge
// at whole pixels so no seam shows. The pictures stand in for the doll, which the card covers.
gpr draw_card_frame(uint8_t* rdram, gpr g, const TitleSeen& o) {
    constexpr float kX0 = 20.0f, kY0 = 72.0f;
    constexpr int kTileW = 44, kTileH = 46;
    int tiles[3][3];
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 3; i++) {
            const std::string name = "mc_" + std::to_string(i) + "_" + std::to_string(j);
            tiles[j][i] = branding_index(name.c_str());
            if (tiles[j][i] < 0) return g;
        }
    }
    g = prompt_state(rdram, g, o.alpha);
    auto edge_x = [&](int i) { return std::round(o.x + (kX0 + (float)(i * kTileW)) * o.sx); };
    auto edge_y = [&](int j) { return std::round(o.y + (kY0 + (float)(j * kTileH)) * o.sy); };
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 3; i++) {
            const float x0 = edge_x(i), x1 = edge_x(i + 1), y0 = edge_y(j), y1 = edge_y(j + 1);
            g = draw_rgba16(rdram, g, (size_t)tiles[j][i], x0, y0, (x1 - x0) / (float)kTileW, (y1 - y0) / (float)kTileH);
        }
    }
    return g;
}

gpr draw_details_card(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o, gpr list) {
    const gpr row = inventory_highlighted_item(rdram, list);
    if (row == 0 || o.alpha == 0) return g;
    const gpr item = MEM_W(0x7C, row);
    const uint32_t id = MEM_HU(0, item), type = id >> 8;
    const int alpha = o.alpha;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    auto X = [&](float tx) { return (o.x + tx * o.sx) / hs; };
    auto Y = [&](float ty) { return (o.y + ty * o.sy) / vs; };
    const float k = o.sx / hs;  // units a page texel is
    g = draw_card_frame(rdram, g, o);
    g = prompt_state(rdram, g, alpha);
    g = page_pic(rdram, g, o, branding_index("mc_iconplate"), 24.0f, 86.0f, 52.0f, 114.0f);  // Codex's plate under the icon (v2)
    g = ctl_state(rdram, ctx, g);
    // The icon.
    const gpr icon = card_icon(rdram, ctx, (uint16_t)id);
    if (heap_pointer(icon)) {
        const uint32_t iw = MEM_HU(0x0A, icon), ih = MEM_HU(0x0C, icon);
        if (iw != 0 && ih != 0) {
            const float size = 24.0f * k;
            g = (gpr)(int32_t)call_game_stack(rdram, ctx, N64BorgImageDraw, (uint32_t)g, (uint32_t)icon,
                                              f32_bits(X(26.0f)), f32_bits(Y(88.0f)),
                                              { 0, 0, iw, ih, f32_bits(size / iw), f32_bits(size * (o.sy / vs) / (o.sx / hs) / ih), 255, 255, 255, (uint32_t)alpha });
        }
    }
    const uint32_t ink = 0x40386A, brown = 0x7B5560, green = 0x2F6B3A, red = 0x8E2323;
    const std::string name = game_string(rdram, MEM_W(4, item));
    g = ctl_text(rdram, ctx, g, name.empty() ? "?" : name, X(56.0f), Y(90.0f), 0.8f, ink, alpha);
    const bool pack_item = MEM_BU(0x81, row) == 0xFF && (type == 5 || type == 6 || type == 7);
    const gpr ram = pack_item ? database_entry(rdram, type, id) : 0;  // a carried item's numbers
    std::string kind = item_kind(type);
    // A scroll (#85): its spellCharge (+0x10) holds the spell (SpellInstance, +0), made by InitGear from the spell database entry
    // Party::UseScroll checks a learner against (Wizard rank, school). Its card says what that spell does, as the Spells page's card
    // does, not only the game's "Allows a character of the ... school to learn the ... spell.": the school, the Wizard rank needed to
    // learn it (the game's own popup for a scroll adds that line too), what the spell costs once learned and its text. Cast from the
    // scroll in battle it takes the scroll's one charge, not stamina or an ingredient (CombatEntity::UseSpellCharge), and the scroll
    // is gone (CombatEntity::EndTurn). A scroll without a spell (the Lighthouse Scroll) keeps its own text.
    const gpr scroll_charges = type == 17 ? MEM_W(0x10, item) : 0;
    const gpr scroll_spell = heap_pointer(scroll_charges) ? MEM_W(0, scroll_charges) : 0;
    const bool scroll = heap_pointer(scroll_spell);
    if (scroll && *spell_school(MEM_BU(0x15, scroll_spell)) != 0) kind = std::string(spell_school(MEM_BU(0x15, scroll_spell))) + " scroll";
    if (type == 7) {
        const gpr table = MEM_W(0, (gpr)(int32_t)0x800E2FC4);  // weapon_strings
        const uint32_t wt = pack_item ? MEM_BU(0x18, ram) : MEM_BU(0x24, item);
        const gpr weapon_text = heap_pointer(table) && wt < 32 ? MEM_W(4 * wt, table) : 0;
        const std::string w = game_string(rdram, weapon_text);
        if (!w.empty()) kind = w;
    }
    if (MEM_BU(0x81, row) != 0xFF) kind += ", worn";
    g = ctl_text(rdram, ctx, g, kind, X(56.0f), Y(103.0f), 0.5f, brown, alpha);
    if (scroll && MEM_BU(0x1A, scroll_spell) != 0) {  // (under the kind, not a row of its own: the spell's text keeps its room above the price)
        const auto wizard = wizard_rank_fact(rdram, MEM_BU(0x1A, scroll_spell));
        g = ctl_text(rdram, ctx, g, wizard.second.empty() ? wizard.first : wizard.first + " " + wizard.second, X(56.0f), Y(111.0f), 0.5f, brown, alpha);
    }
    const gpr font = MEM_W(0, kFontPtr);
    // The character whose page it is, and what they wear in this item's slot: the numbers are shown against it.
    const gpr sheet = page_sheet(rdram);
    const gpr worn = sheet != 0 ? worn_in_slot(rdram, sheet, type) : 0;
    const gpr compare = (worn != 0 && worn != item) ? worn : 0;
    // The lines: label at the left, value at the right, and how it differs from what they wear in green or red.
    float y = 121.0f;
    auto line = [&](const std::string& label, const std::string& value, uint32_t colour = 0x40386A, int delta = 0) {
        if (y > 168.0f) return;
        g = ctl_text(rdram, ctx, g, label, X(28.0f), Y(y), 0.55f, brown, alpha);
        float right = X(144.0f);
        if (delta != 0) {
            const std::string d = "(" + signed_number(delta) + ")";
            g = ctl_text(rdram, ctx, g, d, right, Y(y), 0.55f, delta > 0 ? green : red, alpha, true);
            right -= (heap_pointer(font) ? ctl_width(rdram, ctx, font, d, 0.55f) : 14.0f) + 3.0f;
        }
        g = ctl_text(rdram, ctx, g, value, right, Y(y), 0.55f, colour, alpha, true);
        y += 9.0f;
    };
    auto mods = [&](gpr mod, bool skill) {
        const uint32_t u = (uint32_t)mod;
        if (u < 0x80000400u || u >= 0x80E6A000u) return;
        const int stat = (int)(int8_t)MEM_BU(0, mod), amount = (int)(int8_t)MEM_BU(1, mod);
        if (stat == 255 || stat == -1 || amount == 0) return;
        const char* label = skill ? skill_name(stat) : stat_name(stat);
        if (*label != 0) line(label, signed_number(amount), amount > 0 ? green : red);
    };
    auto diff = [&](uint32_t offset, bool is_signed) {  // this item's byte at offset less the worn one's
        if (compare == 0) return 0;
        const int a = is_signed ? (int)(int8_t)MEM_BU(offset, item) : (int)MEM_BU(offset, item);
        const int b = is_signed ? (int)(int8_t)MEM_BU(offset, compare) : (int)MEM_BU(offset, compare);
        return a - b;
    };
    // One value of this item: from the database entry if it's only carried, else from its instance.
    auto val = [&](uint32_t instance_offset, uint32_t ram_offset, bool is_signed) {
        const gpr base = pack_item ? ram : item;
        const uint32_t off = pack_item ? ram_offset : instance_offset;
        if (base == 0) return 0;
        return is_signed ? (int)(int8_t)MEM_BU(off, base) : (int)MEM_BU(off, base);
    };
    auto skill_mod = [&](gpr instance_mod_ptr, uint32_t ram_skill, uint32_t ram_amount) {  // the weapon's / armour's skill change
        if (pack_item) {
            if (ram == 0) return;
            const int skill = (int)MEM_BU(ram_skill, ram), amount = (int)(int8_t)MEM_BU(ram_amount, ram);
            if (skill < 12 && amount != 0) line(skill_name(skill), signed_number(amount), amount > 0 ? green : red);
        } else {
            mods(instance_mod_ptr, true);
        }
    };
    if (pack_item && ram == 0 && (type == 5 || type == 6 || type == 7)) {
        // not found in the database: nothing but the name
    } else if (type == 7) {  // a weapon
        if (val(0x17, 0x19, false) != 0) line(common_string(rdram, 0x219, "Strength needed"), std::to_string(val(0x17, 0x19, false)));
        line(common_string(rdram, 0x21A, "Base hit"), std::to_string(val(0x25, 0x1A, false)), ink, compare != 0 ? val(0x25, 0x1A, false) - (int)MEM_BU(0x25, compare) : 0);
        line(common_string(rdram, 0x21B, "Damage"), std::to_string(val(0x26, 0x1B, false)), ink, compare != 0 ? val(0x26, 0x1B, false) - (int)MEM_BU(0x26, compare) : 0);
        mods(MEM_W(0xC, item), false);
        skill_mod(MEM_W(0x18, item), 0x26, 0x27);
    } else if (type == 5 || type == 6) {  // armour, a shield
        const int prot = val(0x25, 0x1C, false), defence = val(0x24, 0x1B, false);
        const int dex = val(0x26, 0x1D, true), stealth = val(0x27, 0x1F, true);
        auto d = [&](uint32_t off, int mine, bool is_signed) {
            if (compare == 0) return 0;
            return mine - (is_signed ? (int)(int8_t)MEM_BU(off, compare) : (int)MEM_BU(off, compare));
        };
        line(common_string(rdram, 0x220, "Protection"), std::to_string(prot), ink, d(0x25, prot, false));
        if (type == 6) line(common_string(rdram, 0x221, "Defence"), std::to_string(defence), ink, d(0x24, defence, false));
        line(common_string(rdram, 0x222, "Dexterity"), signed_number(dex), dex < 0 ? red : ink, d(0x26, dex, true));
        if (stealth != 0 || d(0x27, stealth, true) != 0)
            line(common_string(rdram, 0x223, "Stealth"), signed_number(stealth), stealth < 0 ? red : green, d(0x27, stealth, true));
        mods(MEM_W(0xC, item), false);
        skill_mod(MEM_W(0x18, item), 0x26, 0x27);
    } else if (is_gear(type)) {  // gear (helmet, cloak, gloves, ring, wand, belt, boots, amulet), worn or carried alike (#85)
        for (const GearEffect& fx : gear_effects(rdram, item, id)) line(fx.label, fx.value, fx.colour);
    }
    const gpr charges = is_gear(type) ? 0 : MEM_W(0x10, item);  // a spell held (a weapon's, armour's, scroll's; gear's is among its effects)
    if (heap_pointer(charges)) {
        const gpr spell = MEM_W(0, charges);
        const std::string sn = heap_pointer(spell) ? game_string(rdram, MEM_W(4, spell)) : "";
        if (!sn.empty()) line(type == 13 ? common_string(rdram, 0x227, "Charges") : std::string("Casts"),
                              type == 13 || type == 17 ? sn + " x" + std::to_string(MEM_BU(4, charges)) : sn);  // (a wand's or a scroll's charges)
    }
    if (scroll) {  // what the spell costs a caster who has learned it: its stamina (less their rank in it in battle, at least 1) and ingredient
        const std::string use = spell_ingredient(MEM_BU(0x1D, scroll_spell));
        line("Learned", std::to_string(MEM_BU(0x17, scroll_spell)) + " Stamina" + (use.empty() ? "" : ", " + use));
    }
    {  // what it does: a potion's text (the combat descriptions'), a scroll's spell's (the same), or an item's (an amulet, an ingredient...)
        const std::string spell_text = scroll ? combat_entry_text(rdram, ctx, 0x10000u | MEM_HU(0, scroll_spell)) : "";
        std::string text = type == 16 ? combat_entry_text(rdram, ctx, 0x20000u | (id & 0xFF)) : item_description(rdram, ctx, id);
        if (type != 16 && !spell_text.empty()) {
            // A scroll's own text is the game's "Allows a character of the ... school to learn the ... spell." on all but Oriana's Scroll
            // (0x1101, "It's got a Strength spell on it."): that one's line is kept, the spell's text after it (#85; 4 lines in HD art, 5 in
            // the original, so it fits). A few spells have no text: the scroll's own then.
            text = text.empty() || text.rfind("Allows a character", 0) == 0 ? spell_text : text + " " + spell_text;
        }
        if (!text.empty()) {
            // All of it (#85): down to what is drawn under it (Replaces at 171, the price at 181, Wearing at 194), smaller if that is too few lines.
            const float foot = compare != 0 ? 170.0f : (shop_card_price != -2 || MEM_HU(0xA, item) > 0) ? 180.0f : sheet != 0 ? 192.0f : 204.0f;
            static constexpr float kFits[][2] = { { 0.55f, 8.0f }, { 0.5f, 7.2f }, { 0.45f, 6.5f }, { 0.42f, 6.0f } };  // scale, line step
            std::vector<std::string> lines;
            float scale = 0.55f, step = 8.0f;
            for (const auto& fit : kFits) {
                scale = fit[0];
                step = fit[1];
                lines = wrap_lines(rdram, ctx, text, X(144.0f) - X(28.0f), scale);
                if (lines.empty() || y + (float)(lines.size() - 1) * step + 9.0f * scale <= foot) break;
            }
            for (const std::string& l : lines) {
                if (y + 9.0f * scale > foot) break;  // (even the smallest size too long: what doesn't fit stays off, as before)
                g = ctl_text(rdram, ctx, g, l, X(28.0f), Y(y), scale, ink, alpha);
                y += step;
            }
        }
    }
    // What it would replace, and what it's worth.
    if (compare != 0) {
        const std::string was = game_string(rdram, MEM_W(4, compare));
        if (!was.empty()) {
            g = ctl_text(rdram, ctx, g, "Replaces", X(28.0f), Y(171.0f), 0.5f, brown, alpha);
            g = ctl_text(rdram, ctx, g, was, X(144.0f), Y(171.0f), 0.5f, ink, alpha, true);
        }
    }
    const int price = (int)MEM_HU(0xA, item);
    if (shop_card_price != -2) {  // in a shop: what it costs, or what the keeper pays
        const bool can = shop_card_buying ? shop_card_price > 0 : shop_card_price > 1;
        g = ctl_text(rdram, ctx, g, shop_card_buying ? "Price" : "Keeper pays", X(28.0f), Y(181.0f), 0.55f, brown, alpha);
        g = ctl_text(rdram, ctx, g, can ? std::to_string(shop_card_price) : "nothing", X(can ? 135.0f : 144.0f), Y(181.0f), 0.6f, ink, alpha, true);
        if (can) {  // (a coin, not "g")
            g = prompt_state(rdram, g, alpha);
            g = page_pic(rdram, g, o, branding_index("mk_coin"), 135.5f, 178.0f, 143.5f, 186.0f);
            g = ctl_state(rdram, ctx, g);
        }
    } else if (price > 0) {
        g = ctl_text(rdram, ctx, g, "Worth " + std::to_string(price) + " g", X(28.0f), Y(181.0f), 0.5f, brown, alpha);
    }
    // What the page's character is wearing, as a row of small icons along the bottom (the doll is hidden).
    if (sheet != 0) {
        std::vector<uint16_t> ids;
        auto add = [&](gpr it) { if (heap_pointer(it)) ids.push_back(MEM_HU(0, it)); };
        const gpr armour = MEM_W(0x20, sheet);
        if (heap_pointer(armour)) { add(MEM_W(0, armour)); add(MEM_W(4, armour)); }
        add(MEM_W(0x24, sheet));
        const gpr gear = MEM_W(0x28, sheet);
        const gpr gear_items = heap_pointer(gear) ? MEM_W(0, gear) : 0;
        for (int n = 0; heap_pointer(gear_items) && n < 12; n++) add(MEM_W(4 * n, gear_items));
        g = ctl_text(rdram, ctx, g, "Wearing", X(28.0f), Y(194.0f), 0.45f, brown, alpha);
        // Plates and icons in whole pixels, each icon in the middle of its own plate (rounded edges, not rounded sizes: the plates differed by a
        // pixel and the icons looked pushed to one side).
        constexpr float kX0 = 52.5f, kPitch = 11.0f, kPlate = 10.6f, kTop = 191.9f, kIconFrac = 0.84f;
        const int slot = branding_index("mc_wear");
        const size_t shown = std::min<size_t>(ids.size(), 9);
        for (size_t n = 0; n < shown; n++) {
            const float x0 = std::round(o.x + (kX0 + kPitch * (float)n) * o.sx), x1 = std::round(o.x + (kX0 + kPitch * (float)n + kPlate) * o.sx);
            const float y0 = std::round(o.y + kTop * o.sy), y1 = std::round(o.y + (kTop + kPlate) * o.sy);
            if (slot >= 0) {
                g = prompt_state(rdram, g, o.alpha);
                g = draw_rgba16(rdram, g, (size_t)slot, x0, y0, (x1 - x0) / 12.0f, (y1 - y0) / 12.0f);
                g = ctl_state(rdram, ctx, g);
            }
            const gpr ic = card_icon(rdram, ctx, ids[n]);
            if (!heap_pointer(ic)) continue;
            const uint32_t iw = MEM_HU(0x0A, ic), ih = MEM_HU(0x0C, ic);
            if (iw == 0 || ih == 0) continue;
            const float size = std::round((x1 - x0) * kIconFrac);
            const float ix = std::round(x0 + ((x1 - x0) - size) / 2.0f), iy = std::round(y0 + ((y1 - y0) - size) / 2.0f);
            g = (gpr)(int32_t)call_game_stack(rdram, ctx, N64BorgImageDraw, (uint32_t)g, (uint32_t)ic, f32_bits(ix / hs), f32_bits(iy / vs),
                                              { 0, 0, iw, ih, f32_bits(size / hs / iw), f32_bits(size / vs / ih), 255, 255, 255, (uint32_t)alpha });
        }
    }
    return g;
}

// The spells list's card: its row (WidgetSpellEntry) holds the SpellInstance at +0x7C (id u16 +0, name char* +4, level +0x14,
// school +0x15, stamina +0x17, wizard rank needed +0x1A, ingredient +0x1D: 0 none, 1 spice, 2 herb, 3 gemstone), the
// description is the pause menu's Details text (the combat descriptions' romstring).
gpr draw_text_card(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o, const std::string& title,
                   const std::string& kind, const std::string& text,
                   const std::vector<std::pair<std::string, std::string>>& facts) {
    const int alpha = o.alpha;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    auto X = [&](float tx) { return (o.x + tx * o.sx) / hs; };
    auto Y = [&](float ty) { return (o.y + ty * o.sy) / vs; };
    const uint32_t ink = 0x40386A, brown = 0x7B5560;
    g = draw_card_frame(rdram, g, o);
    g = ctl_state(rdram, ctx, g);
    g = ctl_text(rdram, ctx, g, title, X(28.0f), Y(90.0f), 0.85f, ink, alpha);
    g = ctl_text(rdram, ctx, g, kind, X(28.0f), Y(105.0f), 0.5f, brown, alpha);
    std::vector<std::pair<std::string, std::string>> all_facts = facts;
    all_facts.insert(all_facts.end(), trainer_card_facts.begin(), trainer_card_facts.end());
    // All of the text (#85): the facts stay at the card's foot, and when the text would run into them (a trainer's card has up to six) or past
    // six lines, it is set smaller, from a little higher, and the facts close up, until it fits. Most cards keep the first size.
    struct Fit { float scale, step, fact_step, top; };
    static constexpr Fit kFits[] = { { 0.6f, 9.0f, 9.0f, 122.0f }, { 0.55f, 8.0f, 8.4f, 120.0f }, { 0.5f, 7.2f, 7.8f, 117.0f },
                                     { 0.45f, 6.5f, 7.2f, 115.0f }, { 0.42f, 6.0f, 7.2f, 114.0f } };
    Fit fit = kFits[0];
    std::vector<std::string> lines;
    for (const Fit& k : kFits) {
        fit = k;
        lines = wrap_lines(rdram, ctx, text, X(144.0f) - X(28.0f), k.scale);
        const float facts_top = 204.0f - k.fact_step * (float)all_facts.size();
        if (lines.empty() || k.top + (float)(lines.size() - 1) * k.step + 9.0f * k.scale + 1.0f <= facts_top) break;
    }
    float y = fit.top;
    const float facts_top = 204.0f - fit.fact_step * (float)all_facts.size();
    for (const std::string& l : lines) {
        if (y + 9.0f * fit.scale + 1.0f > facts_top) break;  // (even the smallest size too long: the facts stay clear)
        g = ctl_text(rdram, ctx, g, l, X(28.0f), Y(y), fit.scale, ink, alpha);
        y += fit.step;
    }
    float fy = 204.0f - fit.fact_step * (float)all_facts.size();
    for (const auto& [label, value] : all_facts) {
        const char* mark = label == "XP cost" || label == "XP to spend" ? "mk_xp" : label == "Gold cost" ? "mk_coin" : nullptr;
        g = ctl_text(rdram, ctx, g, label, X(28.0f), Y(fy), 0.55f, brown, alpha);
        g = ctl_text(rdram, ctx, g, value, X(mark != nullptr && value != "Maxed" ? 135.0f : 144.0f), Y(fy), 0.55f, ink, alpha, true);
        if (mark != nullptr && value != "Maxed") {
            g = prompt_state(rdram, g, alpha);
            g = page_pic(rdram, g, o, branding_index(mark), 135.5f, fy - 3.0f, 143.5f, fy + 5.0f);
            g = ctl_state(rdram, ctx, g);
        }
        fy += fit.fact_step;
    }
    return g;
}

gpr draw_spell_card(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o, gpr list) {
    const gpr row = highlighted_row(rdram, list);
    const gpr spell = row != 0 ? MEM_W(0x7C, row) : 0;
    if (!heap_pointer(spell) || o.alpha == 0) return g;
    const uint32_t id = MEM_HU(0, spell), level = MEM_BU(0x14, spell);
    const std::string school = spell_school(MEM_BU(0x15, spell));
    std::string kind = !school.empty() ? school + " spell" : "Spell";
    kind += ", level " + std::to_string(level);
    std::vector<std::pair<std::string, std::string>> facts;
    facts.push_back({ "Stamina", std::to_string(MEM_BU(0x17, spell)) });
    const uint32_t wizard = MEM_BU(0x1A, spell);
    if (wizard != 0) facts.push_back(wizard_rank_fact(rdram, wizard));
    const std::string use = spell_ingredient(MEM_BU(0x1D, spell));
    if (!use.empty()) facts.push_back({ common_string(rdram, 0x216, "Ingredient"), use });
    return draw_text_card(rdram, ctx, g, o, game_string(rdram, MEM_W(4, spell)), kind,
                          combat_entry_text(rdram, ctx, 0x10000u | id), facts);
}

// The skills list's card: its row (WidgetSkillInfo) has varU16 +0x5E: type << 8 | subtype (0 a skill, 1 a weapon skill,
// 2 the shield); the description is the pause menu's (String/SkillDetails, 18 texts: the skills, then the weapon skills
// through the game's table, the shield last).
gpr draw_skill_card(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o, gpr list) {
    const gpr row = highlighted_row(rdram, list);
    if (row == 0 || o.alpha == 0) return g;
    const uint32_t key = MEM_HU(0x5E, row), type = key >> 8, sub = key & 0xFF;
    std::string name, kind;
    size_t index = 0;
    if (type == 0) {
        name = skill_name((int)sub);
        kind = "Skill";
        index = sub;
    } else if (type == 1) {
        static const uint16_t kWeaponText[] = { 0, 0, 0, 12, 13, 14, 0, 0, 15, 16 };
        const gpr table = MEM_W(0, (gpr)(int32_t)0x800E2FC4);  // weapon_strings
        name = heap_pointer(table) && sub < 32 ? game_string(rdram, MEM_W(4 * sub, table)) : "";
        kind = "Weapon skill";
        index = sub < 10 ? kWeaponText[sub] : 0;
    } else if (type == 2) {
        name = "Shield";
        kind = "Shield skill";
        index = 17;
    } else {
        return g;
    }
    if (skill_texts.empty()) skill_texts = load_romstrings(rdram, ctx, kSkillStrings, kSkillStringsSize, 18);
    const std::string text = index < skill_texts.size() ? skill_texts[index] : "";
    return draw_text_card(rdram, ctx, g, o, name.empty() ? "?" : name, kind, text, {});
}

gpr draw_details_state(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o, bool on, int sort_mode) {
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    g = ctl_state(rdram, ctx, g);
    g = ctl_text(rdram, ctx, g, on ? "On" : "Off", (o.x + 287.0f * o.sx) / hs, (o.y + 197.0f * o.sy) / vs, 0.5f,
                 on ? 0x6B4A9A : 0x7B5560, o.alpha, false, true);
    if (sort_mode >= 0) {  // the inventory's order (Y), at the top right of the list's title
        static const char* const names[] = { "Y: Order", "Y: Type", "Y: Name" };
        g = ctl_text(rdram, ctx, g, names[sort_mode % 3], (o.x + 305.0f * o.sx) / hs, (o.y + 84.0f * o.sy) / vs, 0.45f,
                     0x7B5560, o.alpha, true);
    }
    return g;
}
}  // namespace

// ---- Inventory page lists ----
// The pause menu's Inventory and Spells lists, drawn by the port over the game's own (spitzdano, 2026-11-03: tabs on LB / RB, a sort on Y,
// the Details switch on X, group headings, a highlighted row's wash, a scroll bar; the pieces are Codex's, art/menu). The game's list stays
// as it is (its rows are the items and what A, X and the rest do to them; its highlight is the cursor) but is not drawn: its Render is
// skipped (the hooks on func_800289C8, WidgetFastScrollMenu::Render, and WidgetScrollMenu::Render: aidyn_hide_list) while a list of the
// port's is up. The port reads the rows each frame (scroll menu substruct +0x40: rows +0x18, highlight +0x1E, count +0x20; an inventory row
// SMIItem: ItemInstance +0x7C, quantity +0x80, wearer +0x81; a spells row WidgetSpellEntry: SpellInstance +0x7C, icon widget +0x88 whose
// Borg8 is +0x6C), shows those of the tab, in the order of the Y sort, and moves the game's highlight itself (the D-pad and the left stick's
// up / down never reach the game while the list is up: aidyn::input::set_menu_keys), so A, Z and the rest act on the row it is on.
extern "C" int aidyn_hide_list(uint8_t* rdram, recomp_context* ctx) {
    const gpr widget = (gpr)(int32_t)(uint32_t)ctx->r4;
    if (widget != 0) {  // a shop's two lists (the port draws them as one)
        const gpr shop = shop_barter(rdram);
        if (shop != 0) {
            for (int off : { 0x80, 0x84 }) {
                const gpr w = MEM_W(off, shop);
                if (heap_pointer(w) && widget == MEM_W(0x80, w)) return 1;
            }
        }
    }
    if (widget != 0) {  // a trainer's two lists, and the party's (the port draws one list for them)
        const gpr tw = trainer_menu(rdram);
        if (tw != 0) {
            for (int off : { 0x7C, 0x80 }) {
                const gpr w = MEM_W(off, tw);
                if (heap_pointer(w) && widget == MEM_W(0x80, w)) return 1;
            }
            if (heap_pointer(doll_lists)) {
                for (uint32_t off : { 0x94u, 0x98u, 0x9Cu, 0xA0u }) {
                    const gpr list = MEM_W(off, doll_lists);
                    if (heap_pointer(list) && widget == MEM_W(0x80, list)) return 1;
                }
            }
        }
    }
    if (widget == 0 || !aidyn::settings::graphics().tabbed_lists || !heap_pointer(doll_lists)) return 0;
    // The game's own lists are never drawn while the port's stand for them, also while the page opens and slides away (the overlay itself
    // is only drawn once the page is seen): the pause menu proper (state 7, or 3 in a fight) with its lists up, none after a battle.
    const gpr big = MEM_W(0, (gpr)(int32_t)0x800D9558);  // gGlobals.BigAssMenu: the pause menu is up
    const uint32_t state = MEM_BU(0, (gpr)(int32_t)0x800D9550);
    if (treasure_party_list(rdram, doll_lists) != 0 && widget == MEM_W(0x80, MEM_W(0x94, doll_lists))) return 1;  // Treasure: the party's list
    if (!heap_pointer(big) || !(((state == 7 || state == 3 || state == 12) && MEM_W(0xA8, doll_lists) == 0) || after_battle(rdram, doll_lists))) return 0;  // (12: the pause menu closing)
    for (uint32_t off : { 0x94u, 0x98u, 0x9Cu }) {  // the inventory, spells and skills lists of the doll page's lists widget
        const gpr list = MEM_W(off, doll_lists);
        if (heap_pointer(list) && widget == MEM_W(0x80, list)) return 1;
    }
    if (after_battle(rdram, doll_lists)) {  // the Stats page's list (the port draws its attributes)
        const gpr stats = MEM_W(0xA0, doll_lists);
        if (heap_pointer(stats) && widget == MEM_W(0x80, stats)) return 1;
    }
    return 0;
}

// The pause menu's pages are the Inventory, Spells and Character (the skills list with the attributes above it): the Stats page is
// the game's last, so its page count is 3 while a page is turned (before DollMenuLists::LRToggle, func_80031620) and 4 again for the
// rest, the destructor (func_80030B68) above all, which frees the Stats list too. After a battle (the Train state) the Stats page stays.
extern "C" void aidyn_doll_toggle(uint8_t* rdram, gpr lists) {
    if (!aidyn::settings::graphics().tabbed_lists || !heap_pointer(lists)) return;
    const uint32_t state = MEM_BU(0, (gpr)(int32_t)0x800D9550);
    if (state != 7 && state != 3) return;
    const gpr stat = MEM_W(0xA0, lists);
    if (MEM_BU(0x92, lists) == 4 && heap_pointer(stat) && MEM_W(0x7C + 4 * 3, lists) == stat) MEM_BU(0x92, lists) = 3;
}
extern "C" void aidyn_doll_dtor(uint8_t* rdram, gpr lists);
extern "C" void aidyn_doll_update(uint8_t* rdram, gpr lists) {  // before DollMenuLists::UpdateMenus (func_8003159C): all four pages are refreshed
    aidyn_doll_dtor(rdram, lists);
}
extern "C" void aidyn_doll_dtor(uint8_t* rdram, gpr lists) {
    if (!heap_pointer(lists)) return;
    const gpr stat = MEM_W(0xA0, lists);
    if (MEM_BU(0x92, lists) == 3 && heap_pointer(stat) && MEM_W(0x7C + 4 * 3, lists) == stat) MEM_BU(0x92, lists) = 4;
}

// In a shop LT and RT turn the party as they do on the inventory page and at a trainer (#85: a player couldn't change characters
// while buying, to compare with what each one wears). The doll page's C-left and C-right (WidgetDollMenu's CLeftFunc and CRightFunc,
// func_8003E1C8 and func_8003E1F4, vtable 0x800CF3D0; LT and RT in a menu, src/main/input.cpp) call WidgetDollMenu::CHorizontal
// (func_8003054C, 0 from C-left, 1 from C-right) only while no barter widget is up (+0x90), so a shop never turned, though the arrows
// beside the portraits and the Help book said it would. Nothing in a shop depends on who is chosen: what is bought goes into the party's
// pack (WidgetBarter::AFunc: PARTY->Inventory), the prices are the party's best merchant's (Party::Barter, once, as the shop opens),
// and the Sell list is the inventory list CHorizontal refreshes anyway (DollMenuLists::invMenu, the barter's +0x84). Turned, the
// portraits, name and hit points are the chosen member's, their worn things head the Sell list (the game's SortA), and the Details card
// compares with what they wear (page_sheet: gPartyPicker). Only a shop (invType +0x8C 0): a treasure screen stays as the game has it.
extern "C" void func_8003054C(uint8_t* rdram, recomp_context* ctx);  // WidgetDollMenu::CHorizontal(this, dir)
extern "C" int aidyn_shop_party_turn(uint8_t* rdram, recomp_context* ctx, uint32_t dir) {
    const gpr doll = (gpr)(int32_t)(uint32_t)ctx->r4;
    if (!heap_pointer(doll) || MEM_BU(0, (gpr)(int32_t)0x800D9550) != 6) return 0;  // gGlobals.pauseMenuState 6: a shop or a treasure screen
    const gpr barter = MEM_W(0x90, doll);
    if (!heap_pointer(barter) || barter != barter_widget || MEM_BU(0x8C, barter) != 0) return 0;
    call_game(rdram, ctx, func_8003054C, (uint32_t)doll, dir);  // (its own checks: the portraits still turning, a party of one)
    return 1;
}

namespace {
    struct ListEntry {
        gpr row = 0;
        gpr thing = 0;        // its ItemInstance / SpellInstance
        int index = 0;        // the row's place in the game's array
        int tab = 0;          // the tab it is under (1..)
        int group = 0;        // the heading it sorts under
        bool heading = false;
        std::string text;     // a heading's words, or the name
        std::string lname;
        uint32_t key = 0;     // what the row is (an item's or a spell's ID, a skill's type << 8 | number): the cursor stays on it
        int level = 0, mod = 0;  // a skill's level and what changes it
        uint16_t item = 0;    // an inventory row's item ID (its icon)
        gpr icon = 0;         // a spell row's icon (Borg8)
        gpr portrait = 0;     // the wearer's portrait (Borg8)
        gpr portrait_widget = 0;  // the game's own widget for it (SMIItem userPortrait)
        std::string qty, right;
        std::vector<std::pair<std::string, std::string>> tags;  // gear: what it does, by rank (long, short), shown at the right as room allows
        bool worn = false;
        bool usable = false;  // a skill row the game lets A open outside a fight (Alchemist, Healer, Mechanic)
    };
    struct ListUi {
        int tab = 0, top = 0;
        int last_highlight = -1;
        gpr last_list = 0;
        gpr cursor_thing = 0;     // what the cursor was on, to keep it there when the game rebuilds the list (an equip, a member switch)
        uint32_t cursor_id = 0;
        int cursor_index = 0;
        uint32_t cursor_key = 0;
    } list_ui[3];
    // A shop's list (Buy and Sell) keeps its own tab, apart from the pause inventory's (list_ui[0]: the Sell list is the same game widget),
    // and starts on All in each shop (#85): the tab chosen at one keeper's, or in the pause menu, stayed chosen at the next keeper's, whose
    // stock then looked thin. The sort is a setting (graphics.inventory_sort) and a shop's is always by type, so neither changes.
    ListUi shop_list_ui;

    constexpr int kInventoryTabs = 7, kSpellTabs = 6, kSkillTabs = 3;
    bool hover_moved_over_rows[3] = {};
    constexpr float kListX0 = 160.0f, kListX1 = 296.0f, kTabsY = 99.0f, kChipY = 115.5f, kRowsY = 125.0f, kRowsBottom = 205.5f, kListRowStep = 8.8f;
    constexpr float kCharRowsY = 133.0f, kCharChipY = 121.0f;  // the Character page: its list, and the Details chip on the experience line
    constexpr float kCharRowsYBattle = 101.0f;                   // the Character page after a battle (no attributes row): its list

    int inventory_tab_of(uint32_t type) {
        switch (type) {
        case 7: return 1;
        case 5: case 6: case 9: case 10: case 11: case 14: case 15: return 2;
        case 12: case 19: return 3;
        case 13: case 17: return 4;
        case 16: return 5;
        default: return 6;
        }
    }
    const char* inventory_group_name(int rank) {
        static const char* const names[] = { "Weapons", "Armour", "Shields", "Helmets", "Cloaks", "Gloves", "Belts", "Boots", "Rings", "Amulets",
                                              "Wands", "Potions", "Scrolls", "Items", "Key items", "Other" };
        return names[std::clamp(rank, 0, 15)];
    }
    const char* spell_school_name(int school) {
        static const char* const names[] = { "Chaos", "Elemental", "Naming", "Necromancy", "Other", "Star" };
        return names[std::clamp(school, 0, 5)];
    }
    int spell_tab_of(int school) {  // Elemental, Chaos, Naming, Necromancy, Star
        switch (school) {
        case 1: return 1;
        case 0: return 2;
        case 2: return 3;
        case 3: return 4;
        case 5: return 5;
        default: return 1;
        }
    }

    // The party member's portrait (CharSheet +0x44), or 0.
    gpr wearer_portrait(uint8_t* rdram, uint32_t who) {
        const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
        const gpr sheet = heap_pointer(party) && who < 4 ? MEM_W(4 * who, party) : 0;
        const gpr portrait = heap_pointer(sheet) ? MEM_W(0x44, sheet) : 0;
        return heap_pointer(portrait) ? portrait : 0;
    }

    // The right-hand number: what a weapon or armour does (carried ones from the game's database).
    std::string inventory_stat(uint8_t* rdram, gpr row, gpr item, uint32_t type, uint32_t id) {
        const bool carried = MEM_BU(0x81, row) == 0xFF;
        const gpr ram = carried && (type == 5 || type == 6 || type == 7) ? database_entry(rdram, type, id) : 0;
        if (type == 7) {
            const int v = carried ? (ram != 0 ? (int)MEM_BU(0x1B, ram) : -1) : (int)MEM_BU(0x26, item);
            return v >= 0 ? "Dmg " + std::to_string(v) : "";
        }
        if (type == 5 || type == 6) {
            const int v = carried ? (ram != 0 ? (int)MEM_BU(0x1C, ram) : -1) : (int)MEM_BU(0x25, item);
            return v >= 0 ? "Prot " + std::to_string(v) : "";
        }
        return "";
    }

    std::string text_widget_string(uint8_t* rdram, gpr widget);  // (below)

    std::vector<ListEntry> list_collect(uint8_t* rdram, int kind, gpr list) {
        std::vector<ListEntry> out;
        const gpr menu = MEM_W(0x80, list);
        const gpr sub = heap_pointer(menu) ? MEM_W(0x40, menu) : 0;
        const gpr items = heap_pointer(sub) ? MEM_W(0x18, sub) : 0;
        const uint32_t count = heap_pointer(sub) ? MEM_HU(0x20, sub) : 0;
        if (!heap_pointer(items) || count > 220) return out;
        for (uint32_t i = 0; i < count; i++) {
            const gpr row = MEM_W(4 * i, items);
            if (!heap_pointer(row)) continue;
            const gpr thing = MEM_W(0x7C, row);
            if (!heap_pointer(thing)) continue;
            ListEntry e;
            e.row = row;
            e.thing = thing;
            e.index = (int)i;
            e.text = game_string(rdram, MEM_W(4, thing));
            e.lname = e.text;
            for (char& c : e.lname) c = (char)std::tolower((unsigned char)c);
            if (kind == 0) {
                const uint32_t id = MEM_HU(0, thing), type = id >> 8, user = MEM_BU(0x81, row), quantity = MEM_BU(0x80, row);
                e.item = (uint16_t)id;
                e.key = id;
                e.tab = inventory_tab_of(type);
                e.group = type_rank(type);
                e.worn = user != 0xFF;
                // The picture the game's own row shows: its portrait widget's (SMIItem userPortrait +0x84, Borg8 at +0x6C), the party portrait
                // (not the character sheet's own +0x44, another picture of them cropped differently, which looked stretched).
                const gpr pw = e.worn ? MEM_W(0x84, row) : 0;
                const gpr pb = heap_pointer(pw) ? MEM_W(0x6C, pw) : 0;
                e.portrait = heap_pointer(pb) ? pb : (e.worn ? wearer_portrait(rdram, user) : 0);
                e.portrait_widget = heap_pointer(pw) && heap_pointer(pb) ? pw : 0;
                // The count is what the game shows: the row's quantity text widget (SMIItem +0x8C), which it keeps current as a stack is split
                // (equipping one of "2 Dagger" leaves "1 Dagger"). The row's own quantity byte (+0x80) is only what it was built with and stayed 2:
                // a tester's 2 Leather Boots, one worn by Brenna, still read "2 Leather Boots" under her pair.
                int shown = (int)quantity;
                const gpr qtext = MEM_W(0x8C, row);
                if (heap_pointer(qtext)) {
                    const std::string t = text_widget_string(rdram, qtext);
                    if (!t.empty()) shown = std::atoi(t.c_str());
                }
                if (shown > 1) e.qty = std::to_string(shown);
                e.right = inventory_stat(rdram, row, thing, type, id);
                if (is_gear(type)) e.tags = gear_tags(rdram, thing, id);
            } else if (kind == 2) {
                // WidgetSkillInfo: varU16 +0x5E type << 8 | subtype (0 a skill, 1 a weapon skill, 2 the shield); its icon widget +0x80,
                // level text +0x84 (varU16: the level), modifier text +0x88 (varU16: the change, or no widget)
                const uint32_t kv = MEM_HU(0x5E, row), type = kv >> 8, sub = kv & 0xFF;
                const gpr table = MEM_W(0, (gpr)(int32_t)0x800E2FC4);  // weapon_strings
                e.key = kv;
                e.tab = type == 0 ? 1 : 2;
                e.group = type == 0 ? 0 : 1;
                e.text = type == 0 ? skill_name((int)sub) : type == 1 ? (heap_pointer(table) && sub < 32 ? game_string(rdram, MEM_W(4 * sub, table)) : "") : "Shield";
                e.lname = e.text;
                for (char& c : e.lname) c = (char)std::tolower((unsigned char)c);
                const gpr value = MEM_W(0x84, row), modifier = MEM_W(0x88, row), widget = MEM_W(0x80, row);
                e.level = heap_pointer(value) ? (int)(int16_t)MEM_HU(0x5E, value) : 0;
                e.mod = heap_pointer(modifier) ? (int)(int16_t)MEM_HU(0x5E, modifier) : 0;
                const gpr borg = heap_pointer(widget) ? MEM_W(0x6C, widget) : 0;
                e.icon = heap_pointer(borg) ? borg : 0;
                e.usable = heap_pointer(value) && MEM_W(0x18, value) != 0 && MEM_BU(0, (gpr)(int32_t)0x800D9550) == 7;  // (the value widget's A function: get_crafting_menu)
            } else {
                const uint32_t school = MEM_BU(0x15, thing);
                e.key = MEM_HU(0, thing);
                e.tab = spell_tab_of((int)school);
                e.group = e.tab;
                const gpr widget = MEM_W(0x88, row);
                const gpr borg = heap_pointer(widget) ? MEM_W(0x6C, widget) : 0;
                e.icon = heap_pointer(borg) ? borg : 0;
                e.qty = std::to_string(MEM_BU(0x14, thing));
                e.right = "ST " + std::to_string(MEM_BU(0x17, thing));
            }
            out.push_back(std::move(e));
        }
        return out;
    }

    // square: a picture that isn't square (a portrait; the game's own rows show them squashed) is cropped to a square from its top middle, not stretched.
    // yk: the vertical scale over the horizontal one when the picture's units aren't square (a window wider than 4:3: hs != vs).
    gpr draw_borg_icon(uint8_t* rdram, recomp_context* ctx, gpr g, gpr icon, float x, float y, float size, int alpha, bool square = false, float yk = 1.0f) {
        if (!heap_pointer(icon)) return g;
        const uint32_t iw = MEM_HU(0x0A, icon), ih = MEM_HU(0x0C, icon);
        if (iw == 0 || ih == 0 || iw > 1024 || ih > 1024) return g;
        static const bool log = std::getenv("AIDYN_LIST_LOG") != nullptr;
        if (log && square) fprintf(stderr, "list portrait %08X: %u x %u (units %.2f x %.2f)\n", (uint32_t)icon, iw, ih, size, size * yk);
        if (square && iw != ih) {
            const uint32_t m = std::min(iw, ih), x0 = (iw - m) / 2;
            return (gpr)(int32_t)call_game_stack(rdram, ctx, N64BorgImageDraw, (uint32_t)g, (uint32_t)icon, f32_bits(x), f32_bits(y),
                                                 { x0, 0, x0 + m, m, f32_bits(size / m), f32_bits(size * yk / m), 255, 255, 255, (uint32_t)alpha });
        }
        return (gpr)(int32_t)call_game_stack(rdram, ctx, N64BorgImageDraw, (uint32_t)g, (uint32_t)icon, f32_bits(x), f32_bits(y),
                                             { 0, 0, iw, ih, f32_bits(size / iw), f32_bits(size * yk / ih), 255, 255, 255, (uint32_t)alpha });
    }
}

// A take on the Treasure screen (#85: "When picking up reagents from the field ... it should snap to that item in your inventory so you
// can see how much you have picked up and currently have"). Every item picked up in the field comes through that screen: the herbs, spices
// and gemstones of a plant or a vein as a loot list of one (get_loot_reagent), a chest's, a sack's or a pile's contents, a fight's loot.
// A takes the whole row; the game then puts the party list's highlight on the carried row it went to (WidgetBarter::AFunc, func_8003D7CC,
// calls m8003d674 = func_80035E74 on the party's list: aidyn.us.toml hook, after that call; s3 = this, s2 = where the item's ID is). The
// game's own list showed it there; the port's list kept its cursor on the item it was on before (the "cursor stays on the item" rule in
// list_overlay), and under another tab, so the new count wasn't to be seen. The cursor now follows the take: onto that row, its tab shown
// (All stays All). The party list's InitMenu after this hook (m80044a94) only updates the rows it already has, so the instance kept here
// stays the row's. When the take empties the loot list, m80044a94 also calls RightFunc (func_8003D538, whose delay slot at 0x8003D590 sets
// description = unk84: the decomp's itemWidget is wrong), so the cursor comes over to the party list and a lone herb, spice or gem's row is
// the plain chosen row; the violet mark without the wash (list_overlay's sel) shows only while a chest's or a fight's other items are left.
// list_ui[0] is kept between openings, so the pause menu's Inventory page (and a shop, which shares it) opens on the same item afterwards,
// the latest take's if there were several; one used up since isn't found, and the page opens on that tab (where the game's own highlight
// is if that row is in it, else its first row; All if the tab is empty). A shop's Buy (invType 0, which takes the same path) is left
// alone: a purchase isn't a pickup, and the shop's own list (list_ui[0], drawing Buy then) would be pulled onto the keeper's row of that
// ID. With tabbed_lists or Button prompts off the port's lists aren't drawn (the game's own already follows the take), and what is kept
// here goes unused.
extern "C" void aidyn_treasure_taken(uint8_t* rdram, gpr barter, gpr id_at) {
    if (!heap_pointer(barter) || MEM_BU(0x8C, barter) == 0) return;
    const uint32_t id = MEM_HU(0, id_at);
    const gpr party = MEM_W(0x84, barter);  // the party's list (WidgetInvShop): the Inventory page's own
    const gpr menu = heap_pointer(party) ? MEM_W(0x80, party) : 0;
    const gpr sub = heap_pointer(menu) ? MEM_W(0x40, menu) : 0;
    const gpr items = heap_pointer(sub) ? MEM_W(0x18, sub) : 0;
    if (!heap_pointer(items)) return;
    const uint32_t hl = MEM_HU(0x1E, sub);
    const gpr row = hl < MEM_HU(0x20, sub) ? MEM_W(4 * hl, items) : 0;
    const gpr thing = heap_pointer(row) ? MEM_W(0x7C, row) : 0;
    if (!heap_pointer(thing) || MEM_HU(0, thing) != id) return;  // (the game found no row for it and left its highlight: so does the port)
    ListUi& ui = list_ui[0];
    const int tab = inventory_tab_of(id >> 8);
    if (ui.tab != 0 && ui.tab != tab) { ui.tab = tab; ui.top = 0; }
    ui.cursor_thing = thing;
    ui.cursor_key = id;
    ui.cursor_index = (int)hl;
    treasure_taken = thing;
}

namespace {
// The Character page's top: the six attributes (name, value, what the equipment takes or gives) and the experience to the next level, read
// from the game's own Stats page (its rows are SMStatItem: the value's text widget +0x84, the change's +0x88, each with the number in varU16 +0x5E;
// the experience lines are WidgetStatTrain's text widgets: total +0x98, to the next level +0x9C). The game keeps that page up to date as
// before (the pause menu's pages no longer reach it), so nothing here is worked out.
std::string text_widget_string(uint8_t* rdram, gpr widget) {
    const gpr sub = heap_pointer(widget) ? MEM_W(0x40, widget) : 0;
    const gpr str = heap_pointer(sub) ? MEM_W(0, sub) : 0;
    return heap_pointer(str) ? game_string(rdram, str) : std::string();
}

gpr character_strip(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o, int alpha, float yk) {
    (void)yk;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    auto X = [&](float tx) { return (o.x + tx * o.sx) / hs; };
    auto Y = [&](float ty) { return (o.y + ty * o.sy) / vs; };
    const gpr stat_menu = heap_pointer(doll_lists) ? MEM_W(0xA0, doll_lists) : 0;
    const gpr scroll = heap_pointer(stat_menu) ? MEM_W(0x80, stat_menu) : 0;
    const gpr sub = heap_pointer(scroll) ? MEM_W(0x40, scroll) : 0;
    const gpr rows = heap_pointer(sub) ? MEM_W(0x18, sub) : 0;
    const uint32_t count = heap_pointer(sub) ? MEM_HU(0x20, sub) : 0;
    if (!heap_pointer(rows) || count == 0 || count > 8) return g;
    static const char* const names[] = { "Int", "Wil", "Dex", "End", "Str", "Sta" };
    const uint32_t ink = 0x825050, brown = 0x7B5560, hot = 0x4B3174;
    const float x0 = 161.0f, w = (296.0f - 161.0f) / 6.0f;
    {  // Codex's plates behind the six columns (v2): quiet ones, and the chosen attribute's violet one
        g = prompt_state(rdram, g, alpha);
        for (int i = 0; i < 6; i++) {
            const bool chosen = chr_ui.strip && chr_ui.stat == i;
            const float cx = x0 + w * ((float)i + 0.5f);
            g = page_pic(rdram, g, o, branding_index(chosen ? "mc_stat_on" : "mc_stat"), cx - 11.0f, 98.6f, cx + 11.0f, 119.6f);
        }
    }
    g = ctl_state(rdram, ctx, g);
    for (uint32_t i = 0; i < count && i < 6; i++) {
        const gpr row = MEM_W(4 * i, rows);
        if (!heap_pointer(row)) continue;
        const gpr value = MEM_W(0x84, row), diff = MEM_W(0x88, row);
        const int v = heap_pointer(value) ? (int)(int16_t)MEM_HU(0x5E, value) : 0;
        const int d = heap_pointer(diff) ? (int)(int16_t)MEM_HU(0x5E, diff) : 0;
        const float cx = x0 + w * (i + 0.5f);
        g = ctl_text(rdram, ctx, g, names[i], X(cx), Y(99.4f), 0.46f, brown, alpha, false, true);
        g = ctl_text(rdram, ctx, g, std::to_string(v), X(cx), Y(104.0f), 0.86f, chr_ui.strip && (int)i == chr_ui.stat ? hot : ink, alpha, false, true);
        if (d != 0) g = ctl_text(rdram, ctx, g, "(" + std::string(d > 0 ? "+" : "") + std::to_string(d) + ")", X(cx), Y(112.6f), 0.46f, d > 0 ? 0x2F6B3A : 0x8E2323, alpha, false, true);
    }
    // The line under them: the experience, or what the chosen attribute costs, or what was refused.
    const std::string next = text_widget_string(rdram, MEM_W(0x9C, stat_menu));
    const std::string total = text_widget_string(rdram, MEM_W(0x98, stat_menu));
    const bool kb = aidyn::input::keyboard_last();
    const std::string a_key = kb ? keys_of(aidyn::controls::kA, false) : pad_name("A"), b_key = kb ? keys_of(aidyn::controls::kB, false) : pad_name("B");
    std::string line = next.empty() ? std::string() : "Next level " + next + (total.empty() ? "" : "   Total " + total);
    if (line.size() > 27 && !next.empty()) line = "Next level " + next;  // (the Details chip is right of it: a long total doesn't fit beside it)
    uint32_t colour = ink;
    if (chr_ui.msg_frames > 0) {
        line = chr_ui.msg;
        colour = 0x8E2323;
    } else if (chr_ui.strip) {
        const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
        const uint32_t who = MEM_BU(0x91, doll_lists);
        const gpr sheet = heap_pointer(party) && who < 4 ? MEM_W(4 * who, party) : 0;
        const gpr stats = heap_pointer(sheet) ? MEM_W(0x18, sheet) : 0, exp = heap_pointer(sheet) ? MEM_W(0x14, sheet) : 0;
        if (heap_pointer(stats) && heap_pointer(exp)) {
            const int32_t price = (int32_t)call_game(rdram, ctx, get_stat_train_price, (uint32_t)stats, (uint32_t)chr_ui.stat);
            static const char* const full[] = { "Intelligence", "Willpower", "Dexterity", "Endurance", "Strength", "Stamina" };
            if (chr_ui.confirm == chr_ui.stat) {
                line = std::string("Train ") + full[chr_ui.stat] + " for " + std::to_string(price) + " XP?  " + a_key + ": yes  " + b_key + ": no";
                colour = hot;
            } else {
                line = a_key + ": train for " + std::to_string(price) + " XP   (you have " + std::to_string(MEM_W(8, exp)) + ")";
            }
        }
    }
    if (!line.empty()) g = ctl_text(rdram, ctx, g, line, X(162.0f), Y(kCharChipY + 1.6f), 0.5f, colour, alpha);
    return g;
}

// The card for the chosen attribute (Details on, the attributes row chosen): what it is now and what the next point costs.
gpr draw_attribute_card(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o, int stat) {
    static const char* const full[] = { "Intelligence", "Willpower", "Dexterity", "Endurance", "Strength", "Stamina" };
    const gpr stat_menu = heap_pointer(doll_lists) ? MEM_W(0xA0, doll_lists) : 0;
    const gpr scroll = heap_pointer(stat_menu) ? MEM_W(0x80, stat_menu) : 0;
    const gpr sub = heap_pointer(scroll) ? MEM_W(0x40, scroll) : 0;
    const gpr rows = heap_pointer(sub) ? MEM_W(0x18, sub) : 0;
    const gpr row = heap_pointer(rows) && stat >= 0 && stat < 6 && (uint32_t)stat < MEM_HU(0x20, sub) ? MEM_W(4 * stat, rows) : 0;
    const gpr value = heap_pointer(row) ? MEM_W(0x84, row) : 0, diff = heap_pointer(row) ? MEM_W(0x88, row) : 0;
    const int v = heap_pointer(value) ? (int)(int16_t)MEM_HU(0x5E, value) : 0, d = heap_pointer(diff) ? (int)(int16_t)MEM_HU(0x5E, diff) : 0;
    const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
    const uint32_t who = heap_pointer(doll_lists) ? MEM_BU(0x91, doll_lists) : 0;
    const gpr sheet = heap_pointer(party) && who < 4 ? MEM_W(4 * who, party) : 0;
    const gpr stats = heap_pointer(sheet) ? MEM_W(0x18, sheet) : 0, exp = heap_pointer(sheet) ? MEM_W(0x14, sheet) : 0;
    std::vector<std::pair<std::string, std::string>> facts;
    facts.push_back({ "Now", std::to_string(v) + (d != 0 ? " (" + std::string(d > 0 ? "+" : "") + std::to_string(d) + ")" : "") });
    if (heap_pointer(stats) && heap_pointer(exp)) {
        const bool capped = (call_game(rdram, ctx, func_8007B5A4, (uint32_t)stats, (uint32_t)stat) & 0xFF) != 0;
        facts.push_back({ "Next point", capped ? "at its limit" : std::to_string((int32_t)call_game(rdram, ctx, get_stat_train_price, (uint32_t)stats, (uint32_t)stat)) + " XP" });
        facts.push_back({ "Your XP", std::to_string(MEM_W(8, exp)) });
    }
    return draw_text_card(rdram, ctx, g, o, stat >= 0 && stat < 6 ? full[stat] : "", "Attribute",
                          "Raise it with experience, a point at a time, each costing more than the one before. Equipment and spells can lower or raise it "
                          "for a while: the number in brackets.", facts);
}

// The Stats page after a battle (the first page of the Train screen: the attributes are trained here, A on the one the game's list has the
// cursor on): a title of the port's, the six attributes as a column (#84: a row read left to right, chosen with Up and Down, misled), the
// chosen one on the lists' violet wash, what it costs, and the experience as a short ledger. Up and down, A and the page turns are the
// game's own; the list under it is not drawn (aidyn_hide_list).
gpr stats_page_after_battle(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o, gpr lists) {
    const int alpha = o.alpha;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    auto X = [&](float tx) { return (o.x + tx * o.sx) / hs; };
    auto Y = [&](float ty) { return (o.y + ty * o.sy) / vs; };
    // (a row's top at a whole unit, as the lists' rows: the wash and the words keep the same places in every row)
    auto snap_row = [&](float y) { return (std::round(Y(y)) * vs - o.y) / o.sy; };
    const gpr stat_menu = MEM_W(0xA0, lists);
    const gpr scroll = heap_pointer(stat_menu) ? MEM_W(0x80, stat_menu) : 0;
    const gpr sub = heap_pointer(scroll) ? MEM_W(0x40, scroll) : 0;
    if (!heap_pointer(sub)) return g;
    const uint32_t hl = MEM_HU(0x1E, sub);
    const gpr rows = MEM_W(0x18, sub);
    const uint32_t count = std::min<uint32_t>(MEM_HU(0x20, sub), 6);
    const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
    const uint32_t who = MEM_BU(0x91, lists);
    const gpr sheet = heap_pointer(party) && who < 4 ? MEM_W(4 * who, party) : 0;
    const gpr exp = heap_pointer(sheet) ? MEM_W(0x14, sheet) : 0, stats = heap_pointer(sheet) ? MEM_W(0x18, sheet) : 0;
    const uint32_t brown = 0x7B5560, ink = 0x825050, hot = 0x4B3174;
    constexpr float kTop = 99.0f, kStep = 10.0f;  // the column's first row (under the title) and its rows' spacing
    const float cost_y = kTop + 6.0f * kStep + 2.0f, rule_y = cost_y + 8.5f, ledger_y = rule_y + 6.0f;
    {  // the title, the chosen row's wash, and the rule between the column and the ledger
        const int title_l = branding_index("att_title_l"), title_r = branding_index("att_title_r");
        g = prompt_state(rdram, g, alpha);
        if (title_l >= 0 && title_r >= 0) {
            const auto& il = aidyn::branding::kImages[title_l];
            const float w = (float)il.w * 2.0f, x0 = 228.5f - w / 2.0f;
            g = page_pic(rdram, g, o, title_l, x0, 77.0f, x0 + il.w, 77.0f + (float)il.h);
            g = page_pic(rdram, g, o, title_r, x0 + il.w, 77.0f, x0 + w, 77.0f + (float)il.h);
        }
        if (hl < count) {
            const float y = snap_row(kTop + (float)hl * kStep);
            g = page_pic(rdram, g, o, branding_index("mc_hl"), kListX0, y - 0.5f, kListX1, y + 8.5f);
        }
        g = page_pic(rdram, g, o, branding_index("mt_rule"), 163.0f, rule_y, 294.0f, rule_y + 1.6f);
        g = ctl_state(rdram, ctx, g);
    }
    static const char* const names[] = { "Intelligence", "Willpower", "Dexterity", "Endurance", "Strength", "Stamina" };
    constexpr float kRowScale = 0.58f, kRowDy = 1.2f;  // (the lists' rows: name and number share a size, so a baseline)
    for (uint32_t i = 0; heap_pointer(rows) && i < count; i++) {
        const gpr row = MEM_W(4 * i, rows);
        if (!heap_pointer(row)) continue;
        const gpr value = MEM_W(0x84, row), diff = MEM_W(0x88, row);
        const int v = heap_pointer(value) ? (int)(int16_t)MEM_HU(0x5E, value) : 0;
        const int d = heap_pointer(diff) ? (int)(int16_t)MEM_HU(0x5E, diff) : 0;
        const bool sel = i == hl;
        const float y = snap_row(kTop + (float)i * kStep);
        g = ctl_text(rdram, ctx, g, names[i], X(kListX0 + 8.0f), Y(y + kRowDy), kRowScale, sel ? hot : brown, alpha);
        g = ctl_text(rdram, ctx, g, std::to_string(v), X(kListX1 - 42.0f), Y(y + kRowDy), kRowScale, sel ? hot : ink, alpha, true);
        if (d != 0) g = ctl_text(rdram, ctx, g, "(" + std::string(d > 0 ? "+" : "") + std::to_string(d) + ")", X(kListX1 - 26.0f), Y(y + kRowDy), 0.5f, d > 0 ? 0x2F6B3A : 0x8E2323, alpha, true);
    }
    // what the chosen attribute's next point costs (A trains it: the game's own, with its question)
    if (hl < count && heap_pointer(stats)) {
        const bool capped = (call_game(rdram, ctx, func_8007B5A4, (uint32_t)stats, hl) & 0xFF) != 0;
        const int32_t price = (int32_t)call_game(rdram, ctx, get_stat_train_price, (uint32_t)stats, hl);
        const std::string a_key = aidyn::input::keyboard_last() ? keys_of(aidyn::controls::kA, false) : pad_name("A");
        const std::string line = capped ? std::string(names[hl]) + " is as high as it goes" : a_key + ": train for " + std::to_string(price) + " XP";
        g = ctl_text(rdram, ctx, g, line, X(164.0f), Y(cost_y), 0.5f, capped ? brown : ink, alpha);
    }
    // the experience: what is to spend, the total, and what the next level asks
    const std::string total = text_widget_string(rdram, MEM_W(0x98, stat_menu)), next = text_widget_string(rdram, MEM_W(0x9C, stat_menu));
    struct Line { const char* label; std::string value; };
    const Line lines[] = { { "XP to spend", heap_pointer(exp) ? std::to_string((int32_t)MEM_W(8, exp)) : std::string() },
                           { "Total XP", total }, { "Next level at", next } };
    float y = ledger_y;
    for (const Line& l : lines) {
        if (l.value.empty()) continue;
        g = ctl_text(rdram, ctx, g, l.label, X(164.0f), Y(y), 0.5f, brown, alpha);
        g = ctl_text(rdram, ctx, g, l.value, X(293.0f), Y(y), 0.5f, ink, alpha, true);
        y += 9.0f;
    }
    // where the D-pad goes (Attributes, Character, Spells turn in that order)
    g = ctl_text(rdram, ctx, g, "Spells", X(228.0f), Y(208.4f), 0.45f, brown, alpha);
    g = ctl_text(rdram, ctx, g, "Character", X(294.0f), Y(208.4f), 0.45f, brown, alpha, true);
    return g;
}
}  // namespace

namespace {
gpr list_overlay(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o, int kind, gpr list, uint32_t keys, gpr shop, gpr trainer) {
    ListUi& ui = shop ? shop_list_ui : list_ui[kind];
    if (shop && barter_new) { barter_new = false; ui = ListUi{}; }  // a new shop: All, at the top, the game's own highlight
    // The skills list is the Character page: the six attributes and the experience above it, no tabs, headings or sort (the Stats page is
    // left out of the pause menu's pages: aidyn_doll_toggle), so its list starts lower and its Details chip sits on the experience line.
    const bool tr = trainer != 0;  // a trainer: spells and skills as two tabs; its rows are the trainer's, costs in XP
    const bool chr = kind == 2 && !tr;
    // The attributes row and its experience line: not after a battle (#84), where the Attributes page before this one has them; there the
    // list starts under the title.
    const bool chr_row = chr && !post_battle_ui;
    const float rows_y = chr_row ? kCharRowsY : chr ? kCharRowsYBattle : kRowsY, chip_y = chr_row ? kCharChipY : kChipY;
    const int tab_count = tr ? 2 : kind == 0 ? kInventoryTabs : kind == 1 ? kSpellTabs : chr ? 1 : kSkillTabs;
    const int alpha = o.alpha;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    const float yk = (o.sy / vs) / (o.sx / hs);
    auto X = [&](float tx) { return (o.x + tx * o.sx) / hs; };   // page texel -> the text's units
    auto Y = [&](float ty) { return (o.y + ty * o.sy) / vs; };
    auto PX = [&](float tx) { return std::round(o.x + tx * o.sx); };  // -> screen pixels
    auto PY = [&](float ty) { return std::round(o.y + ty * o.sy); };
    // A picture stretched over a rectangle of page texels.
    auto pic = [&](gpr gg, int image, float x0, float y0, float x1, float y1) {
        if (image < 0) return gg;
        const auto& img = aidyn::branding::kImages[image];
        const float px0 = PX(x0), py0 = PY(y0), px1 = PX(x1), py1 = PY(y1);
        return draw_rgba16(rdram, gg, (size_t)image, px0, py0, (px1 - px0) / (float)img.w, (py1 - py0) / (float)img.h);
    };

    // ---- the rows, the tab, the order ----
    std::vector<ListEntry> all = list_collect(rdram, kind, list);
    const gpr menu = MEM_W(0x80, list);
    const gpr sub = heap_pointer(menu) ? MEM_W(0x40, menu) : 0;
    const gpr items = heap_pointer(sub) ? MEM_W(0x18, sub) : 0;
    if (!heap_pointer(sub)) return g;  // (a list with nothing in it has no rows array: "Nothing here")
    if (ui.last_list != list) {
        ui.last_list = list;
        ui.top = 0;
        if (shop) ui.tab = 0;  // Buy and Sell turned by the D-pad (the game's own left / right): All, as the right stick and the chips turn them (#85)
    }
    hide_list_ttl = 3;
    (kind == 0 ? hide_list_a : kind == 1 ? hide_list_b : hide_list_c) = menu;

    int counts[8] = {};
    gpr tab_icon_row[8] = {};
    static const char* const skill_tab_names[] = { "All", "Skills", "Arms" };
    for (const ListEntry& e : all) {
        counts[0]++;
        counts[e.tab]++;
        if (tab_icon_row[e.tab] == 0) tab_icon_row[e.tab] = e.row;
    }
    // A shop: LB and RB are the kinds of item, as in the inventory; the right stick turns between its two lists, Buy (0) and Sell (1): whichever the cursor is in.
    int shop_side = shop ? (MEM_W(0x88, shop) == MEM_W(0x84, shop) ? 1 : 0) : 0;
    auto set_shop_side = [&](int want) {
        if (!shop || want == shop_side) return;
        const gpr stock = MEM_W(0x80, MEM_W(0x80, shop)), stock_sub = heap_pointer(stock) ? MEM_W(0x40, stock) : 0;
        if (want == 1 || (heap_pointer(stock_sub) && MEM_HU(0x20, stock_sub) > 0)) {  // (Buy only when it has stock)
            MEM_W(0x88, shop) = (int32_t)(want == 1 ? MEM_W(0x84, shop) : MEM_W(0x80, shop));
            shop_side = want;
            ui.tab = 0;
            ui.top = 0;
            rc_sound(rdram, ctx, 0x73D, 30);
        }
    };
    if (shop && (keys & (0x00020000u | 0x00040000u))) set_shop_side((keys & 0x00040000u) ? 1 : 0);
    if (tr) {  // the tabs are the trainer's lists: spells (0) and skills (1), whichever is in front
        counts[0] = counts[1] = 1;
        ui.tab = (int)std::min<uint32_t>(MEM_BU(0x84, trainer), 1);
    }
    // The Character page has no tabs, but shares list_ui[2] with a trainer's Skills list, which leaves its tab at 1: the page then showed the
    // skills without the arms until LB or RB was pressed (found with #85).
    if (chr) ui.tab = 0;
    auto& settings = aidyn::settings::graphics_rw();
    uint32_t list_keys = keys;  // what moves the list's cursor (the attributes row takes Down, and Up onto it)
    if (chr_row) {
        chr_ui.msg_frames = std::max(0, chr_ui.msg_frames - 1);
        if (chr_ui.strip) {
            list_keys &= ~(0x0800u | 0x0400u);
            const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684);
            const uint32_t who = heap_pointer(doll_lists) ? MEM_BU(0x91, doll_lists) : 0;  // DollMenuLists::partyPicker
            const gpr sheet = heap_pointer(party) && who < 4 ? MEM_W(4 * who, party) : 0;
            const gpr stats = heap_pointer(sheet) ? MEM_W(0x18, sheet) : 0, exp = heap_pointer(sheet) ? MEM_W(0x14, sheet) : 0;
            if (keys & 0x0400) { chr_ui.strip = false; chr_ui.confirm = -1; rc_sound(rdram, ctx, 0x73B, 30); }
            else if ((keys & 0x0200) && chr_ui.stat > 0) { chr_ui.stat--; chr_ui.confirm = -1; rc_sound(rdram, ctx, 0x73B, 30); }
            else if ((keys & 0x0100) && chr_ui.stat < 5) { chr_ui.stat++; chr_ui.confirm = -1; rc_sound(rdram, ctx, 0x73B, 30); }
            else if ((keys & 0x4000) && chr_ui.confirm >= 0) { chr_ui.confirm = -1; rc_sound(rdram, ctx, 0x741, 60); }
            else if ((keys & 0x8000) && heap_pointer(stats) && heap_pointer(exp)) {
                const uint32_t stat = (uint32_t)chr_ui.stat;
                const int32_t price = (int32_t)call_game(rdram, ctx, get_stat_train_price, (uint32_t)stats, stat);
                const bool capped = (call_game(rdram, ctx, func_8007B5A4, (uint32_t)stats, stat) & 0xFF) != 0;
                const uint32_t spending = MEM_W(8, exp);
                auto refuse = [&](const std::string& why) { chr_ui.msg = why; chr_ui.msg_frames = 150; chr_ui.confirm = -1; rc_sound(rdram, ctx, 0x741, 60); };
                if (capped) refuse("Already as high as it goes");
                else if (spending < (uint32_t)price) refuse("Needs " + std::to_string(price) + " XP, you have " + std::to_string(spending));
                else if (chr_ui.confirm != chr_ui.stat) { chr_ui.confirm = chr_ui.stat; rc_sound(rdram, ctx, 0x73D, 30); }
                else {
                    const int32_t before = (int32_t)call_game(rdram, ctx, func_8007B5D0, (uint32_t)stats, stat);
                    call_game(rdram, ctx, addBaseStat, (uint32_t)stats, stat, 1);
                    const int32_t after = (int32_t)call_game(rdram, ctx, func_8007B5D0, (uint32_t)stats, stat);
                    chr_ui.confirm = -1;
                    if (after == before) {
                        refuse("It won't go any higher");
                    } else {
                        MEM_W(8, exp) = spending - (uint32_t)price;
                        // The game's own follow-up (WidgetStatTrain::Purchase): its lists are rebuilt from the sheet, the HitPoints block is told.
                        MEM_BU(0x92, doll_lists) = 4;
                        call_game(rdram, ctx, func_8003159C, (uint32_t)doll_lists, who);
                        const gpr big = MEM_W(0, (gpr)(int32_t)0x800D9558);
                        const gpr psub = heap_pointer(big) ? MEM_W(0x40, big) : 0;
                        const gpr dollmenu = heap_pointer(psub) ? MEM_W(4, psub) : 0;
                        const gpr health = heap_pointer(dollmenu) ? MEM_W(0x80, dollmenu) : 0;
                        if (heap_pointer(health)) call_game(rdram, ctx, WidgetHealthGold__Update, (uint32_t)health, (uint32_t)sheet);
                        rc_sound(rdram, ctx, 0x740, 60);
                    }
                }
            }
        }
    }
    // Keys: X Details, Y the order, LB / RB the tabs.
    if (keys & 0x0004) {
        settings.details = !settings.details;
        aidyn::settings::save_bool("graphics", "details", settings.details);
    }
    if ((keys & 0x0008) && !chr) {
        settings.inventory_sort = (settings.inventory_sort + 1) % 3;
        aidyn::settings::save_number("graphics", "inventory_sort", settings.inventory_sort);
    }
    int tab_step = 0;
    if (keys & 0x0020) tab_step = -1;
    if (keys & 0x0010) tab_step = 1;
    if (tab_step != 0) {
        int t = ui.tab;
        for (int n = 0; n < tab_count; n++) {
            t = (t + tab_step + tab_count) % tab_count;
            if (t == 0 || counts[t] > 0) break;
        }
        if (t != ui.tab && tr) {  // a trainer's lists turn as the D-pad turns them (the game keeps a second index for the party's, which A trains with)
            aidyn::input::press(0x0100);
            rc_sound(rdram, ctx, 0x73D, 30);
        } else if (t != ui.tab) { ui.tab = t; ui.top = 0; rc_sound(rdram, ctx, 0x73D, 30); }
    }
    if (ui.tab != 0 && counts[ui.tab] == 0) ui.tab = 0;
    const int mode = shop || tr ? 1 : chr ? 0 : settings.inventory_sort;  // 0 as the game keeps it, 1 by type (or school), 2 by name

    std::vector<ListEntry> rows;
    for (const ListEntry& e : all) {
        if (tr || ui.tab == 0 || e.tab == ui.tab) rows.push_back(e);
    }
    std::stable_sort(rows.begin(), rows.end(), [&](const ListEntry& a, const ListEntry& b) {
        if (mode == 0) return a.index < b.index;
        if (mode == 1 && a.group != b.group) return a.group < b.group;
        if (a.lname != b.lname) return a.lname < b.lname;
        return a.index < b.index;
    });
    std::vector<ListEntry> view;  // with the headings
    {
        int groups = 0, last = -1;
        for (const ListEntry& e : rows) if (e.group != last) { groups++; last = e.group; }
        last = -1;
        for (const ListEntry& e : rows) {
            if (mode == 1 && groups > 1 && e.group != last) {
                ListEntry h;
                h.heading = true;
                h.text = kind == 0 ? inventory_group_name(e.group) : kind == 2 ? (e.group == 0 ? "Skills" : "Arms")
                                                                  : spell_school_name(e.tab == 2 ? 0 : e.tab == 1 ? 1 : e.tab == 3 ? 2 : e.tab == 4 ? 3 : 5);
                view.push_back(h);
            }
            last = e.group;
            view.push_back(e);
        }
    }
    // The cursor: the game's highlight, on a row of this view (else the first).
    const uint32_t count = MEM_HU(0x20, sub);
    uint32_t highlight = MEM_HU(0x1E, sub);
    gpr cursor = highlight < count ? MEM_W(4 * highlight, items) : 0;
    int pos = -1, first_row = -1, last_row = -1;
    for (int i = 0; i < (int)view.size(); i++) {
        if (view[i].heading) continue;
        if (first_row < 0) first_row = i;
        last_row = i;
        if (view[i].row == cursor) pos = i;
    }
    auto move_cursor = [&](int i) {
        if (i < 0 || i >= (int)view.size() || view[i].heading) return;
        MEM_HU(0x1E, sub) = (uint16_t)view[i].index;
        pos = i;
        cursor = view[i].row;
    };
    // The game rebuilds the list now and then (an equip, a member switch) and puts its highlight on whatever row it likes: the cursor
    // stays on the item it was on (the same instance, else one of the same kind nearest its old place).
    if (ui.cursor_thing != 0 && (pos < 0 || view[pos].thing != ui.cursor_thing || view[pos].key != ui.cursor_key)) {
        int found = -1, best = 1 << 30;
        for (int i = 0; i < (int)view.size(); i++) {
            if (view[i].heading) continue;
            const uint32_t id = view[i].key;
            if (view[i].thing == ui.cursor_thing && id == ui.cursor_key) { found = i; break; }  // (a freed instance's place is reused: the ID too)
            if (id == ui.cursor_key && std::abs(view[i].index - ui.cursor_index) < best) { best = std::abs(view[i].index - ui.cursor_index); found = i; }
        }
        if (found >= 0) move_cursor(found);
    }
    if (pos < 0 && first_row >= 0) move_cursor(first_row);
    if (pos >= 0) {
        int want = pos;
        if ((list_keys & 0x0800) && chr_row && pos == first_row) {  // Up from the first row: onto the attributes
            chr_ui.strip = true;
            chr_ui.confirm = -1;
            rc_sound(rdram, ctx, 0x73B, 30);
        } else if (list_keys & 0x0800) { do want--; while (want >= 0 && view[want].heading); }
        if (list_keys & 0x0400) { do want++; while (want < (int)view.size() && view[want].heading); }
        if (want != pos && want >= first_row && want <= last_row) { move_cursor(want); rc_sound(rdram, ctx, 0x73B, 30); }
    }
    const int visible = std::max(1, (int)((kRowsBottom - rows_y) / kListRowStep));
    // A shop's price for a row: what the game asks (WidgetInvShop::GetGoldPrice, vtable slot 28: it prices the highlighted row, so the highlight
    // is put on the row for the call and back).
    auto price_of = [&](const ListEntry& e) -> int {
        if (!shop || e.heading) return -1;
        const gpr vt = MEM_W(0x78, list);
        if ((uint32_t)vt < 0x800C0000u || (uint32_t)vt >= 0x80100000u) return -1;
        recomp_func_t* fn = get_function(MEM_W(0xEC, vt));
        if (fn == nullptr) return -1;
        const uint16_t keep = MEM_HU(0x1E, sub);
        MEM_HU(0x1E, sub) = (uint16_t)e.index;
        const int32_t p = (int32_t)call_game(rdram, ctx, fn, (uint32_t)(list + (int16_t)MEM_HU(0xE8, vt)), (uint32_t)e.key);
        MEM_HU(0x1E, sub) = keep;
        return p;
    };
    // A trainer's prices for a row (GetExpPrice, vtable slot 29 at +0xF4; GetGoldPrice, +0xEC): by the row's own ID, whatever is highlighted.
    // Both prices are of the character the widget's own partyPicker (+0x88) names, which the game sets when the widget is built and
    // updates (DollMenuLists::UpdateMenus -> InitMenu) only for the lists it keeps in its menus: a trainer's list isn't one of them, so
    // after the party was turned (RT / LT) it still priced the first member (a tester's Brenna was shown Warrior at 16000 XP, a level 4
    // Warrior's price, where the game's own "You need ..." said 1000). The shown character is put in for the call and the field put back.
    auto train_price = [&](const ListEntry& e, uint32_t slot_off) -> int {
        if (!tr || e.heading) return -2;
        const gpr vt = MEM_W(0x78, list);
        if ((uint32_t)vt < 0x800C0000u || (uint32_t)vt >= 0x80100000u) return -2;
        recomp_func_t* fn = get_function(MEM_W(slot_off, vt));
        if (fn == nullptr) return -2;
        const uint8_t keep = MEM_BU(0x88, list);
        const uint8_t shown = heap_pointer(doll_lists) ? MEM_BU(0x91, doll_lists) : keep;  // DollMenuLists::partyPicker: who the page shows
        if (shown < 4) MEM_BU(0x88, list) = shown;
        const int price = (int32_t)call_game(rdram, ctx, fn, (uint32_t)(list + (int16_t)MEM_HU(slot_off - 4, vt)), (uint32_t)MEM_HU(0x5E, e.row));
        MEM_BU(0x88, list) = keep;
        return price;
    };
    // The mouse: the pointer over a row highlights it (A, or the click that is A, then acts on it), a click on a tab or a chip is that
    // tab's or chip's key. The pointer is in the menus' 320 x 240 units, the page in texels (o.x, o.y and o.sx are screen pixels).
    static uint32_t seen_moves[3] = {}, seen_clicks[3] = {};
    if (list_frozen) {  // a popup has the pointer: what it did meanwhile is not for this list when it is gone
        float fx, fy;
        uint32_t fm = 0, fc = 0;
        if (aidyn::controls::pointer(&fx, &fy, &fm)) seen_moves[kind] = fm;
        if (aidyn::controls::click(&fx, &fy, &fc)) seen_clicks[kind] = fc;
    } else {
        float mx = 0.0f, my = 0.0f;
        uint32_t moves = 0, clicks = 0;
        auto to_page = [&](float ux, float uy, float* tx, float* ty) { *tx = (ux * hs - o.x) / o.sx; *ty = (uy * vs - o.y) / o.sy; };
        if (aidyn::controls::pointer(&mx, &my, &moves) && moves != seen_moves[kind]) {
            seen_moves[kind] = moves;
            float tx, ty;
            to_page(mx, my, &tx, &ty);
            static const bool log = std::getenv("AIDYN_LIST_LOG") != nullptr;
            if (log) fprintf(stderr, "list pointer: units %.1f,%.1f -> page %.1f,%.1f (origin %.1f,%.1f scale %.2f,%.2f hs %.2f vs %.2f)\n", mx, my, tx, ty, o.x, o.y, o.sx, o.sy, hs, vs);
            if (chr_row && tx >= kListX0 + 1.0f && tx < kListX1 && ty >= 98.6f && ty < 119.0f) {  // over the attributes: the row, and that attribute (a click is A)
                const int st = std::clamp((int)((tx - 161.0f) / ((296.0f - 161.0f) / 6.0f)), 0, 5);
                if (!chr_ui.strip || chr_ui.stat != st) { chr_ui.strip = true; chr_ui.stat = st; chr_ui.confirm = -1; rc_sound(rdram, ctx, 0x73B, 30); }
            }
            if (tx >= kListX0 && tx <= kListX1 && ty >= rows_y && ty < rows_y + visible * kListRowStep) {
                const int i = ui.top + (int)((ty - rows_y) / kListRowStep);
                if (chr_row && chr_ui.strip) { chr_ui.strip = false; chr_ui.confirm = -1; }
                if (i >= 0 && i < (int)view.size() && !view[i].heading && i != pos) { move_cursor(i); rc_sound(rdram, ctx, 0x73B, 30); }
                hover_moved_over_rows[kind] = true;
            }
        }
        if (aidyn::controls::click(&mx, &my, &clicks) && clicks != seen_clicks[kind]) {
            seen_clicks[kind] = clicks;
            float tx, ty;
            to_page(mx, my, &tx, &ty);
            const bool wide_c = tr;  // a trainer's two tabs are Codex's wide ones (v2)
            const float tab_w_c = wide_c ? 28.0f : 14.8f, tab_gap_c = wide_c ? 1.0f : 0.8f, tabs_x_c = wide_c ? 228.0f - 28.5f : 172.0f + (7 - tab_count) * 7.8f;
            if (!chr && ty >= kTabsY && ty < kTabsY + 14.0f) {
                const int t = (int)((tx - tabs_x_c) / (tab_w_c + tab_gap_c));
                if (tx >= tabs_x_c && t >= 0 && t < tab_count && (t == 0 || counts[t] > 0) && t != ui.tab) {
                    if (tr) aidyn::input::press(0x0100);  // (a trainer's lists: the game's own key)
                    else ui.tab = t, ui.top = 0;
                    rc_sound(rdram, ctx, 0x73D, 30);
                }
            } else if (ty >= chip_y && ty < chip_y + 8.0f) {
                if (!chr && !shop && !tr && tx >= 161.0f && tx < 197.0f) { settings.inventory_sort = (settings.inventory_sort + 1) % 3; aidyn::settings::save_number("graphics", "inventory_sort", settings.inventory_sort); }
                else if (shop && tx >= 244.0f && tx < 296.0f) set_shop_side(tx < 270.0f ? 0 : 1);
                else if (!shop && !tr && !post_battle_ui && tx >= 244.0f && tx < 296.0f) { settings.details = !settings.details; aidyn::settings::save_bool("graphics", "details", settings.details); }
            }
        }
    }
    if (post_battle_ui && !treasure_ui && heap_pointer(doll_lists)) {
        // After a battle the Train panel's cost line (DollMenuLists::ShowEXPCosts, func_800317E0) is the game's: it is refreshed when the game's own
        // cursor moves, which it no longer does (this list moves the highlight), so the line is asked for again every frame.
        call_game(rdram, ctx, func_800317E0, (uint32_t)doll_lists);
    }
    if (pos >= 0) {  // what the cursor is on now
        ui.cursor_thing = view[pos].thing;
        ui.cursor_key = view[pos].key;
        ui.cursor_index = view[pos].index;
    }
    if (pos >= 0) {
        int need_top = pos > 0 && view[pos - 1].heading ? pos - 1 : pos;
        if (need_top < ui.top) ui.top = need_top;
        if (pos >= ui.top + visible) ui.top = pos - visible + 1;
    }
    ui.top = std::clamp(ui.top, 0, std::max(0, (int)view.size() - visible));
    {  // A click is A only on a row (or, on the Character page, an attribute): anywhere else (a portrait, the scroll bar, a gap) it does nothing
        float zones[(24 + 1) * 4];
        int n = 0;
        auto zone = [&](float x0, float y0, float x1, float y1) {
            if (n >= 25) return;
            zones[n * 4] = (x0 * o.sx + o.x) / hs, zones[n * 4 + 1] = (y0 * o.sy + o.y) / vs;
            zones[n * 4 + 2] = (x1 * o.sx + o.x) / hs, zones[n * 4 + 3] = (y1 * o.sy + o.y) / vs;
            n++;
        };
        for (int i = ui.top; i < (int)view.size() && i < ui.top + visible && n < 24; i++) {
            if (view[i].heading) continue;
            const float y = rows_y + (i - ui.top) * kListRowStep;
            zone(kListX0, y, kListX1, y + kListRowStep);
        }
        if (chr_row) zone(kListX0 + 1.0f, 98.6f, kListX1, 119.0f);
        aidyn::controls::set_click_zones(zones, n);
    }

    // ---- the card or the doll ----
    static int hover_frames[3] = {};
    hover_frames[kind] = std::max(0, hover_frames[kind] - 1);
    if (hover_moved_over_rows[kind]) hover_frames[kind] = 150;  // a mouse over the rows shows the card for a while even with Details off
    hover_moved_over_rows[kind] = false;
    if (post_battle_ui) hover_frames[kind] = 0;  // (no card after a battle: the Train panel is where it would go)
    if (!post_battle_ui && chr && chr_ui.strip && settings.details) {
        g = draw_attribute_card(rdram, ctx, g, o, chr_ui.stat);
    } else if (!post_battle_ui && (settings.details || hover_frames[kind] > 0 || shop || tr)) {
        shop_card_price = shop && pos >= 0 ? price_of(view[pos]) : -2;
        shop_card_buying = shop_side == 0;
        if (tr && pos >= 0) {  // what training it costs, in the game's terms (the Oriana's trainers ask no gold: its own gold line is blank)
            const int xp = train_price(view[pos], 0xF4), gold = train_price(view[pos], 0xEC);
            const std::string game_gold = text_widget_string(rdram, MEM_W(0xA4, trainer));
            const bool free_of_gold = game_gold.find_first_not_of(' ') == std::string::npos;
            trainer_card_facts.clear();
            // (a price of 0 is how the game says this character can't learn it: "You cannot learn this skill.", not that it is free)
            // (its own label: "XP cost" would draw the XP star after the words)
            trainer_card_facts.push_back({ xp == 0 ? "Training" : "XP cost", xp < 0 ? "Maxed" : xp == 0 ? "Can't learn" : std::to_string(xp) });
            if (gold > 0 && !free_of_gold && xp >= 0) trainer_card_facts.push_back({ "Gold cost", std::to_string(gold) });
            const gpr sheet = page_sheet(rdram), exp = sheet != 0 ? MEM_W(0x14, sheet) : 0;
            if (heap_pointer(exp)) trainer_card_facts.push_back({ "XP to spend", std::to_string((int32_t)MEM_W(8, exp)) });
        }
        g = kind == 0 ? draw_details_card(rdram, ctx, g, o, list) : kind == 1 ? draw_spell_card(rdram, ctx, g, o, list) : draw_skill_card(rdram, ctx, g, o, list);
        shop_card_price = -2;
        trainer_card_facts.clear();
    }

    // ---- pictures ----
    g = prompt_state(rdram, g, alpha);
    const int tab_off = branding_index("mt_off"), tab_on = branding_index("mt_on"), rule = branding_index("mt_rule");
    const bool wide = tr;
    const float tab_w = wide ? 28.0f : 14.8f, tab_gap = wide ? 1.0f : 0.8f, tabs_w = tab_count * tab_w + (tab_count - 1) * tab_gap, tabs_x = wide ? 228.0f - 28.5f : 172.0f + (7 - tab_count) * 7.8f;
    for (int t = 0; t < tab_count && !chr; t++) {
        const float x = tabs_x + t * (tab_w + tab_gap);
        g = pic(g, wide ? branding_index(t == ui.tab ? "mc_tabw_on" : "mc_tabw_off") : (t == ui.tab ? tab_on : tab_off), x, kTabsY, x + tab_w, kTabsY + (t == ui.tab ? 14.0f : 13.0f));
    }
    if (!chr || chr_row) g = pic(g, rule, kListX0 + 2.0f, chr ? kCharRowsY - 3.2f : kTabsY + 13.0f, kListX1, (chr ? kCharRowsY - 3.2f : kTabsY + 13.0f) + 1.6f);  // (after a battle the title's own line is above the list)
    if (!chr) {
        const int lb = title_image("prompt_lb"), rb = title_image("prompt_rb");
        if (lb >= 0) g = draw_rgba16(rdram, g, (size_t)lb, PX(kListX0 + 0.5f), PY(kTabsY + 3.0f), o.sx * 0.8f, o.sy * 0.8f);
        if (rb >= 0) g = draw_rgba16(rdram, g, (size_t)rb, PX(tabs_x + tabs_w + 1.5f), PY(kTabsY + 3.0f), o.sx * 0.8f, o.sy * 0.8f);
    }
    // The two chips.
    const float sort_x = 161.0f, sort_w = 36.0f, det_x = 244.0f, det_w = 52.0f;
    const bool left_chip = !chr && !tr && (!shop || shop_side == 0);  // Sort; in a shop Y appraises (the keeper's stock only)
    if (left_chip) g = pic(g, branding_index("mc_chip"), sort_x, chip_y, sort_x + sort_w, chip_y + 8.0f);
    const bool chip_up = !tr && !post_battle_ui && !(chr && (chr_ui.strip || chr_ui.msg_frames > 0));  // the attributes' line takes the Details chip's place while it speaks
    if (chip_up) g = pic(g, branding_index(settings.details ? "mc_chip_on" : "mc_chip"), det_x, chip_y, det_x + det_w, chip_y + 8.0f);
    // A shop's Buy | Sell prompt with the keyboard is two caps (the camera keys), so it gets 12 texels instead of the single
    // icon's 6.4, or each cap came out about 3 texels and couldn't be read; the words move right by what it took.
    const int rs_image = shop ? title_image("prompt_rs") : -1;
    const bool rs_two_caps = rs_image >= 0 && std::strcmp(aidyn::branding::kImages[rs_image].name, "prompt_rs_k") == 0;
    const float rs_room = rs_two_caps ? 13.8f : 8.0f;  // from the chip's left to where its words' room starts
    {  // the button icons in the middle of where the slot was (4 texels in, 4 down: the chip is 8 tall), 6.4 texels across
        const int y_icon = title_image("ver_y"), x_icon = title_image("ver_x");
        auto centred = [&](int image, float chip_x, float across = 6.4f) {
            if (image < 0) return;
            const auto& img = aidyn::branding::kImages[image];
            const float f = across / (float)img.w, w = img.w * f, h = img.h * f;
            g = draw_rgba16(rdram, g, (size_t)image, std::round(o.x + (chip_x + 0.8f + across / 2.0f) * o.sx - w * o.sx / 2.0f),
                            std::round(o.y + (chip_y + 4.0f) * o.sy - h * o.sy / 2.0f), o.sx * f, o.sy * f);
        };
        if (left_chip) centred(y_icon, sort_x);
        if (chip_up) {
            if (shop) centred(rs_image, det_x, rs_two_caps ? 12.0f : 6.4f);
            else centred(x_icon, det_x);
        }
    }
    // The rows' washes and heading rules.
    const int hl_pic = branding_index("mc_hl"), heading_pic = branding_index("mc_heading");
    // The words are drawn at whole units (print_text), so a row's top is snapped to one: the band, the icons and the words then keep the same
    // places in every row (at 8.8 texels a row the words sat up to half a unit off the band, and "Wizard" a whole one higher than "Hafted").
    auto snap_row = [&](float y) { return (std::round(Y(y)) * vs - o.y) / o.sy; };
    for (int i = ui.top; i < (int)view.size() && i < ui.top + visible; i++) {
        const float y = snap_row(rows_y + (i - ui.top) * kListRowStep);
        if (view[i].heading) g = pic(g, heading_pic, kListX0, y + 2.4f, kListX1, y + 7.4f);
        else if (i == pos && !list_inactive) g = pic(g, hl_pic, kListX0, y - 0.5f, kListX1, y + 8.5f);
    }
    // The scroll bar, when there is more than fits.
    if ((int)view.size() > visible) {
        const float bar_x = 297.0f, bar_y = rows_y, bar_h = kRowsBottom - rows_y;
        g = pic(g, branding_index("mc_track"), bar_x, bar_y, bar_x + 3.0f, bar_y + bar_h);
        const float thumb_h = std::max(8.0f, bar_h * visible / (float)view.size());
        const float thumb_y = bar_y + (bar_h - thumb_h) * (float)ui.top / (float)std::max(1, (int)view.size() - visible);
        g = pic(g, branding_index("mc_thumb_t"), bar_x, thumb_y, bar_x + 3.0f, thumb_y + 1.0f);
        g = pic(g, branding_index("mc_thumb_m"), bar_x, thumb_y + 1.0f, bar_x + 3.0f, thumb_y + thumb_h - 1.0f);
        g = pic(g, branding_index("mc_thumb_b"), bar_x, thumb_y + thumb_h - 1.0f, bar_x + 3.0f, thumb_y + thumb_h);
    }

    chr_ui.keys = chr_row && chr_ui.strip ? (0x0200u | 0x0100u | 0x8000u | (chr_ui.confirm >= 0 ? 0x4000u : 0u)) : 0u;
    // ---- words and icons ----
    g = ctl_state(rdram, ctx, g);
    const uint32_t ink = 0x825050, dim = 0x9A7A80, hot = 0x4B3174, brown = 0x7B5560;
    for (int t = 0; t < tab_count && !chr; t++) {
        const float x = tabs_x + t * (tab_w + tab_gap);
        const bool on = t == ui.tab;
        const int a = counts[t] == 0 ? alpha / 2 : alpha;
        if (t == 0 || kind == 2 || tr) {
            g = ctl_text(rdram, ctx, g, tr ? (t == 0 ? "Spells" : "Skills") : skill_tab_names[kind == 2 ? t : 0], X(x + tab_w / 2.0f), Y(kTabsY + 3.2f), !wide && kind == 2 && t > 0 ? 0.4f : 0.5f, on ? hot : ink, a, false, true);
        } else if (tab_icon_row[t] != 0) {
            const gpr thing = MEM_W(0x7C, tab_icon_row[t]);
            const gpr ic = kind == 0 ? card_icon(rdram, ctx, MEM_HU(0, thing)) : [&] {
                const gpr w = MEM_W(0x88, tab_icon_row[t]);
                const gpr b = heap_pointer(w) ? MEM_W(0x6C, w) : 0;
                return heap_pointer(b) ? b : (gpr)0;
            }();
            g = draw_borg_icon(rdram, ctx, g, ic, X(x + 1.3f), Y(kTabsY + 3.0f), 8.2f * o.sx / hs, a, false, yk);
        }
        if (counts[t] > 0 && t > 0 && kind != 2 && !tr) {
            g = ctl_text(rdram, ctx, g, std::to_string(counts[t]), X(x + tab_w - 1.0f), Y(kTabsY + 1.3f), 0.36f, 0x5A3A44, a, true);
        }
    }
    {  // the page's title (halves: 4 KB of TMEM each), changing with the list
        static const char* const keys[3] = { "inv_title", "spl_title", "chr_title" };
        const std::string key = shop ? (shop_side == 0 ? "buy_title" : "sel_title") : tr ? "trn_title" : keys[kind];
        const int title_l = branding_index((key + "_l").c_str()), title_r = branding_index((key + "_r").c_str());
        g = prompt_state(rdram, g, alpha);
        if (title_l >= 0 && title_r >= 0) {
            const auto& il = aidyn::branding::kImages[title_l];
            const float w = (float)il.w * 2.0f, x0 = 228.5f - w / 2.0f;
            g = pic(g, title_l, x0, 77.0f, x0 + il.w, 77.0f + (float)il.h);
            g = pic(g, title_r, x0 + il.w, 77.0f, x0 + w, 77.0f + (float)il.h);
        }
        g = ctl_state(rdram, ctx, g);
    }
    if (chr_row) g = character_strip(rdram, ctx, g, o, alpha, yk);
    {  // where the D-pad goes: the page to the left and to the right (the pages turn Inventory, Spells, Character; right is the previous index)
        static const char* const pages[3] = { "Inventory", "Spells", "Character" };
        // (no arrows: the game's font draws < and > as a skull and a heart)
        if (treasure_ui) {
            // (Treasure: left / right switch between the loot and the party's list: the game's own hint)
        } else if (!shop && !tr && post_battle_ui) {  // after a battle the pages turn Attributes, Character, Spells (the inventory is not among them)
            g = ctl_text(rdram, ctx, g, kind == 2 ? "Attributes" : "Character", X(228.0f), Y(208.4f), 0.45f, brown, alpha);
            g = ctl_text(rdram, ctx, g, kind == 2 ? "Spells" : "Attributes", X(294.0f), Y(208.4f), 0.45f, brown, alpha, true);
        } else if (!shop && !tr) {
            g = ctl_text(rdram, ctx, g, pages[(kind + 1) % 3], X(228.0f), Y(208.4f), 0.45f, brown, alpha);
            g = ctl_text(rdram, ctx, g, pages[(kind + 2) % 3], X(294.0f), Y(208.4f), 0.45f, brown, alpha, true);
        }
    }
    static const char* const sort_names[] = { "Order", "Type", "Name" };
    // The words are centred in the chip's room right of the button (its 8 texels).
    if (left_chip) g = ctl_text(rdram, ctx, g, shop ? "Appraise" : sort_names[mode % 3], X(sort_x + (8.0f + sort_w) / 2.0f), Y(chip_y + 1.6f), 0.5f, ink, alpha, false, true);
    if (chip_up && shop) {  // the right stick: Buy | Sell, the list the cursor is in lit
        const float cx = det_x + (rs_room + det_w) / 2.0f;
        g = ctl_text(rdram, ctx, g, "Buy", X(cx - 3.0f), Y(chip_y + 1.6f), 0.5f, shop_side == 0 ? hot : dim, alpha, true);
        g = ctl_text(rdram, ctx, g, "Sell", X(cx + 3.0f), Y(chip_y + 1.6f), 0.5f, shop_side == 1 ? hot : dim, alpha);
    } else if (chip_up) g = ctl_text(rdram, ctx, g, settings.details ? "Details On" : "Details Off", X(det_x + (8.0f + det_w) / 2.0f), Y(chip_y + 1.6f), 0.5f, settings.details ? hot : ink, alpha, false, true);
    if (view.empty() && tr) g = draw_text_card(rdram, ctx, g, o, ui.tab == 0 ? "No spells" : "No skills", "", "This trainer has nothing to teach in this list.", {});
    if (view.empty()) {
        g = prompt_state(rdram, g, alpha);
        g = pic(g, branding_index("mc_empty"), (kListX0 + kListX1) / 2.0f - 24.0f, rows_y + 10.0f, (kListX0 + kListX1) / 2.0f + 24.0f, rows_y + 24.0f);
        g = ctl_state(rdram, ctx, g);
        g = ctl_text(rdram, ctx, g, "Nothing here", X((kListX0 + kListX1) / 2.0f), Y(rows_y + 27.0f), 0.6f, dim, alpha, false, true);
    }
    for (int i = ui.top; i < (int)view.size() && i < ui.top + visible; i++) {
        const ListEntry& e = view[i];
        const float y = snap_row(rows_y + (i - ui.top) * kListRowStep);
        if (e.heading) {
            g = ctl_text(rdram, ctx, g, e.text, X(kListX0 + 15.0f), Y(y + 0.2f), 0.45f, brown, alpha);
            continue;
        }
        // While the cursor is in the loot (Treasure), the row just taken is still drawn violet, without the wash: what came in and how many
        // the party now has (#85). Once the cursor comes over to this list it is the chosen row as any other.
        const bool sel = i == pos && (!list_inactive || (treasure_ui && treasure_taken != 0 && e.thing == treasure_taken));
        if (e.portrait_widget != 0) {
            // The portrait is drawn by the game's own widget (its Render, WidgetBorg8: the same call as in the game's list), set in the
            // place and size wanted: a picture of mine drawn the same way came out low resolution (the redrawn portraits replace it only
            // as the game draws it).
            const gpr pw = e.portrait_widget;
            const gpr vt = MEM_W(0x78, pw);
            recomp_func_t* render = heap_pointer(vt) || (uint32_t)vt >= 0x800C0000u ? get_function(MEM_W(0x44, vt)) : nullptr;
            if (render != nullptr) {
                const int ux = (int)std::lround(X(kListX0 + 1.5f)), uy = (int)std::lround(Y(y + 0.1f)), us = (int)std::lround(7.8f * o.sx / hs);
                MEM_H(0x60, pw) = (int16_t)ux; MEM_H(0x62, pw) = (int16_t)uy;
                MEM_H(0x64, pw) = 0; MEM_H(0x66, pw) = 320; MEM_H(0x68, pw) = 0; MEM_H(0x6A, pw) = 240;
                MEM_HU(0x74, pw) = (uint16_t)us; MEM_HU(0x72, pw) = (uint16_t)us;
                MEM_B(0x58, pw) = (int8_t)0xFF; MEM_B(0x59, pw) = (int8_t)0xFF; MEM_B(0x5A, pw) = (int8_t)0xFF; MEM_B(0x5B, pw) = (int8_t)alpha;
                g = (gpr)(int32_t)call_game_stack(rdram, ctx, render, (uint32_t)(pw + (int16_t)MEM_HU(0x40, vt)), (uint32_t)g, 0, 0, { 320, 240 });
            }
        } else if (e.portrait != 0) g = draw_borg_icon(rdram, ctx, g, e.portrait, X(kListX0 + 1.5f), Y(y + 0.2f), 7.6f * o.sx / hs, alpha, true, yk);
        const gpr ic = kind == 0 ? card_icon(rdram, ctx, e.item) : e.icon;
        g = draw_borg_icon(rdram, ctx, g, ic, std::round(X(kListX0 + 11.0f)), std::round(Y(y + 0.1f)), std::round(7.8f * o.sx / hs), alpha, false, yk);  // (whole units: a fraction cut the picture's top row)
        constexpr float kRowScale = 0.58f, kRowDy = 1.2f;  // name, quantity and the number at the right share a size, so a baseline
        if (!e.qty.empty()) g = ctl_text(rdram, ctx, g, e.qty, X(kListX0 + 29.0f), Y(y + kRowDy), kRowScale, sel ? hot : dim, alpha, true);
        if (kind == 2) {  // the level, what changes it, and a bar for how far up the scale it is (the game's top is 10)
            g = ctl_text(rdram, ctx, g, std::to_string(e.level), X(kListX1 - 42.0f), Y(y + kRowDy), kRowScale, sel ? hot : ink, alpha, true);
            if (e.mod != 0 && !tr) g = ctl_text(rdram, ctx, g, "(" + std::string(e.mod > 0 ? "+" : "") + std::to_string(e.mod) + ")", X(kListX1 - 26.0f), Y(y + kRowDy), 0.5f, e.mod > 0 ? 0x2F6B3A : 0x8E2323, alpha, true);
            if (!tr) {  // Codex's level bar (v2): the groove, the violet fill (a cap at each end, the middle stretched), and a tick at every tenth
                const float bx0 = kListX1 - 23.0f, by0 = y + 2.7f, len = 21.0f * (float)std::clamp(e.level, 0, 10) / 10.0f;
                g = prompt_state(rdram, g, alpha);
                g = pic(g, branding_index("mc_bar_track"), bx0, by0, bx0 + 21.0f, by0 + 3.0f);
                if (len >= 2.0f) {
                    g = pic(g, branding_index("bf_l"), bx0, by0, bx0 + 1.0f, by0 + 3.0f);
                    g = pic(g, branding_index("bf_m"), bx0 + 1.0f, by0, bx0 + len - 1.0f, by0 + 3.0f);
                    g = pic(g, branding_index("bf_l"), bx0 + len - 1.0f, by0, bx0 + len, by0 + 3.0f);
                }
                g = pic(g, branding_index("mc_bar_ticks"), bx0, by0, bx0 + 21.0f, by0 + 3.0f);
                g = ctl_state(rdram, ctx, g);
            }
        }
        g = ctl_text(rdram, ctx, g, e.text, X(kListX0 + 32.0f), Y(y + kRowDy), kRowScale, sel ? hot : ink, alpha);
        if (e.usable) {  // "Use": A does something with it outside a fight; the word follows the name
            const gpr font = MEM_W(0, kFontPtr);
            float w = 0.0f;
            if (heap_pointer(font)) {
                const FontState st = font_save(rdram, font);
                call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
                w = ctl_width(rdram, ctx, font, e.text, kRowScale);
                font_restore(rdram, font, st);
            }
            g = prompt_state(rdram, g, alpha);  // (Codex's mark: a cog)
            g = pic(g, branding_index("mk_use"), kListX0 + 32.0f + w * hs / o.sx + 2.0f, y + 0.4f, kListX0 + 32.0f + w * hs / o.sx + 10.0f, y + 8.4f);
            g = ctl_state(rdram, ctx, g);
        }
        if (shop) {  // the price, in gold (a keeper takes nothing worth a gold or less)
            const int price = price_of(e);
            const bool can = price > 1 || (ui.tab == 0 && price > 0);
            g = ctl_text(rdram, ctx, g, can ? std::to_string(price) : "-", X(kListX1 - (can ? 10.5f : 2.0f)), Y(y + kRowDy), kRowScale, sel ? hot : dim, alpha, true);
            if (can) {
                g = prompt_state(rdram, g, alpha);
                g = pic(g, branding_index("mk_coin"), kListX1 - 9.5f, y - 0.6f, kListX1 - 1.5f, y + 7.4f);
                g = ctl_state(rdram, ctx, g);
            }
        } else if (tr) {  // what training it costs
            const int xp = train_price(e, 0xF4);
            const bool plain = xp <= 0;  // "Max", or "-" for one this character can't learn (the game's price for it is 0)
            g = ctl_text(rdram, ctx, g, xp < 0 ? "Max" : xp == 0 ? "-" : std::to_string(xp), X(kListX1 - (plain ? 2.0f : 10.5f)), Y(y + kRowDy), kRowScale, sel ? hot : dim, alpha, true);
            if (xp > 0) {
                g = prompt_state(rdram, g, alpha);
                g = pic(g, branding_index("mk_xp"), kListX1 - 9.5f, y - 0.6f, kListX1 - 1.5f, y + 7.4f);
                g = ctl_state(rdram, ctx, g);
            }
        } else if (!e.right.empty()) {
            g = ctl_text(rdram, ctx, g, e.right, X(kListX1 - 2.0f), Y(y + kRowDy), kRowScale, sel ? hot : dim, alpha, true);
        } else if (!e.tags.empty()) {  // gear (#85): what it does, as many of its effects as fit beside the name (the first short if need be, none over the name)
            const gpr font = MEM_W(0, kFontPtr);
            std::string tag;
            if (heap_pointer(font)) {
                const FontState st = font_save(rdram, font);
                call_game(rdram, ctx, Font__SetFace, (uint32_t)font, kMainFont);
                const float room = (kListX1 - kListX0 - 37.0f) * o.sx / hs - ctl_width(rdram, ctx, font, e.text, kRowScale);
                for (const auto& [full, brief] : e.tags) {
                    const std::string next = tag.empty() ? full : tag + ", " + full;
                    if (ctl_width(rdram, ctx, font, next, kRowScale) <= room) { tag = next; continue; }
                    if (tag.empty() && ctl_width(rdram, ctx, font, brief, kRowScale) <= room) tag = brief;
                    break;
                }
                font_restore(rdram, font, st);
            }
            if (!tag.empty()) g = ctl_text(rdram, ctx, g, tag, X(kListX1 - 2.0f), Y(y + kRowDy), kRowScale, sel ? hot : dim, alpha, true);
        }
    }
    return g;
}
}  // namespace



// ---- Display (title menu) ----
// The pause menu's Display page (rc_rows(kRcDisplay): the same rows, the same changes written into settings.json),
// as a panel over the title screen, so widescreen, frame rate, anti-aliasing and the rest can be set before a game is
// started (#66). The rows' names and values are the pause page's pictures, in the title panels' ivory (the selected
// row pulsing gold); the title and the hint are text, like the Controls panel's. Up / down choose a row, A or left /
// right change it, B or Start goes back.
namespace {
    struct TitleDisplay {
        bool open = false, closing = false;
        int fade = 0, pulse = 0, repeat = 0, row = 0, top = 0;
        uint32_t held = 0xFFFFFFFF;
    } td;
}

void title_display_open(uint8_t* rdram, recomp_context* ctx) {
    td = TitleDisplay{};
    td.open = true;
    aidyn::input::set_capture(true);
}

gpr title_display_page(uint8_t* rdram, recomp_context* ctx, gpr g) {
    if (!td.open) return g;
    if (!heap_pointer(MEM_W(0, kTitleScreen))) {  // the title is gone (a version switch, a game starting)
        td = TitleDisplay{};
        aidyn::input::set_capture(false);
        return g;
    }
    uint32_t b = 0;
    float sx = 0.0f, sy = 0.0f;
    aidyn::input::captured(&b, &sx, &sy);
    if (sy > 0.5f) b |= 0x0800;
    if (sy < -0.5f) b |= 0x0400;
    if (sx < -0.5f) b |= 0x0200;
    if (sx > 0.5f) b |= 0x0100;
    const uint32_t pressed = td.held == 0xFFFFFFFF ? 0 : (b & ~td.held);
    td.held = (td.held == 0xFFFFFFFF && (b & 0x8000)) ? 0xFFFFFFFF : b;
    const uint32_t dirs = b & 0x0F00;
    td.repeat = dirs != 0 ? td.repeat + 1 : 0;
    const uint32_t act = pressed | ((td.repeat > 24 && td.repeat % 6 == 0) ? dirs : 0);
    const std::vector<RcRow> rows = rc_rows(kRcDisplay);
    const int n = (int)rows.size(), shown = std::min(n, kRcVisible);
    td.row = std::clamp(td.row, 0, n - 1);
    td.top = std::clamp(td.top, 0, n - shown);
    constexpr float kLeft = 54.0f, kRight = 266.0f, kTop = 58.0f, kStep = 12.5f;
    const bool ready = !td.closing && td.fade == 255;
    if (ready) {
        static uint32_t seen = 0;
        const PointerPick p = pointer_pick(kTop - 2.0f, kStep, shown, kLeft - 8.0f, kRight + 4.0f, seen);
        if (p.row >= 0 && td.top + p.row != td.row) { td.row = td.top + p.row; rc_sound(rdram, ctx, 0x73B, 30); }
        if (act & 0x0800) { td.row = (td.row + n - 1) % n; rc_sound(rdram, ctx, 0x73B, 30); }
        if (act & 0x0400) { td.row = (td.row + 1) % n; rc_sound(rdram, ctx, 0x73B, 30); }
        const RcRow& cur = rows[td.row];
        if (cur.action != nullptr) {
            if (pressed & 0x8000) cur.action(rdram, ctx);
        } else if (act & 0x8000) {
            rc_change(rdram, cur, 1);
            rc_sound(rdram, ctx, 0x740, 60);
        } else if (act & 0x0300) {
            rc_change(rdram, cur, (act & 0x0200) ? -1 : 1);
            rc_sound(rdram, ctx, 0x740, 60);
        }
        if (pressed & (0x4000 | 0x1000)) {  // B, Start: back
            td.closing = true;
            rc_sound(rdram, ctx, 0x741, 60);
        }
    }
    if (td.row < td.top) td.top = td.row;
    if (td.row >= td.top + shown) td.top = td.row - shown + 1;
    td.fade = std::clamp(td.fade + (td.closing ? -60 : 60), 0, 255);
    if (td.closing && td.fade == 0) {
        if (b == 0) {
            td = TitleDisplay{};
            aidyn::input::set_capture(false);
        }
        return g;
    }
    td.pulse++;
    const CtlHost h{ true, td.fade, td.closing, td.pulse, 0 };
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    g = title_panel(rdram, ctx, g, 40.0f, 20.0f, 280.0f, 214.0f, (uint32_t)td.fade);
    copy_branding(rdram);
    auto ink = [&](uint32_t rgb) {
        g = prompt_state(rdram, g, (uint8_t)td.fade);
        put(rdram, g, 0xFA000000, rgb << 8 | (uint32_t)td.fade);  // gDPSetPrimColor: the tint
    };
    auto word = [&](const char* name, float x, float y, bool right) {
        const int i = branding_index(name);
        if (i >= 0) g = draw_rgba16(rdram, g, i, (right ? x - ink_width(i) : x) * hs, y * vs, hs, vs);
    };
    for (int k = td.top; k < td.top + shown; k++) {
        const RcRow& r = rows[k];
        const float y = kTop + kStep * (k - td.top);
        ink(k == td.row ? ctl_highlight(h) : 0xF2E6C8);
        word(r.label, kLeft, y, false);
        if (r.action == nullptr || r.shown != nullptr) {
            word(r.flag != nullptr || r.steps == nullptr ? (rc_on(r) ? r.on_word : r.off_word) : r.steps->words[step_index(*r.steps)],
                 kRight, y, true);
        }
    }
    g = ctl_state(rdram, ctx, g);
    g = ctl_text(rdram, ctx, g, "Display", 160.0f, kPanelTitleY, 0.9f, 0xE8C060, td.fade, false, true);
    const bool kb = aidyn::input::keyboard_last();
    const std::string a_key = kb ? keys_of(aidyn::controls::kA, false) : pad_name("A"), b_key = kb ? keys_of(aidyn::controls::kB, false) : pad_name("B");
    g = ctl_text(rdram, ctx, g, a_key + " / left / right: change   " + b_key + ": back", 160.0f, kTop + kStep * shown + 3.0f, 0.55f,
                 0xF2E6C8, td.fade, false, true);
    return g;
}

// ---- The pointer over the game's lists (#44) ----
// The game's scroll lists (WidgetScrollMenu: the pause menu's Menu page, the title menu, the Options pages' lists...):
// when the mouse pointer has moved over one of a visible list's entries, that entry becomes the highlighted one (WSMSub
// +0x1E), as Up and Down would make it; a click is A as usual and acts on it. Entries are placed by the list's own Tick
// (posX/posY, their width and height: BaseWidget +0x60, +0x62, +0x74, +0x72) in the 320 x 240 screen, as the pointer is.
extern "C" void aidyn_list_pointer(uint8_t* rdram, recomp_context* ctx) {
    const gpr list = ctx->r4;
    if (!heap_pointer(list) || MEM_BU(0x5B, list) == 0) return;  // not shown (faded out under one of our pages)
    const gpr sub = MEM_W(0x40, list);
    if (!heap_pointer(sub)) return;
    float x = 0.0f, y = 0.0f;
    uint32_t moves = 0;
    if (!aidyn::controls::pointer(&x, &y, &moves)) return;
    static std::unordered_map<uint32_t, uint32_t> seen;  // by list: the moves it has followed
    uint32_t& last = seen[(uint32_t)list];
    if (last == moves) return;
    last = moves;
    const gpr items = MEM_W(0x18, sub);
    const int n = MEM_HU(0x20, sub);
    if (std::getenv("AIDYN_LIST_LOG")) {
        fprintf(stdout, "List %08x: pointer %.1f,%.1f, %d entries, highlight %u\n", (uint32_t)list, x, y, n, MEM_HU(0x1E, sub));
        for (int i = 0; heap_pointer(items) && i < n; i++) {
            const gpr e = MEM_W(4 * i, items);
            if (heap_pointer(e)) fprintf(stdout, "  %d: %d,%d %ux%u\n", i, (int16_t)MEM_HU(kWidgetPosX, e),
                                         (int16_t)MEM_HU(kWidgetPosX + 2, e), MEM_HU(0x74, e), MEM_HU(0x72, e));
        }
        fflush(stdout);
    }
    for (int i = 0; heap_pointer(items) && i < n; i++) {
        const gpr e = MEM_W(4 * i, items);
        if (!heap_pointer(e)) continue;
        const float ex = (int16_t)MEM_HU(kWidgetPosX, e), ey = (int16_t)MEM_HU(kWidgetPosX + 2, e);
        const float ew = MEM_HU(0x74, e), eh = MEM_HU(0x72, e);
        // half the gap to the next entry above and below it (the title menu's are 8 apart), a little to the sides
        if (eh == 0 || y < ey - 4.0f || y >= ey + eh + 4.0f) continue;
        if (ew > 0 && (x < ex - 16.0f || x > ex + ew + 16.0f)) continue;
        if (MEM_HU(0x1E, sub) != i) {
            MEM_H(0x1E, sub) = (int16_t)i;
            rc_sound(rdram, ctx, 0x73B, 30);
        }
        return;
    }
}

// ---- Achievements page and toast (#42) ----
// The toast: at the top right while walking about, 5 seconds a toast, one at a time: the turn bar's left cap with its
// plate (the achievement's medal in it: Codex's, one per group, ach_medal_<kind>), its middle and right cap
// (title_panel.py's pieces, as the title menu's panel), "Achievement unlocked" in gold over the title in ivory. Not
// drawn while Menu is held (the pause menu keeps a picture of the screen).
// The list: the ReChronicled page's Achievements row (this version's) and the title menu's Achievements (all four
// versions: a progress bar each, then the chosen one's list) draw the same list: grouped (Story, Side quests, Bosses,
// Companions, Exploration, Growth, Feats), a medal and the title with the day it was earned, or the locked medal and ???
// (hidden until earned), a header with each group's count.
bool ach_shown() { return ach_enabled(); }

namespace {
    // 0 Original, 1 Aidyn Patch, 2 Aidyn Plus, 3 Action Edition: the version being played.
    int running_version_index() {
        switch (aidyn::settings::game().rom_patch) {
            case aidyn::settings::RomPatch::AidynPatch: return 1;
            case aidyn::settings::RomPatch::AidynPlus: return 2;
            case aidyn::settings::RomPatch::ActionEdition: return 3;
            default: return 0;
        }
    }

    // A medal's picture: the group's, in the version's metal (bronze, silver, gold, rose copper); a group whose medal
    // isn't painted yet (side quests) borrows the story's.
    std::string ach_medal_name(const std::string& kind, int version) {
        static const char* kMetals[4] = { "bronze", "silver", "gold", "rose" };
        std::string n = "ach_medal_" + kind + "_" + kMetals[version & 3];
        if (branding_index(n.c_str()) < 0) n = std::string("ach_medal_story_") + kMetals[version & 3];
        return n;
    }
}

gpr ach_toast(uint8_t* rdram, recomp_context* ctx, gpr g) {
    if (!ach.toast_on || ach.toasts.empty()) return g;
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - ach.toast_start).count();
    constexpr double kShow = 5.0;
    if (t >= kShow) {
        ach.toasts.pop_front();
        ach.toast_on = false;
        return g;
    }
    const gpr font = MEM_W(0, kFontPtr);
    if (MEM_BU(0, kTrekState) != 1 || aidyn::input::start_held() || !heap_pointer(font)) return g;
    const uint32_t alpha = (uint32_t)std::lround(255.0 * std::clamp(std::min(t / 0.25, (kShow - t) / 0.5), 0.0, 1.0));
    const auto& toast = ach.toasts.front();
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    constexpr float kH = 26.0f, kHead = 0.5f, kTitle = 0.72f;
    const float k = kH / 30.0f, lw = 38.0f * k, rw = 25.0f * k;
    const float text_w = std::max(ctl_width(rdram, ctx, font, toast.head, kHead), ctl_width(rdram, ctx, font, toast.title, kTitle));
    const float w = std::max(130.0f, lw + text_w + 6.0f + rw);
    // under the FPS counter when it's shown (top right too)
    const float x1 = 314.0f, x0 = x1 - w, y0 = aidyn::settings::graphics().fps_counter ? 20.0f : 5.0f;
    // As the controls card and the FPS counter are drawn here: the pieces in the prompts' picture state, then the text
    // in the 2D state, its rectangles aligned to the picture's right edge again (borg8DlistInit resets that).
    copy_branding(rdram);
    const bool wide = hud_wide();
    g = hud_begin(rdram, g, wide);
    g = prompt_state(rdram, g, (uint8_t)alpha);
    g = panel_bar(rdram, g, "tp_cap_l_plate", x0, x1, y0, kH, hs, vs);
    g = panel_piece(rdram, g, ach_medal_name(toast.medal, running_version_index()).c_str(), x0 + 10.5f * k, y0 + 5.0f * k, 20.0f * k, 20.0f * k, hs, vs);
    g = (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                MEM_HU(kVres1, (gpr)gGfxManager));
    GfxCommand a[2];
    gEXSetRectAlign(&a[0], wide ? G_EX_ORIGIN_RIGHT : G_EX_ORIGIN_LEFT, wide ? G_EX_ORIGIN_RIGHT : G_EX_ORIGIN_LEFT,
                    wide ? -320 * 4 : 0, 0, wide ? -320 * 4 : 0, 0);
    g = put_cmds(rdram, g, a, 2);
    g = ctl_text(rdram, ctx, g, toast.head, x0 + lw + 2.0f, y0 + 6.5f, kHead, 0xE8C060, (int)alpha);
    g = ctl_text(rdram, ctx, g, toast.title, x0 + lw + 2.0f, y0 + 12.5f, kTitle, 0xF2E6C8, (int)alpha);
    g = hud_end(rdram, g);
    return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager),
                                   MEM_HU(kVres1, (gpr)gGfxManager));
}

namespace {
    // Each version keeps its own file (achievements-<its pak's name>.txt: aidyn.mpk, aidyn-patch.mpk, ...), all read for
    // the title screen's overview.
    constexpr const char* kAchStems[4] = { "aidyn", "aidyn-patch", "aidyn-plus", "action-edition" };
    constexpr const char* kAchVersions[4] = { "Original", "Aidyn Patch", "Aidyn Plus", "Action Edition" };
    using AchMap = std::map<std::string, std::string>;  // id -> when

    AchMap ach_read(const std::string& stem) {
        AchMap out;
        std::ifstream in(save_dir / ("achievements-" + stem + ".txt"));
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind("unlocked ", 0) != 0) continue;
            const std::string rest = line.substr(9);
            const size_t sp = rest.find(' ');
            out[rest.substr(0, sp)] = sp == std::string::npos ? "" : rest.substr(sp + 1);
        }
        return out;
    }

    // A hidden achievement shows nothing until it is earned (no ??? row, not in the group's header or the totals). Only
    // ones that a version can't earn are: Fair Trader in Action Edition (spitzdano: its shops are its own fix, so Fair
    // play's Fair trade isn't offered there) and Old Stock in the mods (Better shops is the Original's only). The side quests and optional bosses show as ??? so they can be counted.
    bool ach_hidden(const Achievement& a, int version) {
        return (version == 3 && std::strcmp(a.id, "fair_trade") == 0) ||
               (version != 0 && std::strcmp(a.id, "fair_shops") == 0);  // Better shops is the Original's only
    }

    // What a version has earned, and the total it is out of (every achievement but the hidden ones not yet earned).
    struct AchCount { int earned, total; };
    AchCount ach_count(const AchMap& m, int version) {
        AchCount c{ 0, 0 };
        for (const Achievement& a : achievements()) {
            const bool got = m.count(a.id) != 0;
            c.earned += got ? 1 : 0;
            c.total += (got || !ach_hidden(a, version)) ? 1 : 0;
        }
        return c;
    }

    // The list's rows: each group's header (a == nullptr) and its achievements.
    struct AchRow { const Achievement* a; int cat, earned, total; };
    std::vector<AchRow> ach_rows(const AchMap& unlocked, int version) {
        std::vector<AchRow> rows;
        for (int c = 0; c < kCatCount; c++) {
            int total = 0, earned = 0;
            for (const Achievement& a : achievements()) {
                if (ach_cat(a.id) != c) continue;
                const bool got = unlocked.count(a.id) != 0;
                earned += got ? 1 : 0;
                total += (got || !ach_hidden(a, version)) ? 1 : 0;
            }
            if (total == 0) continue;  // a hidden group with nothing found yet isn't there
            rows.push_back({ nullptr, c, earned, total });
            for (const Achievement& a : achievements()) {
                if (ach_cat(a.id) == c && (unlocked.count(a.id) || !ach_hidden(a, version))) rows.push_back({ &a, c, 0, 0 });
            }
        }
        return rows;
    }

    // A bar of `frac` (0..1): a dark track, the fill over it (the tinted ach_bar picture).
    gpr ach_bar(uint8_t* rdram, gpr g, float x, float y, float w, float h, float frac, uint32_t fill, uint32_t track, int fade) {
        const int i = branding_index("ach_bar");
        if (i < 0) return g;
        const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
        const auto& img = aidyn::branding::kImages[i];
        g = tinted_image_state(rdram, g, track << 8 | (uint32_t)(fade * 7 / 8));
        g = draw_rgba16(rdram, g, i, x * hs, y * vs, w / img.w * hs, h / img.h * vs);
        if (frac > 0.0f) {
            g = tinted_image_state(rdram, g, fill << 8 | (uint32_t)fade);
            g = draw_rgba16(rdram, g, i, x * hs, y * vs, std::max(1.0f, w * std::min(frac, 1.0f)) / img.w * hs, h / img.h * vs);
        }
        return g;
    }

    struct AchInk { uint32_t head, earned, locked; };

    // `visible` rows of the list from `top`, the highlighted `row` pulsing in `highlight`, from y0 in rows kCtlRowStep apart.
    gpr ach_draw_list(uint8_t* rdram, recomp_context* ctx, gpr g, const std::vector<AchRow>& rows, const AchMap& unlocked,
                      int version, int row, int top, int visible, float left, float right, float y0, const AchInk& ink,
                      uint32_t highlight, int fade) {
        const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
        const int n = (int)rows.size();
        constexpr float kMedal = 9.0f;
        copy_branding(rdram);
        g = prompt_state(rdram, g, (uint8_t)fade);  // the medals
        for (int i = 0; i < visible && top + i < n; i++) {
            const AchRow& r = rows[top + i];
            if (r.a == nullptr) continue;
            const std::string name = unlocked.count(r.a->id) ? ach_medal_name(kCatMedals[r.cat], version) : "ach_medal_locked";
            const int m = branding_index(name.c_str());
            if (m >= 0) g = draw_rgba16(rdram, g, m, left * hs, (y0 + kCtlRowStep * i - 0.8f) * vs, kMedal / 20.0f * hs, kMedal / 20.0f * vs);
        }
        g = ctl_state(rdram, ctx, g);
        for (int i = 0; i < visible && top + i < n; i++) {
            const AchRow& r = rows[top + i];
            const float y = y0 + kCtlRowStep * i;
            if (r.a == nullptr) {
                g = ctl_text(rdram, ctx, g, kCatNames[r.cat], left, y, kCtlScale, top + i == row ? highlight : ink.head, fade);
                g = ctl_text(rdram, ctx, g, std::to_string(r.earned) + " / " + std::to_string(r.total), right, y, 0.5f,
                             ink.head, fade, true);
                continue;
            }
            const auto it = unlocked.find(r.a->id);
            const bool got = it != unlocked.end();
            g = ctl_text(rdram, ctx, g, got || !ach_secret(r.cat) ? r.a->title : "???", left + 12.0f, y, kCtlScale,
                         top + i == row ? highlight : got ? ink.earned : ink.locked, fade);
            if (got && it->second.size() >= 10) {
                g = ctl_text(rdram, ctx, g, it->second.substr(0, 10), right, y, 0.5f, ink.locked, fade, true);
            }
        }
        return g;
    }

    int ach_row_limit(int row, int n) { return std::clamp(row, 0, std::max(0, n - 1)); }

    // Under the list: how the highlighted one is earned (a secret one not yet earned: that it shows once it is), in up
    // to two lines of `width`, centred on `centre` from y.
    gpr ach_describe(uint8_t* rdram, recomp_context* ctx, gpr g, const std::vector<AchRow>& rows, const AchMap& unlocked,
                     int row, float centre, float y, float width, uint32_t ink, int fade) {
        if (row < 0 || row >= (int)rows.size()) return g;
        const AchRow& r = rows[row];
        std::string text;
        if (r.a == nullptr) {
            text = ach_secret(r.cat) ? "Each shows what it is once you have earned it." : "";
        } else if (!unlocked.count(r.a->id) && ach_secret(r.cat)) {
            text = "Not earned yet: it shows what it is once you have.";
        } else {
            text = ach_how(r.a->id);
        }
        if (text.empty()) return g;
        constexpr float kScale = 0.5f;
        const gpr font = MEM_W(0, kFontPtr);
        std::vector<std::string> lines(1);
        std::stringstream words(text);
        std::string w;
        while (words >> w) {
            const std::string tryline = lines.back().empty() ? w : lines.back() + " " + w;
            if (!lines.back().empty() && ctl_width(rdram, ctx, font, tryline, kScale) > width * 0.86f && lines.size() < 2) lines.push_back(w);
            else lines.back() = tryline;
        }
        for (size_t k = 0; k < lines.size(); k++) {
            g = ctl_text(rdram, ctx, g, lines[k], centre, y + 8.0f * k, kScale, ink, fade, false, true);
        }
        return g;
    }
}

namespace {
    int ach_row = 0, ach_top = 0;
}

void ach_open(uint8_t* rdram, recomp_context* ctx) {
    ach_load();
    rc.kind = kRcAchievements;
    rc.held = 0xFFFFFFFF;  // the A that opened it is still down
    ach_row = 0;
    ach_top = 0;
}

// The pause menu's page: this version's list.
gpr achievements_page(uint8_t* rdram, recomp_context* ctx, gpr g, uint32_t b, uint32_t pressed, uint32_t act) {
    const std::vector<AchRow> rows = ach_rows(ach.unlocked, running_version_index());
    const int n = (int)rows.size();
    constexpr int kVisible = 12;  // and two lines of the highlighted one's description under them
    if (!rc.closing && rc.fade == 255) {
        static uint32_t seen = 0;
        const PointerPick p = pointer_pick(kRowsTop - 2.0f, kCtlRowStep, std::min(kVisible, n - ach_top), kRowsLeft - 8.0f, kRowsRight + 4.0f, seen);
        if (p.row >= 0 && ach_top + p.row != ach_row) { ach_row = ach_top + p.row; rc_sound(rdram, ctx, 0x73B, 30); }
    }
    if (!rc.closing && rc.fade == 255) {
        if (act & 0x0800) { ach_row = (ach_row + n - 1) % n; rc_sound(rdram, ctx, 0x73B, 30); }
        if (act & 0x0400) { ach_row = (ach_row + 1) % n; rc_sound(rdram, ctx, 0x73B, 30); }
        if (act & 0x0200) { ach_row = std::max(0, ach_row - kVisible); rc_sound(rdram, ctx, 0x73B, 30); }
        if (act & 0x0100) { ach_row = std::min(n - 1, ach_row + kVisible); rc_sound(rdram, ctx, 0x73B, 30); }
        if (pressed & (0x4000 | 0x1000)) {
            rc.closing = true;
            rc_sound(rdram, ctx, 0x741, 60);
        }
    }
    ach_row = ach_row_limit(ach_row, n);
    if (ach_row < ach_top) ach_top = ach_row;
    if (ach_row >= ach_top + kVisible) ach_top = ach_row - kVisible + 1;
    rc.fade = std::clamp(rc.fade + (rc.closing ? -60 : 60), 0, 255);
    call_game(rdram, ctx, Utilities__SetAlpha, (uint32_t)rc.list, (uint32_t)(255 - rc.fade));
    if (rc.closing && rc.fade == 0) {
        if (b == 0) rc_end();
        return g;
    }
    rc.pulse++;
    const float left = kRowsLeft, right = kRowsRight, top = kRowsTop, centre = (left + right) / 2.0f;
    {  // the title, a picture in halves like the ReChronicled page's (4 KB of TMEM each)
        copy_branding(rdram);
        const int tl = branding_index("ach_title_l"), tr = branding_index("ach_title_r");
        const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
        if (tl >= 0 && tr >= 0) {
            const float w = aidyn::branding::kImages[tl].w;
            g = prompt_state(rdram, g, (uint8_t)rc.fade);
            g = draw_rgba16(rdram, g, tl, (centre - w) * hs, (top - 31.0f) * vs, hs, vs);
            g = draw_rgba16(rdram, g, tr, centre * hs, (top - 31.0f) * vs, hs, vs);
        }
    }
    const AchCount counts = ach_count(ach.unlocked, running_version_index());
    const int earned = counts.earned, total = counts.total;
    g = ach_bar(rdram, g, left, top - 6.0f, right - left, 3.0f, (float)earned / (float)total, 0x9A5A2A, 0xC8B494, rc.fade);
    g = ctl_state(rdram, ctx, g);
    g = ctl_text(rdram, ctx, g, std::to_string(earned) + " / " + std::to_string(total), right, top - 14.0f, 0.55f, kMenuInk,
                 rc.fade, true);
    g = ach_draw_list(rdram, ctx, g, rows, ach.unlocked, running_version_index(), ach_row, ach_top, kVisible, left, right, top - 2.0f,
                      { 0x442A22, kMenuInk, 0xA09090 }, rc_highlight(), rc.fade);
    g = ach_describe(rdram, ctx, g, rows, ach.unlocked, ach_row, centre, top - 2.0f + kCtlRowStep * kVisible + 2.0f, right - left,
                     0x442A22, rc.fade);
    const bool kb = aidyn::input::keyboard_last();
    const std::string back = kb ? keys_of(aidyn::controls::kB, false) : pad_name("B");
    g = ctl_text(rdram, ctx, g, "Up / down: scroll   " + back + ": back", centre, top - 2.0f + kCtlRowStep * (kVisible + 2) + 3.0f,
                 kCtlScale, kMenuInk, rc.fade, false, true);
    return g;
}

// The title menu's Achievements: a panel over the title screen, all four versions with their progress, A opens one's list.
namespace {
    struct TitleAch {
        bool open = false, closing = false;
        int fade = 0, pulse = 0, repeat = 0, level = 0, sel = 0, row = 0, top = 0;
        uint32_t held = 0xFFFFFFFF;
        AchMap views[4];
    } ta;

}

void title_ach_open(uint8_t* rdram, recomp_context* ctx) {
    ta = TitleAch{};
    ta.open = true;
    for (int i = 0; i < 4; i++) ta.views[i] = ach_read(kAchStems[i]);
    ta.sel = running_version_index();
    aidyn::input::set_capture(true);
}

gpr title_ach_page(uint8_t* rdram, recomp_context* ctx, gpr g) {
    if (!ta.open) return g;
    if (!heap_pointer(MEM_W(0, kTitleScreen))) {  // the title is gone (a version switch, a game starting)
        ta = TitleAch{};
        aidyn::input::set_capture(false);
        return g;
    }
    uint32_t b = 0;
    float sx = 0.0f, sy = 0.0f;
    aidyn::input::captured(&b, &sx, &sy);
    if (sy > 0.5f) b |= 0x0800;
    if (sy < -0.5f) b |= 0x0400;
    if (sx < -0.5f) b |= 0x0200;
    if (sx > 0.5f) b |= 0x0100;
    const uint32_t pressed = ta.held == 0xFFFFFFFF ? 0 : (b & ~ta.held);
    ta.held = (ta.held == 0xFFFFFFFF && (b & 0x8000)) ? 0xFFFFFFFF : b;
    const uint32_t dirs = b & 0x0F00;
    ta.repeat = dirs != 0 ? ta.repeat + 1 : 0;
    const uint32_t act = pressed | ((ta.repeat > 24 && ta.repeat % 6 == 0) ? dirs : 0);
    const AchMap& view = ta.views[ta.sel];
    const std::vector<AchRow> rows = ach_rows(view, ta.sel);
    const int n = (int)rows.size();
    constexpr int kVisible = 7;  // and two lines of the highlighted one's description under them
    constexpr float kLeft = 58.0f, kRight = 262.0f, kBodyTop = 59.0f, kVersionStep = 27.0f;
    if (!ta.closing && ta.fade == 255) {
        static uint32_t seen = 0;
        if (ta.level == 0) {
            const PointerPick p = pointer_pick(kBodyTop - 3.0f, kVersionStep, 4, 44.0f, 276.0f, seen);
            if (p.row >= 0 && p.row != ta.sel) { ta.sel = p.row; rc_sound(rdram, ctx, 0x73B, 30); }
            if (act & 0x0800) { ta.sel = (ta.sel + 3) % 4; rc_sound(rdram, ctx, 0x73B, 30); }
            if (act & 0x0400) { ta.sel = (ta.sel + 1) % 4; rc_sound(rdram, ctx, 0x73B, 30); }
            if (pressed & 0x8000) { ta.level = 1; ta.row = ta.top = 0; rc_sound(rdram, ctx, 0x740, 60); }
            else if (pressed & (0x4000 | 0x1000)) { ta.closing = true; rc_sound(rdram, ctx, 0x741, 60); }
        } else {
            const PointerPick p = pointer_pick(kBodyTop + 14.0f - 2.0f, kCtlRowStep, std::min(kVisible, n - ta.top), 44.0f, 276.0f, seen);
            if (p.row >= 0 && ta.top + p.row != ta.row) { ta.row = ta.top + p.row; rc_sound(rdram, ctx, 0x73B, 30); }
            if (act & 0x0800) { ta.row = (ta.row + n - 1) % n; rc_sound(rdram, ctx, 0x73B, 30); }
            if (act & 0x0400) { ta.row = (ta.row + 1) % n; rc_sound(rdram, ctx, 0x73B, 30); }
            if (act & 0x0200) { ta.row = std::max(0, ta.row - kVisible); rc_sound(rdram, ctx, 0x73B, 30); }
            if (act & 0x0100) { ta.row = std::min(n - 1, ta.row + kVisible); rc_sound(rdram, ctx, 0x73B, 30); }
            if (pressed & (0x4000 | 0x1000)) { ta.level = 0; rc_sound(rdram, ctx, 0x741, 60); }
        }
    }
    ta.row = ach_row_limit(ta.row, n);
    if (ta.row < ta.top) ta.top = ta.row;
    if (ta.row >= ta.top + kVisible) ta.top = ta.row - kVisible + 1;
    ta.fade = std::clamp(ta.fade + (ta.closing ? -60 : 60), 0, 255);
    if (ta.closing && ta.fade == 0 && b == 0) {
        ta = TitleAch{};
        aidyn::input::set_capture(false);
        return g;
    }
    ta.pulse++;
    const int fade = ta.fade;
    const CtlHost h{ true, fade, ta.closing, ta.pulse, 0 };
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    const float centre = 160.0f;
    g = title_panel(rdram, ctx, g, 40.0f, 20.0f, 280.0f, 194.0f, (uint32_t)fade);
    copy_branding(rdram);
    {  // the title picture on the top bar, as the Versions panel's
        const int tl = branding_index("ach_title_l"), tr = branding_index("ach_title_r");
        if (tl >= 0 && tr >= 0) {
            const float w = aidyn::branding::kImages[tl].w;
            g = prompt_state(rdram, g, (uint8_t)fade);
            g = draw_rgba16(rdram, g, tl, (centre - w) * hs, 28.5f * vs, hs, vs);
            g = draw_rgba16(rdram, g, tr, centre * hs, 28.5f * vs, hs, vs);
        }
    }
    if (ta.level == 0) {
        for (int i = 0; i < 4; i++) {
            const float y = kBodyTop + kVersionStep * i;
            const int earned = ach_count(ta.views[i], i).earned, total = ach_count(ta.views[i], i).total;
            if (i == ta.sel) {  // the title's copper marker
                const int mark = branding_index("ver_mark");
                if (mark >= 0) {
                    g = prompt_state(rdram, g, (uint8_t)fade);
                    g = draw_rgba16(rdram, g, mark, 47.0f * hs, (y - 1.0f) * vs, hs, vs);
                }
            }
            g = ach_bar(rdram, g, kLeft + 4.0f, y + 12.0f, kRight - kLeft - 4.0f, 4.0f, (float)earned / (float)total, 0xE8B850, 0x20282E, fade);
        }
        g = ctl_state(rdram, ctx, g);
        for (int i = 0; i < 4; i++) {
            const float y = kBodyTop + kVersionStep * i;
            const int earned = ach_count(ta.views[i], i).earned, total = ach_count(ta.views[i], i).total;
            const uint32_t ink = i == ta.sel ? ctl_highlight(h) : 0xF2E6C8;
            g = ctl_text(rdram, ctx, g, kAchVersions[i], kLeft + 4.0f, y, 0.8f, ink, fade);
            if (i == running_version_index()) {
                g = ctl_text(rdram, ctx, g, "playing", kLeft + 12.0f + ctl_width(rdram, ctx, MEM_W(0, kFontPtr), kAchVersions[i], 0.8f),
                             y + 2.0f, 0.5f, 0xE8C060, fade);
            }
            g = ctl_text(rdram, ctx, g, std::to_string(earned) + " / " + std::to_string(total), kRight, y, 0.8f, 0xE8C060, fade, true);
        }
    } else {
        const int earned = ach_count(view, ta.sel).earned, total = ach_count(view, ta.sel).total;
        g = ach_bar(rdram, g, kLeft, kBodyTop + 10.0f, kRight - kLeft, 3.0f, (float)earned / (float)total, 0xE8B850, 0x20282E, fade);
        g = ctl_state(rdram, ctx, g);
        g = ctl_text(rdram, ctx, g, kAchVersions[ta.sel], kLeft, kBodyTop - 1.0f, 0.7f, 0xE8C060, fade);
        g = ctl_text(rdram, ctx, g, std::to_string(earned) + " / " + std::to_string(total), kRight, kBodyTop - 1.0f, 0.7f, 0xE8C060, fade, true);
        g = ach_draw_list(rdram, ctx, g, rows, view, ta.sel, ta.row, ta.top, kVisible, kLeft, kRight, kBodyTop + 14.0f,
                          { 0xE8C060, 0xF2E6C8, 0x8C8470 }, ctl_highlight(h), fade);
        g = ach_describe(rdram, ctx, g, rows, view, ta.row, centre, kBodyTop + 14.0f + kCtlRowStep * kVisible + 3.0f,
                         kRight - kLeft, 0xC8BFA8, fade);
    }
    const bool kb = aidyn::input::keyboard_last();
    const std::string a_key = kb ? keys_of(aidyn::controls::kA, false) : pad_name("A"), b_key = kb ? keys_of(aidyn::controls::kB, false) : pad_name("B");
    g = ctl_text(rdram, ctx, g, ta.level == 0 ? a_key + ": open   " + b_key + ": back" : "Up / down: scroll   " + b_key + ": back",
                 centre, 167.0f, 0.55f, 0xC8BFA8, fade, false, true);  // above the closing bar's rail
    return g;
}

// ---- The versions list (title screen) ----
// Y on the title card opens a panel listing the versions: Original first, then the mods (Aidyn Patch, Aidyn Plus, Action
// Edition). Up and Down choose (the pad's D-pad or stick, or the keyboard's movement keys), A plays the chosen one (the
// game restarts into it: aidyn::switch_version; the running one just closes the list), B, Start or Y again close it.
// One whose ROM isn't stored says "not found" and can't be chosen. The game gets no input meanwhile
// (aidyn::input::set_capture), as under the Controls page. draw_title_branding calls the panel each frame the card is
// drawn; if that stops (the card goes away), the watchdog below lets the input go.
namespace {
    struct VersionsPanel {
        bool open = false, closing = false, locked = true;  // locked: the press that opened it is still down
        bool y_was = true;
        int sel = 0, fade = 0, pulse = 0, repeat = 0;
        uint32_t held = 0;
        std::chrono::steady_clock::time_point last{};
    } vers;

    void title_versions_open() {
        if (vers.open) return;
        vers = VersionsPanel{};
        vers.open = true;
        vers.sel = running_version();
        vers.last = std::chrono::steady_clock::now();
        aidyn::input::set_capture(true);
    }

    void versions_close_now() {
        vers = VersionsPanel{};
        aidyn::input::set_capture(false);
    }

}

gpr title_versions_panel(uint8_t* rdram, gpr g) {
    recomp_context* ctx = frame_ctx;
    if (!vers.open || ctx == nullptr) return g;
    const auto now = std::chrono::steady_clock::now();
    const bool step = now - vers.last >= std::chrono::milliseconds(8);  // the card may draw more than once a frame
    if (step) {
        vers.last = now;
        uint32_t b = 0;
        float sx = 0.0f, sy = 0.0f;
        aidyn::input::captured(&b, &sx, &sy);
        if (sy > 0.5f) b |= 0x0800;
        if (sy < -0.5f) b |= 0x0400;
        const bool y = aidyn::input::c_up_held();
        const bool y_pressed = y && !vers.y_was;
        vers.y_was = y;
        if (vers.locked && !y && !(b & 0x8000)) vers.locked = false;
        const uint32_t pressed = vers.locked ? 0 : (b & ~vers.held);
        vers.held = b;
        const uint32_t dirs = b & 0x0C00;
        vers.repeat = dirs != 0 ? vers.repeat + 1 : 0;
        const uint32_t act = pressed | ((vers.repeat > 24 && vers.repeat % 6 == 0) ? dirs : 0);
        if (!vers.closing) {
            static uint32_t seen = 0;
            const PointerPick p = pointer_pick(52.0f + 40.0f - 1.5f, 13.5f, kVersionCount, 70.0f, 250.0f, seen);
            if (p.row >= 0 && p.row != vers.sel) { vers.sel = p.row; rc_sound(rdram, ctx, 0x740, 60); }
        }
        if (!vers.closing) {
            if (act & 0x0800) {
                vers.sel = (vers.sel + kVersionCount - 1) % kVersionCount;
                rc_sound(rdram, ctx, 0x740, 60);
            } else if (act & 0x0400) {
                vers.sel = (vers.sel + 1) % kVersionCount;
                rc_sound(rdram, ctx, 0x740, 60);
            } else if (pressed & 0x8000) {  // A
                if (version_here(vers.sel)) {
                    rc_sound(rdram, ctx, 0x740, 60);
                    vers.closing = true;
                    if (vers.sel != running_version()) {
                        aidyn::switch_version(kVersions[vers.sel]);  // restarts: returns only if that fails
                    }
                }
            } else if ((pressed & (0x4000 | 0x1000)) || y_pressed) {  // B, Start, Y: back
                rc_sound(rdram, ctx, 0x741, 60);
                vers.closing = true;
            }
        }
        vers.fade = std::clamp(vers.fade + (vers.closing ? -60 : 60), 0, 255);
        vers.pulse++;
        if (vers.closing && vers.fade == 0) {
            versions_close_now();
            return g;
        }
    }
    const int fade = vers.fade;
    constexpr float kLeft = 70.0f, kRight = 250.0f, kTop = 52.0f, kBottom = 170.0f;
    g = title_panel(rdram, ctx, g, kLeft, kTop, kRight, kBottom, (uint32_t)fade);
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    const CtlHost h{ true, fade, vers.closing, vers.pulse, 0 };
    // Everything is pictures in the title menu's own looks (make_branding.py): the heading like Menu and Load Game, the
    // names in the weight of its words (tinted here), the hints with the button icons or their keys.
    auto pic = [&](const char* name, float x, float y, uint32_t rgb) {
        const int i = title_image(name);
        if (i < 0) return;
        g = tinted_image_state(rdram, g, rgb << 8 | (uint32_t)fade);
        g = draw_rgba16(rdram, g, i, x * hs, y * vs, hs, vs);
    };
    auto width = [&](const char* name) {
        const int i = title_image(name);
        return i < 0 ? 0.0f : (float)ink_width(i);
    };
    const float centre = (kLeft + kRight) / 2.0f;
    {
        const int i = find_image("rc_title_versions");
        if (i >= 0) {
            pic("rc_title_versions", centre - aidyn::branding::kImages[i].w / 2.0f, kTop + 8.5f, 0xFFFFFF);
        }
    }
    static const char* kNames[kVersionCount] = { "rc_dd_1", "vw_patch", "vw_plus", "vw_action" };
    const int run = running_version();
    for (int i = 0; i < kVersionCount; i++) {
        const float y = kTop + 38.0f + 13.5f * i;
        const bool here = version_here(i);
        const uint32_t ink = i == vers.sel ? ctl_highlight(h) : here ? 0xF2E6C8 : 0x8C8470;
        if (i == vers.sel) {  // the title's copper marker
            pic("ver_mark", kLeft + 8.0f, y - 0.5f, 0xFFFFFF);
        }
        pic(kNames[i], kLeft + 22.0f, y, ink);
        if (i == run) {
            pic("vw_playing", kRight - 22.0f - width("vw_playing"), y, 0xE8C060);
        } else if (!here) {
            pic("vw_missing", kRight - 22.0f - width("vw_missing"), y, 0x8C8470);
        }
    }
    // Who made the highlighted one, under the list (spitzdano: the mods' authors credited; the README says more).
    static const char* kMadeBy[kVersionCount] = { "By H2O Entertainment, published by THQ (2001)", "A rebalance by halibabica",
                                                  "An overhaul by halibabica", "A mod by MDoulos" };
    // A missing version says why instead: no ROM for it, or a file in the ROMs folder that looked like Aidyn but is none of
    // the four ROMs (aidyn::rejected_roms: the 1.0 dump with another hash, an older Action Edition, a patch applied to
    // the wrong base...), so the player isn't left wondering why a ROM they put there doesn't count.
    std::string under = kMadeBy[vers.sel];
    if (!version_here(vers.sel)) {
        const auto& rejected = aidyn::rejected_roms();
        if (rejected.empty()) {
            under = "No ROM for this one yet: see the ROMs folder";
        } else {
            std::string first = rejected[0];
            if (first.size() > 24) first = first.substr(0, 22) + "..";
            under = first + (rejected.size() > 1 ? " and " + std::to_string(rejected.size() - 1) + " more aren't ROMs this game takes"
                                                 : " isn't a ROM this game accepts");
        }
    }
    g = ctl_state(rdram, ctx, g);
    g = ctl_text(rdram, ctx, g, under.c_str(), centre, kTop + 38.0f + 13.5f * kVersionCount + 5.0f, 0.5f, 0xC8BFA8, fade,
                 false, true);
    // The hints sit inside the closing bar (16 units, its rails at the top and bottom edges), centred in it: the 11-unit
    // icons at 85% (at full size their rims touched both rails, spitzdano: the A and B looked cut off).
    constexpr float kHint = 0.85f;
    const float footer = (width("dlg_choose") + width("dlg_back")) * kHint + 12.0f;
    const float foot_y = kBottom - 7.0f - 11.0f * kHint / 2.0f;  // the space between the rails is centred 7 up
    auto hint = [&](const char* name, float x) {
        const int i = title_image(name);
        if (i < 0) return;
        g = tinted_image_state(rdram, g, 0xF2E6C800u | (uint32_t)fade);
        g = draw_rgba16(rdram, g, i, x * hs, foot_y * vs, hs * kHint, vs * kHint);
    };
    hint("dlg_choose", centre - footer / 2.0f);
    hint("dlg_back", centre - footer / 2.0f + width("dlg_choose") * kHint + 12.0f);
    return g;
}

// Each frame: lets the game have its input again if the card stopped drawing the panel (a state change under it).
void title_versions_watchdog() {
    if (vers.open && std::chrono::steady_clock::now() - vers.last > std::chrono::milliseconds(300)) {
        versions_close_now();
    }
}

// ---- Fair play ----
// Three fixes for the original's loopholes, chosen on a panel when a New Game begins and fixed for that playthrough (on
// by default; each has its own achievement, earned by finishing the game with it on the whole way):
//   Healer rule     a healer can't lay hands on someone who healed them since the party last rested (camping, an inn:
//                   Party::CampHeal), so two healers can't heal each other up for free (#33). Honest Healer.
//   Fair trade      a shop never sells an item for less than it would pay for it. The game prices with
//                   f = (keeper's Merchant - the party's best) x 0.05: you buy at price x markup x (1 + f) and sell at
//                   base x (1 - f) / 2, so a party out-ranking the keeper (by 7, or at all on half-price stock) could
//                   buy and sell back at a profit for ever. Fair Trader.
//   Honest alchemy  a potion sells for no more than its ingredients' base price (the original sold a Restore Potion
//                   brewed from 150 gold of reagents for about 1,200). True Alchemist.
// The rules travel with each save the port writes (save-rules.txt beside the saves: the save's hash, the three as 0/1);
// a save without a record (made before) plays with none of them, and its playthrough can't earn their achievements.
// Always on, outside the panel: Sholeh's intelligence (35 in the original and Aidyn Patch) is saved in 5 bits and came
// back as 3; any stat a save cut below the character's starting value gets its 32 back (fair_fix_stats).
// The ReChronicled page's Fair play row says which are on (it can't change them). Two rows there can: Treasure sparkle
// (on for good, no Keen Eye) and Fights stay won (off for good, no Settled Scores).
//   Fights stay won (Settled Scores) a group of monsters beaten stays beaten. The game brings back a group
//                   that has no "defeated" flag of its own (52 of its 1,085 groups, such as the Gwernia inn cellar's
//                   bats, and townsfolk who fight once spoken to) after three trips through a door or to another map
//                   (its voxel chart, 19 places, counts them down: WriteTo_VoxelChart's last argument 3, in
//                   CombatStateFunc_12). With the rule each such win of a group with no conversation (borg_13) is kept
//                   (its map and voxel), with the save, and some_monsterparty_checker finds it there: the group never
//                   comes back. Townsfolk keep the game's way.
//   Fixed loot (Sealed Fate) reloading a save can't change what a chest holds, nor a fixed fight's enemies and
//                   spoils. The game rolls them all from one random number generator (gGlobals.rngSeed, an LCG reset to
//                   the same value at every start) that the weather, the sky and every fight keep moving, so opening a
//                   chest a moment later after a reload rolls it again. With the rule, while get_chest_loot,
//                   battle_setup_func (the group's numbers, the battlefield) and calc_combat_loot run, it runs from a
//                   seed made from the playthrough's own (chosen at New Game, kept with the save) and the chest's or
//                   group's place (its map and position), then goes back to where it was. Each playthrough
//                   rolls differently; within one, a chest always holds the same. Camp ambushes stay random.
// The panel's last row is a help rather than a rule: the treasure sparkle ("Treasure sparkle", below), off by default.
// Once on it stays on for the playthrough (the ReChronicled page can turn it on later, never off), and a playthrough
// that never had it earns Keen Eye at the end.
// A record is the save's hash, then the three rules, the sparkle, fights stay won, chests stay empty, better shops and
// fixed loot as 0/1 (the rules x for a save from before), then the groups beaten and the containers emptied for good
// (hex, comma-separated; - for none), then the loot seed (hex; a record from before fixed loot has none, and the rule off).
namespace {
    struct FairRules {
        bool known = true;  // chosen at New Game (false: a save from before, or a playthrough without a record)
        bool on[3] = { true, true, true };
        bool sparkle = false;
        bool stay_won = true;
        bool chests = true;
        bool shops = false;  // Better shops: Action Edition's stock (the Original only, off by default)
        bool fixed_loot = true;
        uint64_t loot_seed = 0;  // fixed loot's: chosen at New Game
        std::set<uint32_t> beaten;  // groups beaten for good: voxel index << 24 | map (mapDatA, the cell's x, y)
        std::set<uint32_t> looted;  // containers emptied for good: the same keys
    };
    FairRules fair;             // this playthrough's
    FairRules fair_pending;     // the panel's choice, for the game about to begin
    std::map<uint64_t, FairRules> fair_records;
    bool fair_records_loaded = false;
    // The panel's rows: the three rules, fights stay won, chests stay empty, fixed loot, the sparkle, better shops.
    constexpr int kFairRows = 8, kStayWonRow = 3, kChestsRow = 4, kLootRow = 5, kSparkleRow = 6, kShopsRow = 7;
    constexpr const char* kFairNames[kFairRows] = { "Healer rule", "Fair trade", "Honest alchemy", "Fights stay won",
                                                     "Chests stay empty", "Fixed loot", "Treasure sparkle", "Better shops" };
    constexpr const char* kFairAch[kFairRows] = { "Honest Healer", "Fair Trader", "True Alchemist", "Settled Scores",
                                                   "Fair Finder", "Sealed Fate", "Keen Eye", "Old Stock" };
    constexpr const char* kFairWhy[kFairRows][2] = {
        { "A healer can't lay hands on someone who", "healed them since the party last rested." },
        { "A shop never sells an item for less than", "it would pay you for it." },
        { "A potion sells for no more than", "its ingredients cost." },
        { "Monsters you have beaten don't come back", "when you return (the original's few did)." },
        { "A chest you have emptied stays empty (the", "original refilled a few; plants regrow)." },
        { "Reloading can't change what a chest holds,", "nor a set fight's foes and what they drop." },
        { "A star shows the chests and hidden treasure", "near you that you can see, until opened." },
        { "Shops carry Action Edition's stock (by MDoulos):", "fuller, and fitting each trade." },
    };
    // Action Edition's shops are its own fix (spitzdano): Fair trade isn't offered there, nor Fair Trader.
    bool fair_trade_offered() {
        return aidyn::settings::game().rom_patch != aidyn::settings::RomPatch::ActionEdition;
    }
    // Better shops is the Original's only: each mod stocks its shops its own way (Aidyn Patch 34 of the 75, Plus 52,
    // Action Edition is where the stock comes from), and MDoulos asked that they keep theirs.
    bool fair_shops_offered() {
        return aidyn::settings::game().rom_patch == aidyn::settings::RomPatch::None;
    }
    bool fair_offered(int row) {
        return row == 1 ? fair_trade_offered() : row == kShopsRow ? fair_shops_offered() : true;
    }
    constexpr gpr kFairText = (gpr)(int32_t)0x80F82000;  // the healer rule's message for the game (0x100 bytes)

    std::filesystem::path fair_path() { return save_dir / "save-rules.txt"; }

    void fair_load_records() {
        if (fair_records_loaded || save_dir.empty()) return;
        fair_records_loaded = true;
        read_records(fair_path(), [](std::istringstream& words) {  // (a damaged line passed over: read_records, #86)
            std::string hex, bits;
            uint64_t h = 0;
            if (!(words >> hex >> bits) || !parse_hex(hex, h) || bits.size() < 3 ||
                bits.find_first_not_of("01x") != std::string::npos) {
                return false;
            }
            FairRules r;
            r.known = !bits.empty() && bits[0] != 'x';
            for (int i = 0; i < 3 && i < (int)bits.size(); i++) r.on[i] = bits[i] == '1';
            r.sparkle = bits.size() > 3 && bits[3] == '1';
            r.stay_won = bits.size() > 4 && bits[4] == '1';
            r.chests = bits.size() > 5 && bits[5] == '1';
            r.shops = bits.size() > 6 && bits[6] == '1';  // a record from before Better shops: the original's
            r.fixed_loot = bits.size() > 7 && bits[7] == '1';  // a record from before fixed loot: off
            auto keys = [&](std::set<uint32_t>& into) {
                std::string list;
                if (!(words >> list) || list == "-") return true;
                std::istringstream in(list);
                for (std::string k; std::getline(in, k, ',');) {
                    uint64_t key = 0;
                    if (k.empty()) continue;
                    if (!parse_hex(k, key, 8)) return false;
                    into.insert((uint32_t)key);
                }
                return true;
            };
            if (!keys(r.beaten) || !keys(r.looted)) return false;
            std::string seed;
            if (words >> seed && !parse_hex(seed, r.loot_seed)) return false;
            if (r.loot_seed == 0) r.fixed_loot = false;  // nothing to roll from
            fair_records[h] = r;
            return true;
        });
    }

    // The record's 0/1s (also the log's): the rules, the sparkle, fights stay won, chests stay empty, better shops,
    // fixed loot.
    std::string fair_bits(const FairRules& r) {
        std::string b;
        for (int i = 0; i < 3; i++) b += r.known ? "01"[r.on[i]] : 'x';
        b += "01"[r.sparkle];
        b += r.known ? "01"[r.stay_won] : 'x';
        b += r.known ? "01"[r.chests] : 'x';
        b += r.known ? "01"[r.shops] : 'x';
        b += r.known ? "01"[r.fixed_loot] : 'x';
        return b;
    }

    // A rule in force now.
    bool fair_on(int i) { return fair.known && fair.on[i] && (i != 1 || fair_trade_offered()); }

    // (healer ID, target ID) pairs since the last rest.
    std::set<std::pair<uint16_t, uint16_t>> healed_since_rest;
}

// 0-2 the rules, 3 Keen Eye (never the sparkle), 4 chests stay empty, 5 fights stay won, 6 Old Stock (the Original
// with its own shops: Better shops off), 7 fixed loot.
bool fair_rule_kept(int i) {
    return i < 3 ? fair_on(i) : i == 3 ? fair.known && !fair.sparkle : i == 4 ? fair.known && fair.chests
         : i == 5 ? fair.known && fair.stay_won : i == 7 ? fair.known && fair.fixed_loot
         : fair.known && !fair.shops && fair_shops_offered();
}
// Better shops in force now (Action Edition's stock in the Original's shops: "Better shops", below).
bool better_shops_on() {
    static const bool test = std::getenv("AIDYN_BETTER_SHOPS_TEST") != nullptr;  // developers: in any version, any game
    return test || (fair.known && fair.shops && fair_shops_offered());
}
bool sparkle_on() { return fair.sparkle; }

// The ReChronicled page's Treasure sparkle row (A): on for the rest of this playthrough, once A is pressed twice (the
// first press says what it costs).
void sparkle_turn_on(uint8_t* rdram, recomp_context* ctx) {
    static auto asked = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (fair.sparkle) {
        notice("The treasure sparkle stays on for this game", 3000);
        rc_sound(rdram, ctx, 0x741, 60);
        return;
    }
    if (now - asked > std::chrono::seconds(4)) {
        asked = now;
        notice("Choose it again: on for good, and no Keen Eye", 4000);
        rc_sound(rdram, ctx, 0x740, 60);
        return;
    }
    asked = {};
    fair.sparkle = true;
    fprintf(stdout, "Fair play: the treasure sparkle turned on\n");
    fflush(stdout);
    notice("The treasure sparkle is on for this game", 3000);
    rc_sound(rdram, ctx, 0x740, 60);
}

bool stay_won_on() { return fair.known && fair.stay_won; }

// The ReChronicled page's Fights stay won row (A): off for the rest of this playthrough, once A is pressed twice (the
// first press says what it costs). The achievement is for finishing with the rule on the whole way, so it is given up
// (fair_rule_kept). Groups already kept lose their protection: the game brings them back its own way (its voxel chart
// never got the entry that would have counted them down, so they are simply fightable again). A game without the rule
// (an older save) has nothing to turn off.
void stay_won_turn_off(uint8_t* rdram, recomp_context* ctx) {
    static auto asked = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (!fair.known) {
        notice("This game plays without Fights stay won", 3000);
        rc_sound(rdram, ctx, 0x741, 60);
        return;
    }
    if (!fair.stay_won) {
        notice("Fights stay won is off for this game", 3000);
        rc_sound(rdram, ctx, 0x741, 60);
        return;
    }
    if (now - asked > std::chrono::seconds(4)) {
        asked = now;
        notice("Choose it again: off for good, and no Settled Scores", 4000);
        rc_sound(rdram, ctx, 0x740, 60);
        return;
    }
    asked = {};
    fair.stay_won = false;
    fair.beaten.clear();
    fprintf(stdout, "Fair play: fights stay won turned off\n");
    fflush(stdout);
    notice("Fights stay won is off for this game", 3000);
    rc_sound(rdram, ctx, 0x740, 60);
}

// Fixed loot. Each roll the rule fixes runs between a begin (a hook at the game function's entry) and
// aidyn_fixed_loot_end (one before its only return): the generator's seed is set from the playthrough's and the place's,
// and put back afterwards, so nothing else the game rolls (the weather, the fight itself) is changed.
namespace {
    constexpr gpr kRngSeed = (gpr)(int32_t)0x800D8088;  // gGlobals.rngSeed: Random's one u32, first in gGlobals
    struct FixedRoll {
        bool active = false;  // the generator runs from a fixed seed now
        uint32_t saved = 0;   // where it was, put back at the end
    } fixed_roll;
    // The last fixed fight set up (battle_setup_func): its spoils (calc_combat_loot, once it is won) are rolled from
    // the same place. A camp ambush or a loaded save forgets it.
    bool fixed_fight = false;
    uint64_t fixed_fight_place = 0;
    // The fight about to start was set up by a conversation's Battle command (encounterDat_func) and by no group on
    // the map after it (battle_setup_func) nor a camp: its line-up stays the game's ("Battle starts", #85).
    bool fight_scripted = false;

    bool fixed_loot_on() { return fair.known && fair.fixed_loot && fair.loot_seed != 0; }

    uint64_t mix64(uint64_t x) {  // SplitMix64's finaliser
        x += 0x9E3779B97F4A7C15ull;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return x ^ (x >> 31);
    }

    // A chest's or a group's place, the same wherever the party stands: the map (mapDatA), the voxel's position (its
    // header's first 12 bytes, from the map's data) and `extra` (a chest's loot table, a group's flag and voxel index).
    uint64_t voxel_place(uint8_t* rdram, gpr v, uint32_t extra) {
        uint64_t k = mix64(MEM_HU(0, kMapDatA));
        for (int c = 0; c < 3; c++) k = mix64(k ^ (uint32_t)MEM_W(4 * c, v));
        return mix64(k ^ extra);
    }

    // kind: 1 a chest's loot, 2 a fight's setup, 3 its spoils (so the three never share a seed); 4 is its line-up's
    // ("Battle starts", which draws from its own generator, not the game's).
    void fixed_roll_begin(uint8_t* rdram, uint64_t place, uint32_t kind, const char* what) {
        if (fixed_roll.active) return;
        fixed_roll.saved = (uint32_t)MEM_W(0, kRngSeed);
        const uint32_t seed = (uint32_t)mix64(fair.loot_seed ^ mix64(place + kind));
        MEM_W(0, kRngSeed) = (int32_t)seed;
        fixed_roll.active = true;
        static const bool log = std::getenv("AIDYN_FAIR_LOG") != nullptr;
        if (log) {
            fprintf(stdout, "Fair play: fixed loot, %s at %016llx, seed %08x\n", what, (unsigned long long)place, seed);
            fflush(stdout);
        }
    }

    void fixed_fight_forget() { fixed_fight = false; }

    uint64_t new_loot_seed() {
        std::random_device rd;
        const uint64_t t = (uint64_t)std::chrono::steady_clock::now().time_since_epoch().count();
        const uint64_t s = mix64(((uint64_t)rd() << 32 | rd()) ^ t);
        return s != 0 ? s : 1;
    }
}

extern "C" void aidyn_fixed_loot_end(uint8_t* rdram) {
    if (!fixed_roll.active) return;
    MEM_W(0, kRngSeed) = (int32_t)fixed_roll.saved;
    fixed_roll.active = false;
}

// get_chest_loot's entry (a1 the container: a voxel's, 0x28 into it).
extern "C" void aidyn_fixed_chest_begin(uint8_t* rdram, recomp_context* ctx) {
    if (!fixed_loot_on()) return;
    const gpr v = ctx->r5 - 0x28;
    if (!heap_pointer(v)) return;
    fixed_roll_begin(rdram, voxel_place(rdram, v, MEM_HU(0x3C, v)), 1, "a chest");  // container_Dat.LootCat
}

// calc_combat_loot's entry: the spoils of the fixed fight just won.
extern "C" void aidyn_fixed_spoils_begin(uint8_t* rdram, recomp_context* ctx) {
    (void)ctx;
    if (!fixed_fight || !fixed_loot_on()) return;
    fixed_fight = false;
    fixed_roll_begin(rdram, fixed_fight_place, 3, "a fight's spoils");
}

extern "C" void aidyn_camp_ambush(void) {
    fixed_fight_forget();
    fight_scripted = false;
}

void fair_note_save(uint64_t hash) {
    fair_load_records();
    if (!fair.known && !fair.sparkle) return;  // nothing to record: it plays without the rules either way
    fair_records[hash] = fair;
    char head[32];
    snprintf(head, sizeof head, "%016llx ", (unsigned long long)hash);
    auto list = [](const std::set<uint32_t>& keys) {
        std::string l;
        for (const uint32_t k : keys) {
            char key[16];
            snprintf(key, sizeof key, "%s%x", l.empty() ? "" : ",", k);
            l += key;
        }
        return l.empty() ? std::string("-") : l;
    };
    char seed[24];
    snprintf(seed, sizeof seed, "%llx", (unsigned long long)fair.loot_seed);
    append_record(fair_path(), head + fair_bits(fair) + " " + list(fair.beaten) + " " + list(fair.looted) + " " + seed);
}

void fair_loaded_save(uint64_t hash) {
    fair_load_records();
    const auto it = find_record(fair_records, hash);
    fair = it != fair_records.end() ? it->second : FairRules{ false, { false, false, false }, false, false, false, false, false, 0 };
    healed_since_rest.clear();
    fixed_fight_forget();
    fprintf(stdout, "Fair play: loaded save %016llx, %s, %zu groups beaten and %zu containers emptied for good\n",
            (unsigned long long)hash, it != fair_records.end() ? ("rules " + fair_bits(fair)).c_str() : "no record (none on)",
            fair.beaten.size(), fair.looted.size());
    fflush(stdout);
}

// Fights stay won. battle_setup_func's entry (a0 the group's voxel): whether this fight is one to keep once won (a group
// with no "defeated" flag, +0x1E, and no conversation, monster borg_13 at +0x5C).
namespace {
    bool fight_to_keep = false;
    uint32_t beaten_key(uint32_t index, uint32_t map, uint32_t x, uint32_t y, uint32_t bcd) {
        x = (x + (bcd >> 4) - 1) & 0xFF;  // voxelChart_sub: the cell the group is in, from the party's
        y = (y + (bcd & 3) - 1) & 0xFF;
        return (index & 0xFF) << 24 | (map & 0xFF) << 16 | x << 8 | y;
    }
}

extern "C" void aidyn_battle_setup(uint8_t* rdram, recomp_context* ctx) {
    const gpr v = ctx->r4;
    fight_to_keep = heap_pointer(v) && MEM_HU(0x1E, v) == 0 && MEM_W(0x5C, v) == 0;
    fight_scripted = false;  // a group's fight, even one a conversation ended in (its line-up may vary: "Battle starts")
    // Fixed loot: the group's numbers and the battlefield are rolled from its place (aidyn_fixed_loot_end at the
    // return), and its spoils will be (aidyn_fixed_spoils_begin).
    fixed_fight = false;
    if (fixed_loot_on() && heap_pointer(v)) {
        fixed_fight_place = voxel_place(rdram, v, ((uint32_t)ctx->r6 & 0xFFFF) << 16 | ((uint32_t)ctx->r5 & 0xFFFF));
        fixed_fight = true;
        fixed_roll_begin(rdram, fixed_fight_place, 2, "a fight");
    }
    static const bool log = std::getenv("AIDYN_FAIR_LOG") != nullptr;
    if (log && heap_pointer(v)) {
        fprintf(stdout, "Fair play: a fight, group flags %u %u %u, conversation %x, voxel %u%s\n", MEM_HU(0x1C, v), MEM_HU(0x1E, v),
                MEM_HU(0x20, v), (uint32_t)MEM_W(0x5C, v), (uint32_t)ctx->r6 & 0xFFFF, fight_to_keep ? " (kept once won)" : "");
        fflush(stdout);
    }
}

// Chests stay empty. loot_func's entry (a0 the container's voxel): whether what is being opened is a chest (not a herb,
// spice or gem patch, LootType 4-6 at +0x3A: plants regrow).
namespace {
    bool chest_to_keep = false;
    constexpr gpr kEmptiedEntry = (gpr)(int32_t)0x80F814C0;  // a stand-in chart entry (0x10 bytes) for lookups
}

extern "C" void aidyn_loot_open(uint8_t* rdram, recomp_context* ctx) {
    const gpr v = ctx->r4;
    const uint32_t type = heap_pointer(v) ? MEM_HU(0x3A, v) : 0;
    chest_to_keep = heap_pointer(v) && !(type >= 4 && type <= 6);
    static const bool log = std::getenv("AIDYN_FAIR_LOG") != nullptr;
    if (log && heap_pointer(v)) {
        fprintf(stdout, "Fair play: a container opened, opened flag %u, loot type %u%s\n", MEM_HU(0x30, v), type,
                chest_to_keep ? " (a chest)" : " (a plant)");
        fflush(stdout);
    }
}

// WriteTo_VoxelChart's entry (index, mapDatA, x, y; BCD, type, count on the stack): a monster group (5) beaten
// (CombatStateFunc_12's count, 3) is kept for good, and a chest (1) with no opened flag of its own, emptied (loot_func's
// count, 10).
extern "C" void aidyn_voxel_chart_write(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t bcd = MEM_BU(0x13, ctx->r29), type = MEM_BU(0x17, ctx->r29), count = MEM_BU(0x1B, ctx->r29);
    static const bool log = std::getenv("AIDYN_FAIR_LOG") != nullptr;
    if (log) {
        fprintf(stdout, "Fair play: voxel chart: voxel %u map %u cell %u,%u bcd %02x type %u count %u\n", (uint32_t)ctx->r4 & 0xFFFF,
                (uint32_t)ctx->r5 & 0xFF, (uint32_t)ctx->r6 & 0xFF, (uint32_t)ctx->r7 & 0xFF, bcd, type, count);
        fflush(stdout);
    }
    if (type == 1 && count == 10 && chest_to_keep && fair.known && fair.chests) {
        chest_to_keep = false;
        const uint32_t key = beaten_key((uint32_t)ctx->r4 & 0xFFFF, (uint32_t)ctx->r5, (uint32_t)ctx->r6, (uint32_t)ctx->r7, bcd);
        if (fair.looted.insert(key).second) {
            fprintf(stdout, "Fair play: container %08x emptied for good\n", key);
            fflush(stdout);
        }
        return;
    }
    if (type != 5 || count != 3 || !fight_to_keep || !(fair.known && fair.stay_won)) return;
    fight_to_keep = false;
    const uint32_t key = beaten_key((uint32_t)ctx->r4 & 0xFFFF, (uint32_t)ctx->r5, (uint32_t)ctx->r6, (uint32_t)ctx->r7, bcd);
    if (fair.beaten.insert(key).second) {
        fprintf(stdout, "Fair play: group %08x beaten for good\n", key);
        fflush(stdout);
    }
}

// some_ref_obj_lookup_func's entry (the same arguments): for a container (1) emptied for good, a chart entry (a stand-in:
// its callers only test it), so loot_func and exploding_container_check leave it open and empty.
extern "C" int aidyn_emptied_for_good(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t bcd = MEM_BU(0x13, ctx->r29), type = MEM_BU(0x17, ctx->r29);
    static const bool log = std::getenv("AIDYN_FAIR_LOG") != nullptr;
    if (log && type == 1) {
        static int shown = 0;
        if (shown++ < 40) {
            fprintf(stdout, "Fair play: a container still empty? voxel %u map %u cell %u,%u bcd %02x\n", (uint32_t)ctx->r4 & 0xFFFF,
                    (uint32_t)ctx->r5 & 0xFF, (uint32_t)ctx->r6 & 0xFF, (uint32_t)ctx->r7 & 0xFF, bcd);
            fflush(stdout);
        }
    }
    if (!(fair.known && fair.chests) || fair.looted.empty()) return 0;
    if (type != 1) return 0;
    if (!fair.looted.count(beaten_key((uint32_t)ctx->r4 & 0xFFFF, (uint32_t)ctx->r5, (uint32_t)ctx->r6, (uint32_t)ctx->r7, bcd))) {
        return 0;
    }
    for (int k = 0; k < 0x10; k += 4) MEM_W(k, kEmptiedEntry) = 0;
    ctx->r2 = kEmptiedEntry;
    return 1;
}

// some_monsterparty_checker's entry (the same arguments, type for count): true for a group beaten for good, which
// look_for_monsterparties then doesn't bring back.
extern "C" int aidyn_beaten_for_good(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t bcd = MEM_BU(0x13, ctx->r29), type = MEM_BU(0x17, ctx->r29);
    static const bool log = std::getenv("AIDYN_FAIR_LOG") != nullptr;
    if (log) {
        fprintf(stdout, "Fair play: a group appears? voxel %u map %u cell %u,%u bcd %02x type %u\n", (uint32_t)ctx->r4 & 0xFFFF,
                (uint32_t)ctx->r5 & 0xFF, (uint32_t)ctx->r6 & 0xFF, (uint32_t)ctx->r7 & 0xFF, bcd, type);
        fflush(stdout);
    }
    if (!(fair.known && fair.stay_won) || fair.beaten.empty()) return 0;
    if (type != 5) return 0;
    if (!fair.beaten.count(beaten_key((uint32_t)ctx->r4 & 0xFFFF, (uint32_t)ctx->r5, (uint32_t)ctx->r6, (uint32_t)ctx->r7, bcd))) {
        return 0;
    }
    ctx->r2 = 1;
    return 1;
}

// Party::PrintHeal's entry: refused (the message in v0) when the target healed the healer since the last rest.
extern "C" int aidyn_heal_rule(uint8_t* rdram, recomp_context* ctx) {
    if (!fair_on(0)) return 0;
    const gpr party = ctx->r4;
    const gpr healer = MEM_W(4 * (ctx->r5 & 0xFF), party), target = MEM_W(4 * (ctx->r6 & 0xFF), party);
    if (!heap_pointer(healer) || !heap_pointer(target)) return 0;
    const uint16_t hid = MEM_HU(0, healer), tid = MEM_HU(0, target);
    // developers: AIDYN_FAIR_TEST_HEAL also refuses healing the same one twice, to see the refusal with one healer
    static const bool test = std::getenv("AIDYN_FAIR_TEST_HEAL") != nullptr;
    if (healed_since_rest.count({ tid, hid }) || (test && healed_since_rest.count({ hid, tid }))) {
        auto name = [&](gpr sheet) {
            std::string n;
            const gpr str = MEM_W(4, sheet);
            for (int k = 0; heap_pointer(str & ~(gpr)3) && k < 24 && MEM_B(k, str) != 0; k++) n += (char)MEM_B(k, str);
            return n;
        };
        const std::string msg = name(target) + " healed " + name(healer) + " since you last rested: " + name(healer) +
                                " can't lay hands on " + name(target) + " until you rest.";
        for (size_t k = 0; k < msg.size() && k < 0xFF; k++) MEM_B(k, kFairText) = (int8_t)msg[k];
        MEM_B(std::min<size_t>(msg.size(), 0xFF), kFairText) = 0;
        ctx->r2 = kFairText;
        return 1;
    }
    healed_since_rest.insert({ hid, tid });
    return 0;
}

extern "C" void aidyn_party_rested() { healed_since_rest.clear(); }

extern "C" void getItemPrice(uint8_t* rdram, recomp_context* ctx);
extern "C" void processIntroMenu(uint8_t* rdram, recomp_context* ctx);
extern "C" void GetIDIndex(uint8_t* rdram, recomp_context* ctx);

namespace {
    // An item's base price (ItemInstance::GetPrice: the database's, before a shop's markup).
    uint32_t base_price(uint8_t* rdram, recomp_context* ctx, gpr item) {
        return call_game(rdram, ctx, getItemPrice, (uint32_t)item) & 0xFFFF;
    }

    // The ingredients of potion `potion` at their base prices (potionRecipies: potion, spices, herbs, gemstones, rank,
    // 2 more; 15 of 7 bytes), or 0 for one with no recipe.
    uint32_t potion_ingredients(uint8_t* rdram, recomp_context* ctx, int potion) {
        static uint32_t price[3] = { 0, 0, 0 };  // spice, herb, gemstone (item IDs 0x111..0x113)
        if (price[0] == 0) {  // ItemInstance::GetPrice on a stand-in holding just the ingredient's ID
            const gpr probe = kFairText + 0x100;
            for (int k = 0; k < 3; k++) {
                MEM_H(0, probe) = (int16_t)(0x111 + k);
                price[k] = base_price(rdram, ctx, probe);
            }
        }
        for (int r = 0; r < 15; r++) {
            const gpr rec = (gpr)(int32_t)0x800D7960 + 7 * r;
            if (MEM_BU(0, rec) == potion) {
                return MEM_BU(1, rec) * price[0] + MEM_BU(2, rec) * price[1] + MEM_BU(3, rec) * price[2];
            }
        }
        return 0;
    }
}

// GetGoldPrice with its price in v1 (a0 the item, s0 set while selling): fair trade's floor, honest alchemy's cap.
extern "C" void aidyn_shop_price(uint8_t* rdram, recomp_context* ctx) {
    const gpr item = ctx->r4;
    if (!heap_pointer(item)) return;
    const bool selling = ctx->r16 != 0;
    // developers: AIDYN_FAIR_TEST_F=<f> sets the barter factor the next prices are made with (a party out-ranking the
    // keeper is negative), to see the rules act without one
    static const char* test_f = std::getenv("AIDYN_FAIR_TEST_F");
    if (test_f != nullptr) MEM_W(0, (gpr)(int32_t)0x800DEA60) = (int32_t)f32_bits(std::strtof(test_f, nullptr));
    const float f = read_f32(rdram, (gpr)(int32_t)0x800DEA60);  // gBarterFloat
    uint32_t price = (uint32_t)ctx->r3 & 0xFFFF;
    if (!selling && fair_on(1)) {
        const uint32_t sell = (uint32_t)std::max(0.0f, (float)base_price(rdram, ctx, item) * (1.0f - f) * 0.5f);
        price = std::max(price, sell);
    }
    if (selling && fair_on(2) && (MEM_HU(0, item) >> 8) == 16) {  // DB_POTION
        const uint32_t cost = potion_ingredients(rdram, ctx, MEM_HU(0, item) & 0xFF);
        if (cost > 0) price = std::min(price, cost);
    }
    static const bool log = std::getenv("AIDYN_FAIR_LOG") != nullptr;  // developers: each price the shop asks
    if (log) {
        const bool potion = (MEM_HU(0, item) >> 8) == 16;
        fprintf(stdout, "Fair play: item %04x %s, f %.2f, base %u, game %u, now %u%s\n", MEM_HU(0, item), selling ? "sold" : "bought",
                f, base_price(rdram, ctx, item), (uint32_t)ctx->r3 & 0xFFFF, price,
                potion ? (", ingredients " + std::to_string(potion_ingredients(rdram, ctx, MEM_HU(0, item) & 0xFF))).c_str() : "");
        fflush(stdout);
    }
    ctx->r3 = price;
}

// Once a second while playing: stats a save cut to 5 bits back to their real value (see above).
void fair_fix_stats(uint8_t* rdram, recomp_context* ctx) {
    static auto next = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (now < next) return;
    next = now + std::chrono::seconds(1);
    // only while a game is being played (the title keeps a party from before, half freed)
    if (heap_pointer(MEM_W(0, kTitleScreen)) || MEM_BU(0, kTrekState) != 1) return;
    const gpr party = MEM_W(0, (gpr)(int32_t)0x800D9684), edb = MEM_W(0, (gpr)(int32_t)0x800E2830);
    if (!heap_pointer(party) || !heap_pointer(edb) || !heap_pointer(MEM_W(0x10, edb))) return;
    for (int i = 0; i < 4; i++) {
        const gpr sheet = MEM_W(4 * i, party);
        const gpr stats = heap_pointer(sheet) ? MEM_W(0x18, sheet) : 0;
        if (!heap_pointer(stats)) continue;
        const uint16_t id = MEM_HU(0, sheet);
        if ((id >> 8) != 2) continue;  // an entity (DB_ENTITY), or GetIDIndex stops the game
        const uint32_t idx = call_game(rdram, ctx, GetIDIndex, id, 0, 0) & 0xFF;
        if (idx >= MEM_BU(0, edb)) continue;
        const gpr ent = (gpr)(int32_t)(MEM_W(0x10, edb) + 0x80 * (int32_t)idx);  // signed: a uint32 sum wouldn't sign-extend
        for (int st : { 0, 1, 2, 4 }) {  // INT, WIL, DEX, STR: the 5-bit ones (EntityRAM stats at +0x39, StatEnum order)
            const int start = MEM_BU(0x39 + st, ent), base = MEM_BU(st, stats);
            if (start < 32 || base >= 32) continue;  // only a value the save's 5 bits couldn't hold was cut
            MEM_B(st, stats) = (int8_t)(base + 32);
            MEM_B(14 + st, stats) = (int8_t)(MEM_BU(14 + st, stats) + 32);  // magicMod (a copy of Base when loaded)
            for (int arr : { 7, 21 }) {  // health, Modded: wrapped too when they were 32 or more
                const int v = MEM_BU(arr + st, stats);
                if (std::abs(v + 32 - (base + 32)) < std::abs(v - (base + 32))) MEM_B(arr + st, stats) = (int8_t)(v + 32);
            }
            static int told = 0;
            if (told++ < 8) {
                fprintf(stdout, "Stats: stat %d of party member %d was %d in the save (5 bits): %d again\n", st, i, base, base + 32);
                fflush(stdout);
            }
        }
    }
}

// The New Game panel (over the title screen): the three rules, left and right change the highlighted one, A begins (the
// game's own New Game, its name entry, with the choice kept for the game about to start), B goes back.
namespace {
    struct FairPanel {
        bool open = false, closing = false, begin = false;
        int fade = 0, pulse = 0, repeat = 0, row = 0;
        uint32_t held = 0xFFFFFFFF;
        uint32_t menu = 0, widget = 0;  // processIntroMenu's arguments, to call it once A is pressed
        bool passing = false;           // calling it ourselves: not ours to open
    } fp;
}

namespace {
    bool& fair_pick(int row) {
        return row < 3 ? fair_pending.on[row] : row == kStayWonRow ? fair_pending.stay_won
             : row == kChestsRow ? fair_pending.chests : row == kLootRow ? fair_pending.fixed_loot
             : row == kShopsRow ? fair_pending.shops : fair_pending.sparkle;
    }
}

bool fair_panel_open(uint8_t* rdram, recomp_context* ctx) {
    if (fp.passing) return false;
    fp = FairPanel{};
    fp.open = true;
    fp.menu = (uint32_t)ctx->r4;
    fp.widget = (uint32_t)ctx->r5;
    fair_pending = FairRules{};
    fair_pending.on[1] = fair_trade_offered();
    aidyn::input::set_capture(true);
    return true;
}

gpr fair_panel(uint8_t* rdram, recomp_context* ctx, gpr g) {
    if (!fp.open) return g;
    if (!heap_pointer(MEM_W(0, kTitleScreen))) {
        fp = FairPanel{};
        aidyn::input::set_capture(false);
        return g;
    }
    uint32_t b = 0;
    float sx = 0.0f, sy = 0.0f;
    aidyn::input::captured(&b, &sx, &sy);
    if (sy > 0.5f) b |= 0x0800;
    if (sy < -0.5f) b |= 0x0400;
    if (sx < -0.5f) b |= 0x0200;
    if (sx > 0.5f) b |= 0x0100;
    const uint32_t pressed = fp.held == 0xFFFFFFFF ? 0 : (b & ~fp.held);
    fp.held = (fp.held == 0xFFFFFFFF && (b & 0x8000)) ? 0xFFFFFFFF : b;
    const uint32_t dirs = b & 0x0F00;
    fp.repeat = dirs != 0 ? fp.repeat + 1 : 0;
    const uint32_t act = pressed | ((fp.repeat > 24 && fp.repeat % 6 == 0) ? dirs : 0);
    constexpr float kLeft = 50.0f, kRight = 270.0f, kTop = 58.0f, kStep = 11.0f;
    if (!fp.closing && fp.fade == 255) {
        static uint32_t seen = 0;
        const PointerPick p = pointer_pick(kTop - 2.0f, kStep, kFairRows, kLeft - 8.0f, kRight + 4.0f, seen);
        if (p.row >= 0 && p.row != fp.row) { fp.row = p.row; rc_sound(rdram, ctx, 0x73B, 30); }
        if (act & 0x0800) { fp.row = (fp.row + kFairRows - 1) % kFairRows; rc_sound(rdram, ctx, 0x73B, 30); }
        if (act & 0x0400) { fp.row = (fp.row + 1) % kFairRows; rc_sound(rdram, ctx, 0x73B, 30); }
        if (act & 0x0300) {
            if (!fair_offered(fp.row)) {
                rc_sound(rdram, ctx, 0x741, 60);
            } else {
                bool& v = fair_pick(fp.row);
                v = !v;
                rc_sound(rdram, ctx, 0x740, 60);
            }
        }
        if (pressed & 0x8000) { fp.begin = true; fp.closing = true; rc_sound(rdram, ctx, 0x740, 60); }
        else if (pressed & (0x4000 | 0x1000)) { fp.closing = true; rc_sound(rdram, ctx, 0x741, 60); }
    }
    fp.fade = std::clamp(fp.fade + (fp.closing ? -60 : 60), 0, 255);
    if (fp.closing && fp.fade == 0 && b == 0) {
        const bool begin = fp.begin;
        const uint32_t menu = fp.menu, widget = fp.widget;
        fp = FairPanel{};
        aidyn::input::set_capture(false);
        if (begin) {  // the game's own New Game now (its name entry), this choice the new playthrough's
            fair = fair_pending;
            fair.known = true;
            fair.loot_seed = new_loot_seed();  // this playthrough's own rolls (fixed loot)
            fixed_fight_forget();
            // developers: AIDYN_FAIR_TEST_LOOTED=key,key (hex, as save-rules.txt has them) starts with those emptied
            if (const char* t = std::getenv("AIDYN_FAIR_TEST_LOOTED")) {
                std::istringstream in(t);
                for (std::string k; std::getline(in, k, ',');) {
                    if (!k.empty()) fair.looted.insert((uint32_t)std::stoul(k, nullptr, 16));
                }
            }
            healed_since_rest.clear();
            fprintf(stdout, "Fair play: new game, rules %s\n", fair_bits(fair).c_str());
            fflush(stdout);
            fp.passing = true;
            call_game(rdram, ctx, processIntroMenu, menu, widget);
            fp.passing = false;
        }
        return g;
    }
    fp.pulse++;
    const int fade = fp.fade;
    const CtlHost h{ true, fade, fp.closing, fp.pulse, 0 };
    const float centre = 160.0f;
    // Eight rows: 12 units taller than the other title panels, the key line moved down with the bottom bar.
    g = title_panel(rdram, ctx, g, 40.0f, 20.0f, 280.0f, 206.0f, (uint32_t)fade);
    g = ctl_state(rdram, ctx, g);
    g = ctl_text(rdram, ctx, g, "Fair Play", centre, kPanelTitleY, 0.9f, 0xE8C060, fade, false, true);
    g = ctl_text(rdram, ctx, g, "Fixes for the original's loopholes, and a help, set for the whole game.", centre, 46.0f, 0.5f,
                 0xC8BFA8, fade, false, true);
    for (int i = 0; i < kFairRows; i++) {
        const float y = kTop + kStep * i;
        const uint32_t ink = i == fp.row ? ctl_highlight(h) : 0xF2E6C8;
        const bool on = fair_pick(i), offered = fair_offered(i);
        g = ctl_text(rdram, ctx, g, kFairNames[i], kLeft, y, 0.7f, offered ? ink : 0x8C8470, fade);
        g = ctl_text(rdram, ctx, g, !offered ? "Not here" : on ? "On" : "Off", kRight, y, 0.7f, on ? 0xE8C060 : 0x8C8470, fade, true);
    }
    const float dy = kTop + kStep * kFairRows + 3.0f;
    g = ctl_text(rdram, ctx, g, kFairWhy[fp.row][0], centre, dy, 0.55f, 0xF2E6C8, fade, false, true);
    g = ctl_text(rdram, ctx, g, kFairWhy[fp.row][1], centre, dy + 9.0f, 0.55f, 0xF2E6C8, fade, false, true);
    // The sparkle and better shops: on loses their achievement (the sparkle's stays on for good).
    const bool help = fp.row == kSparkleRow || fp.row == kShopsRow;
    const bool mod_shops = !fair_offered(fp.row) && aidyn::settings::game().rom_patch != aidyn::settings::RomPatch::ActionEdition;
    const std::string warn = !fair_offered(fp.row) ? std::string(mod_shops ? "This version keeps its own shops." : "Action Edition's shops are its own fix.")
                           : fp.row == kSparkleRow ? std::string("On (for good): the achievement ") + kFairAch[kSparkleRow] + " can't be earned."
                           : fp.row == kShopsRow ? std::string("On: the achievement ") + kFairAch[kShopsRow] + " can't be earned in this game."
                           : std::string("Off: the achievement ") + kFairAch[fp.row] + " can't be earned in this game.";
    g = ctl_text(rdram, ctx, g, warn, centre, dy + 21.0f, 0.5f, fair_pick(fp.row) != help ? 0x8C8470 : 0xE8A050, fade, false, true);
    const bool kb = aidyn::input::keyboard_last();
    const std::string a_key = kb ? keys_of(aidyn::controls::kA, false) : pad_name("A"), b_key = kb ? keys_of(aidyn::controls::kB, false) : pad_name("B");
    g = ctl_text(rdram, ctx, g, a_key + ": begin   left / right: change   " + b_key + ": back", centre, 179.0f, 0.55f, 0xC8BFA8,
                 fade, false, true);
    return g;
}

// The ReChronicled page's Fair play row (A): which rules this playthrough has.
void fair_show(uint8_t* rdram, recomp_context* ctx) {
    // Short: the notice is one line. The rules on, then the sparkle if it is.
    std::string t = "Fair play: none (an older game)";
    if (fair.known) {
        const char* names[7] = { "Healer", "Trade", "Alchemy", "Stay won", "Chests", "Loot", "Shops" };
        const bool on[7] = { fair.on[0], fair_on(1), fair.on[2], fair.stay_won, fair.chests, fixed_loot_on(), better_shops_on() };
        std::string list;
        for (int i = 0; i < 7; i++) {
            if (on[i]) list += std::string(list.empty() ? "" : ", ") + names[i];
        }
        t = "Fair play: " + (list.empty() ? std::string("none") : list);
    }
    if (fair.sparkle) t += " + sparkle";
    notice(t.c_str(), 6000);
    rc_sound(rdram, ctx, 0x740, 60);
}

// ---- Battle starts (#85) ----
// Where everyone stands when a fight begins. A fight is fought on one of 15 battlefield maps (MAPA_Battle; the 28
// battlefields get_battle_terrain picks from by terrain, two or one per terrain). Each map holds five layouts a side as
// reference points, "good0a" to "good4d" for the party and "bad0a" to "bad4d" for the enemies (slots a to d), and
// flee0 to flee7 near the edges. Combat_GetSpawnPoint (func_8005C294) looks up each fighter's point (get_refpoint_by_name,
// func_8005C210: layout, slot, side) at the layout 4 - EncounterDat.aniByte (+0x28, how the monsters saw the party
// come: standing 0, sneaking 1, walking 2, running 3), the same for both sides. When the monsters start it
// (collisionByte 2 at +0x26: a wanderer caught the party, a camp ambush) the sides swap, the party on "bad" and the
// enemies on "good", and Party::AmbushDamage's Ranger check sets the party's layout: 2 or 3 (no Ranger able to try,
// or a middling check) leave it, a failed check (0) puts it at 4 (3 when running), a check of 1 one higher (not when
// standing) and 4 or more one lower (not when running). Layout 0 is the reinforcements' (UpdateEnemyParty, through the same call; when a point is
// taken FUN_8006674c tries "bad" layouts 0 to 4). Walking into a group leaves aniByte 0 and the wanderers mostly catch
// a running party, so nearly every fight began at layout 4 or, ambushed, layout 1: the same two line-ups on each
// battlefield (#85). The same call rolls each fighter's facing, a compass point (CombatEntity::SetCardinalFacing: 2
// along +x, each step 45 degrees round toward +z): 1 to 3 for the party; 5 to 7 for the enemies, or 1 to 3 when the
// party came on them from behind (collisionByte 1) or was ambushed; who faces whose back decides the first turn's rear
// attacks (CombatEntity::m8006a830).
// With game.varied_battle_starts (on by default; the ReChronicled page's Varied battle starts) each fight picks its
// line-up from more of what its map holds: the party on either side's points (the enemies on the other's) and layouts
// 1 to 4 for each side apart. Only line-ups as fair as the game's own are picked from: the two sides' middles as far
// apart as in one of the map's four matched layouts (good n against bad n, n 1 to 4), no fighter nearer one on the
// other side than the matched layouts ever put them (and never under 3 cells), and the line between the sides within
// 60 degrees of the game's own for this fight (turned round when the sides swap); the game's own line-up is always
// among them. Everyone at the start then faces round by the eighths of a turn nearest to how far the line between the
// sides turned (four when the sides swap), so each faces the other side as the game had them face it, within 22.5
// degrees, and whoever was caught still starts with their back turned. Every point is one the map's makers placed
// (clear of walls, inside the field), so nobody starts in a wall or on someone; layout 0 is left to the reinforcements
// (on some maps it rings the field). The sides swap only on a map with all five layouts of both sides (the
// reinforcements then look theirs up on "good", and a missing point stops the game: FindReferncePointName is called
// with cantFail). In an ambush the party keeps the layout its Ranger check gave; only the sides and the enemies'
// layout vary. Walking into a group, a fight now starts from one of 8 to 32 line-ups (by map), an ambush from one of 2 to 8 (one a Ranger check moved the
// party in from fewer, at times only the game's own; counted from the ROM's 15 maps; the original: one each). Layout
// 4, the walking-in one, is the closest of the four on 11 of the 15 maps, so there the enemies mostly start further
// off than they did (on E01, C11, G11 and M11 mostly nearer).
// Fights kept as the game lays them out: one a conversation's Battle command set up with no group on the map after it
// (fight_scripted: a group the party talks to first goes through battle_setup_func, and varies), one with a boss among
// the enemies (EntInd_Kitarak to EntInd_Assim: look_for_boss_shadow's list with the Shadow and the lizard man boss
// between; and Lugash; not the Minotaur Lord and the two Chaos officers just before Kitarak), and the three
// EncounterIDs encounter_id_check treats apart (978, the goblin ambush at the start; 0x1482; 0xEA5).
// The pick is drawn from our own generator, so the game's random numbers run as they did: each line-up gets a rank
// from it and the fair one ranked first is picked. With Fair play's Fixed loot a fixed fight's ranks come from its
// place (as its foes do) and how the party came on it (aniByte, collisionByte), not from the Ranger check (rolled from
// the game's live numbers after the fixed roll ends), so reloading and coming on it the same way gives the same
// line-up; in an ambush a different Ranger result moves the party as in the original and can rule the first-ranked
// one out. Camp ambushes and playthroughs without the rule draw afresh. aidyn.us.toml hooks Combat_InitEncounter's
// entry (forget the last pick), Combat_GetSpawnPoint just before its lookup (0x8005C3B4: a0 the layout, a2 the side, 1
// "good"; s1 gCombatP, s2 set for the party, s3 for a reinforcement, s5 the facing; the pick is made at the fight's
// first call, a party member's), get_refpoint_by_name's entry (the other side's points when the sides are swapped,
// FUN_8006674c's too) and encounterDat_func's entry (fight_scripted). AIDYN_BATTLE_START_LOG=1 prints each fight's pick.
namespace {
    constexpr gpr kBorg9Dat = (gpr)(int32_t)0x800D8288;  // gGlobals.gameVars.borg9DatPointer: the map (in a fight, the battlefield)

    struct StartPick {
        bool made = false;    // this fight's pick is made (or the game's own kept)
        bool varied = false;  // the pick changes something
        bool flip = false;    // the sides swapped: the party on the other side's points
        int turn = 0;         // eighths of a turn everyone at the start faces round by (0 to 7, as the compass points)
        int party = 0, enemy = 0;  // the layouts (1 to 4)
    } start_pick;

    // Layout n's four points of one side ("good" or "bad", slots a to d) in the map, at their cells (x and z cut to whole
    // numbers, as Combat_GetSpawnPoint does). Borg9Data: voxel count u16 +0x28, voxels +0x44 (0x6C each: type u16
    // +0x16, 6 a reference point; its name +0x2C; its position x +0, z +8). The first of a name counts, as
    // FindReferncePointName takes it. False when the map lacks one.
    bool layout_points(uint8_t* rdram, gpr map, bool good, int n, float (&pts)[4][2]) {
        const gpr voxels = MEM_W(0x44, map);
        const int count = MEM_HU(0x28, map);
        if (!heap_pointer(voxels)) return false;
        const char* side = good ? "good" : "bad";
        const int len = (int)std::strlen(side);
        bool found[4] = {};
        for (int i = 0; i < count; i++) {
            const gpr v = voxels + 0x6C * i;
            if (MEM_HU(0x16, v) != 6) continue;
            char name[16] = {};
            for (int k = 0; k < 15 && (name[k] = (char)MEM_BU(0x2C + k, v)) != 0; k++) {}
            if ((int)std::strlen(name) != len + 2 || std::strncmp(name, side, len) != 0 || name[len] != '0' + n) continue;
            const int slot = name[len + 1] - 'a';
            if (slot < 0 || slot > 3 || found[slot]) continue;
            pts[slot][0] = std::trunc(read_f32(rdram, v));
            pts[slot][1] = std::trunc(read_f32(rdram, v + 8));
            found[slot] = true;
        }
        return found[0] && found[1] && found[2] && found[3];
    }

    // Two sides' layouts: how far apart their middles are, the nearest two fighters across and the line from a to b
    // (radians from +x toward +z, as the compass points turn).
    struct LineUp { float apart, gap, angle; };
    LineUp line_up(const float (&a)[4][2], const float (&b)[4][2]) {
        float ax = 0, az = 0, bx = 0, bz = 0, gap = 1e9f;
        for (int i = 0; i < 4; i++) {
            ax += a[i][0] / 4; az += a[i][1] / 4; bx += b[i][0] / 4; bz += b[i][1] / 4;
            for (int j = 0; j < 4; j++) gap = std::min(gap, std::hypot(a[i][0] - b[j][0], a[i][1] - b[j][1]));
        }
        return { std::hypot(bx - ax, bz - az), gap, std::atan2(bz - az, bx - ax) };
    }

    // A fight kept as the game lays it out (see above). enc: the EncounterDat (enemies u16 x12 +0, EncounterID +0x1A).
    bool start_designed(uint8_t* rdram, recomp_context* ctx, gpr enc) {
        if (fight_scripted) return true;
        const uint32_t id = MEM_HU(0x1A, enc);
        if (id == 978 || id == 0x1482 || id == 0xEA5) return true;
        for (int i = 0; i < 12; i++) {
            const uint16_t ent = MEM_HU(2 * i, enc);
            if (ent == 0 || (ent >> 8) != 2) continue;  // an entity (DB_ENTITY), or GetIDIndex stops the game
            const uint32_t idx = call_game(rdram, ctx, GetIDIndex, ent, 0, 0) & 0xFF;
            if ((idx >= 0xA8 && idx <= 0xB5) || idx == 0xBA) return true;  // EntInd_Kitarak to EntInd_Assim, EntInd_Lugash
        }
        return false;
    }

    // The fight's pick, at Combat_GetSpawnPoint's first call (a party member's: a0 the game's layout for the party, a2
    // its side).
    void start_pick_make(uint8_t* rdram, recomp_context* ctx) {
        start_pick.made = true;
        if (!aidyn::settings::game().varied_battle_starts || ctx->r18 == 0 || ctx->r19 != 0) return;
        const gpr enc = MEM_W(0x28, ctx->r17);  // gCombatP->encounter_dat
        const gpr map = MEM_W(0, kBorg9Dat);
        if (!heap_pointer(enc) || !heap_pointer(map) || start_designed(rdram, ctx, enc)) return;
        const int ani = MEM_BU(0x28, enc), coll = MEM_BU(0x26, enc);
        const int game_party = (int)(ctx->r4 & 0xFF), game_enemy = 4 - ani;
        const int party_side = ctx->r6 != 0 ? 1 : 0;  // 1 "good"
        if (game_party < 1 || game_party > 4 || game_enemy < 1 || game_enemy > 4) return;
        float pts[2][5][4][2] = {};
        bool have[2][5] = {};
        bool all = true;  // all five layouts of both sides: the sides may swap
        for (int s = 0; s < 2; s++) {
            for (int n = 0; n <= 4; n++) {
                have[s][n] = layout_points(rdram, map, s == 1, n, pts[s][n]);
                all = all && have[s][n];
            }
        }
        if (!have[party_side][game_party] || !have[1 - party_side][game_enemy]) return;
        // what the map's matched layouts allow: the sides' distance and the nearest two across
        float lo = 1e9f, hi = 0.0f, gap = 1e9f;
        for (int n = 1; n <= 4; n++) {
            if (!have[0][n] || !have[1][n]) continue;
            const LineUp m = line_up(pts[1][n], pts[0][n]);
            lo = std::min(lo, m.apart);
            hi = std::max(hi, m.apart);
            gap = std::min(gap, m.gap);
        }
        gap = std::max(gap, 3.0f);
        const float ref = line_up(pts[party_side][game_party], pts[1 - party_side][game_enemy]).angle;
        // Each line-up's rank. Fixed: from the fight's place and the party's approach. An ambush's ranks leave out the
        // party's layout (the Ranger check's, from the game's live numbers), so the order of the rest stays the same.
        const bool fixed = fixed_fight && fixed_loot_on();
        const uint64_t r = fixed ? mix64(fair.loot_seed ^ mix64(fixed_fight_place + 4)) ^ mix64((uint64_t)ani | (uint64_t)coll << 8)
                                 : new_loot_seed();
        auto rank = [&](bool flip, int p, int e) {
            return mix64(r ^ ((uint64_t)flip | (uint64_t)(coll == 2 ? 0 : p) << 1 | (uint64_t)e << 4));
        };
        struct Pick { bool flip; int party, enemy, turn; };
        Pick best = { false, game_party, game_enemy, 0 };  // the game's own, always fair
        uint64_t best_rank = rank(false, game_party, game_enemy);
        int fair_count = 1;
        for (int flip = 0; flip < 2; flip++) {
            if (flip && !all) continue;
            const int ps = flip ? 1 - party_side : party_side;
            for (int p = 1; p <= 4; p++) {
                if (coll == 2 && p != game_party) continue;  // ambushed: the Ranger check's layout
                for (int e = 1; e <= 4; e++) {
                    if (!flip && p == game_party && e == game_enemy) continue;
                    if (!have[ps][p] || !have[1 - ps][e]) continue;
                    const LineUp m = line_up(pts[ps][p], pts[1 - ps][e]);
                    const float turned = std::remainder(m.angle - ref, 2.0f * kPi);
                    const float off = std::fabs(std::remainder(turned - (flip ? kPi : 0.0f), 2.0f * kPi));
                    if (m.apart < lo || m.apart > hi || m.gap < gap || off > kPi / 3.0f) continue;
                    fair_count++;
                    const uint64_t k = rank(flip != 0, p, e);
                    if (k >= best_rank) continue;
                    best_rank = k;
                    best = { flip != 0, p, e, ((int)std::lround(turned / (kPi / 4.0f)) % 8 + 8) % 8 };
                }
            }
        }
        start_pick.flip = best.flip;
        start_pick.party = best.party;
        start_pick.enemy = best.enemy;
        start_pick.turn = best.turn;
        start_pick.varied = best.flip || best.party != game_party || best.enemy != game_enemy || best.turn != 0;
        static const bool log = std::getenv("AIDYN_BATTLE_START_LOG") != nullptr;
        if (log) {
            const char* side[2] = { "bad", "good" };
            const int ps = best.flip ? 1 - party_side : party_side;
            fprintf(stdout, "Battle starts: battlefield %u, aniByte %d, collisionByte %d%s: the game's party %s%d, enemies %s%d; "
                    "%d line-ups, picked party %s%d, enemies %s%d, facing turned %d/8\n", MEM_BU(0x27, enc), ani, coll,
                    fixed ? " (fixed)" : "", side[party_side], game_party, side[1 - party_side], game_enemy, fair_count,
                    side[ps], best.party, side[1 - ps], best.enemy, best.turn);
            fflush(stdout);
        }
    }
}

extern "C" void aidyn_battle_start_reset(void) { start_pick = StartPick{}; }

extern "C" void aidyn_scripted_fight(void) { fight_scripted = true; }

// Combat_GetSpawnPoint before its lookup: for a fighter of the fight's start the pick's layout and facing turned with
// the line between the sides; for a reinforcement (layout 0), the sides swapped, its facing turned round with its side.
extern "C" void aidyn_spawn_point(uint8_t* rdram, recomp_context* ctx) {
    if (!start_pick.made) start_pick_make(rdram, ctx);
    if (!start_pick.varied) return;
    if (ctx->r19 == 0) {
        ctx->r21 = (ctx->r21 + start_pick.turn) & 7;
        ctx->r4 = ctx->r18 != 0 ? start_pick.party : start_pick.enemy;
    } else if (start_pick.flip) {
        ctx->r21 = (ctx->r21 + 4) & 7;
    }
}

// get_refpoint_by_name's entry (a2 the side, 1 "good"): the other side's points when the sides are swapped.
extern "C" void aidyn_spawn_side(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    if (start_pick.varied && start_pick.flip) ctx->r6 = ctx->r6 != 0 ? 0 : 1;
}

// ---- Better shops ----
// Fair play's Better shops (the Original only, off by default; finishing with it off earns Old Stock): the game's 75 shops stock what
// Action Edition (MDoulos's mod) stocks them with, as he agreed (2026-10-29), credited. The original's shops are thin;
// Action Edition's are fuller and fit each trade. The game reads its shop table from the ROM into gShopDBP (0x800E2B20:
// ShopDB {total, pad, shop_ram* shops}; shop_ram 108 bytes: the shopkeeper, stock[23] as ItemIDs, multi[3][20] the three
// price bytes of the first 20) once, and every shop opened reads from there. Each frame: while the rule is in force the
// table holds Action Edition's records (src/game/action_shops.h, tools/data/action_shops.py: the same shops, shopkeepers
// and only items the original has), converted as ShopDB::Load converts the ROM's; otherwise the game's own, put back.
// A new table (the game making it again) starts as the game's own.
#include "action_shops.h"

namespace {
    constexpr gpr kShopDBPtr = (gpr)(int32_t)0x800E2B20;  // gShopDBP
    constexpr int kShopRam = 108;
    struct ShopsState {
        gpr shops = 0;
        bool applied = false;
        std::vector<uint8_t> original;  // the game's own table, while Action Edition's is in it
    } shops_state;

    void shops_write(uint8_t* rdram, gpr shop, const uint8_t* rec) {
        int pos = 2;  // after the shopkeeper (kept: the same in both)
        for (int k = 0; k < 23; k++) {
            MEM_H(2 + 2 * k, shop) = (int16_t)(rec[pos] | rec[pos + 1] << 8);
            pos += 2;
            if (k < 20) {
                for (int m = 0; m < 3; m++) MEM_B(48 + 20 * m + k, shop) = (int8_t)rec[pos++];
            }
        }
    }
}

void better_shops_tick(uint8_t* rdram) {
    const gpr db = MEM_W(0, kShopDBPtr);
    if (!heap_pointer(db)) {
        shops_state = {};
        return;
    }
    const gpr shops = MEM_W(4, db);
    if (!heap_pointer(shops) || MEM_BU(0, db) != aidyn::action_shops::kShops) return;
    if (shops != shops_state.shops) {
        shops_state = {};
        shops_state.shops = shops;
    }
    const bool want = better_shops_on();
    if (want == shops_state.applied) return;
    const int n = aidyn::action_shops::kShops;
    if (want) {
        for (int i = 0; i < n; i++) {  // the same shops in the same order: else leave the game's alone
            const uint8_t* rec = aidyn::action_shops::kRecords[i];
            if (MEM_HU(kShopRam * i, shops) != (uint16_t)(rec[0] | rec[1] << 8)) return;
        }
        shops_state.original.resize((size_t)n * kShopRam);
        for (int k = 0; k < n * kShopRam; k++) shops_state.original[k] = (uint8_t)MEM_B(k, shops);
        for (int i = 0; i < n; i++) shops_write(rdram, shops + kShopRam * i, aidyn::action_shops::kRecords[i]);
    } else if (shops_state.original.size() == (size_t)n * kShopRam) {
        for (int k = 0; k < n * kShopRam; k++) MEM_B(k, shops) = (int8_t)shops_state.original[k];
    }
    shops_state.applied = want;
    fprintf(stdout, "Better shops: %s\n", want ? "Action Edition's stock" : "the game's own");
    fflush(stdout);
}

// ---- Keys on the prompts (#44) ----
// The controls card shows the keys and mouse buttons bound to each of its lines, in gold after the line, while the
// keyboard or the mouse is what was used last (aidyn::input::keyboard_last: a pad player sees the card as before);
// the Help book's Keyboard and PC page says the current keys. Plain text for now; key pictures come with the art.
namespace {
    std::string keys_of(aidyn::controls::Action a, bool all = true) {
        std::string out;
        for (int sl = 0; sl < aidyn::controls::kSlots; sl++) {
            const aidyn::controls::Input in = aidyn::controls::binding(a, sl);
            if (in.empty()) continue;
            if (!out.empty()) out += all ? " or " : "";
            if (!all && !out.empty()) break;
            out += aidyn::controls::input_name(in);
            if (!all) break;
        }
        return out.empty() ? "no key" : out;
    }

    std::string move_keys() {
        using namespace aidyn::controls;
        std::string out;
        for (Action a : { kMoveUp, kMoveLeft, kMoveDown, kMoveRight }) {
            if (!out.empty()) out += " ";
            out += keys_of(a, false);
        }
        return out;
    }

    }

// Key caps in a keyboard twin's slots (make_branding.py: KEYS; the header's kKeyed says where they are): each button the
// picture stands for becomes the key (or the mouse button) bound to what that button does, as a cap with its name on it
// or a mouse picture with the button lit. Placeholder art: spitzdano will have better made.
namespace {
    struct SlotFace {
        std::string text;            // a cap's name
        const char* mouse = nullptr; // or a mouse picture
        std::string cap;             // Codex's finished cap for it (kc_<cap>), if there is one
    };

    // The finished cap (make_branding.py kc_<name>, the header's kKeyCaps) for a key, by its name
    // (aidyn::controls::input_name, SDL's scancode names), or "" for one the set hasn't.
    std::string cap_for(const std::string& n) {
        if (n.size() == 1 && std::isalnum((unsigned char)n[0])) return std::string(1, (char)std::toupper((unsigned char)n[0]));
        if (n.size() >= 2 && n.size() <= 3 && n[0] == 'F' && std::isdigit((unsigned char)n[1])) return n;  // F1..F12
        static const std::unordered_map<std::string, std::string> kNames = {
            { "Up", "Up" }, { "Down", "Down" }, { "Left", "Left" }, { "Right", "Right" },
            { "Esc", "Esc" }, { "Tab", "Tab" }, { "Left Alt", "Alt" }, { "Right Alt", "Alt" }, { "End", "End" },
            { "Left GUI", "Win" }, { "Right GUI", "Win" }, { "CapsLock", "Caps" }, { "Left Ctrl", "Ctrl" },
            { "Right Ctrl", "Ctrl" }, { "Home", "Home" }, { "Menu", "Menu" }, { "Application", "Menu" }, { "Pause", "Pause" },
            { "Left Shift", "Shift" }, { "Right Shift", "Shift" }, { "Enter", "Enter" }, { "Insert", "Insert" },
            { "PrintScreen", "PrtSc" }, { "ScrollLock", "ScrLk" }, { "Delete", "Delete" }, { "PageUp", "PageUp" },
            { "PageDown", "PageDown" }, { "Space", "Space" }, { "Backspace", "Backspace" },
            { "Minus", "minus" }, { "Equals", "equals" }, { "Left Bracket", "lbracket" }, { "Right Bracket", "rbracket" },
            { "Semicolon", "semicolon" }, { "Apostrophe", "apostrophe" }, { "Comma", "comma" }, { "Period", "period" },
            { "Slash", "slash" }, { "Backslash", "backslash" }, { "Grave", "grave" },
            { "Keypad +", "NumAdd" }, { "Keypad -", "NumSub" }, { "Keypad *", "NumMul" }, { "Keypad /", "NumDiv" },
            { "Keypad .", "NumDot" }, { "Keypad Enter", "NumEnter" }, { "Numlock", "NumLock" },
        };
        if (n.rfind("Keypad ", 0) == 0 && n.size() == 8 && std::isdigit((unsigned char)n[7])) return "Num" + n.substr(7);
        const auto it = kNames.find(n);
        return it == kNames.end() ? "" : it->second;
    }

    // A finished cap's painted width in texels (0: not in the set).
    int cap_painted(const std::string& cap) {
        if (cap.empty()) return 0;
        for (const auto& k : aidyn::branding::kKeyCaps) {
            if (cap == k.name) return k.painted;
        }
        return 0;
    }

    std::string cap_name(aidyn::controls::Input in) {
        static const struct { const char* from; const char* to; } kShort[] = {
            { "Enter", "Ent" }, { "Space", "Spc" }, { "Backspace", "Bksp" }, { "Left Shift", "Shft" }, { "Right Shift", "Shft" },
            { "Left Ctrl", "Ctrl" }, { "Right Ctrl", "Ctrl" }, { "Left Alt", "Alt" }, { "Right Alt", "Alt" },
            { "Left Bracket", "[" }, { "Right Bracket", "]" }, { "Semicolon", ";" }, { "Apostrophe", "'" },
            { "Keypad 0", "N0" }, { "Keypad 1", "N1" }, { "Keypad 2", "N2" }, { "Keypad 3", "N3" }, { "Keypad 4", "N4" },
            { "Keypad 5", "N5" }, { "Keypad 6", "N6" }, { "Keypad 7", "N7" }, { "Keypad 8", "N8" }, { "Keypad 9", "N9" },
        };
        const std::string n = aidyn::controls::input_name(in);
        for (const auto& k : kShort) {
            if (n == k.from) return k.to;
        }
        return n;
    }

    SlotFace face_of(aidyn::controls::Action a) {
        using namespace aidyn::controls;
        Input in = binding(a, 0);
        if (in.empty()) in = binding(a, 1);
        if (in.empty()) return { "-" };
        if (in.kind == kMouse) {
            static const char* kNames[] = { "", "key_mouse_left", "key_mouse_middle", "key_mouse_right", "key_mouse_back",
                                            "key_mouse_forward" };
            return { "", in.code >= 1 && in.code <= 5 ? kNames[in.code] : "key_mouse_move" };
        }
        if (in.kind == kWheel) return { "", in.code == 0 ? "key_mouse_wheelup" : "key_mouse_wheeldown" };
        return { cap_name(in), nullptr, cap_for(input_name(in)) };
    }

    // Several keys on one cap: their names, run together when each is one character ("WASD"), else spaced.
    std::string keys_text(std::initializer_list<aidyn::controls::Action> list) {
        std::vector<std::string> names;
        bool single = true;
        for (aidyn::controls::Action a : list) {
            names.push_back(face_of(a).text.empty() ? "-" : face_of(a).text);
            single = single && names.back().size() == 1;
        }
        std::string out;
        for (const std::string& n : names) out += (single || out.empty() ? "" : " ") + n;
        return out;
    }

    SlotFace slot_face(const std::string& button) {
        using namespace aidyn::controls;
        if (button == "A") return face_of(kA);
        if (button == "B") return face_of(kB);
        if (button == "CD") return face_of(kX);
        if (button == "CU") return face_of(kY);
        if (button == "CL") return face_of(kView);
        if (button == "CR") return face_of(kRT);
        if (button == "START") return face_of(kMenu);
        if (button == "Z") return face_of(kLT);
        if (button == "L") return face_of(kLB);
        if (button == "R") return face_of(kRB);
        if (button == "L3") return face_of(kFastForward);
        if (button == "R3") return face_of(kCamReset);
        if (button == "LS") {  // W A S D or the arrows: the finished combined caps
            SlotFace f{ keys_text({ kMoveUp, kMoveLeft, kMoveDown, kMoveRight }) };
            const std::string names = face_of(kMoveUp).cap + face_of(kMoveLeft).cap + face_of(kMoveDown).cap + face_of(kMoveRight).cap;
            if (names == "WASD") f.cap = "WASD";
            if (names == "UpLeftDownRight") f.cap = "Arrows";
            return f;
        }
        if (button == "RS") {
            if (mouse_look()) return { "", "key_mouse_move" };
            return { keys_text({ kCamUp, kCamLeft, kCamDown, kCamRight }) };
        }
        // The right stick left / right (the menu pages, a shop's Buy | Sell): two caps, one per camera key (draw_button_cap
        // splits RSH): "[" and "]" on one cap ran together as "[]", which read as a small I.
        if (button == "RSL") return face_of(kCamLeft);
        if (button == "RSR") return face_of(kCamRight);
        if (button == "DPAD") return { keys_text({ kMoveLeft, kMoveRight }) };  // (the game's own text's D-pad symbol: one cap)
        // The D-pad prompts' two caps, one per direction (draw_button_cap splits DPADLR / DPADUD): the move keys.
        if (button == "DPL") return face_of(kMoveLeft);
        if (button == "DPR") return face_of(kMoveRight);
        if (button == "DPU") return face_of(kMoveUp);
        if (button == "DPD") return face_of(kMoveDown);
        return { "?" };
    }
}

// ---- The buttons of a PlayStation or Nintendo 64 pad (#82) ----
// While such a pad is in use the prompts take the keyboard twins (title_image) and draw these pictures in each slot instead of key
// caps (make_branding.py: pp_<name> PlayStation, pn_<name> Nintendo 64, 12 x 12 texels from art/buttons/playstation and
// art/buttons/nintendo64), and the icons in the game's own text the same (glyph_as_key). A slot's button is named as the Xbox pad's
// button the port maps to the N64 button (A B CD=X CU=Y CL=View CR=RT START=Menu Z=LT L=LB R=RB, LS, RS, L3, R3).
namespace {
    // The pictures for a slot's button: 0 when there is none (a cap with a name, as keys have), else 1, or 2 side by side.
    int pad_icons(aidyn::input::IconStyle style, const std::string& button, const char** out) {
        using Icons = std::array<const char*, 2>;
        static const std::unordered_map<std::string, Icons> kPlayStation = {
            { "A", { "pp_Cross" } }, { "B", { "pp_Circle" } }, { "CD", { "pp_Square" } }, { "CU", { "pp_Triangle" } },
            { "CL", { "pp_Create" } }, { "CR", { "pp_R2" } }, { "START", { "pp_Options" } }, { "Z", { "pp_L2" } },
            { "L", { "pp_L1" } }, { "R", { "pp_R1" } }, { "L3", { "pp_L3" } }, { "R3", { "pp_R3" } },
            { "LS", { "pp_LS" } }, { "RS", { "pp_RS" } }, { "RSL", { "pp_RS" } }, { "RSR", { "pp_RS" } },
            { "DPAD", { "pp_DPad" } }, { "DPADLR", { "pp_DPad" } }, { "DPADUD", { "pp_DPad" } },
        };
        static const std::unordered_map<std::string, Icons> kNintendo64 = {
            { "A", { "pn_A" } }, { "B", { "pn_B" } }, { "CD", { "pn_CDown" } }, { "CU", { "pn_CUp" } },
            { "CL", { "pn_CLeft" } }, { "CR", { "pn_CRight" } }, { "START", { "pn_Start" } }, { "Z", { "pn_Z" } },
            { "L", { "pn_L" } }, { "R", { "pn_R" } }, { "LS", { "pn_Stick" } },
            { "L3", { "pn_Home" } }, { "R3", { "pn_Capture" } },  // (drawn after the rest: until then caps with their names)
            { "RS", { "pn_R", "pn_Stick" } },  // the camera: R held, and the stick
            { "RSL", { "pn_CLeft" } }, { "RSR", { "pn_CRight" } },  // the pages: C-left and C-right
            { "DPAD", { "pn_DPad" } }, { "DPADLR", { "pn_DPad" } }, { "DPADUD", { "pn_DPad" } },
        };
        const bool n64 = style == aidyn::input::IconStyle::Nintendo64;
        if (n64 && party_z_next && button == "CR") {
            out[0] = "pn_Z";
            return 1;
        }
        const auto& table = n64 ? kNintendo64 : kPlayStation;
        const auto it = table.find(button);
        if (it == table.end() || find_image(it->second[0]) < 0) return 0;  // (no picture: a cap with the name)
        out[0] = it->second[0];
        out[1] = it->second[1];
        return it->second[1] != nullptr ? 2 : 1;
    }
}

// What the plain-text hints call a button ("A: choose"): the Xbox name, or the pad in use's.
std::string pad_name(const char* xbox_name) {
    const std::string n = xbox_name;
    switch (aidyn::input::icon_style()) {
    case aidyn::input::IconStyle::PlayStation:
        for (const auto& m : { std::pair{ "A", "Cross" }, { "B", "Circle" }, { "X", "Square" }, { "Y", "Triangle" }, { "LB", "L1" }, { "RB", "R1" },
                               { "LT", "L2" }, { "RT", "R2" }, { "View", "Create" }, { "Menu", "Options" } }) if (n == m.first) return m.second;
        break;
    case aidyn::input::IconStyle::Nintendo64:
        for (const auto& m : { std::pair{ "X", "C-down" }, { "Y", "C-up" }, { "LB", "L" }, { "RB", "R" }, { "LT", "Z" }, { "RT", "C-right" },
                               { "View", "C-left" }, { "Menu", "Start" } }) if (n == m.first) return m.second;
        break;
    default:
        break;
    }
    return n;
}

// The ink width (texels) of a character's picture on a cap, a space's 0, -1 for one with no picture.
static float key_glyph_ink(unsigned char c) {
    for (const auto& k : aidyn::branding::kKeyGlyphs) {
        if (k.ch == c) return k.ink;
    }
    return c == ' ' ? 0.0f : -1.0f;
}

// A name's width on a cap, texels: its letters' ink with a gap between and spaces of 1.4.
static float key_text_width(const std::string& text) {
    constexpr float kGap = 0.5f, kSpace = 1.4f;
    float w = 0.0f;
    int shown = 0;
    for (unsigned char c : text) {
        const float ink = key_glyph_ink(c);
        if (ink < 0.0f) continue;
        w += (c == ' ' ? kSpace : ink) + (shown++ > 0 ? kGap : 0.0f);
    }
    return w;
}

// A cap (or a mouse picture) for `button` in a slot w x h texels at (x, y) on screen (pixels, like draw_rgba16's), a texel
// being sx x sy pixels; cover: no narrower than the round icon it must hide (a page's painted button).
gpr draw_button_cap(uint8_t* rdram, gpr g, const char* button, float x, float y, float sx, float sy, float w, float h, bool cover, bool text_state) {
    const aidyn::input::IconStyle style = aidyn::input::icon_style();
    const bool pad_style = style == aidyn::input::IconStyle::PlayStation || style == aidyn::input::IconStyle::Nintendo64;
    // The D-pad prompts have two caps, one for each direction, side by side (a tester couldn't read "Left Right" or "AD"
    // squeezed onto one): DPADLR for Switch and Lists, DPADUD for Scroll and Choose. A slot is 26 texels: a cap each and
    // a texel between them.
    if (!pad_style && (std::strcmp(button, "DPADLR") == 0 || std::strcmp(button, "DPADUD") == 0)) {
        const bool lr = button[4] == 'L';
        const float half = (w - 1.0f) / 2.0f;
        g = draw_button_cap(rdram, g, lr ? "DPL" : "DPU", x, y, sx, sy, half, h, cover, false);
        return draw_button_cap(rdram, g, lr ? "DPR" : "DPD", x + (half + 1.0f) * sx, y, sx, sy, half, h, cover, text_state);
    }
    // The right stick's prompt (RSH: the pause pages' arrow, a shop's Buy | Sell) is two caps too, in its 16 texels.
    if (std::strcmp(button, "RSH") == 0) {
        const float half = (w - 0.5f) / 2.0f;
        g = draw_button_cap(rdram, g, "RSL", x, y, sx, sy, half, h, cover, false);
        return draw_button_cap(rdram, g, "RSR", x + (half + 0.5f) * sx, y, sx, sy, half, h, cover, text_state);
    }
    recomp_context* ctx = frame_ctx;
    const gpr font = MEM_W(0, kFontPtr);
    if (ctx == nullptr || !heap_pointer(font)) return g;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    const uint8_t alpha = prompt_alpha_now;
    const float hu = h * sy / vs;  // a slot and the cap in it, in units of the 320x240 screen
    auto piece = [&](const char* piece_name, float ux, float uy, float uw, float uh) {
        const int i = find_image(piece_name);
        if (i < 0) return;
        const auto& img = aidyn::branding::kImages[i];
        g = draw_rgba16(rdram, g, (size_t)i, ux * hs, uy * vs, uw * hs / img.w, uh * vs / img.h);
    };
    const float slot_x = x / hs, slot_w = w * sx / hs, top = y / vs;
    if (pad_style) {  // the pad's own buttons, centred in the slot: one, or two side by side
        const char* names[2] = { nullptr, nullptr };
        const int n = pad_icons(style, button, names);
        if (n > 0) {
            const float side = std::min(hu * (cover ? 1.15f : 1.0f), slot_w / (float)n);
            // Centred, but the D-pad hints' wide slot (two caps for keys) has its one icon next to the word before it.
            const bool at_left = std::strcmp(button, "DPADLR") == 0 || std::strcmp(button, "DPADUD") == 0;
            const float x0 = slot_x + (at_left ? 0.0f : (slot_w - side * (float)n) / 2.0f), y0 = top + (hu - side) / 2.0f;
            // Each picture is drawn at whole pixels (RT64 snaps a rectangle's top and left edges to them, and a picture starting between
            // pixels lost its top row: the rim cut flat) and larger by its transparent texels at the right and bottom (kPadIconPad,
            // make_branding.py PAD_ICON_PAD: the renderer repeats a picture's last row and column over the unit it draws too many).
            for (int k = 0; k < n; k++) {
                const int i = find_image(names[k]);
                if (i < 0) continue;
                const auto& img = aidyn::branding::kImages[i];
                const float scale = (float)img.w / (float)(img.w - 2), draw = side * scale;
                g = draw_rgba16(rdram, g, (size_t)i, std::round((x0 + (float)k * side) * hs), std::round(y0 * vs), draw * hs / img.w, draw * vs / img.h);
            }
            if (text_state) {
                return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager), MEM_HU(kVres1, (gpr)gGfxManager));
            }
            return g;
        }
    }
    SlotFace face = slot_face(button);
    if (style == aidyn::input::IconStyle::Nintendo64) {  // Home and Capture: named caps (no pictures yet)
        if (std::strcmp(button, "L3") == 0) face = SlotFace{ "Home", nullptr, "Home" };
        if (std::strcmp(button, "R3") == 0) face = SlotFace{ "CAP" };
    }
    constexpr float kFaceCentre = 5.95f;  // texels from the cap's top (make_branding.py: KEY_FACE_CENTRE)
    constexpr float kPad = 2.0f;  // the cap pieces' and mice's transparent texels at the right (make_branding.py: KEY_PAD)
    if (face.mouse != nullptr) {
        piece(face.mouse, slot_x + (slot_w - hu) / 2.0f, top, hu * (12.0f + kPad) / 12.0f, hu);
        if (text_state) {
            return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager), MEM_HU(kVres1, (gpr)gGfxManager));
        }
        return g;
    }
    // Codex's finished cap, when the key has one: drawn whole, as tall as the slot and as wide as painted (shrunk as a
    // whole if the slot can't hold it), centred in the slot.
    // A cap that would have to shrink below 85% of its size (ENTER in the controls card's narrow slot) isn't used: the
    // short name ("Ent") is lettered on a full-height cap instead, so every cap in a column stays the same height.
    if (const int painted = cap_painted(face.cap); painted != 0 &&
        std::max(slot_w, hu * (cover ? 1.4f : 1.15f)) >= 0.85f * painted * (hu / 12.0f)) {
        const float u = hu / 12.0f, room = std::max(slot_w, hu * (cover ? 1.4f : 1.15f));
        const float k = std::min(1.0f, room / (painted * u));
        const float cw = painted * u * k, ch = hu * k;
        const std::string name = "kc_" + face.cap;
        const int i = find_image(name);
        if (i >= 0) {
            const auto& img = aidyn::branding::kImages[i];
            piece(name.c_str(), slot_x + (slot_w - cw) / 2.0f, top + (hu - ch) / 2.0f, img.w * u * k, ch);
        }
        if (text_state) {
            return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager), MEM_HU(kVres1, (gpr)gGfxManager));
        }
        return g;
    }
    // The letters are pictures (make_branding.py, key_g_<code>: 12 texels high like the cap, the capitals' height centred
    // on the cap's face, as wide as their ink), so they are placed exactly: no whole-unit rounding of the game's text.
    // A texel is hu / 12 units; the caps' ends take 4 of 12 texels each, so the name needs that much room at each side.
    const float u = hu / 12.0f, pad = hu * 0.55f, gap = 0.5f, space = 1.4f;  // gap and space in texels (key_text_width's)
    const float text_w = key_text_width(face.text);  // texels
    float k = 1.0f;  // a long name: smaller letters, to fit the slot
    if (text_w * u > slot_w - pad - 0.5f) {
        k = (slot_w - pad - 0.5f) / (text_w * u);
    }
    const float cap_w = std::clamp(text_w * u * k + pad, hu * (cover ? 1.4f : 0.9f), std::max(slot_w, hu * (cover ? 1.4f : 1.15f)));
    const float cap_x = slot_x + (slot_w - cap_w) / 2.0f;
    const float end = 4.0f * hu / 12.0f;  // the cap's ends are 4 of its 12 texels
    // Each piece is drawn wider by its pad (the texels past its picture are transparent), the middle stretched to fit.
    // They overlap by a unit where they meet: drawn edge to edge (or by half a unit), the filtering at the edges left a
    // thin dark line.
    constexpr float kOverlap = 1.0f;
    const float mid_w = std::max(0.0f, cap_w - 2.0f * end) + 2.0f * kOverlap;
    piece("key_cap_l", cap_x, top, end * (4.0f + kPad) / 4.0f, hu);
    piece("key_cap_m", cap_x + end - kOverlap, top, mid_w * (2.0f + kPad) / 2.0f, hu);
    piece("key_cap_r", cap_x + cap_w - end - kOverlap, top, end * (4.0f + kPad) / 4.0f, hu);
    float pen = cap_x + (cap_w - text_w * u * k) / 2.0f;
    const float letter_top = top + (kFaceCentre / 12.0f) * hu * (1.0f - k);  // the face's centre stays where it is
    for (unsigned char c : face.text) {
        const float ink = key_glyph_ink(c);
        if (ink < 0.0f) continue;
        if (c != ' ') {
            char name[16];
            std::snprintf(name, sizeof name, "key_g_%02x", c);
            const int i = find_image(name);
            if (i >= 0) {
                const auto& img = aidyn::branding::kImages[i];
                // its ink centred in its first img.w - kPad texels (the last kPad are transparent)
                piece(name, pen - (img.w - kPad - ink) / 2.0f * u * k, letter_top, img.w * u * k, hu * k);
            }
        }
        pen += ((c == ' ' ? space : ink) + gap) * u * k;
    }
    if (text_state) {  // inside the game's own text: its next letter wants the textured state again
        return (gpr)(int32_t)call_game(rdram, ctx, borg8DlistInit, (uint32_t)g, 6, MEM_HU(kHres1, (gpr)gGfxManager), MEM_HU(kVres1, (gpr)gGfxManager));
    }
    return g;
}

gpr draw_key_slots(uint8_t* rdram, gpr g, size_t index, float x, float y, float sx, float sy) {
    const char* name = aidyn::branding::kImages[index].name;
    const aidyn::branding::KeyedImage* keyed = nullptr;
    for (const auto& k : aidyn::branding::kKeyed) {
        if (std::strcmp(k.name, name) == 0) keyed = &k;
    }
    if (keyed == nullptr) return g;
    for (int n = 0; n < keyed->n; n++) {
        const auto& slot = keyed->slots[n];
        if (key_slot_only != nullptr && std::strcmp(slot.button, "RSH") == 0) {
            // The page arrow's end: its one key's half of the slot, the half next to the arrow (left end: the right half; right end:
            // the left half), a texel in so the cap doesn't touch the arrow's tip.
            const float half = ((float)slot.w - 0.5f) / 2.0f;
            const float at = std::strcmp(key_slot_only, "RSL") == 0 ? (float)slot.w - half - 0.2f : 1.0f;
            g = draw_button_cap(rdram, g, key_slot_only, x + (slot.x + at) * sx, y, sx, sy, half, (float)keyed->h, false);
            continue;
        }
        g = draw_button_cap(rdram, g, slot.button, x + slot.x * sx, y, sx, sy, (float)slot.w, (float)keyed->h, false);
    }
    return g;
}

// ---- Keys in the game's text ----
// The game's own text carries button symbols (\x7F..\x89: the font's cells 0x5C..0x66, redrawn as the Xbox icons by the
// pack): menu words, the Help book, messages. While the keyboard or mouse was used last each one is drawn as a key cap
// (or a mouse picture) instead: N64BorgImageDraw's entry sees the font's cell being drawn and draws the cap in its place,
// and the cells' widths in the font's tables (kerning) are set to the caps' so the text lays out around them.
namespace {
    constexpr int kGlyphFirst = 0x5C, kGlyphCount = 11;
    // The cells' buttons, in order: A B RT View Y X Menu D-pad LT LB RB.
    constexpr const char* kGlyphButtons[kGlyphCount] = { "A", "B", "CR", "CL", "CU", "CD", "START", "DPAD", "Z", "L", "R" };
    uint16_t glyph_original[3][kGlyphCount];
    bool glyph_saved[3] = { false, false, false };

    // Face f of the font (gGlobals.font) if it is the 36 x 414 sheet with the button cells.
    gpr glyph_face(uint8_t* rdram, gpr font, uint32_t f) {
        const gpr subs = MEM_W(0, font);
        if (!heap_pointer(subs) || f >= MEM_BU(9, font) || f >= 3) return 0;
        const gpr sub = subs + 0x18 * f, img = (gpr)(int32_t)MEM_W(4, sub);
        if (!heap_pointer(img) || MEM_HU(0x0A, img) != 36 || MEM_HU(0x0C, img) != 414) return 0;
        return sub;
    }

    // A cap's width at the font's own scale (the cells are 9 units tall): its name plus a little, 9 at least.
    int glyph_cap_width(uint8_t* rdram, recomp_context* ctx, gpr font, const char* button) {
        const SlotFace face = slot_face(button);
        if (face.mouse != nullptr) return 9;
        if (const int painted = cap_painted(face.cap)) return (int)std::ceil(painted * 9.0f / 12.0f);
        return std::max(9, (int)std::ceil(key_text_width(face.text) * 9.0f / 12.0f + 0.55f * 9.0f));
    }
}

// Each frame: the cells' widths for the device in use.
void update_glyph_widths(uint8_t* rdram, recomp_context* ctx) {
    title_versions_watchdog();
    const gpr font = MEM_W(0, kFontPtr);
    if (!heap_pointer(font)) return;
    const bool keys = aidyn::input::icon_style() == aidyn::input::IconStyle::Keys;  // (a pad's icons take the cells' own widths)
    for (uint32_t f = 0; f < 3; f++) {
        const gpr sub = glyph_face(rdram, font, f);
        if (sub == 0) continue;
        const gpr kern = (gpr)(int32_t)MEM_W(0x10, sub);
        if (!heap_pointer(kern)) continue;
        if (!glyph_saved[f]) {
            for (int k = 0; k < kGlyphCount; k++) glyph_original[f][k] = MEM_HU(2 * (kGlyphFirst + k), kern);
            glyph_saved[f] = true;
        }
        for (int k = 0; k < kGlyphCount; k++) {
            MEM_H(2 * (kGlyphFirst + k), kern) = (int16_t)(keys ? glyph_cap_width(rdram, ctx, font, kGlyphButtons[k]) : glyph_original[f][k]);
        }
    }
}

// N64BorgImageDraw's entry (a0 the display list, a1 the picture, a2 and a3 the position as floats, the stack the part of
// the picture, its scale at +0x20 and +0x24): a button cell of the font's sheet, while keys are shown, is drawn as a cap.
bool glyph_as_key(uint8_t* rdram, recomp_context* ctx) {
    if (aidyn::input::icon_style() == aidyn::input::IconStyle::Xbox) return false;
    const gpr font = MEM_W(0, (gpr)(int32_t)0x800D968C);
    if (font == 0 || (uint32_t)ctx->r5 == 0) return false;
    for (uint32_t f = 0; f < 3; f++) {
        const gpr sub = glyph_face(rdram, font, f);
        if (sub == 0 || (uint32_t)MEM_W(4, sub) != (uint32_t)ctx->r5) continue;
        const gpr sp = ctx->r29;
        const uint32_t cw = MEM_HU(8, sub), ch = MEM_HU(0xA, sub), rows = MEM_BU(0x14, sub);
        if (cw == 0 || ch == 0 || rows == 0) return false;
        const uint16_t xoff = MEM_HU(0x12, sp), yoff = MEM_HU(0x16, sp), right = MEM_HU(0x1A, sp), bottom = MEM_HU(0x1E, sp);
        // a whole cell (a clipped one is left to the font)
        if (xoff % cw != 0 || yoff % ch != 0 || right - xoff < (int)cw - 4 || bottom - yoff != (int)ch) return false;
        const int cell = (int)((xoff / cw) * rows + yoff / ch) - kGlyphFirst;
        if (cell < 0 || cell >= kGlyphCount) return false;
        const gpr kern = (gpr)(int32_t)MEM_W(0x10, sub);
        const float width = (float)MEM_HU(2 * (kGlyphFirst + cell), kern);
        uint32_t xb = (uint32_t)ctx->r6, yb = (uint32_t)ctx->r7, xsb = (uint32_t)MEM_W(0x20, sp), ysb = (uint32_t)MEM_W(0x24, sp);
        float x, y, xs, ys;
        std::memcpy(&x, &xb, 4);
        std::memcpy(&y, &yb, 4);
        std::memcpy(&xs, &xsb, 4);
        std::memcpy(&ys, &ysb, 4);
        const float hs = read_f32(rdram, (gpr)(int32_t)0x800E49A0), vs = read_f32(rdram, (gpr)(int32_t)0x800E49A4);
        gpr g = (gpr)(int32_t)ctx->r4;
        // The pack's picture is the same place: x, y in the game's units, the cell `width` and 9 units wide and tall, scaled.
        g = draw_button_cap(rdram, g, kGlyphButtons[cell], x * hs, y * vs, xs * hs, ys * vs, width, 9.0f, false, true);
        ctx->r2 = (int32_t)g;
        return true;
    }
    return false;
}

std::string help_keys_text() {
    using namespace aidyn::controls;
    auto k = [](Action a) { return keys_of(a, false); };
    // With the keyboard in use the buttons are named (the symbols would turn into the keys again): "Z and X are A and B".
    const bool kb = aidyn::input::keyboard_last();
    auto sym = [&](const char* code, const char* name) { return kb ? std::string(name) : std::string("\\x") + code; };
    std::string t = "On a keyboard, " + move_keys() + " move; " + k(kA) + " and " + k(kB) + " are " + sym("7F", "A") + " and " + sym("80", "B") + "; " +
                    k(kX) + " and " + k(kY) + " are " + sym("84", "X") + " and " + sym("83", "Y") + "; " + k(kView) + " and " + k(kRT) +
                    " are " + sym("82", "View") + " and " + sym("81", "RT") + "; " + k(kLT) + ", " + k(kLB) + " and " + k(kRB) + " are " +
                    sym("87", "LT") + ", LB and RB; " + k(kMenu) + " is " + sym("85", "Menu") + ". Press " + k(kFastForward) + " to turn fast-forward on or off.";
    if (mouse_look()) {
        t += " The mouse turns the camera; " + k(kCamReset) + " puts it behind the party.";
    }
    return t + " Controls, on the ReChronicled page or the title screen, changes them.";
}

// ---- Conversation hint ----
// A conversation says nothing about how to move it on. While one is up, the bottom right of its dark
// band shows "Continue [A]", or "Choose [A]" when it offers answers: the A button's picture, or a cap with the key bound
// to A while the keyboard or mouse was used last (the picture's keyboard twin). gGlobals.diaClass (0x800D964C) -> its menu (+4, substruct
// +0x40: DiaMenuSub, Background +0xC, the answers' scroll menu +0x28). AIDYN_DIALOGUE_LOG=1 prints what it finds.
//
// Start skips a conversation, as it skips the cinematics (src/main/input.cpp: A pressed for the player, line by line,
// until answers are offered or it ends): "Skip [Start]" beside Continue, "Stop [Start]" while it skips.
namespace {
    // The conversation's band (gGlobals.diaClass's menu's Background) and its answers, or no band. A conversation the
    // story starts is gameStateA 12; talking to someone in the field (a shopkeeper) stays 1: the game's own test for one
    // is the menu (DialougeClass::FreeWidgets clears it).
    struct Conversation { gpr bg = 0; int answers = 0; };
    Conversation conversation(uint8_t* rdram) {
        Conversation c;
        const uint32_t a = MEM_BU(0, kTrekState);
        if ((a != 12 && a != 1) || heap_pointer(MEM_W(0, kTitleScreen))) return c;
        const gpr dia = MEM_W(0, (gpr)(int32_t)0x800D964C);
        const gpr menu = heap_pointer(dia) ? MEM_W(4, dia) : 0;
        const gpr sub = heap_pointer(menu) ? MEM_W(0x40, menu) : 0;
        const gpr bg = heap_pointer(sub) ? MEM_W(0xC, sub) : 0;
        if (!heap_pointer(bg)) return c;
        const gpr scroll = MEM_W(0x28, sub);
        const gpr ssub = heap_pointer(scroll) ? MEM_W(0x40, scroll) : 0;
        c.bg = bg;
        c.answers = heap_pointer(ssub) ? MEM_HU(0x20, ssub) : 0;
        return c;
    }
}

// A shop or trainer opened from a conversation (gameStateA 7 or 5) is drawn over a picture of the screen taken as it
// opens (GetSnapshot_), with the conversation's band and its last line in it: they showed under the shop page's torn
// bottom edge. The conversation is gone by then, so its band's place is kept while it is up (draw_dialogue_hint, each
// frame); when the game turns to a shop or trainer within a few frames of one, draw_screenshot_background's end covers
// that place in black (the page's edges then show dark, as they do over the sky) until it leaves the shop.
namespace {
    struct BandSeen { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; uint32_t frame = 0; bool any = false; } band_seen;
    uint32_t band_frames = 0;  // draw_dialogue_hint's calls: one a frame
}

extern "C" void aidyn_snapshot_drawn(uint8_t* rdram, recomp_context* ctx) {
    static bool cover = false;
    static uint32_t was = 0;
    const uint32_t a = MEM_BU(0, kTrekState);
    const bool shop = a == 7 || a == 5;
    if (shop && was != a) cover = band_seen.any && band_frames - band_seen.frame < 20;
    was = a;
    if (!shop || !cover) return;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    gpr g = ctx->r2;
    g = rect_state(rdram, g);
    g = rect(rdram, g, std::max(0.0f, band_seen.x0 - 1.0f), std::max(0.0f, band_seen.y0 - 1.0f),
             std::min(320.0f, band_seen.x1 + 1.0f), std::min(240.0f, band_seen.y1 + 1.0f), 0x000000FFu, hs, vs);
    ctx->r2 = g;
}

// For the input (aidyn::input::set_dialogue): 0 no conversation, 1 a line, 2 answers offered.
int conversation_state(uint8_t* rdram) {
    const Conversation c = conversation(rdram);
    return c.bg == 0 ? 0 : c.answers > 0 ? 2 : 1;
}

gpr draw_dialogue_hint(uint8_t* rdram, recomp_context* ctx, gpr g) {
    static bool was_skipping = false;
    const bool skipping = aidyn::input::dialogue_skipping();
    if (skipping && !was_skipping) notice("Skipping the conversation: Start stops", 2500);
    was_skipping = skipping;
    const Conversation c = conversation(rdram);
    band_frames++;
    if (c.bg != 0) {  // its place, for a shop opened from it (aidyn_snapshot_drawn)
        const float bx0 = (int16_t)MEM_HU(kWidgetPosX, c.bg), by0 = (int16_t)MEM_HU(kWidgetPosX + 2, c.bg);
        band_seen = { bx0, by0, bx0 + MEM_HU(0x74, c.bg), by0 + MEM_HU(0x72, c.bg), band_frames, true };
    }
    if (c.bg == 0 || book_frames > 0 || aidyn::input::start_held() || !aidyn::settings::graphics().button_prompts) {
        return g;
    }
    const gpr bg = c.bg;
    const uint32_t alpha = MEM_BU(0x5B, bg);
    const float x0 = (int16_t)MEM_HU(kWidgetPosX, bg), y0 = (int16_t)MEM_HU(kWidgetPosX + 2, bg);
    const float x1 = x0 + MEM_HU(0x74, bg), y1 = y0 + MEM_HU(0x72, bg);
    const int answers = c.answers;
    static const bool log = std::getenv("AIDYN_DIALOGUE_LOG") != nullptr;
    if (log) {
        static int frames = 0;
        if (++frames % 30 == 0) {
            fprintf(stdout, "Dialogue: band %.0f,%.0f to %.0f,%.0f alpha %u, %d answers\n", x0, y0, x1, y1, alpha, answers);
            fflush(stdout);
        }
    }
    if (alpha < 128) return g;
    // the keyboard twins while keys are shown
    const int image = branding_index(skipping ? "dlg_stop" : answers > 0 ? "dlg_choose" : "dlg_continue");
    const int skip = skipping || answers > 0 ? -1 : branding_index("dlg_skip");
    if (image < 0) return g;
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    const float w = ink_width(image) * kPromptScale;
    copy_branding(rdram);
    g = hud_begin(rdram, g, false);
    GfxCommand a[2];
    gEXSetRectAlign(&a[0], G_EX_ORIGIN_CENTER, G_EX_ORIGIN_CENTER, -160 * 4, 0, -160 * 4, 0);  // the 4:3 picture's own units
    g = put_cmds(rdram, g, a, 2);
    g = prompt_state(rdram, g, (uint8_t)alpha);
    g = draw_prompt(rdram, g, image, (x1 - 8.0f - w) * hs, (y1 - 13.0f) * vs, hs, vs);
    if (skip >= 0) {
        g = draw_prompt(rdram, g, skip, (x1 - 8.0f - w - 10.0f - ink_width(skip) * kPromptScale) * hs, (y1 - 13.0f) * vs, hs, vs);
    }
    return hud_end(rdram, g);
}

// ---- Report a problem ----
// The ReChronicled page's last row (spitzdano, 2026-10-21, for playtesting): a problem report (src/main/report.cpp: the logs,
// settings and saves in one .zip in reports/) with the screen as the pause menu opened (its picture, full resolution:
// save_pictures.cpp) and, paused from walking about (not a fight: the game's own Save isn't offered there), a save of
// this moment made as Save Game makes one.
bool aidyn_save_picture_jpeg(uint8_t* rdram, std::vector<uint8_t>& jpeg);  // src/game/save_pictures.cpp

void report_problem(uint8_t* rdram, recomp_context* ctx) {
    std::vector<std::pair<std::string, std::vector<uint8_t>>> extra;
    std::vector<uint8_t> jpeg;
    if (aidyn_save_picture_jpeg(rdram, jpeg)) {
        extra.emplace_back("screen.jpg", std::move(jpeg));
    }
    if (MEM_BU(0, kTrekState) != 3 && heap_pointer(MEM_W(0, kPlayer))) {  // 3: a fight's pause
        aidyn_save_pictures_off_pak(true);
        with_crc_table(rdram, ctx, [&] { return call_game(rdram, ctx, func_8001A08C, (uint32_t)kSaveBuffer); });
        aidyn_save_pictures_off_pak(false);
        std::vector<uint8_t> save(kSaveSize);
        for (uint32_t i = 0; i < kSaveSize; i++) {
            save[i] = MEM_BU(i, kSaveBuffer);
        }
        extra.emplace_back("saves/this-moment.sav", std::move(save));
    }
    const std::filesystem::path made = aidyn::report::make("Report a problem (the pause menu)", extra);
    notice(made.empty() ? "Could not write the report" : "Report saved in the reports folder");
    rc_sound(rdram, ctx, made.empty() ? 0x741 : 0x740, 60);
}

// AIDYN_JOURNAL_DUMP=<file>: each journal entry as Journal::Load decrypts it (a1: the text, its flag first), appended
// once each, to name the achievements by the game's own words (#42; developer only).
extern "C" void aidyn_journal_dump(uint8_t* rdram, recomp_context* ctx) {
    static const char* path = std::getenv("AIDYN_JOURNAL_DUMP");
    static std::set<std::string> seen;
    if (path == nullptr || !heap_pointer(ctx->r5 & ~(gpr)3)) return;
    std::string text;
    for (int i = 0; i < 0x2000; i++) {
        const char c = (char)MEM_B(i, ctx->r5);
        if (c == 0) break;
        text += c;
    }
    if (!seen.insert(text).second) return;
    std::ofstream(path, std::ios::app) << text << "\n";
}

// ---- Bestiary ----
// The map page's third choice, beside Camp and Journal (spitzdano, 2026-11-05; issue #79): a page of the creatures the party has met,
// in Alaron's field notes. A creature is entered the first time it stands in one of the party's fights (a person too, a boss too); the
// count of those fought, and what Sense Aura told of them, decide how much the page says (below). The record goes with each save the
// port writes (save-bestiary.txt beside the saves, by the save's hash, as the Fair play records do).
//   Always        the name, its family, Alaron's note, how many have been fought
//   3 fights, or Sense Aura at level 3+     level and hit points (the game's Sense Aura: 3+ hit points, 5+ level)
//   6 fights, or Sense Aura at level 7+     resistances, and the weapons it fights with
//   10 fights, or Sense Aura at level 9+    the six attributes
//   A boss (one fought only once: the story's) shows everything after the first fight.
// What it shows is read from the game's own creature table (EntityRAM, 0x80 each: name +2, Category +0x17, Level +0x1C, weapon skills
// +0x2E, stats +0x39, resist elements +0x63, resist multipliers (floats) +0x68), so nothing here is copied from the game.
#include "bestiary_text.h"
namespace {
    struct BestiaryEntry {
        int fights = 0;            // creatures of this name fought (each one in each fight)
        int meetings = 0;          // fights it was in (once each, however many of them): the drawing's stages follow this
        int aura = 0;              // the highest Sense Aura level cast on one
        int hp = 0;                // the most hit points one had
        std::set<uint16_t> ids;    // the table entries fought (a Goblin is six of them, level 1 to 6)
    };
    std::map<std::string, BestiaryEntry> bestiary_book;          // by the name the game gives it
    std::map<uint64_t, std::string> bestiary_records;            // a save's hash -> its record
    bool bestiary_records_loaded = false;
    bool bestiary_loaded_at_title = false;  // a save was loaded while the title screen was still up (Continue): its book is kept

    struct BestiaryUi {
        bool sel = false;          // the map page's cursor is on Bestiary
        bool open = false;
        bool closing = false;      // closed: the game gets its input back once every button is up
        int cursor = 0, top = 0;
        uint32_t held = 0xFFFFFFFF;
        int repeat = 0, unseen = 0;
        gpr journal_label = 0;
        uint32_t seen_moves = 0, seen_clicks = 0;
        int closing_frames = 0;
    } bst;

    std::filesystem::path bestiary_path() { return save_dir / "save-bestiary.txt"; }

    std::string bestiary_serialize() {
        std::string out;
        for (const auto& [name, e] : bestiary_book) {
            std::string n = name;
            std::replace(n.begin(), n.end(), ' ', '_');
            out += (out.empty() ? "" : ";") + n + "|" + std::to_string(e.fights) + "|" + std::to_string(e.aura) + "|" + std::to_string(e.hp) + "|";
            std::string ids;
            for (uint16_t id : e.ids) ids += (ids.empty() ? "" : ",") + std::to_string(id);
            out += (ids.empty() ? "-" : ids) + "|" + std::to_string(e.meetings);
        }
        return out.empty() ? "-" : out;
    }

    std::string bestiary_canonical(const std::string& name);  // (below)
    void bestiary_parse(const std::string& s) {
        bestiary_book.clear();
        if (s == "-") return;
        std::istringstream all(s);
        for (std::string item; std::getline(all, item, ';');) {
            std::istringstream f(item);
            std::string name, fights, aura, hp, ids, meetings;
            if (!std::getline(f, name, '|') || !std::getline(f, fights, '|') || !std::getline(f, aura, '|') || !std::getline(f, hp, '|') || !std::getline(f, ids, '|')) continue;
            std::getline(f, meetings);  // (a record from before the drawings has none)
            std::replace(name.begin(), name.end(), '_', ' ');
            BestiaryEntry e;
            e.fights = std::atoi(fights.c_str());
            e.aura = std::atoi(aura.c_str());
            e.hp = std::atoi(hp.c_str());
            e.meetings = meetings.empty() ? std::min(e.fights, 1) : std::atoi(meetings.c_str());
            if (ids != "-") {
                std::istringstream idl(ids);
                for (std::string id; std::getline(idl, id, ',');) e.ids.insert((uint16_t)std::atoi(id.c_str()));
            }
            name = bestiary_canonical(name);
            const auto same = bestiary_book.find(name);
            if (same != bestiary_book.end()) {  // (a book kept before the spellings were one: the two are added)
                same->second.fights += e.fights;
                same->second.meetings += e.meetings;
                same->second.aura = std::max(same->second.aura, e.aura);
                same->second.hp = std::max(same->second.hp, e.hp);
                same->second.ids.insert(e.ids.begin(), e.ids.end());
            } else {
                bestiary_book[name] = e;
            }
        }
    }

    void bestiary_load_records() {
        if (bestiary_records_loaded || save_dir.empty()) return;
        bestiary_records_loaded = true;
        read_records(bestiary_path(), [](std::istringstream& words) {  // (a damaged line passed over: read_records, #86)
            std::string hex, rec;
            uint64_t h = 0;
            if (!(words >> hex >> rec) || !parse_hex(hex, h)) return false;
            bestiary_records[h] = rec;  // later lines win
            return true;
        });
    }

    // The table entry of an entity ID, or 0.
    gpr bestiary_entity(uint8_t* rdram, recomp_context* ctx, uint16_t id) {
        const gpr edb = MEM_W(0, (gpr)(int32_t)0x800E2830);
        if (!heap_pointer(edb) || !heap_pointer(MEM_W(0x10, edb)) || (id >> 8) != 2) return 0;
        const uint32_t idx = call_game(rdram, ctx, GetIDIndex, id, 0, 0) & 0xFF;
        if (idx >= MEM_BU(0, edb)) return 0;
        return (gpr)(int32_t)(MEM_W(0x10, edb) + 0x80 * (int32_t)idx);
    }

    // The same creature spelled another way in another version of the game (the Aidyn Patch corrects "Sorceror", "Pochanargat" and "Firelord"; Aidyn
    // Plus writes "Lizard Man Sergeant"): one entry in the book, under the name its notes and drawing are filed by.
    std::string bestiary_canonical(const std::string& name) {
        static const std::map<std::string, std::string> kSame = { { "Chaos Sorcerer", "Chaos Sorceror" }, { "Pochangarat", "Pochanargat" },
                                                                  { "Fire Lord", "Firelord" }, { "Lizard Man Sergeant", "Lizard Man Sgt" } };
        const auto it = kSame.find(name);
        return it == kSame.end() ? name : it->second;
    }

    std::string bestiary_sheet_name(uint8_t* rdram, gpr sheet) {
        const gpr name = heap_pointer(sheet) ? MEM_W(4, sheet) : 0;
        if (!heap_pointer(name & ~(gpr)3)) return "";
        std::string s;
        for (int k = 0; k < 40; k++) {
            const char c = (char)MEM_B(k, name);
            if (c == 0) break;
            s += c;
        }
        return bestiary_canonical(s);
    }

    // The fight has begun: everyone on the other side is entered (or counted once more). False until there is one.
    bool bestiary_record_fight(uint8_t* rdram, recomp_context* ctx) {
        const gpr combat = MEM_W(0, kCombatP);
        if (!heap_pointer(combat)) return false;
        const int ents = std::min<int>(MEM_BU(kEntCount, combat), kMaxEnts), party = MEM_BU(kPartyCount, combat);
        if (ents <= party) return false;
        std::set<std::string> in_this_fight;
        for (int i = party; i < ents; i++) {
            const gpr ent = MEM_W(kCombatEnts + 4 * i, combat);
            const gpr sheet = heap_pointer(ent) ? MEM_W(kCharSheet, ent) : 0;
            const std::string name = bestiary_sheet_name(rdram, sheet);
            if (name.empty()) continue;
            BestiaryEntry& e = bestiary_book[name];
            e.fights++;
            if (in_this_fight.insert(name).second) e.meetings++;
            static const bool log = std::getenv("AIDYN_BESTIARY_LOG") != nullptr;
            if (log) { fprintf(stdout, "Bestiary: %s fought %d (id %04x)\n", name.c_str(), e.fights, (unsigned)MEM_HU(0, sheet)); fflush(stdout); }
            e.ids.insert(MEM_HU(0, sheet));
            e.hp = std::max<int>(e.hp, (int)(call_game(rdram, ctx, Entity__getHPMax, (uint32_t)sheet) & 0xFF));
        }
        return true;
    }

    const aidyn::bestiary_text::Entry* bestiary_text_for(const std::string& game) {
        static std::map<std::string, const aidyn::bestiary_text::Entry*> index = [] {
            std::map<std::string, const aidyn::bestiary_text::Entry*> m;
            for (const auto& e : aidyn::bestiary_text::kEntries) m[e.game] = &e;
            return m;
        }();
        const auto it = index.find(game);
        return it == index.end() ? nullptr : it->second;
    }

    // How much of an entry the page may say: 0 the note only, 1 + level and hit points, 2 + resistances and attacks, 3 + attributes.
    int bestiary_tier(const BestiaryEntry& e, bool boss) {
        if (boss && e.meetings >= 1) return 3;
        int t = 0;
        if (e.meetings >= 3 || e.aura > 2) t = 1;  // fights it was in, not creatures: a fight with five goblins is one
        if (e.meetings >= 6 || e.aura > 6) t = 2;
        if (e.meetings >= 10 || e.aura > 8) t = 3;
        return t;
    }

    struct BestiaryRow {
        std::string name;                       // the game's
        const aidyn::bestiary_text::Entry* text;
        const BestiaryEntry* e;
        bool boss;
    };

    std::vector<BestiaryRow> bestiary_rows(uint8_t* rdram, recomp_context* ctx) {
        std::vector<BestiaryRow> rows;
        for (const auto& [name, e] : bestiary_book) {
            const auto* text = bestiary_text_for(name);
            bool boss = text != nullptr && text->boss;
            if (text == nullptr && !e.ids.empty()) {  // a named person the notes don't cover: met once, as a rule
                const gpr ent = bestiary_entity(rdram, ctx, *e.ids.begin());
                boss = ent != 0 && MEM_BU(0x17, ent) == 2;
            }
            rows.push_back({ name, text, &e, boss });
        }
        std::sort(rows.begin(), rows.end(), [](const BestiaryRow& a, const BestiaryRow& b) {
            return std::string(a.text ? a.text->shown : a.name.c_str()) < std::string(b.text ? b.text->shown : b.name.c_str());
        });
        return rows;
    }

    // What one is made of, from its highest-level table entry fought.
    struct BestiaryFacts {
        bool ok = false;
        int level_lo = 0, level_hi = 0, stats[6] = {};
        std::vector<std::string> attacks;
        std::vector<std::pair<std::string, std::string>> resists;  // (what it is: Resists, Weak to, Immune to; the element and by how much)
    };
    BestiaryFacts bestiary_facts(uint8_t* rdram, recomp_context* ctx, const BestiaryEntry& e) {
        static const char* const kElements[] = { "", "Earth", "Solar", "Physical", "Necromancy", "Fire", "Lunar", "Naming", "Water", "Magic", "Air", "Star", "Elemental", "Chaos", "Cutting", "Smashing", "Holy" };
        static const char* const kAttacks[] = { "Bite", "Breath", "Claw", "Hafted", "Missile", "Pole", "Spit", "Sting", "Sword", "Thrown", "Tusk" };
        BestiaryFacts f;
        gpr best = 0;
        int best_level = -1;
        f.level_lo = 1000;
        for (uint16_t id : e.ids) {
            const gpr ent = bestiary_entity(rdram, ctx, id);
            if (ent == 0) continue;
            const int level = MEM_BU(0x1C, ent);
            f.level_lo = std::min(f.level_lo, level);
            f.level_hi = std::max(f.level_hi, level);
            if (level > best_level) { best_level = level; best = ent; }
        }
        if (best == 0) return f;
        f.ok = true;
        for (int i = 0; i < 6; i++) f.stats[i] = MEM_BU(0x39 + i, best);
        for (int i = 0; i < 11; i++) {
            const int skill = MEM_BU(0x2E + i, best);
            if (skill != 0 && skill != 255) f.attacks.push_back(kAttacks[i]);
        }
        for (int i = 0; i < 2; i++) {
            const int element = MEM_BU(0x63 + i, best);
            if (element == 0 || element >= (int)std::size(kElements)) continue;
            const float multiplier = read_f32(rdram, best + 0x68 + 4 * i);
            const int percent = (int)std::lround(multiplier * 100.0f);
            // (the game's own Sense Aura says "Resistant" for anything under double damage: a number of 150 is a weakness)
            f.resists.push_back({ percent <= 0 ? "Immune to" : percent < 100 ? "Resists" : "Weak to",
                                  std::string(kElements[element]) + (percent > 0 ? " (takes " + std::to_string(percent) + "%)" : "") });
        }
        return f;
    }

    // The drawings' low-resolution tiles (tools/branding/bestiary_art.py), read from bestiary.bin in the "rechronicled" texture pack the first time
    // a page wants one (the sharp ones are the pack's pictures, found by the hash of these): 'BSD1', the count, per tile a 48 byte name, w, h and an
    // offset into the pixels that follow, all big-endian.
    struct BestiaryTile { uint32_t w = 0, h = 0, offset = 0; };
    std::map<std::string, BestiaryTile> bestiary_tiles;
    std::vector<uint8_t> bestiary_pixels;
    bool bestiary_tiles_loaded = false;

    void bestiary_tiles_load() {
        if (bestiary_tiles_loaded) return;
        bestiary_tiles_loaded = true;
        std::vector<uint8_t> file;
        if (!aidyn::packs::read("rechronicled", "bestiary.bin", file) || file.size() < 8 || std::memcmp(file.data(), "BSD1", 4) != 0) {
            fprintf(stderr, "Bestiary: no drawings in the texture packs (bestiary.bin)\n");
            return;
        }
        auto be32 = [&](size_t at) { return (uint32_t)file[at] << 24 | (uint32_t)file[at + 1] << 16 | (uint32_t)file[at + 2] << 8 | file[at + 3]; };
        auto be16 = [&](size_t at) { return (uint32_t)file[at] << 8 | file[at + 1]; };
        const uint32_t count = be32(4);
        const size_t entry = 48 + 2 + 2 + 4, pixels = 8 + (size_t)count * entry;
        if (pixels > file.size()) return;
        for (uint32_t i = 0; i < count; i++) {
            const size_t at = 8 + (size_t)i * entry;
            const std::string name(reinterpret_cast<const char*>(&file[at]), strnlen(reinterpret_cast<const char*>(&file[at]), 48));
            bestiary_tiles[name] = { be16(at + 48), be16(at + 50), be32(at + 52) };
        }
        bestiary_pixels.assign(file.begin() + (std::ptrdiff_t)pixels, file.end());
        fprintf(stdout, "Bestiary: %u drawing tiles\n", count);
        fflush(stdout);
    }

    // A tile in RDRAM for this frame, or 0 if there is no such drawing: the page's three tiles go in 4 KB slots at 0x80F88000 (the frame's even and
    // odd ones apart, so one being drawn is not rewritten by the next frame's), free memory between the save buffer and the Help text.
    uint32_t bestiary_tile_slot(uint8_t* rdram, const std::string& name, int tile, uint32_t* w, uint32_t* h) {
        bestiary_tiles_load();
        const auto it = bestiary_tiles.find(name);
        if (it == bestiary_tiles.end()) return 0;
        const BestiaryTile& t = it->second;
        const size_t bytes = (size_t)t.w * t.h * 2;
        if (bytes > 0x1000 || t.offset + bytes > bestiary_pixels.size()) return 0;
        const uint32_t base = 0x80F88000u + (popup_frame & 1) * 0x3000u + (uint32_t)tile * 0x1000u;
        for (uint32_t k = 0; k < (uint32_t)bytes; k += 2) {  // already big-endian: the N64's own order
            MEM_B(k, (gpr)(int32_t)base) = (int8_t)bestiary_pixels[t.offset + k];
            MEM_B(k + 1, (gpr)(int32_t)base) = (int8_t)bestiary_pixels[t.offset + k + 1];
        }
        *w = t.w;
        *h = t.h;
        return base;
    }

    // The words under the map page's Journal: Bestiary, and its page.
    gpr bestiary_ui(uint8_t* rdram, recomp_context* ctx, gpr g, const TitleSeen& o) {
        bst.unseen = 0;
        const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
        auto X = [&](float tx) { return (o.x + tx * o.sx) / hs; };
        auto Y = [&](float ty) { return (o.y + ty * o.sy) / vs; };
        auto PX = [&](float tx) { return std::round(o.x + tx * o.sx); };
        auto PY = [&](float ty) { return std::round(o.y + ty * o.sy); };
        auto pic = [&](gpr gg, int image, float x0, float y0, float x1, float y1) {
            if (image < 0) return gg;
            const auto& img = aidyn::branding::kImages[image];
            return draw_rgba16(rdram, gg, (size_t)image, PX(x0), PY(y0), (PX(x1) - PX(x0)) / (float)img.w, (PY(y1) - PY(y0)) / (float)img.h);
        };
        const int alpha = o.alpha;
        if (!bst.open) {
            if (bst.closing) {  // just closed: the game has its input back once every button is up
                uint32_t b = 0;
                float sx = 0.0f, sy = 0.0f;
                aidyn::input::captured(&b, &sx, &sy);
                if (b == 0 || ++bst.closing_frames > 90) { bst.closing = false; bst.closing_frames = 0; aidyn::input::set_capture(false); }
            }
            // the label: the same capitals as CAMP and JOURNAL (the game's pictures, tinted rose brown, a chosen one pulsing to lavender), the same pitch
            // under them (21.5 units) and the same right edge
            const int label = branding_index("bst_label");
            if (label >= 0) {
                const auto& img = aidyn::branding::kImages[label];
                uint32_t colour = 0x825050;
                if (bst.sel) {  // the game's pulse: dark to lavender and back over twenty beats
                    const int beat = popup_frame / 2 % 40, up = beat < 20 ? beat : 40 - beat;
                    const auto mix = [&](int a, int b) { return (uint32_t)(a + (b - a) * up / 20); };
                    colour = mix(0x5A, 0x97) << 16 | mix(0x3F, 0x8D) << 8 | mix(0x4A, 0xBF);
                }
                g = tinted_image_state(rdram, g, colour << 8 | (uint32_t)alpha);
                g = pic(g, label, 259.5f - (float)img.w + 3.0f, 193.5f, 259.5f + 3.0f, 193.5f + (float)img.h);
            }
            return g;
        }

        // ---- input ----
        uint32_t b = 0;
        float sx = 0.0f, sy = 0.0f;
        aidyn::input::captured(&b, &sx, &sy);
        if (sy > 0.5f) b |= 0x0800;
        if (sy < -0.5f) b |= 0x0400;
        const std::vector<BestiaryRow> rows = bestiary_rows(rdram, ctx);
        const int n = (int)rows.size();
        constexpr float kListX0 = 30.0f, kListX1 = 142.0f, kRowsY = 62.0f, kStep = 9.4f;
        const int visible = (int)((204.0f - kRowsY) / kStep);
        const uint32_t pressed = bst.held == 0xFFFFFFFF ? 0 : (b & ~bst.held);
        bst.held = (bst.held == 0xFFFFFFFF && b != 0) ? 0xFFFFFFFF : b;
        if (bst.held == 0xFFFFFFFF) {  // the press that opened it: wait for it to be let go
            if (b == 0) bst.held = 0;
        }
        const uint32_t dirs = b & 0x0C00;
        bst.repeat = dirs != 0 ? bst.repeat + 1 : 0;
        const uint32_t act = pressed | ((bst.repeat > 24 && bst.repeat % 5 == 0) ? dirs : 0);
        if (!bst.closing) {
            if ((pressed & (0x4000 | 0x1000)) != 0) {
                bst.closing = true;
                bst.open = false;
                rc_sound(rdram, ctx, 0x741, 60);
            } else {
                int cur = bst.cursor;
                if (act & 0x0800) cur--;
                if (act & 0x0400) cur++;
                if (pressed & 0x0200) cur -= visible;
                if (pressed & 0x0100) cur += visible;
                cur = n > 0 ? std::clamp(cur, 0, n - 1) : 0;
                if (cur != bst.cursor) { bst.cursor = cur; rc_sound(rdram, ctx, 0x73B, 30); }
                float mx = 0.0f, my = 0.0f;
                uint32_t moves = 0, clicks = 0;
                if (aidyn::controls::pointer(&mx, &my, &moves) && moves != bst.seen_moves) {
                    bst.seen_moves = moves;
                    const float tx = (mx * hs - o.x) / o.sx, ty = (my * vs - o.y) / o.sy;
                    if (tx >= kListX0 && tx <= kListX1 && ty >= kRowsY - 1.0f && ty < kRowsY + visible * kStep) {
                        const int i = bst.top + (int)((ty - kRowsY + 1.0f) / kStep);
                        if (i >= 0 && i < n && i != bst.cursor) { bst.cursor = i; rc_sound(rdram, ctx, 0x73B, 30); }
                    }
                }
                if (aidyn::controls::click(&mx, &my, &clicks) && clicks != bst.seen_clicks) {
                    bst.seen_clicks = clicks;
                    const float tx = (mx * hs - o.x) / o.sx, ty = (my * vs - o.y) / o.sy;
                    if (tx >= kListX0 && tx <= kListX1 && ty >= kRowsY - 1.0f && ty < kRowsY + visible * kStep) {
                        const int i = bst.top + (int)((ty - kRowsY + 1.0f) / kStep);
                        if (i >= 0 && i < n) bst.cursor = i;
                    }
                }
            }
        }
        if (bst.cursor < bst.top) bst.top = bst.cursor;
        if (bst.cursor >= bst.top + visible) bst.top = bst.cursor - visible + 1;
        bst.top = std::clamp(bst.top, 0, std::max(0, n - visible));
        if (bst.closing) {
            if (b == 0) { bst.closing = false; aidyn::input::set_capture(false); }
            return g;  // (closing: nothing drawn, the map page is back)
        }

        // ---- the page: a sheet over the map ----
        const uint32_t ink = 0x40386A, brown = 0x7B5560, dim = 0x9A7A80, hot = 0x4B3174;
        const float px0 = 22.0f, py0 = 20.0f, px1 = 286.0f, py1 = 208.0f;
        {  // the sheet: Codex's popup frame (v2) as a nine-patch, its 16 texel corners unstretched
            g = prompt_state(rdram, g, alpha);
            const float xs[4] = { px0, px0 + 16.0f, px1 - 16.0f, px1 }, ys[4] = { py0, py0 + 16.0f, py1 - 16.0f, py1 };
            static const char* const kNine[3][3] = { { "mp_nw", "mp_n", "mp_ne" }, { "mp_w", "mp_c", "mp_e" }, { "mp_sw", "mp_s", "mp_se" } };
            for (int j = 0; j < 3; j++) {
                for (int i = 0; i < 3; i++) g = pic(g, branding_index(kNine[j][i]), xs[i], ys[j], xs[i + 1], ys[j + 1]);
            }
        }
        g = rect_state(rdram, g);
        g = rect(rdram, g, X(147.0f), Y(54.0f), X(147.8f), Y(204.0f), 0x8A607000u | (uint32_t)(alpha * 3 / 4), hs, vs);          // the rule between
        g = ctl_state(rdram, ctx, g);
        {  // the title, and the list's heading
            const int tl = branding_index("bst_title_l"), tr = branding_index("bst_title_r");
            g = prompt_state(rdram, g, alpha);
            if (tl >= 0 && tr >= 0) {
                const auto& il = aidyn::branding::kImages[tl];
                const float w = (float)il.w * 2.0f, x0 = 154.0f - w / 2.0f;
                g = pic(g, tl, x0, 22.0f, x0 + il.w, 22.0f + (float)il.h);
                g = pic(g, tr, x0 + il.w, 22.0f, x0 + w, 22.0f + (float)il.h);
            }
            g = ctl_state(rdram, ctx, g);
        }
        g = ctl_text(rdram, ctx, g, n == 0 ? "None met yet" : std::to_string(n) + (n == 1 ? " creature met" : " creatures met"), X(kListX0), Y(51.0f), 0.5f, brown, alpha);
        const int hl = branding_index("mc_hl");
        for (int i = bst.top; i < n && i < bst.top + visible; i++) {
            const float y = kRowsY + (i - bst.top) * kStep;
            if (i == bst.cursor) g = pic(g, hl, kListX0 - 2.0f, y - 0.6f, kListX1, y + 8.4f);
        }
        for (int i = bst.top; i < n && i < bst.top + visible; i++) {
            const float y = kRowsY + (i - bst.top) * kStep;
            const BestiaryRow& r = rows[i];
            g = ctl_text(rdram, ctx, g, r.text ? r.text->shown : r.name, X(kListX0 + 1.0f), Y(y + 1.0f), 0.55f, i == bst.cursor ? hot : ink, alpha);
        }
        if (n > visible) {  // the scroll bar
            const float bx = 143.0f, bh = 204.0f - kRowsY;
            g = pic(g, branding_index("mc_track"), bx, kRowsY, bx + 3.0f, kRowsY + bh);
            const float th = std::max(8.0f, bh * visible / (float)n);
            const float ty = kRowsY + (bh - th) * (float)bst.top / (float)std::max(1, n - visible);
            g = pic(g, branding_index("mc_thumb_t"), bx, ty, bx + 3.0f, ty + 1.0f);
            g = pic(g, branding_index("mc_thumb_m"), bx, ty + 1.0f, bx + 3.0f, ty + th - 1.0f);
            g = pic(g, branding_index("mc_thumb_b"), bx, ty + th - 1.0f, bx + 3.0f, ty + th);
        }
        if (n == 0) {
            g = ctl_text(rdram, ctx, g, "Nothing yet. A creature is written", X(kListX0), Y(70.0f), 0.5f, dim, alpha);
            g = ctl_text(rdram, ctx, g, "down the first time it stands in", X(kListX0), Y(79.0f), 0.5f, dim, alpha);
            g = ctl_text(rdram, ctx, g, "one of your fights.", X(kListX0), Y(88.0f), 0.5f, dim, alpha);
            return g;
        }

        // ---- the creature ----
        const BestiaryRow& r = rows[std::clamp(bst.cursor, 0, n - 1)];
        const float rx0 = 154.0f, rx1 = 280.0f;
        {  // Alaron's drawing: rough after one fight with it, refined after three, finished (colour) after five; a boss, or a strong Sense Aura, shows it finished.
            std::string key;
            for (char c : std::string(r.text ? r.text->game : r.name.c_str())) if (std::isalnum((unsigned char)c)) key += (char)std::tolower((unsigned char)c);
            const int stage = (r.boss && r.e->meetings >= 1) || r.e->aura > 8 || r.e->meetings >= 5 ? 3 : r.e->meetings >= 3 ? 2 : 1;
            bool any = false;
            g = prompt_state(rdram, g, alpha);
            for (int t = 0; t < 3; t++) {
                uint32_t w = 0, h = 0;
                const uint32_t address = bestiary_tile_slot(rdram, "bsd_" + key + "_" + std::to_string(stage) + "_" + std::to_string(t), t, &w, &h);
                if (address == 0) continue;
                any = true;
                const float px0 = PX(rx0 + 42.0f * (float)t), py0 = PY(52.0f), px1 = PX(rx0 + 42.0f * (float)(t + 1)), py1 = PY(92.0f);
                g = draw_rgba16_at(rdram, g, address, w, h, px0, py0, (px1 - px0) / (float)w, (py1 - py0) / (float)h);
            }
            g = ctl_state(rdram, ctx, g);
            if (!any) {  // no drawing of this one yet
                g = rect_state(rdram, g);
                g = rect(rdram, g, X(rx0), Y(52.0f), X(rx1), Y(92.0f), 0x8A607000u | (uint32_t)alpha, hs, vs);                        // the sketch's frame
                g = rect(rdram, g, X(rx0 + 0.9f), Y(52.9f), X(rx1 - 0.9f), Y(91.1f), 0xF8E8C800u | (uint32_t)alpha, hs, vs);
                g = ctl_state(rdram, ctx, g);
                g = ctl_text(rdram, ctx, g, "Alaron's sketch to come", X((rx0 + rx1) / 2.0f), Y(69.0f), 0.45f, dim, alpha, false, true);
            }
        }
        const float avail = X(rx1) - X(rx0);  // the right half's width
        {  // the name: smaller if it is wider than the half (#85)
            const std::string shown = r.text ? std::string(r.text->shown) : r.name;
            float ns = 0.8f;
            while (ns > 0.6f && main_width(rdram, ctx, shown, ns) > avail) ns -= 0.05f;
            g = ctl_text(rdram, ctx, g, shown, X(rx0), Y(94.0f + (0.8f - ns) * 4.5f), ns, ink, alpha);
        }
        const bool people = r.text == nullptr;
        g = ctl_text(rdram, ctx, g, people ? std::string("People") : std::string(r.text->family), X(rx0), Y(105.5f), 0.5f, brown, alpha);
        g = ctl_text(rdram, ctx, g, "Fights: " + std::to_string(r.e->meetings), X(rx1), Y(105.5f), 0.5f, brown, alpha, true);
        const std::string note = r.text ? r.text->text : "A person of the story, met in a fight. Alaron has not written about them yet.";
        const int tier = bestiary_tier(*r.e, r.boss);
        const BestiaryFacts f = bestiary_facts(rdram, ctx, *r.e);
        // The facts as rows first, then laid out with the note so that all of both fit (#85). A value too wide beside its label (a long
        // "Fights with") is set a little smaller, and if still too wide goes on in the rows under it, split at its commas.
        struct FactRow { std::string label, value; uint32_t colour; float scale; };
        std::vector<FactRow> facts;
        auto line = [&](const std::string& label, const std::string& value, uint32_t colour) {
            const float lw = label.empty() ? 0.0f : main_width(rdram, ctx, label, 0.5f) + 4.0f;
            for (float vs_ = 0.5f; vs_ > 0.435f; vs_ -= 0.02f) {
                if (lw + main_width(rdram, ctx, value, vs_) <= avail) { facts.push_back({ label, value, colour, vs_ }); return; }
            }
            std::vector<std::string> parts;
            for (size_t at = 0;;) {
                const size_t comma = value.find(", ", at);
                parts.push_back(value.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
                if (comma == std::string::npos) break;
                at = comma + 2;
            }
            std::string row, row_label = label;
            float room = avail - lw;
            for (const std::string& part : parts) {
                const std::string tried = row.empty() ? part : row + ", " + part;
                if (!row.empty() && main_width(rdram, ctx, tried + ",", 0.5f) > room) {
                    facts.push_back({ row_label, row + ",", colour, 0.5f });
                    row_label.clear();
                    room = avail;
                    row = part;
                } else {
                    row = tried;
                }
            }
            if (!row.empty()) facts.push_back({ row_label, row, colour, 0.5f });
        };
        auto join = [](const std::vector<std::string>& v) {
            std::string s;
            for (const auto& x : v) s += (s.empty() ? "" : ", ") + x;
            return s.empty() ? std::string("none") : s;
        };
        if (tier >= 1 && f.ok) {
            line("Level", f.level_lo == f.level_hi ? std::to_string(f.level_hi) : std::to_string(f.level_lo) + " to " + std::to_string(f.level_hi), ink);
            line("Hit points", std::to_string(r.e->hp), ink);
        } else {
            line("Level, hit points", "?", dim);
        }
        if (tier >= 2 && f.ok) {
            line("Fights with", join(f.attacks), ink);
            if (f.resists.empty()) line("Resists", "nothing in particular", ink);
            for (const auto& [what, value] : f.resists) line(what, value, what == "Weak to" ? 0x8E2323u : ink);
        } else {
            line("Resistances, weapons", "?", dim);
        }
        if (tier >= 3 && f.ok) {
            static const char* const kStat[] = { "Int", "Wil", "Dex", "End", "Str", "Sta" };
            std::string a, c;
            for (int i = 0; i < 3; i++) a += std::string(i ? "   " : "") + kStat[i] + " " + std::to_string(f.stats[i]);
            for (int i = 3; i < 6; i++) c += std::string(i > 3 ? "   " : "") + kStat[i] + " " + std::to_string(f.stats[i]);
            line("Attributes", a, ink);
            line("", c, ink);
        } else {
            line("Attributes", "?", dim);
        }
        // The note gets every line it needs and the facts go under it: from 150 as always when the note is four lines or fewer, else under its
        // last line. When the last row would come past the page's foot (the hint at 200 while there is one, the rule's end at 204), the rows
        // close up under a short note, and failing that the note and the rows are set smaller, a step at a time, until it all fits.
        struct Fit { float scale, step, fact_step; };
        static constexpr Fit kFits[] = { { 0.55f, 8.0f, 7.6f }, { 0.5f, 7.3f, 7.2f }, { 0.47f, 6.9f, 6.8f }, { 0.44f, 6.5f, 6.4f } };
        const float last_row = tier < 3 ? 193.0f : 197.0f;  // the last row's top
        Fit fit = kFits[0];
        std::vector<std::string> note_lines;
        float fy = 150.0f;
        for (const Fit& k : kFits) {
            fit = k;
            note_lines = wrap_lines(rdram, ctx, note, avail, k.scale);
            const float note_end = 115.0f + (float)note_lines.size() * k.step + 3.0f;
            const float rows_h = ((float)facts.size() - 1.0f) * k.fact_step;
            fy = std::max(150.0f, note_end);
            if (fy + rows_h <= last_row) break;
            fy = note_end;  // closed up under a short note
            if (fy + rows_h <= last_row) break;
        }
        float y = 115.0f;
        for (const std::string& l : note_lines) {
            g = ctl_text(rdram, ctx, g, l, X(rx0), Y(y), fit.scale, ink, alpha);
            y += fit.step;
        }
        for (const FactRow& row : facts) {
            if (fy > last_row + 0.01f) break;  // (even the smallest size too long: the hint and the rule stay clear)
            g = ctl_text(rdram, ctx, g, row.label, X(rx0), Y(fy), 0.5f, brown, alpha);
            g = ctl_text(rdram, ctx, g, row.value, X(rx1), Y(fy), row.scale, row.colour, alpha, true);
            fy += fit.fact_step;
        }
        if (tier < 3) {
            std::string hint = "Fight more of them, or cast Sense Aura.";
            if (r.e->aura > 0) {  // Sense Aura was cast on one, and what its rank tells isn't enough for more of the page
                const int need = r.e->aura < 3 ? 3 : r.e->aura < 7 ? 7 : 9;
                hint = "Sense Aura rank " + std::to_string(r.e->aura) + ": rank " + std::to_string(need) + " tells more.";
            }
            g = ctl_text(rdram, ctx, g, hint, X((rx0 + rx1) / 2.0f), Y(200.0f), 0.42f, dim, alpha, false, true);
        }
        return g;
    }
}

namespace {
    bool bestiary_page_open() { return bst.open || bst.closing; }
    bool bestiary_wants_journal_unchosen(gpr widget) { return bst.sel && widget == bst.journal_label; }
}

void bestiary_note_save(uint64_t hash) {
    bestiary_load_records();
    if (std::getenv("AIDYN_BESTIARY_LOG") != nullptr) { fprintf(stdout, "Bestiary: save %016llx, %zu kinds\n", (unsigned long long)hash, bestiary_book.size()); fflush(stdout); }
    if (bestiary_book.empty() && bestiary_records.find(hash) == bestiary_records.end()) return;
    const std::string rec = bestiary_serialize();
    bestiary_records[hash] = rec;
    char head[32];
    snprintf(head, sizeof head, "%016llx ", (unsigned long long)hash);
    append_record(bestiary_path(), head + rec);
}

void bestiary_loaded_save(uint64_t hash) {
    bestiary_load_records();
    if (std::getenv("AIDYN_BESTIARY_LOG") != nullptr) { fprintf(stdout, "Bestiary: load %016llx, %s\n", (unsigned long long)hash, find_record(bestiary_records, hash) != bestiary_records.end() ? "has a record" : "no record"); fflush(stdout); }
    const auto it = find_record(bestiary_records, hash);
    if (it == bestiary_records.end()) bestiary_book.clear();
    else bestiary_parse(it->second);
    bst = BestiaryUi{};
    bestiary_loaded_at_title = true;
}

// Once a frame: a fight's start enters its enemies.
void bestiary_tick(uint8_t* rdram, recomp_context* ctx) {
    static bool in_fight = false, recorded = false;
    if (!heap_pointer(MEM_W(0, kTitleScreen))) bestiary_loaded_at_title = false;
    if (heap_pointer(MEM_W(0, kTitleScreen))) {  // the title: the next game starts a book of its own (unless a save was just loaded from it)
        if (!bestiary_book.empty() && !bestiary_loaded_at_title) bestiary_book.clear();
        in_fight = false;
        if (bst.open || bst.closing) aidyn::input::set_capture(false);
        bst = BestiaryUi{};
        return;
    }
    if (++bst.unseen > 30 && (bst.open || bst.sel || bst.closing)) {  // the map page is gone (the pause menu closed or turned): so is the page
        if (bst.open || bst.closing) aidyn::input::set_capture(false);
        bst = BestiaryUi{};
    }
    // developers: AIDYN_BESTIARY_TEST=1 fills an empty book with a few creatures (to see the page without the fights)
    static const bool test = std::getenv("AIDYN_BESTIARY_TEST") != nullptr;
    if (test && bestiary_book.empty() && MEM_BU(0, kTrekState) == 1) {
        const gpr edb = MEM_W(0, (gpr)(int32_t)0x800E2830);
        static const struct { const char* name; int fights; int aura; } kSample[] = {
            { "Goblin", 12, 0 }, { "Goblin Scout", 4, 0 }, { "Wolf", 7, 0 }, { "Troll", 1, 0 }, { "Wyvern", 3, 9 }, { "Chaos Slayer", 1, 0 },
            { "Shamsuk", 1, 0 }, { "Skeleton", 6, 0 }, { "Hellhound", 2, 0 }, { "Giant Rat", 15, 0 }, { "Ogre", 5, 0 }, { "Harpy", 1, 0 }, { "Tomb Rat", 4, 0 }, { "Giant Bat", 4, 0 }, { "Darkenbat", 4, 0 }, { "Dire Wolf", 4, 0 }, { "Spirit Wolf", 4, 0 }, { "Cave Bear", 4, 0 }, { "Giant Scorpion", 4, 0 } };
        for (const auto& smp : kSample) {
            BestiaryEntry e;
            e.fights = smp.fights;
            e.meetings = std::getenv("AIDYN_BESTIARY_TEST_MEETINGS") ? std::atoi(std::getenv("AIDYN_BESTIARY_TEST_MEETINGS")) : std::max(1, smp.fights / 2);  // (a sample: its drawing's stage follows)
            e.aura = std::getenv("AIDYN_BESTIARY_TEST_AURA") ? std::atoi(std::getenv("AIDYN_BESTIARY_TEST_AURA")) : smp.aura;  // (AURA=n: a Sense Aura of that rank on every one)
            for (uint32_t i = 0; heap_pointer(edb) && i < MEM_BU(0, edb); i++) {
                const gpr ent = (gpr)(int32_t)(MEM_W(0x10, edb) + 0x80 * (int32_t)i);
                std::string nm;
                for (int k = 0; k < 21 && MEM_B(2 + k, ent) != 0; k++) nm += (char)MEM_B(2 + k, ent);
                if (nm == smp.name) {
                    e.ids.insert(MEM_HU(0, ent));
                    e.hp = std::max<int>(e.hp, 8 * (int)MEM_BU(0x1C, ent) + 20);
                }
            }
            if (!e.ids.empty()) bestiary_book[smp.name] = e;
        }
        if (std::getenv("AIDYN_BESTIARY_TEST_ALL") != nullptr) {  // every creature the table has that the bestiary describes, at the given meetings
            const int meetings = std::getenv("AIDYN_BESTIARY_TEST_MEETINGS") ? std::atoi(std::getenv("AIDYN_BESTIARY_TEST_MEETINGS")) : 5;
            for (uint32_t i = 0; heap_pointer(edb) && i < MEM_BU(0, edb); i++) {
                const gpr ent = (gpr)(int32_t)(MEM_W(0x10, edb) + 0x80 * (int32_t)i);
                std::string nm;
                for (int k = 0; k < 21 && MEM_B(2 + k, ent) != 0; k++) nm += (char)MEM_B(2 + k, ent);
                nm = bestiary_canonical(nm);  // (as the real book names them: "Chaos Sorcerer" is the Sorceror's entry)
                if (std::getenv("AIDYN_BESTIARY_LOG") != nullptr)
                    fprintf(stderr, "BestiaryTable: id %u name '%s' level %u category %u described %d\n", (unsigned)MEM_HU(0, ent), nm.c_str(), (unsigned)MEM_BU(0x1C, ent), (unsigned)MEM_BU(0x17, ent), bestiary_text_for(nm) != nullptr);
                if (std::getenv("AIDYN_BESTIARY_LOG") != nullptr && bestiary_text_for(nm) == nullptr) {
                    BestiaryEntry probe;
                    probe.ids.insert(MEM_HU(0, ent));
                    const BestiaryFacts f = bestiary_facts(rdram, ctx, probe);
                    std::string line = "BestiaryFacts: '" + nm + "' level " + std::to_string(f.level_hi) + " stats";
                    for (int v : f.stats) line += " " + std::to_string(v);
                    line += " attacks";
                    for (const auto& a : f.attacks) line += " " + a;
                    line += " resists";
                    for (const auto& r : f.resists) line += " [" + r.first + " " + r.second + "]";
                    fprintf(stderr, "%s\n", line.c_str());
                }
                if (bestiary_book.count(nm) || bestiary_text_for(nm) == nullptr) continue;
                BestiaryEntry e;
                e.fights = e.meetings = meetings;
                e.ids.insert(MEM_HU(0, ent));
                e.hp = 8 * (int)MEM_BU(0x1C, ent) + 20;
                bestiary_book[nm] = e;
            }
        }
    }
    const uint32_t a = MEM_BU(0, kTrekState);
    if (a == 2) {
        if (!in_fight) { in_fight = true; recorded = false; }
        if (!recorded) recorded = bestiary_record_fight(rdram, ctx);
    } else if (a != 3) {
        in_fight = false;
    }
}

// senseAura (func 0x80070070: a0 the target, a1 the spell's level): what it told is learned.
extern "C" void aidyn_sense_aura(uint8_t* rdram, recomp_context* ctx) {
    const gpr target = ctx->r4;
    const gpr sheet = heap_pointer(target) ? MEM_W(kCharSheet, target) : 0;
    const std::string name = bestiary_sheet_name(rdram, sheet);
    if (name.empty()) return;
    const auto it = bestiary_book.find(name);
    if (std::getenv("AIDYN_BESTIARY_LOG") != nullptr) { fprintf(stdout, "Bestiary: Sense Aura level %u on %s (%s)\n", (unsigned)(ctx->r5 & 0xFF), name.c_str(), it != bestiary_book.end() ? "in the book" : "not in the book"); fflush(stdout); }
    if (it != bestiary_book.end()) it->second.aura = std::max<int>(it->second.aura, (int)(ctx->r5 & 0xFF));
}

// The map page's choices (WidgetCalendar: its substruct at +0x40 holds the chosen label, Journal's, Camp's): Down from Journal goes on
// to Bestiary (the game's own cursor stays on Journal; Journal's label is painted as unchosen meanwhile, aidyn_title_box), Up goes back,
// A opens the page. 1: the game's own function is skipped.
extern "C" int aidyn_cal_down(uint8_t* rdram, recomp_context* ctx) {
    const gpr sub = heap_pointer(ctx->r5) ? MEM_W(0x40, ctx->r5) : 0;
    if (!heap_pointer(sub) || MEM_W(0, sub) != MEM_W(4, sub) || bst.open) return 0;
    if (!bst.sel) {
        bst.sel = true;
        bst.journal_label = MEM_W(4, sub);
        rc_sound(rdram, ctx, 0x73B, 30);
    }
    ctx->r2 = 0;
    return 1;
}
extern "C" int aidyn_cal_up(uint8_t* rdram, recomp_context* ctx) {
    if (bst.open) return 1;
    if (!bst.sel) return 0;
    bst.sel = false;
    rc_sound(rdram, ctx, 0x73B, 30);
    ctx->r2 = 0;
    return 1;
}
extern "C" int aidyn_cal_a(uint8_t* rdram, recomp_context* ctx) {
    if (!bst.sel) return 0;
    if (!bst.open) {
        bst.open = true;
        bst.closing = false;
        bst.held = 0xFFFFFFFF;
        bst.cursor = bst.top = 0;
        aidyn::input::set_capture(true);
        rc_sound(rdram, ctx, 0x740, 60);
    }
    ctx->r2 = 0;
    return 1;
}

// WidgetHandler::Render (0x800AD450), before each of its widgets is drawn (s0 the widget, a1 the display list so far): the pause menu is the
// first; a widget after it is a pop-up (the game's dark box: how many to sell, are you sure, cannot equip), which belongs over the port's
// lists and cards, drawn at the end of the frame until now, over the box. The overlays (aidyn_prompts) are drawn here, once, instead.
extern "C" void aidyn_handler_widget(uint8_t* rdram, recomp_context* ctx) {
    const gpr big = MEM_W(0, (gpr)(int32_t)0x800D9558);
    const gpr w = (gpr)(int32_t)ctx->r16;
    if (!heap_pointer(big)) {  // no pause menu: a fight's messages are pop-ups
        // (not at the title screen: its panels are the title panel's, drawn in aidyn_title_box)
        // and only in a fight (gameStateA 2, 3 paused): the field's widgets (conversation boxes, the HUD, chests) are the game's own, drawn as before
        const uint32_t state_a = MEM_BU(0, (gpr)(int32_t)0x800D80C8);
        if (w != 0 && (state_a == 2 || state_a == 3) && !heap_pointer(MEM_W(0, kTitleScreen)) && !std::getenv("AIDYN_NO_FIELD_POPUPS")) popup_rendering = true;
        return;
    }
    if (w == big) { handler_big_seen = true; return; }
    if (handler_big_seen && w != 0) popup_rendering = true;
    if (!handler_big_seen || prompts_early || w == 0) return;
    frame_ctx = ctx;
    ctx->r5 = aidyn_prompts(rdram, (gpr)(int32_t)ctx->r5);
    prompts_early = true;
}

// ---- Dialogue: an actor sent to a point the map doesn't have ----
// DialogCallbackC's ActorWalk / ActorRun commands (aidyn.us.toml, before 0x8004FBD4: s3 the reference point the map gave for the command's
// number, s5 the actor) read the point's x and z without looking. A point the map doesn't have is a null pointer there, which faults in the recompiled game
// (issue #81: the original's Keelin conversation in the Terminor inn asks for point 34; the inn's map has points 1 to 33; what the N64 itself did
// there isn't known). With no point the
// actor is sent to where it already stands (s3 pointed at its own position, playerData +0x68: x, y, z), so the conversation goes on and
// nobody walks; with no actor either the walk is skipped. 1: skip it (a jump to the label after the call).
extern "C" int aidyn_dialog_walk_guard(uint8_t* rdram, recomp_context* ctx) {
    if ((int32_t)ctx->r19 != 0) return 0;
    static int logged = 0;
    const bool actor = (int32_t)ctx->r21 != 0;
    if (logged++ < 20) {
        fprintf(stdout, "Dialogue: a walk to a point the map doesn't have (%s)\n", actor ? "the actor stays where it is" : "no actor either: skipped");
        fflush(stdout);
    }
    if (!actor) return 1;
    ctx->r19 = (int32_t)((uint32_t)ctx->r21 + 0x68);
    return 0;
}

// A map point a dialogue asks for and the map doesn't have: the stand-in (issue #81, tools/data/refpoint_audit.py lists them: 44 dialogues on 32 maps
// ask for one). DialoguePreCallback (0x8004F3F4: before the camera, face and create-actor commands) and the camera object code (func_800160D4,
// 0x80016200: the camera a dialogue sends to a point) look the point up with get_map_referencepoint / FindReferncePoint and read its position
// without looking; a missing one is a null pointer there. Hooked just after each call (aidyn.us.toml): a missing point (v0 = 0) becomes a
// scratch map-point object, all zero but its position, which is the player's, so a camera looks at the party and an actor appears beside
// it instead of the game faulting. The walk command's lookup (DialogCallbackC) has its own answer (aidyn_dialog_walk_guard: stay where it is).
// AIDYN_REFPOINT_TEST_MISSING=1: every lookup at those two places is treated as missing, to see it.
extern "C" void aidyn_refpoint_safe(uint8_t* rdram, recomp_context* ctx) {
    static const bool test = std::getenv("AIDYN_REFPOINT_TEST_MISSING") != nullptr;
    if (test) ctx->r2 = 0;
    if ((int32_t)ctx->r2 != 0) return;
    constexpr gpr kStandIn = (gpr)(int32_t)0x80F8D000;  // scratch above the game's 15 MB, one voxelObject (0x6C bytes)
    for (uint32_t i = 0; i < 0x6C; i += 4) MEM_W(i, kStandIn) = 0;
    const gpr player = MEM_W(0, (gpr)(int32_t)0x800D8130);  // gGlobals.playerCharStruct.playerDat
    if (heap_pointer(player)) {
        for (uint32_t i = 0; i < 12; i += 4) MEM_W(i, kStandIn) = MEM_W(0x68 + i, player);  // collision.pos
    }
    ctx->r2 = (int32_t)kStandIn;
    static int logged = 0;
    if (logged++ < 20) {
        fprintf(stdout, "Dialogue: a point the map doesn't have is looked up: the party's own place stands in\n");
        fflush(stdout);
    }
}

// ---- Pop-ups in the parchment style ----
// The game's pop-ups (a message: TextPopup_New; a choice: WidgetChoiceDia, DollBarterConfirm) are a black 1 x 1 picture stretched over their box with
// sixteen-unit gradient pieces round it, and white words. Over a pause page (the handler's widgets after the pause menu's: popup_rendering) the
// box is drawn as Codex's popup frame (art/menu MenuPopup, a nine-patch: 16 texel corners, none shorter than 34 units), the gradient pieces are
// not drawn, and the words are written here, in the page's ink: a message in dark ink, the choices in brown, the chosen one (the colour that moves)
// in violet on the row wash. The widgets still do everything else: the keys, the fades (the box's alpha is the fade), the choices.
namespace {
    float popup_alpha = 0.0f;        // the box's fade (0..255), as the game fades it
    int popup_box_frame = -1;
    int popup_pulse_frame = -1000;   // the frame a pulsing plain text (the chosen row of a Save page pop-up) was last drawn in        // the frame a box was drawn in (a pop-up without a box, a game panel's menu, keeps the game's own words)
    float popup_x0 = 0.0f, popup_x1 = 320.0f, popup_y0 = 0.0f;  // the box last drawn: what the words fit
    struct PopupWord { uint32_t colour = 0; int changed = 0; };
    std::map<gpr, PopupWord> popup_words;   // by text widget: when its colour last changed (the chosen choice's does every frame)

    bool popup_pixel(uint8_t* rdram, gpr w) {  // a 1 x 1 picture widget
        const gpr b = heap_pointer(w) ? MEM_W(0x6C, w) : 0;
        return heap_pointer(b) && MEM_HU(0xA, b) == 1 && MEM_HU(0xC, b) == 1;
    }

    // The frame round a box (units), at the fade alpha.
    gpr popup_frame_draw(uint8_t* rdram, recomp_context* ctx, gpr g, float x, float y, float w, float h, int alpha) {
        const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
        float x0 = x - 7.0f, y0 = y - 7.0f, x1 = x + w + 7.0f, y1 = y + h + 7.0f;
        if (y1 - y0 < 34.0f) { const float c = (y0 + y1) / 2.0f; y0 = c - 17.0f; y1 = c + 17.0f; }
        if (x1 - x0 < 34.0f) { const float c = (x0 + x1) / 2.0f; x0 = c - 17.0f; x1 = c + 17.0f; }
        static const char* const kNine[3][3] = { { "mp_nw", "mp_n", "mp_ne" }, { "mp_w", "mp_c", "mp_e" }, { "mp_sw", "mp_s", "mp_se" } };
        const float xs[4] = { x0, x0 + 16.0f, x1 - 16.0f, x1 }, ys[4] = { y0, y0 + 16.0f, y1 - 16.0f, y1 };
        g = prompt_state(rdram, g, alpha);
        for (int j = 0; j < 3; j++) {
            for (int i = 0; i < 3; i++) {
                const int image = branding_index(kNine[j][i]);
                if (image < 0) continue;
                const auto& img = aidyn::branding::kImages[image];
                const float px0 = std::round(xs[i] * hs), py0 = std::round(ys[j] * vs), px1 = std::round(xs[i + 1] * hs), py1 = std::round(ys[j + 1] * vs);
                g = draw_rgba16(rdram, g, (size_t)image, px0, py0, (px1 - px0) / (float)img.w, (py1 - py0) / (float)img.h);
            }
        }
        popup_x0 = x0 + 6.0f;
        popup_x1 = x1 - 6.0f;
        popup_y0 = y0;
        return ctl_state(rdram, ctx, g);
    }
}

// A widget of the menu held open in a fight with X or Y (gCombatCVertMenu, a WidgetChoiceDia: its box pieces, list and rows are its
// descendants): it keeps the game's own dark look, with the port's hints under it, not the parchment pop-up's. When X or Y is let go,
// Combat_CloseCVertMenu forgets the menu (gCombatCVertMenu 0) and leaves it to fade out in the widget handler; it is still the combat
// menu until it has left the handler (combat_menu_last), else its last frames flashed as a parchment pop-up.
gpr combat_menu_last = 0;
namespace {
    bool in_widget_handler(uint8_t* rdram, gpr target) {
        const gpr handler = MEM_W(0, (gpr)(int32_t)0x800D9690);  // gGlobals.widgetHandler: head +0, each widget's siblingR +0x4C
        gpr w = heap_pointer(handler) ? MEM_W(0, handler) : 0;
        for (int n = 0; n < 64 && heap_pointer(w); n++, w = MEM_W(0x4C, w)) {
            if (w == target) return true;
        }
        return false;
    }

    bool in_combat_menu(uint8_t* rdram, gpr w) {
        const gpr held = MEM_W(0, (gpr)(int32_t)0x800E3170);
        if (heap_pointer(held)) combat_menu_last = held;
        else if (combat_menu_last != 0 && !in_widget_handler(rdram, combat_menu_last)) combat_menu_last = 0;
        const gpr menu = heap_pointer(held) ? held : combat_menu_last;
        if (!heap_pointer(menu)) return false;
        for (int depth = 0; depth < 8 && heap_pointer(w); depth++) {
            if (w == menu) return true;
            w = MEM_W(0x44, w);  // BaseWidget.parent
        }
        return false;
    }
}

// WidgetBorg8::Render (aidyn_title_box): in a pop-up, the box becomes the frame and its gradient pieces are not drawn. 1: done (g in v0).
bool popup_borg8(uint8_t* rdram, recomp_context* ctx, gpr w) {
    if (!popup_rendering || !aidyn::settings::graphics().tabbed_lists) return false;
    if (in_combat_menu(rdram, w)) return false;
    if (popup_pixel(rdram, w)) {
        const int alpha = MEM_BU(0x5B, w);
        popup_alpha = (float)alpha;
        popup_box_frame = popup_frame;
        gpr g = (gpr)(int32_t)ctx->r5;
        if (alpha != 0) g = popup_frame_draw(rdram, ctx, g, (int16_t)MEM_HU(kWidgetPosX, w), (int16_t)MEM_HU(kWidgetPosX + 2, w), MEM_HU(0x74, w), MEM_HU(0x72, w), alpha);
        ctx->r2 = g;
        return true;
    }
    const gpr parent = MEM_W(0x44, w);
    const uint32_t vt = heap_pointer(parent) ? (uint32_t)MEM_W(0x78, parent) : 0;
    if (heap_pointer(parent) && (popup_pixel(rdram, parent) || (vt >= 0x800D1050u && vt <= 0x800D1058u))) {  // one of its gradient pieces (a choice dialog's are its own children)
        ctx->r2 = ctx->r5;
        return true;
    }
    return false;
}

// WidgetText::Render (a message) and WidgetClipText::Render (a choice), before they draw (a0 the widget, a1 the display list): in a pop-up the words
// are written here instead. 1: done.
extern "C" int aidyn_popup_text(uint8_t* rdram, recomp_context* ctx, int choice) {
    if (choice && hp_gold_fit != 0 && (gpr)(int32_t)ctx->r4 == hp_gold_fit) { ctx->r2 = ctx->r5; return 1; }  // the character page's Gold: aidyn_hp_parts_end writes it
    if (aidyn::settings::graphics().tabbed_lists && heap_pointer(doll_lists) && after_battle(rdram, doll_lists)) {  // the Stats page's own words: the port writes them
        const gpr stats = MEM_W(0xA0, doll_lists), w0 = (gpr)(int32_t)ctx->r4;
        if (heap_pointer(stats) && heap_pointer(w0)) {
            for (uint32_t off = 0x84; off <= 0xAC; off += 4) {
                if (MEM_W(off, stats) == (int32_t)w0) { ctx->r2 = ctx->r5; return 1; }
            }
        }
    }
    if (!popup_rendering || popup_box_frame != popup_frame || !aidyn::settings::graphics().tabbed_lists) return 0;
    const gpr w = (gpr)(int32_t)ctx->r4;
    if (!heap_pointer(w) || in_combat_menu(rdram, w)) return 0;
    const gpr sub = MEM_W(0x40, w), str = heap_pointer(sub) ? MEM_W(0, sub) : 0;
    const std::string text = heap_pointer(str) ? game_string(rdram, str, 240) : std::string();
    if (text.empty() || popup_alpha <= 0.0f) return text.empty() ? 0 : (ctx->r2 = ctx->r5, 1);
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    const float x = (int16_t)MEM_HU(kWidgetPosX, w), y = (int16_t)MEM_HU(kWidgetPosX + 2, w);
    const int alpha = (int)std::clamp(popup_alpha, 0.0f, 255.0f);
    gpr g = (gpr)(int32_t)ctx->r5;
    bool chosen = false;
    // The Save and Delete pages' pop-ups ("Overwrite" / "Cancel", "Continue") are plain texts, not choices: the chosen row's colour pulses
    // through greys (all four bytes the same, below 255) while the other stays white (e1e1e1ff). A pulsing text is the chosen row, and short
    // texts beside it (within a few frames) are its fellow rows, drawn as choices; the longer message above them is not.
    bool as_choice = choice != 0;
    if (!choice) {
        const uint32_t c = (uint32_t)MEM_W(0x58, w);
        const bool pulsing = (c & 0xFF) != 0xFF && (c & 0xFF) == ((c >> 8) & 0xFF) && (c & 0xFF) == ((c >> 16) & 0xFF) && (c & 0xFF) == (c >> 24);
        if (pulsing) { popup_pulse_frame = popup_frame; chosen = true; as_choice = true; }
        else if (text.size() <= 14 && popup_frame - popup_pulse_frame <= 2) as_choice = true;
    }
    if (choice) {  // the chosen row's colour changes every frame
        PopupWord& pw = popup_words[w];
        const uint32_t colour = (uint32_t)MEM_W(0x58, w);
        if (colour != pw.colour) { pw.colour = colour; pw.changed = popup_frame; }
        chosen = popup_frame - pw.changed <= 2;
        if (popup_words.size() > 64) popup_words.clear();
    }
    g = ctl_state(rdram, ctx, g);
    if (chosen) {  // the row wash behind it
        const int hl = branding_index("mc_hl");
        if (hl >= 0) {
            g = prompt_state(rdram, g, alpha);
            const auto& img = aidyn::branding::kImages[hl];
            const float px0 = std::round((popup_x0 - 2.0f) * hs), py0 = std::round((y - 1.0f) * vs), px1 = std::round(popup_x1 * hs), py1 = std::round((y + 11.0f) * vs);
            g = draw_rgba16(rdram, g, (size_t)hl, px0, py0, (px1 - px0) / (float)img.w, (py1 - py0) / (float)img.h);
            g = ctl_state(rdram, ctx, g);
        }
    }
    const uint32_t colour = as_choice ? (chosen ? 0x4B3174 : 0x7B5560) : 0x40386A;
    const float width = std::max(40.0f, popup_x1 - x);
    float ly = y;
    for (const std::string& line : wrap_lines(rdram, ctx, text, width, 0.9f)) {
        g = ctl_text(rdram, ctx, g, line, x, ly, 0.9f, colour, alpha);
        ly += 11.0f;
    }
    ctx->r2 = g;
    return 1;
}

// ---- Treasure sparkle ----
// spitzdano asked for a sparkle where something can be picked up or opened, for containers that aren't obvious: chosen
// on the New Game panel or turned on from the ReChronicled page, on for the rest of the playthrough ("Fair play"; the
// developer's AIDYN_SPARKLE=1 shows it always). While
// walking about, every container of the camera's map (gCamera.borg_9, +0x88: the map cell it is in, or the interior)
// within kReach of the party that is still to be opened (its openFlag not set) and holds something (gold, a loot table,
// an item; or a herb, spice or gem patch) gets a pulsing star at its place, projected with the camera's position and
// aim (gCamera +0, +0xC) and the game's 45-degree vertical view, if nothing of the map stands between it and the
// camera: the game's CheckCollision (as the camera keeps out of walls, "Camera and walls") on the line from the camera to
// it, a hit within kNear of it being the container's own wall or floor. Each container is looked at every 8th frame.
// voxelObject: header (pos +0, Bitfield +0x14, type +0x16), container_Dat at +0x28 (openFlag +8, LootCat +0x10, LootType +0x12, Gold
// +0x16, item +0x18).
namespace {
    constexpr gpr kSparkleTo = (gpr)(int32_t)0x80F81498, kSparkleHit = (gpr)(int32_t)0x80F814A4,
                  kSparkleNormal = (gpr)(int32_t)0x80F814B0;  // vec3f each, after the camera's ("Camera and walls")

    // Can the camera see the container at x, y, z (voxel i of the map dat)? Looked at again every 8th frame.
    bool sparkle_seen(uint8_t* rdram, recomp_context* ctx, gpr dat, gpr cam, int i, float x, float y, float z, int frame) {
        struct Seen { gpr dat; int frame; bool seen; };
        static std::map<int, Seen> cache;
        auto it = cache.find(i);
        if (it != cache.end() && it->second.dat == dat && frame - it->second.frame < 8 && frame >= it->second.frame) {
            return it->second.seen;
        }
        write_f32(rdram, kSparkleTo, x);
        write_f32(rdram, kSparkleTo + 4, y);
        write_f32(rdram, kSparkleTo + 8, z);
        const uint32_t hit = call_game_stack(rdram, ctx, CheckCollision, (uint32_t)dat, (uint32_t)cam, (uint32_t)kSparkleTo,
                                             f32_bits(0.05f), { (uint32_t)kSparkleHit, (uint32_t)kSparkleNormal, 1 }) & 0xFF;
        bool seen = true;
        if (hit != 0) {
            constexpr float kNear = 1.0f;
            const float hx = read_f32(rdram, kSparkleHit) - x, hy = read_f32(rdram, kSparkleHit + 4) - y,
                        hz = read_f32(rdram, kSparkleHit + 8) - z;
            seen = hx * hx + hy * hy + hz * hz < kNear * kNear;
        }
        static const bool debug = std::getenv("AIDYN_SPARKLE_DEBUG") != nullptr;
        if (debug && (it == cache.end() || it->second.seen != seen)) {
            fprintf(stdout, "Sparkle %d: %s\n", i, seen ? "in sight" : "behind a wall");
            fflush(stdout);
        }
        cache[i] = { dat, frame, seen };
        return seen;
    }
}

gpr treasure_sparkle(uint8_t* rdram, recomp_context* ctx, gpr g) {
    static const bool always = std::getenv("AIDYN_SPARKLE") != nullptr;
    if (!(always || sparkle_on()) || MEM_BU(0, kTrekState) != 1 || heap_pointer(MEM_W(0, kTitleScreen)) ||
        heap_pointer(MEM_W(0, (gpr)(int32_t)0x800D9558))) {
        return g;
    }
    const gpr cam = (gpr)kGlobals + 0x214;
    const gpr dat = MEM_W(0x88, cam);
    if (!heap_pointer(dat)) return g;
    const int count = MEM_HU(0x28, dat);
    const gpr voxels = MEM_W(0x44, dat);
    if (!heap_pointer(voxels)) return g;
    const int image = branding_index("sparkle");
    if (image < 0) return g;
    const float px = read_f32(rdram, cam), py = read_f32(rdram, cam + 4), pz = read_f32(rdram, cam + 8);
    const float ax = read_f32(rdram, cam + 0xC), ay = read_f32(rdram, cam + 0x10), az = read_f32(rdram, cam + 0x14);
    float fx = ax - px, fy = ay - py, fz = az - pz;
    const float fl = std::sqrt(fx * fx + fy * fy + fz * fz);
    if (fl < 1e-4f) return g;
    fx /= fl, fy /= fl, fz /= fl;
    float rx = -fz, rz = fx;  // right = forward x up (y up)
    const float rl = std::sqrt(rx * rx + rz * rz);
    if (rl < 1e-4f) return g;
    rx /= rl, rz /= rl;
    const float ux = -rz * fy, uy = rz * fx - rx * fz, uz = rx * fy;  // up = right x forward
    const float tv = std::tan(22.5f * kPi / 180.0f), aspect = view_aspect();
    constexpr float kReach = 20.0f;
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const float hs = MEM_HU(kHres1, (gpr)gGfxManager) / 320.0f, vs = MEM_HU(kVres1, (gpr)gGfxManager) / 240.0f;
    bool begun = false;
    static int logged = -1;
    int shown = 0;
    static const bool debug = std::getenv("AIDYN_SPARKLE_DEBUG") != nullptr;  // a star at the camera's aim too
    static int frame = 0;
    frame++;
    for (int i = debug ? -1 : 0; i < count && i < 512; i++) {
        const gpr v = voxels + 0x6C * (i < 0 ? 0 : i);
        float x, y, z;
        if (i < 0) {
            x = ax, y = ay, z = az;
        } else {
        if (MEM_HU(0x16, v) != 1) continue;  // VOXEL_Container
        // Active (0x8000): the game keeps it so only while it can be opened (exploding_container_check: not opened, not
        // picked, not on the voxel chart, its flags say it is there); objects that aren't can't be touched.
        if ((MEM_HU(0x14, v) & 0x8000) == 0) continue;
        const gpr c = v + 0x28;
        const int type = MEM_HU(0x12, c);
        const bool patch = type >= 4 && type <= 6;  // Treasure_Herb, _Spice, _Gem
        if (!patch && MEM_HU(0x16, c) == 0 && MEM_HU(0x10, c) == 0 && MEM_HU(0x18, c) == 0) continue;
        const uint16_t open = MEM_HU(8, c);
        if (open > 1 && flag_set(rdram, ctx, open)) continue;
        x = read_f32(rdram, v), y = read_f32(rdram, v + 4) + 0.6f, z = read_f32(rdram, v + 8);
        }
        const float dx = x - ax, dz = z - az;
        if (dx * dx + dz * dz > kReach * kReach) continue;
        const float wx = x - px, wy = y - py, wz = z - pz;
        const float depth = wx * fx + wy * fy + wz * fz;
        if (depth < 0.5f) continue;
        const float sx = (wx * rx + wz * rz) / (depth * tv * aspect), sy = (wx * ux + wy * uy + wz * uz) / (depth * tv);
        if (std::fabs(sx) > 1.1f || std::fabs(sy) > 1.1f) continue;
        const float hx = 160.0f + sx * 120.0f * aspect, hy = 120.0f - sy * 120.0f;  // the 4:3 picture's units, centred
        if (i >= 0 && !sparkle_seen(rdram, ctx, dat, cam, i, x, y, z, frame)) continue;
        if (debug && frame % 60 == 0) {
            const gpr v = voxels + 0x6C * (i < 0 ? 0 : i);
            fprintf(stdout, "Sparkle %d: at %.2f %.2f %.2f, camera %.2f %.2f %.2f aim %.2f %.2f %.2f, depth %.2f, screen %.1f %.1f, bits %04x open %u\n",
                    i, x, y, z, px, py, pz, ax, ay, az, depth, hx, hy, MEM_HU(0x14, v), MEM_HU(0x28 + 8, v));
            fflush(stdout);
        }
        const float size = std::clamp(120.0f / depth, 8.0f, 24.0f) * (0.8f + 0.2f * (float)std::sin(t * 4.0 + i));
        const uint32_t alpha = (uint32_t)(195.0 + 60.0 * std::sin(t * 3.0 + i * 1.7));
        if (!begun) {
            copy_branding(rdram);
            g = hud_begin(rdram, g, false);
            GfxCommand a[2];
            gEXSetRectAlign(&a[0], G_EX_ORIGIN_CENTER, G_EX_ORIGIN_CENTER, -160 * 4, 0, -160 * 4, 0);
            g = put_cmds(rdram, g, a, 2);
            begun = true;
        }
        g = tinted_image_state(rdram, g, 0xFFF0C0u << 8 | alpha);
        g = draw_rgba16(rdram, g, image, (hx - size / 2.0f) * hs, (hy - size / 2.0f) * vs, size / 16.0f * hs, size / 16.0f * vs);
        shown++;
    }
    if (shown != logged) {
        logged = shown;
        fprintf(stdout, "Sparkle: %d shown (map %d voxels)\n", shown, count);
        fflush(stdout);
    }
    return begun ? hud_end(rdram, g) : g;
}

// src/main/main.cpp graphics_memory_fallback, as the game starts (before its thread runs): a note on the title screen.
void aidyn_startup_notice(const std::string& text) {
    notice(text.c_str(), 15000);
}

// The title screen's panels that go back to the menu (not Fair play, which goes on to New Game): the menu is hidden
// under them (aidyn_title_box, aidyn_rc_page).
bool title_panel_up() {
    return tc.open || ta.open || tu.open || td.open;
}
