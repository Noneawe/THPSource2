// THPSource2.exe: the player's front door to OpenTony (docs/LAUNCHER.md). It finds or imports the game's files (an installed game, the disc, or a
// disc image), has opentony.exe unpack them once, keeps the settings (PARTYMOD's partymod.ini schema) and the game's own key and pad bindings, both in the one
// file Config\THPSource2.ini, and starts opentony.exe (in Build\) with them. opentony.exe keeps doing what it did: the first-run reads, the run logs, the hang
// watchdog. The install folder's layout is src/launcher/layout.hpp.
//
// UI: SDL3 and Dear ImGui (SDL_Renderer backend). The settings model is ported from PARTYMOD's configurator (MIT licence; THIRD_PARTY_NOTICES.md).
//
// The launcher sits in the install folder with SDL3.dll in Build\ beside the other programs: SDL3.dll is delay-loaded (-Wl,--delayload=SDL3.dll), and main()
// points the DLL search at Build\ before the first SDL call. That is why SDL_MAIN_HANDLED: SDL_main.h's WinMain would call SDL3.dll before main runs.
#include "launcher/layout.hpp"
#include "launcher/music_library.hpp"
#include "launcher/scores.hpp"
#include "launcher/stats.hpp"
#include "launcher/split_rounds.hpp"

#include "bindings.hpp"
#include "game_files.hpp"
#include "ini.hpp"
#include "platform.hpp"
#include "png.hpp"
#include "settings.hpp"
#include "trick_sets.hpp"
#include "true_colour.hpp"
#include "update_task.hpp"
#include "upscale_command.hpp"
#include "upscale_setup.hpp"
#include "upscale_task.hpp"

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <atomic>
#include <cfloat>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <vector>

namespace fs = std::filesystem;
using namespace thpsource2;

namespace {

constexpr const char* kTitle = "THPSource2";
// the pages the launcher sends the player to, all under kRepoUrl (tests/test_launcher.py checks that): the bug report form (.github/ISSUE_TEMPLATE/bug.md) and
// the newest release. The update notice opens the second and never an address that came over the network (core/update_check.hpp)
#ifndef _WIN32
// the Linux build: the Linux fork's releases ("<upstream version>-linux.<build>", core/update_check.hpp) and its issues
constexpr const char* kVersion = "v0.9.0-linux.1";
constexpr const char* kRepoUrl = "https://github.com/ellisgl/THPSource2";
constexpr const char* kIssueUrl = "https://github.com/ellisgl/THPSource2/issues/new?template=bug.md";
constexpr const char* kLatestReleaseUrl = "https://github.com/ellisgl/THPSource2/releases/latest";
#else
constexpr const char* kVersion = "v0.9.0";
constexpr const char* kRepoUrl = "https://github.com/afcurtis/THPSource2";
constexpr const char* kIssueUrl = "https://github.com/afcurtis/THPSource2/issues/new?template=bug.md";
constexpr const char* kLatestReleaseUrl = "https://github.com/afcurtis/THPSource2/releases/latest";
#endif

// the text colours that differ between the dark and the light theme (set_theme_colours)
ImVec4 kGood = ImVec4(0.45f, 0.85f, 0.45f, 1.0f);
ImVec4 kBad = ImVec4(1.0f, 0.45f, 0.40f, 1.0f);
ImVec4 kNote = ImVec4(0.95f, 0.78f, 0.35f, 1.0f);
ImVec4 kDim = ImVec4(0.62f, 0.64f, 0.68f, 1.0f);
const ImVec4 kAccent = ImVec4(0.89f, 0.40f, 0.09f, 1.0f);   // the icon's orange
const ImVec4 kAccentHover = ImVec4(0.96f, 0.50f, 0.16f, 1.0f);
const ImVec4 kAccentActive = ImVec4(0.78f, 0.33f, 0.06f, 1.0f);
const ImVec4 kGo = ImVec4(0.18f, 0.52f, 0.25f, 1.0f);   // the Quick Start button and its page's start buttons
const ImVec4 kGoHover = ImVec4(0.23f, 0.62f, 0.31f, 1.0f);
const ImVec4 kGoActive = ImVec4(0.14f, 0.43f, 0.20f, 1.0f);
const ImVec4 kSplit = ImVec4(0.84f, 0.45f, 0.13f, 1.0f);   // the home page's Together section: Split Screen in a warm orange, set apart from the quick starts' green
const ImVec4 kSplitHover = ImVec4(0.92f, 0.53f, 0.19f, 1.0f);
const ImVec4 kSplitActive = ImVec4(0.72f, 0.37f, 0.10f, 1.0f);
const ImVec4 kCareer = ImVec4(0.18f, 0.42f, 0.62f, 1.0f);   // the home page's Career button: steel blue, beside the quick starts' green
const ImVec4 kCareerHover = ImVec4(0.23f, 0.50f, 0.72f, 1.0f);
const ImVec4 kCareerActive = ImVec4(0.14f, 0.34f, 0.52f, 1.0f);
// gold: the dot on the High Scores button after a new best, and the Last run card
const ImVec4 kGold = ImVec4(0.93f, 0.72f, 0.14f, 1.0f);
const ImVec4 kGoldHover = ImVec4(0.98f, 0.80f, 0.26f, 1.0f);
const ImVec4 kGoldActive = ImVec4(0.80f, 0.60f, 0.08f, 1.0f);
const ImVec4 kGoldText = ImVec4(0.10f, 0.07f, 0.01f, 1.0f);

// The headings' font (Segoe UI Semibold, when the system has it)
ImFont* g_heading_font = nullptr;

void dim_wrapped(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

bool operator==(const Bindings& a, const Bindings& b) {
    return a.keys == b.keys && a.pad == b.pad;
}

std::string settings_text(const Settings& s) {
    IniFile ini;
    write_settings(ini, s);
    return ini.text();
}

// ---------------------------------------------------------------- background work

struct Task {
    enum class Kind { None, Import, Prepare, Play, Upscale };
    Kind kind = Kind::None;
    std::thread thread;
    std::mutex mutex;
    std::vector<std::string> log;
    std::atomic<bool> running{false};
    std::atomic<bool> finished{false};
    std::atomic<bool> game_started{false};
    ImportProgress progress;
    UpscaleProgress upscale;   // Kind::Upscale (upscale_task.hpp)
    bool ok = false;           // set by the worker before `finished`
    std::string error;
    long exit_code = 0;

    void add(const std::string& line) {
        std::lock_guard<std::mutex> lock(mutex);
        log.push_back(line);
        if (log.size() > 4000) {
            log.erase(log.begin(), log.begin() + 1000);
        }
    }
    std::vector<std::string> lines() {
        std::lock_guard<std::mutex> lock(mutex);
        return log;
    }
};

// ---------------------------------------------------------------- dialogs (SDL calls back on any thread)

enum class Pick { None, GameFolder, DiscImage, Destination };

struct DialogSlot {
    std::mutex mutex;
    Pick purpose = Pick::None;
    std::string path;
    bool ready = false;
};
DialogSlot g_dialog;

void SDLCALL on_dialog(void* userdata, const char* const* files, int) {
    std::lock_guard<std::mutex> lock(g_dialog.mutex);
    g_dialog.purpose = static_cast<Pick>(reinterpret_cast<std::intptr_t>(userdata));
    g_dialog.path = files != nullptr && files[0] != nullptr ? files[0] : "";
    g_dialog.ready = true;
}

// ---------------------------------------------------------------- the app

struct Capture {
    bool active = false;
    bool pad = false;
    std::size_t action = 0;
    std::size_t slot = 0;
    std::string message;
    int hotkey = -1;                // >= 0: the capture is for that hotkey of the Hotkeys tab (a key with its modifiers, or a combination of controller buttons)
    bool player_two = false;        // the key is for player two's second key set (Controls > Player 2), not the game's [KEYBOARD]
    std::uint32_t pad_mask = 0;     // a combination being pressed: every button seen
    std::uint32_t pad_held = 0;     // and those still down; the combination is taken when the last one comes up
};

bool is_modifier_scancode(SDL_Scancode code) {
    return code == SDL_SCANCODE_LCTRL || code == SDL_SCANCODE_RCTRL || code == SDL_SCANCODE_LALT || code == SDL_SCANCODE_RALT || code == SDL_SCANCODE_LSHIFT ||
           code == SDL_SCANCODE_RSHIFT;
}

void apply_theme(bool light);
// Console mode led by a controller: tooltips are not shown on hover but the focused item's is the hint bar's help line (App::tooltip)
bool g_pad_help = false;
std::string g_focused_tip;
void style_ui(float scale);   // the sizes and the dark colours, at a scale (below)   // the colours of the dark or the light theme (below)

class App {
public:
    SDL_Window* window = nullptr;
    bool quit = false;
    std::string page;   // --page: the tab (or "setup") shown first; the screenshot mode of the tests uses it
    std::string controls_page;   // the Controls tab's page to show first (gamepad, keyboard, hotkeys)
    bool play_requested = false;   // --play: start the game at once with the saved settings (a desktop shortcut that skips the launcher's page)
    float scale = 1.0f;            // every size in the layout is multiplied by it: the display's content scale, or Console mode's (rescale)
    float dpi_scale = 1.0f;        // the display's content scale
    float font_px = 18.0f;         // the text's size before the scale (15 with ImGui's own font, when Segoe UI is missing)
    bool console = false;          // Console mode: full screen, sized for the screen's height, led by a controller (docs/LAUNCHER.md, "Console mode")
    bool console_screenshot = false;   // --page console: Console mode's sizes in the window as it is (a --screenshot), never full screen and not remembered
    SDL_Texture* logo = nullptr;   // the header's picture (resource 2), or none
    bool update_check_allowed = true;   // false for --no-update-check and a --screenshot: the launcher makes no web request
    std::string running_version = kVersion;   // the version the update check compares with: --pretend-version sets another, to test an update (docs/LAUNCHER.md, "Updates")
    bool update_now = false;            // --update-now: install a newer release at once, no clicks (a test of the whole update)

    void init(const fs::path& install_dir) {
        where = opentony::layout::Layout{install_dir};
        config = IniFile::load(where.ini());
        settings = read_settings(config);
        if (!config.get("Launcher", "StatsUnits").has_value()) {
            settings.stats_imperial = region_uses_imperial();   // never picked: the region's units (written once the player changes any setting)
        }
        if (config.get_int("Launcher", "SettingsVersion", 0) < 2 && upscaled_set_usable()) {
            settings.upscaled_textures = true;   // a new settings file is Enhanced, which uses the upscaled textures when they have been made
        }
        saved_settings = settings;
        trick_sets = read_trick_sets(IniFile::load(trick_sets_file()));
        saved_trick_sets = trick_sets;
        presets = read_presets(IniFile::load(presets_file()));
        refresh_display_modes();
        if (!settings.game_dir.empty()) {
            load_game(path_from_utf8(settings.game_dir));
        } else if (check_game_folder(where.game(), where.unpacked(), false).usable()) {
            load_game(where.game());   // the files the setup imported (Data\Game)
        }
        screen = check.usable() && page != "setup" ? Screen::Main : Screen::Setup;
        destination = utf8_of(where.game());
        last_run = last_session_line(where.sessions());
        if (update_check_allowed) {
            std::error_code ec;
            update_failed_notice = fs::exists(UpdateInstall::staging(where.root) / "failed.txt", ec);
            if (!update_failed_notice) {
                UpdateInstall::discard(where.root);   // what a finished update, a cancelled one or a crash left behind
            }
        }
        if ((settings.check_updates || update_now) && update_check_allowed) {
            start_update_check();
        }
    }

    // Console mode on or off: the window full screen (borderless, the desktop's size) or as it was, and the sizes for it. `remember`: [Launcher] ConsoleMode
    // is written (autosave), so the launcher opens in the mode it was left in
    void set_console(bool on, bool remember = true) {
        console = on;
        focus_home = on;
        if (!console_screenshot) {
            SDL_SetWindowFullscreen(window, on);
        }
        if (remember && !console_screenshot) {
            settings.console_mode = on;
        }
        rescale();
    }
    // Which device the player is using: the controller (its buttons, a stick or trigger pushed well over) or the keyboard and mouse
    void note_input(const SDL_Event& event) {
        switch (event.type) {
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            pad_input = true;
            if (SDL_Gamepad* pad = SDL_GetGamepadFromID(event.gbutton.which)) {
                pad_type = SDL_GetGamepadType(pad);
            }
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (event.gaxis.value > 16000 || event.gaxis.value < -16000) {
                pad_input = true;
            }
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_WHEEL:
            pad_input = false;
            break;
        case SDL_EVENT_MOUSE_MOTION:   // a nudge of the mouse is not taking it up
            if (std::fabs(event.motion.xrel) + std::fabs(event.motion.yrel) > 3.0f) {
                pad_input = false;
            }
            break;
        default:
            break;
        }
    }
    bool opens_in_console() const { return settings.console_mode || settings.start_in_console; }
    // the window left full screen by other means (Windows' keys, a display change): back to the desktop's look, remembered
    void window_left_fullscreen() {
        if (console && !console_screenshot) {
            set_console(false);
        }
    }
    // the window is back after the game: full screen again in Console mode
    void window_shown_again() {
        if (console && !console_screenshot) {
            SDL_SetWindowFullscreen(window, true);
        }
    }

    // The layout's scale: the display's content scale, or in Console mode the screen's height over 720 lines (1080p 1.5, 4K 3), so the page reads from a sofa
    // as it does from a desk. The style is made again at the new scale and the text drawn at its size (Dear ImGui 1.92 renders the glyphs at any size)
    void rescale() {
        float wanted = dpi_scale;
        if (console) {
            int w = 0, h = 0;
            SDL_GetWindowSize(window, &w, &h);
            if (!console_screenshot) {   // the display's height: the window may not have its full-screen size yet
                if (const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(window)); mode != nullptr && mode->h > 0) {
                    h = mode->h;
                }
            }
            wanted = std::max(dpi_scale, static_cast<float>(h) / 720.0f);
        }
        if (wanted == scale && styled) {
            return;
        }
        styled = true;
        scale = wanted;
        ImGui::GetStyle() = ImGuiStyle();
        style_ui(scale);
        apply_theme(theme_light);
        ImGui::GetStyle().FontSizeBase = font_px * scale;
        ImGui::GetStyle()._NextFrameFontSizeBase = font_px * scale;   // set mid-frame, the size is taken at the next frame (as Dear ImGui's own style editor does)
    }

    void shutdown() {
        if (screen == Screen::Main && (settings_dirty() || bindings_dirty() || tricks_dirty())) {
            save();   // a box still being typed in when the window closed
        }
        task.progress.cancel = true;
        task.upscale.cancel = true;   // the census stops its runs, the pipeline its batch
        if (task.thread.joinable()) {
            task.thread.join();   // an import stops at the cancel; the launcher cannot be closed while the game runs (its window is hidden then)
        }
    }

    // A hotkey's key (with the modifiers held) or controller combination. Escape cancels either; a modifier alone is not a key; the buttons are taken when the last one is released
    bool hotkey_capture_event(const SDL_Event& event) {
        HotkeyBinding& binding = settings.hotkeys[static_cast<std::size_t>(capture.hotkey)];
        if (!capture.pad) {
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                if (event.key.scancode == SDL_SCANCODE_ESCAPE) {
                    capture.active = false;
                } else if (!is_modifier_scancode(event.key.scancode)) {
                    const std::uint8_t code = key_code_from_scancode(event.key.scancode);
                    if (code == 0) {
                        capture.message = std::string(SDL_GetScancodeName(event.key.scancode)) + " can't be bound. Choose another key.";
                    } else {
                        binding.key = code;
                        binding.mods = ((event.key.mod & SDL_KMOD_CTRL) != 0 ? kHotkeyCtrl : 0u) | ((event.key.mod & SDL_KMOD_ALT) != 0 ? kHotkeyAlt : 0u) |
                                       ((event.key.mod & SDL_KMOD_SHIFT) != 0 ? kHotkeyShift : 0u);
                        capture.active = false;
                    }
                }
                return true;
            }
            return event.type == SDL_EVENT_KEY_UP || event.type == SDL_EVENT_TEXT_INPUT;
        }
        int bit = -1;
        bool down = false;
        if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
            bit = event.gbutton.button >= 0 && event.gbutton.button < 15 ? event.gbutton.button : -1;   // SDL3's numbering is the standalone's (OtHalGamepadButton)
            down = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        } else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
            bit = event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? 15 : 16;
            if (event.gaxis.value > 20000) {
                down = true;
            } else if (event.gaxis.value < 8000) {
                down = false;
            } else {
                return true;
            }
        } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_ESCAPE) {
            capture.active = false;
            return true;
        }
        if (bit >= 0) {
            if (down) {
                capture.pad_mask |= 1u << bit;
                capture.pad_held |= 1u << bit;
            } else {
                capture.pad_held &= ~(1u << bit);
                if (capture.pad_held == 0 && capture.pad_mask != 0) {
                    binding.pad = capture.pad_mask;
                    capture.active = false;
                    nav_back_at = SDL_GetTicks() + 400;
                }
            }
            return true;
        }
        return event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION;
    }

    // events the binding capture takes before ImGui sees them; true when consumed
    bool capture_event(const SDL_Event& event) {
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            SDL_OpenGamepad(event.gdevice.which);
            return false;
        }
        if (!capture.active) {
            return false;
        }
        if (capture.hotkey >= 0) {
            return hotkey_capture_event(event);
        }
        if (!capture.pad && capture.player_two && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
            const std::uint8_t code = key_code_from_scancode(event.key.scancode);
            if (code == 0) {
                capture.message = std::string(SDL_GetScancodeName(event.key.scancode)) + " can't be bound. Choose another key.";
                return true;
            }
            assign_player_two_key(capture.action, capture.slot, code);
            capture.active = false;
            return true;
        }
        if (!capture.pad && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
            const std::uint8_t code = key_code_from_scancode(event.key.scancode);
            if (code == 0 || !tables || !key_bindable(*tables, code)) {
                capture.message = std::string(SDL_GetScancodeName(event.key.scancode)) + " can't be bound. Choose another key.";
                return true;
            }
            assign_key(bindings, capture.action, capture.slot, code);
            capture.active = false;
            return true;
        }
        if (!capture.pad && (event.type == SDL_EVENT_KEY_UP || event.type == SDL_EVENT_TEXT_INPUT)) {
            return true;
        }
        if (capture.pad) {
            int button = -2;
            if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                button = pad_button_from_sdl(event.gbutton.button);
                if (button == -1) {
                    capture.message = "The d-pad is reserved for movement. Choose another button.";
                    return true;
                }
            } else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && event.gaxis.value > 20000) {
                if (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
                    button = 6;
                } else if (event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
                    button = 7;
                }
            } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_ESCAPE) {
                capture.active = false;
                return true;
            }
            if (button >= 0) {
                assign_pad(bindings, capture.action, button);
                capture.active = false;
                nav_back_at = SDL_GetTicks() + 400;   // the button that bound is still held: the menu waits before it reads the pad again
                return true;
            }
            return event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP;
        }
        return false;
    }

    void frame() {
        const bool light_now = settings.theme == Theme::Light || (settings.theme == Theme::System && system_theme_light());
        if (light_now != theme_light) {
            theme_light = light_now;
            apply_theme(theme_light);
        }
        poll_dialog();
        poll_task();
        console_keys();
        if (console) {
            rescale();   // the window's height may have changed (a screenshot's --size, a display change)
        }
        g_pad_help = console && pad_input;
        g_focused_tip.clear();
        const bool hide_cursor = console && pad_input && !console_screenshot;   // the pointer hides while a controller is used, and comes back with the mouse
        if (hide_cursor != cursor_hidden) {
            cursor_hidden = hide_cursor;
            hide_cursor ? SDL_HideCursor() : SDL_ShowCursor();
        }
        if (view != View::Home) {
            initials_edit = -1;
        }
        pad_actions();
        home_nav_fallback();
        if (play_requested && screen == Screen::Main && !task.running) {
            play_requested = false;
            start_play();
        }
        ImGuiIO& io = ImGui::GetIO();
        if ((capture.active && capture.pad) || initials_edit >= 0) {   // the initials' letters take the D-pad and the stick while one is being changed
            io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
        } else if (SDL_GetTicks() >= nav_back_at) {
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        }
        if (initials_edit >= 0) {   // and the arrow keys
            io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        } else {
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        }
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::Begin("##root", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
        // the content is one column, at most kMaxContentWidth wide and centred: on a large window the form is not left behind in a corner (a child, not a wider window
        // padding, so that the rules ImGui draws across a tab bar and a separator stay inside it)
        const float available = ImGui::GetContentRegionAvail().x;
        const float column = std::min(available, px(kMaxContentWidth));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (available - column) * 0.5f);
        ImGui::BeginChild("##column", ImVec2(column, 0), ImGuiChildFlags_NavFlattened,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
        header();
        if (screen == Screen::Setup) {
            setup_screen();
        } else {
            main_screen();
        }
        task_popup();
        if (screen != Screen::Setup) {
            upscale_popup();
        }
        capture_popup();
        ImGui::EndChild();
        ImGui::End();
        autosave();
    }

    static constexpr float kMaxContentWidth = 1180.0f;   // the widest the page's column grows (before the display's scale)

    bool light() const { return theme_light; }

    // The controller's shortcuts on the main screen (also in the desktop window: the launcher has controller support either way): B back to the home page (in
    // Console mode, on the home page, the quit question), Y the High Scores, Start the settings (again: back), LB and RB the settings' tab or the High Scores'
    // board, LT and RT the home page's level. Not while a binding is being taken, a list or a box is open, or a letter of the initials is being changed
    void pad_actions() {
        if (screen != Screen::Main || capture.active || initials_edit >= 0 || ImGui::IsAnyItemActive() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
            return;
        }
        const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
        if (pressed(ImGuiKey_GamepadFaceRight) || (console && view == View::Home && pressed(ImGuiKey_Escape))) {
            if (view != View::Home) {
                go_home();
            } else if (console) {
                quit_request = true;
            }
        }
        if (pressed(ImGuiKey_GamepadFaceUp) && view != View::Scores) {
            open_scores();
        }
        if (pressed(ImGuiKey_GamepadStart)) {
            if (view == View::Settings) {
                go_home();
            } else {
                view = View::Settings;
            }
        }
        const int step = (ImGui::IsKeyPressed(ImGuiKey_GamepadR1) ? 1 : 0) - (ImGui::IsKeyPressed(ImGuiKey_GamepadL1) ? 1 : 0);
        if (step != 0 && view == View::Settings) {
            settings_tab_request = (settings_tab + step + kSettingsTabs) % kSettingsTabs;
        } else if (step != 0 && view == View::Scores) {
            board_kind = (board_kind + step + 4) % 4;
            board_level = kAllLevels;
        }
        const int level_step = (ImGui::IsKeyPressed(ImGuiKey_GamepadR2) ? 1 : 0) - (ImGui::IsKeyPressed(ImGuiKey_GamepadL2) ? 1 : 0);
        if (level_step != 0 && view == View::Home && !settings.shuffle_level) {
            const int count = static_cast<int>(kLevelNames.size());
            settings.quick_level = (settings.quick_level + level_step + count) % count;
        }
    }

    // Console mode's switch: F11 or Alt+Enter, or the controller's View (Back) button held a second; not while a binding is being taken or a box typed in
    void console_keys() {
        ImGuiIO& io = ImGui::GetIO();
        if (capture.active) {
            back_hold_done = true;   // a View press that was bound is not also the switch
            return;
        }
        if (!io.WantTextInput && (ImGui::IsKeyPressed(ImGuiKey_F11, false) || (io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_Enter, false)))) {
            set_console(!console);
        }
        if (!ImGui::IsKeyDown(ImGuiKey_GamepadBack)) {
            back_hold_done = false;
            back_down_at = 0;
        } else if (back_down_at == 0) {
            back_down_at = SDL_GetTicks();
        } else if (!back_hold_done && SDL_GetTicks() - back_down_at >= 1000) {
            back_hold_done = true;
            set_console(!console);
        }
    }
    void update_tick() { auto_update_step(); }   // once a frame, on every screen (--update-now)
    bool game_running() const { return task.kind == Task::Kind::Play && task.running && task.game_started; }

private:
    enum class Screen { Setup, Main };
    // what the main screen shows under the header. Home is the Quick Start page, the launcher's main menu: the player and the level on the left, the ways to
    // start (Career first) on the right. The others are pages with a way back to it: the settings' tabs (the header's cog), the High Scores and the Stats (the
    // header's buttons) and the trick sets' editor (the Tricks row's Edit Tricks)
    enum class View { Home, Settings, Scores, Stats, Tricks, Split };
    View view = View::Home;
    bool styled = false;          // rescale has made the style once
    bool pad_input = false;       // the last input was the controller's (not a key or the mouse): the hint bar shows its buttons, Console mode hides the pointer
    bool cursor_hidden = false;
    SDL_GamepadType pad_type = SDL_GAMEPAD_TYPE_STANDARD;   // the last controller used: its buttons' labels (Xbox letters, PlayStation shapes, Nintendo letters)
    int initials_edit = -1;       // Console mode's initials: the letter being changed (0..2), -1 none
    int initials_edit_frame = -1; // the frame the change began (its own press does not end it)
    int last_mode = -1;           // the way to start last used: -1 Career, 0..3 the quick starts, kLastModeSplit the Split Screen (Console mode focuses it on the home page)
    static constexpr int kLastModeSplit = 4;
    bool focus_home = false;      // focus last_mode's button at the next home page
    static constexpr int kSettingsTabs = 7;   // Display, Graphics, Audio, Controls, Gameplay, System, Advanced
    int settings_tab = 0;         // the settings' tab shown, and one to show (the bumpers), once
    int settings_tab_request = -1;
    bool quit_request = false;
    // the home page's two columns for the controller and the arrow keys: where each row's control and each way to start sit, which has the focus, and a jump
    // across when the menu's own move finds nothing that way (home_nav_fallback). Side 0 is the left column's rows (0 initials, 1 skater, 2 style, 3 tricks,
    // 4 level, 5 time, 6 weather, 7 the Last run card), side 1 the right's (0 Career, 1..4 the quick starts, 5 and 6 the speed run's pair)
    static constexpr int kNavSpots = 9;   // side 1's 8: the Together section's Split Screen tile
    struct HomeNav {
        int side = -1;
        int index = -1;
        bool edge = false;   // the focused item is the one nearest the other column
        std::array<std::array<float, kNavSpots>, 2> y{};
    };
    HomeNav nav_now;
    int nav_row = -1;   // the left row being drawn, -1 off the home page's form
    int jump_side = -1, jump_index = -1;
    int pending_side = -1, pending_index = -1, pending_frame = 0;
    float pending_y = 0.0f;    // open the "Quit THPSource2?" question (Console mode, B or Esc on the home page)
    bool back_hold_done = false;
    Uint64 back_down_at = 0;      // when the View button went down (0 up)  // the controller's View (Back) button held a second toggled Console mode: not again until it is let go
    bool speed_run_open = false;   // the Goals Speed Run was clicked: its two ways to start show under the buttons
    // the home page's Last run card: the runs the session that just ended wrote (records or not), shown until dismissed or the next start
    bool last_card = false;
    std::vector<opentony::scores::Record> last_card_runs;
    std::vector<opentony::scores::Record> last_card_bests;   // which of them are now the best on their level
    std::string last_card_played;                            // "played 3 min 12 s", from the run's sessions.txt line
    std::vector<opentony::splitrounds::Round> last_card_rounds;   // a Split Screen's rounds (Saves\\splitscreen.txt, split_rounds.hpp), the card's lines then
    // the form helpers' widths, narrowed for the home page's left column (0: the settings pages' own)
    float form_label = 0.0f;
    float form_control = 0.0f;
    // after the game returns with a new best: a gold dot on the header's High Scores button until the page is opened (the Last run card has the detail)
    bool score_dot = false;
    int banner_kind = 0;        // the board the button opens while the dot is there: board_kind
    bool banner_cash = false;   // and board_cash
    // the header's icon and title return to the settings: where they were last drawn (the hover is read a frame late), and whether the pointer is on them
    ImVec2 header_home_min = ImVec2(0, 0);
    ImVec2 header_home_max = ImVec2(0, 0);
    bool theme_light = false;   // the theme drawn now (settings.theme is applied at the start of a frame)

    // The operating system's light or dark setting, for Theme: System; asked about twice a second (a change of it is noticed then), dark when the system cannot say
    bool system_theme_light() {
        const Uint64 now = SDL_GetTicks();
        if (now - system_theme_at >= 500 || system_theme_at == 0) {
            system_theme_at = now;
            system_light = SDL_GetSystemTheme() == SDL_SYSTEM_THEME_LIGHT;
        }
        return system_light;
    }
    Uint64 system_theme_at = 0;
    bool system_light = false;

    opentony::layout::Layout where;
    IniFile config;
    Settings settings;
    Settings saved_settings;
    Screen screen = Screen::Setup;

    fs::path game_dir;
    GameCheck check;
    std::optional<RetailTables> tables;
    std::string tables_error;
    Bindings bindings;
    Bindings saved_bindings;
    std::vector<std::string> binding_problems;

    std::vector<std::pair<int, int>> display_modes;
    bool custom_resolution = false;

    // the Quick Start's trick sets (core/trick_sets.hpp): Config\TrickSets.ini as edited and as last saved, and the catalog of the game's TRICKS.BIN (unpacked by
    // the first start: until then it is tried again every few seconds)
    std::vector<TrickSet> trick_sets;
    std::vector<TrickSet> saved_trick_sets;
    // the person's own presets (Config\Presets.ini, core/settings.hpp), written the moment one is saved or deleted; the footer's Save as... name box and its error
    std::vector<CustomPreset> presets;
    char preset_name_edit[kPresetNameMax + 1] = {};
    std::string preset_name_error;
    std::string preset_delete_name;   // the preset the Delete dialog is about
    std::optional<TrickCatalog> trick_catalog;
    std::string trick_catalog_error;
    Uint64 trick_catalog_tried = 0;
    int trick_page_request = -1;   // the Edit Tricks tab to select (--page specials), once
    int trick_start_skater = 0;    // Edit Tricks' "Start from" skater
    char trick_filter[64] = {};    // the open trick list's search
    char trick_name_edit[48] = {}; // the Rename box
    std::string trick_name_error;

    // setup
    std::optional<ImportPlan> plan;
    std::string destination;
    std::string setup_message;
    bool setup_message_bad = false;

    Task task;
    Capture capture;
    Uint64 nav_back_at = 0;
    std::string status;
    bool status_bad = false;
    std::string last_run;
    // the High Scores page (the header's button): the score file as last read, what it shows, and how many runs it had before the last PLAY (the runs after are marked new)
    opentony::scores::File board;
    // the Stats page (docs/LAUNCHER.md, "Stats"): Saves\stats.tsv as last read (when the page opens and when the game returns)
    opentony::stats::File stat_file;
    bool stat_loaded = false;
    int stats_sub = 0;              // its sub-page (kStatsPages, the Levels first): back to the Levels grid each time the page is opened (open_stats)
    int stats_level = -1;           // the Levels sub-page's open level (-1 the grid of every level), the Skaters' open skater
    int stats_skater = -1;
    bool board_loaded = false;
    static constexpr int kAllLevels = -1;   // board_level: the best run of each level, best first
    static constexpr std::size_t kBoardRows = 10;   // a level's table: its top 10 (the file keeps every run); All levels shows each level's best
    int board_kind = 0;   // 0 Scores, 1 Speed Runs, 2 Competitions, 3 Combos (board_index)
    bool board_cash = false;   // the speed runs shown: false every goal, true 100%
    int board_level = kAllLevels;
    std::size_t board_before_play = static_cast<std::size_t>(-1);
    // the upscaled textures' panel (Graphics > Upscale textures...)
    bool upscale_panel = false;
    int upscale_scale = upscale_setup::chosen_options().scale;
    upscale_setup::State upscale_state_cached;
    bool upscale_state_valid = false;
    struct Crash {   // the crash panel (note_crash)
        bool active = false;
        std::string verdict, reason, message;
        bool message_bad = false;
        bool debug = false;          // the run was a debug-mode one: the panel keeps its manual zip and the run's folder; off, the zip is made at once
        char description[2048] = {};   // what the player says they were doing; goes into the zip as what_happened.txt
        fs::path folder, zip;
    } crash;
    std::shared_ptr<UpdateCheck> update;   // the update notice's request (start_update_check): none until one has been made
    std::shared_ptr<UpdateInstall> install;   // the download of a newer release (start_update_install): none until the player asks for it
    bool update_failed_notice = false;     // the updater script of the last run left Data\Update\failed.txt: the notice says so until it is dismissed
    std::string update_apply_error;        // the updater script could not be started

    // ------------------------------------------------------------ state

    void refresh_display_modes() {
        display_modes.clear();
        int count = 0;
        SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), &count);
        for (int k = 0; modes != nullptr && k < count; ++k) {
            const std::pair<int, int> size = {modes[k]->w, modes[k]->h};
            if (size.first >= 640 && size.second >= 480 && std::find(display_modes.begin(), display_modes.end(), size) == display_modes.end()) {
                display_modes.push_back(size);
            }
        }
        SDL_free(modes);
        std::sort(display_modes.begin(), display_modes.end());
        const std::pair<int, int> current = {settings.resolution_x, settings.resolution_y};
        custom_resolution = settings.resolution_x != 0 && std::find(display_modes.begin(), display_modes.end(), current) == display_modes.end();
    }

    void load_game(const fs::path& folder) {
        game_dir = folder;
        trick_catalog.reset();   // read again from the new files when a page needs it
        trick_catalog_tried = 0;
        check = check_game_folder(folder, where.unpacked());
        tables = load_retail_tables(folder, where.static_image(), tables_error);
        binding_problems.clear();
        if (tables) {
            bindings = read_bindings(IniFile::load(where.ini()), *tables, &binding_problems);   // the game's [KEYBOARD] and [JOYPAD], in the same file as the settings
        } else {
            bindings = Bindings{};
        }
        saved_bindings = bindings;
    }

    bool settings_dirty() const { return settings_text(settings) != settings_text(saved_settings); }
    bool bindings_dirty() const { return tables && !(bindings == saved_bindings); }
    bool tricks_dirty() const { return trick_sets != saved_trick_sets; }
    fs::path trick_sets_file() const { return where.config() / "TrickSets.ini"; }
    fs::path presets_file() const { return where.config() / "Presets.ini"; }

    // The catalog of the game's tricks, or null while the game files are not unpacked (read again every few seconds until they are)
    const TrickCatalog* tricks_catalog() {
        const Uint64 now = SDL_GetTicks();
        if (!trick_catalog && (trick_catalog_tried == 0 || now - trick_catalog_tried > 3000)) {
            trick_catalog_tried = std::max<Uint64>(now, 1);
            trick_catalog = TrickCatalog::load(where.package_data() / "data" / "TRICKS.BIN", trick_catalog_error);
        }
        return trick_catalog ? &*trick_catalog : nullptr;
    }

    TrickSet* trick_set_named(const std::string& name) {
        for (TrickSet& set : trick_sets) {
            if (!name.empty() && equal_nocase(set.name, name)) {
                return &set;
            }
        }
        return nullptr;
    }

    std::string unused_trick_set_name(std::string base) {
        base = trim(base.substr(0, 34));
        std::string name = base;
        for (int n = 2; trick_set_named(name) != nullptr; ++n) {
            name = base + " " + std::to_string(n);
        }
        return name;
    }

    std::vector<Conflict> conflicts() const { return tables ? find_conflicts(bindings, *tables) : std::vector<Conflict>{}; }

    bool save_config() {
        std::error_code ec;
        fs::create_directories(where.config(), ec);
        if (!config.save(where.ini())) {
            set_status("Cannot write " + utf8_of(where.ini()), true);
            return false;
        }
        return true;
    }

    static constexpr const char* kBindingsWait = "Resolve the conflicts to save your bindings.";

    // Writes what changed: the settings, the trick sets, and the bindings unless two of them conflict (those wait until the conflict is fixed). There is no Save
    // button: autosave() calls this as soon as a change is made, and PLAY and the upscaler call it first with `always` (the settings file is written even unchanged)
    bool save(bool always = false) {
        const bool bindings_ready = bindings_dirty() && conflicts().empty();
        if (always || settings_dirty() || bindings_ready) {
            config = IniFile::load(where.ini());   // keep whatever else the file holds: the game's own sections, the player's comments
            write_settings(config, settings);
            if (bindings_ready) {
                write_bindings(config, bindings, *tables);   // the game's [KEYBOARD] and [JOYPAD], in the same file
            }
            if (!save_config()) {
                saved_settings = settings;   // not tried again every frame: the next change (or PLAY) tries again
                return false;
            }
            saved_settings = settings;
            if (bindings_ready) {
                saved_bindings = bindings;
                binding_problems.clear();
            }
        }
        if (tricks_dirty()) {
            if (!write_trick_sets(trick_sets).save(trick_sets_file())) {
                set_status("Cannot write " + utf8_of(trick_sets_file()), true);
                saved_trick_sets = trick_sets;   // not tried again every frame: the next change tries again
                return false;
            }
            saved_trick_sets = trick_sets;
        }
        if (bindings_dirty()) {
            set_status(kBindingsWait, true);
            return false;
        }
        if (status == kBindingsWait) {
            set_status("", false);
        }
        return true;
    }

    // Once a frame: a change is written when it is finished (not while a slider is dragged or a box is typed in, nor while a binding is being captured)
    void autosave() {
        if (screen != Screen::Main || ImGui::IsAnyItemActive() || capture.active) {
            return;
        }
        if (settings_dirty() || bindings_dirty() || tricks_dirty()) {
            save();
        }
    }

    bool write_presets_file() {
        std::error_code ec;
        fs::create_directories(where.config(), ec);
        if (!write_presets(presets).save(presets_file())) {
            set_status("Cannot write " + utf8_of(presets_file()), true);
            return false;
        }
        return true;
    }

    void set_status(const std::string& text, bool bad) {
        status = text;
        status_bad = bad;
    }

    // ------------------------------------------------------------ dialogs and tasks

    void open_dialog(Pick purpose) {
        void* userdata = reinterpret_cast<void*>(static_cast<std::intptr_t>(purpose));
        const std::string start = !game_dir.empty() ? utf8_of(game_dir) : utf8_of(where.root);
        if (purpose == Pick::DiscImage) {
            static const SDL_DialogFileFilter filters[] = {{"Disc images (*.iso, *.bin, *.img)", "iso;bin;img"}, {"All files", "*"}};
            SDL_ShowOpenFileDialog(on_dialog, userdata, window, filters, 2, start.c_str(), false);
        } else {
            SDL_ShowOpenFolderDialog(on_dialog, userdata, window, start.c_str(), false);
        }
    }

    void poll_dialog() {
        Pick purpose;
        std::string path;
        {
            std::lock_guard<std::mutex> lock(g_dialog.mutex);
            if (!g_dialog.ready) {
                return;
            }
            g_dialog.ready = false;
            purpose = g_dialog.purpose;
            path = g_dialog.path;
        }
        if (path.empty()) {
            return;   // cancelled
        }
        const fs::path chosen = path_from_utf8(path);
        switch (purpose) {
        case Pick::GameFolder: {
            const GameCheck found = check_game_folder(chosen, where.unpacked());
            if (found.usable()) {
                use_game_folder(chosen);
            } else if ((!found.exe.empty() && !found.exe_supported() && found.build != GameBuild::Original2000Protected) || !plan_import(chosen).error.empty()) {
                // (the original 2000 disc's protected THawk2.exe: the folder is imported, so that only the executable is left to replace)
                show_setup_message(utf8_of(chosen) + ": " + found.summary(), true);
            } else {
                prepare_import(chosen);   // a disc layout picked as a game folder: import it
            }
            break;
        }
        case Pick::DiscImage:
            prepare_import(chosen);
            break;
        case Pick::Destination:
            destination = path;
            break;
        case Pick::None:
            break;
        }
    }

    void show_setup_message(const std::string& text, bool bad) {
        setup_message = text;
        setup_message_bad = bad;
    }

    void prepare_import(const fs::path& source) {
        ImportPlan p = plan_import(source);
        if (!p.error.empty()) {
            plan.reset();
            show_setup_message(p.error, true);
            return;
        }
        show_setup_message("", false);
        plan = std::move(p);
    }

    // what [Launcher] GameDir keeps: nothing for the default Data\Game (so a moved install folder still finds its files), else the folder the player chose
    std::string stored_game_dir(const fs::path& folder) const {
        std::error_code ec;
        return fs::equivalent(folder, where.game(), ec) ? std::string() : utf8_of(folder);
    }

    void use_game_folder(const fs::path& folder) {
        settings.game_dir = stored_game_dir(folder);
        load_game(folder);
        save_settings_only();
        if (!check.prepared) {
            start_prepare(false);
        } else {
            screen = Screen::Main;
        }
    }

    void save_settings_only() {
        config = IniFile::load(where.ini());
        Settings to_save = saved_settings;
        to_save.game_dir = settings.game_dir;
        write_settings(config, to_save);
        save_config();
        saved_settings.game_dir = settings.game_dir;
    }

    fs::path opentony_exe() const { return where.build() / opentony::layout::program_file("opentony"); }

    bool begin_task(Task::Kind kind) {
        if (task.running) {
            return false;
        }
        if (task.thread.joinable()) {
            task.thread.join();
        }
        {
            std::lock_guard<std::mutex> lock(task.mutex);
            task.log.clear();
        }
        task.kind = kind;
        task.ok = false;
        task.error.clear();
        task.exit_code = 0;
        task.finished = false;
        task.game_started = false;
        task.progress.cancel = false;
        task.progress.done = 0;
        task.progress.total = 0;
        task.running = true;
        return true;
    }

    // opentony.exe --prepare: the static data of THawk2.exe and the unpacked ALL.PKR (once)
    static bool run_prepare(Task& task, const fs::path& exe, const fs::path& root, const fs::path& game, bool force) {
        std::error_code ec;
        if (!fs::is_regular_file(exe, ec)) {
            task.error = "opentony.exe is missing from " + utf8_of(exe.parent_path());
            return false;
        }
        task.add("Preparing game data (first launch only, about 200 MB)...");
        std::vector<std::string> arguments = {"--root", utf8_of(root), "--game-dir", utf8_of(game), "--prepare"};
        if (force) {
            arguments.push_back("--force");
        }
        std::string error;
        const long code = run_process(exe, arguments, game, {}, [&task](const std::string& line) { task.add(line); }, {}, error);
        if (code != 0) {
            task.error = code == -1 ? error : "opentony.exe --prepare stopped with exit code " + std::to_string(code);
            return false;
        }
        return true;
    }

    void start_import() {
        if (!plan || !begin_task(Task::Kind::Import)) {
            return;
        }
        const ImportPlan p = *plan;
        const fs::path target = path_from_utf8(destination);
        const fs::path exe = opentony_exe();
        const fs::path root = where.root;
        task.thread = std::thread([this, p, target, exe, root] {
            task.add("Copying " + std::to_string(p.items.size()) + " files from " + utf8_of(p.source) + " to " + utf8_of(target) + "...");
            std::string error;
            bool ok = run_import(p, target, task.progress, error);
            if (!ok) {
                task.error = error;
            } else {
                task.add("Copied.");
                ok = run_prepare(task, exe, root, target, false);
            }
            task.ok = ok;
            task.running = false;
            task.finished = true;
        });
    }

    void start_prepare(bool force) {
        if (!begin_task(Task::Kind::Prepare)) {
            return;
        }
        const fs::path game = game_dir;
        const fs::path exe = opentony_exe();
        const fs::path root = where.root;
        task.thread = std::thread([this, game, exe, root, force] {
            task.ok = run_prepare(task, exe, root, game, force);
            task.running = false;
            task.finished = true;
        });
    }

    // quick: -1 the game as usual (the PLAY button), 0 straight into a free skate, 1 a single session, 2 a goals speed run, 3 a competition (the Quick Start page's buttons)
    // quick: -1 Career, 0..3 a Quick Start button; split: the Split Screen page's Start (a quick play of its own: quick is -1)
    void start_play(int quick = -1, bool split = false) {
        if (!save(true) || !begin_task(Task::Kind::Play)) {
            return;
        }
        const fs::path exe = opentony_exe();
        const fs::path game = game_dir;
        std::vector<std::string> arguments = {"--root", utf8_of(where.root), "--game-dir", utf8_of(game)};
        if (settings.play_movies) {
            arguments.push_back("--movies");
        }
        board_before_play = opentony::scores::load(where.scores()).records.size();   // the runs after these are this session's (the High Scores page marks them)
        score_dot = false;
        speed_run_open = false;
        last_card = false;
        last_mode = split ? kLastModeSplit : quick;
        Settings launch = settings;   // the quick start is for this launch only: it is neither saved nor set by PLAY
        launch.quick_start = quick >= 0;
        launch.split_start = split;
        if (split) {   // the page's Shuffle boxes: picked again at every Start (Retry in the game keeps them)
            std::string picked;
            if (launch.split_shuffle_level) {
                launch.split_level = static_cast<int>((std::random_device{}() ^ static_cast<std::uint32_t>(SDL_GetTicksNS())) % kLevelNames.size());
                picked = kLevelNames[static_cast<std::size_t>(launch.split_level)];
            }
            shuffle_split_screen(launch, std::random_device{}() ^ static_cast<std::uint32_t>(SDL_GetTicksNS() >> 7));
            if (launch.split_shuffle_time_of_day) {
                picked += (picked.empty() ? "" : ", ") + std::string(kTimeOfDayNames[static_cast<std::size_t>(launch.split_time_of_day)]);
            }
            if (launch.split_shuffle_weather) {
                picked += (picked.empty() ? "" : ", ") + std::string(kWeatherNames[static_cast<std::size_t>(launch.split_weather)]);
            }
            if (!picked.empty()) {
                shuffled_last = "Split Screen: " + picked;
            }
        }
        if (quick >= 0) {   // the Shuffle boxes pick again for every Quick Start button (a restart in the game keeps the run's picks: the launcher is not asked)
            shuffle_quick_start(launch, std::random_device{}() ^ static_cast<std::uint32_t>(SDL_GetTicksNS()));
            shuffled_last = shuffle_summary(launch);
        }
        launch.quick_mode = quick >= 0 ? quick : launch.quick_mode;
        if (console && launch.window_mode() != WindowMode::Fullscreen) {   // Console mode plays full screen at the desktop's size (this launch only; Display keeps its own)
            launch.set_window_mode(WindowMode::Fullscreen);
            launch.resolution_x = 0;
            launch.resolution_y = 0;
        }
        launch.quick_tricks.clear();   // the trick set's block, for a quick start only (OT_QUICK_TRICKS)
        launch.split_tricks.clear();
        if (const TrickSet* set = trick_set_named(settings.quick_trick_set); quick >= 0 && set != nullptr && tricks_catalog() != nullptr) {
            launch.quick_tricks = trick_block_hex(trick_catalog->block(*set));
        }
        if (split && tricks_catalog() != nullptr) {   // a Split Screen: player one's set through the quick start's variable, player two's in OT_SPLIT_SCREEN
            if (const TrickSet* one = trick_set_named(settings.split_players[0].trick_set); one != nullptr) {
                launch.quick_tricks = trick_block_hex(trick_catalog->block(*one));
            }
            if (const TrickSet* two = trick_set_named(settings.split_players[1].trick_set); two != nullptr) {
                launch.split_tricks = trick_block_hex(trick_catalog->block(*two));
            }
        }
        const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
        std::error_code pack_ec;
        const bool pack = fs::is_regular_file(where.upscaled() / "stamp.txt", pack_ec);   // a set the pipeline made
        std::error_code colour_ec;
        const bool colour = true_colour_usable(launch) && fs::is_directory(where.package_data() / "newtex", colour_ec);   // made below when it is missing or old
        auto environment = launch_environment(launch, utf8_of(where.screenshots()), desktop != nullptr ? desktop->h : 0, utf8_of(music_root()),
                                              utf8_of(where.scores()), pack ? utf8_of(where.upscaled()) : std::string(),
                                              colour ? utf8_of(where.true_colour()) : std::string(), utf8_of(where.config() / "Atmosphere" / "lit_textures.txt"),
                                              utf8_of(where.stats()));
        {   // a Split Screen's rounds go to a file of their own, emptied now (every other launch sets the variable empty, so nothing leaks into the next run)
            std::error_code rounds_ec;
            if (split) {
                fs::remove(where.split_rounds(), rounds_ec);
            }
            environment.emplace_back("OT_SPLIT_RESULT", split ? utf8_of(where.split_rounds()) : std::string());
        }
        const fs::path colour_source = colour ? where.package_data() : fs::path();
        const fs::path colour_out = where.true_colour();
        if (const char* given = std::getenv("OT_TEXTURE_PACK"); given != nullptr && *given != '\0') {
            for (auto& [name, value] : environment) {   // a pack named where the launcher was started (the test .cmd files) wins over the setting
                if (name == "OT_TEXTURE_PACK") {
                    value = given;
                }
            }
        }
        task.thread = std::thread([this, exe, game, arguments, environment, colour_source, colour_out] {
            std::error_code ec;
            if (!colour_source.empty() && !true_colour::is_current(colour_source, colour_out)) {
                // seconds, once: the unpacked bitmaps again in all 24 bits (a new import or a new version makes it again)
                task.add("Preparing true-colour textures...");
                const true_colour::Result made = true_colour::build(colour_source, colour_out);
                task.add("True-colour textures: " + std::to_string(made.written) + " written, " + std::to_string(made.failed) + " failed.");
            }
            if (!fs::is_regular_file(exe, ec)) {
                task.error = "The game program (opentony.exe) is missing from " + utf8_of(exe.parent_path()) + ". Reinstall THPSource2.";
                task.exit_code = -1;   // not a crash: the game never started
            } else {
                std::string error;
                task.exit_code = run_process(exe, arguments, game, environment, [this](const std::string& line) { task.add(line); },
                                             [this] { task.game_started = true; }, error);
                task.ok = task.exit_code == 0;
                if (task.exit_code == -1) {
                    task.error = error;
                }
            }
            task.running = false;
            task.finished = true;
        });
    }

    void poll_task() {
        if (!task.finished) {
            return;
        }
        task.finished = false;
        if (task.thread.joinable()) {
            task.thread.join();
        }
        switch (task.kind) {
        case Task::Kind::Import:
            if (task.ok) {
                plan.reset();
                settings.game_dir = stored_game_dir(path_from_utf8(destination));
                load_game(path_from_utf8(destination));
                save_settings_only();
            }
            [[fallthrough]];
        case Task::Kind::Prepare:
            if (task.ok) {
                load_game(game_dir);
                if (check.usable()) {
                    screen = Screen::Main;
                    task.kind = Task::Kind::None;   // nothing left to show
                    set_status("Game files ready.", false);
                }
            }
            break;
        case Task::Kind::Play: {
            last_run = last_session_line(where.sessions());
            note_crash(last_run);
            load_scores();   // the runs this session added are marked on the High Scores page
            load_stats();    // and the Stats page's last session is this one
            note_banner();
            note_last_card(last_run);   // the home page's Last run card
            focus_home = true;          // Console mode: the way it was started has the focus again, so A starts it again
            // the game's own Options menu may have changed the bindings in the settings file
            if (tables) {
                binding_problems.clear();
                bindings = read_bindings(IniFile::load(where.ini()), *tables, &binding_problems);
                saved_bindings = bindings;
            }
            if (task.exit_code == -1) {
                set_status(task.error, true);
            } else if (task.ok) {
                set_status("", false);
            } else {
                char hex[16];
                std::snprintf(hex, sizeof hex, "%08lX", static_cast<unsigned long>(task.exit_code));
                set_status(std::string("The game stopped unexpectedly (0x") + hex + "). See Settings > System > Logs.", true);
            }
            task.kind = Task::Kind::None;
            break;
        }
        case Task::Kind::Upscale:
            upscale_state_valid = false;
            if (task.ok && settings.texture_filter == 1 && settings.anisotropy != 0) {
                settings.upscaled_textures = true;   // made to be used: on, unless the filtering it needs is off (the checkbox is disabled then)
            }
            set_status(task.ok ? "Upscaled textures are ready."
                       : task.error.rfind("Cancelled", 0) == 0 ? task.error
                                                               : "Texture upscaling failed: " + task.error,
                       !task.ok);
            break;   // the popup stays up with the log until it is closed
        case Task::Kind::None:
            break;
        }
    }

    // ------------------------------------------------------------ drawing
    //
    // Every page is a form: a label on the left, its control on the right, and what the option does in a tooltip on either.

    float px(float value) const { return value * scale; }
    float label_width() const { return form_label > 0.0f ? form_label : px(250.0f); }
    float control_width() const { return form_control > 0.0f ? form_control : px(330.0f); }

    // What the item just drawn does: a tooltip while the pointer is on it
    static void tooltip(const char* text) {
        if (text == nullptr || text[0] == '\0') {
            return;
        }
        if (g_pad_help) {   // Console mode with a controller: the focused item's text goes to the hint bar
            if (ImGui::IsItemFocused()) {
                g_focused_tip = text;
            }
            return;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }

    // A section's heading: semibold, in the text colour (the accent colour is kept for what can be switched, chosen or started)
    static void section(const char* name) {
        ImGui::Spacing();
        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase);
        ImGui::SeparatorText(name);
        ImGui::PopFont();
    }

    // Why the option just drawn is greyed, on its own line's right: no row moves when it comes and goes
    static void note_if(bool when, const char* text) {
        if (when) {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kDim, "%s", text);
        }
    }

    // A choice of a few, as buttons side by side with the chosen one filled (the view of a page, not a field of a form)
    bool segmented(const char* id, int& value, const char* const* names, std::size_t count) {
        bool changed = false;
        ImGui::PushID(id);
        for (std::size_t k = 0; k < count; ++k) {
            const bool on = value == static_cast<int>(k);
            if (k != 0) {
                ImGui::SameLine(0.0f, px(4.0f));
            }
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.85f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentHover);
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, kAccentActive);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
            }
            if (ImGui::Button(names[k]) && !on) {
                value = static_cast<int>(k);
                changed = true;
            }
            if (on) {
                ImGui::PopStyleColor(4);
            }
        }
        ImGui::PopID();
        return changed;
    }

    // The tabs inside a tab (the Controls pages, the trick pages) are pills with no rule under them, so they read as a level below the page's own tabs
    void sub_tabs(const char* id, const std::function<void()>& pages) {
        ImGuiStyle& style = ImGui::GetStyle();
        const ImVec4 none(0, 0, 0, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, px(14.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_TabBarBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_TabBarOverlineSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Tab, none);
        ImGui::PushStyleColor(ImGuiCol_TabDimmed, none);
        ImGui::PushStyleColor(ImGuiCol_TabHovered, style.Colors[ImGuiCol_FrameBgHovered]);
        ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.22f));
        ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.22f));
        if (ImGui::BeginTabBar(id)) {
            pages();
            ImGui::EndTabBar();
        }
        ImGui::PopStyleColor(5);
        ImGui::PopStyleVar(3);
    }

    // the label of a row; the control that follows goes in the right column at the control width
    void row(const char* label, const char* tip) {
        const float x = ImGui::GetCursorPosX();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        tooltip(tip);
        ImGui::SameLine(x + label_width());
        ImGui::SetNextItemWidth(control_width());
    }

    // the right column, for a line under a row
    void indent_to_control() { ImGui::SetCursorPosX(ImGui::GetCursorPosX() + label_width()); }

    static bool combo(const char* id, int& value, const char* const* names, std::size_t count, const char* none = nullptr) {
        bool changed = false;
        const char* shown = value >= 0 && value < static_cast<int>(count) ? names[value] : none != nullptr ? none : names[0];
        if (ImGui::BeginCombo(id, shown)) {
            for (std::size_t k = 0; k < count; ++k) {
                if (ImGui::Selectable(names[k], value == static_cast<int>(k))) {
                    value = static_cast<int>(k);
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    bool combo_row(const char* label, const char* tip, int& value, const char* const* names, std::size_t count) {
        row(label, tip);
        ImGui::PushID(label);
        const bool changed = combo("##v", value, names, count);
        tooltip(tip);
        ImGui::PopID();
        return changed;
    }

    bool check_row(const char* label, const char* tip, bool& value) {
        row(label, tip);
        ImGui::PushID(label);
        const bool changed = ImGui::Checkbox("##v", &value);
        tooltip(tip);
        ImGui::PopID();
        return changed;
    }

    bool slider_row(const char* label, const char* tip, int& value, int low, int high, const char* format = "%d") {
        row(label, tip);
        ImGui::PushID(label);
        const bool changed = ImGui::SliderInt("##v", &value, low, high, format, ImGuiSliderFlags_AlwaysClamp);
        tooltip(tip);
        ImGui::PopID();
        return changed;
    }

    bool button(const char* label, const char* tip = nullptr, float width = 0.0f) {
        const bool pressed = ImGui::Button(label, ImVec2(width, 0));
        tooltip(tip);
        return pressed;
    }


    // Escape on a page goes back to the home page, unless a list, a box, a popup or a binding's capture has it
    bool back_pressed() const {
        return ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) && !capture.active;
    }

    // back to the home page (Quick Start) from any other page
    void go_home() {
        view = View::Home;
        focus_home = true;
    }

    // A gear drawn in `ink` round `c` (the font has no glyph): a ring and eight teeth
    static void draw_gear(ImDrawList* draw, ImVec2 c, float h, ImU32 ink) {
        const float ring = h * 0.20f, thick = h * 0.085f, inner = ring - thick * 0.5f, outer = h * 0.31f, half = 0.24f;
        draw->AddCircle(c, ring, ink, 32, thick * 1.05f);
        for (int k = 0; k < 8; ++k) {
            const float a = static_cast<float>(k) * 3.14159265f / 4.0f;
            const float w0 = half * (ring / inner), w1 = half * 0.72f * (ring / outer);
            const auto at = [c](float radius, float angle) { return ImVec2(c.x + radius * std::cos(angle), c.y + radius * std::sin(angle)); };
            draw->AddQuadFilled(at(inner, a - w0), at(outer, a - w1), at(outer, a + w1), at(inner, a + w0), ink);
        }
    }

    // A television drawn in `ink` round `c`: the screen and its stand (Console mode's button)
    static void draw_tv(ImDrawList* draw, ImVec2 c, float h, ImU32 ink, float line) {
        const float w = h * 0.30f, t = h * 0.20f;
        draw->AddRect(ImVec2(c.x - w, c.y - t - h * 0.04f), ImVec2(c.x + w, c.y + t - h * 0.04f), ink, h * 0.05f, line);
        draw->AddLine(ImVec2(c.x, c.y + t - h * 0.04f), ImVec2(c.x, c.y + t + h * 0.06f), ink, line);
        draw->AddLine(ImVec2(c.x - w * 0.55f, c.y + t + h * 0.08f), ImVec2(c.x + w * 0.55f, c.y + t + h * 0.08f), ink, line);
    }

    // The header's buttons at the right, laid out from the right edge: Trophies (coming soon), Stats, High Scores, and the cog that opens the settings. Trophies,
    // Stats and High Scores are always there, the page's own one lit (pressing it does nothing); the cog is hidden on the settings (the back arrow leaves them).
    void header_buttons(float top, float size) {
        const float height = ImGui::GetFrameHeight() * 1.4f;
        const float gap = px(12.0f);
        const float stats_w = px(140.0f), trophies_w = stats_w, scores_w = stats_w, cog_w = height, tv_w = height;   // Trophies, Stats and High Scores alike
        const bool on_stats = view == View::Stats, on_scores = view == View::Scores, show_cog = view != View::Settings;
        ImGui::SameLine();
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        float total = trophies_w + gap + stats_w + gap + scores_w;
        total += show_cog ? gap + cog_w : 0.0f;
        total += gap + tv_w;
        char clock[16] = "";
        if (console) {   // the time at the left of the buttons, as a console's home screen has it
            SDL_Time now = 0;
            SDL_DateTime when{};
            if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &when, true)) {
                std::snprintf(clock, sizeof clock, "%02d:%02d", when.hour, when.minute);
            }
            total += ImGui::CalcTextSize(clock).x * 1.15f + gap * 2.0f;
        }
        float x = std::max(ImGui::GetCursorPosX(), right - total);   // placed, not SameLine's: that is the version text's line
        const float y = top + (size - height) * 0.5f;
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.15f);
        if (clock[0] != '\0') {
            ImGui::SetCursorPos(ImVec2(x, y + (height - ImGui::GetFontSize()) * 0.5f));
            ImGui::TextColored(kDim, "%s", clock);
            x += ImGui::GetItemRectSize().x + gap * 2.0f;
        }
        ImGui::SetCursorPos(ImVec2(x, y));
        ImGui::BeginDisabled();   // not made yet: greyed with a "Coming soon" tooltip
        ImGui::Button("Trophies", ImVec2(trophies_w, height));
        ImGui::EndDisabled();
        tooltip("Coming soon.");
        x += trophies_w + gap;
        const auto lit = [](bool on) {   // the page's own button: in the pressed colour
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            }
        };
        {
            ImGui::SetCursorPos(ImVec2(x, y));
            lit(on_stats);
            const bool stats_pressed = ImGui::Button("Progress", ImVec2(stats_w, height));
            if (on_stats) {
                ImGui::PopStyleColor();
            }
            tooltip("Your career totals, records and trick history.");
            if (stats_pressed && !on_stats) {
                open_stats();
            }
            x += stats_w + gap;
        }
        {   // as Stats; a gold dot at its corner after a run that set a new best, until the page is opened
            ImGui::SetCursorPos(ImVec2(x, y));
            lit(on_scores);
            const bool pressed = ImGui::Button("Leaderboard", ImVec2(scores_w, height));
            if (on_scores) {
                ImGui::PopStyleColor();
            }
            tooltip(score_dot ? "New personal best! Top scores, speed runs, competitions and combos."
                              : "Top scores, speed runs, competitions and combos.");
            if (score_dot) {
                const ImVec2 corner(ImGui::GetItemRectMax().x - px(9.0f), ImGui::GetItemRectMin().y + px(9.0f));
                ImDrawList* draw = ImGui::GetWindowDrawList();
                draw->AddCircleFilled(corner, px(5.5f), ImGui::GetColorU32(kGold), 16);
                draw->AddCircle(corner, px(5.5f), ImGui::GetColorU32(ImGuiCol_WindowBg), 16, px(1.5f));
            }
            if (pressed && !on_scores) {
                if (score_dot) {   // the board the new best is on
                    board_kind = banner_kind;
                    board_cash = banner_cash;
                }
                open_scores();
            }
            x += scores_w + gap;
        }
        ImGui::PopFont();
        {   // Console mode's switch on the desktop; in Console mode the power menu (back to the desktop window, or quit: full screen has no close button)
            ImGui::SetCursorPos(ImVec2(x, y));
            const bool pressed = ImGui::Button("##console", ImVec2(tv_w, height));
            const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
            const ImVec2 c((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
            if (console) {
                draw_power(ImGui::GetWindowDrawList(), c, height, ImGui::GetColorU32(ImGuiCol_Text), px(2.2f));
                tooltip("Return to Desktop Launcher, or quit to desktop.");
                if (pressed) {
                    ImGui::OpenPopup("##power");
                }
                ImGui::SetNextWindowPos(ImVec2(hi.x, hi.y + px(4.0f)), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
                if (ImGui::BeginPopup("##power")) {
                    if (ImGui::Selectable("Return to Desktop Launcher", false, ImGuiSelectableFlags_None, ImVec2(px(220.0f), 0))) {
                        set_console(false);
                    }
                    if (ImGui::Selectable("Quit to Desktop")) {
                        quit = true;
                    }
                    ImGui::EndPopup();
                }
            } else {
                draw_tv(ImGui::GetWindowDrawList(), c, height, ImGui::GetColorU32(ImGuiCol_Text), px(2.0f));
                tooltip("Console mode: full screen, built for a TV and controller. F11, Alt+Enter or hold View.");
                if (pressed) {
                    set_console(true);
                }
            }
            x += tv_w + gap;
        }
        if (show_cog) {
            ImGui::SetCursorPos(ImVec2(x, y));
            const bool pressed = ImGui::Button("##settings", ImVec2(cog_w, height));
            const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
            draw_gear(ImGui::GetWindowDrawList(), ImVec2((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f), height, ImGui::GetColorU32(ImGuiCol_Text));
            tooltip("Settings");
            if (pressed) {
                view = View::Settings;
            }
        }
    }

    void header() {
        const float size = ImGui::GetFontSize() * 2.4f;
        const float top = ImGui::GetCursorPosY();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        // the icon and the title go back to the home page (Quick Start) from any other page; they look it on hover. Where there is no page to go back from, they
        // open the project's page on GitHub instead
        const bool home = screen == Screen::Main && view != View::Home;
        const bool over_title = ImGui::IsMouseHoveringRect(header_home_min, header_home_max) && ImGui::IsWindowHovered() &&
                                !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
        const bool home_hot = home && over_title;
        const bool link_hot = !home && over_title;
        if (link_hot) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        if (home_hot || link_hot) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(header_home_min.x - px(8.0f), header_home_min.y - px(4.0f)), ImVec2(header_home_max.x + px(8.0f), header_home_max.y + px(4.0f)),
                                                      ImGui::GetColorU32(ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.16f)), ImGui::GetStyle().FrameRounding);
        }
        if (home) {   // a big round back button at the far left, as an app's top left has it; the logo and title move over, and the whole group goes back (drawn, the font has no arrow)
            const float d = size * 0.8f;
            ImGui::SetCursorPosY(top + (size - d) * 0.5f);
            ImGui::Dummy(ImVec2(d, d));
            const ImVec2 low = ImGui::GetItemRectMin();
            const ImVec2 centre(low.x + d * 0.5f, low.y + d * 0.5f);
            const float r = d * 0.5f, thick = px(2.8f), reach = r * 0.44f, wing = r * 0.40f;
            const ImVec4 tint = home_hot ? kAccentHover : kAccent;
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddCircleFilled(centre, r, ImGui::GetColorU32(ImVec4(tint.x, tint.y, tint.z, home_hot ? 0.30f : 0.16f)), 48);
            draw->AddCircle(centre, r, ImGui::GetColorU32(ImVec4(tint.x, tint.y, tint.z, home_hot ? 0.90f : 0.55f)), 48, px(1.6f));
            const ImU32 ink = ImGui::GetColorU32(tint);
            const ImVec2 tail(centre.x + reach, centre.y), tip(centre.x - reach, centre.y);
            const ImVec2 upper(tip.x + wing, tip.y - wing), lower(tip.x + wing, tip.y + wing);
            draw->AddLine(tail, tip, ink, thick);
            draw->AddLine(tip, upper, ink, thick);
            draw->AddLine(tip, lower, ink, thick);
            for (const ImVec2& end : {tail, tip, upper, lower}) {   // round ends
                draw->AddCircleFilled(end, thick * 0.5f, ink, 12);
            }
            ImGui::SameLine(0.0f, px(14.0f));
            ImGui::SetCursorPosY(top);
        }
        if (logo != nullptr) {
            ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<std::intptr_t>(logo)), ImVec2(size, size));
            ImGui::SameLine();
        }
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.6f);
        ImGui::SetCursorPosY(top + (size - ImGui::GetFontSize()) * 0.5f);
        if (home_hot || link_hot) {
            ImGui::TextColored(kAccentHover, "%s", kTitle);
        } else {
            ImGui::TextUnformatted(kTitle);
        }
        ImGui::PopFont();
        ImGui::SameLine();
        ImGui::SetCursorPosY(top + (size - ImGui::GetFontSize()) * 0.5f + px(4.0f));
        ImGui::TextColored(kDim, "%s", running_version.c_str());
        header_home_min = origin;
        header_home_max = ImVec2(ImGui::GetItemRectMax().x, origin.y + size);
        if (home_hot) {
            ImGui::SetTooltip("Back to Quick Start.");
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                go_home();
            }
        } else if (link_hot) {
            ImGui::SetTooltip("Open THPSource2 on GitHub:\n%s", kRepoUrl);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                SDL_OpenURL(kRepoUrl);
            }
        }
        if (screen == Screen::Main) {
            header_buttons(top, size);
        }
        ImGui::SetCursorPosY(top + size + ImGui::GetStyle().ItemSpacing.y);
    }

    void setup_screen() {
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.25f);
        ImGui::TextUnformatted("Find your game files");
        ImGui::PopFont();
        dim_wrapped("THPSource2 needs your copy of Tony Hawk's Pro Skater 2 for PC: the Activision Value release, or the 2000 release with an unprotected THawk2.exe.");
        ImGui::Spacing();
        const bool busy = task.running;
        const float width = px(300.0f);
        ImGui::BeginDisabled(busy);
        if (button("Game or disc folder...", "Select an installed game or a disc. Discs are imported.", width)) {
            open_dialog(Pick::GameFolder);
        }
        ImGui::SameLine();
        if (button("Disc image...", "Select an .iso, .bin or .img file. No mounting needed.", width)) {
            open_dialog(Pick::DiscImage);
        }
        ImGui::EndDisabled();

        if (!setup_message.empty()) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, setup_message_bad ? kBad : kGood);
            ImGui::TextWrapped("%s", setup_message.c_str());
            ImGui::PopStyleColor();
        }

        if (plan) {
            section("Import");
            std::size_t music = 0, movies = 0;
            for (const ImportItem& item : plan->items) {
                music += item.target.rfind("Music/", 0) == 0 ? 1 : 0;
                movies += item.target.rfind("med/Movies/", 0) == 0 ? 1 : 0;
            }
            row("From", nullptr);
            ImGui::TextUnformatted(utf8_of(plan->source).c_str());
            row("Contents", nullptr);
            ImGui::Text("Game, %zu music tracks, %zu movies (%.0f MB)", music, movies, static_cast<double>(plan->total_bytes()) / 1048576.0);
            ImGui::BeginDisabled(busy);
            row("To", "Default: Data\\Game in the launcher folder.");
            ImGui::SetNextItemWidth(control_width() * 1.4f);
            char buffer[1024];
            std::snprintf(buffer, sizeof buffer, "%s", destination.c_str());
            if (ImGui::InputText("##destination", buffer, sizeof buffer)) {
                destination = buffer;
            }
            ImGui::SameLine();
            if (button("Browse...")) {
                open_dialog(Pick::Destination);
            }
            ImGui::Spacing();
            indent_to_control();
            if (button("Import", nullptr, px(140.0f))) {
                start_import();
            }
            ImGui::SameLine();
            if (button("Cancel", nullptr, px(140.0f))) {
                plan.reset();
            }
            ImGui::EndDisabled();
        }

        if (!game_dir.empty() && !check.usable()) {
            section("Current game folder");
            ImGui::TextUnformatted(utf8_of(game_dir).c_str());
            ImGui::TextColored(kBad, "%s", check.summary().c_str());
        }
        if (check.usable() && !busy) {
            ImGui::Spacing();
            ImGui::Spacing();
            if (button("Back", nullptr, px(140.0f))) {
                screen = Screen::Main;
            }
        }
    }

    // The run's line of Logs\sessions.txt, `stamp | verdict | played Ns | folder runs\NAME | build X | reason`: a run that ended as a CRASH or a HANG puts the crash panel up
    static std::vector<std::string> session_fields(const std::string& line) {
        std::vector<std::string> fields;
        for (std::size_t from = 0, at; from <= line.size(); from = at + 3) {
            at = line.find(" | ", from);
            if (at == std::string::npos) {
                fields.push_back(line.substr(from));
                break;
            }
            fields.push_back(line.substr(from, at - from));
        }
        return fields;
    }

    void note_crash(const std::string& line) {
        crash = Crash{};
        const std::vector<std::string> fields = session_fields(line);
        if (fields.size() < 6 || (fields[1].rfind("CRASH", 0) != 0 && fields[1].rfind("HANG", 0) != 0)) {
            return;
        }
        crash.active = true;
        crash.verdict = fields[1];
        for (std::size_t k = 5; k < fields.size(); ++k) {   // the reason is the rest of the line (it may hold a " | " of its own)
            crash.reason += (k == 5 ? "" : " | ") + fields[k];
        }
        if (crash.reason.empty() || crash.reason == "no error") {
            crash.reason = "No error code was recorded. See the log for details.";
        }
        const std::string prefix = "folder runs\\";
        if (fields[3].rfind(prefix, 0) == 0) {
            crash.folder = where.runs() / path_from_utf8(fields[3].substr(prefix.size()));
        }
        crash.debug = settings.debug_mode;
        if (!crash.debug) {
            make_report(false);   // not in debug mode: the report is ready before the player sees the panel, the box only adds to it
        }
    }

    // Zips the crashed run's folder to Logs\reports\<run>.zip, with the player's own words in it (what_happened.txt) when there are any; show selects the zip in Explorer
    bool make_report(bool show) {
        std::error_code ec;
        if (crash.folder.empty() || !fs::is_directory(crash.folder, ec)) {
            crash.message = "The log folder for this session no longer exists.";
            crash.message_bad = true;
            return false;
        }
        const fs::path words = crash.folder / "what_happened.txt";
        if (crash.description[0] != '\0') {
            std::ofstream(words, std::ios::binary | std::ios::trunc) << crash.description << '\n';
        } else {
            fs::remove(words, ec);
        }
        const fs::path zip = where.logs() / "reports" / (crash.folder.filename().string() + ".zip");
        std::string error;
        if (!zip_folder(crash.folder, zip, error)) {
            crash.message = error;
            crash.message_bad = true;
            return false;
        }
        crash.zip = zip;
        crash.message = "Report saved: " + utf8_of(zip);
        crash.message_bad = false;
        if (show) {
            reveal_in_explorer(zip);
        }
        return true;
    }

    // The panel's main button: the report zip is made and shown in Explorer, and the bug report form opens in the browser to drag it into. Nothing is sent from here:
    // the player attaches the file themselves, after seeing it. Without a run folder (gone since) the form still opens and the player can say it in words.
    void report_on_github() {
        std::error_code ec;
        const bool have_folder = !crash.folder.empty() && fs::is_directory(crash.folder, ec);
        const bool zipped = have_folder && make_report(false);   // sets crash.message to what happened to the zip
        if (zipped) {
            reveal_in_explorer(crash.zip);
        }
        if (!SDL_OpenURL(kIssueUrl)) {
            crash.message = std::string("Couldn't open your browser. Report it at ") + kIssueUrl + (zipped ? " and attach the zip." : "");
            crash.message_bad = true;
        } else if (zipped) {
            crash.message = "Drag the selected zip into the issue.";
            crash.message_bad = false;
        }
    }

    // After a run that ended as a CRASH or a HANG: what stopped it, a box for what the player was doing, and the report zip
    void crash_panel() {
        ImGui::PushStyleColor(ImGuiCol_Border, kBad);
        ImGui::BeginChild("##crash", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::TextColored(kBad, "The game stopped unexpectedly (%s)", crash.verdict.c_str());
        ImGui::TextUnformatted(crash.reason.c_str());
        tooltip(crash.reason.c_str());
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##what_happened", "What were you doing when it crashed? (optional)", crash.description,
                                 sizeof crash.description);
        std::error_code ec;
        const bool have_folder = !crash.folder.empty() && fs::is_directory(crash.folder, ec);
        if (ImGui::IsItemDeactivatedAfterEdit() && have_folder) {
            make_report(false);   // the note goes into the report as soon as the player leaves the box: no button to find
        }
        dim_wrapped("Click Report on GitHub, then attach the crash zip to the issue.");
        ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, kAccentActive);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        const bool report = button("Report on GitHub", "Packages the logs and your note into a zip and opens a bug report on GitHub.");
        ImGui::PopStyleColor(4);
        if (report) {
            report_on_github();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!have_folder);
        if (button("Show Crash Zip", "Packages the logs and your note into a zip and shows it in Explorer.")) {
            make_report(true);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (button("Dismiss", "Close this panel. Your note is kept with the report.")) {
            if (crash.description[0] != '\0' && have_folder) {
                make_report(false);
            }
            crash = Crash{};
        }
        if (!crash.message.empty()) {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(crash.message_bad ? kBad : kGood, "%s", crash.message.c_str());
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    // ------------------------------------------------------------ updates (core/update_check.hpp, app/update_task.hpp)

    void start_update_check() {
        if (update && update->state() == UpdateCheck::State::Checking) {
            return;   // one request at a time
        }
        update = UpdateCheck::start(kRepoUrl, running_version);
    }

    // This launcher is the one of an install folder (THPSource2.exe beside Build\), so a newer release can be put over it. A launcher run from a build tree only
    // points at the release page
    bool can_self_update() const {
#ifndef _WIN32
        return false;   // the update installs the Windows release (docs/LINUX.md): on Linux, the release page
#endif
        std::error_code ec;
        return fs::equivalent(executable_directory(), where.root, ec) && fs::is_regular_file(where.root / "THPSource2.exe", ec) && fs::is_directory(where.build(), ec);
    }

    void start_update_install() {
        if (!update || update->state() != UpdateCheck::State::Newer || (install && install->state() != UpdateInstall::State::Failed)) {
            return;
        }
        const std::optional<update::Release> release = update->release();
        install = UpdateInstall::start(kRepoUrl, release ? *release : update::Release{update->latest(), {}, 0}, where.root);
    }

    // --update-now: the clicks of a test run, Update now and then Restart and install
    void auto_update_step() {
        if (!update_now || !update) {
            return;
        }
        if (update->state() == UpdateCheck::State::Newer && !install) {
            start_update_install();
        } else if (install && install->state() == UpdateInstall::State::Ready) {
            update_now = false;
            apply_update();
        } else if (install && install->state() == UpdateInstall::State::Failed) {
            std::fprintf(stderr, "update: %s\n", install->error().c_str());
            update_now = false;
        } else if (update->state() == UpdateCheck::State::Current || update->state() == UpdateCheck::State::Failed || update->state() == UpdateCheck::State::NoRelease) {
            update_now = false;
        }
    }

    void apply_update() {
        if (!install) {
            return;
        }
        save(true);   // settings are written at once anyway; the launcher is about to close
        if (install->apply(update_apply_error)) {
            quit = true;   // the script waits for this process to end, then replaces the files and starts the launcher again
        }
    }

    void release_notes(const update::Release& release) {
        if (release.notes.empty()) {
            return;
        }
        ImGui::Spacing();
        ImGui::TextColored(kDim, "What's new in %s", release.tag.c_str());
        const ImGuiStyle& style = ImGui::GetStyle();
        const float text_height = ImGui::CalcTextSize(release.notes.c_str(), nullptr, false, ImGui::GetContentRegionAvail().x - 2.0f * style.WindowPadding.x).y;
        ImGui::BeginChild("##notes", ImVec2(0, std::min(px(150.0f), text_height + 2.0f * style.WindowPadding.y + 2.0f)), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::TextWrapped("%s", release.notes.c_str());
        ImGui::EndChild();
    }

    // A slim notice above the page when the newest release is newer than this launcher and the player has not dismissed that release: what is new in it, and Update
    // now, which downloads it, checks it, and on Restart and install closes the launcher, puts the files over this folder and starts it again (update::apply_script).
    // Dismiss is remembered (`[Launcher] SkippedUpdate`), so the next release shows its own notice. Also shows, until dismissed, that the last update did not finish.
    void update_banner() {
        if (update_failed_notice) {
            ImGui::PushStyleColor(ImGuiCol_Border, kBad);
            ImGui::BeginChild("##updatefailed", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kBad, "The last update did not finish.");
            ImGui::SameLine();
            ImGui::TextColored(kDim, "Details are in Logs\\update.txt. Your settings, saves and game files are unchanged.");
            ImGui::SameLine(0.0f, ImGui::GetFontSize());
            if (button("OK##updatefailed", "Hides this message.")) {
                std::error_code ec;
                fs::remove(UpdateInstall::staging(where.root) / "failed.txt", ec);
                UpdateInstall::discard(where.root);
                update_failed_notice = false;
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
        }
        if (!settings.check_updates || !update || update->state() != UpdateCheck::State::Newer) {
            return;
        }
        const std::string latest = update->latest();
        if (latest == settings.skipped_update && !install) {
            return;
        }
        ImGui::PushStyleColor(ImGuiCol_Border, kAccent);
        ImGui::BeginChild("##update", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kAccent, "THPSource2 %s is available", latest.c_str());
        ImGui::SameLine();
        ImGui::TextColored(kDim, "(you have %s)", running_version.c_str());
        const std::optional<update::Release> release = update->release();
        const UpdateInstall::State phase = install ? install->state() : UpdateInstall::State::Failed;
        if (!install || phase == UpdateInstall::State::Failed) {
            ImGui::SameLine(0.0f, ImGui::GetFontSize());
            if (can_self_update()) {
                if (button(install ? "Try again" : "Update now", "Download and verify this release. Nothing is installed until you restart.")) {
                    start_update_install();
                }
                ImGui::SameLine();
            }
            if (button("Release page", "View the release notes on GitHub.")) {
                SDL_OpenURL(kLatestReleaseUrl);
            }
            ImGui::SameLine();
            if (button(install ? "Close##update" : "Dismiss", install ? nullptr : "Hide until the next release.")) {
                if (install) {
                    install.reset();
                    UpdateInstall::discard(where.root);
                }
                settings.skipped_update = latest;   // saved at once, as every change is
            }
            if (install) {
                ImGui::TextColored(kBad, "%s", install->error().c_str());
            } else if (!can_self_update()) {
#ifdef _WIN32
                dim_wrapped("This copy can't update itself. Download the release and extract it over this folder.");
#else
                dim_wrapped("On Linux, the launcher can't update itself. Download the new Linux release, or build it from source (docs/LINUX.md).");
#endif
            }
        } else if (phase == UpdateInstall::State::Downloading) {
            const std::uint64_t done = install->done(), all = install->total();
            char overlay[64] = "Downloading...";
            if (all != 0) {
                std::snprintf(overlay, sizeof overlay, "%.1f of %.1f MB", static_cast<double>(done) / 1048576.0, static_cast<double>(all) / 1048576.0);
            } else if (done != 0) {
                std::snprintf(overlay, sizeof overlay, "%.1f MB", static_cast<double>(done) / 1048576.0);
            }
            ImGui::SetNextItemWidth(px(360.0f));
            ImGui::ProgressBar(all != 0 ? static_cast<float>(std::min(1.0, static_cast<double>(done) / static_cast<double>(all))) : -1.0f * static_cast<float>(ImGui::GetTime()),
                               ImVec2(px(360.0f), 0), overlay);
            ImGui::SameLine();
            if (button("Cancel##update", "Cancel the download.")) {
                install->cancel();
            }
        } else if (phase == UpdateInstall::State::Unpacking) {
            ImGui::TextColored(kDim, "Checked. Unpacking...");
        } else {
            ImGui::TextColored(kGood, "%s is ready to install.", latest.c_str());
            ImGui::SameLine();
            ImGui::TextColored(kDim, "The launcher will restart to finish. Settings, saves and game files are kept.");
            if (button("Restart and install", "Restart the launcher and install the update.")) {
                apply_update();
            }
            ImGui::SameLine();
            if (button("Not now##update", "Deletes the download.")) {
                install.reset();
                UpdateInstall::discard(where.root);
            }
            if (!update_apply_error.empty()) {
                ImGui::TextColored(kBad, "%s", update_apply_error.c_str());
            }
        }
        if (release) {
            release_notes(*release);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    // The System page's line for the last check: what it found, or why it found nothing
    void update_status() {
        using State = UpdateCheck::State;
        if (!update) {
            ImGui::TextColored(kDim, "Not checked yet");
            return;
        }
        switch (update->state()) {
        case State::Checking:
            ImGui::TextColored(kDim, "Checking...");
            break;
        case State::Newer:
            ImGui::TextColored(kAccent, "%s is available (current: %s)", update->latest().c_str(), running_version.c_str());
            break;
        case State::Current:
            ImGui::TextColored(kGood, "Up to date (%s)", running_version.c_str());
            break;
        case State::NoRelease:
            ImGui::TextColored(kDim, "No published release found");
            break;
        case State::Failed:
            ImGui::TextColored(kBad, "Could not reach GitHub");
            break;
        }
    }

    void main_screen() {
        if (crash.active) {
            crash_panel();
        }
        update_banner();
        // --page: the old tab names still open the page that holds them
        static const std::pair<const char*, const char*> kAliases[] = {{"sound", "audio"}, {"game", "gameplay"}, {"files", "system"}, {"gamepad", "controls"},
                                                                         {"keyboard", "controls"}, {"hotkeys", "controls"}};
        if (page == "upscale") {   // --page upscale: the Graphics page with the upscaled textures' panel open
            page = "graphics";
            open_upscale();
        } else if (page == "scores") {   // --page scores, --page quickstart: the header buttons' pages
            page.clear();
            open_scores();
        } else if (page == "combos") {   // --page combos: the High Scores page on its Combos board
            page.clear();
            board_kind = 3;
            open_scores();
        } else if (page == "stats" || page.rfind("stats-", 0) == 0) {   // --page stats: the Stats page (its Levels); stats-you and the like its sub-pages
            for (int k = 0; k < kStatsPageCount; ++k) {
                std::string name = kStatsPages[k];
                std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (page == "stats-" + name) {
                    stats_sub = k;
                }
            }
            if (page == "stats") {   // the Levels
                stats_sub = 0;
            }
            if (page == "stats-overview") {   // the You page's old name
                stats_sub = 3;
            }
            for (const auto& [prefix, sub, target] : {std::tuple<const char*, int, int*>{"stats-level-", 0, &stats_level}, {"stats-skater-", 1, &stats_skater}}) {
                if (page.rfind(prefix, 0) == 0) {
                    stats_sub = sub;
                    *target = std::atoi(page.c_str() + std::strlen(prefix));
                }
            }
            page.clear();
            open_stats(true);
        } else if (page == "quickstart" || page == "home") {   // --page quickstart: the home page (the launcher opens on it anyway)
            page.clear();
            go_home();
        } else if (page.rfind("console", 0) == 0) {   // --page console: the home page in Console mode's sizes, in the window as it is (the screenshot
            // mode of the tests); consolepad as a controller (an Xbox one) was used last: its hints, no tooltips
            // (consolepad:scores and the like: then that page, at the next frame)
            pad_input = page.rfind("consolepad", 0) == 0;
            pad_type = SDL_GAMEPAD_TYPE_XBOXONE;
            const std::size_t colon = page.find(':');
            page = colon == std::string::npos ? std::string() : page.substr(colon + 1);
            console_screenshot = true;
            set_console(true, false);
        } else if (page == "settings") {   // --page settings: the settings' first tab
            page.clear();
            view = View::Settings;
        } else if (page == "speedrun") {   // --page speedrun: the home page with the Goals Speed Run's two ways to start open
            page.clear();
            go_home();
            speed_run_open = true;
        } else if (page == "tricks" || page == "specials") {   // --page tricks, --page specials: the Tricks tab on its first page or its Specials
            trick_page_request = page == "specials" ? static_cast<int>(TrickPage::Special) : 0;
            page.clear();
            open_trick_editor();
        } else if (page == "split") {   // --page split: the Split Screen page (the home page's Together tile)
            page.clear();
            view = View::Split;
        } else if (page == "player2") {   // --page player2: Controls > Player 2
            page = "controls";
            controls_page = "player2";
        } else if (page == "reset") {   // --page reset: the System tab with the "Reset all settings?" question open
            page = "system";
            reset_dialog_request = true;
        } else if (page == "update") {   // --page update: the update notice, as for a newer release (no web request; the screenshot mode of the tests)
            update = UpdateCheck::answered(UpdateCheck::State::Newer, "v9.9",
                                           update::Release{"v9.9", "Highlights\n\n- A made-up release for the screenshot, so the notice can be seen.\n- Its notes are the release text from GitHub, in plain words.", 0});
            page = "system";   // the banner above, and the Updates section below it
        } else if (page == "crash") {   // --page crash: the crash panel, as after a crashed run with no log folder left (the screenshot mode of the tests)
            note_crash("2026-01-01 12:00:00 | CRASH (3221225477) | played 12 s | folder runs\\2026-01-01_12-00-00_CRASH-3221225477 | build 2026-01-01 | "
                       "Access violation reading 0x00000010");
            crash.message.clear();
            page.clear();
        } else if (page == "banner") {   // --page banner: the High Scores button's dot after a run with a new best (the screenshot mode of the tests)
            score_dot = true;
            banner_kind = 0;
            banner_cash = false;
            page.clear();
        } else if (page == "session") {   // --page session: the High Scores page as after a run, the file's last run taken as the session's (the screenshot mode of the tests)
            load_scores();
            board_before_play = board.records.empty() ? 0 : board.records.size() - 1;
            page.clear();
            open_scores();
        } else if (page == "lastrun") {   // --page lastrun: the home page's Last run card, the file's last run taken as the session's (the screenshot mode of the tests)
            load_scores();
            board_before_play = board.records.empty() ? 0 : board.records.size() - 1;
            note_last_card("2026-01-01 12:00:00 | OK | played 3 min 12 s | folder runs\\x");
            page.clear();
        }
        if (page == "lastsplit") {   // --page lastsplit: the Last run card after a Split Screen, from Saves\\splitscreen.txt as it is (the screenshot mode of the tests)
            board_before_play = opentony::scores::load(where.scores()).records.size();
            last_mode = kLastModeSplit;
            note_last_card("2026-01-01 12:00:00 | OK | played 4 min 5 s | folder runs\\x");
            page.clear();
        }
        for (const auto& [old_name, name] : kAliases) {
            if (page == old_name) {
                if (std::string(name) == "controls") {
                    controls_page = page;
                }
                page = name;
            }
        }
        // a settings tab named by --page (above, or as given) opens the settings on it
        for (const char* tab_key : {"display", "graphics", "audio", "controls", "gameplay", "system", "advanced"}) {
            if (page == tab_key) {
                view = View::Settings;
            }
        }
        // under the page, the footer's rule, a gap, and its buttons
        const float footer = ImGui::GetFrameHeight() * 1.6f + ImGui::GetStyle().ItemSpacing.y * 3.0f + 1.0f;
        const float below = footer;
        // the page of a tab: its own scrolling area
        const auto page_area = [this, below](const char* id, void (App::*draw)()) {
            ImGui::BeginChild(id, ImVec2(0, -below), ImGuiChildFlags_AlwaysUseWindowPadding);
            (this->*draw)();
            ImGui::EndChild();
        };
        if (view == View::Scores) {   // the header's gold button opens the board: a page of its own, the footer is the settings' (Quick Start and PLAY stay)
            page_title("Leaderboard", "");
            ImGui::BeginChild("##scorespage", ImVec2(0, -below), ImGuiChildFlags_AlwaysUseWindowPadding);
            scores_page();
            ImGui::EndChild();
            // Escape goes back, unless a list or a box has it
            if (back_pressed()) {
                go_home();
            }
            footer_bar();
            return;
        }
        if (view == View::Stats) {   // the header's Stats button: a page of its own, like the High Scores
            page_title("Progress", "");
            ImGui::BeginChild("##statspage", ImVec2(0, -below), ImGuiChildFlags_AlwaysUseWindowPadding);
            stats_page();
            ImGui::EndChild();
            if (back_pressed() && !stats_back()) {
                go_home();
            }
            footer_bar();
            return;
        }
        if (view == View::Tricks) {   // the Tricks row's Edit Tricks: the trick sets' editor, a page of its own
            page_title("Edit Tricks", "Custom trick sets for Quick Start. Career uses each skater's own tricks.");
            page_area("##trickspage", &App::tricks_page);
            if (back_pressed()) {
                go_home();
            }
            footer_bar();
            return;
        }
        if (view == View::Split) {   // the Together section's Split Screen: a page of its own, like Edit Tricks
            page_title("Split Screen", "");
            page_area("##splitpage", &App::split_page);
            if (back_pressed()) {
                go_home();
            }
            footer_bar();
            return;
        }
        if (view == View::Home) {   // the Quick Start page: the launcher's main menu. Its footer is there only for a status to show
            const bool footer_shown = !status.empty() || console;   // Console mode's hint bar is always there
            ImGui::BeginChild("##home", ImVec2(0, footer_shown ? -below : 0.0f), ImGuiChildFlags_NavFlattened,   // up from Career reaches the header
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
            home_page();
            ImGui::EndChild();
            if (footer_shown) {
                footer_bar();
            }
            quit_popup();
            return;
        }
        // the settings (the header's cog): the tabs, Escape back to the home page
        if (ImGui::BeginTabBar("##sections")) {
            int index = 0;
            const auto tab = [this, &page_area, &index](const char* name, const char* key, void (App::*draw)()) {
                const int at = index++;
                const ImGuiTabItemFlags flags = page == key || settings_tab_request == at ? ImGuiTabItemFlags_SetSelected : 0;
                if (ImGui::BeginTabItem(name, nullptr, flags)) {
                    settings_tab = at;
                    page_area("##page", draw);
                    ImGui::EndTabItem();
                }
            };
            tab("Display", "display", &App::display_tab);
            tab("Graphics", "graphics", &App::graphics_tab);
            tab("Audio", "audio", &App::audio_tab);
            tab("Controls", "controls", &App::controls_tab);
            tab("Gameplay", "gameplay", &App::gameplay_tab);
            tab("System", "system", &App::system_tab);
            tab("Advanced", "advanced", &App::advanced_tab);
            page.clear();
            settings_tab_request = -1;
            ImGui::EndTabBar();
        }
        if (back_pressed()) {
            go_home();
        }
        footer_bar();
    }

    void resolution_row() {
        const WindowMode mode = settings.window_mode();
        const char* automatic = mode == WindowMode::Windowed ? "Auto" : "Desktop";
        std::string current = automatic;
        if (custom_resolution) {
            current = "Custom";
        } else if (settings.resolution_x != 0) {
            current = std::to_string(settings.resolution_x) + " x " + std::to_string(settings.resolution_y);
        }
        const char* tip = mode == WindowMode::Windowed     ? "Auto picks the largest window that fits your desktop."
                          : mode == WindowMode::Fullscreen ? "Exclusive fullscreen. Desktop uses your current resolution."
                                                           : "A borderless window at desktop resolution.";
        row("Resolution", tip);
        if (ImGui::BeginCombo("##resolution", current.c_str())) {
            if (ImGui::Selectable(automatic, !custom_resolution && settings.resolution_x == 0)) {
                custom_resolution = false;
                settings.resolution_x = settings.resolution_y = 0;
            }
            for (auto it = display_modes.rbegin(); it != display_modes.rend(); ++it) {
                const auto [w, h] = *it;
                const std::string label = std::to_string(w) + " x " + std::to_string(h);
                if (ImGui::Selectable(label.c_str(), !custom_resolution && settings.resolution_x == w && settings.resolution_y == h)) {
                    custom_resolution = false;
                    settings.resolution_x = w;
                    settings.resolution_y = h;
                }
            }
            if (ImGui::Selectable("Custom", custom_resolution)) {
                custom_resolution = true;
                if (settings.resolution_x == 0) {
                    settings.resolution_x = 1280;
                    settings.resolution_y = 960;
                }
            }
            ImGui::EndCombo();
        }
        tooltip(tip);
        if (custom_resolution) {
            indent_to_control();
            const float half = (control_width() - ImGui::CalcTextSize("x").x - ImGui::GetStyle().ItemSpacing.x * 2.0f) * 0.5f;
            ImGui::SetNextItemWidth(half);
            ImGui::InputInt("##width", &settings.resolution_x, 0, 0);
            ImGui::SameLine();
            ImGui::TextUnformatted("x");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(half);
            ImGui::InputInt("##height", &settings.resolution_y, 0, 0);
            if (!ImGui::IsAnyItemActive()) {
                settings.resolution_x = std::clamp(settings.resolution_x, 640, 16384);
                settings.resolution_y = std::clamp(settings.resolution_y, 480, 16384);
            }
        }
    }

    void display_tab() {
        section("Screen");
        int mode = static_cast<int>(settings.window_mode());
        static const char* const kModes[] = {"Windowed", "Borderless", "Fullscreen"};
        if (combo_row("Window mode", nullptr, mode, kModes, 3)) {
            settings.set_window_mode(static_cast<WindowMode>(mode));
        }
        resolution_row();
        combo_row("Aspect ratio", "Auto matches the window or screen.",
                  settings.aspect, kAspectOptions.data(), kAspectOptions.size());
        ImGui::BeginDisabled(settings.aspect == 1);
        check_row("Widescreen FOV", "Widens the view on wide screens. Off keeps the original 4:3 framing.",
                  settings.fov_adjust);
        ImGui::EndDisabled();
        note_if(settings.aspect == 1, "Not used at 4:3");

        static const char* const kRates[] = {"30 (original)", "60", "120"};
        int rate = settings.frame_rate == 120 ? 2 : settings.frame_rate == 60 ? 1 : 0;
        const char* rate_tip = "Gameplay speed is unaffected. Menus run at 30 fps.";
        if (combo_row("Frame rate", rate_tip, rate, kRates, 3)) {
            settings.frame_rate = rate == 2 ? 120 : rate == 1 ? 60 : 30;
        }
        const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
        const float refresh = desktop != nullptr ? desktop->refresh_rate : 0.0f;
        if (settings.frame_rate != 30 && frame_rate_judders(settings.frame_rate, settings.vsync, refresh)) {
            ImGui::SameLine();
            ImGui::TextColored(kNote, "Uneven at %.0f Hz", refresh);
            char tip[256];
            std::snprintf(tip, sizeof tip, "%.0f Hz is not a multiple of %d fps and may cause stutter. Turn off V-Sync, set your display to a multiple of %d Hz, or use G-Sync/FreeSync.", refresh, settings.frame_rate, settings.frame_rate);
            tooltip(tip);
        }
        static const char* const kVsync[] = {"Driver default", "Off", "On"};
        int vsync = settings.vsync + 1;
        if (combo_row("V-Sync", "Syncs frames to your display to prevent tearing.", vsync, kVsync, 3)) {
            settings.vsync = vsync - 1;
        }

        section("HUD");
        const bool wide_hud = settings.aspect != 1;
        ImGui::BeginDisabled(!wide_hud);
        static const char* const kLayouts[] = {"Centered 4:3", "Anchored to edges"};
        int layout = settings.hud_anchor ? 1 : 0;
        if (combo_row("HUD layout", "Anchored moves HUD elements to the screen edges on wide displays.", layout, kLayouts, 2)) {
            settings.hud_anchor = layout == 1;
        }
        ImGui::EndDisabled();
        note_if(!wide_hud, "Requires a widescreen aspect ratio");
        {
            const SDL_DisplayMode* display = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
            const int height = settings.resolution_y > 0 ? settings.resolution_y : display != nullptr ? display->h : 0;
            const char* tip = "Auto uses the original size up to 1080p and scales down above.";
            row("HUD scale", tip);
            bool automatic = settings.hud_size == 0;
            if (ImGui::Checkbox("Auto##hud", &automatic)) {
                settings.hud_size = automatic ? 0 : auto_hud_size(height);
            }
            tooltip(tip);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(control_width() - (ImGui::GetCursorPosX() - ImGui::GetCursorStartPos().x - label_width()));
            int shown = automatic ? auto_hud_size(height) : settings.hud_size;
            ImGui::BeginDisabled(automatic);
            if (ImGui::SliderInt("##hudsize", &shown, kHudSizeMin, kHudSizeMax, "%d%%", ImGuiSliderFlags_AlwaysClamp) && !automatic) {
                settings.hud_size = shown;
            }
            ImGui::EndDisabled();
            tooltip(tip);
        }
        bool show_hud = !settings.hide_hud;
        if (check_row("Show HUD", "Hide the HUD for screenshots and video.", show_hud)) {
            settings.hide_hud = !show_hud;
        }
        check_row("Grind balance meter", "Shows the PlayStation grind balance bar.", settings.grind_meter);
        check_row("Show song title", "Shows the artist and title when a new song starts.",
                  settings.music_now_playing);
        check_row("FPS counter", nullptr, settings.show_fps);
    }

    void graphics_tab() {
        section("Resolution and output");
        combo_row("Render resolution", "The resolution the game renders at. Native matches the window.", settings.internal_resolution, kInternalResolutionOptions.data(),
                  kInternalResolutionOptions.size());
        // the output looks scale a picture smaller than the window, so they exist at the two original sizes only: at Native the target is the window's own (or a
        // supersampled one that comes down through its own filter) and the look is always Clean. The stored choice is kept for the PlayStation and PC sizes
        const bool native = settings.internal_resolution >= 2;
        int look = native ? 0 : settings.scaling;
        ImGui::BeginDisabled(native);
        if (combo_row("Output",
                      "How the image is scaled to the window. CRT adds scanlines and a phosphor mask.",
                      look, kScalingOptions.data(), kScalingOptions.size())) {
            settings.scaling = look;
        }
        ImGui::EndDisabled();
        note_if(native, "Requires PlayStation or PC render resolution");
        check_row("Curved screen",
                  "Curves the image like a CRT screen.", settings.crt_curve);
        ImGui::BeginDisabled(settings.internal_resolution != 0);
        check_row("PlayStation dither",
                  "Recreates the PlayStation's dithered 15-bit colour. Requires PlayStation render resolution.",
                  settings.psx_dither);
        ImGui::EndDisabled();
        note_if(settings.internal_resolution != 0, "Requires PlayStation render resolution");

        section("Quality");
        ImGui::BeginDisabled(!native);
        int supersample = supersample_option_index(settings.supersample);
        if (combo_row("Supersampling", "Renders above native resolution for the cleanest image. High GPU cost; lowered automatically if needed. Requires Native render resolution.",
                      supersample, kSupersampleOptions.data(), kSupersampleOptions.size())) {
            settings.supersample = kSupersampleValues[static_cast<std::size_t>(supersample)];
        }
        ImGui::EndDisabled();
        note_if(!native, "Requires Native render resolution");
        static const char* const kMsaa[] = {"Off", "2x MSAA", "4x MSAA", "8x MSAA"};
        int msaa = settings.msaa == 0 ? 0 : settings.msaa == 2 ? 1 : settings.msaa == 4 ? 2 : 3;
        if (combo_row("Anti-aliasing", "Smooths jagged edges.", msaa, kMsaa, 4)) {
            settings.msaa = msaa == 0 ? 0 : 2 << (msaa - 1);
        }
        ImGui::BeginDisabled(settings.msaa == 0);
        check_row("Transparency anti-aliasing", "Also smooths fences, foliage and other cut-out textures. Requires anti-aliasing.", settings.smooth_cutouts);
        ImGui::EndDisabled();
        note_if(settings.msaa == 0, "Requires anti-aliasing");
        combo_row("Ambient occlusion",
                  "Adds soft shadowing where surfaces meet, for extra depth.",
                  settings.ambient_occlusion, kAmbientOcclusionOptions.data(), kAmbientOcclusionOptions.size());

        section("Textures");
        static const char* const kTextureSets[] = {"PC (higher quality)", "PlayStation (lower quality)"};
        int texture_set = settings.use_psx_textures ? 1 : 0;
        if (combo_row("Texture set", "PC textures are higher resolution. PlayStation uses the console originals.",
                      texture_set, kTextureSets, 2)) {
            settings.use_psx_textures = texture_set == 1;
        }
        static const char* const kColours[] = {"PC (lighter)", "PlayStation (richer colour)"};
        int colour = settings.psx_colour ? 1 : 0;
        if (combo_row("Colour balance", "PC is brighter. PlayStation is richer and darker.", colour, kColours, 2)) {
            settings.psx_colour = colour == 1;
        }
        ImGui::BeginDisabled(settings.use_psx_textures);
        check_row("True-colour textures",
                  "Full 24-bit colour for PC textures, removing banding. The first launch after a change takes a few seconds longer.",
                  settings.true_colour);
        ImGui::EndDisabled();
        note_if(settings.use_psx_textures, "Not available with PlayStation textures");
        combo_row("Texture filtering", "Sharp keeps the original pixelated look.", settings.texture_filter, kTextureFilterOptions.data(),
                  kTextureFilterOptions.size());
        ImGui::BeginDisabled(settings.texture_filter == 0);
        int anisotropy = anisotropy_option_index(settings.anisotropy);
        if (combo_row("Anisotropic filtering", "Keeps distant surfaces sharp. Requires Smooth filtering.", anisotropy,
                      kAnisotropyOptions.data(), kAnisotropyOptions.size())) {
            settings.anisotropy = kAnisotropyValues[static_cast<std::size_t>(anisotropy)];
        }
        ImGui::EndDisabled();
        note_if(settings.texture_filter == 0, "Requires Smooth filtering");
        ImGui::BeginDisabled(settings.texture_filter == 0);
        check_row("Crisp HUD and menus", "Keeps HUD and menu art sharp when scaled. Requires Smooth filtering.", settings.sharp_hud);
        ImGui::EndDisabled();
        note_if(settings.texture_filter == 0, "Requires Smooth filtering");
        upscaled_rows();

        section("Distance and detail");
        static const auto fog_names = [] {
            std::array<const char*, std::tuple_size_v<std::remove_cvref_t<decltype(kFogOptions)>>> names{};
            for (std::size_t k = 0; k < kFogOptions.size(); ++k) {
                names[k] = kFogOptions[k].label;
            }
            return names;
        }();
        int fog = fog_option_index(settings.fog_distance);
        if (combo_row("Fog", "How far you can see before the fog.", fog, fog_names.data(), fog_names.size())) {
            settings.fog_distance = kFogOptions[static_cast<std::size_t>(fog)].distance;
        }
        int detail = detail_option_index(settings.detail_distance);
        if (combo_row("Object detail", "How far away objects stay visible and fully detailed.", detail, kDetailOptions.data(), kDetailOptions.size())) {
            settings.detail_distance = kDetailValues[static_cast<std::size_t>(detail)];
        }
    }

    void binding_problems_box() {
        for (const std::string& problem : binding_problems) {
            ImGui::PushStyleColor(ImGuiCol_Text, kNote);
            ImGui::TextWrapped("%s", problem.c_str());
            ImGui::PopStyleColor();
        }
        for (const Conflict& conflict : conflicts()) {
            ImGui::PushStyleColor(ImGuiCol_Text, kBad);
            ImGui::TextWrapped("%s", conflict.message.c_str());
            ImGui::PopStyleColor();
        }
    }

    bool tables_ready() {
        if (tables) {
            return true;
        }
        ImGui::PushStyleColor(ImGuiCol_Text, kBad);
        ImGui::TextWrapped("Couldn't read the controls from THawk2.exe: %s", tables_error.c_str());
        ImGui::PopStyleColor();
        return false;
    }

    void controls_tab() {
        sub_tabs("##controls", [this] {
            const auto sub = [this](const char* name, const char* key, void (App::*draw)()) {
                const ImGuiTabItemFlags flags = controls_page == key ? ImGuiTabItemFlags_SetSelected : 0;
                if (ImGui::BeginTabItem(name, nullptr, flags)) {
                    ImGui::Spacing();
                    (this->*draw)();
                    ImGui::EndTabItem();
                }
            };
            sub("Controller", "gamepad", &App::gamepad_tab);
            sub("Keyboard", "keyboard", &App::keyboard_tab);
            sub("Player 2", "player2", &App::player_two_tab);
            sub("Hotkeys", "hotkeys", &App::hotkeys_tab);
            controls_page.clear();
        });
    }

    // `text` cut in the middle with "..." until it is no wider than `room` pixels (a path keeps its drive and its last folders)
    static std::string shortened_middle(const std::string& text, float room) {
        if (ImGui::CalcTextSize(text.c_str()).x <= room) {
            return text;
        }
        std::size_t keep = text.size();
        while (keep > 4) {
            --keep;
            const std::size_t head = (keep + 1) / 3, tail = keep - head;
            const std::string cut = text.substr(0, head) + "..." + text.substr(text.size() - tail);
            if (ImGui::CalcTextSize(cut.c_str()).x <= room) {
                return cut;
            }
        }
        return "...";
    }

    void gamepad_tab() {
        if (!tables_ready()) {
            return;
        }
        int count = 0;
        SDL_JoystickID* pads = SDL_GetGamepads(&count);
        const char* name = count > 0 ? SDL_GetGamepadNameForID(pads[0]) : nullptr;
        section("Controller");
        row("Connected", "Xbox, PlayStation, Switch Pro and most other controllers are supported.");
        if (count == 0) {
            ImGui::TextColored(kDim, "No controller connected");
        } else {
            ImGui::TextColored(kGood, "%s", name != nullptr ? name : "Controller connected");
        }
        tooltip("Xbox, PlayStation, Switch Pro and most other controllers are supported.");
        SDL_free(pads);
        int stick = static_cast<int>(settings.movement_stick) + 1;
        static const char* const kSticks[] = {"D-pad only", "Left stick", "Right stick"};
        if (combo_row("Movement", "The stick used for skating and menus.", stick, kSticks,
                      3)) {
            settings.movement_stick = static_cast<MovementStick>(stick - 1);
        }
        note_if(settings.movement_stick == MovementStick::Right, "The left stick controls the camera");
        combo_row("Vibration", "Game setting uses the in-game option.", settings.vibration, kSwitchOptions.data(), kSwitchOptions.size());
        combo_row("Player 1 in Split Screen", "Player 1's input device in Split Screen.",
                  settings.player_one_device, kPlayerOneDevices.data(), kPlayerOneDevices.size());
        check_row("DirectInput support (slow)", "For older controllers that aren't detected otherwise. May slow startup by up to 20 seconds. Takes effect on restart.", settings.directinput_pads);

        section("Camera stick");
        check_row("Look around", "Use the other stick to look around the skater.", settings.camera_stick);
        ImGui::BeginDisabled(!settings.camera_stick);
        slider_row("Sensitivity", "How far the camera turns.", settings.camera_sensitivity, 1, 9);
        ImGui::EndDisabled();
        note_if(!settings.camera_stick, "Requires Look around");
        ImGui::BeginDisabled(!settings.camera_stick);
        check_row("Invert left-right", "Push right to look left.", settings.camera_invert_x);
        check_row("Invert up-down", "Push up to look down.", settings.camera_invert_y);
        ImGui::EndDisabled();

        section("Buttons");
        dim_wrapped("Choose a button, or click Bind and press one.");
        const auto problems = conflicts();
        if (ImGui::BeginTable("##pad", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV, ImVec2(label_width() + control_width() + px(130.0f), 0))) {
            ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, label_width() - px(10.0f));
            ImGui::TableSetupColumn("Button", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, px(110.0f));
            for (std::size_t a = 0; a < kPadActionCount; ++a) {
                ImGui::PushID(static_cast<int>(a));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                const bool in_conflict = std::any_of(problems.begin(), problems.end(), [a](const Conflict& c) { return c.action_a == a || c.action_b == a; });
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(in_conflict ? kBad : ImGui::GetStyleColorVec4(ImGuiCol_Text), "%s", kActions[a].label);
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::BeginCombo("##button", pad_button_name(bindings.pad[a]))) {
                    for (int b = -1; b < kPadButtonCount; ++b) {
                        if (ImGui::Selectable(pad_button_name(b), bindings.pad[a] == b)) {
                            assign_pad(bindings, a, b);
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::TableNextColumn();
                if (button("Bind", "Press a controller button.", -FLT_MIN)) {
                    capture = Capture{true, true, a, 0, ""};
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        if (button("Reset buttons", "Restore default buttons.")) {
            bindings.pad = tables->default_pad;
        }
        binding_problems_box();
    }

    void keyboard_tab() {
        if (!tables_ready()) {
            return;
        }
        const char* tip = "Click to change, right-click to clear. Up to three keys per action.";
        dim_wrapped("Click to change, right-click to clear. Up to three keys per action.");
        ImGui::Spacing();
        const auto problems = conflicts();
        if (ImGui::BeginTable("##keys", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, label_width() - px(10.0f));
            ImGui::TableSetupColumn("Primary");
            ImGui::TableSetupColumn("Secondary");
            ImGui::TableSetupColumn("Third");
            ImGui::TableHeadersRow();
            for (std::size_t a = 0; a < kActionCount; ++a) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                const bool in_conflict = std::any_of(problems.begin(), problems.end(), [a](const Conflict& c) { return c.action_a == a || c.action_b == a; });
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(in_conflict ? kBad : ImGui::GetStyleColorVec4(ImGuiCol_Text), "%s", kActions[a].label);
                for (std::size_t slot = 0; slot < kKeysPerAction; ++slot) {
                    ImGui::TableNextColumn();
                    const std::uint8_t code = bindings.keys[a][slot];
                    // a slot after an empty one is not offered: the game reads a chord up to its first empty slot
                    if (slot != 0 && bindings.keys[a][slot - 1] == 0) {
                        continue;
                    }
                    const std::string label = (code != 0 ? key_label(tables->key_names[code]) : std::string("+")) + "##k" + std::to_string(a) + "_" + std::to_string(slot);
                    if (button(label.c_str(), tip, -FLT_MIN)) {
                        capture = Capture{true, false, a, slot, ""};
                    }
                    if (code != 0 && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                        assign_key(bindings, a, slot, 0);
                    }
                }
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        if (button("Reset keys", "Restore default keys.")) {
            bindings.keys = tables->default_keys;
        }
        binding_problems_box();
    }

    std::string hotkey_key_text(const HotkeyBinding& binding) const {
        if (binding.key == 0) {
            return "None";
        }
        std::string text;
        if ((binding.mods & kHotkeyCtrl) != 0) {
            text += "Ctrl + ";
        }
        if ((binding.mods & kHotkeyAlt) != 0) {
            text += "Alt + ";
        }
        if ((binding.mods & kHotkeyShift) != 0) {
            text += "Shift + ";
        }
        if (tables && !tables->key_names[binding.key].empty()) {
            return text + key_label(tables->key_names[binding.key]);
        }
        char fallback[16];
        std::snprintf(fallback, sizeof fallback, "key 0x%02X", static_cast<unsigned>(binding.key));
        return text + fallback;
    }

    // The game's own key bindings that use the same key: the hotkey still fires, and so does the action
    std::string hotkey_overlap(const HotkeyBinding& binding) const {
        if (binding.key == 0 || binding.mods != 0) {
            return "";
        }
        for (std::size_t a = 0; a < kActionCount; ++a) {
            if (std::find(bindings.keys[a].begin(), bindings.keys[a].end(), binding.key) != bindings.keys[a].end()) {
                return kActions[a].label;
            }
        }
        return "";
    }

    // How long a hotkey is held before it fires (HotkeyBinding::hold_ms): the usual choices; a value from the settings file that is none of them is shown as it is
    static constexpr int kHoldValues[] = {0, 250, 500, 1000, 2000, 3000};
    static constexpr const char* kHoldNames[] = {"Tap", "0.25 s", "0.5 s", "1 s", "2 s", "3 s"};

    void hotkeys_tab() {
        dim_wrapped("Click a field and press a key or button combination. Right-click to clear.");
        ImGui::Spacing();
        if (ImGui::BeginTable("##hotkeys", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Hotkey", ImGuiTableColumnFlags_WidthFixed, label_width() - px(10.0f));
            ImGui::TableSetupColumn("Keyboard", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("Controller", ImGuiTableColumnFlags_WidthStretch, 1.3f);
            ImGui::TableSetupColumn("Hold", ImGuiTableColumnFlags_WidthStretch, 0.8f);
            ImGui::TableHeadersRow();
            for (std::size_t h = 0; h < kHotkeyCount; ++h) {
                HotkeyBinding& binding = settings.hotkeys[h];
                ImGui::PushID(static_cast<int>(h));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(kHotkeys[h].label);
                tooltip(kHotkeys[h].note);
                ImGui::TableNextColumn();
                const std::string overlap = hotkey_overlap(binding);
                const std::string key_tip = overlap.empty() ? std::string("Click and press a key. Ctrl, Alt and Shift combinations work. Right-click to clear.")
                                                            : "Also bound in-game to " + overlap + ". Both will trigger.";
                if (!overlap.empty()) {
                    ImGui::PushStyleColor(ImGuiCol_Text, kNote);
                }
                if (button((hotkey_key_text(binding) + "##key").c_str(), key_tip.c_str(), -FLT_MIN)) {
                    capture = Capture{};
                    capture.active = true;
                    capture.hotkey = static_cast<int>(h);
                }
                if (!overlap.empty()) {
                    ImGui::PopStyleColor();
                }
                if (binding.key != 0 && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    binding.key = 0;
                    binding.mods = 0;
                }
                ImGui::TableNextColumn();
                if (button((hotkey_pad_name(binding.pad) + "##pad").c_str(), "Click, press the buttons together, then release. Right-click to clear.", -FLT_MIN)) {
                    capture = Capture{};
                    capture.active = true;
                    capture.pad = true;
                    capture.hotkey = static_cast<int>(h);
                }
                if (binding.pad != 0 && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    binding.pad = 0;
                }
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-FLT_MIN);
                {
                    char custom[24];
                    std::snprintf(custom, sizeof custom, "%.2f s", binding.hold_ms / 1000.0);
                    int chosen = -1;
                    for (int k = 0; k < 6; ++k) {
                        chosen = binding.hold_ms == kHoldValues[k] ? k : chosen;
                    }
                    if (ImGui::BeginCombo("##hold", chosen >= 0 ? kHoldNames[chosen] : custom)) {
                        for (int k = 0; k < 6; ++k) {
                            if (ImGui::Selectable(kHoldNames[k], chosen == k)) {
                                binding.hold_ms = kHoldValues[k];
                            }
                        }
                        ImGui::EndCombo();
                    }
                }
                tooltip("How long to hold before it triggers.");
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        if (button("Reset hotkeys", "Restore default hotkeys.")) {
            for (std::size_t h = 0; h < kHotkeyCount; ++h) {
                settings.hotkeys[h] = default_hotkey(static_cast<Hotkey>(h));
            }
        }
    }

    void audio_tab() {
        section("Volume");
        slider_row("Music", "Music volume at launch. Can also be changed in-game.", settings.music_level, 0, 10);
        slider_row("Sound effects", "Sound effects volume at launch. Can also be changed in-game.", settings.sfx_level, 0, 10);

        section("Custom soundtrack");
        check_row("Enabled", "Play your own .bik songs and music packs from Mods\\Music.",
                  settings.custom_music);
        ImGui::BeginDisabled(!settings.custom_music);
        check_row("Shuffle", nullptr, settings.music_shuffle);
        check_row("Include original soundtrack", nullptr, settings.music_include_default);
        if (!music_scanned) {
            rescan_music();
        }
        std::vector<std::string> off = opentony::music::split_list(settings.music_folders_off);
        std::size_t songs = 0;
        row("Folders", "Uncheck a folder to exclude it.");
        ImGui::BeginGroup();
        for (const opentony::music::Folder& folder : music_folders) {
            bool on = !opentony::music::is_off(off, folder.name);
            std::string place = folder.name == "." ? std::string("Mods\\Music") : "Mods\\Music\\" + folder.name;
            std::replace(place.begin(), place.end(), '/', '\\');
            const std::string label = (folder.pack_name.empty() ? place : folder.pack_name) + "##music:" + folder.name;
            if (ImGui::Checkbox(label.c_str(), &on)) {
                off.erase(std::remove(off.begin(), off.end(), folder.name), off.end());
                if (!on) {
                    off.push_back(folder.name);
                }
                settings.music_folders_off = opentony::music::join_list(off);
            }
            tooltip(place.c_str());
            ImGui::SameLine();
            ImGui::TextColored(kDim, "%zu song%s", folder.tracks.size(), folder.tracks.size() == 1 ? "" : "s");
            songs += on ? folder.tracks.size() : 0;
        }
        if (music_folders.empty()) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kDim, "No songs in Mods\\Music");
            tooltip("Add .bik songs or music packs to Mods\\Music, then Rescan.");
        } else if (songs == 0) {
            ImGui::TextColored(kNote, "No songs selected. The soundtrack will play.");
        }
        if (button("Open folder")) {
            std::error_code ec;
            fs::create_directories(music_root(), ec);
            open_in_explorer(music_root());
        }
        ImGui::SameLine();
        if (button("Rescan")) {
            rescan_music();
        }
        ImGui::EndGroup();
        ImGui::EndDisabled();
    }

    // the custom soundtrack's folders (src/launcher/music_library.hpp), read when the Audio tab is first shown and on Rescan
    std::vector<opentony::music::Folder> music_folders;
    bool music_scanned = false;
    fs::path music_root() const { return where.mods() / "Music"; }
    void rescan_music() {
        music_folders = opentony::music::scan(music_root());
        music_scanned = true;
    }

    void gameplay_tab() {
        section("Skating");
        combo_row("Autokick", "Keeps the skater rolling without pushing. Game setting uses the in-game option.", settings.autokick, kSwitchOptions.data(),
                  kSwitchOptions.size());
        static const char* const kCameras[] = {"Default (close)", "Alternate (far)"};
        combo_row("Starting camera", "The camera used at the start of each level.", settings.default_camera, kCameras, 2);

        section("Game");
        check_row("Pause when unfocused", "Pause when the game window loses focus.", settings.pause_on_focus_loss);
        check_row("Intro movies", "Play the intro movies at startup.", settings.play_movies);

        section("Unlocks");
        check_row("All cheats", "Unlock every cheat in Options > Cheats. Does not affect your save.", settings.unlock_cheats);
        check_row("All movies", "Unlock every movie in Options > Movies. Does not affect your save.", settings.unlock_movies);
    }

    // ------------------------------------------------------------ upscaled textures (docs/LAUNCHER.md, "Upscaled textures")

    upscale::Options upscale_options() const {
        upscale::Options o = upscale_setup::chosen_options();
        o.scale = upscale_scale;
        return o;
    }

    const upscale_setup::State& upscale_state() {
        if (!upscale_state_valid) {   // counted when the tab or the panel is drawn first, and again after a task: not every frame
            upscale_state_cached = upscale_setup::state(where.upscaler(), where.texture_dump(), where.upscaled(), upscale_options());
            upscale_state_valid = true;
        }
        return upscale_state_cached;
    }

    // the upscaled set has been made and the filtering it needs is on (Enhanced's own)
    bool upscaled_set_usable() {
        return upscale_setup::set_exists(upscale_state()) && settings.texture_filter == 1 && settings.anisotropy != 0;
    }

    void upscaled_rows() {
        const upscale_setup::State& st = upscale_state();
        const bool have = upscale_setup::set_exists(st);
        const bool detail = settings.texture_filter == 1 && settings.anisotropy != 0;
        const char* tip = !have    ? "Generate textures first with Upscale textures..."
                          : !detail ? "Requires Smooth texture filtering and anisotropic filtering."
                                    : "Use the high-resolution texture set. At 4x, uses about 190 MB of extra video memory.";
        ImGui::BeginDisabled(!have || !detail);
        check_row("Upscaled textures", tip, settings.upscaled_textures);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (button("Upscale textures...", "Generate, update or delete high-resolution textures.")) {
            open_upscale();
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        if (!have || !detail) {
            ImGui::TextColored(kNote, "%s", !have ? "Not generated" : "Requires Smooth and anisotropic filtering");
        } else {
            ImGui::TextDisabled("%d textures, %.0f MB", st.upscaled, static_cast<double>(st.upscaled_bytes) / 1048576.0);
        }
    }

    // 4x for a picture of 1440 lines or more (1440p, 4K), 2x below (1080p): the resolution the launcher starts the game at, or the desktop's
    int recommended_upscale() const {
        int lines = settings.resolution_y;
        if (lines == 0) {
            const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
            lines = desktop != nullptr ? desktop->h : 1080;
        }
        return lines >= 1440 ? 4 : 2;
    }

    void open_upscale() {
        upscale_state_valid = false;
        if (!upscale_setup::set_exists(upscale_state())) {
            upscale_scale = recommended_upscale();   // no set yet: start on the size for this display
        }
        upscale_panel = true;
    }

    void upscale_popup() {
        if (upscale_panel && !ImGui::IsPopupOpen("Upscale Textures###upscale")) {
            ImGui::OpenPopup("Upscale Textures###upscale");
        }
        const float width = std::min(ImGui::GetMainViewport()->WorkSize.x * 0.8f, px(720.0f));
        ImGui::SetNextWindowSize(ImVec2(width, 0), ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal("Upscale Textures###upscale", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        namespace us = upscale_setup;
        const us::State& st = upscale_state();
        const upscale::Options options = upscale_options();
        const std::vector<us::Fetch> plan = us::download_plan(where.upscaler(), options);
        const bool have = us::set_exists(st);
        ImGui::PushTextWrapPos(width - ImGui::GetStyle().WindowPadding.x);
        ImGui::TextWrapped("Generates high-resolution textures on this PC. World textures are upscaled with an AI model; HUD and menu art are scaled pixel for pixel.");
        ImGui::Spacing();
        ImGui::TextColored(kDim, "%s", "Requires a Vulkan-capable GPU. Takes about 10 to 15 minutes. You can cancel and resume later.");

        section("Status");
        const auto status_row = [this](const char* label, const std::string& value) {
            ImGui::TextUnformatted(label);
            ImGui::SameLine(px(170.0f));
            ImGui::TextUnformatted(value.c_str());
        };
        status_row("Upscaler", st.tool && st.models ? "Installed" : st.tool ? "Model not installed" : "Not installed");
        status_row("Game textures", st.census      ? opentony::scores::thousands(st.dumped) + " found"
                                    : st.dumped > 0 ? opentony::scores::thousands(st.dumped) + " found (scan incomplete)"
                                                    : "Not scanned");
        status_row("Upscaled textures", have ? opentony::scores::thousands(st.upscaled) + " (" + std::to_string(static_cast<long long>(st.upscaled_bytes >> 20)) + " MB)"
                                             : "None");

        section("Scale");
        const int recommended = recommended_upscale();
        const auto scale_option = [&](int scale, const char* label, const char* fits) {
            ImGui::RadioButton(label, &upscale_scale, scale);
            ImGui::SameLine(px(80.0f));
            ImGui::TextUnformatted(fits);
            ImGui::SameLine(px(280.0f));
            ImGui::TextColored(kDim, "about %.0f MB", static_cast<double>(us::estimate_bytes(scale)) / 1048576.0);
            if (scale == recommended) {
                ImGui::SameLine(px(400.0f));
                ImGui::TextColored(kGood, "Recommended for your display");
            }
        };
        scale_option(4, "4x", "1440p and 4K displays");
        scale_option(2, "2x", "1080p displays");

        section("Components");
        const us::Download& t = us::tool();
        const us::ModelPin* m = us::model(options.model_world);
        const auto component = [](const std::string& name, const std::string& detail) {
            ImGui::Bullet();
            ImGui::TextUnformatted(name.c_str());
            ImGui::SameLine();
            ImGui::TextColored(kDim, "%s", detail.c_str());
        };
        component(std::string(t.name), std::string("runs the AI model on your GPU. ") + t.licence + ".");
        if (m != nullptr) {
            component(m->author, std::string("AI model for world textures. ") + m->licence + ", for personal use.");
        }
        if (plan.empty()) {
            ImGui::TextColored(kDim, "%s", "Both are installed.");
        } else {
            ImGui::TextColored(kDim, "Downloaded from GitHub on start (%.0f MB) and verified. Not included with THPSource2.",
                               static_cast<double>(us::download_bytes(plan)) / 1048576.0);
        }
        ImGui::PopTextWrapPos();

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::BeginDisabled(task.running || !check.usable());
        if (button(have ? "Update" : "Start", "Download what's needed, scan the game's textures and upscale them. Progress is kept.",
                   px(120.0f))) {
            start_upscale();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(st.upscaled == 0);
        if (button("Delete", "Delete the upscaled textures. The upscaler is kept, so they can be regenerated without downloading again.")) {
            std::error_code ec;
            fs::remove_all(where.upscaled(), ec);
            settings.upscaled_textures = false;
            upscale_state_valid = false;
            set_status(ec ? "Could not delete " + utf8_of(where.upscaled()) + ": " + ec.message() : "Upscaled textures deleted.", static_cast<bool>(ec));
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (button("Close", nullptr, px(120.0f))) {
            upscale_panel = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void start_upscale() {
        if (!save(true) || !begin_task(Task::Kind::Upscale)) {
            return;
        }
        upscale_panel = false;
        task.upscale.cancel = false;
        task.upscale.phase = 0;
        task.upscale.done = 0;
        task.upscale.total = 0;
        const opentony::layout::Layout install = where;
        const fs::path game = game_dir;
        const upscale::Options options = upscale_options();
        const int jobs = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 1, 6);
        task.thread = std::thread([this, install, game, options, jobs] {
            task.ok = run_upscale_task(install, game, options, jobs, [this](const std::string& line) { task.add(line); }, task.upscale, task.error);
            task.running = false;
            task.finished = true;
        });
    }

    // the launcher's score initials (OT_INITIALS): on the Gameplay tab, its one place
    void initials_row() {
        {
            const char* tip = "Default initials for new high scores. Leave empty to use the game's.";
            if (console) {
                arcade_initials(tip);
                return;
            }
            row("Initials", tip);
            char letters[4] = {0, 0, 0, 0};
            std::memcpy(letters, settings.initials.c_str(), (std::min)(settings.initials.size(), std::size_t{3}));
            ImGui::SetNextItemWidth(px(80.0f));
            const auto upper_letters = [](ImGuiInputTextCallbackData* data) -> int {
                const ImWchar c = data->EventChar;
                if (c >= 'a' && c <= 'z') {
                    data->EventChar = static_cast<ImWchar>(c - 'a' + 'A');
                    return 0;
                }
                return (c >= 'A' && c <= 'Z') || c == ' ' ? 0 : 1;   // letters and space only
            };
            if (nav_row >= 0) {
                nav_target(0, nav_row);
            }
            if (ImGui::InputText("##initials", letters, sizeof(letters), ImGuiInputTextFlags_CallbackCharFilter, upper_letters)) {
                settings.initials = letters;
            }
            if (nav_row >= 0) {
                nav_spot(0, nav_row, true);
            }
            tooltip(tip);
            if (!settings.initials.empty() && settings.initials.size() != 3) {
                ImGui::SameLine();
                ImGui::TextColored(kNote, "Enter three letters");
            }
        }
    }

    // ------------------------------------------------------------ the High Scores page (docs/LAUNCHER.md, "Scores"): Saves\highscores.tsv, which the game appends to

    void load_scores() {
        board = opentony::scores::load(where.scores());
        board_loaded = true;
    }

    // ------------------------------------------------------------ the Stats page (docs/LAUNCHER.md, "Stats"): Saves\stats.tsv, which the game appends to

    void load_stats() {
        stat_file = opentony::stats::load(where.stats());
        stat_loaded = true;
    }

    // `keep`: a --page deep link has chosen the sub-page and the open level or skater; otherwise the page opens on the Levels grid, wherever it was left
    void open_stats(bool keep = false) {
        load_stats();   // read each time the page opens, and when the game returns
        if (!keep) {
            stats_sub = 0;
            stats_level = -1;
            stats_skater = -1;
        }
        view = View::Stats;
    }

    // One of the top row's big numbers: its value large, its name small under it
    // one group, so a tooltip after it shows over the number as well as over its label
    void big_number(const char* label, const std::string& value) {
        ImGui::BeginGroup();
        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 2.0f);
        ImGui::TextUnformatted(value.c_str());
        ImGui::PopFont();
        ImGui::TextColored(kDim, "%s", label);
        ImGui::EndGroup();
    }

    // The Stats page's sub-pages (remembered while the launcher runs; --page stats-<name>)
    static constexpr const char* kStatsPages[] = {"Levels", "Skaters", "Tricks", "You"};
    static constexpr int kStatsPageCount = static_cast<int>(std::size(kStatsPages));

    void stats_page() {
        namespace st = opentony::stats;
        ImGui::Spacing();
        const st::Units units = settings.stats_imperial ? st::Units::imperial : st::Units::metric;
        {   // the sub-pages at the left of the row (the units are on Settings > System: [Launcher] StatsUnits)
            const float row_left = ImGui::GetCursorPosX();
            const float row_right = row_left + ImGui::GetContentRegionAvail().x;
            ImGui::BeginGroup();
            if (segmented("##statssub", stats_sub, kStatsPages, kStatsPageCount)) {   // another tab: each opens on its grid, never on a level or skater left open
                stats_level = -1;
                stats_skater = -1;
            }
            ImGui::EndGroup();
            if (stat_file.bad_lines > 0) {
                const std::string skipped = std::to_string(stat_file.bad_lines) + " unreadable line" + (stat_file.bad_lines == 1 ? "" : "s") + " skipped";
                ImGui::SetCursorPosX(std::max(row_left, row_right - ImGui::CalcTextSize(skipped.c_str()).x));
                ImGui::TextColored(kNote, "%s", skipped.c_str());
            }
        }
        ImGui::Spacing();
        ImGui::Spacing();
        if (stat_file.visits.empty()) {   // the tabs still draw every card and tile, empty, so it is plain what fills in
            ImGui::TextColored(kDim, "%s", "No stats yet. Go skate.");
            ImGui::Spacing();
        }
        switch (stats_sub) {
            case 0:
                if (stats_level >= 0) {
                    stats_place_page(true, stats_level, units);
                } else {
                    stats_levels(units);
                }
                break;
            case 1:
                if (stats_skater >= 0) {
                    stats_place_page(false, stats_skater, units);
                } else {
                    stats_skaters(units);
                }
                break;
            case 2: stats_tricks(); break;
            default: stats_overview(units); break;   // You
        }
    }

    // A level's or a skater's page is open: Back and Esc return to the grid of all of them first
    bool stats_back() {
        if (view != View::Stats) {
            return false;
        }
        if (stats_sub == 0 && stats_level >= 0) {
            stats_level = -1;
            return true;
        }
        if (stats_sub == 1 && stats_skater >= 0) {
            stats_skater = -1;
            return true;
        }
        return false;
    }

    // A heading inside the Stats page
    static void stats_heading(const char* text) {
        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.15f);
        ImGui::TextUnformatted(text);
        ImGui::PopFont();
    }

    // A card: a framed box with a small dim title; `body` draws what is in it. Height 0 grows to fit.
    void stats_card(const char* id, const char* title, float height, const std::function<void()>& body) {
        const ImVec4 frame = ImGui::GetStyle().Colors[ImGuiCol_FrameBg];
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(frame.x, frame.y, frame.z, 0.55f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, px(6.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(12.0f), px(10.0f)));
        const ImGuiChildFlags flags = ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | (height <= 0.0f ? ImGuiChildFlags_AutoResizeY : 0);
        if (ImGui::BeginChild(id, ImVec2(-FLT_MIN, height), flags, ImGuiWindowFlags_NoScrollbar)) {
            if (title != nullptr) {   // a level's or a skater's card has none: its name is its heading
                ImGui::TextColored(kDim, "%s", title);
            }
            body();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
    }

    // The colours of the style mix: air, grind, manual, wall, lip, ground
    static ImVec4 style_colour(int k) {
        static const ImVec4 kColours[opentony::stats::kStyleCount] = {ImVec4(0.30f, 0.62f, 0.95f, 1.0f), kAccent, ImVec4(0.36f, 0.74f, 0.40f, 1.0f),
                                                                      ImVec4(0.66f, 0.46f, 0.90f, 1.0f), kGold, ImVec4(0.45f, 0.47f, 0.52f, 1.0f)};
        return kColours[k];
    }

    void stats_overview(opentony::stats::Units units) {
        namespace st = opentony::stats;
        const std::vector<st::Visit>& visits = stat_file.visits;
        // the style mix: the bar alone (no archetype title, taken off 2026-12-03)
        const st::StyleMix mix = st::style_mix(visits);
        style_bar(mix);
        ImGui::Spacing();
        ImGui::Spacing();
        stats_overview_cards(units);
    }

    // The style mix as one stacked bar with its legend (the Overview, a level's and a skater's page)
    void style_bar(const opentony::stats::StyleMix& mix) {
        namespace st = opentony::stats;
        if (mix.any()) {
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x, height = px(18.0f);
            float x = at.x;
            int hovered = -1;
            for (int k = 0; k < st::kStyleCount; ++k) {
                const float w = width * static_cast<float>(mix.millis[k]) / static_cast<float>(mix.total);
                if (w <= 0.0f) {
                    continue;
                }
                draw->AddRectFilled(ImVec2(x, at.y), ImVec2(x + w, at.y + height), ImGui::GetColorU32(style_colour(k)));
                if (ImGui::IsMouseHoveringRect(ImVec2(x, at.y), ImVec2(x + w, at.y + height))) {
                    hovered = k;
                }
                x += w;
            }
            ImGui::Dummy(ImVec2(width, height));
            if (hovered >= 0) {
                ImGui::SetTooltip("%s: %s (%s)", st::kStyleNames[hovered], st::duration_text(mix.millis[hovered]).c_str(),
                                  st::percent_text(mix.permille(static_cast<st::Style>(hovered))).c_str());
            }
            // the legend: each part that has time, its share and its time
            bool first = true;
            for (int k = 0; k < st::kStyleCount; ++k) {
                if (mix.millis[k] <= 0) {
                    continue;
                }
                const std::string text = std::string(st::kStyleNames[k]) + " " + st::percent_text(mix.permille(static_cast<st::Style>(k))) + "  " +
                                         st::moment_text(mix.millis[k]);
                const float need = ImGui::GetFontSize() * 0.8f + px(6.0f) + ImGui::CalcTextSize(text.c_str()).x;
                if (!first) {
                    ImGui::SameLine(0.0f, px(18.0f));
                    if (ImGui::GetContentRegionAvail().x < need) {
                        ImGui::NewLine();
                    }
                }
                first = false;
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const float box = ImGui::GetFontSize() * 0.8f, dy = (ImGui::GetTextLineHeight() - box) * 0.5f;
                draw->AddRectFilled(ImVec2(p.x, p.y + dy), ImVec2(p.x + box, p.y + dy + box), ImGui::GetColorU32(style_colour(k)), px(2.0f));
                ImGui::Dummy(ImVec2(box, ImGui::GetTextLineHeight()));
                ImGui::SameLine(0.0f, px(6.0f));
                ImGui::TextUnformatted(text.c_str());
            }
        }
    }

    void stats_overview_cards(opentony::stats::Units units) {
        namespace st = opentony::stats;
        namespace sc = opentony::scores;
        const std::vector<st::Visit>& visits = stat_file.visits;
        // the four cards
        const float card_h = ImGui::GetTextLineHeightWithSpacing() * 2.0f + ImGui::GetFontSize() * 1.3f + px(26.0f);
        if (ImGui::BeginTable("##cards", 4, ImGuiTableFlags_SizingStretchSame)) {
            const auto card = [&](const char* id, const char* title, const st::Pick& pick, const std::string& detail, const char* tip) {
                ImGui::TableNextColumn();
                stats_card(id, title, card_h, [&]() {
                    if (pick.any) {
                        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.3f);
                        ImGui::TextUnformatted(pick.name.c_str());
                        ImGui::PopFont();
                        ImGui::TextUnformatted(detail.c_str());
                    } else {
                        ImGui::PushTextWrapPos(0.0f);
                        ImGui::TextColored(kDim, "Unlocks after %s.", pick.need.c_str());
                        ImGui::PopTextWrapPos();
                    }
                });
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", tip);
                }
            };
            const st::Pick home = st::home_turf(visits), foe = st::nemesis(visits), trick = st::signature_trick(visits), skater = st::main_skater(visits);
            card("##home", "Home Turf", home, st::duration_text(home.millis) + " skated", "Your most-skated level.");
            card("##nemesis", "Nemesis", foe, st::per_minute_text(foe.value, foe.millis) + " bails a minute (" + sc::thousands(foe.value) + ")",
                 "Highest bail rate (levels with 10+ minutes).");
            card("##trick", "Signature Trick", trick, "landed " + sc::thousands(trick.value) + (trick.value == 1 ? " time" : " times"),
                 "Your most-landed trick.");
            card("##skater", "Main Skater", skater, "Loyalty " + st::percent_text(skater.value) + ", " + st::duration_text(skater.millis),
                 "Your most-played skater.");
            ImGui::EndTable();
        }
        ImGui::Spacing();
        ImGui::Spacing();
        stats_heading("Records");
        stats_records(units);
        ImGui::Spacing();
        ImGui::Spacing();
        // lifetime: every total the file has, as tiles like the records'
        stats_heading("Lifetime");
        ImGui::Spacing();
        const std::vector<st::Row> rows = st::lifetime_rows(visits, units);
        const int columns = std::max(1, static_cast<int>(ImGui::GetContentRegionAvail().x / px(250.0f)));
        const float tile_h = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetFontSize() * 1.5f + px(24.0f);
        if (!rows.empty() && ImGui::BeginTable("##lifetime", columns, ImGuiTableFlags_SizingStretchSame)) {
            for (std::size_t k = 0; k < rows.size(); ++k) {
                ImGui::TableNextColumn();
                ImGui::PushID(static_cast<int>(k));
                stats_card("##total", rows[k].label.c_str(), tile_h, [&]() {
                    ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.5f);
                    ImGui::TextColored(rows[k].value == "-" ? kDim : ImGui::GetStyleColorVec4(ImGuiCol_Text), "%s", rows[k].value.c_str());   // "-": nothing counted yet
                    ImGui::PopFont();
                });
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }

    // ------------------------------------------------------------ the Stats sub-pages S8 to S13 (docs/LAUNCHER.md, "Stats")

    // Today as a day number (the local date), for "standing for N days" and the streaks
    static std::int64_t today_number() {
        const std::time_t now = std::time(nullptr);
        std::tm parts{};
#ifdef _WIN32
        localtime_s(&parts, &now);
#else
        localtime_r(&now, &parts);
#endif
        return opentony::stats::days_from_civil(parts.tm_year + 1900, static_cast<unsigned>(parts.tm_mon + 1), static_cast<unsigned>(parts.tm_mday));
    }

    // "26 Nov 2026" of a visit's date ("2026-11-26 21:04:33"), or the text as it is
    static std::string date_short(const std::string& date) {
        const auto day = opentony::stats::day_number(date);
        return day ? opentony::stats::day_text(*day) : date;
    }

    // "1 bail", "3 bails"
    static std::string count_text(std::int64_t n, const char* one, const char* many) {
        return opentony::scores::thousands(n) + " " + (n == 1 ? one : many);
    }

    // A small tag beside a name: "Main Skater". Drawn centred on the item before it (a heading is taller than the tag), and it takes that item's height,
    // so a second tag beside it lines up the same way
    void stats_tag(const char* text, ImVec4 colour) {
        const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        ImGui::SameLine(0.0f, px(8.0f));
        const ImVec2 size = ImGui::CalcTextSize(text);
        const float pad = px(5.0f), x = ImGui::GetCursorScreenPos().x, y = std::floor((lo.y + hi.y - size.y) * 0.5f);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(ImVec2(x, y - px(1.0f)), ImVec2(x + size.x + pad * 2.0f, y + size.y + px(1.0f)), ImGui::GetColorU32(ImVec4(colour.x, colour.y, colour.z, 0.25f)),
                            px(4.0f));
        draw->AddText(ImVec2(x + pad, y), ImGui::GetColorU32(colour), text);
        ImGui::SetCursorScreenPos(ImVec2(x, lo.y));
        ImGui::Dummy(ImVec2(size.x + pad * 2.0f, hi.y - lo.y));
    }

    // A horizontal bar of `share` (0..1) of the width, with text over it
    // A checklist's mark, a text line square: a green tick for one got, a dim ring for one not got yet
    // A career goal's mark: 0 an empty circle (nobody got it), 1 a filled dot (got by a skater), 2 a tick (got by every pro)
    void stats_mark(int state) {
        if (state != 1) {
            stats_tick(state == 2);
            return;
        }
        const float box = ImGui::GetTextLineHeight();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(at.x + box * 0.5f, at.y + box * 0.5f), box * 0.28f, ImGui::GetColorU32(kGood));
        ImGui::Dummy(ImVec2(box, box));
    }

    void stats_tick(bool got) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float box = ImGui::GetTextLineHeight();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (got) {
            const float t = std::max(px(1.6f), 1.0f);
            const ImVec2 a(at.x + box * 0.18f, at.y + box * 0.52f), b(at.x + box * 0.42f, at.y + box * 0.76f), c(at.x + box * 0.84f, at.y + box * 0.26f);
            draw->AddLine(a, b, ImGui::GetColorU32(kGood), t);
            draw->AddLine(b, c, ImGui::GetColorU32(kGood), t);
        } else {
            draw->AddCircle(ImVec2(at.x + box * 0.5f, at.y + box * 0.5f), box * 0.28f, ImGui::GetColorU32(kDim), 0, std::max(px(1.0f), 1.0f));
        }
        ImGui::Dummy(ImVec2(box, box));
    }

    // `right`: a second, dim text at the bar's right end (the Top ten's "77 times · 94% landed")
    void share_bar(float share, const std::string& text, ImVec4 colour, float width, const std::string& right = std::string()) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight();
        draw->AddRectFilled(at, ImVec2(at.x + width, at.y + h), ImGui::GetColorU32(ImGuiCol_FrameBg), px(3.0f));
        if (share > 0.0f) {
            draw->AddRectFilled(at, ImVec2(at.x + std::max(width * std::min(share, 1.0f), px(2.0f)), at.y + h), ImGui::GetColorU32(colour), px(3.0f));
        }
        draw->AddText(ImVec2(at.x + px(6.0f), at.y), ImGui::GetColorU32(ImGuiCol_Text), text.c_str());
        if (!right.empty()) {
            const float w = ImGui::CalcTextSize(right.c_str()).x;
            const ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_Text);
            draw->AddText(ImVec2(at.x + width - w - px(6.0f), at.y), ImGui::GetColorU32(ImVec4(dim.x, dim.y, dim.z, 0.72f)), right.c_str());
        }
        ImGui::Dummy(ImVec2(width, h));
    }

    // A checklist as chips that wrap to `width`: a landed trick lit, the rest dim; the tip says how often
    void stats_chips(const std::vector<opentony::stats::ChecklistTrick>& tricks, float width) {
        namespace sc = opentony::scores;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float pad_x = px(7.0f), pad_y = px(2.0f), gap = px(4.0f);
        const float h = ImGui::GetTextLineHeight() + pad_y * 2.0f;
        float x = at.x, y = at.y;
        const bool hover_window = ImGui::IsWindowHovered();
        for (const opentony::stats::ChecklistTrick& t : tricks) {
            const float w = ImGui::CalcTextSize(t.label.c_str()).x + pad_x * 2.0f;
            if (x > at.x && x + w > at.x + width) {
                x = at.x;
                y += h + gap;
            }
            const ImVec2 lo(x, y), hi(x + w, y + h);
            const bool lit = t.landed > 0;
            if (lit) {
                draw->AddRectFilled(lo, hi, ImGui::GetColorU32(ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.30f)), px(4.0f));
                draw->AddRect(lo, hi, ImGui::GetColorU32(ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.75f)), px(4.0f));
            } else {
                const ImVec4 frame = ImGui::GetStyle().Colors[ImGuiCol_FrameBg];
                draw->AddRectFilled(lo, hi, ImGui::GetColorU32(ImVec4(frame.x, frame.y, frame.z, frame.w * 0.6f)), px(4.0f));
            }
            draw->AddText(ImVec2(x + pad_x, y + pad_y), ImGui::GetColorU32(lit ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : kDim), t.label.c_str());
            if (hover_window && ImGui::IsMouseHoveringRect(lo, hi)) {
                if (lit) {
                    ImGui::SetTooltip("Landed %s %s", sc::thousands(t.landed).c_str(), t.landed == 1 ? "time" : "times");
                } else {
                    ImGui::SetTooltip("%s", "Not landed yet");
                }
            }
            x += w + gap;
        }
        ImGui::Dummy(ImVec2(width, tricks.empty() ? 0.0f : y + h - at.y));
    }

    // A row of small tiles inside a card, as wide as the card: each a dim label in capitals over its value in gold (a dash, dim, when there is none).
    // With tips, each tile is a button (the hand cursor, a brighter edge, the tip): the tile clicked is returned, else -1.
    int stats_mini_tiles(std::initializer_list<std::pair<const char*, std::string>> tiles, std::initializer_list<const char*> tips = {}) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImFont* heading = g_heading_font != nullptr ? g_heading_font : ImGui::GetFont();
        const ImVec4 gold = light() ? ImVec4(0.60f, 0.42f, 0.02f, 1.0f) : kGold;   // the light theme's gold, dark enough to read on its cream
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float gap = px(6.0f), pad = px(6.0f), small = ImGui::GetFontSize() * 0.8f, big = ImGui::GetFontSize() * 1.1f;
        const float h = pad * 2.0f + small + big + px(2.0f);
        const float w = (ImGui::GetContentRegionAvail().x - gap * static_cast<float>(tiles.size() - 1)) / static_cast<float>(tiles.size());
        float x = at.x;
        int clicked = -1, index = 0;
        const char* const* tip = tips.size() == tiles.size() ? tips.begin() : nullptr;
        for (const auto& [label, value] : tiles) {
            if (label == nullptr) {   // a blank tile: its space kept, so the row lines up with the other levels'
                x += w + gap;
                ++index;
                continue;
            }
            bool hovered = false;
            if (tip != nullptr) {
                ImGui::SetCursorScreenPos(ImVec2(x, at.y));
                ImGui::PushID(index);
                if (ImGui::InvisibleButton("##tile", ImVec2(w, h))) {
                    clicked = index;
                }
                hovered = ImGui::IsItemHovered();
                if (hovered) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    ImGui::SetTooltip("%s", tip[index]);
                }
                ImGui::PopID();
            }
            draw->AddRectFilled(ImVec2(x, at.y), ImVec2(x + w, at.y + h), ImGui::GetColorU32(ImVec4(kGold.x, kGold.y, kGold.z, hovered ? 0.16f : 0.08f)), px(4.0f));
            draw->AddRect(ImVec2(x, at.y), ImVec2(x + w, at.y + h), ImGui::GetColorU32(ImVec4(kGold.x, kGold.y, kGold.z, hovered ? 0.55f : 0.22f)), px(4.0f));
            draw->AddText(ImGui::GetFont(), small, ImVec2(x + pad, at.y + pad), ImGui::GetColorU32(kDim), label);
            const bool none = value == "-";
            // the value shrinks to fit a narrow tile
            float size = big;
            const float room = w - pad * 2.0f;
            const float width = heading->CalcTextSizeA(size, FLT_MAX, 0.0f, value.c_str()).x;
            if (width > room && width > 0.0f) {
                size *= room / width;
            }
            draw->AddText(heading, size, ImVec2(x + pad, at.y + pad + small + px(2.0f) + (big - size)), ImGui::GetColorU32(none ? kDim : gold), value.c_str());
            x += w + gap;
            ++index;
        }
        ImGui::SetCursorScreenPos(at);
        ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, h));
        return clicked;
    }

    // A card's top right: COMPLETION over the share as a whole percent (rounded down, so 100% is all of it) and a thin bar of it; at 100% the number and the
    // bar turn gold (the card puts completion_seal after its name). A level's is level_completion (no badge on a level with nothing to complete), a skater's their Career
    // (skater_career). Drawn over the card's corner, the cursor left where it was.
    void stats_badge(int found, int total) {
        if (total <= 0) {
            return;
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImFont* heading = g_heading_font != nullptr ? g_heading_font : ImGui::GetFont();
        const ImVec4 gold = light() ? ImVec4(0.60f, 0.42f, 0.02f, 1.0f) : kGold;
        const ImVec2 pad = ImGui::GetStyle().WindowPadding;
        const float right = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x - pad.x;
        const float top = ImGui::GetWindowPos().y + pad.y;
        const float small = ImGui::GetFontSize() * 0.8f, big = ImGui::GetFontSize() * 1.15f;
        const char* label = "COMPLETION";
        const bool all = found >= total;
        const std::string value = opentony::stats::percent_of(found, total);
        const float label_w = ImGui::GetFont()->CalcTextSizeA(small, FLT_MAX, 0.0f, label).x;
        const float value_w = heading->CalcTextSizeA(big, FLT_MAX, 0.0f, value.c_str()).x;
        const float width = std::max(label_w, value_w);
        draw->AddText(ImGui::GetFont(), small, ImVec2(right - label_w, top), ImGui::GetColorU32(kDim), label);
        const float y = top + small + px(1.0f);
        draw->AddText(heading, big, ImVec2(right - value_w, y), ImGui::GetColorU32(all ? gold : found > 0 ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : kDim), value.c_str());
        const float bar_y = y + big + px(3.0f), bar_h = px(3.0f);
        draw->AddRectFilled(ImVec2(right - width, bar_y), ImVec2(right, bar_y + bar_h), ImGui::GetColorU32(ImVec4(kGold.x, kGold.y, kGold.z, 0.18f)), bar_h);
        const float share = std::min(1.0f, static_cast<float>(found) / static_cast<float>(total));
        if (share > 0.0f) {
            draw->AddRectFilled(ImVec2(right - width, bar_y), ImVec2(right - width + std::max(width * share, bar_h), bar_y + bar_h),
                                ImGui::GetColorU32(all ? gold : ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.85f)), bar_h);
        }
    }

    // The completion seal: a gold rosette (twelve points), a darker disc with a fine ring and a white tick, centred on `c`
    void completion_seal(ImVec2 c, float r) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec4 gold = light() ? ImVec4(0.60f, 0.42f, 0.02f, 1.0f) : kGold;
        ImVec2 ring[24];
        for (int k = 0; k < 24; ++k) {
            const float a = -1.5707963f + static_cast<float>(k) * 0.2617994f;
            const float rr = (k % 2 == 0 ? 1.0f : 0.84f) * r;
            ring[k] = ImVec2(c.x + std::cos(a) * rr, c.y + std::sin(a) * rr);
        }
        for (int k = 0; k < 24; ++k) {   // triangles from the centre (a star is concave)
            draw->AddTriangleFilled(c, ring[k], ring[(k + 1) % 24], ImGui::GetColorU32(gold));
        }
        draw->AddCircleFilled(c, r * 0.70f, ImGui::GetColorU32(ImVec4(gold.x * 0.82f, gold.y * 0.82f, gold.z * 0.82f, 1.0f)), 32);
        draw->AddCircle(c, r * 0.70f, ImGui::GetColorU32(ImVec4(1.0f, 0.95f, 0.72f, 0.65f)), 32, std::max(px(1.0f), 1.0f));
        const ImVec2 tick[] = {ImVec2(c.x - r * 0.34f, c.y + r * 0.02f), ImVec2(c.x - r * 0.08f, c.y + r * 0.28f), ImVec2(c.x + r * 0.36f, c.y - r * 0.26f)};
        draw->AddPolyline(tick, 3, IM_COL32(255, 255, 255, 255), std::max(px(2.2f), 1.5f));
    }

    // The grid of cards of the Levels and Skaters sub-pages: a click opens the one's page
    void stats_place_cards(const std::vector<opentony::stats::Place>& places, bool levels, opentony::stats::Units units) {
        namespace st = opentony::stats;
        namespace sc = opentony::scores;
        const std::vector<st::Visit>& visits = stat_file.visits;
        if (!board_loaded) {   // a level card's best score and speed run, a skater card's contest medals
            load_scores();
        }
        const int columns = std::max(2, static_cast<int>(ImGui::GetContentRegionAvail().x / px(250.0f)));
        // a level's card has the tiles of its bests, a skater's the signature (no title line: the name is the heading)
        const float tiles_h = px(12.0f) + ImGui::GetFontSize() * 1.9f + px(2.0f) + ImGui::GetStyle().ItemSpacing.y;
        const float card_h = ImGui::GetTextLineHeightWithSpacing() * (levels ? 2.0f : 3.0f) + ImGui::GetFontSize() * 1.15f + px(22.0f) + (levels ? tiles_h : 0.0f);
        if (!ImGui::BeginTable(levels ? "##levelcards" : "##skatercards", columns, ImGuiTableFlags_SizingStretchSame)) {
            return;
        }
        for (const st::Place& p : places) {
            ImGui::TableNextColumn();
            ImGui::PushID(p.id);
            const bool dim = !p.any();
            if (dim) {
                ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.45f);
            }
            stats_card("##card", nullptr, card_h, [&]() {
                ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.15f);
                ImGui::TextUnformatted(p.name.c_str());
                ImGui::PopFont();
                const ImVec2 name_max = ImGui::GetItemRectMax(), name_min = ImGui::GetItemRectMin();
                // the completion, as on the page: a level's gaps, goals and golds (Downhill Jam, the Skate Park, the Warehouse and a park have none: no badge);
                // a skater's career (goals got and contests won with them). The gaps found are on the level's page
                int got = 0, total = 0;
                if (levels) {
                    const st::Completion c = st::level_completion(visits, board.records, p.id);
                    got = c.got();
                    total = c.total();
                } else {
                    const st::Career career = st::skater_career(visits, p.id, board.records);
                    got = career.got;
                    total = career.total;
                }
                stats_badge(got, total);
                if (total > 0 && got >= total) {   // complete: the seal after the name
                    const float r = (name_max.y - name_min.y) * 0.62f;
                    completion_seal(ImVec2(std::floor(name_max.x + px(8.0f) + r) + 0.5f, std::floor((name_min.y + name_max.y) * 0.5f) + 0.5f), r);
                    if (ImGui::IsMouseHoveringRect(ImVec2(name_max.x, name_min.y), ImVec2(name_max.x + px(8.0f) + r * 2.0f, name_max.y))) {
                        ImGui::SetTooltip("%s", levels ? "Level complete: every gap, goal and gold." : "Career complete: every goal and gold.");
                    }
                }
                if (dim) {
                    ImGui::TextColored(kDim, "%s", levels ? "Never skated" : "Never played");
                    return;
                }
                if (levels) {
                    ImGui::TextUnformatted(st::duration_text(p.millis).c_str());
                } else {   // a skater's time and every point scored with them
                    const std::vector<st::Visit> theirs = st::skater_visits(visits, p.id);
                    if (st::has_points(theirs)) {
                        ImGui::Text("%s points", st::points_text(st::total_points(theirs)).c_str());
                    }
                }
                if (levels) {
                    ImGui::TextColored(kDim, "%s bails a minute", st::per_minute_text(p.bails, p.millis).c_str());
                    const std::vector<sc::Record> score = sc::best(board.records, p.id, sc::Board::Scores, 1);
                    const std::vector<sc::Record> speed = sc::best(board.records, p.id, sc::Board::SpeedRuns, 1);
                    const std::int64_t combo = st::level_best_combo(visits, p.id);
                    stats_mini_tiles({{"SCORE", score.empty() ? std::string("-") : sc::thousands(score.front().score)},
                                      {"COMBO", combo < 0 ? std::string("-") : sc::thousands(combo)},
                                      {speed_run_level(p.id) ? "SPEED RUN" : nullptr, speed.empty() ? std::string("-") : sc::run_time(speed.front().time_ms)}});
                } else {
                    const std::vector<st::Visit> mine = st::skater_visits(visits, p.id);
                    const st::Pick trick = st::signature_trick(mine);
                    std::string line = st::duration_text(p.millis) + " skating";   // time first, then distance
                    if (p.has_dist) {
                        line += " \xC2\xB7 " + st::distance_text(p.dist, units);
                    }
                    ImGui::TextColored(kDim, "%s", line.c_str());
                    if (trick.any) {
                        ImGui::TextColored(kDim, "Signature: %s", trick.name.c_str());
                    }
                }
            });
            const bool clicked = p.any() && ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            if (p.any() && ImGui::IsItemHovered()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ImGui::SetTooltip("%s", levels ? "Open the level's page." : "Open the skater's page.");
            }
            if (dim) {
                ImGui::PopStyleVar();
            }
            if (clicked) {
                (levels ? stats_level : stats_skater) = p.id;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    void stats_levels(opentony::stats::Units units) {
        namespace st = opentony::stats;
        const std::vector<st::Place> places = st::level_places(stat_file.visits);
        dim_wrapped("Select a level for details.");
        ImGui::Spacing();
        stats_place_cards(places, true, units);
    }

    void stats_skaters(opentony::stats::Units units) {
        namespace st = opentony::stats;
        const std::vector<st::Place> places = st::skater_places(stat_file.visits);
        dim_wrapped("Select a skater for details.");
        ImGui::Spacing();
        stats_place_cards(places, false, units);
    }

    // A level's or a skater's page: what was done there or with them
    void stats_place_page(bool level, int id, opentony::stats::Units units) {
        namespace st = opentony::stats;
        namespace sc = opentony::scores;
        const std::vector<st::Visit>& all = stat_file.visits;
        const std::vector<st::Visit> mine = level ? st::level_visits(all, id) : st::skater_visits(all, id);
        // a breadcrumb: "Levels › Hangar", the tab's name dim and a link back to the grid (Esc too)
        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.5f);
        ImGui::AlignTextToFramePadding();
        {
            const char* crumb = level ? "Levels" : "Skaters";
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const ImVec2 size = ImGui::CalcTextSize(crumb);
            const float y = at.y + ImGui::GetStyle().FramePadding.y;
            const bool back = ImGui::InvisibleButton("##crumb", ImVec2(size.x, ImGui::GetFrameHeight()));
            const bool hovered = ImGui::IsItemHovered();
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddText(ImVec2(at.x, y), ImGui::GetColorU32(hovered ? kAccent : kDim), crumb);
            if (hovered) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ImGui::SetTooltip("%s", level ? "Back to all levels (Esc)" : "Back to all skaters (Esc)");
            }
            // a chevron drawn, not a glyph (not every font has ›)
            ImGui::SameLine(0.0f, px(12.0f));
            const ImVec2 c = ImGui::GetCursorScreenPos();
            const float ch = size.y * 0.42f, cy = y + size.y * 0.5f, cw = ch * 0.5f;
            const float ct = std::max(px(1.8f), 1.0f);
            draw->AddLine(ImVec2(c.x, cy - ch * 0.5f), ImVec2(c.x + cw, cy), ImGui::GetColorU32(kDim), ct);
            draw->AddLine(ImVec2(c.x + cw, cy), ImVec2(c.x, cy + ch * 0.5f), ImGui::GetColorU32(kDim), ct);
            ImGui::Dummy(ImVec2(cw, ImGui::GetFrameHeight()));
            ImGui::SameLine(0.0f, px(12.0f));
            if (back) {
                ImGui::NewLine();
                ImGui::PopFont();
                (level ? stats_level : stats_skater) = -1;
                return;
            }
        }
        ImGui::TextUnformatted(level ? sc::level_name(id) : sc::skater_name(id));
        ImGui::PopFont();
        if (mine.empty()) {
            ImGui::TextColored(kDim, "%s", level ? "Never skated here yet." : "Never played yet.");
            return;
        }
        ImGui::Spacing();
        const st::Totals t = st::lifetime(mine);
        if (!board_loaded) {
            load_scores();
        }
        // the completion first: a level's gaps, its goals with each skater and its contest's gold with each skater; a skater's career (every goal and the three golds)
        int done = 0, of = 0;
        std::string done_tip;
        if (level) {
            const st::Completion c = st::level_completion(all, board.records, id);
            done = c.got();
            of = c.total();
            if (c.gaps_total > 0) {
                done_tip += "Gaps found: " + std::to_string(c.gaps) + " / " + std::to_string(c.gaps_total) + "\n";
            }
            if (c.goals_total > 0) {
                done_tip += "Goals with each skater: " + std::to_string(c.goals) + " / " + std::to_string(c.goals_total) + "\n";
            }
            if (c.golds_total > 0) {
                done_tip += "Skaters with a gold: " + std::to_string(c.golds) + " / " + std::to_string(c.golds_total) + "\n";
            }
            if (!done_tip.empty()) {
                done_tip.pop_back();   // no blank line at the end
            }
        } else {
            const st::Career career = st::skater_career(all, id, board.records);
            done = career.got;
            of = career.total;
            done_tip = "Career goals and contest golds: " + std::to_string(done) + " / " + std::to_string(of);
        }
        if (ImGui::BeginTable("##placenumbers", (of > 0 ? 1 : 0) + 4, ImGuiTableFlags_SizingStretchSame)) {
            const auto cell = [this](const char* label, const std::string& value) {
                ImGui::TableNextColumn();
                big_number(label, value);
            };
            if (of > 0) {
                cell("Completion", st::percent_of(done, of));
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", done_tip.c_str());
                }
            }
            cell("Time skating", st::duration_text(t.millis));
            if (!level) {
                cell("Total points", st::has_points(mine) ? st::points_text(st::total_points(mine)) : std::string("-"));
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s points scored with this skater (cheats not counted).", sc::thousands(st::total_points(mine)).c_str());
                }
            }
            cell("Sessions", sc::thousands(static_cast<std::int64_t>(st::sessions(mine).size())));
            cell("Distance", t.counters.count("dist") != 0 ? st::distance_text(t.counter("dist"), units) : std::string("-"));
            if (level) {   // a level's pace says something about the level; a skater's mixes every level they skated
                const std::int64_t pace = st::average_speed(mine);
                cell("Average speed", pace >= 0 ? st::speed_text(pace, units) : std::string("-"));
            }
            ImGui::EndTable();
        }
        if (level) {   // the level's bests, as on its card
            if (!board_loaded) {
                load_scores();
            }
            const std::vector<sc::Record> score = sc::best(board.records, id, sc::Board::Scores, 1);
            const std::vector<sc::Record> speed = sc::best(board.records, id, sc::Board::SpeedRuns, 1);
            const std::int64_t combo = st::level_best_combo(all, id);
            ImGui::Spacing();
            // a tile opens the level's leaderboard on its board: Scores, Combos, Speed Runs (every goal)
            const int board_tile = stats_mini_tiles({{"TOP SCORE", score.empty() ? std::string("-") : sc::thousands(score.front().score)},
                                                     {"TOP COMBO", combo < 0 ? std::string("-") : sc::thousands(combo)},
                                                     {speed_run_level(id) ? "SPEED RUN" : nullptr, speed.empty() ? std::string("-") : sc::run_time(speed.front().time_ms)}},
                                                    {"Show this level's top scores.", "Show this level's top combos.", "Show this level's speed runs."});
            if (board_tile >= 0) {
                open_scores();
                board_kind = board_tile == 0 ? 0 : board_tile == 1 ? 3 : 1;
                board_cash = false;
                board_level = id;
                return;
            }
        }
        ImGui::Spacing();
        style_bar(st::style_mix(mine));   // the bar alone (no archetype title)
        ImGui::Spacing();
        ImGui::Spacing();
        // two columns: the tricks and the people or places at the left, the records and the moments at the right
        if (ImGui::BeginTable("##placecols", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_PadOuterX)) {
            ImGui::TableNextColumn();
            stats_heading("Top tricks");
            const std::vector<st::TrickCount> tricks = st::trick_counts(mine);
            const float bar_w = ImGui::GetContentRegionAvail().x - px(8.0f);
            int shown = 0;
            std::int64_t top = 1;   // the bars' scale: the most landed of the tricks shown
            for (const st::TrickCount& tc : tricks) {
                if (tc.landed > 0 && st::is_pick_trick(tc.name)) {
                    top = std::max(top, tc.landed);
                    break;   // the counts come most landed first
                }
            }
            for (const st::TrickCount& tc : tricks) {
                if (tc.landed <= 0 || !st::is_pick_trick(tc.name)) {   // no bonuses or manuals, as the Tricks page's Top ten
                    continue;
                }
                share_bar(static_cast<float>(tc.landed) / static_cast<float>(top), st::shown_name(tc.name), ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.55f), bar_w,
                          sc::thousands(tc.landed) + (tc.landed == 1 ? " time" : " times"));   // as the Tricks page's Top ten
                if (++shown == 5) {
                    break;
                }
            }
            if (shown == 0) {
                ImGui::TextColored(kDim, "%s", "No trick line landed yet.");
            }
            if (st::has_bailed_tricks(mine)) {   // Kryptonite once it has one (no "unlocks after" line before); the specials list was taken off 2026-12-03
                const st::Pick k = st::kryptonite(mine);
                if (k.any) {
                    ImGui::Spacing();
                    ImGui::TextColored(kBad, "Kryptonite");
                    ImGui::SameLine();
                    ImGui::Text("%s: bailed on %s, landed %s", k.name.c_str(), sc::thousands(k.value).c_str(), sc::thousands(k.millis).c_str());
                }
            }
            ImGui::Spacing();
            stats_heading(level ? "Skaters" : "Levels skated");
            const std::vector<st::UseRow> rows = level ? st::skaters_used(mine) : st::levels_skated(mine);
            const std::int64_t most = rows.empty() ? 1 : std::max<std::int64_t>(rows.front().millis, 1);
            int used = 0;
            for (const st::UseRow& r : rows) {
                if (level && used++ == 5) {   // a level's five skaters with the most time there
                    break;
                }
                share_bar(static_cast<float>(r.millis) / static_cast<float>(most), r.name + "  " + st::duration_text(r.millis), ImVec4(0.30f, 0.62f, 0.95f, 0.55f), bar_w);
            }
            if (level && st::level_gap_total(id) > 0) {
                const std::vector<st::GapFound> gaps = st::gaps_found(mine);
                ImGui::Spacing();
                stats_heading(("Gaps found: " + std::to_string(gaps.size()) + " / " + std::to_string(st::level_gap_total(id))).c_str());
                if (gaps.empty()) {
                    ImGui::TextColored(kDim, "%s", "None yet.");
                }
                // the gaps found as tiles, as the trick checklists are (the ones not found stay hidden: the checklist has no names for them); the tip says how often
                std::vector<st::ChecklistTrick> tiles;
                for (const st::GapFound& g : gaps) {
                    tiles.push_back(st::ChecklistTrick{g.name, g.times});
                }
                stats_chips(tiles, bar_w);
            }
            ImGui::TableNextColumn();
            if (!level) {
                stats_career(id);
            }
            if (level && st::level_goals(id) != nullptr) {
                const std::vector<st::GoalRow> goals = st::goal_checklist(mine, id);
                const auto got = std::count_if(goals.begin(), goals.end(), [](const st::GoalRow& g) { return g.got; });
                stats_heading(("Career goals: " + std::to_string(got) + " / " + std::to_string(goals.size())).c_str());
                for (const st::GoalRow& g : goals) {
                    const int who = st::skater_count(g.time.skater_ids);
                    stats_mark(!g.got ? 0 : who >= st::kSkaterCount ? 2 : 1);   // a tick: every skater got it; a dot: someone did
                    ImGui::SameLine(0.0f, px(6.0f));
                    if (!g.got) {
                        ImGui::TextColored(kDim, "%s", g.words.c_str());
                        continue;
                    }
                    ImGui::TextUnformatted(g.words.c_str());
                    ImGui::SameLine(0.0f, px(8.0f));
                    // "fastest 1:42 · 3 / 19 skaters": the fastest in every mode and the skaters who got it (named in the tooltip with who set the fastest)
                    std::string line = g.time.best >= 0 ? "fastest " + st::moment_text(g.time.best) + " \xc2\xb7 " : std::string();
                    line += st::skater_count_text(who);
                    ImGui::TextColored(kDim, "%s", line.c_str());
                    if (ImGui::IsItemHovered()) {
                        std::string names;
                        for (const std::string& name : g.time.skaters) {
                            names += (names.empty() ? "" : ", ") + name;
                        }
                        if (g.time.best >= 0) {
                            ImGui::SetTooltip("Fastest: %s, %s\nGot by %s", g.time.skater_name.c_str(), date_short(g.time.date).c_str(), names.c_str());
                        } else {
                            ImGui::SetTooltip("Got by %s", names.c_str());
                        }
                    }
                }
            }
            if (level && st::is_contest_level(id)) {
                stats_golds(id);
            }
            if (!level || st::level_goals(id) != nullptr || st::is_contest_level(id)) {   // under the goals, the career or the golds
                ImGui::Spacing();
                ImGui::Spacing();
            }
            stats_heading("Records");
            const auto records = st::record_slots(mine);   // every record, a dash until it is set
            if (ImGui::BeginTable("##placerecords", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("##what", ImGuiTableColumnFlags_WidthStretch, 1.2f);
                ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                for (const auto& [key, best] : records) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(st::key_label(key).c_str());
                    ImGui::TableNextColumn();
                    if (!best) {
                        ImGui::TextColored(kDim, "%s", "-");
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("%s", "Not set yet. Cheats disable records.");
                        }
                        continue;
                    }
                    ImGui::TextUnformatted(st::counter_text(key, best->value, units).c_str());
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s, %s%s%s", level ? best->skater_name.c_str() : best->level_name.c_str(), date_short(best->date).c_str(),
                                          best->text.empty() ? "" : "\n", best->text.c_str());
                    }
                }
                ImGui::EndTable();
            }
            ImGui::EndTable();
        }
    }

    // A gold medal drawn at `at`, `size` across (the disc) with its ribbon above it: two crossed bands, a rim, a ring and a star. `lit` false: a dim grey one,
    // the medal still to win.
    void gold_medal(ImVec2 at, float size, bool lit) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const auto col = [lit](ImVec4 c) {
            if (!lit) {
                const float grey = (c.x + c.y + c.z) / 3.0f;
                c = ImVec4(grey, grey, grey, c.w * 0.45f);
            }
            return ImGui::GetColorU32(c);
        };
        const float r = size * 0.5f;
        const float ribbon_h = size * 0.62f, band = size * 0.30f;
        const ImVec2 c(at.x + r, at.y + ribbon_h + r * 0.78f);
        // the ribbon: a red band from the top left to the disc and a blue one from the top right, the red over it
        const ImVec2 tl(at.x + size * 0.06f, at.y), tr(at.x + size * 0.94f, at.y);
        const ImVec2 bottom_l(c.x - band * 0.62f, c.y - r * 0.55f), bottom_r(c.x + band * 0.62f, c.y - r * 0.55f);
        draw->AddQuadFilled(ImVec2(tr.x - band, tr.y), tr, ImVec2(bottom_l.x + band, bottom_l.y), bottom_l, col(ImVec4(0.20f, 0.42f, 0.78f, 1.0f)));
        draw->AddQuadFilled(tl, ImVec2(tl.x + band, tl.y), bottom_r, ImVec2(bottom_r.x - band, bottom_r.y), col(ImVec4(0.82f, 0.20f, 0.22f, 1.0f)));
        draw->AddLine(ImVec2(tl.x + band * 0.5f, tl.y), ImVec2(bottom_r.x - band * 0.5f, bottom_r.y), col(ImVec4(1.0f, 1.0f, 1.0f, 0.35f)), std::max(px(1.2f), 1.0f));
        // the disc: a darker rim, the gold face, a fine ring, a highlight and a five-pointed star
        draw->AddCircleFilled(c, r, col(ImVec4(0.72f, 0.50f, 0.06f, 1.0f)), 48);
        draw->AddCircleFilled(c, r * 0.86f, col(ImVec4(0.96f, 0.76f, 0.20f, 1.0f)), 48);
        draw->AddCircle(c, r * 0.72f, col(ImVec4(0.78f, 0.56f, 0.08f, 1.0f)), 48, std::max(px(1.2f), 1.0f));
        draw->PathArcTo(c, r * 0.78f, 3.45f, 4.55f, 16);
        draw->PathStroke(col(ImVec4(1.0f, 0.95f, 0.70f, 0.75f)), std::max(px(1.6f), 1.0f));
        ImVec2 star[10];
        for (int k = 0; k < 10; ++k) {
            const float a = -1.5707963f + static_cast<float>(k) * 0.6283185f;
            const float rr = (k % 2 == 0 ? 0.46f : 0.19f) * r;
            star[k] = ImVec2(c.x + std::cos(a) * rr, c.y + std::sin(a) * rr);
        }
        for (int k = 0; k < 10; k += 2) {   // five triangles from the centre (a concave polygon fills wrongly in one call)
            draw->AddTriangleFilled(c, star[(k + 9) % 10], star[k], col(ImVec4(0.80f, 0.58f, 0.08f, 1.0f)));
            draw->AddTriangleFilled(c, star[k], star[k + 1], col(ImVec4(0.80f, 0.58f, 0.08f, 1.0f)));
        }
    }

    // A contest level's page: the golds won there and with how many of the roster's skaters (named in the tooltip), beside a medal
    void stats_golds(int level) {
        namespace st = opentony::stats;
        namespace sc = opentony::scores;
        if (!board_loaded) {
            load_scores();
        }
        const st::ContestGolds g = st::contest_golds(board.records, level);
        const float size = ImGui::GetTextLineHeight() * 3.4f;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float height = size * 0.62f + size * 0.5f * 1.78f;
        ImGui::BeginGroup();
        gold_medal(at, size, g.golds > 0);
        ImGui::Dummy(ImVec2(size, height));
        ImGui::SameLine(0.0f, px(14.0f));
        ImGui::BeginGroup();
        const float text_h = ImGui::GetTextLineHeight() * 2.0f + ImGui::GetTextLineHeightWithSpacing();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max((height - text_h) * 0.5f, 0.0f));
        const ImVec4 gold = light() ? ImVec4(0.60f, 0.42f, 0.02f, 1.0f) : kGold;
        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 2.0f);
        if (g.golds > 0) {
            ImGui::TextColored(gold, "%s %s", sc::thousands(g.golds).c_str(), g.golds == 1 ? "gold" : "golds");
        } else {
            ImGui::TextColored(kDim, "%s", "No gold yet");
        }
        ImGui::PopFont();
        ImGui::TextColored(kDim, "%s", st::skater_count_text(st::skater_count(g.skaters)).c_str());
        ImGui::EndGroup();
        ImGui::EndGroup();
        if (ImGui::IsItemHovered()) {
            std::string names;
            for (const int s : g.skaters) {
                names += (names.empty() ? "" : ", ") + std::string(sc::skater_name(s));
            }
            ImGui::SetTooltip("%s", g.skaters.empty() ? "Win the competition here to earn a gold." : ("Gold with " + names).c_str());
        }
    }

    // A skater's page: "Career: 41 / 53", a row a goal level (a bar of the goals got, the ones not got in its tooltip) and a contest (the best medal; gold
    // counts). A click on a row opens that level's page.
    void stats_career(int skater) {
        namespace st = opentony::stats;
        namespace sc = opentony::scores;
        if (!board_loaded) {
            load_scores();
        }
        const st::Career career = st::skater_career(stat_file.visits, skater, board.records);
        stats_heading(("Career: " + std::to_string(career.got) + " / " + std::to_string(career.total)).c_str());
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", "The goals this skater got and the contests won with gold,\nas recorded since the stats began.");
        }
        if (!ImGui::BeginTable("##career", 3, ImGuiTableFlags_SizingStretchProp)) {
            return;
        }
        ImGui::TableSetupColumn("##mark", ImGuiTableColumnFlags_WidthFixed, ImGui::GetTextLineHeight());
        ImGui::TableSetupColumn("##level", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("##done", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        const ImVec4 gold = light() ? ImVec4(0.60f, 0.42f, 0.02f, 1.0f) : kGold;
        int open = -1;
        for (const st::CareerRow& r : career.rows) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const bool done = r.got >= r.total;
            stats_tick(done);
            ImGui::TableNextColumn();
            ImGui::PushID(r.level);
            if (ImGui::Selectable(sc::level_name(r.level), false, ImGuiSelectableFlags_SpanAllColumns)) {
                open = r.level;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                std::string tip;
                if (r.contest) {
                    tip = r.medal.empty() ? "No medal yet." : done ? "Gold." : "Best: " + r.medal + ". Gold counts.";
                } else if (r.missing.empty()) {
                    tip = "All ten goals.";
                } else {
                    tip = "Still to get:";
                    for (const std::string& m : r.missing) {
                        tip += "\n  " + m;
                    }
                }
                ImGui::SetTooltip("%s\nClick for the level's page.", tip.c_str());
            }
            ImGui::PopID();
            ImGui::TableNextColumn();
            if (r.contest) {
                std::string medal = r.medal.empty() ? std::string("No medal") : r.medal;
                medal[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(medal[0])));
                ImGui::TextColored(done ? gold : r.medal.empty() ? kDim : ImGui::GetStyle().Colors[ImGuiCol_Text], "%s", medal.c_str());
            } else {
                // a thin bar of the ten and the count
                const std::string count = std::to_string(r.got) + " / " + std::to_string(r.total);
                const float count_w = ImGui::CalcTextSize("10 / 10").x;
                const float bar_w = std::max(ImGui::GetContentRegionAvail().x - count_w - px(10.0f), px(20.0f));
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const float bar_h = px(4.0f), bar_y = at.y + (ImGui::GetTextLineHeight() - bar_h) * 0.5f;
                ImDrawList* draw = ImGui::GetWindowDrawList();
                draw->AddRectFilled(ImVec2(at.x, bar_y), ImVec2(at.x + bar_w, bar_y + bar_h), ImGui::GetColorU32(ImVec4(kGold.x, kGold.y, kGold.z, 0.18f)), bar_h);
                if (r.got > 0) {
                    const float share = static_cast<float>(r.got) / static_cast<float>(r.total);
                    draw->AddRectFilled(ImVec2(at.x, bar_y), ImVec2(at.x + std::max(bar_w * share, bar_h), bar_y + bar_h), ImGui::GetColorU32(gold), bar_h);
                }
                ImGui::Dummy(ImVec2(bar_w + px(10.0f), ImGui::GetTextLineHeight()));
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::TextColored(done ? gold : r.got > 0 ? ImGui::GetStyle().Colors[ImGuiCol_Text] : kDim, "%s", count.c_str());
            }
        }
        ImGui::EndTable();
        if (open >= 0) {   // the level's page, on the Levels
            stats_sub = 0;
            stats_level = open;
        }
    }

    // The catalog of the game's tricks as the Stats rules take it (null when the game files are not unpacked)
    std::vector<opentony::stats::CatalogTrick> stats_catalog() {
        namespace st = opentony::stats;
        std::vector<st::CatalogTrick> out;
        const TrickCatalog* catalog = tricks_catalog();
        if (catalog == nullptr) {
            return out;
        }
        for (const TrickInfo& t : catalog->tricks()) {
            st::TrickKind kind = st::TrickKind::air;
            switch (t.kind) {
                case thpsource2::TrickKind::Lip: kind = st::TrickKind::lip; break;
                case thpsource2::TrickKind::Grind: kind = st::TrickKind::grind; break;
                case thpsource2::TrickKind::Manual: kind = st::TrickKind::manual; break;
                default: kind = st::TrickKind::air; break;
            }
            static constexpr const char* kGroups[] = {"Flip", "Grab", "Lip", "Grind", "Manual"};   // thpsource2::TrickKind's order
            out.push_back(st::CatalogTrick{t.name, t.label, kind, t.special, kGroups[static_cast<std::size_t>(t.kind)]});
        }
        return out;
    }

    void stats_tricks() {
        namespace st = opentony::stats;
        namespace sc = opentony::scores;
        const std::vector<st::Visit>& visits = stat_file.visits;
        const std::vector<st::TrickCount> counts = st::trick_counts(visits);
        const bool bailed = st::has_bailed_tricks(visits);
        // the cards: Signature, the pony, Kryptonite and Most attempted
        const float card_h = ImGui::GetTextLineHeightWithSpacing() * 2.0f + ImGui::GetFontSize() * 1.3f + px(26.0f);
        if (ImGui::BeginTable("##trickcards", 4, ImGuiTableFlags_SizingStretchSame)) {
            const auto card = [&](const char* id, const char* title, bool any, const std::string& big, const std::string& line, const std::string& need, const char* tip) {
                ImGui::TableNextColumn();
                stats_card(id, title, card_h, [&]() {
                    if (any) {
                        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.3f);
                        ImGui::TextUnformatted(big.c_str());
                        ImGui::PopFont();
                        ImGui::PushTextWrapPos(0.0f);
                        ImGui::TextUnformatted(line.c_str());
                        ImGui::PopTextWrapPos();
                    } else {
                        ImGui::PushTextWrapPos(0.0f);
                        ImGui::TextColored(kDim, "Unlocks after %s.", need.c_str());
                        ImGui::PopTextWrapPos();
                    }
                });
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", tip);
                }
            };
            const st::Pick sig = st::signature_trick(visits);
            card("##sig", "Signature Trick", sig.any, sig.name, "landed " + sc::thousands(sig.value) + (sig.value == 1 ? " time" : " times"), sig.need,
                 "Your most-landed trick.");
            const st::Pony pony = st::one_trick_pony(visits);
            card("##pony", "One-Trick Pony index", pony.known, pony.known ? st::percent_text(pony.permille) : std::string(),
                 pony.title + " (" + pony.trick + ")", pony.need,
                 "How much of your game is one trick.");
            const st::Pick kr = st::kryptonite(visits), att = st::most_attempted(visits);
            card("##kryptonite", "Kryptonite", bailed && kr.any, kr.name, "bailed on " + sc::thousands(kr.value) + ", landed " + sc::thousands(kr.millis),
                 bailed ? kr.need : "a session on this version",
                 "The trick you bail on most (5+ bails).");
            card("##attempted", "Most attempted", bailed && att.any, att.name,
                 sc::thousands(att.value) + " tries, " + st::percent_text(att.value > 0 ? (att.millis * 1000 + att.value / 2) / att.value : 0) + " landed",
                 bailed ? att.need : "a session on this version", "The trick you attempt most, landed or bailed.");
            ImGui::EndTable();
        }
        ImGui::Spacing();
        // the split by kind, as one stacked bar; gaps are left out (each level's page has them)
        st::TrickSplit split = st::trick_split(visits);
        split.landed[static_cast<int>(st::TrickKind::gap)] = 0;
        if (split.total() > 0) {   // no heading: the bar and its legend say it (the "What you land" line was taken off 2026-12-03)
            ImGui::Spacing();
            static const ImVec4 kKinds[st::kTrickKindCount] = {ImVec4(0.30f, 0.62f, 0.95f, 1.0f), kAccent, ImVec4(0.36f, 0.74f, 0.40f, 1.0f), kGold,
                                                               ImVec4(0.66f, 0.46f, 0.90f, 1.0f), ImVec4(0.45f, 0.47f, 0.52f, 1.0f), ImVec4(0.90f, 0.40f, 0.55f, 1.0f)};
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x, height = px(16.0f);
            float x = at.x;
            for (int k = 0; k < st::kTrickKindCount; ++k) {
                const float w = width * static_cast<float>(split.landed[k]) / static_cast<float>(split.total());
                if (w > 0.0f) {
                    draw->AddRectFilled(ImVec2(x, at.y), ImVec2(x + w, at.y + height), ImGui::GetColorU32(kKinds[k]));
                    x += w;
                }
            }
            ImGui::Dummy(ImVec2(width, height));
            bool first = true;
            for (int k = 0; k < st::kTrickKindCount; ++k) {
                if (split.landed[k] > 0) {
                    if (!first) {
                        ImGui::SameLine(0.0f, px(16.0f));
                    }
                    first = false;
                    ImGui::TextColored(kKinds[k], "%s %s", st::kTrickKindNames[k], sc::thousands(split.landed[k]).c_str());
                }
            }
            if (split.specials > 0) {
                ImGui::SameLine(0.0f, px(16.0f));
                ImGui::TextColored(kNote, "of them specials %s", sc::thousands(split.specials).c_str());
            }
            ImGui::Spacing();
        }
        // the top ten: bars of landings, the times and (S11 on) the landing rate
        if (ImGui::BeginTable("##trickcols", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_PadOuterX)) {
            ImGui::TableNextColumn();
            stats_heading("Top ten");
            const float bar_w = ImGui::GetContentRegionAvail().x - px(8.0f);
            std::int64_t top = 1;
            int shown = 0;
            for (const st::TrickCount& t : counts) {
                if (t.landed <= 0 || !st::is_pick_trick(t.name)) {   // no bonuses or manuals
                    continue;
                }
                top = std::max(top, t.landed);
                // "Kickflip" at the left, "77 times · 94% landed" at the right (the rate once bails are counted)
                std::string right = sc::thousands(t.landed) + (t.landed == 1 ? " time" : " times");
                if (bailed) {
                    right += " \xc2\xb7 " + st::percent_text(st::landing_rate(t)) + " landed";
                }
                share_bar(static_cast<float>(t.landed) / static_cast<float>(top), st::shown_name(t.name), ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.55f), bar_w, right);
                if (++shown == 10) {
                    break;
                }
            }
            if (shown == 0) {
                ImGui::TextColored(kDim, "%s", "No trick line landed yet.");
            }
            // the specials, under the top ten: every special of the game, lit when landed
            const std::vector<st::CatalogTrick> catalog = stats_catalog();
            const float wide = ImGui::GetContentRegionAvail().x - px(8.0f);
            if (!catalog.empty()) {
                const std::vector<st::ChecklistTrick> specials = st::special_checklist(visits, catalog);
                std::int64_t sgot = 0;
                for (const st::ChecklistTrick& t : specials) {
                    sgot += t.landed > 0 ? 1 : 0;
                }
                const std::int64_t sof = static_cast<std::int64_t>(specials.size());
                ImGui::Spacing();
                ImGui::Spacing();
                stats_heading(("Specials: " + std::to_string(sgot) + " / " + std::to_string(sof)).c_str());
                share_bar(sof > 0 ? static_cast<float>(sgot) / static_cast<float>(sof) : 0.0f, st::percent_text(sof > 0 ? (sgot * 1000 + sof / 2) / sof : 0),
                          ImVec4(kGold.x, kGold.y, kGold.z, 0.55f), wide);
                ImGui::Spacing();
                stats_chips(specials, wide);
            }
            ImGui::TableNextColumn();
            if (catalog.empty()) {
                stats_heading("Tricks");
                ImGui::TextColored(kDim, "%s", "Launch the game once to load the trick list.");
            } else {
                // every ordinary trick of the game (manuals left out: they link the others), by the menu's pages, lit when landed
                const std::vector<st::ChecklistGroup> groups = st::trick_checklist(visits, catalog);
                std::int64_t got = 0, of = 0;
                for (const st::ChecklistGroup& g : groups) {
                    got += g.got();
                    of += static_cast<std::int64_t>(g.tricks.size());
                }
                stats_heading(("Tricks: " + std::to_string(got) + " / " + std::to_string(of)).c_str());
                share_bar(of > 0 ? static_cast<float>(got) / static_cast<float>(of) : 0.0f, st::percent_text(of > 0 ? (got * 1000 + of / 2) / of : 0),
                          ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.55f), wide);
                for (const st::ChecklistGroup& g : groups) {
                    ImGui::Spacing();
                    ImGui::TextColored(kDim, "%s  %lld / %d", g.title.c_str(), static_cast<long long>(g.got()), static_cast<int>(g.tricks.size()));
                    stats_chips(g.tricks, wide);
                }
            }
            ImGui::EndTable();
        }
    }

    // Personal bests: a tile per record (its value, then where, who and when), as dense as the Lifetime tiles
    void stats_records(opentony::stats::Units units) {
        namespace st = opentony::stats;
        const auto records = st::record_slots(stat_file.visits);   // every record, a dash until it is set
        // at most three across: the nine records make a full 3 x 3
        const int columns = std::clamp(static_cast<int>(ImGui::GetContentRegionAvail().x / px(250.0f)), 1, 3);
        const float tile_h = ImGui::GetTextLineHeightWithSpacing() * 3.0f + ImGui::GetFontSize() * 1.5f + px(24.0f);
        if (!ImGui::BeginTable("##records", columns, ImGuiTableFlags_SizingStretchSame)) {
            return;
        }
        for (const auto& [key, best] : records) {
            ImGui::TableNextColumn();
            ImGui::PushID(key.c_str());
            stats_card("##record", st::key_label(key).c_str(), tile_h, [&]() {
                ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.5f);
                if (!best) {
                    ImGui::TextColored(kDim, "%s", "-");
                    ImGui::PopFont();
                    ImGui::TextColored(kDim, "%s", "Not set yet");
                    return;
                }
                ImGui::TextUnformatted(st::counter_text(key, best->value, units).c_str());
                ImGui::PopFont();
                ImGui::TextColored(kDim, "%s", best->level_name.c_str());   // where, then who and when: two short lines, as a tile is narrow
                ImGui::TextColored(kDim, "%s, %s", best->skater_name.c_str(), date_short(best->date).c_str());
            });
            if (best && !best->text.empty() && ImGui::IsItemHovered()) {   // the longest line's tricks
                ImGui::SetTooltip("%s", best->text.c_str());
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    void open_scores() {
        if (!board_loaded) {   // read when the page first opens; the game's return reads it again (poll_task)
            load_scores();
        }
        board_level = kAllLevels;
        view = View::Scores;
    }

    // The page's board a run is on: board_kind's number
    static int board_index(opentony::scores::Mode mode) {
        namespace sc = opentony::scores;
        return mode == sc::Mode::Combo ? 3 : mode == sc::Mode::Competition ? 2 : sc::is_speed_run(mode) ? 1 : 0;
    }

    // a run's number as its board shows it: the time, the judges' total, the points
    static std::string run_value(const opentony::scores::Record& r) {
        namespace sc = opentony::scores;
        return r.mode == sc::Mode::Competition ? sc::judged_text(r.judged) : sc::is_speed_run(r.mode) ? sc::run_time(r.time_ms) : sc::thousands(r.score);
    }

    // After the game returns (scores read): when the session set a new best, the High Scores button gets its gold dot, and opens on that run's board
    void note_banner() {
        namespace sc = opentony::scores;
        const std::vector<sc::Record> fresh = sc::new_bests(board.records, board_before_play);
        score_dot = !fresh.empty();
        if (score_dot) {   // the score board's first, then the speed runs', the competitions', the combos'
            banner_kind = board_index(fresh.front().mode);
            banner_cash = fresh.front().mode == sc::Mode::SpeedRunCash;
        }
    }

    // The page's title and what it is for. The way back is the footer's button (where Quick Start was), the header's icon and title, and Esc.
    void page_title(const char* name, const char* what) {
        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.25f);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);
        ImGui::PopFont();
        if (what[0] != '\0') {
            dim_wrapped(what);
        }
        ImGui::Separator();
    }

    void scores_page() {
        namespace sc = opentony::scores;
        score_dot = false;   // the player is here: the dot has done its work
        ImGui::Spacing();
        // the board: the score runs (career levels, single sessions), the speed runs (by time; every goal, or 100%), the competitions (by the judges' total), the
        // combos (each visit's biggest, any mode)
        static const char* const kBoards[] = {"Scores", "Speed Runs", "Competitions", "Combos"};
        segmented("##boards", board_kind, kBoards, 4);
        const sc::Board kind = board_kind == 1   ? (board_cash ? sc::Board::SpeedRunsCash : sc::Board::SpeedRuns)
                               : board_kind == 2 ? sc::Board::Competitions
                               : board_kind == 3 ? sc::Board::Combos
                                                 : sc::Board::Scores;
        ImGui::Spacing();
        // the second row: the speed runs' two kinds (nothing to choose on the other boards), the level, and at the right the file's folder
        const float row_right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        if (board_kind == 1) {
            static const char* const kSpeedKinds[] = {"All goals", "100%"};
            int cash = board_cash ? 1 : 0;
            if (segmented("##speedkind", cash, kSpeedKinds, 2)) {
                board_cash = cash == 1;
            }
            ImGui::SameLine(0.0f, px(24.0f));
        }
        {
            bool custom_park = false;
            for (const sc::Record& r : board.records) {
                custom_park = custom_park || r.level == sc::kCustomParkLevel;
            }
            const std::size_t levels = custom_park || board_level == sc::kCustomParkLevel ? sc::kLevelNames.size() : sc::kLevelNames.size() - 1;
            static const auto names = [] {   // All, then the levels: the combo's index is board_level + 1
                std::array<const char*, sc::kLevelNames.size() + 1> out{"All"};
                std::copy(sc::kLevelNames.begin(), sc::kLevelNames.end(), out.begin() + 1);
                return out;
            }();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Level");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(px(260.0f));
            int shown = board_level + 1;
            if (combo("##level", shown, names.data(), levels + 1)) {
                board_level = shown - 1;
            }
            // one level shown (from the list, or a row clicked on All): straight back to every level's best, beside the list
            if (board_level != kAllLevels) {
                ImGui::SameLine();
                if (button("Back to All", "Show all levels.")) {
                    board_level = kAllLevels;
                }
            }
        }
        if (board.bad_lines > 0) {   // what was skipped in Saves/highscores.tsv, at the right of the row
            const std::string skipped = std::to_string(board.bad_lines) + " unreadable line" + (board.bad_lines == 1 ? "" : "s") + " skipped";
            ImGui::SameLine();
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), row_right - ImGui::CalcTextSize(skipped.c_str()).x));
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kNote, "%s", skipped.c_str());
        }
        ImGui::Spacing();

        {   // the runs of the session that just ended, record or not, newest first: each with where it stands on its level (the board below shows only the best)
            const std::vector<sc::Record> session = sc::session_runs(board.records, board_before_play);
            if (!session.empty()) {
                ImGui::TextColored(kDim, "This session");
                constexpr std::size_t kSessionRows = 5;
                for (std::size_t k = 0; k < session.size() && k < kSessionRows; ++k) {
                    const sc::Record& r = session[session.size() - 1 - k];
                    const sc::Placing at = sc::placing(board.records, r);
                    std::string value = run_value(r);
                    if (r.mode == sc::Mode::Combo && r.tricks >= 0) {
                        value += " (" + std::to_string(r.tricks) + (r.tricks == 1 ? " trick)" : " tricks)");
                    }
                    static const char* const kKinds[] = {"Run", "Speed run", "Competition", "Combo"};
                    const char* kind_text = r.mode == sc::Mode::SpeedRunCash ? "100% speed run" : kKinds[board_index(r.mode)];
                    if (at.rank == 1) {
                        ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
                    }
                    ImGui::Text("%s: %s on %s  -  #%d of %d  -  %s, %s", kind_text, value.c_str(), r.level_name.c_str(), at.rank, at.of, r.initials.c_str(), r.skater_name.c_str());
                    if (at.rank == 1) {
                        ImGui::PopStyleColor();
                    }
                }
                if (session.size() > kSessionRows) {
                    ImGui::TextColored(kDim, "and %d earlier", static_cast<int>(session.size() - kSessionRows));
                }
                ImGui::Spacing();
            }
        }

        ImGui::BeginChild("##board_area", ImVec2(0, 0));
        bool none = true;   // nothing on this board yet (no file, or none of its runs)
        for (const sc::Record& r : board.records) {
            none = none && !sc::on_board(r, kind);
        }
        const bool all = board_level == kAllLevels;
        std::vector<sc::Record> rows;
        if (!none && all) {   // the best run of each level, best first; a row opens its level's table
            rows = sc::best_per_level(board.records, kind);
            std::stable_sort(rows.begin(), rows.end(), [kind](const sc::Record& a, const sc::Record& b) { return sc::better_on(kind, a, b); });
        } else if (!none) {
            rows = sc::best(board.records, board_level, kind, kBoardRows);
        }
        const bool ranked = true;   // (every view is a ranking since Recent went)
        const bool level_column = all;
        const bool competition = kind == sc::Board::Competitions;
        const bool speed = kind == sc::Board::SpeedRuns || kind == sc::Board::SpeedRunsCash;
        const bool combos = kind == sc::Board::Combos;
        if (rows.empty()) {
            const char* empty = kind == sc::Board::Scores ? "No scores yet. Finish a Single Session or career level."
                                : speed                   ? "No speed runs yet. Try a Goals Speed Run from Quick Start."
                                : combos                  ? "No combos yet. Land one in any mode."
                                                          : "No competitions yet. Enter one in Career or from Quick Start.";
            ImGui::TextColored(kDim, "%s", none ? empty : "No entries on this level.");
        } else {
            const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
            if (ImGui::BeginTable("##board", 5 + (ranked ? 1 : 0) + (level_column ? 1 : 0) + (competition ? 2 : 0) + (combos ? 1 : 0), flags)) {
                ImGui::TableSetupScrollFreeze(0, 1);
                if (ranked) {
                    ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, px(28.0f));
                }
                if (level_column) {
                    ImGui::TableSetupColumn("Level", ImGuiTableColumnFlags_WidthStretch, 1.4f);
                }
                ImGui::TableSetupColumn("Initials", ImGuiTableColumnFlags_WidthFixed, px(64.0f));
                if (competition) {
                    ImGui::TableSetupColumn("Total", ImGuiTableColumnFlags_WidthFixed, px(64.0f));
                    ImGui::TableSetupColumn("Medal", ImGuiTableColumnFlags_WidthFixed, px(64.0f));
                }
                ImGui::TableSetupColumn(speed ? "Time" : competition ? "Best heat" : combos ? "Combo" : "Score", ImGuiTableColumnFlags_WidthFixed, px(90.0f));
                if (combos) {
                    ImGui::TableSetupColumn("Tricks", ImGuiTableColumnFlags_WidthFixed, px(64.0f));
                }
                ImGui::TableSetupColumn("Skater", ImGuiTableColumnFlags_WidthStretch, 1.2f);
                ImGui::TableSetupColumn("Date", ImGuiTableColumnFlags_WidthFixed, px(160.0f));   // "2026-11-15 21:04:33" whole
                ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, px(40.0f));
                ImGui::TableHeadersRow();
                int open_level = kAllLevels;
                for (std::size_t k = 0; k < rows.size(); ++k) {
                    const sc::Record& r = rows[k];
                    const bool fresh = r.order >= board_before_play;   // from the session that just ended
                    ImGui::TableNextRow();
                    if (fresh) {
                        ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
                    }
                    ImGui::TableNextColumn();
                    if (all) {   // the whole row is the level's link
                        ImGui::PushID(static_cast<int>(k));
                        char rank[16];
                        std::snprintf(rank, sizeof rank, "%d", static_cast<int>(k + 1));
                        if (ImGui::Selectable(rank, false, ImGuiSelectableFlags_SpanAllColumns)) {
                            open_level = r.level;
                        }
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        }
                        tooltip("Show this level's leaderboard.");
                        ImGui::PopID();
                    } else if (ranked) {
                        ImGui::Text("%d", static_cast<int>(k + 1));
                    }
                    if (level_column) {
                        if (ranked) {
                            ImGui::TableNextColumn();
                        }
                        ImGui::TextUnformatted(r.level_name.c_str());
                    }
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(r.initials.c_str());
                    if (competition) {
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(sc::judged_text(r.judged).c_str());
                        ImGui::TableNextColumn();
                        std::string medal = r.medal.empty() || r.medal == "none" ? std::string("-") : r.medal;
                        medal[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(medal[0])));
                        ImGui::TextUnformatted(medal.c_str());
                    }
                    ImGui::TableNextColumn();
                    const std::string score = speed ? sc::run_time(r.time_ms) : sc::thousands(r.score);
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetColumnWidth() - ImGui::CalcTextSize(score.c_str()).x);
                    ImGui::TextUnformatted(score.c_str());
                    if (combos) {
                        ImGui::TableNextColumn();
                        const std::string tricks = r.tricks >= 0 ? std::to_string(r.tricks) : std::string("-");
                        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetColumnWidth() - ImGui::CalcTextSize(tricks.c_str()).x);
                        ImGui::TextUnformatted(tricks.c_str());
                    }
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(r.skater_name.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(r.date.c_str());
                    ImGui::TableNextColumn();
                    if (fresh) {
                        ImGui::TextUnformatted("New");
                        ImGui::PopStyleColor();
                    }
                }
                ImGui::EndTable();
                if (open_level != kAllLevels) {
                    board_level = open_level;   // the dropdown follows
                }
            }
        }
        ImGui::EndChild();
    }

    // what the Shuffle boxes picked for the last Quick Start, for the line under the buttons (empty with no box ticked)
    std::string shuffled_last;
    std::string shuffle_summary(const Settings& s) const {
        static constexpr const char* kLooks[] = {"Style A", "Style B", "Style C", "Style D"};
        std::string out;
        const auto add = [&out](const std::string& part) { out += (out.empty() ? "" : ", ") + part; };
        if (s.shuffle_level) {
            add(kLevelNames[static_cast<std::size_t>(s.quick_level)]);
        }
        if (s.shuffle_skater) {
            add(std::string(kSkaterNames[static_cast<std::size_t>(s.quick_skater)]) + (skater_style_count(s.quick_skater) >= 2 ? std::string(" (") + kLooks[s.quick_look] + ")" : ""));
        }
        if (s.shuffle_time_of_day) {
            add(kTimeOfDayNames[static_cast<std::size_t>(s.time_of_day)]);
        }
        if (s.shuffle_weather) {
            add(kWeatherNames[static_cast<std::size_t>(s.weather)]);
        }
        return out;
    }

    // A dropdown row with a Shuffle box at its right: the dropdown narrows so the row ends where the others do, and greys while the box is ticked (it then reads `shuffled`)
    float shuffle_box_width() const {
        return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("Shuffle").x;
    }
    bool shuffle_combo(const char* id, int& value, const char* const* names, std::size_t count, bool shuffled, const char* tip) {
        ImGui::SetNextItemWidth(control_width() - shuffle_box_width() - ImGui::GetStyle().ItemSpacing.x);
        ImGui::PushID(id);
        bool changed = false;
        if (shuffled) {
            ImGui::BeginDisabled();
            if (ImGui::BeginCombo("##v", "Random each start")) {
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
        } else {
            if (nav_row >= 0) {
                nav_target(0, nav_row);
            }
            changed = combo("##v", value, names, count);
            if (nav_row >= 0) {
                nav_spot(0, nav_row, false);
            }
            tooltip(tip);
        }
        ImGui::PopID();
        return changed;
    }
    void shuffle_box(const char* id, bool& value, const char* tip) {
        ImGui::SameLine();
        ImGui::PushID(id);
        if (nav_row >= 0 && value) {   // shuffled: the dropdown is greyed, the box is the row's way in
            nav_target(0, nav_row);
        }
        ImGui::Checkbox("Shuffle", &value);
        if (nav_row >= 0) {
            nav_spot(0, nav_row, true);
        }
        tooltip(tip);
        ImGui::PopID();
    }

    // ------------------------------------------------------------ the home page (Quick Start): the launcher's main menu

    // An item of the home page's columns just drawn: its place, and whether it has the focus
    void nav_spot(int side, int index, bool edge) {
        float& y = nav_now.y[static_cast<std::size_t>(side)][static_cast<std::size_t>(index)];
        if (y < 0.0f) {
            y = (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f;
        }
        if (ImGui::IsItemFocused()) {
            nav_now.side = side;
            nav_now.index = index;
            nav_now.edge = edge;
        }
    }
    // Whether a jump may land there: not on the desktop's initials box (a text box the focus call would start typing in; Console mode's are letter buttons)
    bool jumpable(int side, int index) const { return !(side == 0 && index == 0 && !console); }
    // Before an item a jump may land on
    void nav_target(int side, int index) {
        if (jump_side == side && jump_index == index) {
            ImGui::SetKeyboardFocusHere();
            jump_side = -1;
            jump_index = -1;
        }
    }
    // Left on a way to start, or right at the end of a form row: the menu's own move is tried first; when the focus has not moved two frames on (nothing that
    // way: a row with nothing level beside it), the nearest item on the other side by height takes it
    void home_nav_fallback() {
        if (screen != Screen::Main || view != View::Home || capture.active || initials_edit >= 0 || ImGui::IsAnyItemActive() ||
            ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
            pending_side = -1;
            return;
        }
        const int frame = ImGui::GetFrameCount();
        if (pending_side >= 0 && frame >= pending_frame + 2) {
            if (nav_now.side == pending_side && nav_now.index == pending_index) {
                const int other = 1 - pending_side;
                float best = FLT_MAX;
                for (int k = 0; k < kNavSpots; ++k) {
                    const float y = nav_now.y[static_cast<std::size_t>(other)][static_cast<std::size_t>(k)];
                    if (y >= 0.0f && jumpable(other, k) && std::fabs(y - pending_y) < best) {
                        best = std::fabs(y - pending_y);
                        jump_side = other;
                        jump_index = k;
                    }
                }
            }
            pending_side = -1;
        }
        const auto pressed = [](ImGuiKey a, ImGuiKey b, ImGuiKey c) { return ImGui::IsKeyPressed(a, true) || ImGui::IsKeyPressed(b, true) || ImGui::IsKeyPressed(c, true); };
        // up and down stay in the column: the next row above or below by height (the speed run's pair is one row). Up from the top row is the menu's own move
        // (to the header); down from the bottom row stays put. The focus set here replaces the menu's own move of this frame (SetKeyboardFocusHere submits anew)
        const bool up = pressed(ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp, ImGuiKey_UpArrow);
        const bool down = pressed(ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown, ImGuiKey_DownArrow);
        if ((up || down) && nav_now.side >= 0) {
            const auto& column = nav_now.y[static_cast<std::size_t>(nav_now.side)];
            const float here = column[static_cast<std::size_t>(nav_now.index)];
            int next = -1;
            for (int k = 0; k < kNavSpots; ++k) {
                const float y = column[static_cast<std::size_t>(k)];
                if (y < 0.0f || (down ? y <= here + 1.0f : y >= here - 1.0f)) {
                    continue;
                }
                const float best = next < 0 ? 0.0f : column[static_cast<std::size_t>(next)];
                if (next < 0 || (down ? y < best : y > best)) {
                    next = k;
                }
            }
            if (next >= 0 && !jumpable(nav_now.side, next)) {
                // the desktop's initials box: the focus call would start typing in it; the menu's own move reaches it
            } else if (next >= 0) {
                jump_side = nav_now.side;
                jump_index = next;
            } else if (down) {
                jump_side = nav_now.side;   // the bottom: stay on it
                jump_index = nav_now.index;
            }
            pending_side = -1;
            return;
        }
        if (pending_side < 0 && nav_now.side >= 0 && nav_now.edge) {
            const bool left = pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft, ImGuiKey_LeftArrow);
            const bool right = pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight, ImGuiKey_RightArrow);
            if ((left && nav_now.side == 1) || (right && nav_now.side == 0)) {
                pending_side = nav_now.side;
                pending_index = nav_now.index;
                pending_y = nav_now.y[static_cast<std::size_t>(nav_now.side)][static_cast<std::size_t>(nav_now.index)];
                pending_frame = frame;
            }
        }
    }

    // The home page: who and where on the left (the player, the level, the time and weather), the ways to start on the right, Career first. On a narrow window
    // the two are one column, the ways to start under the form.
    void home_page() {
        if (!board_loaded) {   // the mode buttons' "Best" lines
            load_scores();
        }
        nav_now = HomeNav{};
        for (auto& side : nav_now.y) {
            side.fill(-1.0f);
        }
        // one scrolling area, the two columns a table in it: both are items of one window, so the menu's own left and right moves see both sides
        const float avail = ImGui::GetContentRegionAvail().x;
        ImGui::BeginChild("##homeall", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
        if (avail >= px(760.0f)) {
            ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(px(14.0f), 0.0f));
            if (ImGui::BeginTable("##homecols", 2, ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("##setup", ImGuiTableColumnFlags_WidthStretch, 0.56f);
                ImGui::TableSetupColumn("##modes", ImGuiTableColumnFlags_WidthStretch, 0.44f);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                const float left_top = ImGui::GetCursorPosY();
                const float left_room = ImGui::GetContentRegionAvail().y;
                home_setup(ImGui::GetContentRegionAvail().x);
                if (last_card) {   // the Last run card: at the bottom of the left column, in the room under the form (or under it when there is none)
                    ImGui::Spacing();
                    const float bottom = left_top + left_room - last_card_height() - ImGui::GetStyle().ItemSpacing.y * 2.0f - px(2.0f);
                    ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), bottom));
                    last_run_card(ImGui::GetContentRegionAvail().x);
                    ImGui::Dummy(ImVec2(0.0f, 0.0f));   // the card leaves the cursor set by hand: an item after it, as ImGui wants
                }
                ImGui::TableSetColumnIndex(1);
                home_modes(true);
                ImGui::EndTable();
            }
            ImGui::PopStyleVar();
        } else {
            home_setup(avail);
            ImGui::Spacing();
            if (last_card) {
                last_run_card(ImGui::GetContentRegionAvail().x);
                ImGui::Dummy(ImVec2(0.0f, 0.0f));
                ImGui::Spacing();
            }
            home_modes();
        }
        ImGui::EndChild();
    }

    // The home page's form: the player (initials, skater, style, tricks), the level, and the experimental time of day and weather
    void home_setup(float width) {
        form_label = px(112.0f);
        form_control = std::clamp(width - form_label - px(10.0f), px(220.0f), px(460.0f));
        section("Player");
        nav_row = 0;
        initials_row();
        nav_row = 1;
        row("Skater", nullptr);
        {
            // the custom skaters are not offered (placeholder models until the player makes one)
            const int value = settings.quick_skater;
            ImGui::SetNextItemWidth(control_width() - shuffle_box_width() - ImGui::GetStyle().ItemSpacing.x);
            ImGui::PushID("skater");
            if (settings.shuffle_skater) {
                ImGui::BeginDisabled();
                if (ImGui::BeginCombo("##v", "Random each start")) {
                    ImGui::EndCombo();
                }
                ImGui::EndDisabled();
            } else {
                nav_target(0, 1);
                const bool open = ImGui::BeginCombo("##v", kSkaterNames[static_cast<std::size_t>(value)]);
                nav_spot(0, 1, false);
                if (open) {
                    for (std::size_t k = 0; k < kSkaterNames.size(); ++k) {
                        if (skater_is_custom(static_cast<int>(k))) {
                            continue;
                        }
                        if (ImGui::Selectable(kSkaterNames[k], value == static_cast<int>(k))) {
                            settings.quick_skater = static_cast<int>(k);
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            ImGui::PopID();
            shuffle_box("skater", settings.shuffle_skater, "Random skater each Quick Start.");
        }
        // the style list follows the skater: only the styles that skater has, and nothing to choose with fewer than two
        const int styles = skater_style_count(settings.quick_skater);
        settings.quick_look = std::min(settings.quick_look, styles - 1);
        const float narrow = control_width() - shuffle_box_width() - ImGui::GetStyle().ItemSpacing.x;   // the Style dropdown is as wide as the Skater one above it
        if (settings.shuffle_skater) {
            row("Style", nullptr);
            ImGui::SetNextItemWidth(narrow);
            ImGui::BeginDisabled();
            if (ImGui::BeginCombo("##style_random", "Random each start")) {
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
        } else if (styles >= 2) {
            static constexpr const char* kLooks[] = {"Style A", "Style B", "Style C", "Style D"};
            row("Style", nullptr);
            ImGui::SetNextItemWidth(narrow);
            nav_row = 2;
            nav_target(0, 2);
            combo("##style", settings.quick_look, kLooks, static_cast<std::size_t>(styles));
            nav_spot(0, 2, true);
        }
        nav_row = 3;
        trick_set_row();
        section("Level");
        nav_row = 4;
        row("Level", nullptr);
        shuffle_combo("level", settings.quick_level, kLevelNames.data(), kLevelNames.size(), settings.shuffle_level, nullptr);
        shuffle_box("level", settings.shuffle_level, "Random level each Quick Start.");
        // Experimental (the weather plan): drawn by the game's own program over the level, only for the Quick Start buttons; Career and the rest never get it
        section("Time and weather");
        static constexpr const char* kTimeTip = "Change the lighting and sky. Day to Night Transition runs from morning to night over the session.";
        nav_row = 5;
        row("Time of day", kTimeTip);
        shuffle_combo("time", settings.time_of_day, kTimeOfDayNames.data(), kTimeOfDayNames.size(), settings.shuffle_time_of_day, kTimeTip);
        shuffle_box("time", settings.shuffle_time_of_day, "Random time of day each Quick Start.");
        static constexpr const char* kWeatherTip = "Add overcast skies, rain, snow or sun. Sunny fades out as it gets dark. Indoor levels are unaffected.";
        nav_row = 6;
        row("Weather", kWeatherTip);
        shuffle_combo("weather", settings.weather, kWeatherNames.data(), kWeatherNames.size(), settings.shuffle_weather, kWeatherTip);
        shuffle_box("weather", settings.shuffle_weather, "Random weather each Quick Start.");
        nav_row = -1;
        form_label = 0.0f;
        form_control = 0.0f;
    }

    // The Advanced tab (the settings' last): the weather's finer settings for a Quick Start with a weather or a time of day, every row shown so they can be set
    // before one is chosen (Quick Start's Time of day and Weather are on the home page, Split Screen's on its page)
    void advanced_tab() {
        section("Time of day");
        slider_row("Day length", "Length of a Day to Night Transition in Free Skate. A Goals Speed Run's day is two minutes.", settings.day_length, 2, 30, "%d min");
        section("Rain and snow");
        slider_row("Intensity", "How heavy the rain or snow is.", settings.weather_intensity, 0, 10);
        slider_row("Wind", "Wind strength and direction. 0 is calm.", settings.weather_wind, -10, 10);
        section("Rain");
        slider_row("Wet ground", "Puddles and wet surfaces in the rain. 0 is off.", settings.wet_ground, 0, 10);
        section("Snow");
        slider_row("Snow cover", "Snow that builds up on the ground. 0 is off.", settings.snow_cover, 0, 10);
        // W7: the weather's sound (rain, wind, crickets), made by the program
        section("Sound");
        slider_row("Weather sound", "Rain, wind and, on a clear night outdoors, crickets. 0 is off.", settings.weather_sound, 0, 10);
        ImGui::Spacing();
        dim_wrapped("Applies to Quick Start and Split Screen with a time of day or weather set. Not used in Career.");
    }

    // The chosen level's best on a board, as a mode button's corner shows it ("" none, or the level shuffled)
    std::string best_on_level(opentony::scores::Board kind) const {
        namespace sc = opentony::scores;
        if (settings.shuffle_level) {
            return {};
        }
        const std::vector<sc::Record> top = sc::best(board.records, settings.quick_level, kind, 1);
        if (top.empty()) {
            return {};
        }
        const sc::Record& r = top.front();
        return run_value(r);   // a competition's judges' total, a speed run's time, else the score
    }

    // A way to start, as the home page draws it: a big button with its name, a line of what it is under it, and the level's best at the right. With no best yet,
    // `none` (when given) is there instead, dimmer: what the level is still waiting for ("No high score yet"); a shuffled level has neither
    bool mode_button(const char* id, const char* title, const char* what, const char* best_label, const std::string& best, const ImVec4& colour, const ImVec4& hover, const ImVec4& active,
                     ImVec2 size, float title_scale = 1.3f, const char* none = nullptr) {
        ImGui::PushStyleColor(ImGuiCol_Button, colour);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, active);
        const bool pressed = ImGui::Button(id, size);
        ImGui::PopStyleColor(3);
        const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float pad = px(16.0f);
        const float title_size = ImGui::GetStyle().FontSizeBase * title_scale;
        const float what_size = ImGui::GetStyle().FontSizeBase * 0.92f;
        const float gap = px(2.0f);
        const float y = lo.y + (hi.y - lo.y - (title_size + gap + what_size)) * 0.5f;
        ImGui::PushFont(g_heading_font, title_size);
        draw->AddText(ImVec2(lo.x + pad, y), ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 1.0f)), title);
        ImGui::PopFont();
        ImGui::PushFont(nullptr, what_size);
        draw->AddText(ImVec2(lo.x + pad, y + title_size + gap), ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 0.78f)), what);
        if (!best.empty()) {
            const std::string text = std::string(kLevelNames[static_cast<std::size_t>(settings.quick_level)]) +  " " + best_label + " " + best;   // as "Marseille High Score 27,770"
            const ImVec2 extent = ImGui::CalcTextSize(text.c_str());
            draw->AddText(ImVec2(hi.x - pad - extent.x, y + (title_size - what_size) * 0.5f), ImGui::GetColorU32(ImVec4(1.0f, 0.93f, 0.70f, 0.95f)), text.c_str());
        } else if (none != nullptr && !settings.shuffle_level) {
            const std::string text = std::string(kLevelNames[static_cast<std::size_t>(settings.quick_level)]) + "  \xc2\xb7  " + none;   // as "Marseille  ·  No high score yet"
            const ImVec2 extent = ImGui::CalcTextSize(text.c_str());
            draw->AddText(ImVec2(hi.x - pad - extent.x, y + (title_size - what_size) * 0.5f), ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 0.5f)), text.c_str());
        }
        ImGui::PopFont();
        return pressed;
    }

    // The home page's right column: the Last run card after a game, Career, then the four quick starts and the Together pair. `fit` (the two-column page): the
    // buttons are as tall as lets the whole column show without scrolling (Console mode's sizes on a 16:9 screen), between a low and their usual height
    float modes_fixed = -1.0f;   // the column's height less its buttons' (measured the last frame: the cards, headings, gaps and lines), -1 not yet
    void home_modes(bool fit = false) {
        namespace sc = opentony::scores;
        const float width = ImGui::GetContentRegionAvail().x;
        const float column_top = ImGui::GetCursorPosY();
        const float column_room = ImGui::GetContentRegionAvail().y;
        const bool blocked = tables && bindings_dirty() && !conflicts().empty();
        const bool running = task.kind == Task::Kind::Play && task.running;
        // a short window gets lower buttons, so the column still shows whole: Career's (1.12) and the six others' heights are what scales
        constexpr float kButtons = 1.12f + 6.0f;
        const float tall = ImGui::GetFrameHeight() * 2.3f;
        float height = ImGui::GetFrameHeight() * (ImGui::GetContentRegionAvail().y < px(520.0f) ? 1.95f : 2.3f);
        if (fit && modes_fixed >= 0.0f) {
            height = std::clamp((column_room - modes_fixed - px(2.0f)) / kButtons, ImGui::GetFrameHeight() * 1.6f, tall);
        }
        // whole pixels: ImGui floors each item's position, so a fractional height would change the measured rest of the column with the height itself, and
        // the fit above would chase it from frame to frame (the column shook when the Last run card squeezed the buttons)
        height = std::floor(height);
        const float career_height = std::floor(height * 1.12f);
        ImGui::Spacing();
        ImGui::BeginDisabled(task.running || blocked || !check.usable());
        // Console mode: the way last started has the focus when the page comes back, so A starts it again
        const bool focus = console && focus_home;
        focus_home = false;
        const auto focus_on = [&](int mode) {   // also where a jump from the left column may land (side 1: the mode + 1)
            nav_target(1, mode + 1);
            if (focus && last_mode == mode) {
                ImGui::SetKeyboardFocusHere();
            }
        };
        focus_on(-1);
        if (mode_button("##career", running ? "Running" : "Career", "The original game, menus and saves", "", {}, kCareer, kCareerHover, kCareerActive,
                        ImVec2(width, career_height), 1.5f)) {
            start_play();
        }
        nav_spot(1, 0, true);
        tooltip("Start the full game from the title screen.");
        section("Quick Start");
        tooltip("Jump straight into a level. All levels and skaters unlocked. Your save is not affected.");
        const ImVec2 size(width, height);
        focus_on(0);
        if (mode_button("##free", "Free Skate", "No timer and no goals", "Best Combo", best_on_level(sc::Board::Combos), kGo, kGoHover, kGoActive, size, 1.3f,
                        "No combo yet")) {
            start_play(0);
        }
        nav_spot(1, 1, true);
        tooltip("No timer, no goals. Your best combo is recorded.");
        focus_on(1);
        if (mode_button("##single", "Single Session", "Two minutes for a high score", "High Score", best_on_level(sc::Board::Scores), kGo, kGoHover, kGoActive, size, 1.3f,
                        "No high score yet")) {
            start_play(1);
        }
        nav_spot(1, 2, true);
        tooltip("Two minutes to set a high score.");
        // the speed run needs a level with goals of its own (core/settings.hpp speed_run_level); a competition takes any level
        const bool goals = settings.shuffle_level || speed_run_level(settings.quick_level);   // shuffled: the run picks a level with goals
        if (!goals) {
            speed_run_open = false;
        }
        // the Goals Speed Run opens its two ways to start (every goal, or every goal and the cash) under it; the one clicked there starts the run
        std::string speed_best = best_on_level(sc::Board::SpeedRuns);
        if (const std::string cash = best_on_level(sc::Board::SpeedRunsCash); !cash.empty()) {
            speed_best = (speed_best.empty() ? std::string() : speed_best + "   ") + "100% " + cash;
        }
        ImGui::BeginDisabled(!goals);
        focus_on(2);
        if (mode_button("##speed", "Goals Speed Run", speed_run_open ? "Where does the clock stop?" : "Every goal, against the clock", "Fastest Time", speed_best,
                        speed_run_open ? kGoActive : kGo, kGoHover, kGoActive, size, 1.3f, goals ? "No time yet" : nullptr)) {
            speed_run_open = !speed_run_open;
        }
        if (goals) {   // greyed, it cannot take the focus
            nav_spot(1, 3, true);
        }
        ImGui::EndDisabled();
        tooltip(goals ? "Complete the level's goals as fast as you can."
                      : "This level has no goals. Choose Hangar, School II, New York City, Venice Beach or Philadelphia.");
        if (speed_run_open) {
            const ImVec2 half((width - ImGui::GetStyle().ItemSpacing.x) * 0.5f, ImGui::GetFrameHeight() * 1.6f);
            ImGui::PushStyleColor(ImGuiCol_Button, kGo);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kGoHover);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, kGoActive);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
            nav_target(1, 5);
            if (ImGui::Button("All goals", half)) {
                settings.speed_run_cash = false;
                start_play(2);
            }
            nav_spot(1, 5, true);
            tooltip("Every goal except the 100% goal. No cash required.");
            ImGui::SameLine();
            nav_target(1, 6);
            if (ImGui::Button("Goals and cash", half)) {
                settings.speed_run_cash = true;
                start_play(2);
            }
            nav_spot(1, 6, false);
            tooltip("Every goal and every cash icon.");
            ImGui::PopStyleColor(4);
        }
        focus_on(3);
        if (mode_button("##competition", "Competition", "Three judged one-minute heats", "Highest Rating", best_on_level(sc::Board::Competitions), kGo, kGoHover, kGoActive, size, 1.3f,
                        "Not yet entered")) {
            start_play(3);
        }
        nav_spot(1, 4, true);
        tooltip("Three one-minute heats in front of the judges.");
        // Together: the ways to play with someone else, set apart from the quick starts by a heading and a colour of their own; each opens a page
        ImGui::Spacing();
        section("Together");
        nav_target(1, 8);
        if (focus && last_mode == kLastModeSplit) {
            ImGui::SetKeyboardFocusHere();
        }
        if (mode_button("##split", "Split Screen", "Two players, one screen", "", {}, kSplit, kSplitHover, kSplitActive, size)) {
            view = View::Split;
        }
        chevron();
        nav_spot(1, 8, true);
        tooltip("Trick Attack, Graffiti, Tag, Horse and more for two players.");
        // not made yet: greyed with a "Coming soon" tooltip, as the header's Trophies (no keyboard or pad stop)
        ImGui::BeginDisabled();
        const ImVec4 grey = ImVec4(0.42f, 0.44f, 0.47f, 1.0f);
        mode_button("##network", "Network Play", "Two players, two PCs", "", {}, grey, grey, grey, size);
        ImGui::EndDisabled();
        tooltip("Coming soon.");
        ImGui::EndDisabled();
        if (blocked) {
            ImGui::TextColored(kBad, "%s", "Resolve binding conflicts in Settings > Controls to start.");
        }
        modes_fixed = ImGui::GetCursorPosY() - column_top - career_height - (kButtons - 1.12f) * height;
    }

    // After the game returns: the runs the session wrote (records or not) and how long it was played, for the Last run card
    void note_last_card(const std::string& line) {
        namespace sc = opentony::scores;
        last_card_runs = sc::session_runs(board.records, board_before_play);
        last_card_bests = sc::new_bests(board.records, board_before_play);
        last_card_played.clear();
        if (const std::size_t at = line.find("| played "); at != std::string::npos) {
            const std::size_t from = at + 2;
            const std::size_t end = line.find(" |", from);
            last_card_played = line.substr(from, end == std::string::npos ? std::string::npos : end - from);
        }
        last_card_rounds.clear();
        if (last_mode == kLastModeSplit) {
            std::ifstream in(where.split_rounds(), std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            last_card_rounds = opentony::splitrounds::parse_text(text);
        }
        last_card = !last_card_runs.empty() || !last_card_played.empty() || !last_card_rounds.empty();
    }

    // What a run was, in the card's words
    static const char* run_kind(opentony::scores::Mode mode) {
        namespace sc = opentony::scores;
        switch (mode) {
        case sc::Mode::Career: return "Career run";
        case sc::Mode::SpeedRun: return "Speed run";
        case sc::Mode::SpeedRunCash: return "Speed run (100%)";
        case sc::Mode::Competition: return "Competition";
        case sc::Mode::Combo: return "Best combo";
        default: return "Single session";
        }
    }

    // The Last run card: a gold strip down its left edge; "LAST RUN · played 12 min" and a round x; the session's last result in large type with a "New best"
    // pill, what it was under it ("Speed run · School II · Tony Hawk"); then, under a hairline, the runs before it (up to three) a small row each. A Split Screen's
    // card has its last round as the large line, the rounds before it as rows and the tally under them. The whole card is one button (a click, or A on it, opens
    // the Leaderboard on the last run's board); the x puts it away.
    struct LastCardLayout {
        float pad = 0.0f, strip = 0.0f, title_h = 0.0f, hero_size = 0.0f, hero_h = 0.0f, rule_h = 0.0f, line_h = 0.0f;
        std::size_t rows = 0;   // the small rows under the rule (the tally among them)
        bool hero = false;
        float height = 0.0f;
    };
    LastCardLayout last_card_layout() const {
        namespace sr = opentony::splitrounds;
        LastCardLayout l;
        l.pad = px(14.0f);
        l.strip = px(5.0f);
        l.title_h = ImGui::GetFrameHeight();
        l.line_h = ImGui::GetTextLineHeightWithSpacing();
        l.hero_size = ImGui::GetStyle().FontSizeBase * 1.85f;
        if (!last_card_rounds.empty()) {
            l.hero = true;
            l.rows = std::min<std::size_t>(last_card_rounds.size() - 1, 3) + (sr::tally_text(last_card_rounds).empty() ? 0 : 1);
        } else if (!last_card_runs.empty()) {
            l.hero = true;
            l.rows = std::min<std::size_t>(last_card_runs.size() - 1, 3);
        }
        l.hero_h = l.hero ? px(6.0f) + l.hero_size + px(2.0f) + ImGui::GetTextLineHeight() : px(4.0f) + ImGui::GetTextLineHeight();
        l.rule_h = l.rows > 0 ? px(14.0f) : 0.0f;
        l.height = l.pad * 2.0f + l.title_h + l.hero_h + l.rule_h + static_cast<float>(l.rows) * l.line_h - (l.rows > 0 ? ImGui::GetStyle().ItemSpacing.y : 0.0f);
        return l;
    }
    float last_card_height() const { return last_card_layout().height; }

    void last_run_card(float width) {
        namespace sc = opentony::scores;
        namespace sr = opentony::splitrounds;
        const LastCardLayout l = last_card_layout();
        const ImVec2 min = ImGui::GetCursorScreenPos();
        nav_target(0, 7);   // the left column's last stop, under the form
        ImGui::SetNextItemAllowOverlap();   // the x over it takes the pointer first
        const bool open = ImGui::InvisibleButton("##lastrun", ImVec2(width, l.height)) && !last_card_runs.empty();
        nav_spot(0, 7, true);
        const bool hot = !last_card_runs.empty() && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
        if (!last_card_runs.empty()) {
            tooltip("View in Leaderboard.");
        }
        const ImVec2 max = ImGui::GetItemRectMax();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImFont* heading = g_heading_font != nullptr ? g_heading_font : ImGui::GetFont();
        const float base = ImGui::GetStyle().FontSizeBase;
        const ImVec4 gold = light() ? ImVec4(0.60f, 0.42f, 0.02f, 1.0f) : kGold;
        const auto tint = [&gold](float a) { return ImGui::GetColorU32(ImVec4(gold.x, gold.y, gold.z, a)); };
        const ImU32 dim = ImGui::GetColorU32(kDim);
        const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
        const float rounding = px(8.0f);
        // the card: a gold wash that fades to the right, the strip at the left edge, a fine edge (brighter under the pointer)
        draw->AddRectFilled(min, max, tint(hot ? 0.10f : 0.05f), rounding);
        {
            const float fade_w = std::min(width * 0.55f, px(260.0f));
            const ImVec2 lo(min.x + l.strip, min.y + px(1.0f)), hi(min.x + l.strip + fade_w, max.y - px(1.0f));
            draw->AddRectFilledMultiColor(lo, hi, tint(0.12f), tint(0.0f), tint(0.0f), tint(0.12f));
        }
        draw->AddRectFilled(min, ImVec2(min.x + l.strip, max.y), tint(hot ? 1.0f : 0.85f), rounding, ImDrawFlags_RoundCornersLeft);
        draw->AddRect(min, max, tint(hot ? 0.85f : 0.28f), rounding, hot ? px(1.5f) : px(1.0f));
        const float left = min.x + l.strip + l.pad;
        // the title row: LAST RUN in small gold capitals, then how long it was played
        const float label_size = base * 0.9f;
        const float title_mid = min.y + l.pad + l.title_h * 0.5f;
        draw->AddText(heading, label_size, ImVec2(left, title_mid - label_size * 0.5f), tint(1.0f), "LAST RUN");
        if (!last_card_played.empty()) {
            const float after = left + heading->CalcTextSizeA(label_size, FLT_MAX, 0.0f, "LAST RUN").x + px(8.0f);
            const std::string played = "\xc2\xb7  " + last_card_played;
            draw->AddText(ImVec2(after, title_mid - ImGui::GetFontSize() * 0.5f), dim, played.c_str());
        }
        // the large line and what it was
        float y = min.y + l.pad + l.title_h;
        const auto pill = [&](float x, float mid, const char* text) {   // a gold "New best" pill, centred on `mid`
            const float size = base * 0.8f;
            const ImVec2 t = heading->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
            const float ph = size + px(6.0f);
            const ImVec2 lo(x, mid - ph * 0.5f), hi(x + t.x + px(16.0f), mid + ph * 0.5f);
            draw->AddRectFilled(lo, hi, tint(0.22f), ph * 0.5f);
            draw->AddRect(lo, hi, tint(0.70f), ph * 0.5f);
            draw->AddText(heading, size, ImVec2(lo.x + px(8.0f), mid - size * 0.5f), tint(1.0f), text);
        };
        const auto is_best = [this](const sc::Record& r) {
            return std::any_of(last_card_bests.begin(), last_card_bests.end(), [&r](const sc::Record& b) { return b.order == r.order; });
        };
        const auto round_where = [](const sr::Round& r) {
            const std::string level = r.level >= 0 && r.level < static_cast<int>(kLevelNames.size()) ? kLevelNames[static_cast<std::size_t>(r.level)] : "?";
            return sr::mode_name(r.mode) + " \xc2\xb7 " + level;
        };
        const auto run_where = [](const sc::Record& r) {
            std::string where = std::string(run_kind(r.mode)) + " \xc2\xb7 " + r.level_name;
            if (!r.skater_name.empty()) {
                where += " \xc2\xb7 " + r.skater_name;
            }
            return where;
        };
        if (!l.hero) {
            draw->AddText(ImVec2(left, y + px(4.0f)), dim, "No results recorded for this session.");
        } else {
            std::string big, under;
            bool fresh = false;
            if (!last_card_rounds.empty()) {
                big = sr::round_text(last_card_rounds.back());
                under = round_where(last_card_rounds.back());
            } else {
                const sc::Record& r = last_card_runs.back();
                big = run_value(r);
                under = run_where(r);
                fresh = is_best(r);
            }
            const float hero_y = y + px(6.0f);
            draw->AddText(heading, l.hero_size, ImVec2(left, hero_y), ink, big.c_str());
            if (fresh) {
                pill(left + heading->CalcTextSizeA(l.hero_size, FLT_MAX, 0.0f, big.c_str()).x + px(12.0f), hero_y + l.hero_size * 0.55f, "NEW BEST");
            }
            draw->AddText(ImVec2(left, hero_y + l.hero_size + px(2.0f)), dim, under.c_str());
        }
        y += l.hero_h;
        // the rows before it, under a hairline
        if (l.rows > 0) {
            const float rule_y = std::floor(y + l.rule_h * 0.5f) + 0.5f;
            draw->AddLine(ImVec2(left, rule_y), ImVec2(max.x - l.pad, rule_y), tint(0.25f), 1.0f);
            y += l.rule_h;
            const float value_w = heading->CalcTextSizeA(base, FLT_MAX, 0.0f, "00:00.00").x + px(14.0f);
            const auto row = [&](const std::string& value, const std::string& where, bool best) {
                draw->AddText(heading, base, ImVec2(left, y), ink, value.c_str());
                const float x = left + std::max(value_w, heading->CalcTextSizeA(base, FLT_MAX, 0.0f, value.c_str()).x + px(10.0f));
                draw->AddText(ImVec2(x, y), dim, where.c_str());
                if (best) {
                    const char* mark = "New best";
                    const float w = heading->CalcTextSizeA(base * 0.85f, FLT_MAX, 0.0f, mark).x;
                    draw->AddText(heading, base * 0.85f, ImVec2(max.x - l.pad - w, y + base * 0.08f), tint(1.0f), mark);
                }
                y += l.line_h;
            };
            if (!last_card_rounds.empty()) {
                const std::size_t end = last_card_rounds.size() - 1;
                for (std::size_t k = end > 3 ? end - 3 : 0; k < end; ++k) {
                    row(sr::round_text(last_card_rounds[k]), round_where(last_card_rounds[k]), false);
                }
                const std::string tally = sr::tally_text(last_card_rounds);
                if (!tally.empty()) {
                    draw->AddText(ImVec2(left, y), dim, tally.c_str());
                    y += l.line_h;
                }
            } else {
                const std::size_t end = last_card_runs.size() - 1;
                for (std::size_t k = end; k-- > (end > 3 ? end - 3 : 0);) {   // newest first, under the newest of all
                    row(run_value(last_card_runs[k]), run_where(last_card_runs[k]), is_best(last_card_runs[k]));
                }
            }
        }
        // the x: a round button on the title row, its cross on the pixel grid so it sits in the middle of the circle
        const float d = std::floor(l.title_h * 0.9f);
        const ImVec2 after_card = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(std::floor(max.x - l.pad * 0.65f - d), std::floor(title_mid - d * 0.5f)));
        const bool close = ImGui::InvisibleButton("##dismiss", ImVec2(d, d));
        const bool close_hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        tooltip("Put the card away.");
        const ImVec2 bmin = ImGui::GetItemRectMin();
        const ImVec2 c(bmin.x + d * 0.5f, bmin.y + d * 0.5f);
        draw->AddCircleFilled(c, d * 0.5f, close_hot ? ImGui::GetColorU32(ImGuiCol_FrameBgHovered) : tint(0.10f), 32);
        draw->AddCircle(c, d * 0.5f - 0.5f, tint(close_hot ? 0.75f : 0.35f), 32, 1.0f);
        const float arm = std::floor(d * 0.18f) + 0.5f;
        const ImU32 cross = close_hot ? ink : ImGui::GetColorU32(ImVec4(kDim.x, kDim.y, kDim.z, 1.0f));
        const float thick = std::max(px(1.8f), 1.0f);
        draw->AddLine(ImVec2(c.x - arm, c.y - arm), ImVec2(c.x + arm, c.y + arm), cross, thick);
        draw->AddLine(ImVec2(c.x - arm, c.y + arm), ImVec2(c.x + arm, c.y - arm), cross, thick);
        ImGui::SetCursorScreenPos(after_card);
        if (close) {
            last_card = false;
        } else if (open) {
            const sc::Record& last = last_card_runs.back();
            board_kind = board_index(last.mode);
            board_cash = last.mode == sc::Mode::SpeedRunCash;
            open_scores();
        }
    }

    // ------------------------------------------------------------ trick sets (core/trick_sets.hpp)

    // The Quick Start page's Tricks row: the set every skater gets, or each skater's own, and the editor
    // A chevron at the right of the button just drawn: it opens a page (the Together section's tiles)
    void chevron() {
        const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        const float d = px(7.0f), x = hi.x - px(24.0f), y = (lo.y + hi.y) * 0.5f;
        const ImVec2 points[] = {ImVec2(x - d * 0.5f, y - d), ImVec2(x + d * 0.5f, y), ImVec2(x - d * 0.5f, y + d)};
        ImGui::GetWindowDrawList()->AddPolyline(points, 3, ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 0.9f)), px(2.5f));
    }

    // A trick set chosen for one player of the Split Screen page (empty: the skater's own)
    void split_trick_combo(const char* id, std::string& chosen_name) {
        static constexpr const char* kOwn = "The skater's own";
        const TrickSet* chosen = trick_set_named(chosen_name);
        ImGui::BeginDisabled(tricks_catalog() == nullptr);
        if (ImGui::BeginCombo(id, chosen != nullptr ? chosen->name.c_str() : kOwn)) {
            if (ImGui::Selectable(kOwn, chosen == nullptr)) {
                chosen_name.clear();
            }
            for (const TrickSet& set : trick_sets) {
                if (ImGui::Selectable(set.name.c_str(), chosen == &set)) {
                    chosen_name = set.name;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
    }

    std::string device_text(int player) const {
        return player == 0 ? kPlayerOneDevices[static_cast<std::size_t>(std::clamp(settings.player_one_device, 0, 3))]
                           : kPlayerTwoDevices[static_cast<std::size_t>(std::clamp(settings.player_two_device, 0, 2))];
    }

    // The Split Screen page (the home page's Together tile): the game's own two-player modes with their rules, the level, the layout and both players, then Start.
    // Everything is the page's own ([SplitScreen]); the home page's form does not drive it. Start goes straight into the level as a quick play.
    void split_page() {
        static constexpr const char* kModeTips[kSplitModeCount] = {
            "Skate together. No timer, no score.",
            "The most points in the time limit wins.",
            "Trick on objects to tag them with your colour. Beat a tag with a bigger trick. Most tags wins.",
            "Tag the other player to pass it on. Least time as it wins.",
            "Take turns setting a score in 10 seconds. Fail to beat it and earn a letter. Spell the word and you lose.",
            "Biggest single combo wins. A bail only costs the current combo.",
            "Most unique gaps landed wins. Repeats and bails don't count."};
        const int mode = std::clamp(settings.split_mode, 0, static_cast<int>(kSplitModeCount) - 1);
        const bool horse = mode == kSplitHorse;
        section("Game");
        combo_row("Mode", "Choose a two-player mode.", settings.split_mode, kSplitModeNames.data(), kSplitModeNames.size());
        indent_to_control();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + control_width());
        ImGui::TextColored(kDim, "%s", kModeTips[mode]);
        ImGui::PopTextWrapPos();
        if (split_mode_timed(mode)) {
            combo_row("Time limit", "Length of each round. Replays are only available up to two minutes.",
                      settings.split_time, kSplitTimeNames.data(), kSplitTimeNames.size());
        }
        if (horse) {
            static constexpr const char* kWordTip = "The word to spell, 1 to 10 letters.";
            row("Word", kWordTip);
            char word[16];
            std::snprintf(word, sizeof word, "%s", settings.split_word.c_str());
            if (ImGui::InputText("##word", word, 11, ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_CharsNoBlank)) {
                settings.split_word = word;
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                settings.split_word = normalize_horse_word(settings.split_word);
            }
            tooltip(kWordTip);
        }
        row("Level", nullptr);
        shuffle_combo("splitlevel", settings.split_level, kLevelNames.data(), kLevelNames.size(), settings.split_shuffle_level, nullptr);
        shuffle_box("splitlevel", settings.split_shuffle_level, "Random level each start.");
        note_if(horse, "Horse is played full screen, one turn at a time");
        // the home page's experimental pair, the page's own choices (the Advanced tab's finer rows are shared)
        section("Time and weather");
        static constexpr const char* kTimeTip = "Change the lighting and sky. Day to Night Transition runs from morning to night over the round. Use [ and ] in-game to change the hour.";
        row("Time of day", kTimeTip);
        shuffle_combo("splittime", settings.split_time_of_day, kTimeOfDayNames.data(), kTimeOfDayNames.size(), settings.split_shuffle_time_of_day, kTimeTip);
        shuffle_box("splittime", settings.split_shuffle_time_of_day, "Random time of day each start.");
        static constexpr const char* kWeatherTip = "Add overcast skies, rain, snow or sun. Sunny fades out as it gets dark. Indoor levels are unaffected.";
        row("Weather", kWeatherTip);
        shuffle_combo("splitweather", settings.split_weather, kWeatherNames.data(), kWeatherNames.size(), settings.split_shuffle_weather, kWeatherTip);
        shuffle_box("splitweather", settings.split_shuffle_weather, "Random weather each start.");
        for (int p = 0; p < 2; ++p) {
            SplitPlayer& player = settings.split_players[static_cast<std::size_t>(p)];
            ImGui::PushID(p);
            section(p == 0 ? "Player 1" : "Player 2");
            row("Skater", nullptr);
            if (ImGui::BeginCombo("##skater", kSkaterNames[static_cast<std::size_t>(player.skater)])) {
                for (std::size_t k = 0; k < kSkaterNames.size(); ++k) {
                    if (!skater_is_custom(static_cast<int>(k)) && ImGui::Selectable(kSkaterNames[k], player.skater == static_cast<int>(k))) {
                        player.skater = static_cast<int>(k);
                    }
                }
                ImGui::EndCombo();
            }
            const int styles = skater_style_count(player.skater);
            player.look = std::min(player.look, styles - 1);
            if (styles >= 2) {
                static constexpr const char* kLooks[] = {"Style A", "Style B", "Style C", "Style D"};
                row("Style", nullptr);
                combo("##style", player.look, kLooks, static_cast<std::size_t>(styles));
            }
            static constexpr const char* kTricksTip = "A custom trick set or the skater's own tricks. If both players pick the same skater, they share player 1's set.";
            row("Tricks", kTricksTip);
            split_trick_combo("##tricks", player.trick_set);
            tooltip(kTricksTip);
            static constexpr const char* kHandicapTip = "Every stat starts at max. A handicap lowers all of this skater's stats, down to -7.";
            slider_row("Handicap", kHandicapTip, player.handicap, kHandicapMin, 0, player.handicap == 0 ? "Max" : "%d");
            row("Plays with", "Change in Settings > Controls.");
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(device_text(p).c_str());
            ImGui::SameLine();
            if (button("Change...", "Settings > Controls")) {
                controls_page = p == 0 ? "gamepad" : "player2";
                page = "controls";
                view = View::Settings;
            }
            ImGui::PopID();
        }
        ImGui::Spacing();
        const std::string clash = split_device_clash(settings);
        if (!clash.empty()) {
            ImGui::TextColored(kBad, "%s", clash.c_str());
        }
        if (settings.player_two_device == kPlayerTwoKeyboard && settings.player_one_device != 2 && settings.player_one_device != 3) {
            dim_wrapped("Both players share the keyboard. Player 2's keys are set in Settings > Controls > Player 2. Some keyboards limit how many keys can be held at once.");
        }
        if (settings.split_players[0].skater == settings.split_players[1].skater && settings.split_players[0].trick_set != settings.split_players[1].trick_set) {
            dim_wrapped("Same skater for both players: they share player 1's tricks.");
        }
        ImGui::Spacing();
        const bool blocked = tables && bindings_dirty() && !conflicts().empty();
        ImGui::BeginDisabled(task.running || blocked || !check.usable() || !clash.empty());
        ImGui::PushStyleColor(ImGuiCol_Button, kSplit);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kSplitHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, kSplitActive);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.3f);
        if (ImGui::Button(task.kind == Task::Kind::Play && task.running ? "Running###splitstart" : "Start###splitstart",
                          ImVec2(label_width() + control_width(), ImGui::GetFrameHeight() * 1.8f))) {
            start_play(-1, true);
        }
        ImGui::PopFont();
        ImGui::PopStyleColor(4);
        ImGui::EndDisabled();
        tooltip("Jump straight into the level. Your save is not affected.");
        if (blocked) {
            ImGui::TextColored(kBad, "%s", "Resolve binding conflicts in Settings > Controls to start.");
        }
    }

    // Player two's second key set: a key in it leaves any other action of the set (the game's own keys are not changed: a key in both sets is player two's in a
    // Split Screen). Each action keeps its keys from the first slot on.
    void assign_player_two_key(std::size_t action, std::size_t slot, std::uint8_t code) {
        KeySet& keys = settings.player_two_keys;
        for (auto& chord : keys) {
            for (auto& key : chord) {
                if (key == code) {
                    key = 0;
                }
            }
        }
        if (action < keys.size() && slot < 3) {
            keys[action][slot] = code;
        }
        for (auto& chord : keys) {
            std::array<std::uint8_t, 3> packed{};
            std::size_t n = 0;
            for (const std::uint8_t key : chord) {
                if (key != 0) {
                    packed[n++] = key;
                }
            }
            chord = packed;
        }
    }

    // Controls > Player 2: player two's device in a Split Screen and the second key set
    void player_two_tab() {
        section("Player 2");
        dim_wrapped("Player 2's input device in Split Screen.");
        ImGui::Spacing();
        combo_row("Device", "With the keyboard, player 2 uses the keys below.",
                  settings.player_two_device, kPlayerTwoDevices.data(), kPlayerTwoDevices.size());
        if (const std::string clash = split_device_clash(settings); !clash.empty()) {
            indent_to_control();
            ImGui::TextColored(kBad, "%s", "Player 1 is already using this controller");
        }
        {
            int count = 0;
            SDL_JoystickID* pads = SDL_GetGamepads(&count);
            row("Connected", nullptr);
            if (count == 0) {
                ImGui::TextColored(kDim, "No controller connected");
            } else {
                std::string names;
                for (int k = 0; k < count && k < 2; ++k) {
                    const char* name = SDL_GetGamepadNameForID(pads[k]);
                    names += (k == 0 ? "" : "    ") + std::string("Controller ") + std::to_string(k + 1) + ": " + (name != nullptr ? name : "connected");
                }
                ImGui::TextColored(kGood, "%s", names.c_str());
            }
            SDL_free(pads);
        }
        section("Second key set");
        dim_wrapped("Click to change, right-click to clear. These keys override player 1's in Split Screen. If an input doesn't register, try keys further apart.");
        ImGui::Spacing();
        const char* tip = "Click to change, right-click to clear. Up to three keys per action.";
        if (ImGui::BeginTable("##p2keys", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, label_width() - px(10.0f));
            ImGui::TableSetupColumn("Primary");
            ImGui::TableSetupColumn("Secondary");
            ImGui::TableSetupColumn("Third");
            ImGui::TableHeadersRow();
            for (std::size_t a = 0; a < kActionCount; ++a) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(kActions[a].label);
                for (std::size_t slot = 0; slot < 3; ++slot) {
                    ImGui::TableNextColumn();
                    const std::uint8_t code = settings.player_two_keys[a][slot];
                    if (slot != 0 && settings.player_two_keys[a][slot - 1] == 0) {
                        continue;
                    }
                    char hex[8];
                    std::snprintf(hex, sizeof hex, "%02X", static_cast<unsigned>(code));
                    const std::string name = code == 0 ? std::string("+") : tables ? key_label(tables->key_names[code]) : std::string("Key ") + hex;
                    const std::string label = name + "##p2k" + std::to_string(a) + "_" + std::to_string(slot);
                    if (button(label.c_str(), tip, -FLT_MIN)) {
                        capture = Capture{true, false, a, slot, ""};
                        capture.player_two = true;
                    }
                    if (code != 0 && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                        settings.player_two_keys[a][slot] = 0;
                        assign_player_two_key(kActionCount, 0, 0);   // (packs the slots)
                    }
                }
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        if (button("Reset keys", "Restore player 2's default keys.")) {
            settings.player_two_keys = default_player_two_keys();
        }
    }

    void trick_set_row() {
        static constexpr const char* kTip = "Your trick set for Quick Start. Career uses each skater's own tricks.";
        static constexpr const char* kOwn = "Each skater's own (Default)";
        const TrickCatalog* catalog = tricks_catalog();
        row("Tricks", kTip);
        const TrickSet* chosen = trick_set_named(settings.quick_trick_set);
        const float edit_width = px(120.0f);
        ImGui::BeginDisabled(catalog == nullptr);
        ImGui::SetNextItemWidth(control_width() - edit_width - ImGui::GetStyle().ItemSpacing.x);
        if (nav_row >= 0) {
            nav_target(0, nav_row);
        }
        const bool tricks_open = ImGui::BeginCombo("##tricks", chosen != nullptr ? chosen->name.c_str() : kOwn);
        if (nav_row >= 0) {
            nav_spot(0, nav_row, false);
        }
        if (tricks_open) {
            if (ImGui::Selectable(kOwn, chosen == nullptr)) {
                settings.quick_trick_set.clear();
            }
            for (const TrickSet& set : trick_sets) {
                if (ImGui::Selectable(set.name.c_str(), chosen == &set)) {
                    settings.quick_trick_set = set.name;
                }
            }
            ImGui::EndCombo();
        }
        tooltip(kTip);
        ImGui::SameLine();
        const bool edit = button("Edit Tricks...", "Create and edit trick sets.",
                                 edit_width);
        if (nav_row >= 0) {
            nav_spot(0, nav_row, true);
        }
        if (edit) {
            open_trick_editor();
        }
        ImGui::EndDisabled();
        if (catalog == nullptr) {
            indent_to_control();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + control_width());
            ImGui::TextColored(kDim, "%s", "Launch the game once to load the trick list.");
            ImGui::PopTextWrapPos();
        }
    }

    // Edit Tricks on the chosen set; with none chosen, a new one from the quick start's skater
    void open_trick_editor() {
        trick_start_skater = settings.quick_skater;
        if (trick_set_named(settings.quick_trick_set) == nullptr && tricks_catalog() != nullptr) {
            new_trick_set(trick_start_skater, "My tricks");
        }
        trick_name_error.clear();
        view = View::Tricks;
    }

    void new_trick_set(int skater, const std::string& base) {
        TrickSet set = trick_catalog->skater_set(skater);
        set.name = unused_trick_set_name(base);
        trick_sets.push_back(set);
        settings.quick_trick_set = set.name;
    }

    static bool contains_nocase(std::string_view text, std::string_view part) {
        const auto same = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
        return part.empty() || std::search(text.begin(), text.end(), part.begin(), part.end(), same) != text.end();
    }

    // A trick list: a search box (Enter takes the first match), None, then the tricks `fits` takes under a heading for each kind in `kinds`' order, A to Z. `taken`
    // marks a trick another slot holds (a special is on one slot only). Returns true when `value` (a trick's database name, "" none) changed.
    bool trick_picker(const char* id, std::string& value, const TrickCatalog& catalog, const std::function<bool(int)>& fits, const std::vector<TrickKind>& kinds,
                      const std::function<bool(int)>& taken = {}) {
        const int current = value.empty() ? -1 : catalog.find_trick(value);
        // a trick with its base score: "Kickflip (100)", "The 900 (8,000)"
        const auto with_points = [](const TrickInfo& info) {
            return info.points > 0 ? info.label + " (" + opentony::scores::thousands(info.points) + ")" : info.label;
        };
        const std::string preview = value.empty() ? "None" : current >= 0 ? with_points(catalog.tricks()[static_cast<std::size_t>(current)]) : value + " (unknown)";
        bool changed = false;
        if (ImGui::BeginCombo(id, preview.c_str(), ImGuiComboFlags_HeightLarge)) {
            const bool appearing = ImGui::IsWindowAppearing();
            if (appearing) {
                trick_filter[0] = '\0';
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::SetNextItemWidth(-FLT_MIN);
            const bool enter = ImGui::InputTextWithHint("##search", "Search", trick_filter, sizeof trick_filter, ImGuiInputTextFlags_EnterReturnsTrue);
            int first = -1;
            if (trick_filter[0] == '\0' && ImGui::Selectable("None", value.empty())) {
                value.clear();
                changed = true;
            }
            for (TrickKind kind : kinds) {
                std::vector<int> list;
                for (std::size_t t = 0; t < catalog.tricks().size(); ++t) {
                    const TrickInfo& info = catalog.tricks()[t];
                    if (info.kind == kind && fits(static_cast<int>(t)) && contains_nocase(info.label, trick_filter)) {
                        list.push_back(static_cast<int>(t));
                    }
                }
                if (list.empty()) {
                    continue;
                }
                // the most points first, then by name
                std::sort(list.begin(), list.end(), [&](int a, int b) {
                    const TrickInfo& x = catalog.tricks()[static_cast<std::size_t>(a)];
                    const TrickInfo& y = catalog.tricks()[static_cast<std::size_t>(b)];
                    return x.points != y.points ? x.points > y.points : x.label < y.label;
                });
                ImGui::PushStyleColor(ImGuiCol_Text, kDim);
                ImGui::SeparatorText(kTrickKindNames[static_cast<std::size_t>(kind)]);
                ImGui::PopStyleColor();
                for (int t : list) {
                    const TrickInfo& info = catalog.tricks()[static_cast<std::size_t>(t)];
                    const bool busy = taken && t != current && taken(t);
                    const std::string label = with_points(info) + (busy ? "  (on another special)" : "") + "##" + std::to_string(t);
                    if (!busy && first < 0) {
                        first = t;
                    }
                    if (ImGui::Selectable(label.c_str(), t == current, busy ? ImGuiSelectableFlags_Disabled : 0)) {
                        value = info.name;
                        changed = true;
                    }
                    if (t == current && appearing) {
                        ImGui::SetScrollHereY();
                    }
                }
            }
            if (first < 0 && trick_filter[0] != '\0') {
                ImGui::TextColored(kDim, "No trick matches.");
            }
            if (enter && first >= 0) {
                value = catalog.tricks()[static_cast<std::size_t>(first)].name;
                changed = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    // A special's combination: the 36 of the game's special table, under the button they end in; `taken` marks one another slot holds
    bool special_combo_picker(const char* id, std::string& key, const std::function<bool(int)>& taken) {
        const auto& combos = special_trick_combos();
        const int current = key.empty() ? -1 : find_special_combo(key);
        const std::string preview = key.empty() ? "None" : current >= 0 ? combos[static_cast<std::size_t>(current)].label : key + " (unknown)";
        bool changed = false;
        if (ImGui::BeginCombo(id, preview.c_str(), ImGuiComboFlags_HeightLarge)) {
            if (ImGui::Selectable("None", key.empty())) {
                key.clear();
                changed = true;
            }
            int button = -1;
            for (std::size_t c = 0; c < combos.size(); ++c) {
                if (combos[c].button != button) {
                    button = combos[c].button;
                    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
                    ImGui::SeparatorText(button == 12 ? "Ending in Grind: grind and lip specials" : button == 10 ? "Ending in Flip" : "Ending in Grab");
                    ImGui::PopStyleColor();
                }
                const bool busy = static_cast<int>(c) != current && taken(static_cast<int>(c));
                const std::string label = combos[c].label + (busy ? "  (on another special)" : "") + "##" + std::to_string(c);
                if (ImGui::Selectable(label.c_str(), static_cast<int>(c) == current, busy ? ImGuiSelectableFlags_Disabled : 0)) {
                    key = combos[c].key;
                    changed = true;
                }
                if (static_cast<int>(c) == current && ImGui::IsWindowAppearing()) {
                    ImGui::SetScrollHereY();
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    void tricks_page() {
        const TrickCatalog* catalog = tricks_catalog();
        if (catalog == nullptr) {
            ImGui::Spacing();
            dim_wrapped(("Launch the game once to load the trick list. (" + trick_catalog_error +
                         ")").c_str());
            return;
        }
        TrickSet* set = trick_set_named(settings.quick_trick_set);
        section("Trick set");
        row("Set", "The set used in Quick Start.");
        if (ImGui::BeginCombo("##set", set != nullptr ? set->name.c_str() : "None")) {
            for (const TrickSet& each : trick_sets) {
                if (ImGui::Selectable(each.name.c_str(), set == &each)) {
                    settings.quick_trick_set = each.name;
                }
            }
            ImGui::EndCombo();
        }
        set = trick_set_named(settings.quick_trick_set);
        indent_to_control();
        const float small = (control_width() - ImGui::GetStyle().ItemSpacing.x * 3.0f) * 0.25f;
        if (button("New", "Create a set from the selected skater's tricks.", small)) {
            new_trick_set(trick_start_skater, "My tricks");
            set = trick_set_named(settings.quick_trick_set);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(set == nullptr);
        if (button("Copy", "Duplicate this set.", small)) {
            TrickSet copy = *set;
            copy.name = unused_trick_set_name(set->name + " copy");
            trick_sets.push_back(copy);
            settings.quick_trick_set = copy.name;
            set = trick_set_named(settings.quick_trick_set);
        }
        ImGui::SameLine();
        if (button("Rename...", nullptr, small)) {
            std::snprintf(trick_name_edit, sizeof trick_name_edit, "%s", set->name.c_str());
            trick_name_error.clear();
            ImGui::OpenPopup("Rename trick set");
        }
        ImGui::SameLine();
        if (button("Delete...", nullptr, small)) {
            ImGui::OpenPopup("Delete trick set?");
        }
        ImGui::EndDisabled();
        rename_trick_set_popup(set);
        delete_trick_set_popup(set);
        set = trick_set_named(settings.quick_trick_set);
        if (set == nullptr) {
            indent_to_control();
            ImGui::TextColored(kDim, "No sets. Click New to create one.");
            return;
        }
        row("Start from", "Load a skater's default tricks into this set.");
        const float use_width = px(150.0f);
        ImGui::SetNextItemWidth(control_width() - use_width - ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::BeginCombo("##start", kSkaterNames[static_cast<std::size_t>(trick_start_skater)])) {
            for (std::size_t k = 0; k < kSkaterNames.size(); ++k) {
                if (!skater_is_custom(static_cast<int>(k)) && ImGui::Selectable(kSkaterNames[k], trick_start_skater == static_cast<int>(k))) {
                    trick_start_skater = static_cast<int>(k);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (button("Use their tricks...", "Replace this set with the skater's defaults.", use_width)) {
            ImGui::OpenPopup("Use their tricks?");
        }
        if (ImGui::BeginPopupModal("Use their tricks?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::Text("Replace every trick of \"%s\" with %s's own?", set->name.c_str(), kSkaterNames[static_cast<std::size_t>(trick_start_skater)]);
            ImGui::TextColored(kDim, "This cannot be undone.");
            const float width = px(140.0f);
            if (ImGui::Button("Replace", ImVec2(width, 0))) {
                TrickSet own = catalog->skater_set(trick_start_skater);
                own.name = set->name;
                *set = own;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(width, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::Spacing();
        ImGui::Spacing();
        sub_tabs("##trickpages", [&] {
            for (std::size_t page = 0; page < kTrickPageCount; ++page) {
                const ImGuiTabItemFlags flags = trick_page_request == static_cast<int>(page) ? ImGuiTabItemFlags_SetSelected : 0;
                if (ImGui::BeginTabItem(kTrickPageNames[page], nullptr, flags)) {
                    ImGui::Spacing();
                    if (static_cast<TrickPage>(page) == TrickPage::Special) {
                        specials_tab(*catalog, *set);
                    } else {
                        combos_tab(*catalog, *set, static_cast<TrickPage>(page));
                    }
                    ImGui::EndTabItem();
                }
            }
            trick_page_request = -1;
        });
    }

    // A page's Shuffle (TrickCatalog::shuffle): its tricks swapped for random ones of the same kind, at once (like every change, kept)
    void shuffle_page_button(const TrickCatalog& catalog, TrickSet& set, TrickPage page) {
        static constexpr const char* kTips[kTrickPageCount] = {
            "Swap each trick on this page for a random flip trick.", "Swap each trick on this page for a random grab trick.",
            "Swap each lip trick for a random one.", "Swap each grind for a random one.",
            "Swap each special for a random one of the same kind: air stays air, grind stays grind, manual stays manual. The buttons stay."};
        ImGui::AlignTextToFramePadding();
        if (button("Shuffle", kTips[static_cast<std::size_t>(page)])) {
            catalog.shuffle(set, page, std::random_device{}() ^ static_cast<std::uint32_t>(SDL_GetTicksNS()));
        }
        // Clear: every trick of the page to None, asked first
        ImGui::SameLine(0.0f, px(8.0f));
        if (button("Clear", page == TrickPage::Special ? "Empty every special slot." : "Set every trick on this page to None.")) {
            ImGui::OpenPopup("Clear all tricks?");
        }
        if (ImGui::BeginPopupModal("Clear all tricks?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextUnformatted(page == TrickPage::Special ? "Empty every special slot?" : "Set every trick on this page to None?");
            ImGui::Spacing();
            const ImVec2 size(px(150.0f), ImGui::GetFrameHeight() * 1.4f);
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            if (ImGui::Button("Clear", size)) {
                if (page == TrickPage::Special) {
                    set.specials.fill(TrickSet::Special{});
                } else {
                    for (std::size_t k = 0; k < kTrickCombos; ++k) {
                        if (trick_combos()[k].page == page) {
                            set.combos[k].clear();
                        }
                    }
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", size) ||
                (!ImGui::IsWindowAppearing() && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void combos_tab(const TrickCatalog& catalog, TrickSet& set, TrickPage page) {
        const char* note = page == TrickPage::Flip   ? "Direction + Flip. Grab tricks can go here too."
                           : page == TrickPage::Grab ? "Direction + Grab. Flip tricks can go here too."
                           : page == TrickPage::Lip  ? "Direction + Grind on a ramp's lip."
                                                     : "Double-tap + Grind on a rail or ledge.";
        shuffle_page_button(catalog, set, page);
        ImGui::SameLine(0.0f, px(12.0f));
        ImGui::TextColored(kDim, "%s", note);
        ImGui::Spacing();
        const std::vector<TrickKind> kinds = page == TrickPage::Flip   ? std::vector<TrickKind>{TrickKind::Flip, TrickKind::Grab}
                                             : page == TrickPage::Grab ? std::vector<TrickKind>{TrickKind::Grab, TrickKind::Flip}
                                             : page == TrickPage::Lip  ? std::vector<TrickKind>{TrickKind::Lip}
                                                                       : std::vector<TrickKind>{TrickKind::Grind};
        if (ImGui::BeginTable("##combos", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("Buttons", ImGuiTableColumnFlags_WidthFixed, label_width());
            ImGui::TableSetupColumn("Trick", ImGuiTableColumnFlags_WidthFixed, control_width());
            for (std::size_t k = 0; k < kTrickCombos; ++k) {
                const TrickCombo& combo = trick_combos()[k];
                if (combo.page != page) {
                    continue;
                }
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(combo.label.c_str());
                ImGui::TableNextColumn();
                ImGui::PushID(static_cast<int>(k));
                ImGui::SetNextItemWidth(-FLT_MIN);
                trick_picker("##trick", set.combos[k], catalog, [&](int t) { return catalog.fits(static_cast<int>(k), t); }, kinds);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }

    void specials_tab(const TrickCatalog& catalog, TrickSet& set) {
        int used = 0;
        for (const TrickSet::Special& special : set.specials) {
            used += !special.combo.empty() && !special.trick.empty() ? 1 : 0;
        }
        shuffle_page_button(catalog, set, TrickPage::Special);
        ImGui::SameLine(0.0f, px(12.0f));
        ImGui::TextColored(kDim, "%d of %d specials. Specials require a full special meter.", used, static_cast<int>(kSpecialSlots));
        ImGui::Spacing();
        const float combo_width = px(240.0f);
        if (ImGui::BeginTable("##specials", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, px(24.0f));
            ImGui::TableSetupColumn("Buttons", ImGuiTableColumnFlags_WidthFixed, combo_width);
            ImGui::TableSetupColumn("Trick", ImGuiTableColumnFlags_WidthFixed, control_width());
            ImGui::TableSetupColumn("Clear", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
            for (std::size_t slot = 0; slot < kSpecialSlots; ++slot) {
                TrickSet::Special& special = set.specials[slot];
                ImGui::PushID(static_cast<int>(slot));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(kDim, "%d", static_cast<int>(slot) + 1);
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-FLT_MIN);
                const auto combo_taken = [&](int c) {
                    for (std::size_t other = 0; other < kSpecialSlots; ++other) {
                        if (other != slot && find_special_combo(set.specials[other].combo) == c) {
                            return true;
                        }
                    }
                    return false;
                };
                if (special_combo_picker("##combo", special.combo, combo_taken)) {
                    const int trick = catalog.find_trick(special.trick);
                    if (special.combo.empty() || (trick >= 0 && !catalog.fits_special(find_special_combo(special.combo), trick))) {
                        special.trick.clear();   // the trick does not go on the new combination's button
                    }
                }
                ImGui::TableNextColumn();
                const int combo = find_special_combo(special.combo);
                const bool grind = combo >= 0 && special_trick_combos()[static_cast<std::size_t>(combo)].button == 12;
                const auto trick_taken = [&](int t) {
                    for (std::size_t other = 0; other < kSpecialSlots; ++other) {
                        if (other != slot && catalog.find_trick(set.specials[other].trick) == t) {
                            return true;
                        }
                    }
                    return false;
                };
                ImGui::BeginDisabled(combo < 0);
                ImGui::SetNextItemWidth(-FLT_MIN);
                trick_picker("##trick", special.trick, catalog, [&](int t) { return catalog.fits_special(combo, t); },
                             grind ? std::vector<TrickKind>{TrickKind::Grind, TrickKind::Lip}
                                   : std::vector<TrickKind>{TrickKind::Flip, TrickKind::Grab, TrickKind::Manual},
                             trick_taken);
                ImGui::EndDisabled();
                if (combo < 0) {
                    tooltip("Choose the buttons first.");
                }
                ImGui::TableNextColumn();
                ImGui::BeginDisabled(special.combo.empty() && special.trick.empty());
                if (ImGui::Button("X", ImVec2(ImGui::GetFrameHeight(), 0))) {
                    special = {};
                }
                tooltip("Empty this special.");
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }

    void rename_trick_set_popup(TrickSet* set) {
        if (!ImGui::BeginPopupModal("Rename trick set", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            return;
        }
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(control_width());
        const bool enter = ImGui::InputText("##name", trick_name_edit, sizeof trick_name_edit, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (!trick_name_error.empty()) {
            ImGui::TextColored(kBad, "%s", trick_name_error.c_str());
        }
        const float width = (control_width() - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (ImGui::Button("Rename", ImVec2(width, 0)) || enter) {
            const std::string name = trim(trick_name_edit);
            const TrickSet* same = trick_set_named(name);
            if (!trick_set_name_valid(name)) {
                trick_name_error = "1 to 40 characters. No [ or ], and can't start with ; or #.";
            } else if (same != nullptr && same != set) {
                trick_name_error = "That name is already taken.";
            } else {
                if (set != nullptr) {
                    set->name = name;
                }
                settings.quick_trick_set = name;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(width, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void delete_trick_set_popup(const TrickSet* set) {
        if (!ImGui::BeginPopupModal("Delete trick set?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            return;
        }
        ImGui::Text("Delete \"%s\"?", set != nullptr ? set->name.c_str() : "");
        ImGui::TextColored(kDim, "This cannot be undone.");
        const float width = px(140.0f);
        if (ImGui::Button("Delete", ImVec2(width, 0))) {
            const auto at = std::find_if(trick_sets.begin(), trick_sets.end(), [&](const TrickSet& each) { return &each == set; });
            if (at != trick_sets.end()) {
                const std::size_t index = static_cast<std::size_t>(at - trick_sets.begin());
                trick_sets.erase(at);
                settings.quick_trick_set = trick_sets.empty() ? std::string() : trick_sets[std::min(index, trick_sets.size() - 1)].name;
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(width, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // What "Reset all to defaults" makes of the settings: every option of the six tabs at its default, as a new settings file has it. Kept, because they are not options of
    // those tabs: where the game's files are, the Quick Start page's choices (level, skater, trick set, speed run), and the hand-set HUD margin, which no page shows.
    Settings settings_reset_to_defaults() {
        Settings fresh = default_settings();
        fresh.game_dir = settings.game_dir;
        fresh.hud_margin = settings.hud_margin;
        fresh.quick_mode = settings.quick_mode;
        fresh.quick_level = settings.quick_level;
        fresh.quick_skater = settings.quick_skater;
        fresh.quick_look = settings.quick_look;
        fresh.time_of_day = settings.time_of_day;
        fresh.weather = settings.weather;
        fresh.weather_intensity = settings.weather_intensity;
        fresh.weather_wind = settings.weather_wind;
        fresh.wet_ground = settings.wet_ground;
        fresh.snow_cover = settings.snow_cover;
        fresh.weather_sound = settings.weather_sound;
        fresh.day_length = settings.day_length;
        fresh.quick_trick_set = settings.quick_trick_set;
        fresh.speed_run_cash = settings.speed_run_cash;
        // the Split Screen page's choices are kept like the Quick Start's; the devices and player two's keys are controls, and go back to their defaults
        fresh.split_mode = settings.split_mode;
        fresh.split_level = settings.split_level;
        fresh.split_shuffle_level = settings.split_shuffle_level;
        fresh.split_time_of_day = settings.split_time_of_day;
        fresh.split_weather = settings.split_weather;
        fresh.split_time = settings.split_time;
        fresh.split_word = settings.split_word;
        fresh.split_players = settings.split_players;
        fresh.check_updates = settings.check_updates;     // a choice about the network is not something a reset should undo
        fresh.skipped_update = settings.skipped_update;
        fresh.stats_imperial = settings.stats_imperial;   // how the Stats page reads, not how the game plays
        fresh.console_mode = settings.console_mode;       // the mode the launcher is in now
        // as a new file: the defaults are Enhanced (smooth textures, 16x anisotropy), which uses the upscaled textures once they have been made
        fresh.upscaled_textures = upscale_setup::set_exists(upscale_state());
        return fresh;
    }

    bool reset_dialog_request = false;   // --page reset

    bool bindings_at_defaults() const { return !tables || (bindings.pad == tables->default_pad && bindings.keys == tables->default_keys); }

    bool at_defaults() {
        return settings_text(settings) == settings_text(settings_reset_to_defaults()) && bindings_at_defaults();
    }

    // Written at once, as every change is (autosave)
    void reset_all_to_defaults() {
        settings = settings_reset_to_defaults();
        if (tables) {
            bindings.pad = tables->default_pad;
            bindings.keys = tables->default_keys;
        }
        refresh_display_modes();   // the resolution is Auto again
        set_status("", false);
    }

    void reset_all_popup() {
        if (!ImGui::BeginPopupModal("Reset all settings?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            return;
        }
        ImGui::PushTextWrapPos(px(460.0f));
        ImGui::TextWrapped("Restores every setting and binding to its default.");
        ImGui::Spacing();
        ImGui::TextColored(kDim, "Your game location, Quick Start choices, trick sets, saves and high scores are kept.");
        ImGui::TextColored(kDim, "This can't be undone.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        const float width = px(140.0f);
        if (ImGui::Button("Reset all", ImVec2(width, 0))) {
            reset_all_to_defaults();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(width, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void system_tab() {
        section("Game files");
        {   // the folder, cut in the middle when it does not fit, with its buttons at the right of the row; the whole path is the row's help
            const std::string full = utf8_of(game_dir);
            const ImGuiStyle& style = ImGui::GetStyle();
            const float buttons = ImGui::CalcTextSize("Change...").x + ImGui::CalcTextSize("Open folder").x + style.FramePadding.x * 4.0f + style.ItemSpacing.x;
            const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            row("Location", full.c_str());
            const float room = right - buttons - style.ItemSpacing.x - ImGui::GetCursorPosX();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(shortened_middle(full, room).c_str());
            tooltip(full.c_str());
            ImGui::SameLine();
            ImGui::SetCursorPosX(right - buttons);
            ImGui::BeginDisabled(task.running);
            if (button("Change...", "Select a different game folder, disc or disc image.")) {
                screen = Screen::Setup;
            }
            ImGui::SameLine();
            if (button("Open folder##game", "Open the game folder.")) {
                open_in_explorer(game_dir);
            }
            ImGui::EndDisabled();
        }
        row("Status", nullptr);
        const std::string state = !check.usable() ? check.summary() : check.prepared ? std::string("Ready") : std::string("Found. Prepared on first launch");
        ImGui::TextColored(check.usable() ? kGood : kBad, "%s", state.c_str());
        ImGui::SameLine();
        ImGui::TextColored(kDim, "%s", check.music ? (check.movies ? "  Music and movies found" : "  Music found, no movies") : check.movies ? "  Movies found, no music" : "  No music or movies");
        tooltip("The game runs without music and movies if they're missing.");

        section("Appearance");
        static const char* const kThemes[] = {"Dark", "Light", "Follow system"};
        int theme = static_cast<int>(settings.theme);
        if (combo_row("Theme", "Launcher colour theme.", theme, kThemes, 3)) {
            settings.theme = static_cast<Theme>(theme);
        }
        check_row("Start in console mode", "Always open the launcher in console mode. Switch anytime with F11, Alt+Enter or by holding View.",
                  settings.start_in_console);
        static const char* const kUnits[] = {"Metric", "Imperial"};
        int imperial = settings.stats_imperial ? 1 : 0;
        if (combo_row("Units", "Distances and speeds on the Stats page. Starts from your Windows region.", imperial, kUnits, 2)) {
            settings.stats_imperial = imperial == 1;
        }

        section("Diagnostics");
        check_row("Debug logging", "Keeps logs for every session, records performance data and dumps textures. Slightly reduces performance.",
                  settings.debug_mode);
        row("Logs", "Open the logs folder.");
        if (button("Open logs")) {
            std::error_code ec;
            fs::create_directories(where.logs(), ec);
            open_in_explorer(where.logs());
        }
        row("Problems", "Report a bug on GitHub. Turn on Debug logging, reproduce the problem, then attach the newest folder from Logs\\runs.");
        if (button("Report on GitHub", "Open a bug report on GitHub.")) {
            SDL_OpenURL(kIssueUrl);
        }
        if (!last_run.empty()) {
            const std::vector<std::string> fields = session_fields(last_run);
            row("Last session", nullptr);
            std::string text = fields[0];
            if (fields.size() >= 3) {
                text += "   " + fields[1] + "   " + fields[2];
            }
            ImGui::TextColored(kDim, "%s", text.c_str());
            tooltip(last_run.c_str());
        }

        section("Updates");
        if (check_row("Check for updates",
                      "Check for updates when the launcher starts.",
                      settings.check_updates) &&
            settings.check_updates) {
            start_update_check();
        }
        row("Newest release", "Check for updates now.");
        const bool checking = update && update->state() == UpdateCheck::State::Checking;
        ImGui::BeginDisabled(checking);
        if (button("Check now")) {
            start_update_check();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        update_status();
        if (update && update->state() == UpdateCheck::State::Newer) {
            ImGui::SameLine();
            if (can_self_update() && !install) {
                if (button("Update now##system", "Download and verify this release. Nothing is installed until you restart.")) {
                    start_update_install();
                    settings.skipped_update.clear();   // the notice above shows the progress
                }
                ImGui::SameLine();
            }
            if (button("Release page##system", "View the release notes on GitHub.")) {
                SDL_OpenURL(kLatestReleaseUrl);
            }
        }

        section("Reset");
        row("All settings", nullptr);
        const bool defaults = at_defaults();
        ImGui::BeginDisabled(defaults);
        if (button("Reset all to defaults...", "Restore every setting and binding to its default.") ||
            reset_dialog_request) {
            reset_dialog_request = false;
            ImGui::OpenPopup("Reset all settings?");
        }
        ImGui::EndDisabled();
        if (defaults) {
            tooltip("All settings are already at their defaults.");
        }
        reset_all_popup();

        section("About");
        ImGui::Text("THPSource2 %s", running_version.c_str());
        dim_wrapped("THPSource2 is a reverse-engineered rebuild of Tony Hawk's Pro Skater 2 for modern PCs, faithful to the original and free to improve. A copy of the game is required; "
                    "no game files are included. A fan project, not affiliated with or endorsed by Activision or Neversoft.");
        dim_wrapped("Based on OpenTony by Joao Matos (tritao). Many settings inspired by PARTYMANX's PARTYMOD. Built with Dear ImGui and SDL3. "
                    "MIT licensed; see the Licenses folder for details.");
        ImGui::TextColored(kDim, "Project page:");
        ImGui::SameLine();
        ImGui::TextColored(kAccent, "%s", kRepoUrl);
        if (ImGui::IsItemHovered()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(low.x, high.y), high, ImGui::GetColorU32(kAccent), 1.0f);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                SDL_OpenURL(kRepoUrl);
            }
        }
        tooltip("Visit the project on GitHub.");
    }

    // The footer's Presets: Enhanced, Original PC, Original PlayStation and the person's own, in one list. Picking one sets its options (core/settings.hpp, apply_preset:
    // the look and feel, not the window, sound, controls or unlocks), and like every change it is saved at once. The list shows the preset the options match, or
    // "Custom (not saved)". Save as... names the options as a preset of the person's own (or replaces one of that name); Delete removes the own preset shown.
    void presets_bar() {
        static constexpr const char* kTip = "Applies display, graphics and gameplay settings in one go. Window, V-Sync, audio, controls and unlocks are unchanged.";
        static constexpr const char* kBuiltInTips[kPresetCount] = {
            "Maximum quality: widescreen, 60 fps, supersampling, anti-aliasing, no fog, maximum detail and free camera.",
            "The original PC release: 640 x 480, 4:3, 30 fps.",
            "The PlayStation on a CRT: 512 x 240, 4:3, 30 fps, original textures and dither."};
        const bool upscaled = upscale_setup::set_exists(upscale_state());
        const int built_in = preset_of(settings, upscaled);
        int own = -1;
        for (std::size_t k = 0; k < presets.size() && own < 0; ++k) {
            if (same_preset_options(presets[k].values, settings)) {
                own = static_cast<int>(k);
            }
        }
        const std::string shown = own >= 0 ? presets[static_cast<std::size_t>(own)].name : built_in >= 0 ? kPresetNames[static_cast<std::size_t>(built_in)] : "Custom (not saved)";
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Presets");
        tooltip(kTip);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(px(200.0f));
        if (ImGui::BeginCombo("##presets", shown.c_str())) {
            for (int k = 0; k < kPresetCount; ++k) {
                if (ImGui::Selectable(kPresetNames[static_cast<std::size_t>(k)], own < 0 && built_in == k)) {
                    apply_preset(settings, k, upscaled);
                }
                tooltip(kBuiltInTips[k]);
            }
            if (!presets.empty()) {
                ImGui::Separator();
            }
            for (std::size_t k = 0; k < presets.size(); ++k) {
                ImGui::PushID(static_cast<int>(k));
                if (ImGui::Selectable(presets[k].name.c_str(), own == static_cast<int>(k))) {
                    copy_preset_options(presets[k].values, settings);
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        tooltip(kTip);
        ImGui::SameLine();
        if (button("Save as...", "Save the current settings as a custom preset.")) {
            std::snprintf(preset_name_edit, sizeof preset_name_edit, "%s", own >= 0 ? presets[static_cast<std::size_t>(own)].name.c_str() : "");
            preset_name_error.clear();
            ImGui::OpenPopup("Save preset");
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(own < 0);
        if (button("Delete...", own >= 0 ? "Delete this custom preset. Current settings are kept." : "Only custom presets can be deleted.")) {
            preset_delete_name = presets[static_cast<std::size_t>(own)].name;
            ImGui::OpenPopup("Delete preset?");
        }
        ImGui::EndDisabled();
        save_preset_popup();
        delete_preset_popup();
    }

    int preset_named(const std::string& name) const {
        for (std::size_t k = 0; k < presets.size(); ++k) {
            if (equal_nocase(presets[k].name, name)) {
                return static_cast<int>(k);
            }
        }
        return -1;
    }

    void save_preset_popup() {
        if (!ImGui::BeginPopupModal("Save preset", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            return;
        }
        ImGui::PushTextWrapPos(px(420.0f));
        ImGui::TextWrapped("Saves your display, graphics and gameplay settings.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(px(420.0f));
        const bool enter = ImGui::InputTextWithHint("##preset_name", "Name", preset_name_edit, sizeof preset_name_edit,
                                                    ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        const std::string name = trim(preset_name_edit);
        const int same = preset_named(name);
        if (!preset_name_error.empty()) {
            ImGui::TextColored(kBad, "%s", preset_name_error.c_str());
        } else if (same >= 0) {
            ImGui::TextColored(kNote, "Replaces your preset \"%s\".", presets[static_cast<std::size_t>(same)].name.c_str());
        } else {
            ImGui::TextUnformatted("");
        }
        const float width = (px(420.0f) - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (ImGui::Button("Save", ImVec2(width, 0)) || enter) {
            if (!preset_name_valid(name)) {
                preset_name_error = "1 to 32 characters. No [ or ], and not a built-in preset name.";
            } else {
                const CustomPreset preset{name, settings};
                if (same >= 0) {
                    presets[static_cast<std::size_t>(same)] = preset;
                } else {
                    presets.push_back(preset);
                }
                if (write_presets_file()) {
                    set_status("", false);
                }
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(width, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void delete_preset_popup() {
        if (!ImGui::BeginPopupModal("Delete preset?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            return;
        }
        ImGui::Text("Delete your preset \"%s\"?", preset_delete_name.c_str());
        ImGui::TextColored(kDim, "Current settings are kept. This can't be undone.");
        const float width = px(140.0f);
        if (ImGui::Button("Delete", ImVec2(width, 0))) {
            const int at = preset_named(preset_delete_name);
            if (at >= 0) {
                presets.erase(presets.begin() + at);
                write_presets_file();
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(width, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // ------------------------------------------------------------ Console mode's hint bar (docs/LAUNCHER.md, "Console mode")

    // A hint's button: a controller's (as SDL names it) or a key's name
    struct Hint {
        int pad = -1;              // an SDL_GamepadButton, or 100 + n for the triggers (0 left, 1 right); -1 a key
        const char* key = nullptr; // the key's name ("Enter"), when the last input was the keyboard or mouse
        const char* what = "";
    };

    // One button drawn at `at` (its left, the line's middle `mid`), `d` high; returns its width
    float draw_glyph(ImDrawList* draw, float at, float mid, float d, const Hint& hint) {
        const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 plate = ImGui::GetColorU32(ImGuiCol_FrameBgActive);
        const auto label = [&](const char* text, float width) {   // a rounded plate with a short name on it
            const ImVec2 size = ImGui::CalcTextSize(text);
            const float w = std::max(width, size.x + d * 0.6f);
            draw->AddRectFilled(ImVec2(at, mid - d * 0.5f), ImVec2(at + w, mid + d * 0.5f), plate, d * 0.3f);
            draw->AddText(ImVec2(at + (w - size.x) * 0.5f, mid - size.y * 0.5f), ink, text);
            return w;
        };
        if (!pad_input || hint.pad < 0) {
            return label(hint.key != nullptr ? hint.key : "?", d);
        }
        const bool ps = pad_type == SDL_GAMEPAD_TYPE_PS3 || pad_type == SDL_GAMEPAD_TYPE_PS4 || pad_type == SDL_GAMEPAD_TYPE_PS5;
        const bool nintendo = pad_type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || pad_type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT ||
                              pad_type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT || pad_type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
        if (hint.pad >= 100) {   // the triggers
            const bool right = hint.pad == 101;
            return label(ps ? (right ? "R2" : "L2") : nintendo ? (right ? "ZR" : "ZL") : (right ? "RT" : "LT"), d * 1.3f);
        }
        const auto button = static_cast<SDL_GamepadButton>(hint.pad);
        switch (button) {
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return label(ps ? "L1" : nintendo ? "L" : "LB", d * 1.3f);
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return label(ps ? "R1" : nintendo ? "R" : "RB", d * 1.3f);
        case SDL_GAMEPAD_BUTTON_START: {   // three lines (the menu button)
            const float w = d * 1.3f;
            draw->AddRectFilled(ImVec2(at, mid - d * 0.5f), ImVec2(at + w, mid + d * 0.5f), plate, d * 0.3f);
            for (int k = -1; k <= 1; ++k) {
                const float y = mid + static_cast<float>(k) * d * 0.17f;
                draw->AddLine(ImVec2(at + w * 0.32f, y), ImVec2(at + w * 0.68f, y), ink, std::max(1.5f, d * 0.07f));
            }
            return w;
        }
        case SDL_GAMEPAD_BUTTON_BACK: {   // two small screens (the view button)
            const float w = d * 1.3f, b = d * 0.16f, line = std::max(1.2f, d * 0.06f);
            draw->AddRectFilled(ImVec2(at, mid - d * 0.5f), ImVec2(at + w, mid + d * 0.5f), plate, d * 0.3f);
            draw->AddRect(ImVec2(at + w * 0.5f - b * 1.4f, mid - b * 1.2f), ImVec2(at + w * 0.5f + b * 0.6f, mid + b * 0.4f), ink, 1.0f, line);
            draw->AddRect(ImVec2(at + w * 0.5f - b * 0.6f, mid - b * 0.4f), ImVec2(at + w * 0.5f + b * 1.4f, mid + b * 1.2f), ink, 1.0f, line);
            return w;
        }
        default:
            break;
        }
        // a face button: its label as the controller has it, in a round plate
        const float r = d * 0.5f;
        const ImVec2 c(at + r, mid);
        const SDL_GamepadButtonLabel name = SDL_GetGamepadButtonLabelForType(pad_type, button);
        const float line = std::max(1.5f, d * 0.08f), k = r * 0.42f;
        switch (name) {
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
            draw->AddCircleFilled(c, r, plate, 24);
            draw->AddLine(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), IM_COL32(124, 178, 232, 255), line);
            draw->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), IM_COL32(124, 178, 232, 255), line);
            break;
        case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
            draw->AddCircleFilled(c, r, plate, 24);
            draw->AddCircle(c, k * 1.05f, IM_COL32(255, 102, 102, 255), 20, line);
            break;
        case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
            draw->AddCircleFilled(c, r, plate, 24);
            draw->AddRect(ImVec2(c.x - k * 0.9f, c.y - k * 0.9f), ImVec2(c.x + k * 0.9f, c.y + k * 0.9f), IM_COL32(255, 105, 248, 255), 0.0f, line);
            break;
        case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
            draw->AddCircleFilled(c, r, plate, 24);
            draw->AddTriangle(ImVec2(c.x, c.y - k * 1.1f), ImVec2(c.x + k, c.y + k * 0.75f), ImVec2(c.x - k, c.y + k * 0.75f), IM_COL32(64, 226, 160, 255), line);
            break;
        default: {   // A, B, X, Y: Xbox's colours (a Nintendo pad's letters sit elsewhere; SDL says which)
            const char* letter = name == SDL_GAMEPAD_BUTTON_LABEL_A ? "A" : name == SDL_GAMEPAD_BUTTON_LABEL_B ? "B" : name == SDL_GAMEPAD_BUTTON_LABEL_X ? "X" : "Y";
            const ImU32 fill = nintendo ? plate
                               : name == SDL_GAMEPAD_BUTTON_LABEL_A ? IM_COL32(62, 160, 60, 255)
                               : name == SDL_GAMEPAD_BUTTON_LABEL_B ? IM_COL32(205, 55, 50, 255)
                               : name == SDL_GAMEPAD_BUTTON_LABEL_X ? IM_COL32(40, 110, 215, 255)
                                                                     : IM_COL32(225, 175, 25, 255);
            draw->AddCircleFilled(c, r, fill, 24);
            const ImVec2 size = ImGui::CalcTextSize(letter);
            draw->AddText(ImVec2(c.x - size.x * 0.5f, c.y - size.y * 0.5f), nintendo ? ink : IM_COL32(255, 255, 255, 255), letter);
            break;
        }
        }
        return d;
    }

    // What the buttons do on the page shown
    std::vector<Hint> page_hints() const {
        const int south = SDL_GAMEPAD_BUTTON_SOUTH, east = SDL_GAMEPAD_BUTTON_EAST, north = SDL_GAMEPAD_BUTTON_NORTH;
        std::vector<Hint> hints;
        if (initials_edit >= 0) {
            hints = {{SDL_GAMEPAD_BUTTON_DPAD_UP, "Up/Down", "Letter"}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, "Left/Right", "Move"}, {south, "Enter", "Done"}};
            return hints;
        }
        hints.push_back({south, "Enter", "Select"});
        hints.push_back({east, "Esc", view == View::Home ? "Quit" : "Back"});
        if (view == View::Home) {
            if (!settings.shuffle_level) {
                hints.push_back({100, nullptr, ""});   // LT and RT, one hint
                hints.push_back({101, nullptr, "Level"});
            }
        } else if (view == View::Settings) {
            hints.push_back({SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, nullptr, ""});
            hints.push_back({SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, nullptr, "Tab"});
        } else if (view == View::Scores) {
            hints.push_back({SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, nullptr, ""});
            hints.push_back({SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, nullptr, "Board"});
        }
        if (view != View::Scores) {
            hints.push_back({north, nullptr, "Leaderboard"});
        }
        hints.push_back({SDL_GAMEPAD_BUTTON_START, nullptr, view == View::Settings ? "Done" : "Settings"});
        hints.push_back({SDL_GAMEPAD_BUTTON_BACK, "F11", pad_input ? "Hold: Desktop" : "Desktop"});
        return hints;
    }

    // Console mode's footer: the settings' Presets on their page, else the status or the focused item's help, at the left; at the right what the buttons do
    // (the controller's, or the keys' when the keyboard or mouse was used last). Keys a controller has no hint for are left out
    void hint_bar() {
        ImGui::Separator();
        ImGui::Spacing();
        const float height = ImGui::GetFrameHeight() * 1.6f;
        const float top = ImGui::GetCursorPosY();
        const float mid_y = top + height * 0.5f;
        ImGui::SetCursorPosY(top + (height - ImGui::GetFrameHeight()) * 0.5f);
        std::vector<Hint> hints = page_hints();
        if (!pad_input) {   // keys: only those with a key's name
            hints.erase(std::remove_if(hints.begin(), hints.end(), [](const Hint& h) { return h.key == nullptr; }), hints.end());
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float d = ImGui::GetFontSize() * 1.25f;
        const float gap = px(8.0f), spread = px(22.0f);
        float total = 0.0f;
        for (const Hint& h : hints) {
            const ImVec2 text = ImGui::CalcTextSize(h.what);
            total += glyph_width(h, d) + (h.what[0] != '\0' ? gap + text.x + spread : px(4.0f));
        }
        const float left = ImGui::GetCursorPosX();
        const float right = left + ImGui::GetContentRegionAvail().x;
        const float hints_x = std::max(left, right - total);
        if (view == View::Settings) {
            ImGui::BeginDisabled(task.running);
            presets_bar();
            ImGui::EndDisabled();
        } else {
            const std::string& text = !status.empty() ? status : g_focused_tip;
            const ImVec4 colour = !status.empty() ? (status_bad ? kBad : kGood) : kDim;
            ImGui::AlignTextToFramePadding();
            ImGui::PushClipRect(ImGui::GetCursorScreenPos(), ImVec2(ImGui::GetWindowPos().x + hints_x - spread, ImGui::GetCursorScreenPos().y + height), true);
            ImGui::TextColored(colour, "%s", text.c_str());
            ImGui::PopClipRect();
        }
        const ImVec2 origin = ImGui::GetWindowPos();
        const float mid = origin.y + mid_y - ImGui::GetScrollY();
        float x = origin.x + hints_x;
        for (const Hint& h : hints) {
            x += draw_glyph(draw, x, mid, d, h);
            if (h.what[0] != '\0') {
                const ImVec2 text = ImGui::CalcTextSize(h.what);
                draw->AddText(ImVec2(x + gap, mid - text.y * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), h.what);
                x += gap + text.x + spread;
            } else {
                x += px(4.0f);
            }
        }
        ImGui::SetCursorPosY(top + height);
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }

    // A glyph's width without drawing it (as draw_glyph lays it out)
    float glyph_width(const Hint& h, float d) const {
        if (!pad_input || h.pad < 0) {
            return std::max(d, ImGui::CalcTextSize(h.key != nullptr ? h.key : "?").x + d * 0.6f);
        }
        if (h.pad >= 100 || h.pad == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || h.pad == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER || h.pad == SDL_GAMEPAD_BUTTON_START ||
            h.pad == SDL_GAMEPAD_BUTTON_BACK) {
            return std::max(d * 1.3f, ImGui::CalcTextSize("ZR").x + d * 0.6f);
        }
        return d;
    }

    // Console mode: "Quit THPSource2?" (B or Esc on the home page, or the power menu); A or Enter quits, B or Esc stays
    void quit_popup() {
        if (quit_request) {
            quit_request = false;
            ImGui::OpenPopup("Quit to Desktop?");
        }
        if (!ImGui::BeginPopupModal("Quit to Desktop?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            return;
        }
        ImGui::TextUnformatted("Quit THPSource2 and return to the desktop?");
        ImGui::Spacing();
        const ImVec2 size(px(150.0f), ImGui::GetFrameHeight() * 1.4f);
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        if (ImGui::Button("Quit", size)) {
            quit = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Stay", size) || (!ImGui::IsWindowAppearing() && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // A power symbol drawn in `ink` round `c` (Console mode's menu button)
    static void draw_power(ImDrawList* draw, ImVec2 c, float h, ImU32 ink, float line) {
        const float r = h * 0.24f;
        draw->PathArcTo(c, r, -3.14159265f * 0.5f + 0.75f, -3.14159265f * 0.5f + 2.0f * 3.14159265f - 0.75f, 28);
        draw->PathStroke(ink, line, ImDrawFlags_None);
        draw->AddLine(ImVec2(c.x, c.y - r * 1.25f), ImVec2(c.x, c.y - r * 0.15f), ink, line);
    }

    // Console mode's initials: three letters changed with the controller as on the game's own entry screen. A (or a click) on a letter begins; up and down change
    // it (A to Z, then a space), left and right move between them, A or B ends. Typing a letter sets it and moves on
    void arcade_initials(const char* tip) {
        row("Initials", tip);
        std::string letters = settings.initials;
        const bool empty = letters.size() != 3;
        const float d = ImGui::GetFrameHeight();
        for (int k = 0; k < 3; ++k) {
            ImGui::PushID(k);
            const char c = empty ? '-' : letters[static_cast<std::size_t>(k)] == ' ' ? '_' : letters[static_cast<std::size_t>(k)];
            const char shown[] = {c, '\0'};
            const bool editing = initials_edit == k;
            if (editing) {
                ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentHover);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
            }
            ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.1f);
            if (nav_row >= 0 && k == 0) {
                nav_target(0, nav_row);
            }
            const bool letter_pressed = ImGui::Button(shown, ImVec2(d * 1.15f, d));
            if (nav_row >= 0) {
                nav_spot(0, nav_row, k == 2);
            }
            if (letter_pressed && initials_edit_frame != ImGui::GetFrameCount()) {
                if (editing) {
                    initials_edit = -1;
                } else {
                    initials_edit = k;
                    initials_edit_frame = ImGui::GetFrameCount();
                    if (empty) {
                        settings.initials = "AAA";
                    }
                }
            }
            ImGui::PopFont();
            if (editing) {
                ImGui::PopStyleColor(3);
            }
            tooltip(tip);
            ImGui::PopID();
            ImGui::SameLine(0.0f, px(6.0f));
        }
        if (initials_edit >= 0) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kDim, "%s", "Up/down: letter");
        } else if (empty) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kDim, "%s", "The game's own");
        } else {
            ImGui::NewLine();
        }
        if (initials_edit < 0 || initials_edit_frame == ImGui::GetFrameCount()) {
            return;
        }
        // the change itself: the keys are read directly (the menu's own moves are held off meanwhile, frame())
        std::string now = settings.initials.size() == 3 ? settings.initials : std::string("AAA");
        char& letter = now[static_cast<std::size_t>(initials_edit)];
        static constexpr std::string_view kOrder = "ABCDEFGHIJKLMNOPQRSTUVWXYZ ";
        const auto at = kOrder.find(letter);
        const int index = at == std::string_view::npos ? 0 : static_cast<int>(at);
        const int count = static_cast<int>(kOrder.size());
        const auto held = [](ImGuiKey a, ImGuiKey b, ImGuiKey c) { return ImGui::IsKeyPressed(a, true) || ImGui::IsKeyPressed(b, true) || ImGui::IsKeyPressed(c, true); };
        if (held(ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp, ImGuiKey_UpArrow)) {
            letter = kOrder[static_cast<std::size_t>((index + 1) % count)];
        } else if (held(ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown, ImGuiKey_DownArrow)) {
            letter = kOrder[static_cast<std::size_t>((index - 1 + count) % count)];
        } else if (held(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight, ImGuiKey_RightArrow)) {
            initials_edit = std::min(initials_edit + 1, 2);
        } else if (held(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft, ImGuiKey_LeftArrow)) {
            initials_edit = std::max(initials_edit - 1, 0);
        } else if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) ||
                   ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            initials_edit = -1;
        }
        ImGuiIO& io = ImGui::GetIO();
        for (const ImWchar typed : io.InputQueueCharacters) {   // a letter typed: set, and on to the next
            if (initials_edit < 0) {
                break;
            }
            ImWchar upper = typed >= 'a' && typed <= 'z' ? static_cast<ImWchar>(typed - 'a' + 'A') : typed;
            if ((upper >= 'A' && upper <= 'Z') || upper == ' ') {
                now[static_cast<std::size_t>(initials_edit)] = static_cast<char>(upper);
                initials_edit = initials_edit < 2 ? initials_edit + 1 : -1;
            }
        }
        io.InputQueueCharacters.resize(0);
        settings.initials = now;
    }

    // Under every page: the status line at the left; the settings' Presets (and Save as, Delete) on their page; a way back to the home page at the right on
    // every other page. The ways to start the game are on the home page.
    void footer_bar() {
        if (console) {
            hint_bar();
            return;
        }
        ImGui::Separator();
        ImGui::Spacing();
        const float button_height = ImGui::GetFrameHeight() * 1.6f;
        const float top = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY(top + (button_height - ImGui::GetFrameHeight()) * 0.5f);
        if (view == View::Settings) {
            ImGui::BeginDisabled(task.running);
            presets_bar();
            ImGui::EndDisabled();
            ImGui::SameLine();
        }
        ImGui::AlignTextToFramePadding();
        if (!status.empty()) {
            ImGui::TextColored(status_bad ? kBad : kGood, "%s", status.c_str());
            tooltip(status.c_str());
            ImGui::SameLine();
        }
        if (view == View::Home) {
            ImGui::NewLine();
            return;
        }
        const float left = ImGui::GetCursorPosX();
        const float right = left + ImGui::GetContentRegionAvail().x;
        const float width = std::clamp(right - left, px(150.0f), px(220.0f));
        ImGui::SetCursorPos(ImVec2(std::max(left, right - width), top));   // placed, not SameLine's: the status text may have moved the line
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.25f);
        const bool done = view == View::Settings || view == View::Tricks || view == View::Split;   // pages that change something say Done; the boards say Back
        if (ImGui::Button(done ? "Done" : "Back", ImVec2(width, button_height)) && !stats_back()) {
            go_home();
        }
        ImGui::PopFont();
        tooltip("Back to Quick Start (Esc)");
    }

    void task_popup() {
        const bool show = task.kind == Task::Kind::Import || task.kind == Task::Kind::Prepare || task.kind == Task::Kind::Upscale;
        const char* title = task.kind == Task::Kind::Import ? "Importing###task" : task.kind == Task::Kind::Upscale ? "Upscaling Textures###task" : "Preparing###task";
        if (show && !ImGui::IsPopupOpen("###task")) {
            ImGui::OpenPopup(title);
        }
        ImGui::SetNextWindowSize(ImVec2(ImGui::GetMainViewport()->WorkSize.x * 0.8f, ImGui::GetMainViewport()->WorkSize.y * 0.6f), ImGuiCond_Appearing);
        if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
            if (task.running) {
                const std::uint64_t total = task.progress.total;
                if (task.kind == Task::Kind::Import && total != 0 && task.progress.done < total) {
                    const float fraction = static_cast<float>(static_cast<double>(task.progress.done) / static_cast<double>(total));
                    char overlay[64];
                    std::snprintf(overlay, sizeof overlay, "%.0f / %.0f MB", static_cast<double>(task.progress.done) / 1048576.0, static_cast<double>(total) / 1048576.0);
                    ImGui::ProgressBar(fraction, ImVec2(-FLT_MIN, 0), overlay);
                } else if (task.kind == Task::Kind::Upscale && task.upscale.total != 0) {
                    const std::uint64_t done = task.upscale.done, all = task.upscale.total;
                    std::string overlay;
                    if (task.upscale.phase == 1) {
                        char mb[64];
                        std::snprintf(mb, sizeof mb, "Downloading: %.0f of %.0f MB", static_cast<double>(done) / 1048576.0, static_cast<double>(all) / 1048576.0);
                        overlay = mb;
                    } else if (task.upscale.phase == 2) {
                        overlay = "Scanning the game for textures: step " + std::to_string(done) + " of " + std::to_string(all);
                    } else {
                        overlay = "Upscaling textures: " + opentony::scores::thousands(static_cast<std::int64_t>(done)) + " of " +
                                  opentony::scores::thousands(static_cast<std::int64_t>(all));
                    }
                    ImGui::ProgressBar(static_cast<float>(std::min(1.0, static_cast<double>(done) / static_cast<double>(all))), ImVec2(-FLT_MIN, 0), overlay.c_str());
                } else {
                    ImGui::ProgressBar(-1.0f * static_cast<float>(ImGui::GetTime()), ImVec2(-FLT_MIN, 0), "Working...");
                }
            } else if (task.ok) {
                ImGui::TextColored(kGood, "Done");
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, kBad);
                ImGui::TextWrapped("%s", task.error.empty() ? "Failed" : task.error.c_str());
                ImGui::PopStyleColor();
            }
            ImGui::BeginChild("##log", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 1.3f), ImGuiChildFlags_Borders);
            for (const std::string& line : task.lines()) {
                ImGui::TextUnformatted(line.c_str());
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                ImGui::SetScrollHereY(1.0f);
            }
            ImGui::EndChild();
            if (task.running) {
                ImGui::BeginDisabled(task.kind != Task::Kind::Import && task.kind != Task::Kind::Upscale);
                if (button("Cancel", nullptr, px(120.0f))) {
                    task.progress.cancel = true;
                    task.upscale.cancel = true;
                }
                ImGui::EndDisabled();
            } else if (button("Close", nullptr, px(120.0f))) {
                task.kind = Task::Kind::None;
                ImGui::CloseCurrentPopup();
            }
            if (!show) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void capture_popup() {
        if (capture.active && !ImGui::IsPopupOpen("Bind")) {
            ImGui::OpenPopup("Bind");
        }
        if (ImGui::BeginPopupModal("Bind", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            if (capture.hotkey >= 0 && capture.pad) {
                ImGui::Text("Press the buttons for %s together, then release", kHotkeys[static_cast<std::size_t>(capture.hotkey)].label);
                ImGui::TextColored(kDim, "Esc to cancel");
            } else if (capture.hotkey >= 0) {
                ImGui::Text("Press a key for %s", kHotkeys[static_cast<std::size_t>(capture.hotkey)].label);
                ImGui::TextColored(kDim, "Hold Ctrl, Alt or Shift for a combination. Esc to cancel.");
            } else if (capture.pad) {
                ImGui::Text("Press a button for %s", kActions[capture.action].label);
                ImGui::TextColored(kDim, "Esc to cancel");
            } else if (capture.player_two) {
                ImGui::Text("Press a key for player two's %s", kActions[capture.action].label);
                ImGui::TextColored(kDim, "Click Cancel to stop.");
            } else {
                ImGui::Text("Press a key for %s", kActions[capture.action].label);
                ImGui::TextColored(kDim, "Any key can be bound, including Esc. Click Cancel to stop.");
            }
            if (!capture.message.empty()) {
                ImGui::TextColored(kBad, "%s", capture.message.c_str());
            }
            ImGui::Spacing();
            if (button("Cancel", nullptr, px(120.0f))) {
                capture.active = false;
            }
            if (!capture.active) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
};


void style_ui(float scale) {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 4.0f;
    style.PopupRounding = 4.0f;
    style.FrameRounding = 4.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 4.0f;
    style.FramePadding = ImVec2(10, 6);
    style.ItemSpacing = ImVec2(10, 7);
    style.WindowPadding = ImVec2(18, 14);
    style.SeparatorTextBorderSize = 1.0f;
    style.SeparatorTextPadding = ImVec2(0, 6);
    style.TabBarBorderSize = 2.0f;
    style.FrameBorderSize = 1.0f;   // a field, a box and a button have an edge in both themes (an unticked box on the light page would otherwise vanish)
    style.ScaleAllSizes(scale);
    apply_theme(false);
}

// The colours of the dark theme (the default) or the light one; the sizes stay as style_ui set them
void apply_theme(bool light) {
    if (light) {
        ImGui::StyleColorsLight();
    } else {
        ImGui::StyleColorsDark();
    }
    ImVec4* colors = ImGui::GetStyle().Colors;
    const ImVec4 frame = light ? ImVec4(0.89f, 0.90f, 0.92f, 1.0f) : ImVec4(0.16f, 0.17f, 0.19f, 1.0f);
    const ImVec4 frame_hover = light ? ImVec4(0.83f, 0.85f, 0.89f, 1.0f) : ImVec4(0.22f, 0.23f, 0.26f, 1.0f);
    const ImVec4 frame_active = light ? ImVec4(0.77f, 0.80f, 0.86f, 1.0f) : ImVec4(0.27f, 0.28f, 0.32f, 1.0f);
    const ImVec4 line = light ? ImVec4(0.76f, 0.78f, 0.81f, 1.0f) : ImVec4(0.22f, 0.23f, 0.25f, 1.0f);
    const ImVec4 edge = light ? ImVec4(0.58f, 0.61f, 0.67f, 1.0f) : ImVec4(0.30f, 0.32f, 0.36f, 1.0f);   // the border of a field and a button: 3:1 against the page
    const ImVec4 tab = light ? ImVec4(0.86f, 0.87f, 0.90f, 1.0f) : ImVec4(0.12f, 0.125f, 0.14f, 1.0f);
    const ImVec4 tab_selected = light ? ImVec4(1.0f, 1.0f, 1.0f, 1.0f) : ImVec4(0.20f, 0.21f, 0.23f, 1.0f);
    kGood = light ? ImVec4(0.10f, 0.50f, 0.16f, 1.0f) : ImVec4(0.45f, 0.85f, 0.45f, 1.0f);
    kBad = light ? ImVec4(0.78f, 0.16f, 0.12f, 1.0f) : ImVec4(1.0f, 0.45f, 0.40f, 1.0f);
    kNote = light ? ImVec4(0.62f, 0.38f, 0.02f, 1.0f) : ImVec4(0.95f, 0.78f, 0.35f, 1.0f);
    kDim = light ? ImVec4(0.36f, 0.38f, 0.43f, 1.0f) : ImVec4(0.62f, 0.64f, 0.68f, 1.0f);
    colors[ImGuiCol_Text] = light ? ImVec4(0.09f, 0.10f, 0.12f, 1.0f) : colors[ImGuiCol_Text];
    colors[ImGuiCol_WindowBg] = light ? ImVec4(0.95f, 0.955f, 0.965f, 1.0f) : ImVec4(0.08f, 0.085f, 0.095f, 1.0f);
    colors[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    colors[ImGuiCol_PopupBg] = light ? ImVec4(1.0f, 1.0f, 1.0f, 1.0f) : ImVec4(0.12f, 0.125f, 0.14f, 1.0f);
    colors[ImGuiCol_Border] = edge;
    colors[ImGuiCol_FrameBg] = frame;
    colors[ImGuiCol_FrameBgHovered] = frame_hover;
    colors[ImGuiCol_FrameBgActive] = frame_active;
    colors[ImGuiCol_Button] = frame;
    colors[ImGuiCol_ButtonHovered] = frame_hover;
    colors[ImGuiCol_ButtonActive] = frame_active;
    colors[ImGuiCol_Header] = ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.35f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.50f);
    colors[ImGuiCol_HeaderActive] = ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.65f);
    colors[ImGuiCol_CheckMark] = kAccent;
    colors[ImGuiCol_CheckboxSelectedBg] = frame;
    colors[ImGuiCol_SliderGrab] = kAccent;
    colors[ImGuiCol_SliderGrabActive] = kAccentHover;
    colors[ImGuiCol_Tab] = tab;
    colors[ImGuiCol_TabHovered] = frame_hover;
    colors[ImGuiCol_TabSelected] = tab_selected;
    colors[ImGuiCol_TabSelectedOverline] = kAccent;
    colors[ImGuiCol_TabDimmed] = tab;
    colors[ImGuiCol_TabDimmedSelected] = tab_selected;
    colors[ImGuiCol_TabDimmedSelectedOverline] = kAccent;
    colors[ImGuiCol_Separator] = line;
    colors[ImGuiCol_TableRowBgAlt] = light ? ImVec4(0.0f, 0.0f, 0.0f, 0.035f) : ImVec4(1.0f, 1.0f, 1.0f, 0.025f);
    colors[ImGuiCol_TableHeaderBg] = light ? ImVec4(0.88f, 0.89f, 0.92f, 1.0f) : ImVec4(0.14f, 0.145f, 0.16f, 1.0f);
    colors[ImGuiCol_NavCursor] = kAccent;
    colors[ImGuiCol_TextSelectedBg] = ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.35f);
    colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, light ? 0.35f : 0.6f);
}

// The header's picture: resource 2 (app/header.png, scripts/make_launcher_icon.py) as a texture, or none
SDL_Texture* load_logo(SDL_Renderer* renderer) {
    png::Image image;
    std::string error;
    if (!png::decode(resource_bytes(2), image, error)) {
        return nullptr;
    }
    SDL_Texture* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, image.width, image.height);
    if (texture != nullptr) {
        SDL_UpdateTexture(texture, nullptr, image.rgba.data(), image.width * 4);
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    }
    return texture;
}

}  // namespace

int main(int argc, char** argv) {
    // --page NAME opens a tab (display, graphics, audio, controls, gameplay, system; gamepad, keyboard and hotkeys open that page of Controls), a header button's
    // page (quickstart, scores), the Graphics tab with the upscaler's window (upscale) or the setup screen; --screenshot FILE.bmp draws a few frames, saves the
    // window's picture and quits (how the UI is checked without clicking through it)
    // --play starts the game at once with the saved settings (the launcher comes back when it ends)
    std::string page, screenshot;
    int size_w = 0, size_h = 0;               // --size W,H: the window's size (before the display's scale) for a --screenshot
    float hover_x = -1.0f, hover_y = -1.0f;   // --hover X,Y: the pointer is put there (window pixels) for a --screenshot, so a tooltip can be checked
    bool play = false;
    bool no_update_check = false;   // --no-update-check: no web request at start (a --screenshot makes none either)
    std::string pretend_version;    // --pretend-version v0.1: the update check compares the newest release with this instead of the launcher's own version (a test of the update)
    bool update_now = false;        // --update-now: with a newer release, download it and restart into it without a click (a test of the update)
    for (int k = 1; k < argc; ++k) {
        const std::string argument = argv[k];
        if (argument == "--page" && k + 1 < argc) {
            page = argv[++k];
        } else if (argument == "--size" && k + 1 < argc) {
            std::sscanf(argv[++k], "%d,%d", &size_w, &size_h);
        } else if (argument == "--hover" && k + 1 < argc) {
            std::sscanf(argv[++k], "%f,%f", &hover_x, &hover_y);
        } else if (argument == "--screenshot" && k + 1 < argc) {
            screenshot = argv[++k];
        } else if (argument == "--play") {
            play = true;
        } else if (argument == "--no-update-check") {
            no_update_check = true;
        } else if (argument == "--pretend-version" && k + 1 < argc) {
            pretend_version = argv[++k];
        } else if (argument == "--update-now") {
            update_now = true;
        }
    }
    // the install folder is the launcher's own; SDL3.dll is in Build\ (delay-loaded: nothing of SDL runs before this)
    const opentony::layout::Layout install = opentony::layout::from_program_directory(executable_directory());
    add_dll_directory(install.build());
    // --upscale-textures: the texture upscaler from the command line (no window; docs/LAUNCHER.md, "Upscaled textures")
    if (int upscale_exit = 0; upscale_command(install, argc, argv, upscale_exit)) {
        return upscale_exit;
    }
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");   // Console mode's full-screen window stays up behind another window
    if (!read_settings(IniFile::load(install.ini())).directinput_pads) {
        SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");   // its device scan can hold SDL_Init for about 20 s (settings.hpp directinput_pads)
    }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "THPSource2: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    const float scale = std::max(1.0f, SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()));
    SDL_Window* window = SDL_CreateWindow(kTitle, static_cast<int>((size_w > 0 ? size_w : 1060) * scale), static_cast<int>((size_h > 0 ? size_h : 780) * scale),
                                          SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN);
    SDL_Renderer* renderer = window != nullptr ? SDL_CreateRenderer(window, nullptr) : nullptr;
    if (renderer == nullptr) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "THPSource2", SDL_GetError(), nullptr);
        return 1;
    }
#ifdef _WIN32
    set_window_icon(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
#else
    {   // the window icon: resource 1 (app/icon.png) through SDL; Windows takes the .ico of the program's resources
        png::Image icon;
        std::string icon_error;
        if (png::decode(resource_bytes(1), icon, icon_error)) {
            if (SDL_Surface* surface = SDL_CreateSurfaceFrom(icon.width, icon.height, SDL_PIXELFORMAT_RGBA32, icon.rgba.data(), icon.width * 4)) {
                SDL_SetWindowIcon(window, surface);
                SDL_DestroySurface(surface);
            }
        }
    }
#endif
    SDL_SetRenderVSync(renderer, 1);
    SDL_SetWindowMinimumSize(window, static_cast<int>(880 * scale), static_cast<int>(600 * scale));
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_ShowWindow(window);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;   // the launcher keeps no window layout file
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    style_ui(scale);
    std::error_code ec;
#ifdef _WIN32
    const char* windows = std::getenv("WINDIR");
    const fs::path font = fs::path(windows != nullptr ? windows : "C:\\Windows") / "Fonts" / "segoeui.ttf";
    const fs::path symbols = fs::path(windows != nullptr ? windows : "C:\\Windows") / "Fonts" / "seguisym.ttf";
    const fs::path semibold = fs::path(windows != nullptr ? windows : "C:\\Windows") / "Fonts" / "seguisb.ttf";
#else
    // the first of the common sans-serif families a Linux desktop has (the regular and the heading face of the same family), and DejaVu Sans for the arrows
    const auto first_of = [&ec](std::initializer_list<const char*> candidates) {
        for (const char* candidate : candidates) {
            if (fs::is_regular_file(candidate, ec)) {
                return fs::path(candidate);
            }
        }
        return fs::path();
    };
    struct Family { const char* regular; const char* heading; };
    static constexpr Family kFamilies[] = {
        {"/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/noto/NotoSans-SemiBold.ttf"},
        {"/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/noto/NotoSans-SemiBold.ttf"},
        {"/usr/share/fonts/google-noto/NotoSans-Regular.ttf", "/usr/share/fonts/google-noto/NotoSans-SemiBold.ttf"},
        {"/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf", "/usr/share/fonts/truetype/ubuntu/Ubuntu-M.ttf"},
        {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"},
        {"/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf"},
        {"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"},
    };
    fs::path font, semibold;
    for (const Family& family : kFamilies) {
        if (fs::is_regular_file(family.regular, ec)) {
            font = family.regular;
            semibold = fs::is_regular_file(family.heading, ec) ? fs::path(family.heading) : fs::path();
            if (semibold.empty()) {   // a family without its semibold: the bold
                std::string bold = family.heading;
                if (const std::size_t at = bold.find("SemiBold"); at != std::string::npos) {
                    bold.replace(at, 8, "Bold");
                    semibold = fs::is_regular_file(bold, ec) ? fs::path(bold) : fs::path();
                }
            }
            break;
        }
    }
    const fs::path symbols = first_of({"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/dejavu/DejaVuSans.ttf"});
#endif
    float font_px = 18.0f;
    if (fs::is_regular_file(font, ec)) {
        io.Fonts->AddFontFromFileTTF(utf8_of(font).c_str(), 18.0f * scale);
        // the arrows of the trick lists (the diagonals are not in every Segoe UI): Segoe UI Symbol fills in what the first font lacks
        if (fs::is_regular_file(symbols, ec)) {
            ImFontConfig fallback;
            fallback.MergeMode = true;
            io.Fonts->AddFontFromFileTTF(utf8_of(symbols).c_str(), 18.0f * scale, &fallback);
        }
    } else {
        ImFontConfig config;
        font_px = 15.0f;
        config.SizePixels = 15.0f * scale;
        io.Fonts->AddFontDefault(&config);
    }
    {   // the headings' semibold (Segoe UI Semibold); without it they use the regular face
        if (fs::is_regular_file(semibold, ec)) {
            g_heading_font = io.Fonts->AddFontFromFileTTF(utf8_of(semibold).c_str(), 18.0f * scale);
        }
    }
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    App app;
    app.window = window;
    app.scale = scale;
    app.dpi_scale = scale;
    app.font_px = font_px;
    app.logo = load_logo(renderer);
    app.page = page;
    app.play_requested = play;
    app.update_check_allowed = !no_update_check && screenshot.empty();
    if (!pretend_version.empty() && update::parse_version(pretend_version)) {
        app.running_version = pretend_version;
    }
    app.update_now = update_now && app.update_check_allowed;
    app.init(install.root);
    if (app.opens_in_console() && screenshot.empty()) {   // the mode it was left in, or always with System > Start in console mode
        app.set_console(true, false);
    }

    bool hidden = false;
    int frames = 0;
    while (!app.quit) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            app.note_input(event);
            if (app.capture_event(event)) {
                continue;
            }
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN && event.window.windowID == SDL_GetWindowID(window) && !hidden) {
                app.window_left_fullscreen();
            }
            if (event.type == SDL_EVENT_QUIT || (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))) {
                app.quit = true;
            }
        }
        // while the game runs the launcher steps aside, and comes back when it ends (it reads the run's result, the crash panel and the new scores then)
        if (app.game_running()) {
            if (!hidden) {
                SDL_HideWindow(window);
                hidden = true;
            }
            SDL_Delay(100);
            continue;
        }
        if (hidden) {
            SDL_ShowWindow(window);
            app.window_shown_again();   // full screen again in Console mode
            SDL_RaiseWindow(window);
            hidden = false;
        }
        if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0) {
            SDL_Delay(50);
            continue;
        }
        app.update_tick();
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        if (hover_x >= 0.0f) {
            io.AddMousePosEvent(hover_x, hover_y);
        }
        ImGui::NewFrame();
        app.frame();
        ImGui::Render();
        SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        if (app.light()) {
            SDL_SetRenderDrawColor(renderer, 242, 243, 246, 255);
        } else {
            SDL_SetRenderDrawColor(renderer, 23, 25, 31, 255);
        }
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        if (!screenshot.empty() && ++frames == 8) {
            if (SDL_Surface* picture = SDL_RenderReadPixels(renderer, nullptr)) {
                SDL_SaveBMP(picture, screenshot.c_str());
                SDL_DestroySurface(picture);
            }
            app.quit = true;
        }
        SDL_RenderPresent(renderer);
    }
    app.shutdown();
    if (app.logo != nullptr) {
        SDL_DestroyTexture(app.logo);
    }
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
