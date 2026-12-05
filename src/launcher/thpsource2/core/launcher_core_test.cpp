// The THPSource2 launcher's portable core (src/launcher/thpsource2/core): INI editing, PARTYMOD's settings schema, the game's binding rules, the disc-image
// reader and the import of a game folder. The retail tables are synthetic here (no game data); OPENTONY_THAWK2_EXE names a real THawk2.exe to check the table reader on it.
#include "launcher/layout.hpp"
#include "launcher/music_library.hpp"
#include "launcher/scores.hpp"
#include "launcher/stats.hpp"
#include "launcher/split_rounds.hpp"
#include "bindings.hpp"
#include "game_files.hpp"
#include "ini.hpp"
#include "iso9660.hpp"
#include "settings.hpp"
#include "trick_sets.hpp"
#include "update_check.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

using namespace thpsource2;
namespace fs = std::filesystem;

namespace {

int g_failures = 0;
#define CHECK(condition)                                                                 \
    do {                                                                                 \
        if (!(condition)) {                                                              \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition); \
            ++g_failures;                                                                \
        }                                                                                \
    } while (0)

void test_ini() {
    IniFile ini = IniFile::parse("; top comment\r\n[VIDEO]\r\nRESOLUTION=640x480\r\n\r\n[keyboard]\r\nJUMP = PAD2,SPACE \r\nDebug=0\t; a comment\r\n");
    CHECK(ini.get_string("Keyboard", "jump") == "PAD2,SPACE");
    CHECK(ini.get_int("KEYBOARD", "Debug", 7) == 0);
    CHECK(ini.get_int("KEYBOARD", "Missing", 7) == 7);
    ini.set("KEYBOARD", "JUMP", "PAD5");
    ini.set("VIDEO", "GAMMA", "0");
    ini.set("New", "Key", "1");
    const std::string text = ini.text();
    CHECK(text.find("; top comment\r\n") == 0);
    CHECK(text.find("JUMP=PAD5\r\n") != std::string::npos);
    CHECK(text.find("RESOLUTION=640x480\r\nGAMMA=0\r\n") != std::string::npos);   // a new key goes after the section's last entry
    CHECK(text.find("Debug=0\t; a comment") != std::string::npos);                 // other lines are kept as they were
    CHECK(text.find("[New]\r\nKey=1\r\n") != std::string::npos);
    CHECK(IniFile::parse(text).get_string("video", "gamma") == "0");
}

// PARTYMOD's shipped partymod.ini (Reference/PartyMod), the part the settings read: the settings layout stays compatible with it
const char* const kPartyModIni =
    "[Window]\nResolutionX=0\nResolutionY=0\nWindowed=0\nBorderless=0\n\n[Graphics]\nUsePSXTextures=1\nFogDistance=150\nTextureFilter=0\nInternalResolution=0\n\n"
    "[Miscellaneous]\nDebug=0\t; enables debug output\n\n[Keybinds]\nOllie=90\nGrab=94\nFlip=92\nGrind=96\n"
    "SpinLeft=89\nSpinRight=91\nNollie=95\nSwitch=97\nPause=19\nUp=26\nDown=22\nLeft=4\nRight=7\nCameraUp=12\nViewToggle=18\n\n[Gamepad]\nPause=6\nViewToggle=4\n"
    "Grind=3\nGrab=1\nOllie=0\nFlip=2\nSpinLeft=9\nSpinRight=10\nNollie=22\nSwitch=21\nUp=11\nDown=12\nRight=14\nLeft=13\nMovementStick=0\n";

void test_settings() {
    const Settings partymod = read_settings(IniFile::parse(kPartyModIni));
    CHECK(!partymod.windowed && !partymod.borderless && partymod.window_mode() == WindowMode::Fullscreen);
    CHECK(!partymod.use_psx_textures && partymod.fog_distance == 150 && partymod.texture_filter == 1 && partymod.internal_resolution == 2);   // no SettingsVersion: PARTYMOD's graphics values are not read as choices
    CHECK(partymod.movement_stick == MovementStick::Left);
    const Settings fresh = read_settings(IniFile{});
    CHECK(!fresh.windowed && fresh.window_mode() == WindowMode::Fullscreen && fresh.vsync == 0 && fresh.frame_rate == 60 && fresh.music_now_playing && fresh.pause_on_focus_loss && fresh.game_dir.empty());

    Settings s;
    s.set_window_mode(WindowMode::Borderless);
    s.resolution_x = 320;   // below 640 x 480: PARTYMOD's saveSettings raises it
    s.resolution_y = 1080;
    s.fog_distance = 275;
    s.internal_resolution = 2;
    s.movement_stick = MovementStick::Right;
    s.game_dir = "C:\\Games\\THPS2";
    s.vsync = 0;
    s.frame_rate = 60;
    IniFile ini;
    write_settings(ini, s);
    const Settings back = read_settings(ini);
    CHECK(back.window_mode() == WindowMode::Borderless && back.resolution_x == 640 && back.resolution_y == 1080);
    CHECK(back.fog_distance == 275 && back.internal_resolution == 2 && back.movement_stick == MovementStick::Right && back.vsync == 0);
    CHECK(back.game_dir == "C:\\Games\\THPS2");
    CHECK(fog_option_index(100) == 0 && fog_option_index(150) == 1 && fog_option_index(200) == 2 && fog_option_index(500) == 3 && fog_option_index(9999) == 4);

    const auto env = launch_environment(back, "");
    auto value = [&env](const char* name) {
        for (const auto& [key, text] : env) {
            if (key == name) {
                return text;
            }
        }
        return std::string("<absent>");
    };
    CHECK(value("OT_WINDOW_MODE") == "borderless");
    CHECK(value("OT_WINDOW_SIZE") == "640x1080");
    CHECK(value("OT_VSYNC") == "0");
    CHECK(back.frame_rate == 60 && value("OT_FRAME_RATE") == "60");
    {   // F2D: 120 round-trips, any other value is 30
        Settings s120 = s;
        s120.frame_rate = 120;
        IniFile ini120;
        write_settings(ini120, s120);
        CHECK(read_settings(ini120).frame_rate == 120);
        const auto env120 = launch_environment(s120, "");
        bool found = false;
        for (const auto& kv : env120) { found = found || (kv.first == "OT_FRAME_RATE" && kv.second == "120"); }
        CHECK(found);
        ini120.set_int("Window", "FrameRate", 144);
        CHECK(read_settings(ini120).frame_rate == 30);
    }
    // the judder warning: vertical sync on or the driver's default, a refresh that is not a whole multiple of the rate; 119.88 counts as 120; off or unknown never warns
    CHECK(frame_rate_judders(120, 1, 144.0f) && frame_rate_judders(120, -1, 144.0f) && frame_rate_judders(60, 1, 144.0f) && frame_rate_judders(120, 1, 60.0f));
    CHECK(!frame_rate_judders(120, 0, 144.0f) && !frame_rate_judders(120, 1, 120.0f) && !frame_rate_judders(120, 1, 119.88f) && !frame_rate_judders(120, 1, 240.0f));
    CHECK(!frame_rate_judders(60, 1, 120.0f) && frame_rate_judders(30, 1, 144.0f) && !frame_rate_judders(30, 1, 60.0f) && !frame_rate_judders(120, 1, 0.0f));
    CHECK(launch_environment(fresh, "").size() > 0);
    CHECK(value("OT_PAD_STICK") == "right");
    {   // the camera stick: on by default (also for a file without the key), the stick that does not move the skater, sensitivity and invert
        const Settings blank = read_settings(IniFile{});
        CHECK(blank.camera_stick && blank.camera_mode == 0 && blank.camera_sensitivity == 5 && !blank.camera_invert_x && !blank.camera_invert_y);
        const auto env_of = [](const Settings& s, const char* name) {
            for (const auto& [key, text] : launch_environment(s, "")) {
                if (key == name) {
                    return text;
                }
            }
            return std::string("<absent>");
        };
        Settings c = default_settings();
        CHECK(env_of(c, "OT_FREELOOK") == "spring" && env_of(c, "OT_FREELOOK_STICK") == "right" && env_of(c, "OT_FREELOOK_SENS") == "5" && env_of(c, "OT_FREELOOK_INVERT").empty());
        c.movement_stick = MovementStick::Right;
        c.camera_sensitivity = 9;
        c.camera_invert_y = true;
        CHECK(env_of(c, "OT_FREELOOK_STICK") == "left" && env_of(c, "OT_FREELOOK_SENS") == "9" && env_of(c, "OT_FREELOOK_INVERT") == "y");
        c.camera_invert_x = true;
        CHECK(env_of(c, "OT_FREELOOK_INVERT") == "xy");
        c.movement_stick = MovementStick::None;
        CHECK(env_of(c, "OT_FREELOOK_STICK") == "right");
        c.camera_mode = 1;
        CHECK(env_of(c, "OT_FREELOOK") == "stay");
        IniFile file;
        write_settings(file, c);
        const Settings back = read_settings(file);
        CHECK(back.camera_stick && back.camera_mode == 1 && back.camera_sensitivity == 9 && back.camera_invert_x && back.camera_invert_y);
        c.camera_stick = false;
        CHECK(env_of(c, "OT_FREELOOK").empty() && env_of(c, "OT_FREELOOK_SENS").empty() && env_of(c, "OT_FREELOOK_INVERT").empty());
    }
    CHECK(value("OT_INTERNAL_RESOLUTION") == "window");
    CHECK(value("OT_WINDOW_SIZE") != "<absent>");
    Settings automatic;
    CHECK(launch_environment(automatic, "")[1].second.empty());   // automatic size: OT_WINDOW_SIZE is unset (opentony.exe's OT_WINDOW_SCALE=auto applies)

    // the enhanced defaults of a new file, and what each reaches the game as
    const Settings enhanced = default_settings();
    CHECK(enhanced.aspect == 0 && enhanced.fov_adjust && !enhanced.use_psx_textures && enhanced.psx_colour && enhanced.fog_distance == kFogOffDistance && enhanced.texture_filter == 1 &&
          enhanced.internal_resolution == 2 && enhanced.msaa == 4 && enhanced.supersample == 200 && preset_of(enhanced) == 0 && enhanced.scaling == 0 && enhanced.autokick == 1 && enhanced.vibration == 1 && !enhanced.quick_start &&
          enhanced.music_now_playing && !enhanced.grind_meter && enhanced.frame_rate == 60 && enhanced.vsync == 0);
    Settings game = enhanced;
    game.aspect = 2;
    game.fog_distance = kFogOffDistance;
    game.internal_resolution = 1;   // PC: the output looks exist at the original sizes only
    game.msaa = 8;
    game.scaling = 1;
    game.autokick = 2;
    game.vibration = 0;
    game.unlock_cheats = game.unlock_movies = true;
    game.default_camera = 1;
    game.music_level = 3;
    game.quick_start = true;
    game.quick_level = 12;
    game.quick_skater = 19;
    game.quick_mode = 1;
    game.quick_look = 3;
    game.time_of_day = 3;
    game.weather = 2;
    game.weather_intensity = 8;
    game.weather_wind = -4;
    game.wet_ground = 7;
    game.snow_cover = 2;
    game.day_length = 17;
    game.show_fps = true;
    game.hide_hud = true;
    game.directinput_pads = true;
    game.grind_meter = true;
    game.game_dir = "C:\\Games\\THPS2";
    const auto genv = launch_environment(game, "C:\\Games\\THPS2\\Screenshots");
    auto gvalue = [&genv](const char* name) {
        for (const auto& [key, text] : genv) {
            if (key == name) {
                return text;
            }
        }
        return std::string("<absent>");
    };
    CHECK(gvalue("OT_ASPECT") == "16:9" && gvalue("OT_HUD") == "<absent>" && gvalue("OT_FOG_DISTANCE") == "off" && gvalue("OT_INTERNAL_RESOLUTION") == "pc");
    CHECK(gvalue("SDL_JOYSTICK_DIRECTINPUT").empty());   // on: unset, SDL's default
    CHECK(gvalue("OT_MSAA") == "8" && gvalue("OT_SCALING") == "sharp" && gvalue("OT_AUTOKICK").empty() && gvalue("OT_VIBRATION") == "0");
    CHECK(gvalue("OT_UNLOCK") == "cheats,movies" && gvalue("OT_QUICK_START") == "12,19" && gvalue("OT_FPS") == "1" && gvalue("OT_PSX_COLOR") == "1");
    CHECK(gvalue("OT_QUICK_MODE") == "single" && gvalue("OT_QUICK_LOOK") == "3" && gvalue("OT_HIDE_HUD") == "1" && gvalue("OT_GRIND_METER") == "1");
    CHECK(gvalue("OT_SCREENSHOTS") == "C:\\Games\\THPS2\\Screenshots");
    CHECK(gvalue("OT_VEHICLE_SOUND_FIX") == "1" && gvalue("OT_RETAIL_FIXES") == "1");
    CHECK(gvalue("OT_TRICK_TIPS") == "0");   // trick tips start off every launch; no setting
    CHECK(gvalue("OT_CAMERA") == "2" && gvalue("OT_MUSIC_LEVEL") == "3" && gvalue("OT_SFX_LEVEL") == "10" && default_settings().music_level == 5);
    CHECK(launch_environment(enhanced, "")[0].first == "OT_WINDOW_MODE" && launch_environment(enhanced, "")[1].first == "OT_WINDOW_SIZE");
    {
        // screenshots are always on: an old file's Screenshots=0 is not read, and the folder is always passed on
        const Settings old = read_settings(IniFile::parse("[Game]\nScreenshots=0\n"));
        int passed = 0;
        for (const auto& [key, text] : launch_environment(old, "C:\\Games\\THPS2\\Screenshots")) {
            if (key == "OT_SCREENSHOTS") {
                passed += text == "C:\\Games\\THPS2\\Screenshots" ? 1 : 100;
            }
        }
        CHECK(passed == 1);
        const auto plain = launch_environment(enhanced, "");
        for (const auto& [key, text] : plain) {
            if (key == "OT_QUICK_START" || key == "OT_QUICK_MODE" || key == "OT_QUICK_LOOK" || key == "OT_UNLOCK" || key == "OT_FPS" || key == "OT_CAMERA" || key == "OT_HIDE_HUD" || key == "OT_GRIND_METER" ||
                key == "OT_SPEED_RUN_CASH") {
                CHECK(text.empty());   // off: unset, so nothing of an earlier run leaks
            }
        }
    }
    // the quick start's four buttons: the mode word, and the speed run's 100% switch only with a speed run
    {
        const auto env_of = [](const Settings& s, const char* name) {
            for (const auto& [key, text] : launch_environment(s, "")) {
                if (key == name) {
                    return text;
                }
            }
            return std::string("<absent>");
        };
        Settings quick = enhanced;
        quick.quick_start = true;
        quick.quick_level = 0;
        quick.speed_run_cash = true;
        quick.quick_mode = 0;
        CHECK(env_of(quick, "OT_QUICK_MODE").empty() && env_of(quick, "OT_SPEED_RUN_CASH").empty());
        quick.quick_mode = 2;
        CHECK(env_of(quick, "OT_QUICK_MODE") == "speedrun" && env_of(quick, "OT_SPEED_RUN_CASH") == "1");
        quick.speed_run_cash = false;
        CHECK(env_of(quick, "OT_SPEED_RUN_CASH").empty());
        quick.quick_mode = 3;
        quick.speed_run_cash = true;
        CHECK(env_of(quick, "OT_QUICK_MODE") == "competition" && env_of(quick, "OT_SPEED_RUN_CASH").empty());
        // the Experimental dropdowns: nothing for the level's own time and a clear sky, and nothing at all outside a quick start
        CHECK(env_of(quick, "OT_ATMOSPHERE").empty());
        quick.time_of_day = 4;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=23.5,weather=clear");
        quick.time_of_day = 3;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=18.5,weather=clear");
        quick.time_of_day = 1;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=7.0,weather=clear");
        quick.time_of_day = 0;
        quick.weather = 2;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=own,weather=rain,intensity=0.5,wind=0.0,wet=1.0");
        quick.weather = 1;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=own,weather=overcast,intensity=0.5,wind=0.0");
        quick.weather = 4;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=own,weather=sunny,intensity=0.5,wind=0.0");
        quick.weather = 3;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=own,weather=snow,intensity=0.5,wind=0.0,cover=1.0");
        quick.snow_cover = 3;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=own,weather=snow,intensity=0.5,wind=0.0,cover=0.3");
        quick.snow_cover = 10;
        quick.weather = 2;
        quick.weather_intensity = 10;
        quick.weather_wind = -3;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=own,weather=rain,intensity=1.0,wind=-0.3,wet=1.0");
        quick.wet_ground = 0;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=own,weather=rain,intensity=1.0,wind=-0.3,wet=0.0");
        quick.wet_ground = 10;
        quick.weather_intensity = 5;
        quick.weather_wind = 0;
        // W7: the weather's sound only when it is not the default
        quick.weather_sound = 4;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=own,weather=rain,intensity=0.5,wind=0.0,wet=1.0,sound=0.4");
        quick.weather_sound = 10;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=own,weather=rain,intensity=0.5,wind=0.0,wet=1.0");
        {   // the lit textures' overrides file (W4): handed over with an atmosphere, never without one
            const std::string lit = "C:\\Games\\THPS2\\Config\\Atmosphere\\lit_textures.txt";
            const auto with_lit = [&](const Settings& value) {
                for (const auto& [key, text] : launch_environment(value, "", 0, "", "", "", "", lit)) {
                    if (key == "OT_LIT_TEXTURES") {
                        return text;
                    }
                }
                return std::string("(missing)");
            };
            CHECK(with_lit(quick) == lit);
            Settings plain = quick;
            plain.weather = 0;
            CHECK(with_lit(plain).empty());   // the level's own time and a clear sky: today's launch
        }
        quick.quick_start = false;
        CHECK(env_of(quick, "OT_ATMOSPHERE").empty());   // PLAY gets no atmosphere variable at all
        quick.quick_start = true;
        quick.time_of_day = 0;
        quick.weather = 0;
        CHECK(time_of_day_hour(0) < 0.0f && time_of_day_hour(2) == 12.5f && time_of_day_hour(99) < 0.0f);
        // Day to Night: Morning's hour, the passing and the day length in seconds (a countdown's own length wins in the game)
        CHECK(time_of_day_hour(kDayToNight) == 7.0f && std::string(kTimeOfDayNames[kDayToNight]) == "Day to Night Transition");
        quick.time_of_day = kDayToNight;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=7.0,weather=clear,pass=day,day=600");
        quick.day_length = 25;
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=7.0,weather=clear,pass=day,day=1500");
        const int mode_was = quick.quick_mode;
        quick.quick_mode = 2;   // a Goals Speed Run's day is two minutes whatever the day length
        CHECK(env_of(quick, "OT_ATMOSPHERE") == "hour=7.0,weather=clear,pass=day,day=120");
        quick.quick_mode = mode_was;
        quick.time_of_day = 0;
        quick.day_length = 10;
        // the speed run's levels: the five with goals of their own
        int levels = 0;
        for (int level = 0; level < 13; ++level) {
            levels += speed_run_level(level) ? 1 : 0;
        }
        CHECK(levels == 5 && speed_run_level(0) && speed_run_level(1) && speed_run_level(3) && speed_run_level(4) && speed_run_level(6));
        CHECK(!speed_run_level(2) && !speed_run_level(5) && !speed_run_level(7) && !speed_run_level(12) && !speed_run_level(13));
    }
    // the in-level HUD's layout: anchored and sized Auto by default (the game's size up to 1080 lines, smaller beyond), a size or a margin of the player's
    CHECK(enhanced.hud_anchor && enhanced.hud_size == 0 && enhanced.hud_margin == 0);
    CHECK(auto_hud_size(0) == 100 && auto_hud_size(720) == 100 && auto_hud_size(1080) == 100 && auto_hud_size(1440) == 85 && auto_hud_size(2160) == 70 && auto_hud_size(4320) == 70);
    {
        const auto hud_value = [](const Settings& s, const char* name, int display_height) {
            for (const auto& [key, text] : launch_environment(s, "", display_height)) {
                if (key == name) {
                    return text;
                }
            }
            return std::string("<absent>");
        };
        CHECK(hud_value(enhanced, "OT_HUD_ANCHOR", 0) == "1" && hud_value(enhanced, "OT_HUD_SCALE", 0) == "100" && hud_value(enhanced, "OT_HUD_MARGIN", 0) == "0");
        CHECK(hud_value(enhanced, "OT_HUD_SCALE", 2160) == "70");   // Auto: the display's height when the window's size is not set
        Settings sized = enhanced;
        sized.resolution_x = 1920;
        sized.resolution_y = 1080;
        CHECK(hud_value(sized, "OT_HUD_SCALE", 2160) == "100");     // ... the set window's when it is
        sized.hud_anchor = false;
        sized.hud_size = 80;
        sized.hud_margin = 5;
        CHECK(hud_value(sized, "OT_HUD_ANCHOR", 0) == "0" && hud_value(sized, "OT_HUD_SCALE", 2160) == "80" && hud_value(sized, "OT_HUD_MARGIN", 0) == "5");
        sized.hud_size = 500;
        sized.hud_margin = 90;
        CHECK(hud_value(sized, "OT_HUD_SCALE", 0) == std::to_string(kHudSizeMax) && hud_value(sized, "OT_HUD_MARGIN", 0) == std::to_string(kHudMarginMax));
        IniFile hud_file;
        write_settings(hud_file, sized);
        const Settings hud_back = read_settings(hud_file);
        CHECK(!hud_back.hud_anchor && hud_back.hud_size == kHudSizeMax && hud_back.hud_margin == kHudMarginMax);
        CHECK(read_settings(IniFile::parse("[Window]\nHudSize=10\n")).hud_size == kHudSizeMin && read_settings(IniFile::parse("[Window]\n")).hud_anchor);   // an old file: the defaults
    }
    // the options survive a save and a load; a file from before they did anything gets the new defaults for the three that changed meaning
    IniFile saved;
    write_settings(saved, game);
    const Settings reloaded = read_settings(saved);
    CHECK(reloaded.aspect == 2 && reloaded.msaa == 8 && reloaded.scaling == 1 && reloaded.autokick == 2 && reloaded.vibration == 0);
    // the stretched 4:3 (Aspect=5) is no longer offered: an older file's is Auto, and the game is told the window's shape
    const Settings old_stretch = read_settings(IniFile::parse("[Window]\nAspect=5\n"));
    const auto old_env = launch_environment(old_stretch, "");
    CHECK(old_stretch.aspect == 0 &&
          std::any_of(old_env.begin(), old_env.end(), [](const auto& entry) { return entry.first == "OT_ASPECT" && entry.second == "window"; }));
    CHECK(reloaded.unlock_cheats && reloaded.unlock_movies && !reloaded.quick_start && reloaded.quick_level == 12 && reloaded.quick_skater == 19 &&
          reloaded.quick_mode == 1 && reloaded.quick_look == 3);
    CHECK(reloaded.time_of_day == 3 && reloaded.weather == 2 && reloaded.weather_intensity == 8 && reloaded.weather_wind == -4 && reloaded.wet_ground == 7 && reloaded.snow_cover == 2 && reloaded.day_length == 17 && default_settings().day_length == 10 && default_settings().time_of_day == 0 && default_settings().weather == 0);
    CHECK(read_settings(IniFile::parse("[Atmosphere]\nTimeOfDay=99\nWeather=-4\n")).time_of_day == 5 && read_settings(IniFile::parse("[Atmosphere]\nWeather=-4\n")).weather == 0);
    // the Shuffle boxes: stored, off by default; each pick is in range, never a custom skater or Default, and every choice turns up; the boxes that are off keep the choice
    {
        Settings boxes = default_settings();
        CHECK(!boxes.shuffle_level && !boxes.shuffle_skater && !boxes.shuffle_time_of_day && !boxes.shuffle_weather && !boxes.weather_advanced);
        boxes.shuffle_level = boxes.shuffle_skater = boxes.shuffle_time_of_day = boxes.shuffle_weather = boxes.weather_advanced = true;
        IniFile box_file;
        write_settings(box_file, boxes);
        const Settings box_back = read_settings(box_file);
        CHECK(box_back.shuffle_level && box_back.shuffle_skater && box_back.shuffle_time_of_day && box_back.shuffle_weather && box_back.weather_advanced);
        bool seen_skater[kSkaterNames.size()] = {};
        bool seen_level[kLevelNames.size()] = {};
        bool seen_hour[kTimeOfDayNames.size()] = {};
        bool seen_weather[kWeatherNames.size()] = {};
        bool picks_ok = true;
        for (std::uint32_t k = 0; k < 2000; ++k) {
            Settings pick = boxes;
            shuffle_quick_start(pick, k * 2654435761u);
            picks_ok = picks_ok && !skater_is_custom(pick.quick_skater) && pick.quick_look >= 0 && pick.quick_look < skater_style_count(pick.quick_skater) &&
                       pick.time_of_day >= 0 && pick.time_of_day <= kDayToNight && pick.weather >= 1 && pick.weather < static_cast<int>(kWeatherNames.size()) && pick.quick_level >= 0 && pick.quick_level <= 12;
            seen_skater[pick.quick_skater] = seen_hour[pick.time_of_day] = seen_weather[pick.weather] = seen_level[pick.quick_level] = true;
        }
        CHECK(picks_ok);
        for (bool seen : seen_hour) {
            CHECK(seen);   // Default and Day to Night too
        }
        CHECK(!seen_weather[0]);   // never Default (off)
        for (std::size_t w = 1; w < kWeatherNames.size(); ++w) {
            CHECK(seen_weather[w]);
        }
        for (bool seen : seen_level) {
            CHECK(seen);
        }
        // a Goals Speed Run picks only a level with goals of its own
        bool speed_ok = true;
        for (std::uint32_t k = 0; k < 500; ++k) {
            Settings pick = boxes;
            pick.quick_mode = 2;
            shuffle_quick_start(pick, k * 40503u + 7u);
            speed_ok = speed_ok && speed_run_level(pick.quick_level);
        }
        CHECK(speed_ok);
        for (int k = 0; k < static_cast<int>(kSkaterNames.size()); ++k) {
            CHECK(seen_skater[k] != skater_is_custom(k));
        }
        Settings kept = default_settings();
        kept.quick_level = 4;
        kept.quick_skater = 5;
        kept.time_of_day = 2;
        shuffle_quick_start(kept, 12345u);
        CHECK(kept.quick_level == 4 && kept.quick_skater == 5 && kept.time_of_day == 2 && kept.weather == 0);
    }
    CHECK(reloaded.hide_hud && !default_settings().hide_hud);
    CHECK(reloaded.directinput_pads && !default_settings().directinput_pads);
    {
        bool off = false;   // off by default: its device scan can hold the start for 20 s
        for (const auto& [key, text] : launch_environment(default_settings(), "")) {
            off = off || (key == "SDL_JOYSTICK_DIRECTINPUT" && text == "0");
        }
        CHECK(off);
    }
    CHECK(reloaded.grind_meter && !default_settings().grind_meter);
    // debug mode: off by default, stored in [Launcher], and the only thing that sets OPENTONY_DEBUG (opentony.exe keeps every run and dumps textures only then)
    {
        const auto debug_value = [](const Settings& s) {
            for (const auto& [key, value] : launch_environment(s, "", 1080, "")) {
                if (key == "OPENTONY_DEBUG") {
                    return value;
                }
            }
            return std::string("(unset)");
        };
        Settings on = default_settings();
        on.debug_mode = true;
        IniFile file;
        write_settings(file, on);
        CHECK(!default_settings().debug_mode && debug_value(default_settings()).empty() && debug_value(on) == "1");
        CHECK(read_settings(file).debug_mode && !read_settings(IniFile::parse("[Launcher]\n")).debug_mode);
    }
    // the update notice: the check is on for a new file or an old one without the key, and the player's choice and the version they dismissed survive a save
    {
        CHECK(default_settings().check_updates && default_settings().skipped_update.empty());
        CHECK(read_settings(IniFile::parse("[Launcher]\n")).check_updates && read_settings(IniFile{}).check_updates);
        Settings chosen = default_settings();
        chosen.check_updates = false;
        chosen.skipped_update = "v0.8";
        IniFile file;
        write_settings(file, chosen);
        const Settings back = read_settings(IniFile::parse(file.text()));
        CHECK(!back.check_updates && back.skipped_update == "v0.8");
        CHECK(read_settings(IniFile::parse("[Launcher]\nCheckForUpdates=1\n")).check_updates && !read_settings(IniFile::parse("[Launcher]\nCheckForUpdates=0\n")).check_updates);
    }
    // the Stats page's units: metric for a new file or one without the key, imperial remembered
    {
        CHECK(!default_settings().stats_imperial && !read_settings(IniFile::parse("[Launcher]\n")).stats_imperial);
        Settings chosen = default_settings();
        chosen.stats_imperial = true;
        IniFile file;
        write_settings(file, chosen);
        CHECK(file.get_string("Launcher", "StatsUnits", "") == "imperial" && read_settings(IniFile::parse(file.text())).stats_imperial);
        CHECK(!read_settings(IniFile::parse("[Launcher]\nStatsUnits=metric\n")).stats_imperial && !read_settings(IniFile::parse("[Launcher]\nStatsUnits=junk\n")).stats_imperial);
    }
    // Console mode: off for a new file; the last mode and the System tab's "Start in console mode" both remembered
    {
        CHECK(!default_settings().console_mode && !default_settings().start_in_console);
        CHECK(!read_settings(IniFile::parse("[Launcher]\n")).console_mode && !read_settings(IniFile::parse("[Launcher]\n")).start_in_console);
        Settings chosen = default_settings();
        chosen.console_mode = true;
        chosen.start_in_console = true;
        IniFile file;
        write_settings(file, chosen);
        const Settings back = read_settings(IniFile::parse(file.text()));
        CHECK(back.console_mode && back.start_in_console);
        CHECK(file.get_bool("Launcher", "ConsoleMode", false) && file.get_bool("Launcher", "StartInConsole", false));
        CHECK(!read_settings(IniFile::parse("[Launcher]\nConsoleMode=0\nStartInConsole=0\n")).console_mode);
    }
    // score initials: three of A to Z or a space, upper-cased; anything else is empty and the variable stays set-but-empty so nothing leaks between runs
    {
        CHECK(normalize_initials("afc") == "AFC" && normalize_initials("A C") == "A C" && normalize_initials("AB ") == "AB " && normalize_initials("\"AB \"") == "AB ");
        CHECK(normalize_initials("").empty() && normalize_initials("AB").empty() && normalize_initials("ABCD").empty() && normalize_initials("A1C").empty() &&
              normalize_initials("A\tC").empty() && normalize_initials("\xc3\x84""BC").empty());
        const auto initials_env = [](const Settings& s) {
            for (const auto& [key, text] : launch_environment(s, "")) {
                if (key == "OT_INITIALS") {
                    return text;
                }
            }
            return std::string("<absent>");
        };
        CHECK(default_settings().initials.empty() && initials_env(default_settings()).empty());
        Settings named = default_settings();
        named.initials = "afc";
        CHECK(initials_env(named) == "AFC");
        named.initials = "AB ";   // a trailing space survives the file
        IniFile initials_file;
        write_settings(initials_file, named);
        CHECK(read_settings(initials_file).initials == "AB " && initials_env(read_settings(initials_file)) == "AB ");
        named.initials = "A1C";
        CHECK(initials_env(named).empty());
        write_settings(initials_file, named);
        CHECK(read_settings(initials_file).initials.empty());
        CHECK(read_settings(IniFile::parse("[Game]\nInitials=AFC\n")).initials == "AFC" && read_settings(IniFile::parse("[Game]\nInitials=XXXXX\n")).initials.empty() &&
              read_settings(IniFile::parse("[Game]\n")).initials.empty());
    }
    CHECK(reloaded.unlock_movies && reloaded.default_camera == 1 && reloaded.music_level == 3 && reloaded.sfx_level == 10);
    CHECK(reloaded.internal_resolution == 1 && reloaded.fog_distance == kFogOffDistance);
    const Settings placeholder = read_settings(IniFile::parse("[Graphics]\nUsePSXTextures=1\nFogDistance=150\nTextureFilter=0\nInternalResolution=0\n"));
    CHECK(!placeholder.use_psx_textures && placeholder.texture_filter == 1 && placeholder.internal_resolution == 2);   // the old placeholders' values were not choices
    const Settings partymod_choice = read_settings(IniFile::parse("[Launcher]\nSettingsVersion=2\n[Graphics]\nUsePSXTextures=1\nInternalResolution=0\n"));
    CHECK(partymod_choice.use_psx_textures && partymod_choice.internal_resolution == 0);

    // hotkeys: F8 screenshot, F5 retry, L3 + R3 held a second quits, Alt+Enter fullscreen; they round-trip, an unbound one is "0,0,0,0" (never empty: the game would keep
    // its own default), a file without the section gets the defaults, and out-of-range numbers are held to what the game reads
    {
        const auto hotkey_env = [](const Settings& s, const char* name) {
            for (const auto& [key, text] : launch_environment(s, "")) {
                if (key == name) {
                    return text;
                }
            }
            return std::string("<absent>");
        };
        CHECK(hotkey_env(enhanced, "OT_HOTKEY_SCREENSHOT") == "66,0,0,0" && hotkey_env(enhanced, "OT_HOTKEY_RETRY") == "63,0,0,0");
        CHECK(hotkey_env(enhanced, "OT_HOTKEY_QUIT") == "0,0,384,1000" && hotkey_env(enhanced, "OT_HOTKEY_FULLSCREEN") == "28,2,0,0");
        CHECK(hotkey_env(enhanced, "OT_HOTKEY_HOUR_BACK") == "26,0,0,0" && hotkey_env(enhanced, "OT_HOTKEY_HOUR_FORWARD") == "27,0,0,0");   // [ and ]
        CHECK(hotkey_env(enhanced, "OT_HOTKEY_WEATHER") == "53,0,0,0");   // slash
        CHECK(hotkey_env(enhanced, "OT_PAUSE_ON_FOCUS_LOSS") == "1");   // on for a new file
        CHECK(hotkey_pad_name(384) == "L3 + R3" && hotkey_pad_name(80) == "Back + Start" && hotkey_pad_name(0) == "None" && hotkey_pad_name((1u << 15) | (1u << 16)) == "LT + RT");
        Settings keys = enhanced;
        keys.hotkeys[0] = HotkeyBinding{};
        keys.hotkeys[1] = HotkeyBinding{0x13, kHotkeyCtrl | kHotkeyShift, 1u << 3, 250};
        keys.pause_on_focus_loss = true;
        CHECK(hotkey_env(keys, "OT_HOTKEY_SCREENSHOT") == "0,0,0,0" && hotkey_env(keys, "OT_HOTKEY_RETRY") == "19,5,8,250" && hotkey_env(keys, "OT_PAUSE_ON_FOCUS_LOSS") == "1");
        IniFile file;
        write_settings(file, keys);
        const Settings again = read_settings(file);
        CHECK(again.hotkeys == keys.hotkeys && again.pause_on_focus_loss);
        keys.pause_on_focus_loss = false;
        IniFile off_file;
        write_settings(off_file, keys);
        CHECK(!read_settings(off_file).pause_on_focus_loss);   // a saved choice is kept
        const Settings none = read_settings(IniFile::parse("[Game]\nScreenshots=1\n"));
        CHECK(none.hotkeys == enhanced.hotkeys && none.pause_on_focus_loss);
        const Settings wild = read_settings(IniFile::parse("[Hotkeys]\nRetryKey=999\nRetryMods=99\nRetryPad=9999999\nRetryHold=-5\nQuitKey=0\nQuitMods=7\n"));
        CHECK(wild.hotkeys[1].key == 255 && wild.hotkeys[1].mods == 7 && wild.hotkeys[1].pad == (1u << kHotkeyPadBits) - 1 && wild.hotkeys[1].hold_ms == 0);
        CHECK(wild.hotkeys[2].mods == 0);   // modifiers with no key mean nothing
    }

    // texture detail: 16x by default; the env value per option; sharp textures pass 0 (nothing to filter); the key round-trips and a bad or missing one gets 16
    CHECK(enhanced.anisotropy == 16);
    {
        Settings detail = enhanced;
        const auto anisotropy_env = [](const Settings& s) {
            for (const auto& [key, text] : launch_environment(s, "")) {
                if (key == "OT_ANISOTROPY") {
                    return text;
                }
            }
            return std::string("<absent>");
        };
        CHECK(anisotropy_env(detail) == "16");
        const char* const expected[] = {"0", "trilinear", "2", "4", "8", "16"};
        for (std::size_t k = 0; k < kAnisotropyValues.size(); ++k) {
            detail.anisotropy = kAnisotropyValues[k];
            CHECK(anisotropy_env(detail) == expected[k]);
            CHECK(anisotropy_option_index(detail.anisotropy) == static_cast<int>(k));
            IniFile file;
            write_settings(file, detail);
            CHECK(read_settings(file).anisotropy == kAnisotropyValues[k]);
        }
        detail.anisotropy = 8;
        detail.texture_filter = 0;   // sharp: nearest, so no mip maps whatever the row says; the row's value is kept for when it is smooth again
        CHECK(anisotropy_env(detail) == "0");
        IniFile sharp;
        write_settings(sharp, detail);
        CHECK(read_settings(sharp).anisotropy == 8);
        CHECK(read_settings(IniFile::parse("[Launcher]\nSettingsVersion=2\n[Graphics]\nTextureFilter=1\n")).anisotropy == 16);   // a file made before the key existed
        CHECK(read_settings(IniFile::parse("[Graphics]\nAnisotropy=3\n")).anisotropy == 16);                                      // not one of the options
        CHECK(read_settings(IniFile::parse("[Graphics]\nAnisotropy=-1\n")).anisotropy == 16);
        CHECK(read_settings(IniFile::parse("[Graphics]\nAnisotropy=32\n")).anisotropy == 16);
        CHECK(read_settings(IniFile::parse("[Graphics]\nAnisotropy=0\n")).anisotropy == 0);
    }

    // supersampling and smooth cut-outs: off and on by default; env per option; PSX and PC sizes pass 1; keys round-trip and bad values fall back
    {
        CHECK(enhanced.supersample == 200 && enhanced.smooth_cutouts);
        const auto env_of = [](const Settings& s, const char* name) {
            for (const auto& [key, text] : launch_environment(s, "")) {
                if (key == name) {
                    return text;
                }
            }
            return std::string("<absent>");
        };
        Settings sample = enhanced;
        const char* const expected[] = {"1", "1.5", "2", "3", "4"};
        for (std::size_t k = 0; k < kSupersampleValues.size(); ++k) {
            sample.supersample = kSupersampleValues[k];
            CHECK(env_of(sample, "OT_SUPERSAMPLE") == expected[k]);
            CHECK(supersample_option_index(sample.supersample) == static_cast<int>(k));
            IniFile file;
            write_settings(file, sample);
            CHECK(read_settings(file).supersample == kSupersampleValues[k]);
        }
        sample.supersample = 200;
        sample.internal_resolution = 1;   // PC: ignores it
        CHECK(env_of(sample, "OT_SUPERSAMPLE") == "1");
        sample.internal_resolution = 0;
        CHECK(env_of(sample, "OT_SUPERSAMPLE") == "1");
        sample.internal_resolution = 2;
        CHECK(env_of(sample, "OT_SUPERSAMPLE") == "2");
        // the output looks (Sharp, Nearest, CRT) exist at the PlayStation and PC sizes only: Native sends smooth whatever is stored, and the stored choice stays
        sample.scaling = 3;
        CHECK(env_of(sample, "OT_SCALING") == "smooth" && sample.scaling == 3 && env_of(sample, "OT_SUPERSAMPLE") == "2");
        sample.internal_resolution = 1;
        CHECK(env_of(sample, "OT_SCALING") == "crt");
        sample.internal_resolution = 2;
        sample.scaling = 0;
        CHECK(env_of(enhanced, "OT_ALPHA_TO_COVERAGE") == "1");
        sample.msaa = 0;   // nothing to extend without multisampling
        CHECK(env_of(sample, "OT_ALPHA_TO_COVERAGE") == "0");
        sample.msaa = 4;
        sample.smooth_cutouts = false;
        CHECK(env_of(sample, "OT_ALPHA_TO_COVERAGE") == "0");
        IniFile cutouts;
        write_settings(cutouts, sample);
        CHECK(!read_settings(cutouts).smooth_cutouts);
        CHECK(read_settings(IniFile::parse("[Graphics]\nSupersample=250\n")).supersample == 100);   // not one of the options
        CHECK(read_settings(IniFile::parse("[Graphics]\nSupersample=-1\n")).supersample == 100);
        CHECK(read_settings(IniFile::parse("[Launcher]\nSettingsVersion=2\n")).smooth_cutouts);   // a file made before the keys existed
        Settings preset = enhanced;
        preset.supersample = 300;
        apply_preset(preset, 1);
        CHECK(preset.supersample == 100 && !preset.smooth_cutouts);
        apply_preset(preset, 2);
        CHECK(preset.supersample == 100 && !preset.smooth_cutouts);
        apply_preset(preset, 0);
        CHECK(preset.supersample == 200 && preset.smooth_cutouts);
    }

    // sharp menus and HUD: on by default, only with smooth textures; key round-trips; a file without it gets the default; presets
    {
        const auto hud_env = [](const Settings& s) {
            for (const auto& [key, text] : launch_environment(s, "")) {
                if (key == "OT_HUD_FILTER") {
                    return text;
                }
            }
            return std::string("<absent>");
        };
        Settings hud = enhanced;
        CHECK(hud.sharp_hud && hud_env(hud) == "sharp");
        hud.sharp_hud = false;
        CHECK(hud_env(hud) == "smooth");
        IniFile file;
        write_settings(file, hud);
        CHECK(!read_settings(file).sharp_hud);
        hud.sharp_hud = true;
        hud.texture_filter = 0;
        CHECK(hud_env(hud) == "smooth");
        write_settings(file, hud);
        CHECK(read_settings(file).sharp_hud);
        CHECK(read_settings(IniFile::parse("[Launcher]\nSettingsVersion=2\n[Graphics]\nTextureFilter=1\n")).sharp_hud);
        apply_preset(hud, 1);
        CHECK(!hud.sharp_hud);
        apply_preset(hud, 2);
        CHECK(!hud.sharp_hud);
        apply_preset(hud, 0);
        CHECK(hud.sharp_hud);
    }

    // G4: object detail distance. The default (a new file, a file without the key) is the most; the game's own is 100; it reaches the game as OT_DETAIL_DISTANCE
    {
        const auto detail_env = [](const Settings& s) {
            for (const auto& [key, text] : launch_environment(s, "")) {
                if (key == "OT_DETAIL_DISTANCE") {
                    return text;
                }
            }
            return std::string("<absent>");
        };
        Settings detail = enhanced;
        CHECK(detail.detail_distance == kDetailMaxDistance && detail_env(detail) == "max");
        detail.detail_distance = 200;
        CHECK(detail_env(detail) == "200");
        detail.detail_distance = 100;
        CHECK(detail_env(detail) == "100");
        IniFile file;
        write_settings(file, detail);
        CHECK(read_settings(file).detail_distance == 100);
        detail.detail_distance = 400;
        write_settings(file, detail);
        CHECK(read_settings(file).detail_distance == 400);
        CHECK(read_settings(IniFile::parse("[Launcher]\nSettingsVersion=2\n[Graphics]\nTextureFilter=1\n")).detail_distance == kDetailMaxDistance);
        CHECK(read_settings(IniFile::parse("[Launcher]\nSettingsVersion=2\n[Graphics]\nDetailDistance=250\n")).detail_distance == kDetailMaxDistance);   // not one of the options
        CHECK(detail_option_index(100) == 0 && detail_option_index(200) == 1 && detail_option_index(400) == 2 && detail_option_index(kDetailMaxDistance) == 3);
        apply_preset(detail, 1);
        CHECK(detail.detail_distance == 100);
        apply_preset(detail, 2);
        CHECK(detail.detail_distance == 100);
        apply_preset(detail, 0);
        CHECK(detail.detail_distance == kDetailMaxDistance);
    }

    // the presets: Enhanced 16x, the original PC game and the PlayStation look off (nearest, no mips)
    {
        Settings preset = enhanced;
        preset.anisotropy = 4;
        apply_preset(preset, 1);
        CHECK(preset.anisotropy == 0 && preset.texture_filter == 1 && preset.msaa == 0 && preset.internal_resolution == 1);
        apply_preset(preset, 2);
        CHECK(preset.anisotropy == 0 && preset.texture_filter == 0 && preset.use_psx_textures && preset.fog_distance == 100);
        apply_preset(preset, 0);
        CHECK(preset.anisotropy == 16 && preset.texture_filter == 1 && preset.msaa == 4 && preset.supersample == 200 && preset.internal_resolution == 2);
        CHECK(!preset.use_psx_textures && preset.psx_colour && preset.fog_distance == kFogOffDistance);   // Enhanced is everything at its most, with the PC's sharper textures
        // the preset the values match, or none; a setting no preset holds (the window, sound, unlocks) does not change the match
        for (int k = 0; k < kPresetCount; ++k) {
            Settings named = enhanced;
            apply_preset(named, k);
            CHECK(preset_of(named) == k);
            named.windowed = true;
            named.resolution_x = 1280;
            named.vsync = 1;
            named.music_level = 2;
            named.unlock_cheats = true;
            named.show_fps = true;
            named.hide_hud = true;
            named.camera_sensitivity = 9;
            CHECK(preset_of(named) == k);
            named.aspect = 3;
            CHECK(preset_of(named) == -1);
        }
        preset.msaa = 2;
        CHECK(preset_of(preset) == -1);
        preset.msaa = 4;
        preset.fog_distance = 900;   // shown as Off: still Enhanced
        CHECK(preset_of(preset) == 0);
        CHECK(launch_environment(game, "")[0].first == "OT_WINDOW_MODE");
        for (const auto& [key, text] : launch_environment(game, "")) {
            if (key == "OT_MAX_STATS") {
                CHECK(text == "1");
            }
        }
    }
}

void test_sha256() {
    CHECK(sha256_bytes("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256_bytes("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const std::string million(1000000, 'a');
    CHECK(sha256_bytes(million.data(), million.size()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

// Synthetic retail tables in the shape of the real ones: names by code, the defaults of the game's layout, its reading order.
RetailTables synthetic_tables() {
    RetailTables t;
    for (int code = 0; code < 256; ++code) {
        t.key_names[code] = code == 0 ? "-?-" : "K" + std::to_string(code);
    }
    t.key_names[3] = "2 ";       // the retail name with a trailing space
    t.key_names[0x39] = "SPACE";
    t.key_names[0x1c] = "RETURN";
    t.key_names[0x19] = "P";
    t.key_names[0x01] = "ESC";
    t.key_names[0xdf] = "K13";   // a second code with the name of code 13: only the first is bindable
    // kActions order: JUMP GRIND GRAB KICK SPINLEFT NOLLIE SPINRIGHT SWITCH PAUSE CAMERA UP DOWN LEFT RIGHT
    const std::uint8_t defaults[kActionCount][3] = {{80, 0x39, 0x1c}, {72, 47, 0}, {75, 46, 0}, {77, 48, 0}, {71, 0, 0}, {79, 0, 0}, {73, 0, 0},
                                                    {81, 0, 0}, {74, 0x19, 0x01}, {78, 24, 0}, {200, 17, 0}, {208, 31, 0}, {203, 30, 0}, {205, 32, 0}};
    for (std::size_t a = 0; a < kActionCount; ++a) {
        for (std::size_t k = 0; k < 3; ++k) {
            t.default_keys[a][k] = defaults[a][k];
        }
    }
    t.default_pad = {1, 4, 2, 0, 3, 6, 5, 7, 9, 8};
    // the game reads JUMP GRIND GRAB KICK SPINLEFT NOLLIE SPINRIGHT SWITCH UP DOWN LEFT RIGHT PAUSE CAMERA
    t.load_order = {0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 8, 9};
    return t;
}

bool same_keys(const Bindings& a, const Bindings& b) {
    for (std::size_t action = 0; action < kActionCount; ++action) {
        std::vector<std::uint8_t> x, y;
        for (std::size_t k = 0; k < kKeysPerAction; ++k) {
            if (a.keys[action][k] != 0) x.push_back(a.keys[action][k]);
            if (b.keys[action][k] != 0) y.push_back(b.keys[action][k]);
        }
        std::sort(x.begin(), x.end());
        std::sort(y.begin(), y.end());
        if (x != y) {
            return false;
        }
    }
    return a.pad == b.pad;
}

void test_bindings() {
    const RetailTables t = synthetic_tables();
    CHECK(!key_bindable(t, 0) && !key_bindable(t, 3) && !key_bindable(t, 0xdf) && key_bindable(t, 13) && key_bindable(t, 0x39));

    // a file without bindings reads as the defaults; the defaults write and read back unchanged
    Bindings defaults = read_bindings(IniFile{}, t);
    CHECK(same_keys(defaults, default_bindings(t)));
    CHECK(find_conflicts(defaults, t).empty());
    IniFile ini;
    write_bindings(ini, defaults, t);
    CHECK(ini.get_string("KEYBOARD", "JUMP") == "K80,SPACE,RETURN");
    CHECK(ini.get_string("KEYBOARD", "GRIND") == "K72,K47");   // as the game writes it
    CHECK(ini.get_int("JOYPAD", "PAUSE", -5) == 9);
    std::vector<std::string> problems;
    CHECK(same_keys(read_bindings(ini, t, &problems), defaults) && problems.empty());

    // a spare slot left out keeps the default key in the game: reading "GRIND=K16" gives K16 plus GRIND's second default key
    IniFile partial = IniFile::parse("[KEYBOARD]\nGRIND=K16\n");
    const Bindings partial_read = read_bindings(partial, t);
    CHECK(partial_read.keys[1][0] == 16 && partial_read.keys[1][1] == 47);
    // a code no key produces (0x5a) is inert: the reader leaves it out
    CHECK(read_bindings(IniFile::parse("[KEYBOARD]\nGRIND=K16,K90\n"), t).keys[1][1] == 0);

    // moving PAUSE's default key P (slot 1) to JUMP, which the game reads earlier: only slot 1 passes the game's "taken" check
    Bindings moved = defaults;
    assign_key(moved, 0, 0, 0x19);   // JUMP gets P in its first slot ...
    CHECK(moved.keys[8][0] == 74 && moved.keys[8][1] == 0x01);   // ... and P leaves PAUSE
    CHECK(find_conflicts(moved, t).empty());
    IniFile moved_ini;
    write_bindings(moved_ini, moved, t);
    const std::string jump = moved_ini.get_string("KEYBOARD", "JUMP");
    CHECK(jump.substr(jump.find(',') + 1, 2) == "P,");   // P is written in slot 1, where PAUSE's default has it
    problems.clear();
    CHECK(same_keys(read_bindings(moved_ini, t, &problems), moved) && problems.empty());

    // a written key in a slot the check refuses makes the game reset everything; the reader says so
    IniFile refused = IniFile::parse("[KEYBOARD]\nJUMP=P,K80,K80\n");
    problems.clear();
    CHECK(same_keys(read_bindings(refused, t, &problems), defaults) && problems.size() == 1);

    // one key on two actions; no key; a pad button twice
    Bindings bad = defaults;
    bad.keys[1][0] = 80;
    CHECK(!find_conflicts(bad, t).empty());
    CHECK(key_label("PAD2") == "Numpad 2" && key_label("PAD+") == "Numpad +" && key_label("SPACE") == "SPACE" && key_label("PAD") == "PAD");
    // the conflict messages say it the way the keyboard page does (the game's retail name for code 80 is PAD2)
    RetailTables named = t;
    named.key_names[80] = "PAD2";
    const auto named_conflicts = find_conflicts(bad, named);
    CHECK(!named_conflicts.empty() && named_conflicts[0].message.find("Numpad 2 is bound to both") == 0 && named_conflicts[0].message.find("PAD2") == std::string::npos);
    bad = defaults;
    bad.keys[4] = {0, 0, 0};
    CHECK(!find_conflicts(bad, t).empty());
    bad = defaults;
    bad.pad[1] = bad.pad[0];
    CHECK(!find_conflicts(bad, t).empty());
    IniFile pad_reset = IniFile::parse("[JOYPAD]\nJUMP=4\n");   // GRIND's default is 4 too
    problems.clear();
    CHECK(same_keys(read_bindings(pad_reset, t, &problems), defaults) && problems.size() == 1);
    Bindings pad = defaults;
    assign_pad(pad, 0, 4);
    CHECK(pad.pad[0] == 4 && pad.pad[1] == -1 && find_conflicts(pad, t).empty());

    // SDL scancodes and buttons
    CHECK(key_code_from_scancode(44) == 0x39);   // SDL_SCANCODE_SPACE -> DIK_SPACE
    CHECK(key_code_from_scancode(90) == 0x50);   // SDL_SCANCODE_KP_2 -> DIK_NUMPAD2
    CHECK(pad_button_from_sdl(0) == 1 && pad_button_from_sdl(2) == 0 && pad_button_from_sdl(11) == -1);
}

void test_moved_default_key() {
    RetailTables t = synthetic_tables();
    Bindings b = default_bindings(t);
    b.keys[2] = {77, 0, 0};   // Grab and Flip swap their first keys
    b.keys[3] = {75, 0, 0};
    CHECK(find_conflicts(b, t).empty());
    // Grab = keypad 6 is KICK's default (slot 0), which the game reads later: Grab's spare slot 1 can neither repeat it nor keep its default C, so it
    // holds an inert filler; the file reads back to exactly these bindings
    IniFile ini;
    write_bindings(ini, b, t);
    const std::string grab = ini.get_string("KEYBOARD", "GRAB");
    CHECK(grab.rfind("K77,", 0) == 0 && grab != "K77,K77");
    std::vector<std::string> problems;
    CHECK(same_keys(read_bindings(ini, t, &problems), b) && problems.empty());
}

// ---------------------------------------------------------------- a disc image built here

void put32(std::vector<std::uint8_t>& s, std::size_t at, std::uint32_t v) {
    for (int k = 0; k < 4; ++k) {
        s[at + k] = static_cast<std::uint8_t>(v >> (8 * k));
        s[at + 4 + (3 - k)] = static_cast<std::uint8_t>(v >> (8 * k));   // both-endian
    }
}

void record(std::vector<std::uint8_t>& sector, std::size_t& at, const std::string& name, std::uint32_t extent, std::uint32_t size, bool directory) {
    const std::size_t length = 33 + name.size() + ((33 + name.size()) % 2);
    sector[at] = static_cast<std::uint8_t>(length);
    put32(sector, at + 2, extent);
    put32(sector, at + 10, size);
    sector[at + 25] = directory ? 2 : 0;
    sector[at + 32] = static_cast<std::uint8_t>(name.size());
    std::memcpy(sector.data() + at + 33, name.data(), name.size());
    at += length;
}

// sectors: 16 primary descriptor, 17 terminator, 18 root, 19 SETUP, 20 DATA, 21 THAWK2.EXE, 22.. ALL.PKR
std::vector<std::vector<std::uint8_t>> build_iso(const std::string& exe, const std::string& pkr) {
    std::vector<std::vector<std::uint8_t>> sectors(24, std::vector<std::uint8_t>(2048, 0));
    auto& pvd = sectors[16];
    pvd[0] = 1;
    std::memcpy(pvd.data() + 1, "CD001", 5);
    pvd[6] = 1;
    std::size_t at = 156;
    record(pvd, at, std::string(1, '\0'), 18, 2048, true);
    sectors[17][0] = 255;
    std::memcpy(sectors[17].data() + 1, "CD001", 5);
    at = 0;
    record(sectors[18], at, std::string(1, '\0'), 18, 2048, true);
    record(sectors[18], at, std::string(1, '\1'), 18, 2048, true);
    record(sectors[18], at, "SETUP", 19, 2048, true);
    at = 0;
    record(sectors[19], at, std::string(1, '\0'), 19, 2048, true);
    record(sectors[19], at, std::string(1, '\1'), 18, 2048, true);
    record(sectors[19], at, "DATA", 20, 2048, true);
    at = 0;
    record(sectors[20], at, std::string(1, '\0'), 20, 2048, true);
    record(sectors[20], at, std::string(1, '\1'), 19, 2048, true);
    record(sectors[20], at, "THAWK2.EXE;1", 21, static_cast<std::uint32_t>(exe.size()), false);
    record(sectors[20], at, "ALL.PKR;1", 22, static_cast<std::uint32_t>(pkr.size()), false);
    std::memcpy(sectors[21].data(), exe.data(), exe.size());
    std::memcpy(sectors[22].data(), pkr.data(), std::min<std::size_t>(pkr.size(), 2048));
    if (pkr.size() > 2048) {
        std::memcpy(sectors[23].data(), pkr.data() + 2048, pkr.size() - 2048);
    }
    return sectors;
}

void write_image(const fs::path& path, const std::vector<std::vector<std::uint8_t>>& sectors, std::uint32_t size, std::uint32_t offset) {
    std::ofstream out(path, std::ios::binary);
    for (const auto& sector : sectors) {
        std::vector<std::uint8_t> raw(size, 0);
        std::memcpy(raw.data() + offset, sector.data(), 2048);
        out.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    }
}

std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void test_disc_image(const fs::path& scratch) {
    const std::string exe = "MZ not the real game";
    std::string pkr(3000, 'p');
    pkr[2999] = 'q';
    const auto sectors = build_iso(exe, pkr);
    const struct { const char* name; std::uint32_t size, offset; } layouts[] = {{"plain.iso", 2048, 0}, {"mode1.bin", 2352, 16}, {"mode2.img", 2352, 24}};
    for (const auto& layout : layouts) {
        const fs::path image_path = scratch / layout.name;
        write_image(image_path, sectors, layout.size, layout.offset);
        std::string error;
        auto image = DiscImage::open(image_path, error);
        CHECK(image != nullptr);
        if (!image) {
            std::fprintf(stderr, "  %s: %s\n", layout.name, error.c_str());
            continue;
        }
        const auto found = image->find("setup/Data/all.pkr");
        CHECK(found && !found->directory && found->size == 3000 && found->name == "ALL.PKR");
        CHECK(!image->find("SETUP/MISSING"));
        const fs::path out = scratch / (std::string(layout.name) + ".pkr");
        CHECK(found && image->extract(*found, out, {}) && read_file(out) == pkr);

        // the import of a disc image: the plan, and the refusal of a THawk2.exe of no supported build (after the copy of the exe only)
        const ImportPlan plan = plan_import(image_path);
        CHECK(plan.error.empty() && plan.from_image && plan.items.size() == 2 && plan.total_bytes() == exe.size() + pkr.size());
        ImportProgress progress;
        std::string import_error;
        const fs::path game = scratch / (std::string(layout.name) + ".game");
        CHECK(!run_import(plan, game, progress, import_error) && import_error.find("is not a supported version") != std::string::npos);
        CHECK(read_file(game / "THawk2.exe") == exe && !fs::exists(game / "ALL.PKR"));
    }
    std::string not_an_image;
    CHECK(DiscImage::open(scratch / "plain.iso.pkr", not_an_image) == nullptr && !not_an_image.empty());
}

void test_folder_import(const fs::path& scratch) {
    // the disc layout (SETUP\data, SETUP\med\Movies), any case
    const fs::path disc = scratch / "disc";
    fs::create_directories(disc / "Setup" / "DATA" / "Music");
    fs::create_directories(disc / "Setup" / "med" / "movies");
    std::ofstream(disc / "Setup" / "DATA" / "thawk2.EXE") << "exe";
    std::ofstream(disc / "Setup" / "DATA" / "all.pkr") << "pkr!";
    std::ofstream(disc / "Setup" / "DATA" / "Music" / "LTIX01.DAT") << "music";
    std::ofstream(disc / "Setup" / "med" / "movies" / "intro.bik") << "movie";
    const ImportPlan plan = plan_import(disc);
    CHECK(plan.error.empty() && !plan.from_image && plan.items.size() == 4 && plan.total_bytes() == 3 + 4 + 5 + 5);
    bool music = false, movies = false;
    for (const ImportItem& item : plan.items) {
        music = music || item.target == "Music/LTIX01.DAT";
        movies = movies || item.target == "med/Movies/intro.bik";
    }
    CHECK(music && movies);
    CHECK(!plan_import(scratch / "nothing-here").error.empty());

    const GameCheck missing = check_game_folder(scratch / "nothing-here", scratch / "unpacked");
    CHECK(!missing.usable() && missing.summary() == "ALL.PKR is missing");
    const GameCheck wrong = check_game_folder(disc / "Setup" / "DATA", scratch / "unpacked");
    CHECK(!wrong.exe.empty() && !wrong.pkr.empty() && !wrong.exe_supported() && !wrong.usable() && wrong.music);
    CHECK(wrong.build == GameBuild::Unknown && wrong.summary().find("not a supported version") != std::string::npos);

    // the builds by their SHA-256: the Value re-release and the original 2000 release's unprotected executable run, the 2000 disc's own is named
    CHECK(build_of_sha256(kCanonicalSha256) == GameBuild::ValueRerelease && build_of_sha256(kOriginal2000Sha256) == GameBuild::Original2000);
    CHECK(build_of_sha256(kProtectedDiscSha256) == GameBuild::Original2000Protected && build_of_sha256(std::string(64, '0')) == GameBuild::Unknown);
    CHECK(build_supported(GameBuild::ValueRerelease) && build_supported(GameBuild::Original2000));
    CHECK(!build_supported(GameBuild::Original2000Protected) && !build_supported(GameBuild::Unknown));
    CHECK(build_problem(GameBuild::Original2000, kOriginal2000Sha256).empty());
    CHECK(build_problem(GameBuild::Original2000Protected, kProtectedDiscSha256).find("copy-protected") != std::string::npos);
}

void test_real_tables() {
    const char* path = std::getenv("OPENTONY_THAWK2_EXE");
    if (path == nullptr || *path == '\0') {
        std::printf("launcher_core_test: OPENTONY_THAWK2_EXE not set, the retail table reader is checked on synthetic tables only\n");
        return;
    }
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    std::string error;
    const auto tables = read_retail_tables(bytes, error);
    CHECK(tables.has_value());
    if (!tables) {
        std::fprintf(stderr, "  %s\n", error.c_str());
        return;
    }
    CHECK(tables->key_names[0x39] == "SPACE" && tables->key_names[0x50] == "PAD2" && tables->key_names[3] == "2 ");
    CHECK(!key_bindable(*tables, 3) && key_bindable(*tables, 0x39));
    CHECK(tables->default_keys[0][0] == 0x50 && tables->default_keys[0][1] == 0x39 && tables->default_keys[0][2] == 0x1c);   // JUMP=PAD2,SPACE,RETURN
    CHECK(tables->default_pad[0] == 1 && tables->default_pad[3] == 0 && tables->default_pad[8] == 9 && tables->default_pad[9] == 8);
    CHECK(tables->load_order[8] == 10 && tables->load_order[12] == 8);   // UP is read ninth, PAUSE thirteenth
    const Bindings defaults = default_bindings(*tables);
    CHECK(find_conflicts(defaults, *tables).empty());
    IniFile ini;
    write_bindings(ini, defaults, *tables);
    std::vector<std::string> problems;
    CHECK(same_keys(read_bindings(ini, *tables, &problems), defaults) && problems.empty());
}

// OPENTONY_DISC_IMAGE: a Tony Hawk's Pro Skater 2 PC disc (game/THPS2.img, the Value re-release in raw Mode 2 sectors, or the original 2000 disc in raw
// Mode 1): the import finds the game's files and the THawk2.exe it copies out is a known build
void test_real_disc(const fs::path& scratch) {
    const char* path = std::getenv("OPENTONY_DISC_IMAGE");
    if (path == nullptr || *path == '\0') {
        std::printf("launcher_core_test: OPENTONY_DISC_IMAGE not set, the disc-image reader is checked on built images only\n");
        return;
    }
    const ImportPlan plan = plan_import(path);
    CHECK(plan.error.empty() && plan.from_image);
    bool pkr = false, music = false, movies = false;
    for (const ImportItem& item : plan.items) {
        pkr = pkr || (item.target == "ALL.PKR" && item.size > 100000000);
        music = music || item.target.rfind("Music/", 0) == 0;
        movies = movies || item.target.rfind("med/Movies/", 0) == 0;
    }
    CHECK(pkr && music && movies);
    std::string error;
    auto image = DiscImage::open(path, error);
    const auto exe = image ? image->find("SETUP/data/THawk2.exe") : std::nullopt;
    CHECK(exe.has_value());
    if (exe) {
        const fs::path out = scratch / "THawk2.exe";
        CHECK(image->extract(*exe, out, {}) && build_of_sha256(sha256_file(out)) != GameBuild::Unknown);
    }
    std::printf("launcher_core_test: disc image %s: %zu files, %llu bytes to import\n", path, plan.items.size(), static_cast<unsigned long long>(plan.total_bytes()));
}

// The custom soundtrack: the folder scan (src/launcher/music_library.hpp, the game's playlist reads the same), its settings and what reaches the game
void test_music(const fs::path& scratch) {
    namespace music = opentony::music;
    const fs::path root = scratch / "Music";
    fs::create_directories(root / "2001-THPS3-Trax");
    fs::create_directories(root / "Mine" / "Deeper");
    fs::create_directories(root / "Empty");
    const auto touch = [](const fs::path& file) { std::ofstream(file, std::ios::binary) << "BIKf"; };
    touch(root / "2001-THPS3-Trax" / "Motorhead-Ace.bik");
    touch(root / "2001-THPS3-Trax" / "afi-boydestroyed.BIK");
    touch(root / "2001-THPS3-Trax" / "aa-afi.img.wpc");   // album art: not a song
    std::ofstream(root / "2001-THPS3-Trax" / "Pack.INI", std::ios::binary)
        << "\xef\xbb\xbf[PackInfo]\r\nName=Tony Hawk's Pro Skater 3\r\n\r\n[AFI-BoyDestroyed]\r\nband=AFI\r\ntrack_title=The Boy Who Destroyed the World\r\n"
           "[Motorhead-Ace]\r\nband = Motorhead \r\ntrack_title=Ace of Spades\r\n";
    touch(root / "Loose Song.bik");
    touch(root / "Mine" / "Deeper" / "b.bik");
    touch(root / "Mine" / "Deeper" / "A.bik");
    touch(root / "Empty" / "notes.txt");
    const std::vector<music::Folder> folders = music::scan(root);
    CHECK(folders.size() == 3);
    if (folders.size() == 3) {
        CHECK(folders[0].name == "." && folders[0].tracks.size() == 1 && folders[0].tracks[0].title == "Loose Song" && folders[0].tracks[0].band.empty());
        CHECK(folders[1].name == "2001-THPS3-Trax" && folders[1].pack_name == "Tony Hawk's Pro Skater 3" && folders[1].tracks.size() == 2);
        if (folders[1].tracks.size() == 2) {
            CHECK(folders[1].tracks[0].band == "AFI" && folders[1].tracks[0].title == "The Boy Who Destroyed the World");   // the section matched whatever the case
            CHECK(folders[1].tracks[1].band == "Motorhead" && folders[1].tracks[1].title == "Ace of Spades");
        }
        CHECK(folders[2].name == "Mine/Deeper" && folders[2].tracks.size() == 2 && folders[2].tracks[0].title == "A" && folders[2].tracks[1].title == "b");
    }
    CHECK(music::scan(scratch / "no such folder").empty());
    CHECK(music::split_list(" Mine/Deeper | . ||") == std::vector<std::string>({"Mine/Deeper", "."}) && music::join_list({"a", "b c"}) == "a|b c");
    CHECK(music::is_off(music::split_list("a|."), ".") && !music::is_off(music::split_list("a|."), "b"));

    // the playlist moved by the game's own walk: its level songs 16..30 (31 has no length), the next with a length or the one before, wrapping
    const auto walk = [](int from, int direction) {
        int index = from;
        for (int k = 0; k < 32; ++k) {
            index = (index + direction + 32) % 32;
            if (index >= 16 && index <= 30) {
                return index;
            }
        }
        return -1;
    };
    std::mt19937 random(7);
    {
        music::Playlist list(4, false, random);
        CHECK(list.request(23, walk, random) == 0 && list.moved() && list.place() == 0);   // the first request (a random first song) starts the list
        CHECK(list.request(24, walk, random) == 1 && list.moved());                       // a song ended, or TRACK: on
        CHECK(list.request(25, walk, random) == 2);
        CHECK(list.request(24, walk, random) == 1 && list.moved());                       // TRACK's left: back
        CHECK(list.request(24, walk, random) == 1 && !list.moved());                      // the same track again: the same song
        CHECK(list.request(25, walk, random) == 2 && list.request(26, walk, random) == 3);
        CHECK(list.request(27, walk, random) == 0);                                       // past the end: the top again
        CHECK(list.request(26, walk, random) == 3);                                       // back past the top: the end
        CHECK(list.request(30, walk, random) == 0);                                       // a jump (a new level's start): on
        CHECK(list.request(16, walk, random) == 1);                                       // the game's own wrap 30 -> 16 is a step on
        CHECK(list.request(30, walk, random) == 0);                                       // and 16 -> 30 a step back
        // a song that cannot be played is passed over: one on, the game's place kept (its next track is still a step on)
        CHECK(list.advance(random) == 1 && list.moved() && list.advance(random) == 2 && list.advance(random) == 3 && list.advance(random) == 0);
        CHECK(list.request(16, walk, random) == 1);
    }
    {
        // shuffled: every song once a round, a new order each round, never the same song twice at the join
        music::Playlist list(20, true, random);
        int index = 16;
        std::size_t last = 99;
        for (int round = 0; round < 25; ++round) {
            std::vector<bool> seen(20, false);
            for (int k = 0; k < 20; ++k) {
                index = walk(index, 1);
                const std::size_t entry = list.request(index, walk, random);
                CHECK(entry < 20 && !seen[entry] && entry != last);
                seen[entry] = true;
                last = entry;
            }
        }
        music::Playlist one(1, true, random);
        CHECK(one.request(20, walk, random) == 0 && one.request(21, walk, random) == 0 && one.request(20, walk, random) == 0);
    }

    Settings s = default_settings();
    CHECK(!s.custom_music && !s.music_shuffle && !s.music_include_default && s.music_now_playing && s.music_folders_off.empty());   // the song title: on, as Enhanced
    s.custom_music = true;
    s.music_shuffle = true;
    s.music_include_default = true;
    s.music_now_playing = false;
    s.music_folders_off = "2001-THPS3-Trax|.";
    IniFile ini;
    write_settings(ini, s);
    const Settings back = read_settings(IniFile::parse(ini.text()));
    CHECK(back.custom_music && back.music_shuffle && back.music_include_default && !back.music_now_playing && back.music_folders_off == "2001-THPS3-Trax|.");
    const auto value = [](const std::vector<std::pair<std::string, std::string>>& env, const char* name) {
        for (const auto& [key, text] : env) {
            if (key == name) {
                return text;
            }
        }
        return std::string("<absent>");
    };
    const auto on = launch_environment(s, "", 0, "C:\\Games\\THPS2\\Mods\\Music");
    CHECK(value(on, "OT_CUSTOM_MUSIC") == "1" && value(on, "OT_MUSIC_DIR") == "C:\\Games\\THPS2\\Mods\\Music" && value(on, "OT_MUSIC_FOLDERS_OFF") == "2001-THPS3-Trax|.");
    CHECK(value(on, "OT_MUSIC_SHUFFLE") == "1" && value(on, "OT_MUSIC_DEFAULT") == "1" && value(on, "OT_MUSIC_NOW_PLAYING").empty());
    // off (or no folder to read): every switch is unset, so nothing of an earlier run leaks and the game plays its own music
    for (const auto& env : {launch_environment(default_settings(), "", 0, "C:\\Games\\THPS2\\Mods\\Music"), launch_environment(s, "")}) {
        for (const char* name : {"OT_CUSTOM_MUSIC", "OT_MUSIC_DIR", "OT_MUSIC_FOLDERS_OFF", "OT_MUSIC_SHUFFLE", "OT_MUSIC_DEFAULT"}) {
            CHECK(value(env, name).empty());
        }
    }
    // the song's name is a HUD setting: it follows its own tick box with the custom soundtrack off, and is unset (retail) when ticked off
    CHECK(value(launch_environment(default_settings(), "", 0, "C:\\Games\\THPS2\\Mods\\Music"), "OT_MUSIC_NOW_PLAYING") == "1");
    CHECK(value(launch_environment(default_settings(), ""), "OT_MUSIC_NOW_PLAYING") == "1");   // on for a new file (Enhanced)
    CHECK(value(launch_environment(s, ""), "OT_MUSIC_NOW_PLAYING").empty());
}

// The stats file (src/launcher/stats.hpp, stats plan S2): format, append, the reader's rules, the totals and OT_STATS_FILE
void test_stats(const fs::path& scratch) {
    namespace st = opentony::stats;
    const fs::path dir = scratch / "stats";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const auto make = [](std::int64_t id, const char* date, const char* mode, int level, int skater, std::int64_t millis, bool cheat = false) {
        st::Visit v;
        v.id = id;
        v.date = date;
        v.mode = mode;
        v.level = level;
        v.level_name = opentony::scores::level_name(level);
        v.skater = skater;
        v.skater_name = opentony::scores::skater_name(skater);
        v.millis = millis;
        v.cheat = cheat;
        return v;
    };
    // the names are the launcher's, and the file is not one the memory card's scan of *.SAV finds
    CHECK(st::kLevelCount == static_cast<int>(kLevelNames.size()) + 1 && std::string(st::kFileName).find(".SAV") == std::string::npos);

    // a round trip, with a trick, a record and an unknown counter
    st::Visit a = make(100, "2026-11-26 21:04:33", "free", 12, 0, 312500);
    a.counters = {{"tricks", 41}, {"bails", 7}, {"session", 99}, {"future_thing", 5}};
    a.tricks = {{"kickflip", 12, 3}, {"BS Boardslide", 4, 0}};
    a.records = {{"top_speed", 2110, "Warehouse"}, {"longest_air", 640, ""}};
    const std::string text = st::header_text() + st::format_visit(a);
    CHECK(text.find("# THPSource2 stats v1\nvisit\t100\t2026-11-26 21:04:33\tfree\t12\tWarehouse\t0\tTony Hawk\t0\t312.500\tbails=7\tfuture_thing=5\tsession=99\ttricks=41\n") == 0);
    {
        const st::File f = st::parse_text(text);
        CHECK(f.visits.size() == 1 && f.bad_lines == 0 && f.unknown_lines == 0 && !f.missing);
        const st::Visit& v = f.visits[0];
        CHECK(v.id == 100 && v.date == "2026-11-26 21:04:33" && v.mode == "free" && v.level == 12 && v.level_name == "Warehouse" && v.skater == 0 &&
              v.skater_name == "Tony Hawk" && !v.cheat && v.millis == 312500);
        CHECK(v.counter("tricks") == 41 && v.counter("bails") == 7 && v.counter("future_thing") == 5 && v.counter("nothing") == 0);
        CHECK(v.tricks.size() == 2 && v.tricks[0].name == "Kickflip" && v.tricks[0].landed == 12 && v.tricks[0].switched == 3 && v.tricks[1].name == "BS Boardslide");
        CHECK(v.records.size() == 2 && v.records[0].key == "top_speed" && v.records[0].value == 2110 && v.records[0].text == "Warehouse" && v.records[1].text.empty());
    }

    // append: the header once, a line end added after a hand edit, never a rewrite; a missing and an empty file
    const fs::path file = dir / "stats.tsv";
    CHECK(st::load(file).missing && st::load(file).visits.empty());
    { std::ofstream(file, std::ios::binary); }
    CHECK(!st::load(file).missing && st::load(file).visits.empty());
    CHECK(st::append(file, a));
    st::Visit b = make(101, "2026-11-26 22:10:00", "career", 3, 1, 90000, true);
    b.counters = {{"tricks", 5}, {"session", 99}};
    b.tricks = {{"Kickflip", 2, 0}, {"nollie", 1, 1}};
    b.records = {{"top_speed", 2500, ""}};
    { std::ofstream(file, std::ios::binary | std::ios::app) << "# a remark"; }   // no line end
    CHECK(st::append(file, b));
    {
        std::ifstream in(file, std::ios::binary);
        const std::string whole((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(whole.find("# THPSource2 stats v1") == 0 && whole.find("# THPSource2 stats v1", 1) == std::string::npos);
        CHECK(whole.find("# a remark\nvisit\t101") != std::string::npos && whole.compare(0, text.size(), text) == 0);
    }
    st::File f = st::load(file);
    CHECK(f.visits.size() == 2 && f.bad_lines == 0 && f.visits[1].cheat && f.visits[1].mode == "career");

    // a checkpoint: the last visit line of an id wins, with its own trick and record lines; the visit keeps its place
    st::Visit a2 = a;
    a2.millis = 400000;
    a2.counters["tricks"] = 60;
    a2.tricks = {{"kickflip", 20, 0}};
    a2.records = {};
    CHECK(st::append(file, a2));
    f = st::load(file);
    CHECK(f.visits.size() == 2 && f.visits[0].id == 100 && f.visits[0].millis == 400000 && f.visits[0].counter("tricks") == 60 && f.visits[0].counter("bails") == 7);
    CHECK(f.visits[0].tricks.size() == 1 && f.visits[0].tricks[0].landed == 20 && f.visits[0].records.empty() && f.visits[0].order == 0);
    CHECK(f.visits[1].tricks.size() == 2 && f.visits[1].records.size() == 1);   // the other visit is untouched

    // bad lines are skipped and counted, in the middle too; unknown kinds, columns and keys are kept out of the way; CRLF and a byte order mark
    const std::string mixed =
        "\xEF\xBB\xBF# THPSource2 stats v1\r\n"
        "visit\t1\t2026-01-01 10:00:00\tsingle\t3\tNew York City\t0\tTony Hawk\t0\t60\ttricks=3\tweird\tbails=x\tmore=1\tnew_column_value\r\n"
        "visit\tnope\t2026-01-01 10:00:00\tsingle\t3\tx\t0\tx\t0\t60\n"      // bad id
        "visit\t2\t2026-01-01 10:00:00\tsingle\t99\tx\t0\tx\t0\t60\n"        // bad level
        "visit\t3\t2026-01-01 10:00:00\tsingle\t3\tx\t0\tx\t0\t-4\n"         // bad seconds
        "visit\t4\t2026-01-01\n"                                              // too short
        "\n"
        "trick\t1\tollie\t5\t0\n"
        "trick\t1\tgrab\tmany\t0\n"                                          // bad number
        "trick\t77\tollie\t5\t0\n"                                           // a visit the file does not have
        "record\t1\tair\t300\n"
        "record\t1\tair\tabc\n"                                              // bad value
        "badge\t1\tfirst\t1\n"                                               // a later version's kind
        "summary\t1\n"
        "visit\t5\t2026-01-02 11:00:00\tfree\t0\t\t-1\t\t0\t1.5\tsession=7\n";
    f = st::parse_text(mixed);
    CHECK(f.visits.size() == 2 && f.bad_lines == 7 && f.unknown_lines == 2);
    CHECK(f.visits[0].id == 1 && f.visits[0].counter("tricks") == 3 && f.visits[0].counter("more") == 1 && f.visits[0].counters.size() == 2 && f.visits[0].millis == 60000);
    CHECK(f.visits[0].tricks.size() == 1 && f.visits[0].records.size() == 1 && f.visits[0].records[0].value == 300);
    CHECK(f.visits[1].level_name == "Hangar" && f.visits[1].skater_name == "Unknown skater" && f.visits[1].millis == 1500);   // empty names come from the lists
    CHECK(st::parse_text("").visits.empty() && st::parse_text("garbage without tabs\n").bad_lines == 0 && st::parse_text("garbage without tabs\n").unknown_lines == 1);
    // seconds: whole and decimals; a value this writer never makes is refused
    CHECK(st::format_visit_line(make(1, "d", "free", 0, 0, 5)).find("\t0.005") != std::string::npos && st::format_visit_line(make(1, "d", "free", 0, 0, 3600000)).find("\t3600.000") != std::string::npos);
    CHECK(!st::parse_text("visit\t1\td\tfree\t0\tx\t0\tx\t0\t1.2345\n").visits.size() && !st::parse_text("visit\t1\td\tfree\t0\tx\t0\tx\t0\t.5\n").visits.size());
    // a tab or a line end in a name never breaks the line
    {
        st::Visit odd = make(9, "d", "free", 0, 0, 1000);
        odd.level_name = "a\tb\nc";
        odd.counters = {{"k=ey", 1}};
        odd.tricks = {{"two\twords", 1, 0}};
        const st::File g = st::parse_text(st::format_visit(odd));
        CHECK(g.visits.size() == 1 && g.bad_lines == 0 && g.visits[0].level_name == "a b c" && g.visits[0].counter("k_ey") == 1 && g.visits[0].tricks[0].name == "Two Words");
    }

    // the totals
    st::Visit c = make(102, "2026-11-27 09:00:00", "single", 12, 0, 120000);
    c.counters = {{"tricks", 10}, {"bails", 1}, {"session", 150}};
    c.tricks = {{"KICKFLIP", 3, 1}, {"ollie", 9, 0}};
    c.records = {{"top_speed", 2300, ""}, {"longest_air", 640, "later"}};
    st::Visit d = make(103, "2026-11-27 09:40:00", "free", 12, 0, 30000);   // no session counter (38 minutes after c ended: a sitting of its own)
    d.records = {{"longest_air", 900, ""}};
    std::vector<st::Visit> all = {a2, b, c, d};
    const st::Totals life = st::lifetime(all);
    CHECK(life.visits == 4 && life.millis == 400000 + 90000 + 120000 + 30000 && life.marked_visits == 1);
    CHECK(life.counter("tricks") == 60 + 5 + 10 && life.counter("bails") == 7 + 1 && life.counter("session") == 0 && life.counter("future_thing") == 5);
    const auto levels = st::by_level(all);
    CHECK(levels.size() == 2 && levels.at(12).visits == 3 && levels.at(3).visits == 1 && levels.at(12).counter("tricks") == 70);
    const auto skaters = st::by_skater(all);
    CHECK(skaters.size() == 2 && skaters.at(0).visits == 3 && skaters.at(1).millis == 90000);
    const auto modes = st::by_mode(all);
    CHECK(modes.size() == 3 && modes.at("free").visits == 2 && modes.at("career").visits == 1 && modes.at("single").millis == 120000);
    // the tricks: counted across visits without regard to case, the most landed first, the first spelling shown
    const auto tricks = st::trick_counts(all);
    CHECK(tricks.size() == 3 && tricks[0].name == "kickflip" && tricks[0].landed == 20 + 2 + 3 && tricks[0].switched == 1 && tricks[1].name == "ollie" && tricks[1].landed == 9 &&
          tricks[2].name == "nollie");
    // the records: the best value, the earlier visit on a tie, and a marked visit (b, 2500) sets none
    const auto best = st::best_records(all);
    CHECK(best.size() == 2 && best.at("top_speed").value == 2300 && best.at("top_speed").visit_id == 102 && best.at("longest_air").value == 900 &&
          best.at("longest_air").visit_id == 103 && best.at("longest_air").level_name == "Warehouse");
    {
        st::Visit e = make(104, "2026-11-28 09:00:00", "free", 3, 1, 1000);
        e.records = {{"longest_air", 900, "tie"}};
        all.push_back(e);
        CHECK(st::best_records(all).at("longest_air").visit_id == 103 && st::best_records(all).at("longest_air").text.empty());
        all.pop_back();
    }
    // the days and the sessions
    const auto days = st::visits_per_day(all);
    CHECK(days.size() == 2 && days[0] == std::make_pair(std::string("2026-11-26"), 2) && days[1] == std::make_pair(std::string("2026-11-27"), 2));
    const auto sessions = st::sessions(all);
    CHECK(sessions.size() == 3 && sessions[0].key == 99 && sessions[0].visits == std::vector<std::size_t>({0, 1}) && sessions[1].key == 150 && sessions[1].visits.size() == 1 &&
          sessions[2].key == 0 && sessions[2].visits == std::vector<std::size_t>({3}));
    CHECK(st::lifetime({}).visits == 0 && st::best_records({}).empty() && st::sessions({}).empty() && st::visits_per_day({}).empty() && st::trick_counts({}).empty());
    // a sitting: game starts within 30 minutes of the one before's end (its start plus its skating) are one session; a start earlier than the one before is not joined
    {
        const auto start = [&make](std::int64_t id, const char* date, std::int64_t millis, std::int64_t session) {
            st::Visit v = make(id, date, "single", 0, 0, millis);
            v.counters = {{"session", session}};
            return v;
        };
        const std::vector<st::Visit> evening = {start(1, "2026-12-01 20:00:00", 120000, 500), start(2, "2026-12-01 20:03:00", 120000, 600),
                                                start(3, "2026-12-01 20:35:00", 60000, 700),    // 30 minutes after 20:05: still the sitting
                                                start(4, "2026-12-01 21:06:01", 60000, 800),    // 30 min 1 s after 20:36: a new one
                                                start(5, "2026-12-01 21:10:00", 60000, 800),    // the same game start as 4
                                                start(6, "2026-12-01 20:50:00", 60000, 900),    // before the start before it: a new one
                                                start(7, "bad date", 60000, 1000)};
        const auto sit = st::sessions(evening);
        CHECK(sit.size() == 4 && sit[0].key == 500 && sit[0].visits == std::vector<std::size_t>({0, 1, 2}) && sit[1].key == 800 &&
              sit[1].visits == std::vector<std::size_t>({3, 4}) && sit[2].key == 900 && sit[3].key == 1000);
        CHECK(st::last_session(evening).visits == 1 && st::last_session({evening[0], evening[1], evening[2]}).visits == 3 &&
              st::last_session({evening[0], evening[1], evening[2]}).millis == 300000);
        CHECK(st::date_seconds("2026-12-02 00:00:01").value() - st::date_seconds("2026-12-01 23:59:59").value() == 2 && !st::date_seconds("2026-12-01") &&
              !st::date_seconds("2026-12-01 24:00:00"));
    }

    // the Stats page: durations, distances, the lifetime rows and the newest session
    CHECK(st::duration_text(0) == "0 s" && st::duration_text(45999) == "45 s" && st::duration_text(60000) == "1 min" && st::duration_text(3599000) == "59 min" &&
          st::duration_text(3600000) == "1 h 0 min" && st::duration_text(45240000) == "12 h 34 min" && st::duration_text(-5) == "0 s" &&
          st::duration_text(86400000) == "1 d 0 h" && st::duration_text(183600000) == "2 d 3 h");
    CHECK(st::distance_text(0) == "0 m" && st::distance_text(291 * 1234) == "1.2 km" && st::distance_text(291 * 999) == "999 m" && st::distance_text(291 * 12345) == "12.3 km");
    CHECK(st::distance_text(5) == "0 m" && st::distance_text(700) == "2.4 m" && st::distance_text(291 * 99) == "99.0 m" && st::distance_text(291 * 100) == "100 m");
    CHECK(st::speed_text(2110) == "26 km/h" && st::speed_text(0) == "0 km/h" && st::moment_text(3449) == "3.4 s" && st::moment_text(3450) == "3.5 s" && st::moment_text(61000) == "1 min");
    CHECK(st::counter_text("air_ms", 90000) == "1 min" && st::counter_text("longest_grind_ms", 3400) == "3.4 s" && st::counter_text("longest_clean_ms", 125000) == "2 min" &&
          st::counter_text("highest_air", 695) == "2.3 m" && st::counter_text("longest_grind_dist", 4571) == "15.7 m" && st::counter_text("top_speed", 2110) == "26 km/h" &&
          st::counter_text("dist", 291 * 1234) == "1.2 km" && st::key_label("longest_grind_ms") == "Longest grind" && st::key_label("grind_ms") == "Time grinding");
    CHECK(st::key_label("tricks") == "Tricks landed" && st::key_label("future_thing") == "future_thing" && st::counter_text("air_s", 90) == "1 min" && st::counter_text("tricks", 12345) == "12,345");
    // imperial: 291 units a metre, 0.3048 m a foot, 5,280 ft a mile
    {
        const auto imp = st::Units::imperial;
        CHECK(st::distance_text(0, imp) == "0 ft" && st::distance_text(2, imp) == "0 ft" && st::distance_text(695, imp) == "7.8 ft" && st::distance_text(8800, imp) == "99.2 ft");
        CHECK(st::distance_text(8869, imp) == "99.9 ft" && st::distance_text(8870, imp) == "100 ft" && st::distance_text(291 * 1000, imp) == "3,280 ft" && st::distance_text(291 * 1609, imp) == "5,278 ft" &&
              st::distance_text(291 * 1610, imp) == "1.0 mi" && st::distance_text(291 * 16093, imp) == "9.9 mi" && st::distance_text(291 * 1609344, imp) == "1,000.0 mi");
        CHECK(st::speed_text(2110, imp) == "16 mph" && st::speed_text(0, imp) == "0 mph" && st::counter_text("top_speed", 2110, imp) == "16 mph" &&
              st::counter_text("highest_air", 695, imp) == "7.8 ft" && st::counter_text("tricks", 5, imp) == "5" && st::counter_text("air_ms", 90000, imp) == "1 min");
        CHECK(st::distance_text(291 * 1234, st::Units::metric) == "1.2 km" && st::speed_text(2110, st::Units::metric) == "26 km/h");
    }
    // S5's keys: labels and words
    CHECK(st::key_label("best_combo") == "Biggest combo" && st::key_label("longest_line") == "Longest trick line" && st::key_label("gaps") == "Gaps landed" &&
          st::counter_text("cash", 12500) == "$12,500" && st::counter_text("longest_line", 7) == "7 tricks" && st::counter_text("longest_line", 1) == "1 trick" &&
          st::counter_text("best_combo", 12345) == "12,345 points" && st::counter_text("perfect", 3) == "3");
    // gaps: a list per level, not a record; the share of lines bailed counts only visits that count lines
    {
        st::Visit g1 = make(201, "2026-11-30 10:00:00", "free", 0, 0, 60000);
        g1.counters = {{"lines_landed", 6}, {"bails", 2}, {"gaps", 3}};
        g1.records = {{"gap", 2, "Over the Pipe"}, {"gap", 1, "Kicker Gap"}, {"top_speed", 2000, ""}};
        st::Visit g2 = make(202, "2026-11-30 10:05:00", "single", 0, 0, 60000);
        g2.counters = {{"lines_landed", 2}, {"bails", 0}, {"gaps", 1}};
        g2.records = {{"gap", 1, "OVER THE PIPE"}};
        st::Visit g3 = make(203, "2026-11-30 10:10:00", "free", 12, 0, 60000);
        g3.counters = {{"bails", 50}};   // before S5: no lines counted, left out of the share
        g3.records = {{"gap", 4, "Over the Pipe"}};
        const std::vector<st::Visit> gv = {g1, g2, g3};
        const auto gaps = st::gaps_found(gv);
        CHECK(gaps.size() == 3 && gaps[0].level == 0 && gaps[0].name == "Kicker gap" && gaps[0].times == 1 && gaps[1].name == "Over the pipe" && gaps[1].times == 3 &&
              gaps[2].level == 12 && gaps[2].times == 4);
        const auto best_g = st::best_records(gv);
        CHECK(best_g.size() == 1 && best_g.count("gap") == 0);
        const std::vector<st::Row> rows = st::lifetime_rows(gv);
        const auto row = [&rows](const char* label) {
            for (const st::Row& r : rows) {
                if (r.label == label) {
                    return r.value;
                }
            }
            return std::string("<absent>");
        };
        CHECK(row("Trick lines landed") == "8" && row("Lines bailed") == "20 %" && row("Gaps landed") == "4" && row("Unique gaps") == "3");
        CHECK(st::gaps_found({}).empty() && row("Bails") == "52");
        st::Visit marked = g2;   // a gap landed with a cheat on is not found
        marked.cheat = true;
        marked.records = {{"gap", 1, "Secret Gap"}};
        CHECK(st::gaps_found({marked}).empty() && st::gaps_found({g1, marked}).size() == 2);
        // a gap in a trick line (an older file's "[TABLE TRANSFER]") counts in Gaps landed as on the Tricks page's list
        st::Visit g4 = make(204, "2026-11-30 10:20:00", "free", 1, 0, 60000);
        g4.counters = {{"gaps", 0}};
        g4.tricks = {{"[TABLE TRANSFER]", 3, 0}};
        const std::vector<st::Row> rows4 = st::lifetime_rows({g1, g2, g3, g4});
        CHECK(std::any_of(rows4.begin(), rows4.end(), [](const st::Row& r) { return r.label == "Gaps landed" && r.value == "7"; }));   // 3 + 1 + the 3 of the trick line
    }
    {
        const std::vector<st::Row> rows = st::lifetime_rows(all);
        // every tile from the start: the four totals, the 19 counters (a dash for one nothing counted), Average speed, Lines bailed, Unique gaps; then any other counter
        const auto value_of = [&rows](const char* label) {
            for (const st::Row& r : rows) {
                if (r.label == label) {
                    return r.value;
                }
            }
            return std::string("<absent>");
        };
        CHECK(rows.size() == 27 && rows[0].label == "Time skating" && rows[0].value == "10 min" && rows[1].value == "4" && rows[2].label == "Sessions played" && rows[2].value == "3" &&
              rows[3].label == "Days played" && rows[3].value == "2" && value_of("Tricks landed") == "75" && value_of("Bails") != "-" && value_of("Distance") == "-" &&
              value_of("Average speed") == "-" && value_of("Total points") == "-" && rows.back().label == "future_thing");
        const std::vector<st::Row> none = st::lifetime_rows({});
        CHECK(none.size() == 26 && none[0].value == "0 s" && none[1].value == "0" && none[4].label == "Distance" && none[4].value == "-");
        // the records: every one the pages know, unset ones empty
        const auto slots = st::record_slots({});
        CHECK(slots.size() == std::size(st::kRecordKeys) && slots.size() == 9 && !slots[3].second && slots[3].first == "longest_manual_dist");
        const st::SessionSummary last = st::last_session(all);   // d alone: no session counter, a session of its own
        CHECK(last.any && last.visits == 1 && last.millis == 30000 && last.levels == std::vector<std::string>({"Warehouse"}) && last.counters.empty() &&
              last.new_records.size() == 1 && last.new_records[0].first == "longest_air" && last.new_records[0].second.value == 900);
        const st::SessionSummary mid = st::last_session({a2, b, c});   // c is the newest session and holds both records (a marked visit sets none)
        CHECK(mid.visits == 1 && mid.counters.at("tricks") == 10 && mid.counters.count("session") == 0 && mid.new_records.size() == 2 && mid.new_records[0].first == "longest_air" && mid.new_records[1].first == "top_speed");
        const st::SessionSummary first = st::last_session({a2, b});   // two visits of one game start
        CHECK(first.visits == 2 && first.millis == 400000 + 90000 && first.counters.at("tricks") == 65);
        CHECK(!st::last_session({}).any);
    }

    // the Overview (S7): style mix and archetype, the four cards, the fun facts
    {
        const auto motion = [&make](std::int64_t id, int level, int skater, std::int64_t millis, std::int64_t air, std::int64_t grind, std::int64_t manual,
                                    std::int64_t wall, std::int64_t bails = 0) {
            st::Visit v = make(id, "2026-12-02 10:00:00", "single", level, skater, millis);
            v.counters = {{"air_ms", air}, {"grind_ms", grind}, {"manual_ms", manual}, {"wall_ms", wall}, {"lip_ms", 0}, {"bails", bails}};
            return v;
        };
        // a file with no _ms keys (before S4): no mix, the archetype needs time; an empty file: nothing anywhere
        const st::Visit old = make(1, "2026-11-26 10:00:00", "free", 12, 0, 600000);
        CHECK(!st::style_mix({old}).any() && !st::archetype(st::style_mix({old})).known);
        CHECK(!st::style_mix({}).any() && !st::archetype(st::style_mix({})).known && st::archetype(st::style_mix({})).need.find("5 minutes") == 0);
        CHECK(!st::home_turf({}).any && !st::nemesis({}).any && !st::signature_trick({}).any && !st::main_skater({}).any && st::fun_facts({}).empty());
        CHECK(st::home_turf({}).need == "your first session" && st::nemesis({}).need == "10 minutes on one level" && st::signature_trick({}).need == "your first trick line");
        // the mix: ground is the rest; the old visit is left out of the whole
        const st::StyleMix mix = st::style_mix({old, motion(2, 1, 0, 400000, 100000, 28000, 16000, 4000)});
        CHECK(mix.total == 400000 && mix.millis[static_cast<int>(st::Style::ground)] == 252000 && mix.permille(st::Style::air) == 250 &&
              mix.permille(st::Style::grind) == 70);
        // parts over the whole (a hand edit): the whole grows, ground is 0
        const st::StyleMix over = st::style_mix({motion(3, 1, 0, 1000, 900, 900, 0, 0)});
        CHECK(over.total == 1800 && over.millis[static_cast<int>(st::Style::ground)] == 0);
        // the archetype: under 5 minutes needs time; the typical mix (the person's file) has no title (no line under it); a clear lean names the style
        CHECK(!st::archetype(st::style_mix({motion(4, 1, 0, 299999, 200000, 0, 0, 0)})).known);
        CHECK(st::archetype(mix).known && st::archetype(mix).title.empty() && st::archetype(mix).why.empty());
        const st::Archetype air = st::archetype(st::style_mix({motion(5, 1, 0, 600000, 240000, 42000, 24000, 6000)}));   // air 40 %: 1.6 x typical
        CHECK(air.known && air.title == "Air Junkie" && air.why == "40 % of your time in the air (average: 25 %)");
        CHECK(st::archetype(st::style_mix({motion(6, 1, 0, 600000, 150000, 66000, 24000, 6000)})).title == "Rail Rat");          // grind 11 %
        CHECK(st::archetype(st::style_mix({motion(7, 1, 0, 600000, 150000, 42000, 36000, 6000)})).title == "Manual Merchant");   // manual 6 %
        CHECK(st::archetype(st::style_mix({motion(8, 1, 0, 600000, 150000, 42000, 24000, 15000)})).title == "Wall Crawler");     // wall 2.5 %
        // two styles lean alike (grind 1.6 x, manual 1.5 x: under 1.25 x apart): no single one leads
        CHECK(st::archetype(st::style_mix({motion(9, 1, 0, 600000, 150000, 67200, 36000, 6000)})).title.empty());
        // a lean at 1.4 x is not enough
        CHECK(st::archetype(st::style_mix({motion(10, 1, 0, 600000, 210000, 42000, 24000, 6000)})).title.empty());
        CHECK(st::percent_text(37) == "3.7 %" && st::percent_text(30) == "3 %" && st::percent_text(264) == "26 %" && st::percent_text(1000) == "100 %");

        // Home Turf: most time, a tie to the level visited first
        const std::vector<st::Visit> tie = {motion(11, 5, 0, 60000, 0, 0, 0, 0), motion(12, 2, 1, 60000, 0, 0, 0, 0)};
        CHECK(st::home_turf(tie).any && st::home_turf(tie).id == 5 && st::home_turf(tie).millis == 60000);
        CHECK(st::home_turf({tie[0], tie[1], motion(13, 2, 1, 1, 0, 0, 0, 0)}).id == 2);
        // Nemesis: only levels with 10 minutes; most bails a minute; ties to the first visited; no bails, no nemesis
        const std::vector<st::Visit> levels = {motion(20, 1, 0, 9 * 60000, 0, 0, 0, 0, 90),     // 10 a minute, but 9 minutes: left out
                                               motion(21, 2, 0, 10 * 60000, 0, 0, 0, 0, 10),    // 1 a minute
                                               motion(22, 3, 0, 20 * 60000, 0, 0, 0, 0, 30)};   // 1.5 a minute
        CHECK(st::nemesis(levels).any && st::nemesis(levels).id == 3 && st::nemesis(levels).value == 30 && st::per_minute_text(30, 20 * 60000) == "1.5");
        CHECK(st::nemesis({levels[1], motion(23, 4, 0, 20 * 60000, 0, 0, 0, 0, 20)}).id == 2);   // 1 a minute both: the first
        CHECK(!st::nemesis({levels[0]}).any && st::nemesis({levels[0]}).need == "10 minutes on one level");
        CHECK(!st::nemesis({motion(24, 4, 0, 20 * 60000, 0, 0, 0, 0, 0)}).any && st::nemesis({motion(24, 4, 0, 20 * 60000, 0, 0, 0, 0, 0)}).need.find("a bail") == 0);
        CHECK(st::nemesis({motion(25, 6, 0, 6 * 60000, 0, 0, 0, 0, 1), motion(26, 6, 0, 4 * 60000, 0, 0, 0, 0, 1)}).id == 6);   // two visits make the 10 minutes
        // Signature Trick: most landed, merged without case, ties by name
        st::Visit tv = make(30, "2026-12-02 10:00:00", "free", 1, 0, 1000);
        tv.tricks = {{"kickflip", 3, 0}, {"Ollie", 4, 0}, {"KICKFLIP", 2, 0}};
        CHECK(st::signature_trick({tv}).any && st::signature_trick({tv}).name == "kickflip" && st::signature_trick({tv}).value == 5);
        tv.tricks = {{"ollie", 2, 0}, {"Heelflip", 2, 0}};
        CHECK(st::signature_trick({tv}).name == "Heelflip");
        // Main Skater: most time, the share of all, unknown skaters count in the whole and never win, ties to the first played
        const std::vector<st::Visit> skaters = {motion(40, 1, 3, 30000, 0, 0, 0, 0), motion(41, 1, -1, 50000, 0, 0, 0, 0), motion(42, 1, 7, 20000, 0, 0, 0, 0)};
        CHECK(st::main_skater(skaters).id == 3 && st::main_skater(skaters).value == 300);
        CHECK(st::main_skater({skaters[0], motion(43, 1, 7, 30000, 0, 0, 0, 0)}).id == 3 && st::main_skater({skaters[0], motion(43, 1, 7, 30000, 0, 0, 0, 0)}).value == 500);
        CHECK(!st::main_skater({skaters[1]}).any);

        // the fun facts: worked out from the totals, only those whose numbers exist
        st::Visit big = make(50, "2026-12-02 10:00:00", "free", 1, 0, 600000);
        big.counters = {{"dist", 300000}, {"air_ms", 420000}, {"bails", 10}, {"tricks", 100}, {"grind_dist", 40000}, {"lines_landed", 20}, {"perfect", 5},
                        {"switch", 10}};
        const std::vector<std::string> facts = st::fun_facts({big});
        const auto has = [&facts](const std::string& text) { return std::find(facts.begin(), facts.end(), text) != facts.end(); };
        CHECK(has("You have skated the Hangar end to end 11 times."));            // 300,000 / (86 x 291)
        CHECK(has("You have skated 1.0 km: 2 laps of a running track."));
        CHECK(has("Your air time is 7 min: 2 songs spent off the ground."));
        CHECK(has("You bail once every 60 s of skating.") && has("You land a trick every 6 s."));
        CHECK(has("Your grinds laid end to end: 137 m, longer than a football pitch (105 m)."));
        CHECK(has("25 % of your landings were Perfect.") && has("10 % of your tricks were done switch."));
        CHECK(facts.size() == 8);   // no gap found: no gap fact
        CHECK(st::fun_facts({old}).empty());   // time alone makes no fact
        st::Visit small = make(51, "2026-12-02 10:00:00", "free", 1, 0, 600000);
        small.counters = {{"bails", 1}};
        CHECK(st::fun_facts({small}).size() == 1 && st::fun_facts({small}).front() == "You bail once every 10 min of skating.");
        small.counters = {{"air_ms", 2 * 7200000 + 1}};
        CHECK(st::fun_facts({small}).front() == "Your air time is 4 h 0 min: 2 feature films.");
        CHECK(st::fun_facts({big}, st::Units::imperial)[1] == "You have skated 3,382 ft: 2 laps of a running track.");
    }

    // the Levels and Skaters pages (S8, S9)
    {
        const auto at = [&make](std::int64_t id, const char* date, int level, int skater, std::int64_t millis, std::int64_t bails, bool cheat = false) {
            st::Visit v = make(id, date, "single", level, skater, millis, cheat);
            v.counters = {{"bails", bails}, {"tricks", 10}, {"dist", 1000}, {"session", id / 10}};
            return v;
        };
        st::Visit one = at(10, "2026-11-30 10:00:00", 1, 1, 120000, 2);   // School II, once
        one.records = {{"top_speed", 2000, ""}, {"best_combo", 9000, "3 tricks"}, {"longest_line", 4, "a + b"}, {"goal", 41000, "3. Collect S-K-A-T-E"}};
        one.tricks = {{"kickflip", 5, 0}, {"[TABLE TRANSFER]", 2, 0}};
        st::Visit park = at(20, "2026-11-30 11:00:00", 13, 0, 60000, 9);  // the custom park
        st::Visit cheat = at(30, "2026-12-01 09:00:00", 1, 2, 300000, 4, true);
        cheat.records = {{"top_speed", 9999, ""}};
        const std::vector<st::Visit> vs = {one, park, cheat};
        // the cards: every level in order, the park only once visited; a level never visited has nothing
        const std::vector<st::Place> levels = st::level_places(vs);
        CHECK(levels.size() == 14 && levels[0].id == 0 && !levels[0].any() && levels[1].visits == 2 && levels[1].millis == 420000 && levels[1].bails == 6 &&
              levels[13].id == 13 && levels[13].bails == 9 && levels[1].has_dist && levels[1].dist == 2000);
        CHECK(st::level_places({one}).size() == 13 && st::visited_count(levels, true) == std::make_pair(1, 13));
        const std::vector<st::Place> skaters = st::skater_places(vs);
        CHECK(skaters.size() == 19 && skaters[1].visits == 1 && skaters[2].millis == 300000 && st::visited_count(skaters, false) == std::make_pair(3, 19));
        // a level's page works on its visits; a marked visit counts in the time and sets no record
        const std::vector<st::Visit> school = st::level_visits(vs, 1);
        CHECK(school.size() == 2 && st::skater_visits(vs, 0).size() == 1 && st::level_visits(vs, 5).empty());
        // a level card's biggest combo: its visits' best_combo in any mode; a marked visit sets none; none at all is -1
        st::Visit cheat_combo = at(40, "2026-12-01 10:00:00", 1, 2, 1000, 0, true);
        cheat_combo.records = {{"best_combo", 99999, ""}};
        st::Visit free_combo = at(50, "2026-12-01 11:00:00", 1, 2, 1000, 0);
        free_combo.records = {{"best_combo", 12000, ""}};
        CHECK(st::level_best_combo(vs, 1) == 9000 && st::level_best_combo(vs, 0) == -1 && st::level_best_combo(vs, 13) == -1);
        CHECK(st::level_best_combo({one, cheat_combo, free_combo}, 1) == 12000 && st::level_best_combo({cheat_combo}, 1) == -1);
        const auto records = st::record_list(school);   // best_combo is the Levels card's (level_best_combo): not a record
        CHECK(records.size() == 1 && records[0].first == "longest_line");   // top_speed is still in the file, no longer shown
        std::vector<st::Visit> dropped = school;
        dropped[0].records.push_back({"biggest_drop", 1455, ""});
        const auto with_drop = st::record_list(dropped);
        CHECK(with_drop.size() == 2 && with_drop[0].first == "biggest_drop" && st::counter_text("biggest_drop", 1455) == "5.0 m" &&
              st::key_label("biggest_drop") == "Biggest drop");
        // the average speed: the distance over the time skating of the visits that count distance (school's: 2,000 units over 420 s)
        CHECK(st::average_speed(school) == 5 && st::average_speed({}) == -1 && st::average_speed({at(1, "d", 0, 0, 1000, 0)}) == 1000);
        st::Visit no_dist = at(2, "d", 0, 0, 1000, 0);
        no_dist.counters.erase("dist");
        CHECK(st::average_speed({no_dist}) == -1);
        const auto pace = st::lifetime_rows({at(1, "d", 0, 0, 1000, 0)});
        CHECK(std::any_of(pace.begin(), pace.end(), [](const st::Row& r) { return r.label == "Average speed" && r.value == "12 km/h"; }));
        CHECK(!st::shown_record("top_speed") && !st::shown_record("best_combo") && !st::shown_record("gap") && !st::shown_record("goal") && st::shown_record("future"));
        CHECK(st::worst_day(school).any && st::worst_day(school).index == 1 && st::worst_day(school).value == 4 && st::marathon(school).index == 1);
        CHECK(!st::worst_day({at(1, "d", 0, 0, 1000, 0)}).any && !st::marathon({}).any);
        CHECK(st::worst_day({at(1, "d", 0, 0, 1000, 3), at(2, "d", 0, 0, 1000, 3)}).index == 0);   // a tie: the earlier
        const auto used = st::skaters_used(school);
        CHECK(used.size() == 2 && used[0].id == 2 && used[0].millis == 300000 && used[1].name == "Bob Burnquist");
        CHECK(st::levels_skated(vs).size() == 2 && st::levels_skated(vs)[0].id == 1);
        const auto grid = st::skater_level_grid(vs);
        CHECK(grid.size() == 3 && grid.at({1, 1}).visits == 1 && grid.at({2, 1}).millis == 300000 && grid.count({0, 1}) == 0);
        // gaps: a bracketed trick line is a gap, not a trick; with the S5 records
        CHECK(st::trick_counts({one}).size() == 1 && st::gaps_found({one}).size() == 1 && st::gaps_found({one})[0].name == "Table transfer" &&
              st::gaps_found({one})[0].times == 2 && st::gaps_found({one})[0].level == 1);
        CHECK(st::level_places({}).size() == 13 && !st::level_places({})[1].any() && st::skater_places({}).size() == 19);
    }
    // what a trick's name says
    {
        CHECK(!st::is_pick_trick("Boneless") && !st::is_pick_trick("BONELESS") && !st::is_pick_trick("No Comply") && st::is_pick_trick("Kickflip") &&
              !st::is_pick_trick("Nose Manual"));   // too core to the game to be a pick; manuals link the others
        CHECK(st::trick_kind("[TABLE TRANSFER]") == st::TrickKind::gap && st::trick_kind("BIG DROP") == st::TrickKind::bonus &&
              st::trick_kind("Kissed the Rail") == st::TrickKind::bonus && st::trick_kind("WALL RIDE") == st::TrickKind::wall && st::trick_kind("wallie") == st::TrickKind::wall);
        CHECK(st::trick_kind("nose manual") == st::TrickKind::manual && st::trick_kind("manual") == st::TrickKind::manual && st::trick_kind("BS Boardslide") == st::TrickKind::grind &&
              st::trick_kind("fs 50-50") == st::TrickKind::grind && st::trick_kind("bs smith") == st::TrickKind::grind && st::trick_kind("FS Overcrook") == st::TrickKind::grind &&
              st::trick_kind("bs 5-0") == st::TrickKind::grind);
        CHECK(st::trick_kind("kickflip") == st::TrickKind::air && st::trick_kind("fs shove it") == st::TrickKind::air && st::trick_kind("varial kickflip") == st::TrickKind::air &&
              st::trick_kind("NO COMPLY") == st::TrickKind::air && st::trick_kind("melon") == st::TrickKind::air && st::trick_kind("rock n roll") == st::TrickKind::lip &&
              st::trick_kind("{layback grind}") == st::TrickKind::grind && st::trick_kind("{the 900}") == st::TrickKind::air && st::trick_kind("fs 540") == st::TrickKind::air);
        CHECK(st::is_special_name("{layback grind}") && !st::is_special_name("layback grind") && st::shown_name("{layback grind}") == "layback grind" &&
              st::shown_name("[GYM RAIL 2 RAIL]") == "GYM RAIL 2 RAIL" && st::match_key("BS Boardslide") == "boardslide");
        CHECK(st::trick_case("360 FLIP") == "360 Flip" && st::trick_case("360 flip") == "360 Flip" && st::trick_case("fs 50-50") == "FS 50-50" &&
              st::trick_case("Kissed the Rail") == "Kissed the Rail" && st::trick_case("[TABLE TRANSFER]") == "[Table Transfer]" &&
              st::trick_case("{layback grind}") == "{Layback Grind}" && st::trick_case("varial kickflip + nose manual") == "Varial Kickflip + Nose Manual");
        // the catalog: words agree without case or marks; a word cut short with a full stop is the start of the landed one; a stance prefix either way
        CHECK(st::catalog_matches("front foot impos.", "front foot impossible") && st::catalog_matches("kickflip", "KICKFLIP") && !st::catalog_matches("kickflip", "kickflip to indy") &&
              st::catalog_matches("fs shove it", "FS SHOVE IT") && st::catalog_matches("layback grind", "{layback grind}") && st::catalog_matches("bluntslide", "BS Bluntslide") &&
              !st::catalog_matches("impos.", "front foot impossible") && !st::catalog_matches("", "x"));
        // (the second trick has no page: its group comes from its kind)
        const std::vector<st::CatalogTrick> catalog = {{"kickflip", "Kickflip", st::TrickKind::air, false, "Flip"},
                                                       {"front foot impos.", "Front Foot Impos.", st::TrickKind::air, false, ""},
                                                       {"bluntslide", "Bluntslide", st::TrickKind::grind, false, "Grind"}, {"manual", "Manual", st::TrickKind::manual, false, "Manual"},
                                                       {"layback grind", "Layback Grind", st::TrickKind::grind, true, "Grind"}, {"the 900", "The 900", st::TrickKind::air, true, "Grab"}};
        st::Visit tv = make(40, "2026-12-01 10:00:00", "free", 0, 0, 60000);
        tv.tricks = {{"KICKFLIP", 7, 2}, {"front foot impossible", 1, 0}, {"Kickflip", 3, 0}, {"{layback grind}", 2, 0}, {"BIG DROP", 9, 0}, {"pop shove it", 1, 0},
                     {"[TABLE TRANSFER]", 4, 0}, {"Ollie", 0, 0, 3, 1}};
        const std::vector<std::size_t> never = st::never_landed({tv}, catalog);
        CHECK(never == std::vector<std::size_t>({3}));   // the manual; the grind is not listed (grinds cannot be told honestly), a trick not in the catalog is not either
        CHECK(st::never_landed({tv}, catalog, true) == std::vector<std::size_t>({5}) && (st::catalog_reach({tv}, catalog) == std::pair<std::int64_t, std::int64_t>(2, 3)) &&
              (st::catalog_reach({tv}, catalog, true) == std::pair<std::int64_t, std::int64_t>(1, 2)) && st::never_landed({}, catalog).size() == 3);
        CHECK(st::vocabulary({tv}) == 4 && st::specials_landed({tv}).size() == 1 && st::specials_landed({tv})[0].landed == 2);   // kickflip, ffi, layback, pop shove it
        // the checklist: the catalog's tricks by page (the catalog's grinds left out for the 26 named by stance, the manuals left out), the grinds by name, case ignored
        st::Visit gv = tv;
        gv.tricks.push_back({"bs noseGRIND", 2, 0});
        gv.tricks.push_back({"BS Bluntslide", 1, 0});
        const auto groups = st::trick_checklist({gv}, catalog);
        CHECK(groups.size() == 3 && groups[0].title == "Flip" && groups[0].tricks.size() == 1 && groups[0].tricks[0].landed == 10 &&
              groups[1].title == "Air" && groups[1].tricks[0].label == "Front Foot Impos." && groups[1].got() == 1 && groups[2].title == "Grind" &&
              groups[2].tricks.size() == std::size(st::kGrindNames) && groups[2].got() == 2 && groups[2].tricks[4].label == "BS NoseGrind" && groups[2].tricks[4].landed == 2);
        const auto specials = st::special_checklist({gv}, catalog);
        CHECK(specials.size() == 2 && specials[0].label == "Layback Grind" && specials[0].landed == 2 && specials[1].landed == 0);
        const auto own = st::own_specials({gv}, catalog, 0, {"the 900", "LAYBACK GRIND", "no such special"});
        CHECK(own.size() == 2 && own[0].label == "The 900" && own[0].landed == 0 && own[1].landed == 2 && st::own_specials({gv}, catalog, 1, {"layback grind"})[0].landed == 0);
        st::Visit cheated = gv;   // landed with a cheat on: no chip lit
        cheated.cheat = true;
        CHECK(st::special_checklist({cheated}, catalog)[0].landed == 0 && st::trick_checklist({cheated}, catalog)[0].got() == 0 &&
              st::own_specials({cheated}, catalog, 0, {"layback grind"})[0].landed == 0 && st::special_checklist({gv, cheated}, catalog)[0].landed == 2);
        const st::TrickSplit split = st::trick_split({tv});
        CHECK(split.landed[static_cast<int>(st::TrickKind::air)] == 12 && split.landed[static_cast<int>(st::TrickKind::grind)] == 2 &&
              split.landed[static_cast<int>(st::TrickKind::bonus)] == 9 && split.landed[static_cast<int>(st::TrickKind::gap)] == 4 && split.specials == 2 && split.total() == 27);
        // the signature trick is never a bonus; the pony needs 20 landings and leaves bonuses out
        CHECK(st::signature_trick({tv}).name == "KICKFLIP" && st::signature_trick({tv}).value == 10);
        CHECK(!st::one_trick_pony({tv}).known && st::one_trick_pony({tv}).need == "20 tricks landed (14 so far)");
        tv.tricks.push_back({"heelflip", 10, 0});   // ties kickflip: by name, heelflip leads
        const st::Pony pony = st::one_trick_pony({tv});
        CHECK(pony.known && pony.trick == "heelflip" && pony.permille == 417 && pony.title == "One-Trick Pony");
        tv.tricks.push_back({"melon", 30, 0});   // 30 of 54: the top trick changes
        CHECK(st::one_trick_pony({tv}).trick == "melon" && st::one_trick_pony({tv}).permille == 556);
        tv.tricks = {{"a", 5, 0}, {"b", 5, 0}, {"c", 5, 0}, {"d", 5, 0}, {"e", 4, 0}, {"f", 4, 0}};
        CHECK(st::one_trick_pony({tv}).title == "Creature of Habit");   // 5 of 28: 179
        tv.tricks.push_back({"g", 10, 0});
        tv.tricks[6].landed = 4;
        tv.tricks.push_back({"h", 4, 0});
        CHECK(st::one_trick_pony({tv}).title == "Mixed Bag");   // 5 of 36: 139
        // a manual links the others: never the signature, the pony's trick, the kryptonite or the most attempted, and not in the pony's whole
        tv.tricks = {{"NOSE MANUAL", 50, 0, 6, 6}, {"manual", 40, 0}, {"kickflip", 15, 0, 6, 5}, {"melon", 10, 0}};
        CHECK(st::is_pick_trick("kickflip") && !st::is_pick_trick("nose manual") && !st::is_pick_trick("BIG DROP"));
        CHECK(st::signature_trick({tv}).name == "kickflip" && st::one_trick_pony({tv}).trick == "kickflip" && st::one_trick_pony({tv}).permille == 600 &&
              st::kryptonite({tv}).name == "kickflip" && st::most_attempted({tv}).name == "kickflip");
    }
    // records and history (S10): days across a month end and a year end, a visit just after midnight, timelines and ties
    {
        CHECK(st::days_from_civil(1970, 1, 1) == 0 && st::days_from_civil(2026, 12, 2) - st::days_from_civil(2026, 11, 30) == 2 &&
              st::days_from_civil(2027, 1, 1) - st::days_from_civil(2026, 12, 31) == 1 && st::days_from_civil(2024, 3, 1) - st::days_from_civil(2024, 2, 28) == 2);
        const std::int64_t d = st::days_from_civil(2026, 12, 2);
        CHECK(st::civil_from_days(d).year == 2026 && st::civil_from_days(d).month == 12 && st::civil_from_days(d).day == 2 && st::weekday(d) == 2 && st::weekday(0) == 3);
        CHECK(st::day_number("2026-12-02 00:00:05") == d && !st::day_number("nope") && !st::day_number("2026-13-01") && st::day_text(d) == "2 Dec 2026" &&
              st::hour_of("2026-12-02 00:00:05") == 0 && st::hour_of("2026-12-02 23:59:59") == 23 && st::hour_of("2026-12-02") == -1);
        const auto at = [&make](std::int64_t id, const char* date, std::int64_t millis, std::int64_t bails = 0) {
            st::Visit v = make(id, date, "free", 0, 0, millis);
            v.counters = {{"bails", bails}, {"session", id}};
            return v;
        };
        // a streak across a month end and a year end; the current one ends today or yesterday
        const std::vector<st::Visit> run = {at(1, "2026-12-30 20:00:00", 60000), at(2, "2026-12-31 23:59:00", 60000), at(3, "2027-01-01 00:01:00", 60000),
                                            at(4, "2027-01-03 10:00:00", 60000), at(5, "2026-11-30 10:00:00", 60000), at(6, "2026-12-01 10:00:00", 60000)};
        const std::int64_t jan3 = st::days_from_civil(2027, 1, 3);
        CHECK(st::streaks(run, jan3).longest == 3 && st::streaks(run, jan3).longest_end == st::days_from_civil(2027, 1, 1) && st::streaks(run, jan3).current == 1 &&
              st::streaks(run, jan3 + 1).current == 1 && st::streaks(run, jan3 + 2).current == 0 && st::streaks({}, jan3).longest == 0);
        CHECK(st::millis_per_day(run).size() == 6 && st::millis_per_day(run).at(st::days_from_civil(2027, 1, 1)) == 60000);   // just after midnight: the new day
        CHECK(st::streaks({at(1, "2026-12-02 10:00:00", 1000)}, d).current == 1 && st::streaks({at(1, "2026-12-02 10:00:00", 1000)}, d).longest == 1);
        // a record's timeline: each move, a tie does not move it, a marked visit never does; how long it has stood
        st::Visit r1 = at(10, "2026-11-01 10:00:00", 1000), r2 = at(11, "2026-11-05 10:00:00", 1000), r3 = at(12, "2026-11-09 10:00:00", 1000), r4 = at(13, "2026-11-10 10:00:00", 1000);
        r1.records = {{"top_speed", 2000, ""}};
        r2.records = {{"top_speed", 2000, ""}};   // a tie
        r3.records = {{"top_speed", 2100, ""}};
        r4.records = {{"top_speed", 2500, ""}};
        r4.cheat = true;
        const auto steps = st::record_timeline({r1, r2, r3, r4}, "top_speed");
        CHECK(steps.size() == 2 && steps[0].visit_id == 10 && steps[1].visit_id == 12 && steps[1].value == 2100 && st::record_timeline({r1}, "x").empty());
        CHECK(st::standing_days("2026-11-09 10:00:00", st::days_from_civil(2026, 11, 21)) == 12 && st::standing_text(12) == "held 12 days" &&
              st::standing_text(0) == "set today" && st::standing_text(1) == "held 1 day" && st::standing_days("bad", d) == 0);
        // when you play: the start's hour and weekday; the titles
        const st::WhenProfile when = st::when_profile(run);
        CHECK(when.by_hour[0] == 60000 && when.by_hour[23] == 60000 && when.total == 360000 && when.by_weekday[st::weekday(jan3)] == 60000);
        CHECK(!st::when_title(run).known && st::when_title(run).need.find("10 minutes") == 0);
        CHECK(st::when_title({at(1, "2026-12-02 23:00:00", 400000), at(2, "2026-12-02 01:00:00", 300000)}).title == "Night Owl");
        CHECK(st::when_title({at(1, "2026-12-02 07:00:00", 700000)}).title == "Early Bird");
        CHECK(st::when_title({at(1, "2026-12-02 12:00:00", 700000)}).title == "Lunch Break Legend" && st::when_title({at(1, "2026-12-02 19:00:00", 700000)}).title == "Prime Time");
        // 2026-12-05 and 06 are a Saturday and a Sunday: two thirds and three days played
        CHECK(st::when_title({at(1, "2026-12-05 19:00:00", 400000), at(2, "2026-12-06 19:00:00", 400000), at(3, "2026-12-02 19:00:00", 100000)}).title == "Weekend Warrior");
        CHECK(st::when_title({at(1, "2026-12-05 19:00:00", 400000), at(2, "2026-12-06 19:00:00", 400000)}).title == "Prime Time");   // two days: not yet
        // bails a minute by week, the trend over three weeks or more of five minutes
        const std::vector<st::Visit> weeks = {at(1, "2026-11-02 10:00:00", 600000, 30), at(2, "2026-11-09 10:00:00", 600000, 20), at(3, "2026-11-16 10:00:00", 300000, 5),
                                              at(4, "2026-11-22 23:00:00", 300000, 5)};   // a Sunday: the same week
        const auto rates = st::weekly_bails(weeks);
        CHECK(rates.size() == 3 && rates[2].bails == 10 && rates[2].millis == 600000 && rates[0].start == st::days_from_civil(2026, 11, 2) && st::weekday(rates[1].start) == 0);
        CHECK(st::bail_trend(rates).known && st::bail_trend(rates).title == "Improving" && st::bail_trend(rates).why == "from 3.0 to 1.0 bails per minute over 3 weeks");
        CHECK(!st::bail_trend(st::weekly_bails({weeks[0], weeks[1]})).known && !st::bail_trend({}).known);
        const std::vector<st::Visit> worse = {at(1, "2026-11-02 10:00:00", 600000, 10), at(2, "2026-11-09 10:00:00", 600000, 10), at(3, "2026-11-16 10:00:00", 600000, 30)};
        CHECK(st::bail_trend(st::weekly_bails(worse)).title == "Bailing more");
        // the sessions, newest first
        const auto rows = st::session_rows(run);
        CHECK(rows.size() == 5 && rows[0].key == 6 && rows[0].millis == 60000 && rows.back().key == 1 && st::session_rows({}).empty());
        CHECK(rows[3].key == 2 && rows[3].visits == std::vector<std::size_t>({1, 2}) && rows[3].millis == 120000);   // 23:59 and 00:01: one sitting across midnight
    }
    // bailed lines' tricks (S11): the trick lines' 6th and 7th columns; an S5 line of 5 columns still reads
    {
        st::Visit v = make(60, "2026-12-02 10:00:00", "free", 0, 0, 60000);
        v.tricks = {{"kickflip", 3, 1, 4, 2}, {"BS Boardslide", 0, 0, 6, 6}};
        const std::string text = st::header_text() + st::format_visit(v);
        CHECK(text.find("trick\t60\tkickflip\t3\t1\t4\t2\n") != std::string::npos && text.find("trick\t60\tBS Boardslide\t0\t0\t6\t6\n") != std::string::npos);
        st::File f = st::parse_text(text);
        CHECK(f.bad_lines == 0 && f.visits[0].tricks.size() == 2 && f.visits[0].tricks[0].bailed == 4 && f.visits[0].tricks[0].bailed_on == 2 && f.visits[0].tricks[1].bailed_on == 6);
        f = st::parse_text(st::header_text() + "visit\t1\td\tfree\t0\tHangar\t0\tTony Hawk\t0\t60\ntrick\t1\tollie\t5\t1\ntrick\t1\tnollie\t2\ntrick\t1\tx\t1\t0\t-1\t0\n");
        CHECK(f.visits[0].tricks.size() == 2 && f.visits[0].tricks[0].bailed == 0 && f.visits[0].tricks[1].switched == 0 && f.bad_lines == 1);
        const auto counts = st::trick_counts({v});
        CHECK(counts.size() == 2 && counts[0].name == "kickflip" && counts[0].attempts() == 7 && st::landing_rate(counts[0]) == 429 && st::landing_rate(counts[1]) == 0);
        CHECK(st::kryptonite({v}).any && st::kryptonite({v}).name == "BS Boardslide" && st::kryptonite({v}).value == 6 && st::most_attempted({v}).name == "kickflip");
        CHECK(!st::kryptonite({make(1, "d", "free", 0, 0, 1)}).any && st::kryptonite({make(1, "d", "free", 0, 0, 1)}).need == "5 bails on one trick");
        CHECK(st::has_bailed_tricks({v}) && !st::has_bailed_tricks({make(1, "d", "free", 0, 0, 1)}));
        // the signature trick still counts landings only: a trick with bails and no landing never wins
        CHECK(st::signature_trick({v}).name == "kickflip");
    }
    // career goals (S12): the fastest time to each, the times got and the different skaters, by level and number; a marked visit counts for nothing
    {
        st::Visit g1 = make(70, "2026-12-02 10:00:00", "career", 0, 0, 120000), g2 = make(71, "2026-12-02 10:05:00", "career", 0, 1, 120000),
                  g3 = make(72, "2026-12-02 10:10:00", "career", 0, 0, 120000, true), g4 = make(73, "2026-12-02 10:15:00", "career", 1, 0, 120000);
        g1.records = {{"goal", 41000, "3. Collect S-K-A-T-E"}, {"goal", 90000, "0. High Score - 10,000"}};
        g2.records = {{"goal", 35500, "3. Collect S-K-A-T-E"}};
        g3.records = {{"goal", 1000, "3. Collect S-K-A-T-E"}, {"goal", 2000, "5. Collect 5 Pilot Wings"}};
        g4.records = {{"goal", 60000, "Barrel Hunt"}};   // no number: kept, after the numbered ones
        const auto goals = st::goal_times({g1, g2, g3, g4});
        CHECK(goals.size() == 3 && goals[0].number == 0 && goals[0].words == "High Score - 10,000" && goals[0].skaters.size() == 1 && goals[1].number == 3 &&
              goals[1].best == 35500 && goals[1].times == 2 && goals[1].skater_name == "Bob Burnquist" && goals[1].skaters.size() == 2 &&
              goals[1].skaters[1] == "Bob Burnquist" && goals[2].level == 1 && goals[2].number == -1);
        st::Visit g5 = make(74, "2026-12-02 10:20:00", "career", 0, 1, 120000);   // the same skater again (a speed run): one more time, no more skaters
        g5.records = {{"goal", 50000, "3. Collect S-K-A-T-E"}};
        CHECK(st::goal_times({g1, g2, g5})[1].times == 3 && st::goal_times({g1, g2, g5})[1].skaters.size() == 2);
        CHECK(st::best_records({g1}).empty() && st::goal_times({}).empty());   // goals are not records
        // the level's whole list: ten rows, got by number (or by words when the record has none), the rest not got; a level with no goals has no list
        const auto hangar = st::goal_checklist({g1, g2, g3, g4}, 0);
        CHECK(hangar.size() == 10 && hangar[0].got && hangar[0].time.best == 90000 && hangar[3].got && hangar[3].time.best == 35500 && !hangar[4].got &&
              !hangar[5].got && !hangar[9].got && hangar[9].words == "100% Goals and Cash");
        const auto school = st::goal_checklist({g4}, 1);
        CHECK(school.size() == 10 && std::none_of(school.begin(), school.end(), [](const st::GoalRow& r) { return r.got; }));   // "Barrel Hunt" is the Hangar's
        g4.records = {{"goal", 60000, "wallride 5 bells"}};
        CHECK(st::goal_checklist({g4}, 1)[4].got && st::goal_checklist({g1}, 2).empty() && st::goal_checklist({g1}, 10).empty() && st::level_goals(6) != nullptr);
        // a skater's career: the goals got with that skater on the five goal levels and a gold at each of the three contests, 53 in all
        opentony::scores::Record silver, gold, other;
        silver.mode = gold.mode = other.mode = opentony::scores::Mode::Competition;
        silver.level = 2, silver.skater = 0, silver.medal = "silver";
        gold.level = 5, gold.skater = 0, gold.medal = "gold";
        other.level = 7, other.skater = 1, other.medal = "gold";   // another skater's
        const st::Career tony = st::skater_career({g1, g2, g3, g4}, 0, {silver, gold, other});
        CHECK(tony.total == 53 && tony.rows.size() == 8 && tony.rows[0].level == 0 && tony.rows[0].got == 2 && tony.rows[0].missing.size() == 8 &&
              tony.rows[1].level == 1 && tony.rows[1].got == 1 && tony.rows[2].contest && tony.rows[2].medal == "silver" && tony.rows[2].got == 0 &&
              tony.rows[5].level == 5 && tony.rows[5].got == 1 && tony.rows[7].level == 7 && tony.rows[7].medal.empty() && tony.got == 4);
        CHECK(st::skater_career({g1, g2}, 1, {other}).got == 2 && st::skater_career({}, 3, {}).got == 0);
        // a contest level's golds: every gold run there, and the different skaters with one; silver, another level and another mode count for nothing
        opentony::scores::Record again = gold, third = gold, single = gold;
        third.skater = 4;
        single.mode = opentony::scores::Mode::Single;
        const st::ContestGolds skate_street = st::contest_golds({silver, gold, other, again, third, single}, 5);
        CHECK((skate_street.golds == 3 && skate_street.skaters == std::vector<int>{0, 4}));
        CHECK(st::contest_golds({silver}, 2).golds == 0 && st::contest_golds({silver}, 2).skaters.empty() && st::contest_golds({other}, 7).golds == 1);
        CHECK(st::is_contest_level(2) && st::is_contest_level(5) && st::is_contest_level(7) && !st::is_contest_level(0) && !st::is_contest_level(8));
        // the roster: every character but the fourth created skater (16), which the game never offers: "5 / 19 skaters"
        CHECK(st::is_listed_skater(0) && st::is_listed_skater(13) && st::is_listed_skater(15) && !st::is_listed_skater(16) && st::is_listed_skater(19) &&
              !st::is_listed_skater(20) && !st::is_listed_skater(-1) && st::kSkaterCount == 19);
        CHECK(st::skater_count({0, 4, 4, 12, 16, 17, 19}) == 5 && st::skater_count_text(5) == "5 / 19 skaters" && st::skater_count_text(st::skater_count({})) == "0 / 19 skaters");
        CHECK(st::skater_places({}).size() == 19);
        CHECK(goals[1].skater_ids == std::vector<int>({0, 1}));
        // a level's completion: its gaps (any skater), each goal with each of the 19 skaters, a contest's gold with each; one item each
        st::Visit spidey = make(75, "2026-12-02 10:25:00", "career", 0, 19, 120000);   // a secret skater's goal counts as any other
        spidey.records = {{"goal", 1000, "4. Barrel Hunt"}, {"gap", 2, "[SOME GAP]"}};
        const st::Completion hangar_done = st::level_completion({g1, g2, g3, g4, spidey}, {}, 0);
        CHECK(hangar_done.goals_total == 190 && hangar_done.goals == 4 && hangar_done.gaps == 1 && hangar_done.gaps_total == st::level_gap_total(0) &&
              hangar_done.golds_total == 0 && hangar_done.total() == 190 + st::level_gap_total(0) && hangar_done.got() == 5);
        const st::Completion street = st::level_completion({}, {silver, gold, other, again, third, single}, 5);
        CHECK(street.golds == 2 && street.golds_total == 19 && street.goals_total == 0 && street.total() == 19 + st::level_gap_total(5));
        CHECK(st::level_completion({}, {}, 10).total() == 0);   // Downhill Jam: no goals, no gaps, no contest
        CHECK(st::percent_of(0, 10) == "0%" && st::percent_of(199, 200) == "99%" && st::percent_of(3, 3) == "100%" && st::percent_of(1, 0) == "-");
    }
    // a skater's points: the `points` counter of the visits with no cheat mark, in short past a million
    {
        st::Visit a = make(90, "d", "free", 0, 0, 1000), b = make(91, "d", "free", 1, 0, 1000), c = make(92, "d", "free", 1, 0, 1000, true);
        a.counters["points"] = 1500000;
        b.counters["points"] = 250;
        c.counters["points"] = 999999;   // a cheat's
        CHECK(st::total_points({a, b, c}) == 1500250 && st::total_points({}) == 0);
        CHECK(st::has_points({a}) && !st::has_points({make(93, "d", "free", 0, 0, 1000)}));
        CHECK(st::points_text(0) == "0" && st::points_text(999999) == "999,999" && st::points_text(1000000) == "1.0m" && st::points_text(1999999) == "1.9m" &&
              st::points_text(12345678) == "12.3m" && st::points_text(1200000000) == "1.2b" && st::points_text(25000000000LL) == "25.0b");
    }
    // a gap's name in sentence case: acronyms and the game's places and people kept, a new sentence after "!", not after "Co."
    CHECK(st::gap_case("[TC'S ROOF GAP]") == "TC's roof gap" && st::gap_case("[Table Transfer]") == "Table transfer" &&
          st::gap_case("[VB! HUGE TRANSFER!!!]") == "VB! Huge transfer!!!" && st::gap_case("[BUUURP!  NOW GO SKATE.]") == "Buuurp! Now go skate." &&
          st::gap_case("[TELEPHONE CO. GAP]") == "Telephone Co. gap" && st::gap_case("[SURFIN U.S.A.]") == "Surfin U.S.A." &&
          st::gap_case("[GUTTER 2 SAN DIEGUITO ROOF]") == "Gutter 2 San Dieguito roof" && st::gap_case("['ROUND THE HORN!!!]") == "'Round the horn!!!" &&
          st::gap_case("[JOEY'S SCULPTURE]") == "Joey's sculpture" && st::gap_case("[HP TO BOWL]") == "HP to bowl" && st::gap_case("[]").empty());
    // where you skate and bail (S13): the lines, checkpoints, the heat map and the hotspot
    {
        st::Visit v = make(80, "2026-12-02 10:00:00", "free", 0, 0, 60000);
        v.cell_size = 582;
        v.cells = {{0, 0, 1500}, {-1, 3, 200}};
        v.bail_spots = {{100, 200, 'r'}, {-700, 1800, 'a'}};
        const std::string text = st::header_text() + st::format_visit(v);
        CHECK(text.find("cells\t80\t582\t0,0,1500\t-1,3,200\n") != std::string::npos && text.find("bails\t80\t100,200,r\t-700,1800,a\n") != std::string::npos);
        st::File f = st::parse_text(text);
        CHECK(f.bad_lines == 0 && f.visits[0].cell_size == 582 && f.visits[0].cells.size() == 2 && f.visits[0].cells[1].cz == 3 && f.visits[0].bail_spots.size() == 2 &&
              f.visits[0].bail_spots[1].doing == 'a');
        // a later checkpoint without places keeps them; a later places line replaces them; a column that cannot be read is left out
        st::Visit later = v;
        later.millis = 90000;
        later.cells.clear();
        later.bail_spots.clear();
        f = st::parse_text(text + st::format_visit(later));
        CHECK(f.visits.size() == 1 && f.visits[0].millis == 90000 && f.visits[0].cells.size() == 2 && f.visits[0].bail_spots.size() == 2);
        f = st::parse_text(text + st::format_visit(later) + "cells\t80\t582\t5,5,100\tjunk\t1,2\nbails\t80\t1,2,g\n");
        CHECK(f.visits[0].cells.size() == 1 && f.visits[0].cells[0].cx == 5 && f.visits[0].bail_spots.size() == 1 && f.bad_lines == 0);
        CHECK(st::parse_text(st::header_text() + "cells\t99\t582\t1,1,1\n").bad_lines == 1 && st::parse_text(text + "cells\t80\t0\t1,1,1\n").bad_lines == 1);
        // the heat map sums the cells of the level's visits; the hotspot needs three bails in a cell
        st::Visit w = v;
        w.id = 81;
        w.cells = {{0, 0, 500}};
        w.bail_spots = {{10, 20, 'r'}, {300, 300, 'g'}, {-700, 1800, 'a'}};
        const st::Heat heat = st::heat_map({v, w});
        CHECK(heat.cell_size == 582 && heat.cells.size() == 2 && heat.cells.at({0, 0}) == 2000 && heat.max_millis == 2000 && heat.bails.size() == 5 && heat.min_cx == -2 &&
              heat.max_cz == 3 && heat.min_cz == 0);
        const st::Hotspot hot = st::bail_hotspot(heat);
        CHECK(hot.any && hot.cx == 0 && hot.cz == 0 && hot.bails == 3 && hot.doing == 'r' && !st::bail_hotspot(st::heat_map({v})).any && !st::heat_map({}).any());
        // the hotspot is a patch of three by three cells: bails in neighbouring cells count together, the busiest patch wins
        st::Visit p = v;
        p.id = 82;
        p.bail_spots = {{10, 10, 'a'}, {600, 10, 'a'}, {10, 600, 'g'}, {5000, 5000, 'r'}, {5010, 5010, 'r'}};
        const st::Hotspot patch = st::bail_hotspot(st::heat_map({p}));
        CHECK(patch.any && patch.bails == 3 && patch.doing == 'a' && (patch.cx == 0 || patch.cx == 1) && (patch.cz == 0 || patch.cz == 1));
        p.bail_spots = {{10, 10, 'a'}, {1800, 10, 'a'}, {10, 1800, 'g'}};   // three cells apart: no patch holds three
        CHECK(!st::bail_hotspot(st::heat_map({p})).any);
        CHECK(st::cell_of(581, 582) == 0 && st::cell_of(582, 582) == 1 && st::cell_of(-1, 582) == -1 && st::cell_of(-582, 582) == -1 && st::cell_of(-583, 582) == -2);
    }

    // the variable: always the file (not a setting), no file given leaves it empty
    const auto value = [](const std::vector<std::pair<std::string, std::string>>& env, const char* name) {
        for (const auto& [key, text] : env) {
            if (key == name) {
                return text;
            }
        }
        return std::string("<absent>");
    };
    CHECK(value(launch_environment(default_settings(), "", 0, "", "", "", "", "", "C:\\Games\\THPS2\\Saves\\stats.tsv"), "OT_STATS_FILE") == "C:\\Games\\THPS2\\Saves\\stats.tsv");
    CHECK(value(launch_environment(default_settings(), ""), "OT_STATS_FILE").empty());
    IniFile ini;
    write_settings(ini, default_settings());
    CHECK(ini.get_string("Game", "Stats", "absent") == "absent");   // no key: recording is not a setting
    CHECK(opentony::layout::Layout{"C:/THPS2"}.stats() == fs::path("C:/THPS2") / "Saves" / "stats.tsv");
}

// The score file (src/launcher/scores.hpp, high scores plan H3): format, append, read, the board's views and OT_SCORES_FILE
void test_scores(const fs::path& scratch) {
    namespace sc = opentony::scores;
    // the file's names are the launcher's lists, and table 13 is the park editor's
    CHECK(sc::kLevelNames.size() == kLevelNames.size() + 1 && std::string(sc::kLevelNames[13]) == "Custom park");
    for (std::size_t k = 0; k < kLevelNames.size(); ++k) {
        CHECK(std::string(sc::kLevelNames[k]) == kLevelNames[k]);
    }
    CHECK(sc::kSkaterNames.size() == kSkaterNames.size());
    for (std::size_t k = 0; k < kSkaterNames.size(); ++k) {
        CHECK(std::string(sc::kSkaterNames[k]) == kSkaterNames[k]);
    }

    // a line, and back
    sc::Record r = sc::make_record(sc::Mode::Single, 12, 0, "A C", 48210, 0);
    r.date = "2026-11-15 21:04:33";
    CHECK(r.level_name == "Warehouse" && r.skater_name == "Tony Hawk");
    CHECK(sc::format_line(r) == "2026-11-15 21:04:33\tsingle\t12\tWarehouse\t0\tTony Hawk\tA C\t48210");
    const auto back = sc::parse_line(sc::format_line(r));
    CHECK(back && back->date == r.date && back->mode == sc::Mode::Single && back->level == 12 && back->skater == 0 && back->initials == "A C" && back->score == 48210);
    CHECK(sc::parse_line(sc::format_line(r) + "\r"));   // a line end an editor made
    sc::Record tabbed = r;
    tabbed.skater_name = "Tab\tName";
    CHECK(sc::format_line(tabbed).find("Tab Name") != std::string::npos);   // a field never holds a separator
    CHECK(sc::make_record(sc::Mode::Career, 13, 99, "AFC", 1, 0).level_name == "Custom park" &&
          sc::make_record(sc::Mode::Career, 13, 99, "AFC", 1, 0).skater_name == "Unknown skater");
    const sc::Record now = sc::make_record(sc::Mode::Career, 0, 1, "AFC", 1, std::time(nullptr));
    CHECK(now.date.size() == 19 && now.date[4] == '-' && now.date[10] == ' ' && now.date[13] == ':');
    // bad lines: no such mode, level out of range, not a number, too few columns
    CHECK(!sc::parse_line("2026-11-15 21:04:33\tfree\t12\tWarehouse\t0\tTony Hawk\tAFC\t1"));
    CHECK(!sc::parse_line("2026-11-15 21:04:33\tsingle\t14\tWarehouse\t0\tTony Hawk\tAFC\t1"));
    CHECK(!sc::parse_line("2026-11-15 21:04:33\tsingle\t12\tWarehouse\t0\tTony Hawk\tAFC\t12a"));
    CHECK(!sc::parse_line("2026-11-15 21:04:33\tsingle\t12"));
    CHECK(!sc::parse_line(""));

    // a new file: the header lines, then one line a run; appending keeps every earlier line
    const fs::path file = scratch / "Saves" / sc::kFileName;
    fs::create_directories(file.parent_path());
    CHECK(sc::load(file).missing);
    const auto run = [](sc::Mode mode, int level, const char* initials, std::int64_t score, const char* date) {
        sc::Record x = sc::make_record(mode, level, 3, initials, score, 0);
        x.date = date;
        return x;
    };
    CHECK(sc::append(file, run(sc::Mode::Single, 12, "AFC", 1000, "2026-11-15 10:00:00")));
    CHECK(sc::append(file, run(sc::Mode::Career, 12, "AFC", 3000, "2026-11-15 10:05:00")));
    {
        std::ifstream in(file, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(text.rfind(sc::header_text(), 0) == 0);
        CHECK(text.find("# THPSource2 scores v1\ndate\tmode\tlevel\tlevel_name\tskater\tskater_name\tinitials\tscore\ttime_ms\tjudged\tmedal\ttricks\n") == 0);
        CHECK(std::count(text.begin(), text.end(), '\n') == 4);
    }
    // a bad line in the middle (the player's edit, with no line end) is skipped and counted, the next append starts a line of its own
    { std::ofstream(file, std::ios::binary | std::ios::app) << "not a run"; }
    CHECK(sc::append(file, run(sc::Mode::Single, 12, "BOB", 3000, "2026-11-15 10:10:00")));
    CHECK(sc::append(file, run(sc::Mode::Single, 1, "AFC", 500, "2026-11-15 10:15:00")));
    CHECK(sc::append(file, run(sc::Mode::Single, 12, "AFC", 2000, "2026-11-15 10:20:00")));
    sc::File loaded = sc::load(file);
    CHECK(!loaded.missing && loaded.bad_lines == 1 && loaded.records.size() == 5);
    CHECK(loaded.records.size() == 5 && loaded.records[2].initials == "BOB" && loaded.records[2].order == 2);

    // the views: best of a level (ties: the earlier run first), by mode, best per level, recent
    const auto top = sc::best(loaded.records, 12, std::nullopt, 10);
    CHECK(top.size() == 4 && top[0].score == 3000 && top[0].mode == sc::Mode::Career && top[1].initials == "BOB" && top[2].score == 2000 && top[3].score == 1000);
    CHECK(sc::best(loaded.records, 12, std::nullopt, 2).size() == 2);
    const auto single = sc::best(loaded.records, 12, sc::Mode::Single, 10);
    CHECK(single.size() == 3 && single[0].initials == "BOB");
    CHECK(sc::best(loaded.records, 12, sc::Mode::Career, 10).size() == 1);
    CHECK(sc::best(loaded.records, 5, std::nullopt, 10).empty());
    const auto per_level = sc::best_per_level(loaded.records, std::nullopt);
    CHECK(per_level.size() == 2 && per_level[0].level == 1 && per_level[1].level == 12 && per_level[1].score == 3000);
    const auto latest = sc::recent(loaded.records, std::nullopt, 3);
    CHECK(latest.size() == 3 && latest[0].date == "2026-11-15 10:20:00" && latest[2].initials == "BOB");
    CHECK(sc::recent(loaded.records, sc::Mode::Career, 20).size() == 1);
    // the new high scores: the session's runs that are now the best of their level (the five runs above: level 12 best is run 1, level 1's run 3)
    CHECK(sc::new_bests(loaded.records, 5).empty());   // a session that added nothing
    CHECK(sc::new_bests(loaded.records, 4).empty());   // 2000 on level 12 is not the best
    {
        const auto fresh = sc::new_bests(loaded.records, 3);   // runs 3 (level 1, its only run) and 4 (level 12, not its best): one new high score
        CHECK(fresh.size() == 1 && fresh[0].level == 1 && fresh[0].score == 500);
        const auto both = sc::new_bests(loaded.records, 0);
        CHECK(both.size() == 2 && both[0].level == 1 && both[1].level == 12 && both[1].score == 3000);
        std::vector<sc::Record> tied = loaded.records;
        sc::Record tie = run(sc::Mode::Single, 12, "ZED", 3000, "2026-11-15 10:30:00");
        tie.order = tied.size();
        tied.push_back(tie);
        CHECK(sc::new_bests(tied, 5).empty());   // a tie goes to the earlier run
    }

    // every run of the session that just ended, record or not, and where each stands on its level (the "Run recorded" callout and the page's This session list)
    {
        const auto session = sc::session_runs(loaded.records, 3);
        CHECK(session.size() == 2 && session[0].level == 1 && session[1].level == 12 && session[1].score == 2000);
        CHECK(sc::session_runs(loaded.records, 5).empty());
        const sc::Placing only = sc::placing(loaded.records, session[0]);   // level 1's only run
        CHECK(only.rank == 1 && only.of == 1);
        const sc::Placing third = sc::placing(loaded.records, session[1]);   // 3000, 3000, then 2000, then 1000
        CHECK(third.rank == 3 && third.of == 4);
        CHECK(sc::board_of(session[1]) == sc::Board::Scores);
    }

    // an empty file gets the header lines too; columns the reader does not know are passed by, and a reordered column line is read by name
    const fs::path empty = scratch / "empty.tsv";
    { std::ofstream touch(empty, std::ios::binary); }
    CHECK(sc::load(empty).records.empty() && !sc::load(empty).missing && sc::load(empty).bad_lines == 0);
    CHECK(sc::append(empty, run(sc::Mode::Career, 0, "AFC", 7, "2026-11-15 11:00:00")));
    CHECK(sc::load(empty).records.size() == 1);
    const sc::File later = sc::parse_text(
        "# THPSource2 scores v2\r\nscore\tcombo\tmode\tlevel\tinitials\tdate\r\n120\t9\tcareer\t3\tZZ \t2027-01-01 00:00:00\r\n\r\n# a remark\r\n77\t1\tsingle\t13\tQQQ\t\r\n");
    CHECK(later.bad_lines == 0 && later.records.size() == 2);
    CHECK(later.records.size() == 2 && later.records[0].score == 120 && later.records[0].level == 3 && later.records[0].initials == "ZZ " &&
          later.records[0].level_name == "New York City" && later.records[0].skater == -1 && later.records[1].level_name == "Custom park");
    // v1's order without a column line, and extra columns at the end
    const sc::File bare = sc::parse_text("2026-11-15 21:04:33\tsingle\t12\tWarehouse\t0\tTony Hawk\tAFC\t48210\textra\n");
    CHECK(bare.records.size() == 1 && bare.records[0].score == 48210);
    CHECK(sc::thousands(48210) == "48,210" && sc::thousands(999) == "999" && sc::thousands(1234567) == "1,234,567" && sc::thousands(0) == "0");

    // the speed runs and the competitions: their lines, an old file's column line given the new columns once, and their boards
    {
        sc::Record speed = sc::make_record(sc::Mode::SpeedRun, 0, 0, "AFC", 912400, 0);
        speed.date = "2026-11-20 18:02:10";
        speed.time_ms = 245320;
        CHECK(sc::format_line(speed) == "2026-11-20 18:02:10\tspeedrun\t0\tHangar\t0\tTony Hawk\tAFC\t912400\t245320\t\t");
        const auto speed_back = sc::parse_line(sc::format_line(speed));
        CHECK(speed_back && speed_back->mode == sc::Mode::SpeedRun && speed_back->time_ms == 245320 && speed_back->judged == -1);
        CHECK(!sc::parse_line("2026-11-20 18:02:10\tspeedrun\t0\tHangar\t0\tTony Hawk\tAFC\t912400"));   // a speed run without its time
        sc::Record comp = sc::make_record(sc::Mode::Competition, 3, 0, "AFC", 151230, 0);
        comp.judged = 1786;
        comp.medal = "gold";
        const auto comp_back = sc::parse_line(sc::format_line(comp));
        CHECK(comp_back && comp_back->mode == sc::Mode::Competition && comp_back->judged == 1786 && comp_back->medal == "gold" && comp_back->score == 151230);
        CHECK(sc::run_time(245320) == "4:05.32" && sc::run_time(59999) == "0:59.99" && sc::run_time(3600000) == "60:00.00" && sc::judged_text(1786) == "178.6");

        const fs::path old = scratch / "old.tsv";
        { std::ofstream(old, std::ios::binary) << "# THPSource2 scores v1\ndate\tmode\tlevel\tlevel_name\tskater\tskater_name\tinitials\tscore\n"
                                                  "2026-11-15 21:04:33\tsingle\t0\tHangar\t0\tTony Hawk\tAFC\t48210\n"; }
        CHECK(sc::append(old, run(sc::Mode::Career, 0, "AFC", 9000, "2026-11-20 10:00:00")));   // a score run: no new column line
        speed.time_ms = 300000;
        CHECK(sc::append(old, speed));
        speed.time_ms = 200000;
        CHECK(sc::append(old, speed));
        sc::Record cash = speed;
        cash.mode = sc::Mode::SpeedRunCash;
        cash.time_ms = 400000;
        CHECK(sc::append(old, cash));
        CHECK(sc::append(old, comp));
        comp.judged = 1500;
        comp.score = 999999;
        comp.medal = "none";
        CHECK(sc::append(old, comp));
        std::ifstream in(old, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::size_t lines = 0;
        for (std::size_t at = text.find("date\tmode"); at != std::string::npos; at = text.find("date\tmode", at + 1)) {
            ++lines;
        }
        CHECK(lines == 2);   // the old column line, and the new one once
        const sc::File both = sc::load(old);
        CHECK(both.bad_lines == 0 && both.records.size() == 7);
        const auto fastest = sc::best(both.records, 0, sc::Board::SpeedRuns, 10);
        CHECK(fastest.size() == 2 && fastest[0].time_ms == 200000 && fastest[1].time_ms == 300000);
        CHECK(sc::best(both.records, 0, sc::Board::SpeedRunsCash, 10).size() == 1);
        const auto judged = sc::best(both.records, 3, sc::Board::Competitions, 10);
        CHECK(judged.size() == 2 && judged[0].judged == 1786 && judged[1].judged == 1500);   // by the total, not the trick score
        // the score board: the career and single runs only, never a speed run or a competition's heat
        const auto scored = sc::best(both.records, 0, std::nullopt, 10);
        CHECK(scored.size() == 2 && scored[0].score == 48210);
        CHECK(sc::best(both.records, 3, sc::Board::Scores, 10).empty());
        CHECK(sc::recent(both.records, std::nullopt, 20).size() == 2 && sc::recent(both.records, sc::Board::SpeedRuns, 20).size() == 2);
    }

    // the combos: a visit's biggest (any mode), by points, the trick count shown; an old file's column line given the tricks column once
    {
        sc::Record combo = sc::make_record(sc::Mode::Combo, 12, 0, "AFC", 24560, 0);
        combo.date = "2026-12-01 20:11:05";
        combo.tricks = 7;
        CHECK(sc::format_line(combo) == "2026-12-01 20:11:05\tcombo\t12\tWarehouse\t0\tTony Hawk\tAFC\t24560\t\t\t\t7");
        const auto combo_back = sc::parse_line(sc::format_line(combo));
        CHECK(combo_back && combo_back->mode == sc::Mode::Combo && combo_back->score == 24560 && combo_back->tricks == 7 && combo_back->time_ms == -1);
        const auto no_count = sc::parse_line("2026-12-01 20:11:05\tcombo\t12\tWarehouse\t0\tTony Hawk\tAFC\t900");   // shown as "-", still a combo
        CHECK(no_count && no_count->mode == sc::Mode::Combo && no_count->tricks == -1);
        CHECK(sc::board_of(combo) == sc::Board::Combos && !sc::on_score_board(combo));

        const fs::path old = scratch / "old_combo.tsv";
        { std::ofstream(old, std::ios::binary) << "# THPSource2 scores v1\ndate\tmode\tlevel\tlevel_name\tskater\tskater_name\tinitials\tscore\ttime_ms\tjudged\tmedal\n"
                                                  "2026-11-15 21:04:33\tsingle\t12\tWarehouse\t0\tTony Hawk\tAFC\t48210\n"; }
        CHECK(sc::append(old, combo));
        combo.score = 31000;
        combo.tricks = 9;
        CHECK(sc::append(old, combo));
        combo.level = 0;
        combo.level_name = "Hangar";
        combo.score = 5000;
        combo.tricks = 3;
        CHECK(sc::append(old, combo));
        std::ifstream in(old, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::size_t lines = 0;
        for (std::size_t at = text.find("date\tmode"); at != std::string::npos; at = text.find("date\tmode", at + 1)) {
            ++lines;
        }
        CHECK(lines == 2);   // the old column line, and the new one once
        const sc::File file = sc::load(old);
        CHECK(file.bad_lines == 0 && file.records.size() == 4);
        const auto biggest = sc::best(file.records, 12, sc::Board::Combos, 10);
        CHECK(biggest.size() == 2 && biggest[0].score == 31000 && biggest[0].tricks == 9 && biggest[1].score == 24560 && biggest[1].tricks == 7);
        CHECK(sc::best(file.records, 12, sc::Board::Scores, 10).size() == 1);   // a combo is not a run's score
        const auto per_level = sc::best_per_level(file.records, sc::Board::Combos);
        CHECK(per_level.size() == 2 && per_level[0].level == 0 && per_level[1].score == 31000);
        // the new bests of the session from the second combo on: Warehouse's 31,000 and Hangar's first
        const auto fresh = sc::new_bests(file.records, 2);
        CHECK(fresh.size() == 2 && fresh[0].mode == sc::Mode::Combo && fresh[0].level == 0 && fresh[1].score == 31000);
        const sc::Placing second = sc::placing(file.records, file.records[1]);
        CHECK(second.rank == 2 && second.of == 2);
    }

    // the launcher passes the file's place on, and an empty one records nothing
    const auto value = [](const std::vector<std::pair<std::string, std::string>>& env, const char* name) {
        for (const auto& [key, text] : env) {
            if (key == name) {
                return text;
            }
        }
        return std::string("<absent>");
    };
    CHECK(value(launch_environment(default_settings(), "", 0, "", "C:\\Games\\THPS2\\Saves\\highscores.tsv"), "OT_SCORES_FILE") == "C:\\Games\\THPS2\\Saves\\highscores.tsv");
    CHECK(value(launch_environment(default_settings(), ""), "OT_SCORES_FILE").empty());
    // the game's tables from the file: always, whenever there is a file (no setting); an old file's ScoresInGame=0 is ignored
    CHECK(value(launch_environment(default_settings(), "", 0, "", "C:\\x\\highscores.tsv"), "OT_SCORES_IN_GAME") == "1");
    CHECK(value(launch_environment(default_settings(), ""), "OT_SCORES_IN_GAME").empty());
    IniFile old_ini;
    old_ini.set("Game", "ScoresInGame", "0");
    CHECK(value(launch_environment(read_settings(old_ini), "", 0, "", "C:\\x\\highscores.tsv"), "OT_SCORES_IN_GAME") == "1");

    // Upscaled textures (texture-upscaling T5): off by default; the folder only when ticked, a set exists and texture detail is on; round trip; presets
    Settings up = default_settings();
    CHECK(!up.upscaled_textures);
    CHECK(value(launch_environment(up, "", 0, "", "", "C:\\x\\Data\\Upscaled"), "OT_TEXTURE_PACK").empty());
    up.upscaled_textures = true;
    up.texture_filter = 1;
    up.anisotropy = 16;
    CHECK(value(launch_environment(up, "", 0, "", "", "C:\\x\\Data\\Upscaled"), "OT_TEXTURE_PACK") == "C:\\x\\Data\\Upscaled");
    CHECK(value(launch_environment(up, "", 0, "", "", ""), "OT_TEXTURE_PACK").empty());   // no set
    Settings no_detail = up;
    no_detail.anisotropy = 0;
    CHECK(value(launch_environment(no_detail, "", 0, "", "", "C:\\x\\Data\\Upscaled"), "OT_TEXTURE_PACK").empty());
    Settings sharp = up;
    sharp.texture_filter = 0;
    CHECK(!upscaled_textures_usable(sharp) && upscaled_textures_usable(up));
    IniFile up_ini;
    write_settings(up_ini, up);
    CHECK(read_settings(up_ini).upscaled_textures && up_ini.get_string("Graphics", "UpscaledTextures") == "1");
    Settings preset = up;
    apply_preset(preset, 0, true);
    CHECK(preset.upscaled_textures && preset_of(preset, true) == 0 && preset_of(preset, false) == -1);   // Enhanced uses the set once it has been made
    apply_preset(preset, 0, false);
    CHECK(!preset.upscaled_textures && preset_of(preset, false) == 0);
    apply_preset(preset, 1);
    CHECK(!preset.upscaled_textures);
    preset.upscaled_textures = true;
    apply_preset(preset, 2);
    CHECK(!preset.upscaled_textures);
    // True-colour textures (graphics-2 G5): on by default, used with the PC textures only, after the upscaled folder in the pack; round trip; Enhanced on, the originals off
    Settings tc = default_settings();
    CHECK(tc.true_colour && true_colour_usable(tc));
    CHECK(value(launch_environment(tc, "", 0, "", "", "", "C:\\x\\Data\\TrueColour"), "OT_TEXTURE_PACK") == "C:\\x\\Data\\TrueColour");
    CHECK(value(launch_environment(tc, "", 0, "", "", "", ""), "OT_TEXTURE_PACK").empty());
    Settings tc_up = up;
    tc_up.true_colour = true;
    CHECK(value(launch_environment(tc_up, "", 0, "", "", "C:\\x\\Data\\Upscaled", "C:\\x\\Data\\TrueColour"), "OT_TEXTURE_PACK") == "C:\\x\\Data\\Upscaled|C:\\x\\Data\\TrueColour");
    tc_up.upscaled_textures = false;
    CHECK(value(launch_environment(tc_up, "", 0, "", "", "C:\\x\\Data\\Upscaled", "C:\\x\\Data\\TrueColour"), "OT_TEXTURE_PACK") == "C:\\x\\Data\\TrueColour");
    tc.use_psx_textures = true;
    CHECK(!true_colour_usable(tc) && value(launch_environment(tc, "", 0, "", "", "", "C:\\x\\Data\\TrueColour"), "OT_TEXTURE_PACK").empty());
    tc.use_psx_textures = false;
    tc.true_colour = false;
    IniFile tc_ini;
    write_settings(tc_ini, tc);
    CHECK(!read_settings(tc_ini).true_colour && tc_ini.get_string("Graphics", "TrueColour") == "0");
    IniFile no_key;
    CHECK(read_settings(no_key).true_colour);   // a file without the key gets the default
    apply_preset(tc, 0);
    CHECK(tc.true_colour && preset_of(tc) == 0);
    apply_preset(tc, 1);
    CHECK(!tc.true_colour);
    tc.true_colour = true;
    apply_preset(tc, 2);
    CHECK(!tc.true_colour);
    // ambient occlusion (graphics-2 G8): High by default and in Enhanced, off in the originals, three values, round trip, clamped, its own environment variable
    Settings ao = default_settings();
    CHECK(ao.ambient_occlusion == 2 && value(launch_environment(ao, "", 0, "", "", "", ""), "OT_AMBIENT_OCCLUSION") == "high");
    ao.ambient_occlusion = 2;
    CHECK(value(launch_environment(ao, "", 0, "", "", "", ""), "OT_AMBIENT_OCCLUSION") == "high");
    ao.ambient_occlusion = 1;
    CHECK(value(launch_environment(ao, "", 0, "", "", "", ""), "OT_AMBIENT_OCCLUSION") == "low");
    IniFile ao_ini;
    write_settings(ao_ini, ao);
    CHECK(read_settings(ao_ini).ambient_occlusion == 1 && ao_ini.get_string("Graphics", "AmbientOcclusion") == "1");
    CHECK(read_settings(IniFile::parse("[Launcher]\nSettingsVersion=2\n[Graphics]\nAmbientOcclusion=9\n")).ambient_occlusion == 2);
    CHECK(read_settings(IniFile{}).ambient_occlusion == 2 && read_settings(IniFile::parse("[Launcher]\nSettingsVersion=2\n")).ambient_occlusion == 0);   // a new file is Enhanced; an older launcher file keeps off
    for (int preset = 0; preset < 3; ++preset) {
        ao.ambient_occlusion = 1;
        apply_preset(ao, preset);
        CHECK(ao.ambient_occlusion == (preset == 0 ? 2 : 0));
    }
    apply_preset(ao, 0);
    ao.ambient_occlusion = 0;
    CHECK(preset_of(ao) == -1 && preset_of(default_settings()) == 0);   // part of a preset's match
    // the presets' display and gameplay options, the custom presets' file, and the light theme
    {
        Settings d = default_settings();
        CHECK(preset_of(d) == 0);
        apply_preset(d, 1);
        CHECK(d.aspect == 1 && !d.fov_adjust && !d.hud_anchor && d.hud_size == 100 && !d.grind_meter && !d.music_now_playing && d.frame_rate == 30 && preset_of(d) == 1);
        CHECK(!d.camera_stick && d.autokick == 2 && d.vibration == 2 && !d.play_movies && !d.psx_colour && d.fog_distance == 150 && d.internal_resolution == 1);
        apply_preset(d, 2);
        CHECK(d.aspect == 1 && !d.grind_meter && d.frame_rate == 30 && preset_of(d) == 2);
        CHECK(!d.camera_stick && d.scaling == 3 && d.psx_dither && d.internal_resolution == 0 && d.use_psx_textures && d.texture_filter == 0);
        apply_preset(d, 0);
        CHECK(d.aspect == 0 && d.fov_adjust && d.hud_anchor && d.hud_size == 0 && d.frame_rate == 60 && d.music_now_playing && !d.grind_meter && preset_of(d) == 0);
        CHECK(d.camera_stick && d.autokick == 1 && !d.play_movies);
        d.frame_rate = 120;
        CHECK(preset_of(d) == -1);   // the frame rate is part of the match
        d.frame_rate = 60;
        d.aspect = 3;
        CHECK(preset_of(d) == -1);
        // names: not empty, not a built-in's, no brackets or surrounding spaces
        CHECK(preset_name_valid("My look") && !preset_name_valid("") && !preset_name_valid("enhanced") && !preset_name_valid("Original PlayStation") &&
              !preset_name_valid(" a") && !preset_name_valid("[a]") && !preset_name_valid(std::string(kPresetNameMax + 1, 'x')));
        // the custom presets' file: the preset options round-trip, nothing else is kept, a key a preset lacks is the default, a bad name is skipped
        Settings mine = default_settings();
        apply_preset(mine, 2);
        mine.frame_rate = 120;
        mine.fog_distance = 275;
        mine.music_level = 1;   // not a preset option
        const std::vector<CustomPreset> saved = {{"Telly", mine}, {"Enhanced", default_settings()}};
        const IniFile file = write_presets(saved);
        CHECK(file.get_string("Telly", "FrameRate") == "120" && file.get_string("Telly", "Scaling") == "3" && !file.get("Telly", "MusicLevel"));
        const std::vector<CustomPreset> back = read_presets(IniFile::parse(file.text()));
        CHECK(back.size() == 1 && back[0].name == "Telly" && same_preset_options(back[0].values, mine) && back[0].values.music_level == default_settings().music_level);
        Settings onto = default_settings();
        copy_preset_options(back[0].values, onto);
        CHECK(same_preset_options(onto, mine) && preset_of(onto) == -1 && onto.music_level == default_settings().music_level);
        const std::vector<CustomPreset> partial = read_presets(IniFile::parse("[Half]\nAspect=1\n"));
        CHECK(partial.size() == 1 && partial[0].values.aspect == 1 && partial[0].values.msaa == default_settings().msaa);
        CHECK(default_settings().theme == Theme::System);
        Settings light = default_settings();
        light.theme = Theme::Light;
        IniFile light_ini;
        write_settings(light_ini, light);
        CHECK(read_settings(light_ini).theme == Theme::Light && light_ini.get_string("Launcher", "Theme") == "light" && read_settings(IniFile{}).theme == Theme::System);
        Settings dark = default_settings();
        dark.theme = Theme::Dark;
        IniFile dark_ini;
        write_settings(dark_ini, dark);
        CHECK(read_settings(dark_ini).theme == Theme::Dark && dark_ini.get_string("Launcher", "Theme") == "dark" && read_settings(IniFile::parse("[Launcher]\nTheme=bogus\n")).theme == Theme::System);
        write_settings(dark_ini, default_settings());
        CHECK(dark_ini.get_string("Launcher", "Theme") == "system");
    }
    // CRT scaling and the PlayStation dither (graphics-2 G7): the fourth Scaling value, the dither only at the PSX size, off in every preset, round trip
    Settings crt = default_settings();
    CHECK(!crt.psx_dither && value(launch_environment(crt, "", 0, "", "", "", ""), "OT_PSX_DITHER") == "0");
    crt.scaling = 3;
    CHECK(value(launch_environment(crt, "", 0, "", "", "", ""), "OT_SCALING") == "smooth");   // Native: always Clean
    crt.internal_resolution = 1;
    CHECK(value(launch_environment(crt, "", 0, "", "", "", ""), "OT_SCALING") == "crt");
    crt.psx_dither = true;
    crt.internal_resolution = 2;
    CHECK(value(launch_environment(crt, "", 0, "", "", "", ""), "OT_PSX_DITHER") == "0");   // not at the window's size
    crt.internal_resolution = 0;
    CHECK(value(launch_environment(crt, "", 0, "", "", "", ""), "OT_PSX_DITHER") == "1");
    IniFile crt_ini;
    write_settings(crt_ini, crt);
    CHECK(read_settings(crt_ini).psx_dither && read_settings(crt_ini).scaling == 3 && crt_ini.get_string("Graphics", "PSXDither") == "1");
    CHECK(read_settings(IniFile::parse("[Launcher]\nSettingsVersion=2\n[Graphics]\nScaling=9\n")).scaling == 3);
    CHECK(!read_settings(IniFile{}).psx_dither);
    for (int preset = 0; preset < 3; ++preset) {
        crt.psx_dither = preset != 2;
        apply_preset(crt, preset);
        CHECK(crt.psx_dither == (preset == 2) && (crt.scaling == 3) == (preset == 2));   // the PlayStation's look is the console on a TV
        CHECK(crt.crt_curve == (preset == 2));   // the curved screen with it, and with it only
    }
    // the curved screen is its own option: any output and any render resolution carry it, it round-trips, and a file without the key reads it off
    {
        Settings curve = default_settings();
        CHECK(!curve.crt_curve && value(launch_environment(curve, "", 0, "", "", "", ""), "OT_CRT_CURVE") == "0");
        curve.crt_curve = true;
        for (const int resolution : {0, 1, 2}) {
            for (const int look : {0, 1, 2, 3}) {
                curve.internal_resolution = resolution;
                curve.scaling = look;
                CHECK(value(launch_environment(curve, "", 0, "", "", "", ""), "OT_CRT_CURVE") == "1");
            }
        }
        IniFile curve_ini;
        write_settings(curve_ini, curve);
        CHECK(read_settings(curve_ini).crt_curve && curve_ini.get_string("Graphics", "CrtCurve") == "1" && !read_settings(IniFile{}).crt_curve);
        // and it is part of a preset's match
        Settings psx_preset = default_settings();
        apply_preset(psx_preset, 2);
        CHECK(preset_of(psx_preset) == 2);
        psx_preset.crt_curve = false;
        CHECK(preset_of(psx_preset) == -1);
    }
    crt.psx_dither = false;
    CHECK(preset_of(crt) == -1);   // part of a preset's match
    CHECK(opentony::layout::Layout{"C:/THPS2"}.scores() == fs::path("C:/THPS2") / "Saves" / "highscores.tsv");
}

// The Quick Start's trick sets: the combinations' names and pages, the labels, the file, and (with the game's TRICKS.BIN, the path given as the first argument or
// OPENTONY_TRICKS_BIN) the catalog: every skater's own set and the block the game takes
void test_trick_sets(const char* tricks_bin) {
    const auto& combos = trick_combos();
    CHECK(combos[0].key == "Up+Grind" && combos[0].label == "\xE2\x86\x91 + Grind" && combos[0].page == TrickPage::Lip);
    CHECK(combos[4].key == "Up,Up+Grind" && combos[4].label == "\xE2\x86\x91, \xE2\x86\x91 + Grind" && combos[4].page == TrickPage::Grind);
    CHECK(combos[6].key == "Up+Flip" && combos[6].page == TrickPage::Flip);
    CHECK(combos[7].key == "UpRight+Flip" && combos[7].label == "\xE2\x86\x97 + Flip");
    CHECK(combos[14].key == "Up+Grab" && combos[14].page == TrickPage::Grab);
    CHECK(combos[22].key == "Up,Up+Flip" && combos[29].key == "Left,Left+Grab");
    int pages[kTrickPageCount] = {};
    for (const TrickCombo& combo : combos) {
        ++pages[static_cast<int>(combo.page)];
    }
    CHECK(pages[0] == 12 && pages[1] == 12 && pages[2] == 4 && pages[3] == 2 && pages[4] == 0);
    const auto& specials = special_trick_combos();
    CHECK(specials[0].key == "Up,Right+Grind" && specials[12].key == "Up,Right+Flip" && specials[35].key == "Left,Down+Grab");
    CHECK(find_special_combo("right,down+grab") >= 0 && find_trick_combo("UP+FLIP") == 6 && find_trick_combo("Up+Ollie") == -1);
    CHECK(trick_label("kickflip to indy") == "Kickflip to Indy");
    CHECK(trick_label("fs shove it") == "FS Shove It");
    CHECK(trick_label("the 900") == "The 900");
    CHECK(trick_label("180 rock n roll") == "180 Rock n Roll");
    CHECK(trick_label("beni f-flip. crooks") == "Beni F-Flip. Crooks");
    CHECK(trick_label("to") == "To");
    CHECK(trick_set_name_valid("My tricks") && !trick_set_name_valid("") && !trick_set_name_valid(" a") && !trick_set_name_valid("a]") &&
          !trick_set_name_valid(";a") && !trick_set_name_valid(std::string(41, 'a')));

    TrickSet set;
    set.name = "Mine";
    set.combos[6] = "kickflip";
    set.specials[1] = {"Right,Down+Grab", "the 900"};
    TrickSet other;
    other.name = "Second";
    TrickSet bad;
    bad.name = "bad]";
    const std::vector<TrickSet> sets = {set, other, bad};
    const IniFile file = write_trick_sets(sets);
    const std::vector<TrickSet> back = read_trick_sets(IniFile::parse(file.text()));
    CHECK(back.size() == 2 && back[0] == set && back[1] == other);
    CHECK(file.text().find("[Mine]\r\nUp+Grind=\r\n") != std::string::npos && file.text().find("Up+Flip=kickflip\r\n") != std::string::npos);
    CHECK(file.text().find("Special2=Right,Down+Grab: the 900\r\n") != std::string::npos);
    const std::vector<TrickSet> edited = read_trick_sets(IniFile::parse("[Hand]\nup+flip = Kickflip\nSpecial1 = right,down+grab : The 900\n"));
    CHECK(edited.size() == 1 && edited[0].combos[6] == "kickflip");
    CHECK(edited[0].specials[0].combo == "Right,Down+Grab" && edited[0].specials[0].trick == "the 900");

    // the set chosen on the Quick Start page is stored; the block reaches the game only with a quick start (PLAY never passes it)
    Settings quick = default_settings();
    quick.quick_trick_set = "Mine";
    IniFile stored;
    write_settings(stored, quick);
    CHECK(read_settings(stored).quick_trick_set == "Mine" && stored.get_string("Game", "QuickTrickSet") == "Mine");
    quick.quick_tricks = std::string(106, 'f');
    const auto tricks_env = [](const Settings& s) {
        for (const auto& [key, text] : launch_environment(s, "")) {
            if (key == "OT_QUICK_TRICKS") {
                return text;
            }
        }
        return std::string("missing");
    };
    CHECK(tricks_env(quick).empty());
    quick.quick_start = true;
    CHECK(tricks_env(quick) == quick.quick_tricks);
    quick.quick_tricks = "ff";
    CHECK(tricks_env(quick).empty());

    std::string path = tricks_bin != nullptr ? tricks_bin : "";
    if (const char* given = std::getenv("OPENTONY_TRICKS_BIN"); given != nullptr && *given != '\0') {
        path = given;
    }
    std::string error;
    CHECK(!TrickCatalog::load("no such file", error) && !error.empty());
    const auto catalog = path.empty() ? std::nullopt : TrickCatalog::load(path, error);
    if (!catalog) {
        std::printf("launcher_core_test: no TRICKS.BIN (%s), the trick catalog is not checked\n", path.empty() ? "none given" : error.c_str());
        return;
    }
    CHECK(catalog->tricks().size() == 105);
    const int kickflip = catalog->find_trick("Kickflip");
    const int the_900 = catalog->find_trick("the 900");
    const int handplant = catalog->find_trick("handplant");
    const int bluntslide = catalog->find_trick("bluntslide");
    const int casper = catalog->find_trick("casper");
    const int overturn = catalog->find_trick("overturn");
    CHECK(kickflip >= 0 && the_900 >= 0 && handplant >= 0 && bluntslide >= 0 && casper >= 0 && overturn >= 0);
    CHECK(catalog->tricks()[static_cast<std::size_t>(the_900)].special && catalog->tricks()[static_cast<std::size_t>(the_900)].kind == TrickKind::Grab);
    CHECK(catalog->tricks()[static_cast<std::size_t>(casper)].kind == TrickKind::Manual);
    // each trick's base score, from its script (the editor's "Kickflip (100)")
    CHECK(catalog->tricks()[static_cast<std::size_t>(kickflip)].points == 100 && catalog->tricks()[static_cast<std::size_t>(the_900)].points == 8000);
    CHECK(catalog->tricks()[static_cast<std::size_t>(handplant)].points == 750 && catalog->tricks()[static_cast<std::size_t>(casper)].points == 500);
    CHECK(catalog->fits(6, kickflip) && catalog->fits(14, kickflip) && !catalog->fits(0, kickflip) && !catalog->fits(6, the_900));
    CHECK(catalog->fits(0, handplant) && !catalog->fits(4, handplant) && catalog->fits(4, bluntslide) && !catalog->fits(6, bluntslide));
    const int grab_special = find_special_combo("Right,Down+Grab");
    const int grind_special = find_special_combo("Down,Left+Grind");
    CHECK(catalog->fits_special(grab_special, the_900) && !catalog->fits_special(grind_special, the_900) && catalog->fits_special(grab_special, casper));
    CHECK(catalog->fits_special(grind_special, overturn) && !catalog->fits_special(grab_special, overturn) && !catalog->fits_special(grab_special, kickflip));
    // Tony Hawk's own set as a new career starts it: the 900 on Right, Down + Grab, three specials, Kickflip on Left + Flip
    const TrickSet hawk = catalog->skater_set(0);
    CHECK(hawk.combos[12] == "kickflip" && hawk.combos[23].empty());
    CHECK(hawk.specials[1].combo == "Right,Down+Grab" && hawk.specials[1].trick == "the 900" && hawk.specials[3].combo.empty());
    std::vector<std::string> problems;
    const auto block = catalog->block(hawk, &problems);
    CHECK(problems.empty() && block[12] == kickflip && block[30] == 0xff && block[42] == 0xff);
    CHECK(block[0x2c] == the_900 && block[0x31] == grab_special && block[0x2e] == 0xff && block[0x34] == 0xff);
    CHECK(trick_block_hex(block).size() == 106);
    for (int skater = 0; skater < 20; ++skater) {   // every skater's own set goes into a block whole
        problems.clear();
        (void)catalog->block(catalog->skater_set(skater), &problems);
        CHECK(problems.empty());
    }
    // what does not fit is left out, with a line each
    TrickSet wrong;
    wrong.combos[0] = "kickflip";       // a flip on a lip combination
    wrong.combos[1] = "no such trick";
    wrong.specials[0] = {"Right,Down+Grab", "the 900"};
    wrong.specials[1] = {"Up,Down+Grab", "the 900"};          // the same special twice
    wrong.specials[2] = {"Right,Down+Grab", "sacktap"};       // the same combination twice
    wrong.specials[3] = {"Right,Down+Grind", "the 900"};      // a grab special on a Grind combination
    wrong.specials[4] = {"Up,Left+Flip", ""};                 // no trick
    problems.clear();
    const auto left_out = catalog->block(wrong, &problems);
    CHECK(problems.size() == 6 && left_out[0] == 0xff && left_out[1] == 0xff);
    CHECK(left_out[0x2b] == the_900 && left_out[0x2c] == 0xff && left_out[0x30] == grab_special && left_out[0x31] == 0xff);
    // Shuffle: a page's tricks change to others of the page's kind, none twice, none left None, the rest of the set untouched; the specials keep their buttons and their
    // kind, and an empty slot gets buttons and a special
    for (std::uint32_t seed = 1; seed <= 40; ++seed) {
        for (std::size_t page = 0; page < kTrickPageCount; ++page) {
            TrickSet mixed = hawk;
            catalog->shuffle(mixed, static_cast<TrickPage>(page), seed);
            problems.clear();
            (void)catalog->block(mixed, &problems);
            CHECK(problems.empty());   // still a set the game takes whole
            std::vector<std::string> seen;
            int changed = 0;
            for (std::size_t k = 0; k < kTrickCombos; ++k) {
                if (trick_combos()[k].page != static_cast<TrickPage>(page)) {
                    CHECK(mixed.combos[k] == hawk.combos[k]);
                    continue;
                }
                CHECK(!mixed.combos[k].empty());
                const TrickInfo& info = catalog->tricks()[static_cast<std::size_t>(catalog->find_trick(mixed.combos[k]))];
                CHECK(static_cast<std::size_t>(info.kind) == page && !info.special);   // TrickPage and TrickKind share the first four
                CHECK(std::find(seen.begin(), seen.end(), mixed.combos[k]) == seen.end());
                seen.push_back(mixed.combos[k]);
                changed += mixed.combos[k] != hawk.combos[k] ? 1 : 0;
            }
            if (static_cast<TrickPage>(page) == TrickPage::Flip || static_cast<TrickPage>(page) == TrickPage::Grab) {
                int had = 0;
                for (std::size_t k = 0; k < kTrickCombos; ++k) {
                    had += trick_combos()[k].page == static_cast<TrickPage>(page) && !hawk.combos[k].empty() ? 1 : 0;
                }
                CHECK(changed >= had);   // plenty of flips and grabs: every row gets another
            }
            const auto air = [](TrickKind k) { return k == TrickKind::Flip || k == TrickKind::Grab; };
            for (std::size_t slot = 0; slot < kSpecialSlots; ++slot) {
                if (static_cast<TrickPage>(page) != TrickPage::Special) {
                    CHECK(mixed.specials[slot] == hawk.specials[slot]);
                    continue;
                }
                CHECK(!mixed.specials[slot].combo.empty() && !mixed.specials[slot].trick.empty());
                if (!hawk.specials[slot].combo.empty()) {
                    CHECK(mixed.specials[slot].combo == hawk.specials[slot].combo);
                }
                if (!hawk.specials[slot].trick.empty()) {
                    const TrickKind was = catalog->tricks()[static_cast<std::size_t>(catalog->find_trick(hawk.specials[slot].trick))].kind;
                    const TrickKind now = catalog->tricks()[static_cast<std::size_t>(catalog->find_trick(mixed.specials[slot].trick))].kind;
                    CHECK(air(was) ? air(now) : now == was);
                }
            }
        }
    }
    {   // an empty set: every page's Shuffle fills it whole, a set the game takes
        TrickSet empty;
        for (std::size_t page = 0; page < kTrickPageCount; ++page) {
            catalog->shuffle(empty, static_cast<TrickPage>(page), 11);
        }
        problems.clear();
        (void)catalog->block(empty, &problems);
        CHECK(problems.empty());
        for (std::size_t k = 0; k < kTrickCombos; ++k) {
            CHECK(!empty.combos[k].empty());
        }
        for (const TrickSet::Special& special : empty.specials) {
            CHECK(!special.combo.empty() && !special.trick.empty());
        }
    }
    {   // the same seed, the same set
        TrickSet a = hawk, b = hawk;
        catalog->shuffle(a, TrickPage::Flip, 7);
        catalog->shuffle(b, TrickPage::Flip, 7);
        CHECK(a == b && a != hawk);
    }
}

// The update notice's rules (core/update_check.hpp): what is a version, which is newer, and which redirect is believed
void test_update_check() {
    namespace up = thpsource2::update;
    const std::string repo = "https://github.com/afcurtis/THPSource2";
    // versions: a v, one to four numbers; anything else is no version
    CHECK(up::parse_version("v0.8") && up::parse_version("V1.2.3") && up::parse_version("0.10") && up::parse_version("7") && up::parse_version("1.2.3.4"));
    CHECK(!up::parse_version("") && !up::parse_version("v") && !up::parse_version("v.") && !up::parse_version("0.") && !up::parse_version(".8") && !up::parse_version("0..8"));
    CHECK(!up::parse_version("v0.8-rc1") && !up::parse_version("v0.8 ") && !up::parse_version("vv0.8") && !up::parse_version("1.2.3.4.5") && !up::parse_version("0.x") &&
          !up::parse_version("1234567") && !up::parse_version("-1") && !up::parse_version("v0.8/../x"));
    CHECK(*up::parse_version("v0.8") == *up::parse_version("0.8.0") && !(*up::parse_version("v0.8") == *up::parse_version("0.8.1")));
    // newer is numeric, part by part: 0.10 is after 0.9, never before
    CHECK(up::is_newer("v0.8", "v0.7") && up::is_newer("v0.10", "v0.9") && up::is_newer("v1.0", "v0.99") && up::is_newer("v0.7.1", "v0.7") && up::is_newer("v0.7.0.1", "v0.7"));
    CHECK(!up::is_newer("v0.7", "v0.7") && !up::is_newer("v0.7.0", "v0.7") && !up::is_newer("v0.6", "v0.7") && !up::is_newer("v0.9", "v0.10"));
    CHECK(!up::is_newer("nightly", "v0.7") && !up::is_newer("v0.8", "dev") && !up::is_newer("", "") && !up::is_newer("v0.8-beta", "v0.7"));
    // the Linux fork's tags: <version>-linux.<build>, the build the fourth part
    CHECK(up::parse_version("v0.8.0-linux.1") && *up::parse_version("v0.8.0-linux.2") == *up::parse_version("0.8.0.2"));
    CHECK(up::is_newer("v0.8.0-linux.2", "v0.8.0-linux.1") && up::is_newer("v0.8.1-linux.1", "v0.8.0-linux.9") && up::is_newer("v0.9-linux.1", "v0.8.0-linux.3"));
    CHECK(!up::is_newer("v0.8.0-linux.1", "v0.8.0-linux.1") && !up::is_newer("v0.8.0", "v0.8.0-linux.1"));
    CHECK(!up::parse_version("v0.8.0-linux.") && !up::parse_version("v0.8.0-linux.1.2") && !up::parse_version("v0.8.0.1-linux.1") && !up::parse_version("-linux.1") &&
          !up::parse_version("v0.8-linux.v1") && !up::parse_version("vv0.8-linux.1") && !up::parse_version("v0.8-linux.1/../x") && !up::parse_version("v0.8-linux.1-linux.2"));
    // the redirect: this repository's release page, a version for a tag, nothing else is believed
    CHECK(up::tag_from_redirect(repo + "/releases/tag/v0.8", repo) == std::optional<std::string>("v0.8"));
    CHECK(up::tag_from_redirect(repo + "/releases/tag/v0.8\r\n", repo) == std::optional<std::string>("v0.8"));   // as curl's write-out and the pipe leave it
    CHECK(up::tag_from_redirect("https://GitHub.com/AFCurtis/thpsource2/releases/tag/v1.0.2", repo) == std::optional<std::string>("v1.0.2"));   // GitHub's own capitals
    CHECK(up::tag_from_redirect(repo + "/releases/tag/v0.8", repo + "/") == std::optional<std::string>("v0.8"));
    CHECK(!up::tag_from_redirect("", repo) && !up::tag_from_redirect(repo + "/releases", repo) && !up::tag_from_redirect(repo + "/releases/latest", repo) &&
          !up::tag_from_redirect(repo + "/releases/tag/", repo) && !up::tag_from_redirect(repo + "/releases/tag/v0.8-rc1", repo) &&
          !up::tag_from_redirect(repo + "/releases/tag/v0.8/extra", repo) && !up::tag_from_redirect(repo + "/releases/tag/v0.8%20x", repo) &&
          !up::tag_from_redirect(repo + "/releases/tag/v0.8?x=1", repo) && !up::tag_from_redirect(repo + "/releases/tag/nightly", repo));
    CHECK(!up::tag_from_redirect("https://github.com/someone/else/releases/tag/v9.9", repo) && !up::tag_from_redirect("https://evil.example/afcurtis/THPSource2/releases/tag/v9.9", repo) &&
          !up::tag_from_redirect(repo + "-fork/releases/tag/v9.9", repo) && !up::tag_from_redirect("http://github.com/afcurtis/THPSource2/releases/tag/v9.9", repo));
    CHECK(!up::tag_from_redirect(repo + "/releases/tag/v0.8", ""));
}


// The release the update installs: the GitHub API's answer, the notes made plain, the checksum file, the addresses and the script
void test_update_release() {
    namespace up = thpsource2::update;
    const std::string repo = "https://github.com/afcurtis/THPSource2";
    const std::string json =
        R"({"url":"https://api.github.com/repos/afcurtis/THPSource2/releases/1","tag_name":"v0.8","draft":false,"author":{"login":"afcurtis","body":"not this"},)"
        R"("body":"## What's new\r\n\r\n* **Faster** menus — see [the README](https://example.com/x#y)\r\n* `OT_X` is gone 😀\r\n\r\n\r\n\r\nThanks é","assets":[)"
        R"({"name":"thpsource2-win64.zip.sha256","size":87},{"name":"thpsource2-win64.zip","size":8156075,"browser_download_url":"https://evil.example/x.zip"}]})";
    const std::optional<up::Release> release = up::parse_release(json, "v0.8");
    CHECK(release && release->tag == "v0.8" && release->zip_size == 8156075);
    CHECK(release && release->notes == "What's new\n\n- Faster menus - see the README\n- OT_X is gone\n\nThanks \xc3\xa9");
    CHECK(!up::parse_release(json, "v0.9") && !up::parse_release("", "v0.8") && !up::parse_release("[]", "v0.8") && !up::parse_release(R"({"tag_name":"v0.8"} x)", "v0.8") &&
          !up::parse_release(R"({"tag_name":"v0.8","body":"unterminated)", "v0.8") && !up::parse_release(R"({"tag_name":"v0.8","body":"\q"})", "v0.8"));
    const std::optional<up::Release> bare = up::parse_release(R"({"tag_name":"v0.8"})", "v0.8");   // no notes, no assets: still the release
    CHECK(bare && bare->notes.empty() && bare->zip_size == 0);
    CHECK(!up::parse_release(std::string(300, '[') + std::string(300, ']'), "v0.8"));   // nested too deep to be a release
    CHECK(up::plain_notes("# One\n## Two\ntext\r\n> quoted\n![shot](a.png) and [a](b) [c](d)\n+ plus\n  * indented").find("](") == std::string::npos);
    CHECK(up::plain_notes("a\n\n\n\n\nb") == "a\n\nb" && up::plain_notes("\n\n") .empty() && up::plain_notes("**bold** __x__ ~~y~~") == "bold x y");
    CHECK(up::plain_notes(std::string(500, 'x') + "\n" + std::string(500, 'y'), 600) == std::string(500, 'x') + "\n...");
    const std::string hash = "73c05042bb96cff977a5e53fd953bcfb91d453de906293ae87add109f7ef82da";
    CHECK(up::checksum_from_file(hash + "  thpsource2-win64.zip\n", up::kPackageName) == std::optional<std::string>(hash));
    CHECK(up::checksum_from_file(hash + " *thpsource2-win64.zip\r\n", up::kPackageName) == std::optional<std::string>(hash));
    CHECK(up::checksum_from_file("73C05042BB96CFF977A5E53FD953BCFB91D453DE906293AE87ADD109F7EF82DA  thpsource2-win64.zip", up::kPackageName) == std::optional<std::string>(hash));
    CHECK(!up::checksum_from_file(hash + "  other.zip\n", up::kPackageName) && !up::checksum_from_file(hash.substr(1) + "  thpsource2-win64.zip", up::kPackageName) &&
          !up::checksum_from_file("zz" + hash.substr(2) + "  thpsource2-win64.zip", up::kPackageName) && !up::checksum_from_file(hash + "thpsource2-win64.zip", up::kPackageName) &&
          !up::checksum_from_file("", up::kPackageName));
    CHECK(up::api_url(repo, "v0.8") == "https://api.github.com/repos/afcurtis/THPSource2/releases/tags/v0.8" && up::api_url("http://elsewhere/x/y", "v0.8").empty());
    CHECK(up::asset_url(repo + "/", "v0.8", up::kPackageName) == repo + "/releases/download/v0.8/thpsource2-win64.zip");
    const std::string script = up::apply_script("v0.8");
    CHECK(script.find("@TAG@") == std::string::npos && script.find("@PACKAGE@") == std::string::npos && script.find("updated to v0.8") != std::string::npos && script.find("thpsource2-win64.zip") != std::string::npos);
    CHECK(script.find("Build /MIR") != std::string::npos && script.find("Licenses /MIR") != std::string::npos && script.find("failed.txt") != std::string::npos);
    // the player's folders are named only in the comment that promises to leave them alone, and only Build and Licenses are mirrored
    CHECK(script.find("Saves", script.find("Saves") + 1) == std::string::npos && script.find("Mods", script.find("Mods") + 1) == std::string::npos);
    std::size_t mirrors = 0;
    for (std::size_t at = script.find("/MIR"); at != std::string::npos; at = script.find("/MIR", at + 1)) {
        ++mirrors;
    }
    CHECK(mirrors == 2 && script.find("\r\n") != std::string::npos && script.find("\n") == script.find("\r\n") + 1);
}

}  // namespace

// The Split Screen (docs/LAUNCHER.md "Split Screen"): its settings round-trip, the defaults (Free Skate, top / bottom, Two Minutes, HORSE, player two on Controller 2
// with the right-hand keys), the environment of a Split Screen launch and of every other launch (all three variables empty), the device clash and the key set's text
void test_split_screen() {
    const auto env_of = [](const Settings& s, const char* name) {
        for (const auto& [key, text] : launch_environment(s, "")) {
            if (key == name) {
                return text;
            }
        }
        return std::string("<absent>");
    };
    const Settings d = default_settings();
    CHECK(d.split_mode == 0 && d.split_time_of_day == 0 && d.split_weather == 0 && d.split_time == 1 && d.split_word == "HORSE" && d.player_one_device == 0 && d.player_two_device == 0);
    CHECK(d.split_players[0].skater == 0 && d.split_players[1].skater == 1 && d.split_players[0].handicap == 0);
    CHECK(kSplitModeValues[0] == 4 && kSplitModeValues[1] == 5 && kSplitModeValues[2] == 8 && kSplitModeValues[3] == 9 && kSplitModeValues[kSplitHorse] == 7);
    CHECK(!split_mode_timed(0) && split_mode_timed(1) && split_mode_timed(2) && split_mode_timed(3) && !split_mode_timed(kSplitHorse));
    // every launch that is not a Split Screen sets the three empty, so nothing leaks into the next run
    for (const char* name : {"OT_SPLIT_SCREEN", "OT_P1_INPUT", "OT_P2_INPUT"}) {
        CHECK(env_of(d, name).empty());
        Settings quick = d;
        quick.quick_start = true;
        CHECK(env_of(quick, name).empty());
    }
    // a Split Screen launch: Free Skate by default, side by side, the level and player one through the quick start's variables, no Quick Start mode, stats or weather
    Settings s = d;
    s.split_start = true;
    s.split_level = 6;
    s.split_players[0] = SplitPlayer{3, 1, "", -2};
    s.split_players[1] = SplitPlayer{5, 0, "", -5};
    s.quick_mode = 1;   // a Quick Start's own choices do not reach it
    s.time_of_day = 2;
    CHECK(env_of(s, "OT_SPLIT_SCREEN") == "mode=4,layout=side,p2=5:0,hcap=-2:-5");
    CHECK(env_of(s, "OT_QUICK_START") == "6,3" && env_of(s, "OT_QUICK_LOOK") == "1" && env_of(s, "OT_QUICK_MODE").empty() && env_of(s, "OT_MAX_STATS").empty());
    CHECK(env_of(s, "OT_ATMOSPHERE").empty());   // the home page's time of day is not the page's
    // the page's own time of day and weather (the Advanced tab's rows shared)
    s.split_time_of_day = 4;
    s.split_weather = 2;
    CHECK(env_of(s, "OT_ATMOSPHERE").rfind("hour=", 0) == 0 && env_of(s, "OT_ATMOSPHERE").find(",weather=rain,") != std::string::npos);
    s.split_time_of_day = 0;
    s.split_weather = 0;
    CHECK(env_of(s, "OT_ATMOSPHERE").empty());
    {
        Settings shuffled = s;
        shuffled.split_shuffle_time_of_day = true;
        shuffled.split_shuffle_weather = true;
        bool varied = false;
        for (std::uint32_t seed = 1; seed < 40; ++seed) {
            Settings one = shuffled;
            shuffle_split_screen(one, seed);
            CHECK(one.split_time_of_day >= 0 && one.split_time_of_day < static_cast<int>(kTimeOfDayNames.size()));
            CHECK(one.split_weather >= 1 && one.split_weather < static_cast<int>(kWeatherNames.size()));   // never Default (off)
            CHECK(one.time_of_day == shuffled.time_of_day && one.weather == shuffled.weather);   // the home page's pair is not touched
            varied = varied || one.split_time_of_day != 0 || one.split_weather != 0;
        }
        CHECK(varied);
        Settings kept = s;
        shuffle_split_screen(kept, 7);   // no box ticked: nothing changes
        CHECK(kept.split_time_of_day == 0 && kept.split_weather == 0);
    }
    CHECK(env_of(s, "OT_P1_INPUT") == "keyboard+pad1" && env_of(s, "OT_P2_INPUT") == "pad2");
    // the rules: a time for Trick Attack, Graffiti and Tag; the word for Horse; side by side; player two's trick set
    s.split_mode = 2;
    s.split_time = 3;
    CHECK(env_of(s, "OT_SPLIT_SCREEN") == "mode=8,layout=side,p2=5:0,hcap=-2:-5,time=10");
    s.split_mode = kSplitHorse;
    s.split_word = "Skate";
    s.split_tricks = std::string(106, 'f');
    CHECK(env_of(s, "OT_SPLIT_SCREEN") == "mode=7,layout=side,p2=5:0,hcap=-2:-5,word=SKATE,tricks=" + std::string(106, 'f'));
    // the new modes (SS5, SS6): their own word, with a time limit
    s.split_tricks.clear();
    s.split_mode = kSplitFirstNew;
    s.split_time = 0;
    CHECK(kSplitModeNames[kSplitFirstNew] == std::string("Combo Duel") && split_mode_timed(kSplitFirstNew) && split_mode_timed(kSplitFirstNew + 1));
    CHECK(env_of(s, "OT_SPLIT_SCREEN") == "mode=combo,layout=side,p2=5:0,hcap=-2:-5,time=1");
    s.split_mode = kSplitFirstNew + 1;
    CHECK(env_of(s, "OT_SPLIT_SCREEN") == "mode=gaps,layout=side,p2=5:0,hcap=-2:-5,time=1");
    // the devices: player one on the keyboard only, player two on the second key set
    s.player_one_device = 1;
    s.player_two_device = kPlayerTwoKeyboard;
    CHECK(env_of(s, "OT_P1_INPUT") == "keyboard");
    CHECK(env_of(s, "OT_P2_INPUT") == "keys:50,48,4b,4d,47,4f,49,51,4a,4e,c8,d0,cb,cd");
    CHECK(split_device_clash(s).empty());
    s.player_one_device = 3;   // Controller 2
    s.player_two_device = 0;   // Controller 2
    CHECK(!split_device_clash(s).empty());
    s.player_two_device = 1;
    CHECK(split_device_clash(s).empty() && env_of(s, "OT_P1_INPUT") == "pad2" && env_of(s, "OT_P2_INPUT") == "pad1");
    s.player_one_device = 0;   // Keyboard and Controller 1
    CHECK(!split_device_clash(s).empty());
    // the key set's text and its reverse; a broken text keeps the fallback
    KeySet keys = default_player_two_keys();
    keys[0] = {0x39, 0x1c, 0};
    CHECK(key_set_from_text(key_set_text(keys), KeySet{}) == keys);
    CHECK(key_set_text(keys).rfind("39+1c,48,", 0) == 0);
    CHECK(key_set_from_text("50,48", keys) == keys && key_set_from_text("zz,48,4b,4d,47,4f,49,51,4a,4e,c8,d0,cb,cd", keys) == keys);
    CHECK(normalize_horse_word("sk8") == "HORSE" && normalize_horse_word("pig") == "PIG" && normalize_horse_word("") == "HORSE" && normalize_horse_word("abcdefghijk") == "HORSE");
    // round trip through the file
    Settings r = d;
    r.split_mode = 3;
    r.split_level = 9;
    r.split_shuffle_level = true;
    r.split_time_of_day = 5;
    r.split_weather = 3;
    r.split_shuffle_time_of_day = true;
    r.split_shuffle_weather = true;
    r.split_time = 2;
    r.split_word = "PIG";
    r.split_players[0] = SplitPlayer{2, 1, "Mine", -3};
    r.split_players[1] = SplitPlayer{19, 3, "", -7};
    r.player_one_device = 2;
    r.player_two_device = 2;
    r.player_two_keys = keys;
    r.split_start = true;   // never stored
    IniFile ini;
    write_settings(ini, r);
    const Settings back = read_settings(ini);
    CHECK(back.split_mode == 3 && back.split_level == 9 && back.split_shuffle_level && back.split_time == 2 && back.split_word == "PIG");
    CHECK(back.split_players[0].skater == 2 && back.split_players[0].look == 1 && back.split_players[0].trick_set == "Mine" && back.split_players[0].handicap == -3);
    CHECK(back.split_players[1].skater == 19 && back.split_players[1].look == 3 && back.split_players[1].handicap == -7);
    CHECK(back.player_one_device == 2 && back.player_two_device == 2 && back.player_two_keys == keys && !back.split_start);
    CHECK(back.split_time_of_day == 5 && back.split_weather == 3 && back.split_shuffle_time_of_day && back.split_shuffle_weather && back.time_of_day == r.time_of_day);
    // out of range values fall back: a custom skater, a handicap past either end (stats start at max: never above 0), a mode past the list
    ini.set_int("SplitScreen", "P2Skater", 14);
    ini.set_int("SplitScreen", "P1Handicap", 9);
    ini.set_int("SplitScreen", "P2Handicap", -9);
    ini.set_int("SplitScreen", "Mode", 9);
    const Settings clamped = read_settings(ini);
    CHECK(clamped.split_players[1].skater == 1 && clamped.split_players[0].handicap == 0 && clamped.split_players[1].handicap == kHandicapMin && clamped.split_mode == 6);
}

// The Split Screen's rounds (src/launcher/split_rounds.hpp): the line the game writes and the card's words, and the Gap Hunt's counter on made-up trick stacks
void test_split_rounds() {
    namespace sr = opentony::splitrounds;
    sr::Round r{"combo", 3, 12345, 9800, 1};
    CHECK(sr::line_of(r) == "round combo 3 12345 9800 1");
    sr::Round back;
    CHECK(sr::parse_line(sr::line_of(r), back) && back.mode == "combo" && back.level == 3 && back.p1 == 12345 && back.p2 == 9800 && back.winner == 1);
    CHECK(!sr::parse_line("round 5 0 1 2 3", back) && !sr::parse_line("visit 5 0 1 2 1", back) && !sr::parse_line("round 5 0 1", back));
    CHECK(sr::round_text(r) == "Player 1 wins, 12,345 to 9,800" && sr::mode_name("combo") == "Combo Duel" && sr::mode_name("8") == "Graffiti");
    CHECK(sr::round_text(sr::Round{"9", 0, -1, -1, 2}) == "Player 2 wins" && sr::round_text(sr::Round{"gaps", 0, 3, 3, 0}) == "A draw, 3 gaps to 3");
    CHECK(sr::grouped(0) == "0" && sr::grouped(999) == "999" && sr::grouped(1000) == "1,000" && sr::grouped(1234567) == "1,234,567");
    const std::vector<sr::Round> rounds = sr::parse_text("round 5 0 10 20 2\r\nround 5 0 30 20 1\r\ngarbage\r\nround 5 0 30 30 0\r\nround 5 0 1");
    CHECK(rounds.size() == 3 && sr::tally_text(rounds) == "3 rounds: Player 1 won 1, Player 2 won 1" && sr::tally_text({r}).empty());
    // the Gap Hunt: a line with two gaps lands whole (the stack still in memory), one is landed again, a bailed line's gap is lost, a landing read from the
    // copy of the poll before (the stack already begun again), a new round (the counts start over)
    using Entry = sr::GapCounter::Entry;
    std::vector<Entry> stack;
    const auto read = [&stack](std::uint32_t k) { return k < stack.size() ? stack[k] : Entry{}; };
    sr::GapCounter gaps;
    gaps.poll(0, 0, 0, read);
    stack = {{false, "Kickflip"}, {true, "[Big Ollie]"}, {true, "[Rail Hop]"}};
    gaps.poll(0, 0, 3, read);
    CHECK(gaps.found() == 0);
    gaps.poll(3, 0, 0, read);   // landed: the stack's count is 0 but its entries still read
    CHECK(gaps.found() == 2);
    stack = {{true, "[Big Ollie]"}};
    gaps.poll(3, 0, 1, read);
    gaps.poll(4, 0, 0, read);
    CHECK(gaps.found() == 2);   // the same gap again
    stack = {{true, "[Long Grind]"}};
    gaps.poll(4, 0, 1, read);
    stack.clear();
    gaps.poll(4, 1, 0, read);   // bailed
    CHECK(gaps.found() == 2);
    stack = {{true, "[Transfer]"}, {false, "Grind"}};
    gaps.poll(4, 1, 2, read);
    stack = {{false, "Ollie"}};
    gaps.poll(6, 1, 1, read);   // landed, and a new line already begun over entry 0: the copy of the poll before is the line
    CHECK(gaps.found() == 3);
    gaps.poll(0, 0, 0, read);   // a Retry: the skaters made again
    CHECK(gaps.found() == 0);
}

int main(int argc, char** argv) {
    const fs::path scratch = fs::temp_directory_path() / ("thpsource2_core_test_" + std::to_string(std::rand()));
    fs::remove_all(scratch);
    fs::create_directories(scratch);
    test_ini();
    test_settings();
    test_split_screen();
    test_split_rounds();
    test_update_check();
    test_update_release();
    test_sha256();
    test_bindings();
    test_moved_default_key();
    test_music(scratch);
    test_scores(scratch);
    test_stats(scratch);
    test_disc_image(scratch);
    test_folder_import(scratch);
    test_real_tables();
    test_real_disc(scratch);
    test_trick_sets(argc > 1 ? argv[1] : nullptr);
    fs::remove_all(scratch);
    if (g_failures != 0) {
        std::fprintf(stderr, "launcher_core_test: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("launcher_core_test: ok\n");
    return 0;
}
