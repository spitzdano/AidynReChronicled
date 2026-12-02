// padprobe.cpp: what SDL2 makes of a game controller (for #82, the Nintendo Switch Online N64 pad).
//
//   tools/dev/padprobe.sh              guided: asks for each N64 button in turn and records what SDL reports for it
//   tools/dev/padprobe.sh --info       only lists the devices SDL sees (no button presses), then exits
//   tools/dev/padprobe.sh --live       prints every press as it happens (raw joystick events and SDL gamepad events)
//   tools/dev/padprobe.sh --device 1   the device at that SDL index (default: the first)
//
// The port reads pads through SDL's gamepad API (src/main/input.cpp: SDL_GameController...). So the questions are: does
// SDL treat the device as a gamepad at all (if not, the port ignores it), which gamepad type and mapping it gets, and
// what each physical button becomes: a raw joystick button / axis / hat number and an SDL gamepad button / axis name.
// The result is also written to padprobe-report.txt (PADPROBE_OUT sets the path). Nothing here touches the game.
#include <SDL2/SDL.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <conio.h>
#else
#include <poll.h>
#include <unistd.h>
#endif

namespace {
    FILE* report = nullptr;

    void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
    void say(const char* fmt, ...) {
        char buf[2048];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        fputs(buf, stdout);
        fflush(stdout);
        if (report) { fputs(buf, report); fflush(report); }
    }

    using Clock = std::chrono::steady_clock;
    long ms_since(Clock::time_point t) { return (long)std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t).count(); }

    bool enter_pressed() {  // Enter on the terminal: skip the step
#ifdef _WIN32
        if (_kbhit()) { int c = _getch(); return c == '\r' || c == '\n'; }
        return false;
#else
        pollfd p{ 0, POLLIN, 0 };
        if (poll(&p, 1, 0) > 0 && (p.revents & POLLIN)) {
            char buf[64];
            return read(0, buf, sizeof(buf)) > 0;
        }
        return false;
#endif
    }

    const char* type_name(SDL_GameControllerType t) {
        switch (t) {
        case SDL_CONTROLLER_TYPE_XBOX360: return "Xbox 360";
        case SDL_CONTROLLER_TYPE_XBOXONE: return "Xbox One";
        case SDL_CONTROLLER_TYPE_PS3: return "PS3";
        case SDL_CONTROLLER_TYPE_PS4: return "PS4";
        case SDL_CONTROLLER_TYPE_PS5: return "PS5";
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO: return "Nintendo Switch Pro";
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT: return "Nintendo Switch Joy-Con (left)";
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: return "Nintendo Switch Joy-Con (right)";
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return "Nintendo Switch Joy-Con (pair)";
        case SDL_CONTROLLER_TYPE_VIRTUAL: return "virtual";
        case SDL_CONTROLLER_TYPE_AMAZON_LUNA: return "Amazon Luna";
        case SDL_CONTROLLER_TYPE_GOOGLE_STADIA: return "Google Stadia";
        case SDL_CONTROLLER_TYPE_NVIDIA_SHIELD: return "NVIDIA Shield";
        default: return "unknown / generic";
        }
    }

    const char* joy_type_name(SDL_JoystickType t) {
        switch (t) {
        case SDL_JOYSTICK_TYPE_GAMECONTROLLER: return "game controller";
        case SDL_JOYSTICK_TYPE_WHEEL: return "wheel";
        case SDL_JOYSTICK_TYPE_ARCADE_STICK: return "arcade stick";
        case SDL_JOYSTICK_TYPE_FLIGHT_STICK: return "flight stick";
        case SDL_JOYSTICK_TYPE_DANCE_PAD: return "dance pad";
        case SDL_JOYSTICK_TYPE_GUITAR: return "guitar";
        case SDL_JOYSTICK_TYPE_DRUM_KIT: return "drum kit";
        case SDL_JOYSTICK_TYPE_ARCADE_PAD: return "arcade pad";
        case SDL_JOYSTICK_TYPE_THROTTLE: return "throttle";
        default: return "unknown";
        }
    }

    const char* power_name(SDL_JoystickPowerLevel p) {
        switch (p) {
        case SDL_JOYSTICK_POWER_WIRED: return "wired";
        case SDL_JOYSTICK_POWER_EMPTY: return "battery (empty)";
        case SDL_JOYSTICK_POWER_LOW: return "battery (low)";
        case SDL_JOYSTICK_POWER_MEDIUM: return "battery (medium)";
        case SDL_JOYSTICK_POWER_FULL: return "battery (full)";
        case SDL_JOYSTICK_POWER_MAX: return "battery (max)";
        default: return "unknown";
        }
    }

    std::string guid_string(SDL_JoystickGUID g) {
        char s[64];
        SDL_JoystickGetGUIDString(g, s, sizeof(s));
        return s;
    }

    // What a control reports while it is held: names such as "joy button 3", "joy hat 0 UP", "joy axis 4 +",
    // "pad button a", "pad axis lefttrigger +". Only the moment it goes active counts (releases and jitter don't).
    struct Probe {
        SDL_Joystick* joy = nullptr;
        SDL_GameController* pad = nullptr;
        std::vector<int> joy_rest;
        std::vector<int> pad_rest;
        std::map<std::string, bool> active;
        std::map<int, int> hat_last;

        void calibrate() {
            joy_rest.assign(SDL_JoystickNumAxes(joy), 0);
            for (int i = 0; i < (int)joy_rest.size(); i++) joy_rest[i] = SDL_JoystickGetAxis(joy, i);
            pad_rest.assign(SDL_CONTROLLER_AXIS_MAX, 0);
            if (pad) for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX; a++) pad_rest[a] = SDL_GameControllerGetAxis(pad, (SDL_GameControllerAxis)a);
            active.clear();
            hat_last.clear();
        }

        void axis(const std::string& prefix, int value, int rest, std::vector<std::string>& out) {
            int d = value - rest;
            bool plus = d > 16000, minus = d < -16000;
            bool& ap = active[prefix + " +"];
            bool& am = active[prefix + " -"];
            if (plus && !ap) out.push_back(prefix + " +");
            if (minus && !am) out.push_back(prefix + " -");
            ap = plus;
            am = minus;
        }

        // The controls an event turned on (empty for anything else).
        std::vector<std::string> events(const SDL_Event& e) {
            std::vector<std::string> out;
            char b[96];
            switch (e.type) {
            case SDL_JOYBUTTONDOWN:
                if (e.jbutton.which == SDL_JoystickInstanceID(joy)) { snprintf(b, sizeof(b), "joy button %d", e.jbutton.button); out.push_back(b); }
                break;
            case SDL_JOYHATMOTION:
                if (e.jhat.which == SDL_JoystickInstanceID(joy)) {
                    int now = e.jhat.value, was = hat_last[e.jhat.hat];
                    static const std::pair<int, const char*> dirs[] = { { SDL_HAT_UP, "UP" }, { SDL_HAT_RIGHT, "RIGHT" }, { SDL_HAT_DOWN, "DOWN" }, { SDL_HAT_LEFT, "LEFT" } };
                    for (auto& [bit, name] : dirs) {
                        if ((now & bit) && !(was & bit)) { snprintf(b, sizeof(b), "joy hat %d %s", e.jhat.hat, name); out.push_back(b); }
                    }
                    hat_last[e.jhat.hat] = now;
                }
                break;
            case SDL_JOYAXISMOTION:
                if (e.jaxis.which == SDL_JoystickInstanceID(joy) && e.jaxis.axis < joy_rest.size()) {
                    snprintf(b, sizeof(b), "joy axis %d", e.jaxis.axis);
                    axis(b, e.jaxis.value, joy_rest[e.jaxis.axis], out);
                }
                break;
            case SDL_CONTROLLERBUTTONDOWN:
                if (pad && e.cbutton.which == SDL_JoystickInstanceID(joy)) {
                    snprintf(b, sizeof(b), "pad button %s", SDL_GameControllerGetStringForButton((SDL_GameControllerButton)e.cbutton.button));
                    out.push_back(b);
                }
                break;
            case SDL_CONTROLLERAXISMOTION:
                if (pad && e.caxis.which == SDL_JoystickInstanceID(joy) && e.caxis.axis < pad_rest.size()) {
                    snprintf(b, sizeof(b), "pad axis %s", SDL_GameControllerGetStringForAxis((SDL_GameControllerAxis)e.caxis.axis));
                    axis(b, e.caxis.value, pad_rest[e.caxis.axis], out);
                }
                break;
            default:
                break;
            }
            return out;
        }
    };

    struct Step { const char* name; const char* ask; bool optional; };
    const Step kSteps[] = {
        { "A", "Press the A button and let go", false },
        { "B", "Press the B button and let go", false },
        { "Z", "Press Z (the trigger under the grip) and let go", false },
        { "L", "Press L (the left shoulder button) and let go", false },
        { "R", "Press R (the right shoulder button) and let go", false },
        { "Start", "Press START and let go", false },
        { "D-pad Up", "Press the D-pad UP and let go", false },
        { "D-pad Down", "Press the D-pad DOWN and let go", false },
        { "D-pad Left", "Press the D-pad LEFT and let go", false },
        { "D-pad Right", "Press the D-pad RIGHT and let go", false },
        { "C-Up", "Press C-UP (the yellow button) and let go", false },
        { "C-Down", "Press C-DOWN and let go", false },
        { "C-Left", "Press C-LEFT and let go", false },
        { "C-Right", "Press C-RIGHT and let go", false },
        { "Stick Left", "Push the analogue stick fully LEFT and let it go", false },
        { "Stick Right", "Push the analogue stick fully RIGHT and let it go", false },
        { "Stick Up", "Push the analogue stick fully UP and let it go", false },
        { "Stick Down", "Push the analogue stick fully DOWN and let it go", false },
        { "Home", "Press the HOME button, if it has one (Enter skips)", true },
        { "Capture", "Press the CAPTURE button, if it has one (Enter skips)", true },
    };

    // Scripted presses for PADPROBE_SELFTEST=1: a virtual joystick standing in for a pad, so the probe's own event
    // handling can be tested without hardware. Buttons 0..13 for the first fourteen steps, hat for the D-pad, axes for the stick.
    void selftest_driver(SDL_Joystick* joy) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        auto press = [&](auto set, auto clear) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            set();
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            clear();
            std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        };
        for (int b : { 0, 1, 7, 4, 5, 6 }) press([&] { SDL_JoystickSetVirtualButton(joy, b, 1); }, [&] { SDL_JoystickSetVirtualButton(joy, b, 0); });
        for (int h : { SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT }) press([&] { SDL_JoystickSetVirtualHat(joy, 0, h); }, [&] { SDL_JoystickSetVirtualHat(joy, 0, SDL_HAT_CENTERED); });
        for (int b : { 3, 2, 8, 9 }) press([&] { SDL_JoystickSetVirtualButton(joy, b, 1); }, [&] { SDL_JoystickSetVirtualButton(joy, b, 0); });
        for (auto [axis, v] : { std::pair{ 0, -32767 }, { 0, 32767 }, { 1, -32767 }, { 1, 32767 } })
            press([&, axis = axis, v = v] { SDL_JoystickSetVirtualAxis(joy, axis, v); }, [&, axis = axis] { SDL_JoystickSetVirtualAxis(joy, axis, 0); });
        // Home: skipped by the probe's Enter; Capture: never pressed (times out).
    }
}

int main(int argc, char** argv) {
    bool live = false, info_only = false;
    int want = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--live")) live = true;
        else if (!strcmp(argv[i], "--info")) info_only = true;
        else if (!strcmp(argv[i], "--device") && i + 1 < argc) want = atoi(argv[++i]);
        else { fprintf(stderr, "usage: padprobe [--info] [--live] [--device N]\n"); return 2; }
    }
    const bool selftest = std::getenv("PADPROBE_SELFTEST") != nullptr;
    const char* out_path = std::getenv("PADPROBE_OUT");
    report = fopen(out_path ? out_path : "padprobe-report.txt", "w");

    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");  // a terminal program has no window to focus
    if (SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_version cv, lv;
    SDL_VERSION(&cv);
    SDL_GetVersion(&lv);
    say("padprobe: SDL %d.%d.%d (built against %d.%d.%d), platform %s\n", lv.major, lv.minor, lv.patch, cv.major, cv.minor, cv.patch, SDL_GetPlatform());
    for (const char* hint : { SDL_HINT_JOYSTICK_HIDAPI, SDL_HINT_JOYSTICK_HIDAPI_SWITCH, SDL_HINT_JOYSTICK_HIDAPI_JOY_CONS, SDL_HINT_GAMECONTROLLERCONFIG }) {
        const char* v = SDL_GetHint(hint);
        say("  hint %s = %s\n", hint, v ? (hint == std::string(SDL_HINT_GAMECONTROLLERCONFIG) ? "(set)" : v) : "(default)");
    }

    SDL_JoystickID virtual_id = -1;
    SDL_Joystick* virtual_joy = nullptr;
    std::thread driver;
    if (selftest) {
        virtual_id = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, 6, 14, 1);
        say("selftest: virtual joystick attached (id %d)\n", virtual_id);
    }

    // Wait for a controller.
    auto waited = Clock::now();
    int shown = 0;
    while (SDL_NumJoysticks() == 0) {
        SDL_PumpEvents();
        SDL_Delay(200);
        if (ms_since(waited) > shown * 3000L) {
            say("no controller found: connect or wake the pad (Ctrl-C quits)...\n");
            shown++;
        }
    }
    SDL_Delay(300);
    SDL_PumpEvents();

    int n = SDL_NumJoysticks();
    say("\n%d device(s) SDL sees:\n", n);
    for (int i = 0; i < n; i++) {
        SDL_JoystickGUID g = SDL_JoystickGetDeviceGUID(i);
        bool is_pad = SDL_IsGameController(i) == SDL_TRUE;
        say("  [%d] \"%s\"\n      guid %s  vendor 0x%04x  product 0x%04x  version 0x%04x\n      joystick type: %s   SDL gamepad: %s",
            i, SDL_JoystickNameForIndex(i), guid_string(g).c_str(), SDL_JoystickGetDeviceVendor(i), SDL_JoystickGetDeviceProduct(i),
            SDL_JoystickGetDeviceProductVersion(i), joy_type_name(SDL_JoystickGetDeviceType(i)), is_pad ? "YES" : "NO (the port would ignore it)");
        if (is_pad) say(" (type: %s)", type_name(SDL_GameControllerTypeForIndex(i)));
        say("\n");
        if (const char* path = SDL_JoystickPathForIndex(i)) say("      path %s\n", path);
        if (char* m = SDL_GameControllerMappingForDeviceIndex(i)) { say("      mapping: %s\n", m); SDL_free(m); }
    }

    if (info_only) { say("\n(--info: no button test)\n"); SDL_Quit(); return 0; }
    int index = want >= 0 ? want : 0;
    if (want < 0 && selftest) index = 0;
    if (index >= n) { say("no device %d\n", index); return 1; }
    Probe probe;
    probe.joy = SDL_JoystickOpen(index);
    if (!probe.joy) { say("SDL_JoystickOpen: %s\n", SDL_GetError()); return 1; }
    if (SDL_IsGameController(index)) probe.pad = SDL_GameControllerOpen(index);
    say("\nusing [%d] \"%s\": %d axes, %d buttons, %d hats, %d balls, power: %s%s\n", index, SDL_JoystickName(probe.joy),
        SDL_JoystickNumAxes(probe.joy), SDL_JoystickNumButtons(probe.joy), SDL_JoystickNumHats(probe.joy), SDL_JoystickNumBalls(probe.joy),
        power_name(SDL_JoystickCurrentPowerLevel(probe.joy)), probe.pad ? "" : "; NOT a gamepad: only raw joystick events below");
    if (probe.pad) {
        std::string found;
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++)
            if (SDL_GameControllerHasButton(probe.pad, (SDL_GameControllerButton)b)) found += std::string(" ") + SDL_GameControllerGetStringForButton((SDL_GameControllerButton)b);
        say("  gamepad buttons SDL maps:%s\n  gamepad axes SDL maps:", found.c_str());
        for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX; a++)
            if (SDL_GameControllerHasAxis(probe.pad, (SDL_GameControllerAxis)a)) say(" %s", SDL_GameControllerGetStringForAxis((SDL_GameControllerAxis)a));
        say("\n");
    }
    if (selftest) { virtual_joy = probe.joy; driver = std::thread(selftest_driver, virtual_joy); }

    // Settle, then take the resting position of every axis.
    for (auto t = Clock::now(); ms_since(t) < 700;) { SDL_Event e; SDL_WaitEventTimeout(&e, 50); }
    probe.calibrate();

    if (live) {
        say("\nlive: press anything (Ctrl-C quits)\n");
        for (;;) {
            SDL_Event e;
            if (!SDL_WaitEventTimeout(&e, 100)) continue;
            for (const auto& s : probe.events(e)) say("  %s\n", s.c_str());
        }
    }

    say("\nguided: do each step, then wait for the next. Hands off the stick between steps. Enter skips a step.\n");
    struct Result { std::string name; std::vector<std::string> joy, pad; };
    std::vector<Result> results;
    int step_no = 0;
    const int total = (int)(sizeof(kSteps) / sizeof(kSteps[0]));
    for (const Step& st : kSteps) {
        step_no++;
        say("\n[%d/%d] %s: %s\n", step_no, total, st.name, st.ask);
        for (auto t = Clock::now(); ms_since(t) < 300;) { SDL_Event e; if (SDL_WaitEventTimeout(&e, 30)) probe.events(e); }
        Result r{ st.name, {}, {} };
        auto start = Clock::now(), last = start;
        bool any = false;
        while (true) {
            SDL_Event e;
            if (SDL_WaitEventTimeout(&e, 40)) {
                for (const auto& s : probe.events(e)) {
                    auto& list = s.rfind("pad ", 0) == 0 ? r.pad : r.joy;
                    bool dup = false;
                    for (const auto& x : list) dup = dup || x == s;
                    if (!dup) { list.push_back(s); say("    %s\n", s.c_str()); }
                    any = true;
                    last = Clock::now();
                }
            }
            if (enter_pressed()) { say("    (skipped)\n"); break; }
            if (any && ms_since(last) > 800) break;
            if (!any && ms_since(start) > (selftest ? 4000 : 15000)) { say("    (nothing seen)\n"); break; }
        }
        results.push_back(std::move(r));
    }

    say("\n==== summary: %s ====\n", SDL_JoystickName(probe.joy));
    say("%-12s | %-34s | %s\n", "N64 button", "raw joystick", "SDL gamepad");
    for (const auto& r : results) {
        auto join = [](const std::vector<std::string>& v, size_t cut) {
            std::string s;
            for (const auto& x : v) s += (s.empty() ? "" : ", ") + x.substr(cut);
            return s.empty() ? std::string("-") : s;
        };
        say("%-12s | %-34s | %s\n", r.name.c_str(), join(r.joy, 4).c_str(), join(r.pad, 4).c_str());
    }
    say("\nreport written to %s\n", out_path ? out_path : "padprobe-report.txt");
    if (driver.joinable()) driver.join();
    if (probe.pad) SDL_GameControllerClose(probe.pad); else SDL_JoystickClose(probe.joy);
    if (virtual_id >= 0) SDL_JoystickDetachVirtual(virtual_id);
    SDL_Quit();
    return 0;
}
