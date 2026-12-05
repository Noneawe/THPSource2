// The Android entry: SDL's activity calls SDL_main in libmain.so. It sets what r36s/THPS2.sh sets, rooted in the app's external files directory
// (data/ is the player's prepared game folder), and runs the spike (standalone_spike.cpp, its main renamed). The touch overlay's pad is here too.
#include <SDL3/SDL.h>
#include <jni.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

int ot_spike_main(int argc, char** argv);

namespace {
void set(const char* name, const std::string& value) { ::setenv(name, value.c_str(), 1); }
}  // namespace

extern "C" __attribute__((visibility("default"))) int SDL_main(int, char**) {
    const char* files = SDL_GetAndroidExternalStoragePath();
    if (files == nullptr) return 1;
    const std::string root = std::string(files) + "/";
    const std::string data = root + "data/";
    std::freopen((root + "log.txt").c_str(), "w", stdout);
    ::dup2(1, 2);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    ::mkdir((root + "saves").c_str(), 0770);
    ::mkdir((root + "config").c_str(), 0770);
    ::mkdir((root + "mods").c_str(), 0770);
    if (::chdir(data.c_str()) != 0) return 1;

    set("OPENTONY_GAME_DIR", data);
    set("OPENTONY_DATA_DIR", data + "data");
    set("OPENTONY_PKR", data + "ALL.PKR");
    set("OPENTONY_MEDIA_DIR", data);
    set("OPENTONY_SETTINGS", root + "config/s.ini");
    set("OPENTONY_SAVES_DIR", root + "saves");
    set("OPENTONY_CONFIG_DIR", root + "config");
    set("OPENTONY_MODS", root + "mods");
    set("OPENTONY_LOG_DIR", root);
    set("OT_SPIKE_CALL", "boot");
    set("OT_VIDEO_SDL", "");   // render with SDL: libSDL3.so, which the activity loaded
    set("OT_VIDEO_SHOW", "1");
    set("OT_PACING", "realtime");
    set("OT_WINDOW_MODE", "fullscreen");
    set("OT_ASPECT", "window");   // the shape of the phone's screen: the game widens its view
    set("OT_FRAME_RATE", "60");      // the port's own 60 fps levels, the desktop launcher's default
    set("OT_FOG_DISTANCE", "off");   // a phone draws the whole level
    set("OT_DETAIL_DISTANCE", "max");  // goes with it in the desktop launcher's enhanced preset
    set("OT_INTERNAL_RESOLUTION", "720");
    set("OT_PAD_ANALOG", "1");        // the stick also reaches the game's analog path: a gentle turn under half travel
    set("OT_FREELOOK", "spring");     // the right stick turns the camera, which springs back (the desktop launcher's default)
    // test knobs and overrides without a rebuild: KEY=VALUE lines
    std::ifstream extra(root + "env.txt");
    for (std::string line; std::getline(extra, line);) {
        const auto at = line.find('=');
        if (at != std::string::npos && line[0] != '#') set(line.substr(0, at).c_str(), line.substr(at + 1));
    }
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");

    std::string arguments[] = {"opentony_spike", data + "thawk2_static.img", "libopentony_standalone.so", "-", data + "empty.tsv"};
    char* argv[] = {arguments[0].data(), arguments[1].data(), arguments[2].data(), arguments[3].data(), arguments[4].data(), nullptr};
    const int status = ot_spike_main(5, argv);
    std::fflush(nullptr);
    ::_exit(status);   // the game's globals do not start over: the process ends with it
}

// ---- the touch overlay's pad (PadOverlay.java): an SDL virtual gamepad, so the game sees an ordinary one ----
namespace {
SDL_JoystickID g_virtual = 0;
SDL_Joystick* g_joystick = nullptr;
}  // namespace

// buttons: bits numbered as SDL_GamepadButton; the triggers are pressed or not
extern "C" JNIEXPORT void JNICALL Java_org_opentony_app_PadOverlay_nativePad(JNIEnv*, jclass, jint buttons, jboolean left, jboolean right, jint lx, jint ly, jint rx, jint ry) {
    if ((SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD) == 0) return;
    if (g_joystick == nullptr) {
        SDL_VirtualJoystickDesc description;
        SDL_INIT_INTERFACE(&description);
        description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        description.naxes = SDL_GAMEPAD_AXIS_COUNT;
        description.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        description.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;   // without the masks it gets no gamepad mapping
        description.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
        description.name = "Touch pad";
        g_virtual = SDL_AttachVirtualJoystick(&description);
        g_joystick = g_virtual != 0 ? SDL_OpenJoystick(g_virtual) : nullptr;
        if (g_joystick == nullptr) return;
    }
    for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT; ++button) SDL_SetJoystickVirtualButton(g_joystick, button, (buttons >> button) & 1);
    const jint sticks[] = {lx, ly, rx, ry};   // SDL_GAMEPAD_AXIS_LEFTX.. RIGHTY, the first four
    for (int axis = 0; axis < 4; ++axis) SDL_SetJoystickVirtualAxis(g_joystick, axis, static_cast<Sint16>(sticks[axis]));
    // a trigger's rest is the axis' minimum
    SDL_SetJoystickVirtualAxis(g_joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, left ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN);
    SDL_SetJoystickVirtualAxis(g_joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, right ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN);
}
