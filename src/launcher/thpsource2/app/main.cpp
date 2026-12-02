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
constexpr const char* kVersion = "v0.8.0";
constexpr const char* kRepoUrl = "https://github.com/afcurtis/THPSource2";
// the pages the launcher sends the player to, all under kRepoUrl (tests/test_launcher.py checks that): the bug report form (.github/ISSUE_TEMPLATE/bug.md) and
// the newest release. The update notice opens the second and never an address that came over the network (core/update_check.hpp)
constexpr const char* kIssueUrl = "https://github.com/afcurtis/THPSource2/issues/new?template=bug.md";
constexpr const char* kLatestReleaseUrl = "https://github.com/afcurtis/THPSource2/releases/latest";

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
                        capture.message = std::string(SDL_GetScancodeName(event.key.scancode)) + " can't be used. Try another key.";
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
                capture.message = std::string(SDL_GetScancodeName(event.key.scancode)) + " can't be used. Try another key.";
                return true;
            }
            assign_player_two_key(capture.action, capture.slot, code);
            capture.active = false;
            return true;
        }
        if (!capture.pad && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
            const std::uint8_t code = key_code_from_scancode(event.key.scancode);
            if (code == 0 || !tables || !key_bindable(*tables, code)) {
                capture.message = std::string(SDL_GetScancodeName(event.key.scancode)) + " can't be used. Try another key.";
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
                    capture.message = "The d-pad is for movement. Try another button.";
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
    // 4 level, 5 time, 6 weather), side 1 the right's (0 Career, 1..4 the quick starts, 5 and 6 the speed run's pair, 7 the Last run card)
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
    int stats_sub = 0;              // its sub-page (kStatsPages): remembered while the launcher runs
    int stats_level = -1;           // the Levels sub-page's open level (-1 the grid of every level), the Skaters' open skater
    int stats_skater = -1;
    std::uint64_t stats_fact = 0;   // the Overview's fun fact: a new one each time the page opens
    bool board_loaded = false;
    static constexpr int kAllLevels = -1;   // board_level: the best run of each level, best first
    static constexpr std::size_t kBoardRows = 20;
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

    static constexpr const char* kBindingsWait = "Bindings not saved until the conflicts are fixed.";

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

    fs::path opentony_exe() const { return where.build() / "opentony.exe"; }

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
        task.add("Unpacking the game data (first run only, about 200 MB)...");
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
        if (split && launch.split_shuffle_level) {   // the page's Shuffle box: any level, picked again at every Start (Retry in the game keeps it)
            launch.split_level = static_cast<int>((std::random_device{}() ^ static_cast<std::uint32_t>(SDL_GetTicksNS())) % kLevelNames.size());
            shuffled_last = std::string("Split Screen level: ") + kLevelNames[static_cast<std::size_t>(launch.split_level)];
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
                task.error = "The game program (opentony.exe) is missing from " + utf8_of(exe.parent_path()) + ". Reinstall THPSource2 to restore it.";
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
                set_status(std::string("The game stopped unexpectedly (0x") + hex + "). See System > Open logs.", true);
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
        const float trophies_w = px(112.0f), stats_w = px(140.0f), scores_w = stats_w, cog_w = height, tv_w = height;   // Stats and High Scores alike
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
            const bool stats_pressed = ImGui::Button("Stats", ImVec2(stats_w, height));
            if (on_stats) {
                ImGui::PopStyleColor();
            }
            tooltip("What you have done in the game: time skating, tricks, bails, and your last session.");
            if (stats_pressed && !on_stats) {
                open_stats();
            }
            x += stats_w + gap;
        }
        {   // as Stats; a gold dot at its corner after a run that set a new best, until the page is opened
            ImGui::SetCursorPos(ImVec2(x, y));
            lit(on_scores);
            const bool pressed = ImGui::Button("High Scores", ImVec2(scores_w, height));
            if (on_scores) {
                ImGui::PopStyleColor();
            }
            tooltip(score_dot ? "A new best! Your best runs on each level: scores, speed runs, competitions and combos."
                              : "Your best runs on each level: scores, speed runs, competitions and combos.");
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
                tooltip("Desktop window, or quit.");
                if (pressed) {
                    ImGui::OpenPopup("##power");
                }
                ImGui::SetNextWindowPos(ImVec2(hi.x, hi.y + px(4.0f)), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
                if (ImGui::BeginPopup("##power")) {
                    if (ImGui::Selectable("Desktop window", false, ImGuiSelectableFlags_None, ImVec2(px(220.0f), 0))) {
                        set_console(false);
                    }
                    if (ImGui::Selectable("Quit THPSource2")) {
                        quit = true;
                    }
                    ImGui::EndPopup();
                }
            } else {
                draw_tv(ImGui::GetWindowDrawList(), c, height, ImGui::GetColorU32(ImGuiCol_Text), px(2.0f));
                tooltip("Console mode: full screen, sized for a TV and led by a controller (F11, Alt+Enter, or hold the controller's View button).");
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
            tooltip("Settings: display, graphics, audio, controls, gameplay and system.");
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
        dim_wrapped("THPSource2 runs your copy of Tony Hawk's Pro Skater 2 for PC: the Activision Value re-release, or the original 2000 release with its "
                    "unprotected THawk2.exe (the disc's own is copy-protected and cannot be read).");
        ImGui::Spacing();
        const bool busy = task.running;
        const float width = px(300.0f);
        ImGui::BeginDisabled(busy);
        if (button("Game or disc folder...", "An installed game (THawk2.exe and ALL.PKR) is used where it is. A disc, or a copy of one, is imported.", width)) {
            open_dialog(Pick::GameFolder);
        }
        ImGui::SameLine();
        if (button("Disc image...", "An .iso, .bin or .img file. It is read directly: there is nothing to mount.", width)) {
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
            row("To", "The default, Data\\Game in the launcher's folder, is where the game looks first.");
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
            crash.reason = "No error was recorded. The run's log has the details.";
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
            crash.message = "The run's log folder is gone.";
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
            crash.message = std::string("The browser could not be opened. Report it at ") + kIssueUrl + (zipped ? " and attach the zip." : "");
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
        ImGui::InputTextWithHint("##what_happened", "What were you doing? (optional, saved with the report when you click away, press Enter or Dismiss)", crash.description,
                                 sizeof crash.description);
        std::error_code ec;
        const bool have_folder = !crash.folder.empty() && fs::is_directory(crash.folder, ec);
        if (ImGui::IsItemDeactivatedAfterEdit() && have_folder) {
            make_report(false);   // the note goes into the report as soon as the player leaves the box: no button to find
        }
        dim_wrapped("Click Report on GitHub, then drag the .zip crash logs onto the issue.");
        ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, kAccentActive);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        const bool report = button("Report on GitHub", "Makes the report zip (the run's logs and your note), shows it in Explorer and opens the bug report form on GitHub. "
                                                       "You attach the zip yourself.");
        ImGui::PopStyleColor(4);
        if (report) {
            report_on_github();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!have_folder);
        if (button("Show Crash Zip", "Zips the run's logs, with your note, into Logs\\reports and shows the zip in Explorer.")) {
            make_report(true);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (button("Dismiss", "Closes this panel. A note in the box is saved with the report first.")) {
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
            ImGui::TextColored(kDim, "Logs\\update.txt says why. Your settings, saves and game files were not touched.");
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
                if (button(install ? "Try again" : "Update now", "Downloads this release and checks it. Nothing changes until you choose Restart and install.")) {
                    start_update_install();
                }
                ImGui::SameLine();
            }
            if (button("Release page", "Opens the release page on GitHub in your browser.")) {
                SDL_OpenURL(kLatestReleaseUrl);
            }
            ImGui::SameLine();
            if (button(install ? "Close##update" : "Dismiss", install ? nullptr : "Hides this notice until a newer release comes out.")) {
                if (install) {
                    install.reset();
                    UpdateInstall::discard(where.root);
                }
                settings.skipped_update = latest;   // saved at once, as every change is
            }
            if (install) {
                ImGui::TextColored(kBad, "%s", install->error().c_str());
            } else if (!can_self_update()) {
                dim_wrapped("This launcher is not in an install folder, so it cannot update itself: download the release and extract it over the folder.");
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
            if (button("Cancel##update", "Stops the download and deletes it.")) {
                install->cancel();
            }
        } else if (phase == UpdateInstall::State::Unpacking) {
            ImGui::TextColored(kDim, "Checked. Unpacking...");
        } else {
            ImGui::TextColored(kGood, "%s is downloaded and checked.", latest.c_str());
            ImGui::SameLine();
            ImGui::TextColored(kDim, "Restart and install closes the launcher, installs it and opens it again. Settings, saves and game files are kept.");
            if (button("Restart and install", "Closes the launcher, replaces the program files and opens it again.")) {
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
            ImGui::TextColored(kAccent, "%s is available (you have %s)", update->latest().c_str(), running_version.c_str());
            break;
        case State::Current:
            ImGui::TextColored(kGood, "You have the latest version (%s)", running_version.c_str());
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
        } else if (page == "stats" || page.rfind("stats-", 0) == 0) {   // --page stats: the Stats page (its Overview); stats-levels and the like its sub-pages
            for (int k = 0; k < kStatsPageCount; ++k) {
                std::string name = kStatsPages[k];
                std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (page == "stats-" + name) {
                    stats_sub = k;
                }
            }
            if (page == "stats") {
                stats_sub = 0;
            }
            for (const auto& [prefix, sub, target] : {std::tuple<const char*, int, int*>{"stats-level-", 1, &stats_level}, {"stats-skater-", 2, &stats_skater}}) {
                if (page.rfind(prefix, 0) == 0) {
                    stats_sub = sub;
                    *target = std::atoi(page.c_str() + std::strlen(prefix));
                }
            }
            page.clear();
            open_stats();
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
            page_title("High Scores", "Your best runs on each level: scores (career levels and single sessions), speed runs by time, competitions by the judges' total, "
                                      "and the biggest combo of any visit, free skate too.");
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
            page_title("Stats", "What you have done in the game, added up from every visit to a level (free skate included). Nothing here is typed in.");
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
            page_title("Edit Tricks", "One set of tricks for every skater in a Quick Start, chosen on the Quick Start page. Career keeps each skater's own tricks.");
            page_area("##trickspage", &App::tricks_page);
            if (back_pressed()) {
                go_home();
            }
            footer_bar();
            return;
        }
        if (view == View::Split) {   // the Together section's Split Screen: a page of its own, like Edit Tricks
            page_title("Split Screen", "Two players on one screen, each with their own keyboard or controller: the game's own two-player modes and new ones, straight into the level.");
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
        const char* tip = mode == WindowMode::Windowed     ? "Auto opens the largest window that fits the desktop."
                          : mode == WindowMode::Fullscreen ? "A set resolution switches the display to it (exclusive fullscreen). Desktop keeps the desktop's."
                                                           : "Borderless covers the screen at the desktop's resolution.";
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
        combo_row("Aspect ratio", "Auto matches the window, or the screen in borderless and fullscreen.",
                  settings.aspect, kAspectOptions.data(), kAspectOptions.size());
        ImGui::BeginDisabled(settings.aspect == 1);
        check_row("Widescreen FOV", "Field of view. On, a wider picture shows more of the level at the sides. Off, it keeps the 4:3 view and crops the top and bottom.",
                  settings.fov_adjust);
        ImGui::EndDisabled();
        note_if(settings.aspect == 1, "Not used at 4:3");

        static const char* const kRates[] = {"30 (original)", "60", "120"};
        int rate = settings.frame_rate == 120 ? 2 : settings.frame_rate == 60 ? 1 : 0;
        const char* rate_tip = "Game speed is the same at every rate. Menus run at 30.";
        if (combo_row("Frame rate", rate_tip, rate, kRates, 3)) {
            settings.frame_rate = rate == 2 ? 120 : rate == 1 ? 60 : 30;
        }
        const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
        const float refresh = desktop != nullptr ? desktop->refresh_rate : 0.0f;
        if (settings.frame_rate != 30 && frame_rate_judders(settings.frame_rate, settings.vsync, refresh)) {
            ImGui::SameLine();
            ImGui::TextColored(kNote, "Uneven at %.0f Hz", refresh);
            char tip[256];
            std::snprintf(tip, sizeof tip, "Your display runs at %.0f Hz, which is not a multiple of %d, so some frames show longer than others. Turn V-Sync off, set the display to "
                          "a multiple of %d Hz, or ignore this on a G-Sync or FreeSync display.", refresh, settings.frame_rate, settings.frame_rate);
            tooltip(tip);
        }
        static const char* const kVsync[] = {"Driver default", "Off", "On"};
        int vsync = settings.vsync + 1;
        if (combo_row("V-Sync", "On caps the frame rate at the display's refresh rate.", vsync, kVsync, 3)) {
            settings.vsync = vsync - 1;
        }

        section("HUD");
        const bool wide_hud = settings.aspect != 1;
        ImGui::BeginDisabled(!wide_hud);
        static const char* const kLayouts[] = {"Centered 4:3", "Anchored to edges"};
        int layout = settings.hud_anchor ? 1 : 0;
        if (combo_row("HUD layout", "How the HUD sits on a wide picture. Anchored moves each element to the nearest edge at its original size.", layout, kLayouts, 2)) {
            settings.hud_anchor = layout == 1;
        }
        ImGui::EndDisabled();
        note_if(!wide_hud, "Needs a wide picture");
        {
            const SDL_DisplayMode* display = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
            const int height = settings.resolution_y > 0 ? settings.resolution_y : display != nullptr ? display->h : 0;
            const char* tip = "Auto is the original size up to 1080p and smaller on larger displays.";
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
        if (check_row("Show HUD", "Off hides the score, trick names, timer and tips, for screenshots and video.", show_hud)) {
            settings.hide_hud = !show_hud;
        }
        check_row("Grind balance meter", "The balance bar from the PlayStation version, shown while grinding.", settings.grind_meter);
        check_row("Show song title", "Shows the band and title at the bottom left when a song starts in a level, for the game's own songs and your custom ones.",
                  settings.music_now_playing);
        check_row("FPS counter", nullptr, settings.show_fps);
    }

    void graphics_tab() {
        section("Resolution and output");
        combo_row("Render resolution", "The resolution the game draws at. Native matches the window.", settings.internal_resolution, kInternalResolutionOptions.data(),
                  kInternalResolutionOptions.size());
        // the output looks scale a picture smaller than the window, so they exist at the two original sizes only: at Native the target is the window's own (or a
        // supersampled one that comes down through its own filter) and the look is always Clean. The stored choice is kept for the PlayStation and PC sizes
        const bool native = settings.internal_resolution >= 2;
        int look = native ? 0 : settings.scaling;
        ImGui::BeginDisabled(native);
        if (combo_row("Output",
                      "How the picture is scaled to the window. Clean: smooth. Sharp pixels: whole-number steps with soft edges. Nearest pixels: hard edges. CRT: scanlines and "
                      "a phosphor mask. Not used at Native.",
                      look, kScalingOptions.data(), kScalingOptions.size())) {
            settings.scaling = look;
        }
        ImGui::EndDisabled();
        note_if(native, "Needs Render resolution: PlayStation or PC");
        check_row("Curved screen",
                  "Bends the picture like the glass of a CRT tube, with rounded corners. It works with any output and any render resolution.", settings.crt_curve);
        ImGui::BeginDisabled(settings.internal_resolution != 0);
        check_row("PlayStation dither",
                  "Adds the PlayStation's 4 x 4 dither pattern and 15-bit colour, like the console's own picture. It is applied to the finished picture, not to each polygon as the "
                  "console did, so it is an approximation. Only at Render resolution PlayStation (512 x 240).",
                  settings.psx_dither);
        ImGui::EndDisabled();
        note_if(settings.internal_resolution != 0, "Needs Render resolution: PlayStation");

        section("Quality");
        ImGui::BeginDisabled(!native);
        int supersample = supersample_option_index(settings.supersample);
        if (combo_row("Supersampling", "Draws larger and scales down for the cleanest picture, at a high GPU cost: 2x is four times the pixels. Lowered automatically "
                                       "when the GPU cannot hold it. Needs Render resolution: Native.",
                      supersample, kSupersampleOptions.data(), kSupersampleOptions.size())) {
            settings.supersample = kSupersampleValues[static_cast<std::size_t>(supersample)];
        }
        ImGui::EndDisabled();
        note_if(!native, "Needs Render resolution: Native");
        static const char* const kMsaa[] = {"Off", "2x MSAA", "4x MSAA", "8x MSAA"};
        int msaa = settings.msaa == 0 ? 0 : settings.msaa == 2 ? 1 : settings.msaa == 4 ? 2 : 3;
        if (combo_row("Anti-aliasing", "Smooths the edges of polygons.", msaa, kMsaa, 4)) {
            settings.msaa = msaa == 0 ? 0 : 2 << (msaa - 1);
        }
        ImGui::BeginDisabled(settings.msaa == 0);
        check_row("Transparency anti-aliasing", "Also smooths fences, grass and other cut-out textures. Needs anti-aliasing.", settings.smooth_cutouts);
        ImGui::EndDisabled();
        note_if(settings.msaa == 0, "Needs anti-aliasing");
        combo_row("Ambient occlusion",
                  "Darkens creases and contact areas where surfaces meet, such as under ramps, along walls and around the skater's feet, to add depth to the scene. "
                  "High uses more samples than Low, at a small GPU cost.",
                  settings.ambient_occlusion, kAmbientOcclusionOptions.data(), kAmbientOcclusionOptions.size());

        section("Textures");
        static const char* const kTextureSets[] = {"PC (higher quality)", "PlayStation (lower quality)"};
        int texture_set = settings.use_psx_textures ? 1 : 0;
        if (combo_row("Texture set", "PC uses the PC version's higher-resolution textures. PlayStation uses the console's originals, which are lower resolution.",
                      texture_set, kTextureSets, 2)) {
            settings.use_psx_textures = texture_set == 1;
        }
        static const char* const kColours[] = {"PC (lighter)", "PlayStation (richer colour)"};
        int colour = settings.psx_colour ? 1 : 0;
        if (combo_row("Colour balance", "PC is the PC version's lighter gamma. PlayStation is the console's richer colour.", colour, kColours, 2)) {
            settings.psx_colour = colour == 1;
        }
        ImGui::BeginDisabled(settings.use_psx_textures);
        check_row("True-colour textures",
                  "Draws the PC textures in all 24 bits of colour instead of 15, which removes the banding in skies and soft shading. The first Play after a change takes a few "
                  "seconds to prepare them. Upscaled textures, when on, take priority.",
                  settings.true_colour);
        ImGui::EndDisabled();
        note_if(settings.use_psx_textures, "Not used with the PlayStation textures");
        combo_row("Texture filtering", "Smooth blends textures. Sharp keeps the original blocky look.", settings.texture_filter, kTextureFilterOptions.data(),
                  kTextureFilterOptions.size());
        ImGui::BeginDisabled(settings.texture_filter == 0);
        int anisotropy = anisotropy_option_index(settings.anisotropy);
        if (combo_row("Anisotropic filtering", "Keeps ground and walls sharp in the distance and at steep angles. Needs smooth filtering.", anisotropy,
                      kAnisotropyOptions.data(), kAnisotropyOptions.size())) {
            settings.anisotropy = kAnisotropyValues[static_cast<std::size_t>(anisotropy)];
        }
        ImGui::EndDisabled();
        note_if(settings.texture_filter == 0, "Needs smooth filtering");
        ImGui::BeginDisabled(settings.texture_filter == 0);
        check_row("Crisp HUD and menus", "Keeps 2D art and text sharp when scaled up. Needs smooth filtering.", settings.sharp_hud);
        ImGui::EndDisabled();
        note_if(settings.texture_filter == 0, "Needs smooth filtering");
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
        if (combo_row("Fog", "How far you see before the level fades into fog, as a multiple of each level's own fog distance (the PlayStation's).", fog, fog_names.data(), fog_names.size())) {
            settings.fog_distance = kFogOptions[static_cast<std::size_t>(fog)].distance;
        }
        int detail = detail_option_index(settings.detail_distance);
        if (combo_row("Object detail", "How far away objects keep their full model and stay drawn.", detail, kDetailOptions.data(), kDetailOptions.size())) {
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
        ImGui::TextWrapped("The controls need THawk2.exe's key table, which could not be read: %s", tables_error.c_str());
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
        row("Connected", "Xbox, PlayStation, Switch Pro and other SDL controllers work.");
        if (count == 0) {
            ImGui::TextColored(kDim, "No controller connected");
        } else {
            ImGui::TextColored(kGood, "%s", name != nullptr ? name : "Controller connected");
        }
        tooltip("Xbox, PlayStation, Switch Pro and other SDL controllers work.");
        SDL_free(pads);
        int stick = static_cast<int>(settings.movement_stick) + 1;
        static const char* const kSticks[] = {"D-pad only", "Left stick", "Right stick"};
        if (combo_row("Movement", "The stick that moves the skater and the menus, besides the d-pad. The other stick swings the camera (Camera stick, below).", stick, kSticks,
                      3)) {
            settings.movement_stick = static_cast<MovementStick>(stick - 1);
        }
        note_if(settings.movement_stick == MovementStick::Right, "The left stick looks around");
        combo_row("Vibration", "Game setting leaves it to the in-game options.", settings.vibration, kSwitchOptions.data(), kSwitchOptions.size());
        combo_row("Player 1 in Split Screen", "What player one plays with in a Split Screen (the home page's Together section). Everywhere else the game takes the keyboard and "
                                              "the first controller, as it always has. Player two's device is on the Player 2 page.",
                  settings.player_one_device, kPlayerOneDevices.data(), kPlayerOneDevices.size());
        check_row("DirectInput support (slow)", "For an older controller that does not show up otherwise. On some PCs it makes the launcher and the game take about "
                                       "20 seconds longer to start. Takes effect the next time the launcher starts.", settings.directinput_pads);

        section("Camera stick");
        check_row("Look around", "The stick that does not move the skater swings the camera round the skater and back when let go.", settings.camera_stick);
        ImGui::BeginDisabled(!settings.camera_stick);
        slider_row("Sensitivity", "How far the camera swings at full push.", settings.camera_sensitivity, 1, 9);
        ImGui::EndDisabled();
        note_if(!settings.camera_stick, "Needs Look around");
        ImGui::BeginDisabled(!settings.camera_stick);
        check_row("Invert left-right", "Push right to look left.", settings.camera_invert_x);
        check_row("Invert up-down", "Push up to look down.", settings.camera_invert_y);
        ImGui::EndDisabled();

        section("Buttons");
        dim_wrapped("Choose a button from a list, or click Bind and press the button on the controller.");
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
                if (button("Bind", "Press a button on the controller to bind it.", -FLT_MIN)) {
                    capture = Capture{true, true, a, 0, ""};
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        if (button("Reset buttons", "Puts every button above back to its default. Movement and the camera stick are not changed.")) {
            bindings.pad = tables->default_pad;
        }
        binding_problems_box();
    }

    void keyboard_tab() {
        if (!tables_ready()) {
            return;
        }
        const char* tip = "Click to change, right-click to clear. An action can have up to three keys.";
        dim_wrapped("Click a key to change it, right-click to clear it. An action can have up to three keys.");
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
        if (button("Reset keys", "Puts every key back to its default. The hotkeys are not changed.")) {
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
        dim_wrapped("Click a field, then press the key, or the controller buttons together. Right-click clears it. Hold is how long it must stay down.");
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
                const std::string key_tip = overlap.empty() ? std::string("Click, then press a key. Hold Ctrl, Alt or Shift for a combination. Right-click to clear.")
                                                            : "The game also uses this key for " + overlap + ": both happen.";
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
                if (button((hotkey_pad_name(binding.pad) + "##pad").c_str(), "Click, then press the buttons together and release. Right-click to clear.", -FLT_MIN)) {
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
        if (button("Reset hotkeys", "F8 screenshot, F5 retry, Alt+Enter fullscreen, L3 + R3 held for a second to quit, [ and ] the hour. The keyboard and controller bindings are not changed.")) {
            for (std::size_t h = 0; h < kHotkeyCount; ++h) {
                settings.hotkeys[h] = default_hotkey(static_cast<Hotkey>(h));
            }
        }
    }

    void audio_tab() {
        section("Volume");
        slider_row("Music", "The game's music level at every launch. It can still be changed in the game.", settings.music_level, 0, 10);
        slider_row("Sound effects", "The game's sound effects level at every launch. It can still be changed in the game.", settings.sfx_level, 0, 10);

        section("Custom soundtrack");
        check_row("Enabled", "Plays your own Bink (.bik) songs from Mods\\Music in levels, in place of the game's. Music packs can be dropped in as folders.",
                  settings.custom_music);
        ImGui::BeginDisabled(!settings.custom_music);
        check_row("Shuffle", nullptr, settings.music_shuffle);
        check_row("Include original soundtrack", nullptr, settings.music_include_default);
        if (!music_scanned) {
            rescan_music();
        }
        std::vector<std::string> off = opentony::music::split_list(settings.music_folders_off);
        std::size_t songs = 0;
        row("Folders", "Untick a folder to leave its songs out.");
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
            tooltip("Put .bik songs or music pack folders in Mods\\Music, then Rescan. Until then the game plays its own music.");
        } else if (songs == 0) {
            ImGui::TextColored(kNote, "No songs selected: the game plays its own music");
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
        combo_row("Autokick", "Pushes the skater along without kicking. Game setting leaves it to the in-game options.", settings.autokick, kSwitchOptions.data(),
                  kSwitchOptions.size());
        static const char* const kCameras[] = {"Default (close)", "Alternate (far)"};
        combo_row("Starting camera", "The camera each level starts with. The camera button still switches between the two.", settings.default_camera, kCameras, 2);

        section("Game");
        check_row("Pause when unfocused", "Opens the pause menu when you switch to another window during a level.", settings.pause_on_focus_loss);
        check_row("Intro movies", "Plays the intro movies when the game starts.", settings.play_movies);

        section("Unlocks");
        check_row("All cheats", "Every cheat can be switched on in Options > Cheats. Your career save is not changed.", settings.unlock_cheats);
        check_row("All movies", "Every movie can be played from Options > Movies. Your career save is not changed.", settings.unlock_movies);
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
        const char* tip = !have    ? "Create the high-resolution textures first with Upscale textures..."
                          : !detail ? "Requires smooth texture filtering with anisotropic filtering, which keeps high-resolution textures from shimmering in the distance."
                                    : "Replaces the game's textures with the high-resolution set. At 4x, uses up to about 190 MB of extra video memory and adds about "
                                      "a second of loading, spread over the first moments of a level.";
        ImGui::BeginDisabled(!have || !detail);
        check_row("Upscaled textures", tip, settings.upscaled_textures);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (button("Upscale textures...", "Create, update or delete the high-resolution textures.")) {
            open_upscale();
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        if (!have || !detail) {
            ImGui::TextColored(kNote, "%s", !have ? "Not created yet" : "Requires smooth filtering with anisotropic filtering");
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
        ImGui::TextWrapped("Creates high-resolution versions of the game's textures on this PC. World textures are upscaled with an AI model; the HUD, fonts "
                           "and menus are enlarged pixel for pixel so they stay crisp.");
        ImGui::Spacing();
        ImGui::TextColored(kDim, "%s", "Requires a graphics card with Vulkan support. The first run takes about 10 to 15 minutes. You can cancel at any time "
                                       "and continue later.");

        section("Status");
        const auto status_row = [this](const char* label, const std::string& value) {
            ImGui::TextUnformatted(label);
            ImGui::SameLine(px(170.0f));
            ImGui::TextUnformatted(value.c_str());
        };
        status_row("Upscaler", st.tool && st.models ? "Installed" : st.tool ? "Model not installed" : "Not installed");
        status_row("Game textures", st.census      ? opentony::scores::thousands(st.dumped) + " found"
                                    : st.dumped > 0 ? opentony::scores::thousands(st.dumped) + " found (scan not finished)"
                                                    : "Not scanned yet");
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
        component(std::string(t.name), std::string("runs the AI model on your graphics card. ") + t.licence + ".");
        if (m != nullptr) {
            component(m->author, std::string("AI model for world textures. ") + m->licence + ", for personal use.");
        }
        if (plan.empty()) {
            ImGui::TextColored(kDim, "%s", "Both are installed.");
        } else {
            ImGui::TextColored(kDim, "Downloaded from GitHub when you start (%.0f MB) and verified by SHA-256. Neither is distributed with THPSource2.",
                               static_cast<double>(us::download_bytes(plan)) / 1048576.0);
        }
        ImGui::PopTextWrapPos();

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::BeginDisabled(task.running || !check.usable());
        if (button(have ? "Update" : "Start", "Downloads anything missing, scans the game for its textures, then upscales them. Work already done is kept.",
                   px(120.0f))) {
            start_upscale();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(st.upscaled == 0);
        if (button("Delete", "Deletes the upscaled textures (Data\\Upscaled). The upscaler and the scanned textures are kept, so they can be recreated "
                             "without downloading again.")) {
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
            const char* tip = "Every high score entry starts with these three letters; a letter changed on the entry screen applies to that score only. Leave empty to "
                              "use the game's.";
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
                ImGui::TextColored(kNote, "Needs three letters");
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

    void open_stats() {
        load_stats();   // read each time the page opens, and when the game returns
        stats_fact = stats_fact == 0 ? SDL_GetPerformanceCounter() % 9973 + 1 : stats_fact + 1;
        view = View::Stats;
    }

    // One of the top row's big numbers: its value large, its name small under it
    void big_number(const char* label, const std::string& value) {
        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 2.0f);
        ImGui::TextUnformatted(value.c_str());
        ImGui::PopFont();
        ImGui::TextColored(kDim, "%s", label);
    }

    // The Stats page's sub-pages (remembered while the launcher runs; --page stats-<name>)
    static constexpr const char* kStatsPages[] = {"Overview", "Levels", "Skaters", "Tricks", "Records", "History"};
    static constexpr int kStatsPageCount = static_cast<int>(std::size(kStatsPages));

    // The width segmented() takes for these names
    float segmented_width(const char* const* names, std::size_t count) const {
        const ImGuiStyle& style = ImGui::GetStyle();
        float w = 0.0f;
        for (std::size_t k = 0; k < count; ++k) {
            w += ImGui::CalcTextSize(names[k]).x + style.FramePadding.x * 2.0f + (k == 0 ? 0.0f : px(4.0f));
        }
        return w;
    }

    void stats_page() {
        namespace st = opentony::stats;
        ImGui::Spacing();
        const st::Units units = settings.stats_imperial ? st::Units::imperial : st::Units::metric;
        {   // the sub-pages at the left of the row, the units at the right (remembered: [Launcher] StatsUnits, saved as every change is)
            const float row_left = ImGui::GetCursorPosX();
            const float row_right = row_left + ImGui::GetContentRegionAvail().x;
            ImGui::BeginGroup();
            segmented("##statssub", stats_sub, kStatsPages, kStatsPageCount);
            ImGui::EndGroup();
            static const char* const kUnits[] = {"Metric", "Imperial"};
            int imperial = settings.stats_imperial ? 1 : 0;
            ImGui::SameLine();
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(16.0f), row_right - segmented_width(kUnits, 2)));
            ImGui::BeginGroup();
            if (segmented("##statsunits", imperial, kUnits, 2)) {
                settings.stats_imperial = imperial == 1;
            }
            ImGui::EndGroup();
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", "Distances and speeds in metres and km/h, or in feet, miles and mph.");
            }
            if (stat_file.bad_lines > 0) {
                const std::string skipped = std::to_string(stat_file.bad_lines) + " unreadable line" + (stat_file.bad_lines == 1 ? "" : "s") + " skipped";
                ImGui::SetCursorPosX(std::max(row_left, row_right - ImGui::CalcTextSize(skipped.c_str()).x));
                ImGui::TextColored(kNote, "%s", skipped.c_str());
            }
        }
        ImGui::Spacing();
        ImGui::Spacing();
        if (stat_file.visits.empty()) {
            ImGui::TextColored(kDim, "%s", "No stats yet: go skate.");
            return;
        }
        switch (stats_sub) {
            case 1:
                if (stats_level >= 0) {
                    stats_place_page(true, stats_level, units);
                } else {
                    stats_levels(units);
                }
                break;
            case 2:
                if (stats_skater >= 0) {
                    stats_place_page(false, stats_skater, units);
                } else {
                    stats_skaters(units);
                }
                break;
            case 3: stats_tricks(); break;
            case 4: stats_records(units); break;
            case 5: stats_history(); break;
            default: stats_overview(units); break;
        }
    }

    // A level's or a skater's page is open: Back and Esc return to the grid of all of them first
    bool stats_back() {
        if (view != View::Stats) {
            return false;
        }
        if (stats_sub == 1 && stats_level >= 0) {
            stats_level = -1;
            return true;
        }
        if (stats_sub == 2 && stats_skater >= 0) {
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
            ImGui::TextColored(kDim, "%s", title);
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
        namespace sc = opentony::scores;
        const std::vector<st::Visit>& visits = stat_file.visits;
        const st::Totals life = st::lifetime(visits);
        // the hero row: four big numbers
        if (ImGui::BeginTable("##topnumbers", 4, ImGuiTableFlags_SizingStretchSame)) {
            const auto cell = [this](const char* label, const std::string& value) {
                ImGui::TableNextColumn();
                big_number(label, value);
            };
            cell("Time skating", st::duration_text(life.millis));
            cell("Distance", life.counters.count("dist") != 0 ? st::distance_text(life.counter("dist"), units) : std::string("-"));
            cell("Tricks landed", sc::thousands(life.counter("tricks")));
            cell("Bails", sc::thousands(life.counter("bails")));
            ImGui::EndTable();
        }
        ImGui::Spacing();
        ImGui::Spacing();
        // the style mix and the archetype it names
        const st::StyleMix mix = st::style_mix(visits);
        const st::Archetype type = st::archetype(mix);
        if (type.known) {
            ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.5f);
            ImGui::TextColored(kAccent, "%s", type.title.c_str());
            ImGui::PopFont();
            ImGui::SameLine(0.0f, px(12.0f));
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kDim, "%s", type.why.c_str());
        } else {
            stats_heading("Your style");
            ImGui::TextColored(kDim, "A title once you have %s.", type.need.c_str());
        }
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
                        ImGui::TextColored(kDim, "Needs %s.", pick.need.c_str());
                        ImGui::PopTextWrapPos();
                    }
                });
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", tip);
                }
            };
            const st::Pick home = st::home_turf(visits), foe = st::nemesis(visits), trick = st::signature_trick(visits), skater = st::main_skater(visits);
            card("##home", "Home Turf", home, st::duration_text(home.millis) + " skated", "The level you have skated longest.");
            card("##nemesis", "Nemesis", foe, st::per_minute_text(foe.value, foe.millis) + " bails a minute (" + sc::thousands(foe.value) + ")",
                 "The level you bail on most, for its time: among the levels you have skated 10 minutes or more.");
            card("##trick", "Signature Trick", trick, "landed " + sc::thousands(trick.value) + (trick.value == 1 ? " time" : " times"),
                 "The trick you have landed most (grinds and manuals are tricks too).");
            card("##skater", "Main Skater", skater, "Loyalty " + st::percent_text(skater.value) + ", " + st::duration_text(skater.millis),
                 "The skater you have skated longest, and their share of all your time.");
            ImGui::EndTable();
        }
        ImGui::Spacing();
        // the last session: what the newest game start added, and any record it holds
        const st::SessionSummary last = st::last_session(visits);
        if (last.any) {
            stats_card("##lastsession", "Last session", 0.0f, [&]() {
                std::string line = st::duration_text(last.millis) + " skating, " + std::to_string(last.visits) + (last.visits == 1 ? " visit" : " visits");
                for (const char* key : {"tricks", "bails"}) {
                    const auto found = last.counters.find(key);
                    const std::int64_t n = found == last.counters.end() ? 0 : found->second;
                    const bool tricks = std::string(key) == "tricks";
                    line += ", " + sc::thousands(n) + (tricks ? (n == 1 ? " trick landed" : " tricks landed") : (n == 1 ? " bail" : " bails"));
                }
                ImGui::TextUnformatted(line.c_str());
                std::string levels;
                for (std::size_t k = 0; k < last.levels.size(); ++k) {
                    levels += (k == 0 ? "" : ", ") + last.levels[k];
                }
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(kDim, "%s", ("Played: " + levels).c_str());
                ImGui::PopTextWrapPos();
                std::string records;   // the records it holds now, on one wrapped line (a sitting of many visits may set most of them)
                int count = 0;
                for (const auto& [key, best] : last.new_records) {
                    if (!st::shown_record(key)) {
                        continue;   // the biggest combo is High Scores' (its Combos board)
                    }
                    records += (records.empty() ? "" : ", ") + st::key_label(key) + " " + st::counter_text(key, best.value, units);
                    ++count;
                }
                if (count > 0) {
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextColored(kAccent, "%s %s", count == 1 ? "New record:" : "New records:", records.c_str());
                    ImGui::PopTextWrapPos();
                }
            });
        }
        // a fun fact, a different one each time the page opens (a click shows the next)
        const std::vector<std::string> facts = st::fun_facts(visits, units);
        if (!facts.empty()) {
            ImGui::Spacing();
            const std::string& fact = facts[stats_fact % facts.size()];
            ImGui::TextColored(kNote, "%s", "Did you know?");
            ImGui::SameLine(0.0f, px(8.0f));
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(fact.c_str());
            ImGui::PopTextWrapPos();
            if (ImGui::IsItemClicked()) {
                ++stats_fact;
            }
            if (ImGui::IsItemHovered() && facts.size() > 1) {
                ImGui::SetTooltip("%s", "Click for another.");
            }
        }
        ImGui::Spacing();
        ImGui::Spacing();
        // lifetime: every total the file has, folded away
        const ImVec4 frame = ImGui::GetStyle().Colors[ImGuiCol_FrameBg];
        ImGui::PushStyleColor(ImGuiCol_Header, frame);   // a quiet fold, not the accent's band
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImGui::GetStyle().Colors[ImGuiCol_FrameBgHovered]);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImGui::GetStyle().Colors[ImGuiCol_FrameBgActive]);
        const bool open = ImGui::CollapsingHeader("Lifetime: every total");
        ImGui::PopStyleColor(3);
        if (open) {
            if (ImGui::BeginTable("##lifetime", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp, ImVec2(px(520.0f), 0))) {
                ImGui::TableSetupColumn("##what", ImGuiTableColumnFlags_WidthStretch, 1.4f);
                ImGui::TableSetupColumn("##total", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                for (const st::Row& row : st::lifetime_rows(visits, units)) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(row.label.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(row.value.c_str());
                }
                ImGui::EndTable();
            }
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

    // A small tag beside a name: "Home Turf", "Nemesis". Drawn centred on the item before it (a heading is taller than the tag), and it takes that item's height,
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
    void share_bar(float share, const std::string& text, ImVec4 colour, float width) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight();
        draw->AddRectFilled(at, ImVec2(at.x + width, at.y + h), ImGui::GetColorU32(ImGuiCol_FrameBg), px(3.0f));
        if (share > 0.0f) {
            draw->AddRectFilled(at, ImVec2(at.x + std::max(width * std::min(share, 1.0f), px(2.0f)), at.y + h), ImGui::GetColorU32(colour), px(3.0f));
        }
        draw->AddText(ImVec2(at.x + px(6.0f), at.y), ImGui::GetColorU32(ImGuiCol_Text), text.c_str());
        ImGui::Dummy(ImVec2(width, h));
    }

    // The grid of cards of the Levels and Skaters sub-pages: a click opens the one's page
    void stats_place_cards(const std::vector<opentony::stats::Place>& places, bool levels, opentony::stats::Units units) {
        namespace st = opentony::stats;
        namespace sc = opentony::scores;
        const std::vector<st::Visit>& visits = stat_file.visits;
        const st::Pick home = levels ? st::home_turf(visits) : st::main_skater(visits);
        const st::Pick foe = levels ? st::nemesis(visits) : st::Pick{};
        const int columns = std::max(2, static_cast<int>(ImGui::GetContentRegionAvail().x / px(250.0f)));
        const float card_h = ImGui::GetTextLineHeightWithSpacing() * (levels ? 3.0f : 4.0f) + ImGui::GetFontSize() * 1.15f + px(22.0f);   // a skater's has the signature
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
            stats_card("##card", levels ? "Level" : "Skater", card_h, [&]() {
                ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.15f);
                ImGui::TextUnformatted(p.name.c_str());
                ImGui::PopFont();
                if (home.any && home.id == p.id) {
                    stats_tag(levels ? "Home Turf" : "Main", kGold);
                }
                if (foe.any && foe.id == p.id) {
                    stats_tag("Nemesis", kBad);
                }
                if (dim) {
                    ImGui::TextColored(kDim, "%s", levels ? "Never skated" : "Never played");
                    return;
                }
                ImGui::Text("%s, %s %s", st::duration_text(p.millis).c_str(), sc::thousands(p.visits).c_str(), p.visits == 1 ? "visit" : "visits");
                if (levels) {
                    ImGui::TextColored(kDim, "%s bails a minute", st::per_minute_text(p.bails, p.millis).c_str());
                } else {
                    const std::vector<st::Visit> mine = st::skater_visits(visits, p.id);
                    const st::Pick trick = st::signature_trick(mine);
                    const st::Archetype type = st::archetype(st::style_mix(mine));
                    ImGui::TextColored(kDim, "%s%s", p.has_dist ? (st::distance_text(p.dist, units) + ", ").c_str() : "",
                                       type.known ? type.title.c_str() : "style: needs 5 min");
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
        const auto [visited, of] = st::visited_count(places, true);
        stats_heading(("Tourist: " + std::to_string(visited) + " of " + std::to_string(of) + " levels skated").c_str());
        dim_wrapped("A card for every level: click one for its page. Bails a minute is the level's bails for its time.");
        ImGui::Spacing();
        stats_place_cards(places, true, units);
        ImGui::Spacing();
        ImGui::Spacing();
        stats_grid();
    }

    // The skater by level grid: a cell per pair played, its shade the time (the most-played pair is the brightest), its tooltip the time and the visits
    void stats_grid() {
        namespace st = opentony::stats;
        namespace sc = opentony::scores;
        const auto grid = st::skater_level_grid(stat_file.visits);
        std::vector<int> skaters, levels;
        std::int64_t most = 1;
        for (const auto& [key, cell] : grid) {
            if (std::find(skaters.begin(), skaters.end(), key.first) == skaters.end()) {
                skaters.push_back(key.first);
            }
            if (std::find(levels.begin(), levels.end(), key.second) == levels.end()) {
                levels.push_back(key.second);
            }
            most = std::max(most, cell.millis);
        }
        std::sort(skaters.begin(), skaters.end());
        std::sort(levels.begin(), levels.end());
        if (skaters.empty()) {
            return;
        }
        stats_heading("Who you take where");
        dim_wrapped("Time skated by each skater on each level.");
        const int columns = static_cast<int>(levels.size()) + 1;
        const float grid_h = ImGui::GetFrameHeight() * static_cast<float>(skaters.size() + 1) + ImGui::GetStyle().ScrollbarSize + px(6.0f);
        if (!ImGui::BeginTable("##grid", columns, ImGuiTableFlags_BordersInner | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX,
                               ImVec2(0.0f, grid_h))) {
            return;
        }
        ImGui::TableSetupColumn("##who", ImGuiTableColumnFlags_WidthFixed, px(150.0f));
        for (const int level : levels) {
            ImGui::TableSetupColumn(sc::level_name(level), ImGuiTableColumnFlags_WidthFixed, px(86.0f));
        }
        ImGui::TableHeadersRow();
        for (const int skater : skaters) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(sc::skater_name(skater));
            for (const int level : levels) {
                ImGui::TableNextColumn();
                const auto found = grid.find({skater, level});
                if (found == grid.end()) {
                    continue;
                }
                const float shade = 0.15f + 0.85f * std::sqrt(static_cast<float>(found->second.millis) / static_cast<float>(most));
                ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, ImGui::GetColorU32(ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.8f * shade)));
                ImGui::TextUnformatted(st::duration_text(found->second.millis).c_str());
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s on %s: %s, %lld %s", sc::skater_name(skater), sc::level_name(level), st::duration_text(found->second.millis).c_str(),
                                      static_cast<long long>(found->second.visits), found->second.visits == 1 ? "visit" : "visits");
                }
            }
        }
        ImGui::EndTable();
    }

    void stats_skaters(opentony::stats::Units units) {
        namespace st = opentony::stats;
        const std::vector<st::Place> places = st::skater_places(stat_file.visits);
        const auto [played, of] = st::visited_count(places, false);
        stats_heading(("Crew: " + std::to_string(played) + " of " + std::to_string(of) + " skaters played").c_str());
        dim_wrapped("A card for every skater: click one for their page.");
        ImGui::Spacing();
        stats_place_cards(places, false, units);
    }

    // A level's or a skater's page: what was done there or with them
    void stats_place_page(bool level, int id, opentony::stats::Units units) {
        namespace st = opentony::stats;
        namespace sc = opentony::scores;
        const std::vector<st::Visit>& all = stat_file.visits;
        const std::vector<st::Visit> mine = level ? st::level_visits(all, id) : st::skater_visits(all, id);
        if (button(level ? "< All levels" : "< All skaters", "Back to every card. Esc also goes back.")) {
            (level ? stats_level : stats_skater) = -1;
            return;
        }
        ImGui::SameLine(0.0f, px(14.0f));
        ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.5f);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(level ? sc::level_name(id) : sc::skater_name(id));
        ImGui::PopFont();
        const st::Pick home = level ? st::home_turf(all) : st::main_skater(all);
        const st::Pick foe = level ? st::nemesis(all) : st::Pick{};
        if (home.any && home.id == id) {
            stats_tag(level ? "Home Turf" : "Main Skater", kGold);
        }
        if (foe.any && foe.id == id) {
            stats_tag("Nemesis", kBad);
        }
        if (mine.empty()) {
            ImGui::TextColored(kDim, "%s", level ? "Never skated here yet." : "Never played yet.");
            return;
        }
        ImGui::Spacing();
        const st::Totals t = st::lifetime(mine);
        if (ImGui::BeginTable("##placenumbers", 4, ImGuiTableFlags_SizingStretchSame)) {
            const auto cell = [this](const char* label, const std::string& value) {
                ImGui::TableNextColumn();
                big_number(label, value);
            };
            cell("Time skating", st::duration_text(t.millis));
            cell("Visits", sc::thousands(t.visits));
            cell("Sessions", sc::thousands(static_cast<std::int64_t>(st::sessions(mine).size())));
            cell("Distance", t.counters.count("dist") != 0 ? st::distance_text(t.counter("dist"), units) : std::string("-"));
            ImGui::EndTable();
        }
        ImGui::Spacing();
        const st::Archetype type = st::archetype(st::style_mix(mine));
        if (type.known) {
            ImGui::TextColored(kAccent, "%s", type.title.c_str());
            ImGui::SameLine(0.0f, px(10.0f));
            ImGui::TextColored(kDim, "%s", type.why.c_str());
        }
        style_bar(st::style_mix(mine));
        ImGui::Spacing();
        ImGui::Spacing();
        // two columns: the tricks and the people or places at the left, the records and the moments at the right
        if (ImGui::BeginTable("##placecols", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_PadOuterX)) {
            ImGui::TableNextColumn();
            stats_heading("Top tricks");
            const std::vector<st::TrickCount> tricks = st::trick_counts(mine);
            const float bar_w = ImGui::GetContentRegionAvail().x - px(8.0f);
            int shown = 0;
            const std::int64_t top = tricks.empty() ? 1 : std::max<std::int64_t>(tricks.front().landed, 1);
            for (const st::TrickCount& tc : tricks) {
                if (tc.landed <= 0 || st::trick_kind(tc.name) == st::TrickKind::bonus) {
                    continue;
                }
                share_bar(static_cast<float>(tc.landed) / static_cast<float>(top), st::shown_name(tc.name) + "  " + sc::thousands(tc.landed),
                          ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.55f), bar_w);
                if (++shown == 5) {
                    break;
                }
            }
            if (shown == 0) {
                ImGui::TextColored(kDim, "%s", "No trick line landed yet.");
            }
            if (st::has_bailed_tricks(mine)) {
                const st::Pick k = st::kryptonite(mine);
                ImGui::Spacing();
                if (k.any) {
                    ImGui::TextColored(kBad, "Kryptonite");
                    ImGui::SameLine();
                    ImGui::Text("%s: bailed on %s, landed %s", k.name.c_str(), sc::thousands(k.value).c_str(), sc::thousands(k.millis).c_str());
                } else {
                    ImGui::TextColored(kDim, "Kryptonite: needs %s.", k.need.c_str());
                }
            }
            if (!level) {
                const std::vector<st::TrickCount> specials = st::specials_landed(mine);
                if (!specials.empty()) {
                    ImGui::Spacing();
                    stats_heading("Specials");
                    for (const st::TrickCount& s : specials) {
                        ImGui::BulletText("%s  %s", st::shown_name(s.name).c_str(), sc::thousands(s.landed).c_str());
                    }
                }
            }
            ImGui::Spacing();
            stats_heading(level ? "Skaters here" : "Levels skated");
            const std::vector<st::UseRow> rows = level ? st::skaters_used(mine) : st::levels_skated(mine);
            const std::int64_t most = rows.empty() ? 1 : std::max<std::int64_t>(rows.front().millis, 1);
            for (const st::UseRow& r : rows) {
                share_bar(static_cast<float>(r.millis) / static_cast<float>(most), r.name + "  " + st::duration_text(r.millis), ImVec4(0.30f, 0.62f, 0.95f, 0.55f), bar_w);
            }
            if (level) {
                const std::vector<st::GapFound> gaps = st::gaps_found(mine);
                ImGui::Spacing();
                stats_heading(("Gaps found here: " + std::to_string(gaps.size())).c_str());
                if (gaps.empty()) {
                    ImGui::TextColored(kDim, "%s", "None yet.");
                }
                for (const st::GapFound& g : gaps) {
                    ImGui::BulletText("%s%s", g.name.c_str(), g.times > 1 ? (" x " + sc::thousands(g.times)).c_str() : "");
                }
            }
            ImGui::TableNextColumn();
            stats_heading("Records");
            const auto records = st::record_list(mine);
            if (records.empty()) {
                ImGui::TextColored(kDim, "%s", "None yet (a visit with a cheat on sets none).");
            }
            if (!records.empty() && ImGui::BeginTable("##placerecords", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("##what", ImGuiTableColumnFlags_WidthStretch, 1.2f);
                ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                for (const auto& [key, best] : records) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(st::key_label(key).c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(st::counter_text(key, best.value, units).c_str());
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s, %s%s%s", level ? best.skater_name.c_str() : best.level_name.c_str(), date_short(best.date).c_str(),
                                          best.text.empty() ? "" : "\n", best.text.c_str());
                    }
                }
                ImGui::EndTable();
            }
            ImGui::Spacing();
            const st::VisitPick worst = st::worst_day(mine), longest = st::marathon(mine);
            if (worst.any) {
                const st::Visit& v = mine[worst.index];
                ImGui::TextColored(kBad, "Worst day at the office");
                ImGui::TextWrapped("%s in one visit: %s, %s, %s", count_text(worst.value, "bail", "bails").c_str(), date_short(v.date).c_str(),
                                   level ? v.skater_name.c_str() : v.level_name.c_str(), st::duration_text(v.millis).c_str());
            }
            if (longest.any) {
                const st::Visit& v = mine[longest.index];
                ImGui::TextColored(kGood, "Marathon");
                ImGui::TextWrapped("%s in one visit: %s, %s", st::duration_text(longest.value).c_str(), date_short(v.date).c_str(),
                                   level ? v.skater_name.c_str() : v.level_name.c_str());
            }
            if (level) {
                const std::vector<st::GoalTime> goals = st::goal_times(mine);
                if (!goals.empty()) {
                    ImGui::Spacing();
                    stats_heading("Career goals: your fastest");
                    for (const st::GoalTime& g : goals) {
                        if (g.best >= 0) {
                            ImGui::BulletText("%s in %s", g.words.c_str(), st::moment_text(g.best).c_str());
                            if (ImGui::IsItemHovered()) {
                                ImGui::SetTooltip("%s, %s; got %lld %s", g.skater_name.c_str(), date_short(g.date).c_str(), static_cast<long long>(g.times),
                                                  g.times == 1 ? "time" : "times");
                            }
                        } else {
                            ImGui::BulletText("%s (only with a cheat on)", g.words.c_str());
                        }
                    }
                }
            }
            ImGui::EndTable();
        }
        if (level) {
            ImGui::Spacing();
            stats_heat(mine, units);
        }
    }

    // A level's map of where you ride (the ride cells, brighter for more time) and bail (red dots), seen from above: x to the right, z up
    void stats_heat(const std::vector<opentony::stats::Visit>& visits, opentony::stats::Units units) {
        namespace st = opentony::stats;
        const st::Heat heat = st::heat_map(visits);
        stats_heading("Where you ride and bail");
        if (!heat.any() || heat.cell_size <= 0) {
            dim_wrapped("The map fills in from your next visits here (the game records where you skate from this version on).");
            return;
        }
        const st::Hotspot hot = st::bail_hotspot(heat);
        if (hot.any) {
            ImGui::TextColored(kBad, "Bail hotspot");
            ImGui::SameLine();
            ImGui::Text("%s within a few metres, mostly %s (the ringed patch)", count_text(hot.bails, "bail", "bails").c_str(), st::doing_text(hot.doing));
        }
        const int wide = heat.max_cx - heat.min_cx + 1, deep = heat.max_cz - heat.min_cz + 1;
        const float avail = ImGui::GetContentRegionAvail().x;
        const float cell = std::max(px(3.0f), std::min({px(14.0f), avail / static_cast<float>(wide), px(420.0f) / static_cast<float>(deep)}));
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const ImVec2 size(cell * static_cast<float>(wide), cell * static_cast<float>(deep));
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(at, ImVec2(at.x + size.x, at.y + size.y), ImGui::GetColorU32(ImGuiCol_FrameBg));
        // a cell's top-left corner on screen: x grows to the right, z grows up
        const auto corner = [&](std::int32_t cx, std::int32_t cz) {
            return ImVec2(at.x + static_cast<float>(cx - heat.min_cx) * cell, at.y + static_cast<float>(heat.max_cz - cz) * cell);
        };
        const ImVec2 mouse = ImGui::GetMousePos();
        std::int64_t hovered_ms = -1;
        for (const auto& [key, ms] : heat.cells) {
            const float shade = 0.12f + 0.88f * std::sqrt(static_cast<float>(ms) / static_cast<float>(std::max<std::int64_t>(heat.max_millis, 1)));
            const ImVec2 a = corner(key.first, key.second);
            const ImVec2 b(a.x + cell, a.y + cell);
            draw->AddRectFilled(a, b, ImGui::GetColorU32(ImVec4(0.30f + 0.65f * shade, 0.62f * shade + 0.1f, 0.95f - 0.6f * shade, 0.25f + 0.75f * shade)));
            if (mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y) {
                hovered_ms = ms;
            }
        }
        const float u = cell / static_cast<float>(heat.cell_size);   // screen pixels a game unit
        for (const st::Spot& s : heat.bails) {
            const ImVec2 p(at.x + (static_cast<float>(s.x) - static_cast<float>(heat.min_cx) * static_cast<float>(heat.cell_size)) * u,
                           at.y + (static_cast<float>(heat.max_cz + 1) * static_cast<float>(heat.cell_size) - static_cast<float>(s.z)) * u);
            draw->AddCircleFilled(p, std::max(px(2.5f), cell * 0.3f), ImGui::GetColorU32(ImVec4(kBad.x, kBad.y, kBad.z, 0.85f)));
        }
        if (hot.any) {
            const ImVec2 a = corner(hot.cx - st::kHotspotReach, hot.cz + st::kHotspotReach);   // the patch's top-left cell (z grows up)
            const float side = cell * static_cast<float>(2 * st::kHotspotReach + 1);
            draw->AddRect(ImVec2(a.x - px(2.0f), a.y - px(2.0f)), ImVec2(a.x + side + px(2.0f), a.y + side + px(2.0f)), ImGui::GetColorU32(kNote), 0.0f, px(2.0f));
        }
        ImGui::Dummy(size);
        if (ImGui::IsItemHovered() && hovered_ms >= 0) {
            ImGui::SetTooltip("%s in this square (%s across)", st::moment_text(hovered_ms).c_str(), st::distance_text(heat.cell_size, units).c_str());
        }
        ImGui::TextColored(kDim, "Each square is %s across. Seen from above; the level itself is not drawn.", st::distance_text(heat.cell_size, units).c_str());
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
            out.push_back(st::CatalogTrick{t.name, t.label, kind, t.special});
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
                        ImGui::TextColored(kDim, "Needs %s.", need.c_str());
                        ImGui::PopTextWrapPos();
                    }
                });
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", tip);
                }
            };
            const st::Pick sig = st::signature_trick(visits);
            card("##sig", "Signature Trick", sig.any, sig.name, "landed " + sc::thousands(sig.value) + (sig.value == 1 ? " time" : " times"), sig.need,
                 "The trick you have landed most (grinds and manuals are tricks too).");
            const st::Pony pony = st::one_trick_pony(visits);
            card("##pony", "One-Trick Pony index", pony.known, pony.known ? st::percent_text(pony.permille) : std::string(),
                 pony.title + " (" + pony.trick + ")", pony.need,
                 "The top trick's share of all your landings: a third or more is a One-Trick Pony, a sixth a Creature of Habit, less a Mixed Bag.");
            const st::Pick kr = st::kryptonite(visits), att = st::most_attempted(visits);
            card("##kryptonite", "Kryptonite", bailed && kr.any, kr.name, "bailed on " + sc::thousands(kr.value) + ", landed " + sc::thousands(kr.millis),
                 bailed ? kr.need : "a game of this version (it counts the tricks of a line you bail)",
                 "The trick you bail on most: the one you were doing when the line ended in a bail (five times or more).");
            card("##attempted", "Most attempted", bailed && att.any, att.name,
                 sc::thousands(att.value) + " tries, " + st::percent_text(att.value > 0 ? (att.millis * 1000 + att.value / 2) / att.value : 0) + " landed",
                 bailed ? att.need : "a game of this version (it counts the tricks of a line you bail)", "Landed and bailed together: the trick you try most.");
            ImGui::EndTable();
        }
        ImGui::Spacing();
        // the split by kind, as one stacked bar
        const st::TrickSplit split = st::trick_split(visits);
        if (split.total() > 0) {
            stats_heading("What you land");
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
        // the top ten: bars of landings, the switch share and (S11 on) the landing rate
        if (ImGui::BeginTable("##trickcols", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_PadOuterX)) {
            ImGui::TableNextColumn();
            stats_heading("Top ten");
            const float bar_w = ImGui::GetContentRegionAvail().x - px(8.0f);
            std::int64_t top = 1;
            int shown = 0;
            for (const st::TrickCount& t : counts) {
                if (t.landed <= 0 || st::trick_kind(t.name) == st::TrickKind::bonus) {
                    continue;
                }
                top = std::max(top, t.landed);
                std::string text = st::shown_name(t.name) + "  " + sc::thousands(t.landed);
                if (t.switched > 0) {
                    text += ", " + st::percent_text((t.switched * 1000 + t.landed / 2) / t.landed) + " switch";
                }
                if (bailed) {
                    text += ", lands " + st::percent_text(st::landing_rate(t));
                }
                share_bar(static_cast<float>(t.landed) / static_cast<float>(top), text, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.55f), bar_w);
                if (++shown == 10) {
                    break;
                }
            }
            if (shown == 0) {
                ImGui::TextColored(kDim, "%s", "No trick line landed yet.");
            }
            ImGui::Spacing();
            const std::vector<st::GapFound> gaps = st::gaps_found(visits);
            std::int64_t gap_times = 0;
            for (const st::GapFound& g : gaps) {
                gap_times += g.times;
            }
            stats_heading("Gaps");
            ImGui::Text("%s different, landed %s %s", sc::thousands(static_cast<std::int64_t>(gaps.size())).c_str(), sc::thousands(gap_times).c_str(),
                        gap_times == 1 ? "time" : "times");
            ImGui::TableNextColumn();
            const std::vector<st::CatalogTrick> catalog = stats_catalog();
            stats_heading(("Vocabulary: " + sc::thousands(st::vocabulary(visits)) + " different tricks").c_str());
            if (catalog.empty()) {
                ImGui::TextColored(kDim, "%s", "The game's trick list is read from the unpacked game files: not there yet.");
            } else {
                const auto [got, of] = st::catalog_reach(visits, catalog);
                ImGui::Text("%lld of the game's %lld flip, grab and lip tricks and manuals", static_cast<long long>(got), static_cast<long long>(of));
                const std::vector<std::size_t> never = st::never_landed(visits, catalog);
                ImGui::Spacing();
                stats_heading(("Never landed yet: " + std::to_string(never.size())).c_str());
                dim_wrapped("Grinds are left out: the game names a grind by its stance and a base its trick list does not hold.");
                std::string list;
                for (std::size_t k = 0; k < never.size(); ++k) {
                    list += (k == 0 ? "" : ", ") + catalog[never[k]].label;
                }
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextUnformatted(list.empty() ? "Every one of them. Respect." : list.c_str());
                ImGui::PopTextWrapPos();
                // the specials (S12): landed ones and the ones never landed
                const auto [sgot, sof] = st::catalog_reach(visits, catalog, true);
                ImGui::Spacing();
                stats_heading(("Specials: " + std::to_string(sgot) + " of " + std::to_string(sof) + " landed").c_str());
                const st::Totals life = st::lifetime(visits);
                if (life.counters.count("special_ms") != 0) {
                    ImGui::TextColored(kDim, "Time with the special meter full: %s", st::duration_text(life.counter("special_ms")).c_str());
                }
                for (const st::TrickCount& s : st::specials_landed(visits)) {
                    ImGui::BulletText("%s  %s", st::shown_name(s.name).c_str(), sc::thousands(s.landed).c_str());
                }
                const std::vector<std::size_t> snever = st::never_landed(visits, catalog, true);
                if (!snever.empty() && ImGui::TreeNode("##snever", "Specials never landed yet: %d", static_cast<int>(snever.size()))) {
                    std::string slist;
                    for (std::size_t k = 0; k < snever.size(); ++k) {
                        slist += (k == 0 ? "" : ", ") + catalog[snever[k]].label;
                    }
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextColored(kDim, "%s", slist.c_str());
                    ImGui::PopTextWrapPos();
                    ImGui::TreePop();
                }
            }
            ImGui::EndTable();
        }
    }

    // Personal bests: a card per record with where, who, when, how long it has stood, and each date it moved
    void stats_records(opentony::stats::Units units) {
        namespace st = opentony::stats;
        const std::vector<st::Visit>& visits = stat_file.visits;
        const auto records = st::record_list(visits);
        dim_wrapped("Your best single moments. A visit with a cheat on sets none. The biggest combo is on High Scores (its Combos board).");
        ImGui::Spacing();
        if (records.empty()) {
            ImGui::TextColored(kDim, "%s", "None yet: go skate.");
            return;
        }
        const std::int64_t today = today_number();
        const int columns = std::max(1, static_cast<int>(ImGui::GetContentRegionAvail().x / px(380.0f)));
        if (!ImGui::BeginTable("##records", columns, ImGuiTableFlags_SizingStretchSame)) {
            return;
        }
        for (const auto& [key, best] : records) {
            ImGui::TableNextColumn();
            ImGui::PushID(key.c_str());
            stats_card("##record", st::key_label(key).c_str(), 0.0f, [&]() {
                ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.5f);
                ImGui::TextUnformatted(st::counter_text(key, best.value, units).c_str());
                ImGui::PopFont();
                ImGui::SameLine(0.0f, px(10.0f));
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(kGood, "%s", st::standing_text(st::standing_days(best.date, today)).c_str());
                ImGui::TextColored(kDim, "%s, %s, %s", best.level_name.c_str(), best.skater_name.c_str(), date_short(best.date).c_str());
                if (!best.text.empty()) {
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextUnformatted(best.text.c_str());
                    ImGui::PopTextWrapPos();
                }
                const std::vector<st::RecordStep> steps = st::record_timeline(visits, key);
                if (steps.size() > 1) {   // the first mark, and how often it moved since
                    const std::string line = "First " + st::counter_text(key, steps.front().value, units) + " on " + date_short(steps.front().date) + ", beaten " +
                                             count_text(static_cast<std::int64_t>(steps.size() - 1), "time", "times") + " since";
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextColored(kDim, "%s", line.c_str());
                    ImGui::PopTextWrapPos();
                    if (ImGui::IsItemHovered()) {
                        std::string all;
                        for (const st::RecordStep& step : steps) {
                            all += (all.empty() ? "" : "\n") + date_short(step.date) + (step.date.size() >= 16 ? " " + step.date.substr(11, 5) : std::string()) + "  " +
                                   st::counter_text(key, step.value, units);
                        }
                        ImGui::SetTooltip("%s", all.c_str());
                    }
                }
            });
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    // When you play: a calendar of the last 26 weeks, the hours and the days, the streaks, the bail trend and every session
    void stats_history() {
        namespace st = opentony::stats;
        namespace sc = opentony::scores;
        const std::vector<st::Visit>& visits = stat_file.visits;
        const std::int64_t today = today_number();
        const st::WhenTitle when = st::when_title(visits);
        if (when.known) {
            ImGui::PushFont(g_heading_font, ImGui::GetStyle().FontSizeBase * 1.5f);
            ImGui::TextColored(kAccent, "%s", when.title.c_str());
            ImGui::PopFont();
            ImGui::SameLine(0.0f, px(12.0f));
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kDim, "%s", when.why.c_str());
        } else {
            stats_heading("When you play");
            ImGui::TextColored(kDim, "A title once you have %s.", when.need.c_str());
        }
        const st::Streaks streak = st::streaks(visits, today);
        ImGui::Text("Streak: %lld %s in a row now, longest %lld (to %s)", static_cast<long long>(streak.current), streak.current == 1 ? "day" : "days",
                    static_cast<long long>(streak.longest), streak.longest > 0 ? st::day_text(streak.longest_end).c_str() : "-");
        ImGui::Spacing();
        // the calendar: 26 columns of weeks (Monday at the top), today's week at the right
        const std::map<std::int64_t, std::int64_t> days = st::millis_per_day(visits);
        std::int64_t most = 1;
        for (const auto& [day, ms] : days) {
            most = std::max(most, ms);
        }
        const float box = px(13.0f), gap = px(3.0f), label_w = px(34.0f);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const std::int64_t last_monday = today - st::weekday(today), first_monday = last_monday - 25 * 7;
        for (int d = 0; d < 7; d += 2) {
            draw->AddText(ImVec2(at.x, at.y + static_cast<float>(d) * (box + gap) - px(1.0f)), ImGui::GetColorU32(kDim), st::kWeekdayNames[d]);
        }
        std::int64_t hovered = -1;
        const ImVec2 mouse = ImGui::GetMousePos();
        for (int w = 0; w < 26; ++w) {
            for (int d = 0; d < 7; ++d) {
                const std::int64_t day = first_monday + w * 7 + d;
                if (day > today) {
                    continue;
                }
                const ImVec2 a(at.x + label_w + static_cast<float>(w) * (box + gap), at.y + static_cast<float>(d) * (box + gap));
                const ImVec2 b(a.x + box, a.y + box);
                const auto found = days.find(day);
                ImU32 colour = ImGui::GetColorU32(ImGuiCol_FrameBg);
                if (found != days.end()) {
                    const float shade = 0.25f + 0.75f * std::sqrt(static_cast<float>(found->second) / static_cast<float>(most));
                    colour = ImGui::GetColorU32(ImVec4(kAccent.x, kAccent.y, kAccent.z, shade));
                }
                draw->AddRectFilled(a, b, colour, px(2.0f));
                if (day == today) {
                    draw->AddRect(a, b, ImGui::GetColorU32(kNote), px(2.0f));
                }
                if (mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y) {
                    hovered = day;
                }
                if (st::civil_from_days(day).day == 1) {   // the month's name under the week that holds its first day
                    draw->AddText(ImVec2(at.x + label_w + static_cast<float>(w) * (box + gap), at.y + 7.0f * (box + gap)), ImGui::GetColorU32(kDim),
                                  st::kMonthNames[st::civil_from_days(day).month - 1]);
                }
            }
        }
        ImGui::Dummy(ImVec2(label_w + 26.0f * (box + gap), 7.0f * (box + gap) + ImGui::GetTextLineHeight()));
        if (hovered >= 0 && ImGui::IsItemHovered()) {
            const auto found = days.find(hovered);
            ImGui::SetTooltip("%s: %s", st::day_text(hovered).c_str(), found == days.end() ? "no skating" : st::duration_text(found->second).c_str());
        }
        ImGui::Spacing();
        // the hours and the days of the week, as bars
        const st::WhenProfile profile = st::when_profile(visits);
        if (ImGui::BeginTable("##whencols", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX)) {
            ImGui::TableSetupColumn("##hours", ImGuiTableColumnFlags_WidthStretch, 2.0f);
            ImGui::TableSetupColumn("##days", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            const auto bars = [&](const std::int64_t* values, int n, const char* const* labels, int label_every, const char* tip_unit) {
                std::int64_t top = 1;
                for (int k = 0; k < n; ++k) {
                    top = std::max(top, values[k]);
                }
                const ImVec2 base = ImGui::GetCursorScreenPos();
                const float width = ImGui::GetContentRegionAvail().x - px(8.0f), height = px(70.0f);
                const float bw = width / static_cast<float>(n);
                ImDrawList* dl = ImGui::GetWindowDrawList();
                int hover = -1;
                for (int k = 0; k < n; ++k) {
                    const float h = height * static_cast<float>(values[k]) / static_cast<float>(top);
                    const ImVec2 a(base.x + static_cast<float>(k) * bw + px(1.0f), base.y + height - h), b(base.x + static_cast<float>(k + 1) * bw - px(1.0f), base.y + height);
                    dl->AddRectFilled(ImVec2(a.x, base.y), ImVec2(b.x, b.y), ImGui::GetColorU32(ImGuiCol_FrameBg), px(2.0f));
                    if (values[k] > 0) {
                        dl->AddRectFilled(a, b, ImGui::GetColorU32(ImVec4(0.30f, 0.62f, 0.95f, 0.9f)), px(2.0f));
                    }
                    if (k % label_every == 0) {
                        dl->AddText(ImVec2(a.x, base.y + height + px(2.0f)), ImGui::GetColorU32(kDim), labels[k]);
                    }
                    if (mouse.x >= a.x && mouse.x < b.x && mouse.y >= base.y && mouse.y < base.y + height) {
                        hover = k;
                    }
                }
                ImGui::Dummy(ImVec2(width, height + ImGui::GetTextLineHeight() + px(2.0f)));
                if (hover >= 0 && ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s %s: %s", tip_unit, labels[hover], st::duration_text(values[hover]).c_str());
                }
            };
            static const char* const kHours[24] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23"};
            ImGui::TableNextColumn();
            ImGui::TextColored(kDim, "%s", "By the hour you start");
            bars(profile.by_hour, 24, kHours, 3, "From");
            ImGui::TableNextColumn();
            ImGui::TextColored(kDim, "%s", "By the day");
            bars(profile.by_weekday, 7, st::kWeekdayNames, 1, "On a");
            ImGui::EndTable();
        }
        ImGui::Spacing();
        // bails a minute by week, as a line, and the trend
        const std::vector<st::WeekRate> weeks = st::weekly_bails(visits);
        const st::Trend trend = st::bail_trend(weeks);
        stats_heading("Bails a minute, by week");
        if (trend.known) {
            ImGui::TextColored(trend.title == "Getting better" ? kGood : trend.title == "Steady" ? kDim : kBad, "%s", trend.title.c_str());
            ImGui::SameLine();
            ImGui::TextColored(kDim, "%s", trend.why.c_str());
        } else {
            ImGui::TextColored(kDim, "A trend once there are %s.", trend.need.c_str());
        }
        if (weeks.size() >= 2) {
            std::vector<float> rates;
            for (const st::WeekRate& w : weeks) {
                rates.push_back(w.millis > 0 ? static_cast<float>(w.bails) * 60000.0f / static_cast<float>(w.millis) : 0.0f);
            }
            ImGui::PushStyleColor(ImGuiCol_PlotLines, kAccent);
            ImGui::PlotLines("##bailweeks", rates.data(), static_cast<int>(rates.size()), 0, nullptr, 0.0f, FLT_MAX, ImVec2(ImGui::GetContentRegionAvail().x, px(60.0f)));
            ImGui::PopStyleColor();
        }
        ImGui::Spacing();
        // every session, newest first; one opens to its visits
        const std::vector<st::SessionRow> rows = st::session_rows(visits);
        stats_heading(("Sessions: " + sc::thousands(static_cast<std::int64_t>(rows.size()))).c_str());
        const std::size_t limit = std::min<std::size_t>(rows.size(), 60);
        for (std::size_t r = 0; r < limit; ++r) {
            const st::SessionRow& s = rows[r];
            ImGui::PushID((std::to_string(s.key) + ":" + std::to_string(s.visits.front())).c_str());   // stable as new sessions come in on top
            std::vector<std::string> names;   // the levels, in the order first skated: three named, the rest counted (a row does not wrap)
            for (const std::size_t i : s.visits) {
                if (std::find(names.begin(), names.end(), visits[i].level_name) == names.end()) {
                    names.push_back(visits[i].level_name);
                }
            }
            std::string levels;
            for (std::size_t k = 0; k < names.size() && k < 3; ++k) {
                levels += (k == 0 ? "" : ", ") + names[k];
            }
            if (names.size() > 3) {
                levels += " and " + std::to_string(names.size() - 3) + " more";
            }
            const std::string head = date_short(s.date) + " " + (s.date.size() >= 16 ? s.date.substr(11, 5) : std::string()) + "   " + st::duration_text(s.millis) + ", " +
                                     count_text(s.tricks, "trick", "tricks") + ", " + count_text(s.bails, "bail", "bails") + "   " + levels + "###session";
            if (ImGui::TreeNodeEx(head.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) {
                for (const std::size_t i : s.visits) {
                    const st::Visit& v = visits[i];
                    ImGui::BulletText("%s, %s, %s: %s, %s, %s%s", v.date.size() >= 16 ? v.date.substr(11, 5).c_str() : v.date.c_str(), v.level_name.c_str(),
                                      v.skater_name.c_str(), st::duration_text(v.millis).c_str(), count_text(v.counter("tricks"), "trick", "tricks").c_str(),
                                      count_text(v.counter("bails"), "bail", "bails").c_str(), v.cheat ? " (cheat on)" : "");
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (rows.size() > limit) {
            ImGui::TextColored(kDim, "and %s older sessions", sc::thousands(static_cast<std::int64_t>(rows.size() - limit)).c_str());
        }
    }

    // The Quick Start page on one of its tabs
    // The High Scores page (the header's button; docs/LAUNCHER.md, "Scores"): the top runs of every level or of one, on the board last
    // shown (scores, speed runs, competitions). It always opens on All.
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
        dim_wrapped(what);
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
                if (button("Back to All", "Show the best run of every level again.")) {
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
            if (rows.size() > kBoardRows) {
                rows.resize(kBoardRows);
            }
        } else if (!none) {
            rows = sc::best(board.records, board_level, kind, kBoardRows);
        }
        const bool ranked = true;   // (every view is a ranking since Recent went)
        const bool level_column = all;
        const bool competition = kind == sc::Board::Competitions;
        const bool speed = kind == sc::Board::SpeedRuns || kind == sc::Board::SpeedRunsCash;
        const bool combos = kind == sc::Board::Combos;
        if (rows.empty()) {
            const char* empty = kind == sc::Board::Scores ? "No scores yet. Finish a single session or a career level to set one."
                                : speed                   ? "No speed runs yet. Start a Goals Speed Run from the Quick Start page."
                                : combos                  ? "No combos yet. Land one in any mode, free skate too: a visit's biggest is kept when you leave the level."
                                                          : "No competitions yet. Finish a career contest, or start a Competition from the Quick Start page.";
            ImGui::TextColored(kDim, "%s", none ? empty : "None on this level yet.");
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
                        tooltip("Show this level's top runs.");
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
                home_setup(ImGui::GetContentRegionAvail().x);
                ImGui::TableSetColumnIndex(1);
                home_modes();
                ImGui::EndTable();
            }
            ImGui::PopStyleVar();
        } else {
            home_setup(avail);
            ImGui::Spacing();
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
            shuffle_box("skater", settings.shuffle_skater, "A different skater and style at every Quick Start (not the custom skaters). Restart in the game keeps them.");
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
        shuffle_box("level", settings.shuffle_level, "A different level at every Quick Start (a Goals Speed Run picks one with goals). Restart in the game keeps it.");
        // Experimental (the weather plan): drawn by the game's own program over the level, only for the Quick Start buttons; Career and the rest never get it
        section("Time and weather (experimental)");
        static constexpr const char* kTimeTip = "The level lit for another time of day: its light, sky and haze. Default is the game as it is. Day to Night starts in the morning and ends at night: over a Single Session's two minutes, over a Competition's three heats, and over the Day length (Settings > Advanced) in Free Skate and a Goals Speed Run, where it then carries on through the night. Keys [ and ] move the hour while playing.";
        nav_row = 5;
        row("Time of day", kTimeTip);
        shuffle_combo("time", settings.time_of_day, kTimeOfDayNames.data(), kTimeOfDayNames.size(), settings.shuffle_time_of_day, kTimeTip);
        shuffle_box("time", settings.shuffle_time_of_day, "Any time of day, Default and Day to Night too, picked again at every Quick Start. Restart in the game keeps it.");
        static constexpr const char* kWeatherTip = "Default is the level as the game has it. Overcast greys and darkens the light and sky and brings the haze in; Rainy and Snowy do that too and fall in the level, stopping at roofs and bridges. Each works at any time of day. Indoor levels (Hangar, Skate Street, Bullring, Heaven, Skate Park, Warehouse) show none of it: you would hear it more than see it.";
        nav_row = 6;
        row("Weather", kWeatherTip);
        shuffle_combo("weather", settings.weather, kWeatherNames.data(), kWeatherNames.size(), settings.shuffle_weather, kWeatherTip);
        shuffle_box("weather", settings.shuffle_weather, "Any weather, Default too, picked again at every Quick Start. Restart in the game keeps it.");
        nav_row = -1;
        form_label = 0.0f;
        form_control = 0.0f;
    }

    // The Advanced tab (the settings' last): the weather's finer settings for a Quick Start with a weather or a time of day, every row shown so they can be set
    // before one is chosen (Quick Start's Time of day and Weather are on the home page)
    void advanced_tab() {
        section("Time of day");
        slider_row("Day length", "Day to Night in Free Skate and a Goals Speed Run: the minutes from morning to night, after which it carries on through the night to the morning. A Single Session and a Competition use their own clock.", settings.day_length, 2, 30, "%d min");
        section("Rain and snow");
        slider_row("Intensity", "How hard it rains or snows.", settings.weather_intensity, 0, 10);
        slider_row("Wind", "The slant of the rain and the drift of the snow, along the level's x axis. 0 falls straight down.", settings.weather_wind, -10, 10);
        section("Rain");
        slider_row("Wet ground", "How wet the open ground gets in the rain: darker paint, a shine of the sky at a low angle, puddles and rings where the drops land. Under a roof the ground stays dry. 0 is off.", settings.wet_ground, 0, 10);
        section("Snow");
        slider_row("Snow cover", "How much snow lies on the open ground: patches at first, more as the run goes on; never on steep faces, and the paint shows through a little. 0 is off.", settings.snow_cover, 0, 10);
        // W7: the weather's sound (rain, wind, crickets), made by the program
        section("Sound");
        slider_row("Weather sound", "Rain, rain on the roof when you are under one, and wind, under the game's own effects volume. 0 is off.", settings.weather_sound, 0, 10);
        check_row("Crickets at night", "A couple of crickets on a clear night in an outdoor level, with Default weather and a time of day.", settings.crickets);
        ImGui::Spacing();
        dim_wrapped("These apply only to a Quick Start with a weather or a time of day (the home page's Time and weather). Career never gets them.");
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

    // A way to start, as the home page draws it: a big button with its name, a line of what it is under it, and the level's best at the right
    bool mode_button(const char* id, const char* title, const char* what, const char* best_label, const std::string& best, const ImVec4& colour, const ImVec4& hover, const ImVec4& active,
                     ImVec2 size, float title_scale = 1.3f) {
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
        }
        ImGui::PopFont();
        return pressed;
    }

    // The home page's right column: the Last run card after a game, Career, then the four quick starts
    void home_modes() {
        namespace sc = opentony::scores;
        const float width = ImGui::GetContentRegionAvail().x;
        if (last_card) {
            last_run_card(width);
        }
        const bool blocked = tables && bindings_dirty() && !conflicts().empty();
        const bool running = task.kind == Task::Kind::Play && task.running;
        // a short window gets lower buttons, so Competition still shows
        const bool compact = ImGui::GetContentRegionAvail().y < px(520.0f);
        const float height = ImGui::GetFrameHeight() * (compact ? 1.95f : 2.3f);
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
        if (mode_button("##career", running ? "Running" : "Career", "The classic game with the original menus and saves", "", {}, kCareer, kCareerHover, kCareerActive,
                        ImVec2(width, height * 1.12f), 1.5f)) {
            start_play();
        }
        nav_spot(1, 0, true);
        tooltip("The game as it starts, at its title screen: your career and save, and every mode of its own menus.");
        section("Quick Start");
        tooltip("Straight into the level, with every level and skater open. Your save is not touched; Quit in the pause menu comes back here.");
        const ImVec2 size(width, height);
        focus_on(0);
        if (mode_button("##free", "Free Skate", "No timer and no goals", "Best Combo", best_on_level(sc::Board::Combos), kGo, kGoHover, kGoActive, size)) {
            start_play(0);
        }
        nav_spot(1, 1, true);
        tooltip("No timer and no goals: skate the level for as long as you like. Its best combo goes to High Scores (Combos).");
        focus_on(1);
        if (mode_button("##single", "Single Session", "Two minutes for a high score", "High Score", best_on_level(sc::Board::Scores), kGo, kGoHover, kGoActive, size)) {
            start_play(1);
        }
        nav_spot(1, 2, true);
        tooltip("A two-minute run for a high score.");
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
                        speed_run_open ? kGoActive : kGo, kGoHover, kGoActive, size)) {
            speed_run_open = !speed_run_open;
        }
        if (goals) {   // greyed, it cannot take the focus
            nav_spot(1, 3, true);
        }
        ImGui::EndDisabled();
        tooltip(goals ? "A career run with no goals done and no time limit: the clock counts up and stops when you have the goals. Click to choose which: every "
                        "goal, or every goal and the cash. The fastest times go to High Scores."
                      : "This level has no goals of its own to finish (the competitions and the bonus levels): choose Hangar, School II, New York City, "
                        "Venice Beach or Philadelphia.");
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
            tooltip("Every goal but the level's 100% goal. The 100% goal and the cash are not needed. Its own High Scores board (Speed Runs, All goals).");
            ImGui::SameLine();
            nav_target(1, 6);
            if (ImGui::Button("Goals and cash", half)) {
                settings.speed_run_cash = true;
                start_play(2);
            }
            nav_spot(1, 6, false);
            tooltip("100%: every goal and every cash icon. Its own High Scores board (Speed Runs, 100%).");
            ImGui::PopStyleColor(4);
        }
        focus_on(3);
        if (mode_button("##competition", "Competition", "Three judged one-minute heats", "Highest Rating", best_on_level(sc::Board::Competitions), kGo, kGoHover, kGoActive, size)) {
            start_play(3);
        }
        nav_spot(1, 4, true);
        tooltip("Three one-minute heats on this level, judged as hard as The Bullring, with the level's goals and cash hidden. The judges' total and "
                "your medal go to High Scores (Competitions).");
        // Together: the ways to play with someone else, set apart from the quick starts by a heading and a colour of their own; each opens a page
        ImGui::Spacing();
        section("Together");
        nav_target(1, 8);
        if (focus && last_mode == kLastModeSplit) {
            ImGui::SetKeyboardFocusHere();
        }
        if (mode_button("##split", "Split Screen", "Two players, one screen: the game's modes and new ones", "", {}, kSplit, kSplitHover, kSplitActive, size)) {
            view = View::Split;
        }
        chevron();
        nav_spot(1, 8, true);
        tooltip("Free Skate, Trick Attack, Graffiti, Tag or Horse for two, each player on a keyboard or a controller. Opens its page: the mode, its rules, the level and "
                "both skaters.");
        ImGui::EndDisabled();
        if (blocked) {
            ImGui::TextColored(kBad, "%s", "Fix the binding conflicts (Settings > Controls) to start.");
        }
        if (!shuffled_last.empty() && (settings.shuffle_level || settings.shuffle_skater || settings.shuffle_time_of_day || settings.shuffle_weather)) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
            ImGui::TextColored(kDim, "Last shuffle: %s", shuffled_last.c_str());
            ImGui::PopTextWrapPos();
        }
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

    // The Last run card: how long the game was played and the session's runs (the last four), the new bests marked. The whole card is one button (a click,
    // or A on it, opens High Scores on the last run's board); the x at its top right puts it away
    void last_run_card(float width) {
        namespace sc = opentony::scores;
        const ImGuiStyle& style = ImGui::GetStyle();
        const float pad = px(14.0f);
        const float title_h = ImGui::GetFrameHeight();
        const float line_h = ImGui::GetTextLineHeightWithSpacing();
        const std::size_t first = last_card_runs.size() > 4 ? last_card_runs.size() - 4 : 0;   // the last four
        // a Split Screen's card: its rounds (the last four) and, after more than one, the tally
        namespace sr = opentony::splitrounds;
        const std::size_t first_round = last_card_rounds.size() > 4 ? last_card_rounds.size() - 4 : 0;
        const std::string tally = sr::tally_text(last_card_rounds);
        const std::size_t lines = !last_card_rounds.empty() ? last_card_rounds.size() - first_round + (tally.empty() ? 0 : 1)
                                  : last_card_runs.empty()  ? 1
                                                            : last_card_runs.size() - first;
        const float height = pad * 2.0f + title_h + px(4.0f) + static_cast<float>(lines) * line_h - style.ItemSpacing.y;
        const ImVec2 min = ImGui::GetCursorScreenPos();
        nav_target(1, 7);
        ImGui::SetNextItemAllowOverlap();   // the x over it takes the pointer first
        const bool open = ImGui::InvisibleButton("##lastrun", ImVec2(width, height)) && !last_card_runs.empty();
        nav_spot(1, 7, true);
        const bool hot = !last_card_runs.empty() && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
        if (!last_card_runs.empty()) {
            tooltip("Opens High Scores on this run's board.");
        }
        const ImVec2 max = ImGui::GetItemRectMax();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float rounding = px(6.0f);
        draw->AddRectFilled(min, max, ImGui::GetColorU32(ImVec4(kGold.x, kGold.y, kGold.z, hot ? 0.17f : 0.10f)), rounding);
        draw->AddRect(min, max, ImGui::GetColorU32(ImVec4(kGold.x, kGold.y, kGold.z, hot ? 0.95f : 0.45f)), rounding, hot ? px(2.0f) : px(1.0f));
        // the title row: "Last run", how long it was played, and the x
        ImFont* heading = g_heading_font != nullptr ? g_heading_font : ImGui::GetFont();
        const float base = style.FontSizeBase;
        const float title_size = base * 1.1f;
        const float title_y = min.y + pad + (title_h - title_size) * 0.5f;
        draw->AddText(heading, title_size, ImVec2(min.x + pad, title_y), ImGui::GetColorU32(ImGuiCol_Text), "Last run");
        if (!last_card_played.empty()) {
            const float after = heading->CalcTextSizeA(title_size, FLT_MAX, 0.0f, "Last run").x + px(10.0f);
            draw->AddText(ImVec2(min.x + pad + after, min.y + pad + (title_h - ImGui::GetFontSize()) * 0.5f), ImGui::GetColorU32(kDim), last_card_played.c_str());
        }
        // the runs, under it
        float y = min.y + pad + title_h + px(4.0f);
        for (std::size_t k = first_round; k < last_card_rounds.size(); ++k, y += line_h) {
            const sr::Round& r = last_card_rounds[k];
            const std::string level = r.level >= 0 && r.level < static_cast<int>(kLevelNames.size()) ? kLevelNames[static_cast<std::size_t>(r.level)] : "?";
            const std::string what = sr::mode_name(r.mode) + ", " + level + ":";
            draw->AddText(ImVec2(min.x + pad, y), ImGui::GetColorU32(ImGuiCol_Text), what.c_str());
            const float x = min.x + pad + ImGui::CalcTextSize(what.c_str()).x + px(8.0f);
            draw->AddText(heading, base, ImVec2(x, y), ImGui::GetColorU32(ImGuiCol_Text), sr::round_text(r).c_str());
        }
        if (!tally.empty()) {
            draw->AddText(ImVec2(min.x + pad, y), ImGui::GetColorU32(kDim), tally.c_str());
            y += line_h;
        }
        if (last_card_runs.empty() && last_card_rounds.empty()) {
            draw->AddText(ImVec2(min.x + pad, y), ImGui::GetColorU32(kDim),
                          last_mode == kLastModeSplit ? "No round reached the game's results: a free skate, a game of Horse, or a round left early."
                                                      : "Nothing was recorded: a free skate with no combo, a cheat on, or two players.");
        }
        for (std::size_t k = first; k < last_card_runs.size(); ++k, y += line_h) {
            const sc::Record& r = last_card_runs[k];
            const bool fresh = std::any_of(last_card_bests.begin(), last_card_bests.end(), [&r](const sc::Record& b) { return b.order == r.order; });
            const std::string what = std::string(run_kind(r.mode)) + ", " + r.level_name + ":";
            float x = min.x + pad;
            draw->AddText(ImVec2(x, y), ImGui::GetColorU32(ImGuiCol_Text), what.c_str());
            x += ImGui::CalcTextSize(what.c_str()).x + px(8.0f);
            const std::string value = run_value(r);
            draw->AddText(heading, base, ImVec2(x, y), ImGui::GetColorU32(ImGuiCol_Text), value.c_str());
            x += heading->CalcTextSizeA(base, FLT_MAX, 0.0f, value.c_str()).x + px(10.0f);
            if (fresh) {
                draw->AddText(heading, base, ImVec2(x, y), ImGui::GetColorU32(kGold), "New best!");
            }
        }
        // the x: a round button at the top right, centred on the title row
        const float d = title_h * 0.95f;
        const ImVec2 after_card = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(max.x - pad * 0.6f - d, min.y + pad + (title_h - d) * 0.5f));
        const bool close = ImGui::InvisibleButton("##dismiss", ImVec2(d, d));
        const bool close_hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        tooltip("Put the card away.");
        const ImVec2 c((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f, (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
        if (close_hot) {
            draw->AddCircleFilled(c, d * 0.5f, ImGui::GetColorU32(ImGuiCol_FrameBgHovered), 24);
        }
        const float arm = d * 0.2f;
        const ImU32 ink = ImGui::GetColorU32(close_hot ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : kDim);
        draw->AddLine(ImVec2(c.x - arm, c.y - arm), ImVec2(c.x + arm, c.y + arm), ink, px(2.0f));
        draw->AddLine(ImVec2(c.x - arm, c.y + arm), ImVec2(c.x + arm, c.y - arm), ink, px(2.0f));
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
            "Both skate the level together, no clock and no score to beat.",
            "The most points in the time limit wins.",
            "Tag the level's objects with your colour by doing tricks on them; a bigger trick takes one back. The most objects at the end wins.",
            "One player is it, and stays it until they tag the other. The player who was it for less time wins.",
            "Take turns: one sets a score in 10 seconds, the other must beat it or earn a letter. Whoever spells the word first loses. One full screen, turn by turn.",
            "New: the biggest single combo in the time limit wins. Your score is your best combo so far; a bail loses only the combo you were in.",
            "New: the most different gaps landed in the time limit wins. Your score is the gaps you have found; the same gap twice counts once, a bailed one not at all."};
        const int mode = std::clamp(settings.split_mode, 0, static_cast<int>(kSplitModeCount) - 1);
        const bool horse = mode == kSplitHorse;
        section("Game");
        combo_row("Mode", "The game's own two-player modes, then new ones played by Trick Attack's rules with their own score.", settings.split_mode, kSplitModeNames.data(), kSplitModeNames.size());
        indent_to_control();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + control_width());
        ImGui::TextColored(kDim, "%s", kModeTips[mode]);
        ImGui::PopTextWrapPos();
        if (split_mode_timed(mode)) {
            combo_row("Time limit", "The game asks for it in the level; here it is chosen before. Over Two Minutes the end menu has no Watch replay (the game's own rule).",
                      settings.split_time, kSplitTimeNames.data(), kSplitTimeNames.size());
        }
        if (horse) {
            static constexpr const char* kWordTip = "The word the letters spell: 1 to 10 letters A to Z. The game asks for it in the level; here it is chosen before.";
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
        shuffle_box("splitlevel", settings.split_shuffle_level, "A different level at every Start. Retry in the game keeps it.");
        row("Layout", "Top / bottom: one view above the other, each the screen's full width. Side by side: each player has half the width, with their own HUD in it.");
        ImGui::BeginDisabled(horse);
        segmented("##layout", settings.split_layout, kSplitLayoutNames.data(), kSplitLayoutNames.size());
        ImGui::EndDisabled();
        note_if(horse, "Horse takes turns on one full screen");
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
            static constexpr const char* kTricksTip = "A trick set of Edit Tricks (the home page's Tricks row), or the skater's own tricks. A set belongs to a skater's "
                                                      "record, so with the same skater for both players, player one's set is the one both get.";
            row("Tricks", kTricksTip);
            split_trick_combo("##tricks", player.trick_set);
            tooltip(kTricksTip);
            static constexpr const char* kHandicapTip = "Added to every one of the skater's stats (the game's own handicap, -5 to 5). In a two-player game the stats are "
                                                        "each skater's own, not a Quick Start's all at 10.";
            slider_row("Handicap", kHandicapTip, player.handicap, -5, 5, "%+d");
            row("Plays with", "Set on Settings > Controls: player one's on the Controller page, player two's on the Player 2 page.");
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
            dim_wrapped("Both players on one keyboard: player two has the second key set (Settings > Controls > Player 2), player one every other key. Some keyboards "
                        "cannot report more than a few keys held at once.");
        }
        if (settings.split_players[0].skater == settings.split_players[1].skater && settings.split_players[0].trick_set != settings.split_players[1].trick_set) {
            dim_wrapped("The same skater for both: they share player one's tricks.");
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
        tooltip("Straight into the level. Your save is not touched. At the end of a round, Retry plays again with the same settings and Quit comes back here.");
        if (blocked) {
            ImGui::TextColored(kBad, "%s", "Fix the binding conflicts (Settings > Controls) to start.");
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
        section("Player 2 in Split Screen");
        dim_wrapped("What player two plays with in a Split Screen (the home page's Together section). Player one's device is on the Controller page.");
        ImGui::Spacing();
        combo_row("Device", "A controller is one player's only. With the keyboard, player two has the keys below and player one every other key.",
                  settings.player_two_device, kPlayerTwoDevices.data(), kPlayerTwoDevices.size());
        if (const std::string clash = split_device_clash(settings); !clash.empty()) {
            indent_to_control();
            ImGui::TextColored(kBad, "%s", "Player one has this controller too (Controller page)");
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
        dim_wrapped("Player two's keys when on the keyboard. Click a key to change it, right-click to clear it. A key here is player two's in a Split Screen even when "
                    "Controls > Keyboard gives it to player one too. Some keyboards cannot report more than a few keys held at once: if a move does not come, try keys "
                    "further apart.");
        ImGui::Spacing();
        const char* tip = "Click to change, right-click to clear. An action can have up to three keys.";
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
        if (button("Reset keys", "Player two's keys back to the arrows and the keypad. Player one's keys and the hotkeys are not changed.")) {
            settings.player_two_keys = default_player_two_keys();
        }
    }

    void trick_set_row() {
        static constexpr const char* kTip = "The tricks on every button combination and the specials, for whichever skater you choose. The game's own Edit Tricks "
                                            "is a career screen a quick start never reaches; Career keeps each skater's own tricks.";
        static constexpr const char* kOwn = "Each skater's own";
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
        const bool edit = button("Edit Tricks...", "Make and change trick sets: the trick on each combination, grouped as the game's Edit Tricks groups them, and five specials.",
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
            ImGui::TextColored(kDim, "%s", "Start the game once first: the trick list is read from its files, which the first start unpacks.");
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
        const std::string preview = value.empty() ? "None" : current >= 0 ? catalog.tricks()[static_cast<std::size_t>(current)].label : value + " (unknown)";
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
                std::sort(list.begin(), list.end(), [&](int a, int b) {
                    return catalog.tricks()[static_cast<std::size_t>(a)].label < catalog.tricks()[static_cast<std::size_t>(b)].label;
                });
                ImGui::PushStyleColor(ImGuiCol_Text, kDim);
                ImGui::SeparatorText(kTrickKindNames[static_cast<std::size_t>(kind)]);
                ImGui::PopStyleColor();
                for (int t : list) {
                    const TrickInfo& info = catalog.tricks()[static_cast<std::size_t>(t)];
                    const bool busy = taken && t != current && taken(t);
                    const std::string label = info.label + (busy ? "  (on another special)" : "") + "##" + std::to_string(t);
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
            dim_wrapped(("The trick list is read from the game's own files, which the first start unpacks: start the game once, then come back. (" + trick_catalog_error +
                         ")").c_str());
            return;
        }
        TrickSet* set = trick_set_named(settings.quick_trick_set);
        section("Trick set");
        row("Set", "The set the Quick Start uses. Every set is kept in Config\\TrickSets.ini.");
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
        if (button("New", "A new set with the \"Start from\" skater's own tricks.", small)) {
            new_trick_set(trick_start_skater, "My tricks");
            set = trick_set_named(settings.quick_trick_set);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(set == nullptr);
        if (button("Copy", "A new set with this one's tricks.", small)) {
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
            ImGui::TextColored(kDim, "No set: New makes one.");
            return;
        }
        row("Start from", "Put a skater's own tricks in this set, as a new career starts them: their combinations and their specials.");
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
        if (button("Use their tricks...", "Every combination and special of this set becomes the skater's own. You are asked first.", use_width)) {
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

    void combos_tab(const TrickCatalog& catalog, TrickSet& set, TrickPage page) {
        const char* note = page == TrickPage::Flip   ? "Direction and Flip. The double taps (\xE2\x86\x91, \xE2\x86\x91) are pressed quickly. Grab tricks fit here too."
                           : page == TrickPage::Grab ? "Direction and Grab. The double taps (\xE2\x86\x91, \xE2\x86\x91) are pressed quickly. Flip tricks fit here too."
                           : page == TrickPage::Lip  ? "On the lip of a ramp: direction and Grind."
                                                     : "Double taps and Grind on a rail or ledge. The game's own Edit Tricks has no page for these two.";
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
        ImGui::TextColored(kDim, "%d of %d specials. A special goes off with the special meter full; one ending in Grind takes the grind and lip specials, "
                                 "one ending in Flip or Grab the others.", used, static_cast<int>(kSpecialSlots));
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
                trick_name_error = "1 to 40 characters, no [ or ], not starting with ; or #.";
            } else if (same != nullptr && same != set) {
                trick_name_error = "Another set has that name.";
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
        fresh.crickets = settings.crickets;
        fresh.day_length = settings.day_length;
        fresh.quick_trick_set = settings.quick_trick_set;
        fresh.speed_run_cash = settings.speed_run_cash;
        // the Split Screen page's choices are kept like the Quick Start's; the devices and player two's keys are controls, and go back to their defaults
        fresh.split_mode = settings.split_mode;
        fresh.split_level = settings.split_level;
        fresh.split_shuffle_level = settings.split_shuffle_level;
        fresh.split_layout = settings.split_layout;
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
        ImGui::TextWrapped("Every option on the Display, Graphics, Audio, Controls, Gameplay and System pages goes back to its default, including the controller, keyboard "
                           "and hotkey bindings.");
        ImGui::Spacing();
        ImGui::TextColored(kDim, "Kept: the game's location, Quick Start choices and trick sets, the update check, saves and high scores.");
        ImGui::TextColored(kDim, "This is saved at once and cannot be undone.");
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
            if (button("Change...", "Choose another installed game, disc or disc image.")) {
                screen = Screen::Setup;
            }
            ImGui::SameLine();
            if (button("Open folder##game", "Opens the game's folder in Explorer.")) {
                open_in_explorer(game_dir);
            }
            ImGui::EndDisabled();
        }
        row("Status", nullptr);
        const std::string state = !check.usable() ? check.summary() : check.prepared ? std::string("Ready") : std::string("Found, unpacked on first play");
        ImGui::TextColored(check.usable() ? kGood : kBad, "%s", state.c_str());
        ImGui::SameLine();
        ImGui::TextColored(kDim, "%s", check.music ? (check.movies ? "  Music and movies found" : "  Music found, no movies") : check.movies ? "  Movies found, no music" : "  No music or movies");
        tooltip("The game plays without its music and movies, if they are missing.");

        section("Appearance");
        static const char* const kThemes[] = {"Dark", "Light", "Follow system"};
        int theme = static_cast<int>(settings.theme);
        if (combo_row("Theme", "The launcher's colours: dark, light, or the same as Windows' light or dark mode. It does not affect the game.", theme, kThemes, 3)) {
            settings.theme = static_cast<Theme>(theme);
        }
        check_row("Start in console mode", "The launcher always opens full screen, sized for a TV and led by a controller. Without it, it opens in the mode it was left in. "
                                           "F11, Alt+Enter or holding the controller's View button a second switches at any time.",
                  settings.start_in_console);

        section("Diagnostics");
        check_row("Debug logging", "Keeps the logs of every run, records the frame times, slow frames and where the time went in each level, and dumps the textures the game draws to Data\\TextureDump. "
                                   "Costs a little speed while on. Off keeps only the latest runs.",
                  settings.debug_mode);
        row("Logs", "Opens the folder with the logs of the latest runs (every run with Debug logging on).");
        if (button("Open logs")) {
            std::error_code ec;
            fs::create_directories(where.logs(), ec);
            open_in_explorer(where.logs());
        }
        row("Problems", "Opens the bug report form on GitHub in your browser. After a crash, the launcher has its own Report on GitHub button that zips the logs for you. "
                        "For anything else, turn on Debug logging, reproduce the problem, then zip the newest folder in Logs\\runs and attach it.");
        if (button("Report on GitHub", "Opens the bug report form in your browser.")) {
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
                      "Checks GitHub for the latest release when the launcher opens.",
                      settings.check_updates) &&
            settings.check_updates) {
            start_update_check();
        }
        row("Newest release", "Looks at GitHub now, whether or not the automatic check is on.");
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
                if (button("Update now##system", "Downloads this release and checks it. Nothing changes until you choose Restart and install.")) {
                    start_update_install();
                    settings.skipped_update.clear();   // the notice above shows the progress
                }
                ImGui::SameLine();
            }
            if (button("Release page##system", "Opens the release page on GitHub in your browser.")) {
                SDL_OpenURL(kLatestReleaseUrl);
            }
        }

        section("Reset");
        row("All settings", nullptr);
        const bool defaults = at_defaults();
        ImGui::BeginDisabled(defaults);
        if (button("Reset all to defaults...", "Puts every option and binding back to its default. You are asked first.") ||
            reset_dialog_request) {
            reset_dialog_request = false;
            ImGui::OpenPopup("Reset all settings?");
        }
        ImGui::EndDisabled();
        if (defaults) {
            tooltip("Everything is already at its default.");
        }
        reset_all_popup();

        section("About");
        ImGui::Text("THPSource2 %s", running_version.c_str());
        dim_wrapped("A way to play Tony Hawk's Pro Skater 2 on a modern PC: a decompilation, the game's code rebuilt from the original by reverse engineering, so it "
                    "can be fixed and improved while still playing like the real thing. You bring your own copy of the game; none of its files come with this. THPSource2 "
                    "is a fan project, not affiliated with or endorsed by Activision or Neversoft.");
        dim_wrapped("Based on OpenTony by Joao Matos (tritao). Thanks to PARTYMANX's PARTYMOD for the settings that inspired many of these, and to Dear ImGui and SDL3 "
                    "for the launcher itself. THPSource2 is MIT-licensed; the licences and the small print are in the Licenses folder.");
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
        tooltip("Opens the project's page on GitHub in your browser.");
    }

    // The footer's Presets: Enhanced, Original PC, Original PlayStation and the person's own, in one list. Picking one sets its options (core/settings.hpp, apply_preset:
    // the look and feel, not the window, sound, controls or unlocks), and like every change it is saved at once. The list shows the preset the options match, or
    // "Custom (not saved)". Save as... names the options as a preset of the person's own (or replaces one of that name); Delete removes the own preset shown.
    void presets_bar() {
        static constexpr const char* kTip = "A preset sets the look and feel at once: the picture, HUD and frame rate (Display), every Graphics option, and the camera "
                                            "stick, autokick, vibration, starting camera and intro movies. The window, V-Sync, sound, controls and unlocks are yours and stay.";
        static constexpr const char* kBuiltInTips[kPresetCount] = {
            "Everything turned up: the window's own shape with a wide view and the HUD at the edges, 60 fps, the song title, 2x supersampling, 4x anti-aliasing, 16x "
            "texture detail, no fog, the most object detail, high ambient occlusion, true-colour (and upscaled, once made) PC textures, the camera stick.",
            "The PC game as it ran: 640 x 480 at 4:3 and 30 fps, the original view and HUD, the PC's textures, colour and fog, no camera stick.",
            "The PlayStation on a TV: 512 x 240 at 4:3 and 30 fps, its own unfiltered textures, colour, fog and dither through the CRT with a curved screen, no camera stick."};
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
        if (button("Save as...", "Keeps the options a preset sets as a preset of your own, under a name you choose.")) {
            std::snprintf(preset_name_edit, sizeof preset_name_edit, "%s", own >= 0 ? presets[static_cast<std::size_t>(own)].name.c_str() : "");
            preset_name_error.clear();
            ImGui::OpenPopup("Save preset");
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(own < 0);
        if (button("Delete...", own >= 0 ? "Deletes this preset of your own. The options stay as they are." : "Only a preset of your own can be deleted: pick one first.")) {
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
        ImGui::TextWrapped("Keeps the Display, Graphics and Gameplay options a preset sets. The window, V-Sync, sound, controls and unlocks are not part of it.");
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
                preset_name_error = "1 to 32 characters, no [ or ], and not Enhanced, Original PC or Original PlayStation.";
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
        ImGui::TextColored(kDim, "The options stay as they are. This cannot be undone.");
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
            hints.push_back({north, nullptr, "High Scores"});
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
            ImGui::OpenPopup("Quit THPSource2?");
        }
        if (!ImGui::BeginPopupModal("Quit THPSource2?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            return;
        }
        ImGui::TextUnformatted("Close the launcher and go back to the desktop?");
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
        tooltip("Back to Quick Start. Esc also goes back.");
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
                ImGui::TextColored(kDim, "Any key can be bound, Esc too. Click Cancel to stop.");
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
    set_window_icon(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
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
    const char* windows = std::getenv("WINDIR");
    const fs::path font = fs::path(windows != nullptr ? windows : "C:\\Windows") / "Fonts" / "segoeui.ttf";
    std::error_code ec;
    float font_px = 18.0f;
    if (fs::is_regular_file(font, ec)) {
        io.Fonts->AddFontFromFileTTF(utf8_of(font).c_str(), 18.0f * scale);
        // the arrows of the trick lists (the diagonals are not in every Segoe UI): Segoe UI Symbol fills in what the first font lacks
        const fs::path symbols = fs::path(windows != nullptr ? windows : "C:\\Windows") / "Fonts" / "seguisym.ttf";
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
        const fs::path semibold = fs::path(windows != nullptr ? windows : "C:\\Windows") / "Fonts" / "seguisb.ttf";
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
