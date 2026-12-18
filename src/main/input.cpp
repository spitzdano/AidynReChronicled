#include <atomic>
#include <chrono>
// Input: every SDL game controller (the one used last is read), with the keyboard as a fallback so the game can
// be tested without a pad. Everything feeds N64 port 1.
//
// Pad:       A/B/X/Y -> A/B/Z/(unused)   right stick -> C buttons   triggers -> L/R, Z
//            left stick, D-pad, Start as expected; right shoulder -> R, left shoulder -> L
//            (in the field and in combat View shows / hides the controls card, and in the field LB quicksaves and a
//            tap of RB asks for a quick load: get())
// Keyboard and mouse: src/main/controls.cpp (bindings in settings.json: WASD and the arrows move, Z X C Enter Q E I J K L,
//            the mouse looks and its buttons are A, B...), read here through aidyn::controls::down
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include "SDL2/SDL.h"

#include "controls.h"
#include "input.h"
#include "settings.h"
#include "rt64_context.h"

namespace {
    enum N64Button : uint16_t {
        A = 0x8000, B = 0x4000, Z = 0x2000, START = 0x1000,
        DU = 0x0800, DD = 0x0400, DL = 0x0200, DR = 0x0100,
        L = 0x0020, R = 0x0010,
        CU = 0x0008, CD = 0x0004, CL = 0x0002, CR = 0x0001,
    };

    // Every controller is opened; the game reads the one used last (`pad`). The Ally X under Steam Input lists another
    // controller before the one in your hands, and the first one alone was read (spitzdano, 2026-10-30).
    std::vector<SDL_GameController*> pads;
    SDL_GameController* pad = nullptr;
    std::mutex pad_mutex;
    constexpr float stick_deadzone = 0.15f;

    bool scanned = false;
    // The right stick as last polled, for the camera (src/game/patches.cpp).
    std::atomic<float> right_x{ 0.0f }, right_y{ 0.0f };
    std::atomic_bool right_click{ false };
    std::atomic_bool ff_toggled{ false };
    bool l3_was_down = false, keyboard_ff_was_down = false;
    std::atomic_bool c_down{ false }, c_up{ false };
    std::atomic_bool capture{ false };
    std::atomic_uint32_t captured_buttons{ 0 };
    std::atomic<float> captured_x{ 0.0f }, captured_y{ 0.0f };
    std::atomic_int card_mode{ 0 };   // aidyn::input::set_card_mode
    std::atomic_bool menu_mode{ false };  // aidyn::input::set_menu_mode
    std::atomic_int dialogue_state{ 0 };  // aidyn::input::set_dialogue
    std::atomic_bool dialogue_skip{ false };
    std::atomic_bool start{ false };
    std::atomic<uint32_t> keys_mask{ 0 };       // aidyn::input::set_menu_keys: which buttons
    std::atomic<long long> keys_until_ms{ 0 };   // aidyn::input::set_menu_keys: the buttons below are the port's own list keys
    std::atomic<uint32_t> key_edges{ 0 };
    std::atomic<uint32_t> injected_bits{ 0 };       // aidyn::input::press: a button the game is given for a moment, as if pressed
    std::atomic<long long> injected_until_ms{ 0 };
    std::atomic<long long> stick_keys_until_ms{ 0 };  // aidyn::input::set_stick_keys: the right stick is the port's for now        // presses (and a held D-pad's repeats) since take_menu_keys
    std::atomic_int pad_kind{ 0 };  // the pad in use, for the prompts: 0 Xbox (or none), 1 PlayStation, 2 Nintendo 64 (aidyn::input::icon_style)
    std::atomic_int last_device{ -1 };  // 0 the pad, 1 the keyboard or mouse, -1 neither yet (the keyboard if there is no pad)
    std::atomic_bool pad_b{ false };  // the pad's B (not the keyboard's or the mouse's)
    std::atomic_bool quicksave_pressed{ false };  // LB pressed in the field: aidyn::input::quicksave_asked
    std::atomic_bool quickload_pressed{ false };  // RB tapped in the field: aidyn::input::quickload_asked
    std::atomic_int card_state{ -1 }; // the controls card: -1 as settings.json says, else shown (1) or hidden (0)

    bool card_visible() {
        const int s = card_state.load(std::memory_order_relaxed);
        return s < 0 ? aidyn::settings::graphics().controls_card : s != 0;
    }

    void open_pads() {
        // A test run (AIDYN_PAD_FILE, tools/dev/pad.sh) opens no controller: the game reads controllers in the
        // background too, and presses meant for something else on the desktop would steer the test.
        // AIDYN_TEST_PAD=1: but a virtual pad made for the test (tools/dev/vpad.py) may be read.
        static const bool test_run = std::getenv("AIDYN_PAD_FILE") != nullptr && std::getenv("AIDYN_TEST_PAD") == nullptr;
        if (test_run) {
            return;
        }
        for (int i = 0; i < SDL_NumJoysticks(); i++) {
            if (!SDL_IsGameController(i)) continue;
            const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
            const bool open = std::any_of(pads.begin(), pads.end(), [&](SDL_GameController* p) {
                return SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(p)) == id;
            });
            if (open) continue;
            if (SDL_GameController* p = SDL_GameControllerOpen(i)) {
                pads.push_back(p);
                fprintf(stdout, "Controller: %s\n", SDL_GameControllerName(p));
                if (pad == nullptr) pad = p;
            }
        }
    }

    // The Nintendo Switch Online N64 controller (USB 057e:2019, the same over Bluetooth), which SDL types as a plain
    // gamepad: its buttons arrive under Xbox names that don't match what is printed on it (C-left is "x", C-up "y",
    // C-right "back", C-down the right trigger, Z the left trigger, Home "guide", Capture "misc1": tools/dev/padprobe.sh,
    // Linux's driver, 2026-12-01). It has the N64's own buttons and no right stick, so it is read as an N64 pad, button
    // for button, rather than as an Xbox one (#82). Re-read whenever the pad in use changes.
    bool is_n64_pad(SDL_GameController* p) {
        static SDL_GameController* known = nullptr;
        static bool known_n64 = false;
        if (p != known) {
            known = p;
            const char* name = p != nullptr ? SDL_GameControllerName(p) : nullptr;
            known_n64 = p != nullptr && ((SDL_GameControllerGetVendor(p) == 0x057e && SDL_GameControllerGetProduct(p) == 0x2019) ||
                                         (name != nullptr && std::strstr(name, "N64") != nullptr && std::strstr(name, "Nintendo") != nullptr));
        }
        return known_n64;
    }

    // Something pressed or moved on this controller (not the slight drift of a stick at rest).
    bool pad_active(SDL_GameController* p) {
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
            if (SDL_GameControllerGetButton(p, (SDL_GameControllerButton)b)) return true;
        }
        for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX; a++) {
            if (std::abs((int)SDL_GameControllerGetAxis(p, (SDL_GameControllerAxis)a)) > 16000) return true;
        }
        return false;
    }

    // The controller in use: another one that is pressed or moved takes over.
    void follow_active_pad() {
        if (pads.size() < 2 || (pad != nullptr && pad_active(pad))) return;
        for (SDL_GameController* p : pads) {
            if (p != pad && pad_active(p)) {
                pad = p;
                fprintf(stdout, "Controller: now %s\n", SDL_GameControllerName(p));
                fflush(stdout);
                return;
            }
        }
    }

    float axis(SDL_GameControllerAxis a) {
        float v = SDL_GameControllerGetAxis(pad, a) / 32767.0f;
        return std::clamp(v, -1.0f, 1.0f);
    }

    float apply_deadzone(float v) {
        float mag = std::fabs(v);
        if (mag < stick_deadzone) {
            return 0.0f;
        }
        return std::copysign((mag - stick_deadzone) / (1.0f - stick_deadzone), v);
    }
}

void aidyn::input::handle_event(const SDL_Event& event) {
    std::lock_guard lock{ pad_mutex };
    switch (event.type) {
    case SDL_CONTROLLERDEVICEADDED:
        open_pads();
        break;
    case SDL_CONTROLLERDEVICEREMOVED:
        for (auto it = pads.begin(); it != pads.end(); ++it) {
            if (event.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(*it))) {
                if (*it == pad) pad = nullptr;
                SDL_GameControllerClose(*it);
                pads.erase(it);
                break;
            }
        }
        if (pad == nullptr && !pads.empty()) pad = pads.front();
        break;
    default:
        break;
    }
}

void aidyn::input::poll() {
    // Pads are opened from SDL's device-added events (and once at startup); scanning SDL's device list on every
    // controller poll from the game's input thread was needless, and raced SDL's own thread.
    std::lock_guard lock{ pad_mutex };
    if (!scanned) {
        scanned = true;
        open_pads();
    }
}

bool aidyn::input::get(int controller_num, uint16_t* buttons, float* x, float* y) {
    if (controller_num != 0) {
        return false;
    }

    uint16_t b = 0;
    float sx = 0.0f, sy = 0.0f, rx = 0.0f, ry = 0.0f;
    bool click = false;
    bool l3 = false;
    bool keyboard_ff = false;
    bool pad_b_now = false;
    uint16_t pad_c = 0;  // the N64 pad's C-left, C-right and Z (the pause menu uses them differently: below)

    {
        std::lock_guard lock{ pad_mutex };
        follow_active_pad();
        {
            int kind = 0;
            if (pad != nullptr) {
                const SDL_GameControllerType type = SDL_GameControllerGetType(pad);
                if (is_n64_pad(pad)) kind = 2;
                else if (type == SDL_CONTROLLER_TYPE_PS3 || type == SDL_CONTROLLER_TYPE_PS4 || type == SDL_CONTROLLER_TYPE_PS5) kind = 1;
            }
            pad_kind.store(kind, std::memory_order_relaxed);
        }
        if (pad != nullptr) {
            auto down = [&](SDL_GameControllerButton btn) { return SDL_GameControllerGetButton(pad, btn) != 0; };
            if (is_n64_pad(pad)) {
                // The N64 pad: every button is the N64 button of that name (the C buttons arrive as X, Y, Back and the right
                // trigger: see is_n64_pad). No right stick: the camera is R held with the stick, as the game has it; Capture
                // recentres it (the right stick's click on other pads) and Home turns fast-forward on and off (L3). In the pause
                // menu C-left and C-right turn the pages (the right stick's flicks) and Z is the next party member.
                if (down(SDL_CONTROLLER_BUTTON_A)) b |= A;
                if (down(SDL_CONTROLLER_BUTTON_B)) { b |= B; pad_b_now = true; }
                if (down(SDL_CONTROLLER_BUTTON_X)) b |= CL;
                if (down(SDL_CONTROLLER_BUTTON_Y)) b |= CU;
                if (down(SDL_CONTROLLER_BUTTON_BACK)) b |= CR;
                if (axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 0.3f) b |= CD;
                if (axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 0.3f) b |= Z;
                if (down(SDL_CONTROLLER_BUTTON_START)) b |= START;
                if (down(SDL_CONTROLLER_BUTTON_DPAD_UP)) b |= DU;
                if (down(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) b |= DD;
                if (down(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) b |= DL;
                if (down(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) b |= DR;
                if (down(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) b |= L;
                if (down(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) b |= R;
                click = down(SDL_CONTROLLER_BUTTON_MISC1);  // Capture: recentre the camera
                l3 = down(SDL_CONTROLLER_BUTTON_GUIDE);     // Home: fast-forward on / off
                sx = apply_deadzone(axis(SDL_CONTROLLER_AXIS_LEFTX));
                sy = -apply_deadzone(axis(SDL_CONTROLLER_AXIS_LEFTY));
                pad_c = b & (CL | CR | Z);
            } else {
            // Xbox-style pad -> N64. The right stick is the camera (src/game/patches.cpp), so the C buttons are on
            // face buttons and RT: X = C-down (Details; in combat, spells), Y = C-up (in combat, items and potions),
            // View = C-left and RT = C-right (next party member in the pause menu, where LT is C-left: set_menu_mode).
            if (down(SDL_CONTROLLER_BUTTON_A)) b |= A;
            if (down(SDL_CONTROLLER_BUTTON_B)) { b |= B; pad_b_now = true; }
            if (down(SDL_CONTROLLER_BUTTON_X)) b |= CD;
            if (down(SDL_CONTROLLER_BUTTON_Y)) b |= CU;
            if (down(SDL_CONTROLLER_BUTTON_BACK)) b |= CL;
            if (axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 0.3f) b |= CR;
            if (down(SDL_CONTROLLER_BUTTON_START)) b |= START;
            if (down(SDL_CONTROLLER_BUTTON_DPAD_UP)) b |= DU;
            if (down(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) b |= DD;
            if (down(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) b |= DL;
            if (down(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) b |= DR;
            if (down(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) b |= L;
            if (down(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) b |= R;
            if (axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 0.3f) b |= Z;
            click = down(SDL_CONTROLLER_BUTTON_RIGHTSTICK);  // recentre the camera
            l3 = down(SDL_CONTROLLER_BUTTON_LEFTSTICK);       // fast-forward on / off
            float cx = axis(SDL_CONTROLLER_AXIS_RIGHTX), cy = axis(SDL_CONTROLLER_AXIS_RIGHTY);
            sx = apply_deadzone(axis(SDL_CONTROLLER_AXIS_LEFTX));
            sy = -apply_deadzone(axis(SDL_CONTROLLER_AXIS_LEFTY));
            rx = apply_deadzone(cx);
            ry = -apply_deadzone(cy);
            }
        }
    }

    bool pad_used = b != 0 || std::fabs(sx) > 0.3f || std::fabs(sy) > 0.3f || std::fabs(rx) > 0.3f || std::fabs(ry) > 0.3f;
    bool keyboard_used = false;
    // Keyboard and mouse: whatever the Controls page has bound (src/main/controls.cpp; WASD, Z X C... by default).
    {
        using namespace aidyn::controls;
        static constexpr struct { Action action; uint16_t bit; } kButtons[] = {
            { kA, A }, { kB, B }, { kLT, Z }, { kMenu, START }, { kLB, L }, { kRB, R },
            { kY, CU }, { kX, CD }, { kView, CL }, { kRT, CR },
            { kDpadUp, DU }, { kDpadDown, DD }, { kDpadLeft, DL }, { kDpadRight, DR },
        };
        for (const auto& m : kButtons) {
            if (down(m.action)) { b |= m.bit; keyboard_used = true; }
        }
        if (down(kMoveRight)) { sx = 1.0f; keyboard_used = true; }
        if (down(kMoveLeft)) { sx = -1.0f; keyboard_used = true; }
        if (down(kMoveUp)) { sy = 1.0f; keyboard_used = true; }
        if (down(kMoveDown)) { sy = -1.0f; keyboard_used = true; }
        if (down(kCamRight)) { rx = 1.0f; keyboard_used = true; }
        if (down(kCamLeft)) { rx = -1.0f; keyboard_used = true; }
        if (down(kCamUp)) { ry = 1.0f; keyboard_used = true; }
        if (down(kCamDown)) { ry = -1.0f; keyboard_used = true; }
        if (down(kCamReset)) { click = true; keyboard_used = true; }
        keyboard_ff = down(kFastForward);
    }

    // Test aid for automated play-testing: AIDYN_PAD_FILE names a text file holding "<hex buttons> <x> <y> [<rx> <ry>]"
    // (N64 button bits as above, plus 0x10000 for R3, 0x20000 for L3 and 0x40000 for F2; sticks -1..1, the right stick optional). Read on every poll and
    // ORed in; absent or unreadable means nothing.
    static const char* pad_file = std::getenv("AIDYN_PAD_FILE");
    if (pad_file != nullptr) {
        std::ifstream f{ pad_file };
        unsigned fb = 0;
        float fx = 0.0f, fy = 0.0f, frx = 0.0f, fry = 0.0f;
        if (f >> std::hex >> fb >> std::dec >> fx >> fy) {
            b |= static_cast<uint16_t>(fb);
            pad_used = pad_used || fb != 0 || fx != 0.0f || fy != 0.0f;  // a pad's press: its button icons, not key caps
            click = click || (fb & 0x10000) != 0;
            l3 = l3 || (fb & 0x20000) != 0;
            static bool f2_was = false;  // 0x40000: F2 (redrawn art off / on)
            if ((fb & 0x40000) != 0 && !f2_was) {
                aidyn::toggle_redrawn_art();
            }
            f2_was = (fb & 0x40000) != 0;
            if (fx != 0.0f || fy != 0.0f) {
                sx = fx;
                sy = fy;
            }
            if ((f >> frx >> fry) && (frx != 0.0f || fry != 0.0f)) {
                rx = frx;
                ry = fry;
            }
        }
    }
    pad_b.store(pad_b_now, std::memory_order_relaxed);
    if (pad_used) {
        last_device.store(0, std::memory_order_relaxed);
    } else if (keyboard_used) {
        last_device.store(1, std::memory_order_relaxed);
    }
    right_x.store(rx, std::memory_order_relaxed);
    right_y.store(ry, std::memory_order_relaxed);
    right_click.store(click, std::memory_order_relaxed);
    // Fast-forward is a toggle from either: a new press of L3 or of the Fast-forward key (Tab) flips it.
    if ((l3 && !l3_was_down) || (keyboard_ff && !keyboard_ff_was_down)) {
        ff_toggled.store(!ff_toggled.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
    l3_was_down = l3;
    keyboard_ff_was_down = keyboard_ff;
    c_down.store((b & CD) != 0, std::memory_order_relaxed);
    c_up.store((b & CU) != 0, std::memory_order_relaxed);
    start.store((b & START) != 0, std::memory_order_relaxed);
    // In the field and in combat View shows or hides the controls card (src/game/patches.cpp, "Button prompts"), and in
    // the field LB quicksaves ("Quick and auto saves"; spitzdano, 2026-10-30: the other way round before); there neither
    // reaches the game (LB only turns the pause menu's pages; in combat it was a second End turn, View cycled targets).
    static bool view_was_down = false, lb_was_down = false;
    const bool view = (b & CL) != 0, lb = (b & L) != 0;
    const int mode = card_mode.load(std::memory_order_relaxed);
    const int dia = dialogue_state.load(std::memory_order_relaxed);  // a conversation up: Start skips it (below)
    if (mode != 0) {
        if (view && !view_was_down) {
            const bool shown = !card_visible();
            card_state.store(shown ? 1 : 0, std::memory_order_relaxed);
            aidyn::settings::save_controls_card(shown);
        }
        if (mode == 1 && dia == 0 && lb && !lb_was_down) {
            quicksave_pressed.store(true, std::memory_order_relaxed);
        }
        b &= ~(CL | L);
    }
    // In the field a tap of RB (N64 R: pressed and let go within 0.3 s, the left stick left alone) asks for a quick load
    // (#85; src/game/patches.cpp "Quick and auto saves" asks first). RB still reaches the game: held with the stick it is
    // the game's own camera, as before, and that never counts as a tap (a tap alone only held the camera for a moment).
    {
        static bool rb_was_down = false, rb_steered = false;
        static long long rb_down_ms = 0;
        const bool rb = (b & R) != 0;
        const long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (rb && !rb_was_down) {
            rb_down_ms = now_ms;
            rb_steered = false;
        }
        if (rb && (std::fabs(sx) > 0.3f || std::fabs(sy) > 0.3f)) rb_steered = true;
        if (!rb && rb_was_down && !rb_steered && now_ms - rb_down_ms < 300 && mode == 1 && dia == 0) {
            quickload_pressed.store(true, std::memory_order_relaxed);
        }
        rb_was_down = rb;
    }
    // The pause menu's own-drawn lists (src/game/patches.cpp, "Inventory page lists"): X (Details), Y (sort), the D-pad and the left stick's up
    // and down (the list), LB and RB (the tabs) are the port's: they never reach the game, each press (and a held up or down repeating) is
    // kept for aidyn::input::take_menu_keys.
    {
        static uint16_t prev = 0;
        static long long next_repeat[2] = { 0, 0 };
        const uint16_t kSwallow = (uint16_t)keys_mask.load(std::memory_order_relaxed);
        const long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (now_ms < keys_until_ms.load(std::memory_order_relaxed)) {
            uint16_t held = b & kSwallow;
            if ((kSwallow & DU) && sy > 0.6f) held |= DU;
            if ((kSwallow & DD) && sy < -0.6f) held |= DD;
            const uint16_t pressed = held & ~prev;
            uint32_t edges = pressed;
            const uint16_t repeaters[2] = { DU, DD };
            for (int k = 0; k < 2; k++) {
                if (!(held & repeaters[k])) continue;
                if (pressed & repeaters[k]) next_repeat[k] = now_ms + 380;
                else if (now_ms >= next_repeat[k]) { edges |= repeaters[k]; next_repeat[k] = now_ms + 85; }
            }
            key_edges.fetch_or(edges, std::memory_order_relaxed);
            b &= ~kSwallow;
            if ((kSwallow & (DU | DD)) && std::fabs(sy) > 0.6f) sy = 0.0f;  // the list moves by our own hand
            prev = held;
        } else {
            prev = (b & kSwallow);
        }
    }
    // The right stick turns the menu's pages (LB and RB did, and still do where they aren't the tabs): a flick left or right is L or R.
    if (menu_mode.load(std::memory_order_relaxed)) {
        b &= ~(L | R);  // LB and RB turn no pages (spitzdano, 2026-11-04: confusing beside the lists' tabs); the right stick does
        static bool flicked = false;
        static long long pulse_until = 0;
        static uint16_t pulse_bit = 0;
        const long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        // The N64 pad has no right stick: its C-left and C-right turn the pages (Z is the next party member, below).
        const bool right = rx > 0.7f || (pad_c & CR) != 0, left = rx < -0.7f || (pad_c & CL) != 0;
        if ((right || left) && !flicked) {
            flicked = true;
            if (now_ms < stick_keys_until_ms.load(std::memory_order_relaxed)) {  // the port's own list has it (a shop: Buy and Sell): an edge, no page turned
                key_edges.fetch_or(right ? 0x00040000u : 0x00020000u, std::memory_order_relaxed);
            } else {
                pulse_bit = right ? R : L;
                pulse_until = now_ms + 100;
            }
        } else if (!right && !left) {
            flicked = false;
        }
        if (now_ms < pulse_until) b |= pulse_bit;
    }
    {  // a button the port presses for the game (aidyn::input::press): D-left or D-right, to turn a trainer's lists as the game's own keys do
        const long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (now_ms < injected_until_ms.load(std::memory_order_relaxed)) b |= (uint16_t)injected_bits.load(std::memory_order_relaxed);
    }
    // In a conversation Start skips it (spitzdano: as Start skips the cinematics): A is pressed for the player, about
    // eight times a second, so every line goes by and everything the conversation does still happens (a flag, an item,
    // someone joining), until it offers answers (the player chooses: the skip ends) or it ends; Start again stops it.
    // The game side says which (set_dialogue, src/game/patches.cpp "Conversation hint"). There the game sees neither
    // Start (kept from it until let go, so one held past the conversation's end doesn't open the pause menu) nor View;
    // LB doesn't quicksave nor RB quick-load there (above: talking to someone in the field is still the field to the game).
    static bool start_was_down = false, start_swallowed = false;
    const bool start_now = (b & START) != 0;
    if (dia != 0 && mode != 2) {
        if (start_now && !start_was_down && dia == 1) {
            dialogue_skip.store(!dialogue_skip.load(std::memory_order_relaxed), std::memory_order_relaxed);
        }
        if (start_now) start_swallowed = true;
        b &= ~CL;
    }
    if (!start_now) start_swallowed = false;
    if (start_swallowed) {
        b &= ~START;
        start.store(false, std::memory_order_relaxed);
    }
    start_was_down = start_now;
    if (dia != 1) {
        dialogue_skip.store(false, std::memory_order_relaxed);
    }
    if (dialogue_skip.load(std::memory_order_relaxed)) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch()).count();
        if ((ms / 60) % 2 == 0) b |= A;  // 60 ms down, 60 up
    }
    view_was_down = view;
    lb_was_down = lb;
    // In the pause menu, a trainer and a shop LT (Z) is the previous party member (C-left, the game's), and View does
    // nothing (spitzdano: LT is the easier reach; the game gave Z the page turns L already has).
    if (menu_mode.load(std::memory_order_relaxed)) {
        if (pad_c != 0) {  // the N64 pad: C-left and C-right turned the pages (above) and don't reach the game; Z is the next party member (C-right)
            b &= ~(pad_c & (CL | CR | Z));
            if (pad_c & Z) b |= CR;
        }
        const bool lt = (b & Z) != 0;
        b &= ~(CL | Z);
        if (lt) b |= CL;
    }

    captured_buttons.store(b, std::memory_order_relaxed);
    captured_x.store(sx, std::memory_order_relaxed);
    captured_y.store(sy, std::memory_order_relaxed);
    if (capture.load(std::memory_order_relaxed)) {
        b = 0;
        sx = sy = 0.0f;
    }
    *buttons = b;
    *x = sx;
    *y = sy;
    return true;
}

void aidyn::input::set_menu_keys(uint32_t mask) {
    const bool active = mask != 0;
    keys_mask.store(mask, std::memory_order_relaxed);
    const long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    keys_until_ms.store(active ? now_ms + 250 : 0, std::memory_order_relaxed);
    if (!active) key_edges.store(0, std::memory_order_relaxed);
}

uint32_t aidyn::input::take_menu_keys() {
    return key_edges.exchange(0, std::memory_order_relaxed);
}

void aidyn::input::set_stick_keys(bool on) {
    const long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    stick_keys_until_ms.store(on ? now_ms + 250 : 0, std::memory_order_relaxed);
}

void aidyn::input::press(uint32_t bits) {
    const long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    injected_bits.store(bits, std::memory_order_relaxed);
    injected_until_ms.store(now_ms + 90, std::memory_order_relaxed);
}

void aidyn::input::set_menu_mode(bool on) {
    menu_mode.store(on, std::memory_order_relaxed);
}

void aidyn::input::set_dialogue(int state) {
    dialogue_state.store(state, std::memory_order_relaxed);
}

bool aidyn::input::dialogue_skipping() {
    return dialogue_skip.load(std::memory_order_relaxed);
}

void aidyn::input::set_card_mode(int mode) {
    card_mode.store(mode, std::memory_order_relaxed);
}

bool aidyn::input::quicksave_asked() {
    return quicksave_pressed.exchange(false, std::memory_order_relaxed);
}

bool aidyn::input::quickload_asked() {
    return quickload_pressed.exchange(false, std::memory_order_relaxed);
}

bool aidyn::input::keyboard_last() {
    static const bool forced = std::getenv("AIDYN_FORCE_KEYBOARD") != nullptr;  // a test aid: the pad file counts as a pad, so the key caps never showed in a test run
    if (forced) return true;
    const int d = last_device.load(std::memory_order_relaxed);
    if (d >= 0) return d == 1;
    std::lock_guard lock{ pad_mutex };
    return pad == nullptr;  // nothing pressed yet: the keyboard when there is no pad
}

aidyn::input::IconStyle aidyn::input::icon_style() {
    if (keyboard_last()) return IconStyle::Keys;
    static const std::string chosen = aidyn::settings::graphics().button_icons;
    if (chosen == "xbox") return IconStyle::Xbox;
    if (chosen == "playstation") return IconStyle::PlayStation;
    if (chosen == "nintendo64") return IconStyle::Nintendo64;
    switch (pad_kind.load(std::memory_order_relaxed)) {
    case 1: return IconStyle::PlayStation;
    case 2: return IconStyle::Nintendo64;
    default: return IconStyle::Xbox;
    }
}

bool aidyn::input::pad_b_held() {
    return pad_b.load(std::memory_order_relaxed);
}

bool aidyn::input::start_held() {
    return start.load(std::memory_order_relaxed);
}

bool aidyn::input::controls_card() {
    return card_visible();
}

void aidyn::input::right_stick(float* x, float* y) {
    *x = right_x.load(std::memory_order_relaxed);
    *y = right_y.load(std::memory_order_relaxed);
}

void aidyn::input::set_controls_card(bool shown) {
    card_state.store(shown ? 1 : 0, std::memory_order_relaxed);
    aidyn::settings::save_controls_card(shown);
}

void aidyn::input::set_capture(bool on) {
    capture.store(on, std::memory_order_relaxed);
}

void aidyn::input::captured(uint32_t* buttons, float* x, float* y) {
    *buttons = captured_buttons.load(std::memory_order_relaxed);
    *x = captured_x.load(std::memory_order_relaxed);
    *y = captured_y.load(std::memory_order_relaxed);
}

bool aidyn::input::c_down_held() {
    return c_down.load(std::memory_order_relaxed);
}

bool aidyn::input::c_up_held() {
    return c_up.load(std::memory_order_relaxed);
}

bool aidyn::input::fast_forward() {
    return ff_toggled.load(std::memory_order_relaxed);
}

bool aidyn::input::right_stick_click() {
    return right_click.load(std::memory_order_relaxed);
}

void aidyn::input::set_rumble(int controller_num, bool rumble) {
    std::lock_guard lock{ pad_mutex };
    if (controller_num == 0 && pad != nullptr) {
        SDL_GameControllerRumble(pad, rumble ? 0xFFFF : 0, rumble ? 0xFFFF : 0, rumble ? 0xFFFFFFFF : 0);
    }
}
