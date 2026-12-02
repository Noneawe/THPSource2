// The launcher's Split Screen (standalone_split.hpp; docs/LAUNCHER.md, "Split Screen").
#include "standalone_split.hpp"

#include "guest_arena.hpp"
#include "../../runtime/host_options.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

namespace opentony::kitdll {

// standalone_platform.cpp: a controller as the game's joystick wrapper would see it (the twelve buttons numbered as [JOYPAD] counts them, the stick or d-pad in -1000..1000)
void pad_joystick_view(const OtHalGamepadState& pad, bool (&pressed)[12], std::int32_t& x, std::int32_t& y);

namespace {

template <typename T>
volatile T& retail(std::uint32_t address) {
    return *arena::host<volatile T>(address);
}

constexpr std::uint32_t kKeyBytes = 0x006a43e4;        // the keyboard wrapper's 256 key bytes (bit 7 down)
constexpr std::uint32_t kActionMask = 0x006a3f1c;      // the pending masks of port 0 and port 1 (PCInput_BuildActionMask)
constexpr std::uint32_t kControlMode = 0x006a6964;     // 0 while a player skates; the menus set another
constexpr std::uint32_t kPortSelect = 0x006a3d28;      // the port build_action_mask writes in control mode 0
constexpr std::uint32_t kPlayerPort = 0x0056a888;      // and in the others
constexpr std::uint32_t kGameMode = 0x00533f38;        // the level's game mode: 7 Horse
constexpr std::uint32_t kHorseTurn = 0x0056a854;       // Horse: whose turn it is (0, 1)
constexpr std::uint32_t kJoystickEnabled = 0x0054ace0;
constexpr std::uint32_t kHandicaps = 0x0056a2f0;       // two signed words, -5..5
constexpr std::uint32_t kSkaterManager = 0x0056c580;
constexpr std::uint32_t kSlotEntries = kSkaterManager + 4;   // + slot * 0xc: character, custom slot, costume
constexpr std::uint32_t kSlotStride = 0xc;
constexpr std::uint32_t kSkaterRows = 0x0053a3b8;      // 20 rows of 0x170 bytes: a style's model name at +look * 8; +0x15c the locked-style flags
constexpr std::uint32_t kSkaterRowStride = 0x170;
constexpr std::uint32_t kCareerRecords = 0x00568a6c;   // the career record of each character (0x104 bytes): the trick binding block at +0xcc
constexpr std::uint32_t kCareerRecordStride = 0x104;
constexpr std::uint32_t kRecordBindings = 0xcc;

// the actions in [KEYBOARD]'s order (OT_P2_INPUT keys:) and the bit each sets in a port's mask: the PlayStation pad's (X ollie, triangle grind, circle grab, square flip ...),
// as PCInput_BuildActionMask's joystick table and d-pad give them
constexpr std::uint32_t kActionBits[14] = {0x40, 0x10, 0x20, 0x80, 0x4, 0x1, 0x8, 0x2, 0x800, 0x100, 0x1000, 0x4000, 0x8000, 0x2000};
// the game's own [JOYPAD] button numbers for the first ten (the variables PCInput_LoadBindings fills), in the same order
constexpr std::uint32_t kJoypadVariables[10] = {0x0054ae04, 0x0054ae08, 0x0054ae0c, 0x006a6984, 0x0054ae10, 0x0054ae18, 0x0054ae14, 0x0054ae1c, 0x0054ae20, 0x0054ae24};

// a device: the keyboard (with a key set: player one's is the game's own chords) and / or one of the HAL's controllers
struct Device {
    bool keyboard = false;
    int pad = -1;
};

struct State {
    bool read = false;
    SplitOptions options;
    Device p1{true, 0};
    Device p2{false, 1};
    std::uint8_t p2_keys[14][3] = {};
    bool p2_keys_given = false;
    std::uint8_t saved[256] = {};
    bool hidden = false;
} g;

bool parse_pad(const char* text, int& pad) {
    if (std::strcmp(text, "pad1") == 0) {
        pad = 0;
        return true;
    }
    if (std::strcmp(text, "pad2") == 0) {
        pad = 1;
        return true;
    }
    return false;
}

bool parse_tricks(const std::string& text, std::uint8_t (&block)[0x35]) {
    if (text.size() != 2 * sizeof block) {
        return false;
    }
    for (std::size_t k = 0; k < sizeof block; ++k) {
        const std::string pair = text.substr(2 * k, 2);
        char* end = nullptr;
        const unsigned long value = std::strtoul(pair.c_str(), &end, 16);
        if (end == nullptr || *end != '\0') {
            return false;
        }
        block[k] = static_cast<std::uint8_t>(value);
    }
    for (std::size_t k = 0; k < 0x30; ++k) {   // a record index below 0x80 or none; a special's combination one of the 36 or none, set with its trick (parse_trick_block)
        if (block[k] >= 0x80 && block[k] != 0xff) {
            return false;
        }
    }
    for (std::size_t slot = 0; slot < 5; ++slot) {
        const std::uint8_t combo = block[0x30 + slot];
        if ((combo >= 36 && combo != 0xff) || ((combo == 0xff) != (block[0x2b + slot] == 0xff))) {
            return false;
        }
    }
    return true;
}

void read() {
    g.read = true;
    SplitOptions& o = g.options;
    const char* text = std::getenv("OT_SPLIT_SCREEN");
    if (text == nullptr || *text == '\0') {
        return;
    }
    std::string list = text;
    std::size_t at = 0;
    while (at <= list.size()) {
        const std::size_t comma = list.find(',', at);
        const std::string item = list.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        at = comma == std::string::npos ? list.size() + 1 : comma + 1;
        const std::size_t equals = item.find('=');
        if (equals == std::string::npos) {
            continue;
        }
        const std::string key = item.substr(0, equals);
        const std::string value = item.substr(equals + 1);
        if (key == "mode") {
            const int mode = std::atoi(value.c_str());
            if (mode == 4 || mode == 5 || mode == 7 || mode == 8 || mode == 9) {
                o.mode = static_cast<std::uint32_t>(mode);
            }
        } else if (key == "layout") {
            o.layout = value == "side" ? 1 : 2;
        } else if (key == "p2") {
            int skater = -1, look = 0;
            if (std::sscanf(value.c_str(), "%d:%d", &skater, &look) >= 1 && skater >= 0 && skater < 20) {
                o.p2_skater = skater;
                o.p2_look = look >= 0 && look <= 3 ? look : 0;
            }
        } else if (key == "hcap") {
            int a = 0, b = 0;
            if (std::sscanf(value.c_str(), "%d:%d", &a, &b) == 2) {
                o.handicap[0] = a < -5 ? -5 : (a > 5 ? 5 : a);
                o.handicap[1] = b < -5 ? -5 : (b > 5 ? 5 : b);
            }
        } else if (key == "time") {
            // the time select's four choices (FrontScreens::update case 0x33): ticks of 60 a second
            const int minutes = std::atoi(value.c_str());
            o.time_ticks = minutes == 1 ? 0xe2eu : minutes == 2 ? 0x1c3eu : minutes == 5 ? 0x466eu : minutes == 10 ? 0x8cbeu : 0u;
        } else if (key == "word") {
            bool letters = !value.empty() && value.size() <= 10;
            for (const char c : value) {
                letters = letters && c >= 'A' && c <= 'Z';
            }
            if (letters) {
                o.word = value;
            }
        } else if (key == "tricks") {
            o.has_p2_tricks = parse_tricks(value, o.p2_tricks);
        }
    }
    o.active = true;
    if (const char* p1 = std::getenv("OT_P1_INPUT"); p1 != nullptr && *p1 != '\0') {
        if (std::strcmp(p1, "keyboard") == 0) {
            g.p1 = Device{true, -1};
        } else if (int pad = -1; parse_pad(p1, pad)) {
            g.p1 = Device{false, pad};
        }
    }
    if (const char* p2 = std::getenv("OT_P2_INPUT"); p2 != nullptr && *p2 != '\0') {
        if (int pad = -1; parse_pad(p2, pad)) {
            g.p2 = Device{false, pad};
        } else if (std::strncmp(p2, "keys:", 5) == 0) {
            g.p2 = Device{true, -1};
            g.p2_keys_given = true;
            const std::string fields = p2 + 5;
            std::size_t from = 0;
            for (int action = 0; action < 14 && from <= fields.size(); ++action) {
                const std::size_t end = fields.find(',', from);
                const std::string field = fields.substr(from, end == std::string::npos ? std::string::npos : end - from);
                from = end == std::string::npos ? fields.size() + 1 : end + 1;
                std::size_t k = 0, part = 0;
                while (part < field.size() && k < 3) {
                    const std::size_t plus = field.find('+', part);
                    const std::string code = field.substr(part, plus == std::string::npos ? std::string::npos : plus - part);
                    part = plus == std::string::npos ? field.size() : plus + 1;
                    const unsigned long value = std::strtoul(code.c_str(), nullptr, 16);
                    if (value > 0 && value < 256) {
                        g.p2_keys[action][k++] = static_cast<std::uint8_t>(value);
                    }
                }
            }
        }
    }
    if (g.p2.pad >= 0 && g.p2.pad == g.p1.pad) {   // a controller is one player's only: the launcher refuses this; here player one keeps it
        std::printf("split: both players were given controller %d: player two gets none\n", g.p2.pad + 1);
        g.p2.pad = -1;
    }
    runtime::HostOptions& host = runtime::host_options();
    host.split_screen = true;
    host.split_layout = o.layout;
    host.split_time = o.time_ticks;
    host.split_word = o.word;
    std::printf("split: mode %u, layout %s, player two skater %d style %d, handicaps %d %d, time %u ticks, word '%s'; player one %s%s%s, player two %s%s\n", o.mode,
                o.layout == 1 ? "side by side" : "top / bottom", o.p2_skater, o.p2_look, o.handicap[0], o.handicap[1], o.time_ticks, o.word.c_str(),
                g.p1.keyboard ? "keyboard" : "", g.p1.keyboard && g.p1.pad >= 0 ? " + " : "", g.p1.pad >= 0 ? (g.p1.pad == 0 ? "controller 1" : "controller 2") : "",
                g.p2.keyboard ? "keyboard (second key set)" : g.p2.pad == 0 ? "controller 1" : g.p2.pad == 1 ? "controller 2" : "nothing", "");
    std::fflush(stdout);
}

State& state() {
    if (!g.read) {
        read();
    }
    return g;
}

bool p2_key(std::uint8_t code) {
    for (const auto& chord : g.p2_keys) {
        for (const std::uint8_t key : chord) {
            if (key != 0 && key == code) {
                return true;
            }
        }
    }
    return false;
}

// a controller's mask as PCInput_BuildActionMask makes one from the joystick wrapper: the stick or d-pad past half way, and each button the game's [JOYPAD] bindings name
std::uint32_t pad_mask(const OtHalGamepadState& pad) {
    if (pad.connected == 0) {
        return 0;
    }
    bool pressed[12] = {};
    std::int32_t x = 0, y = 0;
    pad_joystick_view(pad, pressed, x, y);
    std::uint32_t mask = 0;
    if (x < -500) {
        mask |= 0x8000;
    } else if (x > 500) {
        mask |= 0x2000;
    }
    if (y < -500) {
        mask |= 0x1000;
    } else if (y > 500) {
        mask |= 0x4000;
    }
    if (retail<std::uint32_t>(kJoystickEnabled) != 0) {
        for (int action = 0; action < 10; ++action) {
            const std::int32_t button = retail<std::int32_t>(kJoypadVariables[action]);
            if (button >= 0 && button < 12 && pressed[button]) {
                mask |= kActionBits[action];
            }
        }
    }
    return mask;
}

// the second key set's mask: an action is down when any of its keys is (SDXKeyboard_KeyIsDown's chord test)
std::uint32_t keys_mask(const std::uint8_t* bytes) {
    std::uint32_t mask = 0;
    for (int action = 0; action < 14; ++action) {
        for (const std::uint8_t key : g.p2_keys[action]) {
            if (key != 0 && (bytes[key] & 0x80) != 0) {
                mask |= kActionBits[action];
            }
        }
    }
    return mask;
}

}  // namespace

const SplitOptions& split_options() { return state().options; }

std::uint8_t split_two_player_byte() {
    const std::uint32_t mode = split_options().mode;
    return mode == 4 || mode == 7 ? 1 : 0;
}

void split_level_select(void (*select)(std::uint32_t character, std::uint32_t player), const std::uint8_t* p1_tricks) {
    const SplitOptions& o = split_options();
    if (!o.active) {
        return;
    }
    retail<std::uint32_t>(0x00561c74) = o.mode;
    retail<std::uint8_t>(0x00561c70) = split_two_player_byte();
    select(static_cast<std::uint32_t>(o.p2_skater), 1);
    const std::uint32_t slot = kSlotEntries + kSlotStride;
    const std::uint32_t character = retail<std::uint32_t>(slot);
    if (character < 20) {   // the style, as options_choose_skater's write_look does for player one: only one the row has and has open
        const std::uint32_t row = kSkaterRows + character * kSkaterRowStride;
        const std::uint32_t flags = retail<std::uint32_t>(row + 0x15c);
        const std::uint32_t look = static_cast<std::uint32_t>(o.p2_look);
        if (retail<std::uint32_t>(row + look * 8) != 0 && !(look == 2 && (flags & 0x08u) != 0) && !(look == 3 && (flags & 0x10u) != 0)) {
            retail<std::uint32_t>(slot + 8) = look;
        }
    }
    retail<std::int32_t>(kHandicaps) = o.handicap[0];
    retail<std::int32_t>(kHandicaps + 4) = o.handicap[1];
    // the trick sets: each to its own player's skater (a career record is a character's, so with the same skater for both, player one's set is the one both get)
    const std::uint32_t p1_character = retail<std::uint32_t>(kSlotEntries);
    const auto write_block = [](std::uint32_t who, const std::uint8_t* block) {
        if (who < 20) {
            for (std::uint32_t k = 0; k < 0x35; ++k) {
                retail<std::uint8_t>(kCareerRecords + who * kCareerRecordStride + kRecordBindings + k) = block[k];
            }
        }
    };
    if (o.has_p2_tricks && character != p1_character) {
        write_block(character, o.p2_tricks);
    }
    if (p1_tricks != nullptr) {
        write_block(p1_character, p1_tricks);
    }
    std::printf("split: two-player launch: mode %u, player two skater %u style %u, handicaps %d %d\n", o.mode, character, retail<std::uint32_t>(slot + 8), o.handicap[0],
                o.handicap[1]);
    std::fflush(stdout);
}

int split_p1_pad() {
    const State& s = state();
    return s.options.active ? s.p1.pad : 0;
}

void split_before_bindings() {
    State& s = state();
    s.hidden = false;
    if (!s.options.active || retail<std::uint32_t>(kControlMode) != 0) {
        return;
    }
    // while a player skates, player one's chords see only player one's keys: none when player one is on a controller only, all but the second key set's when player
    // two is on the keyboard (a key in both sets is player two's)
    const bool hide_all = !s.p1.keyboard;
    const bool hide_p2 = s.p2.keyboard && s.p2_keys_given;
    if (!hide_all && !hide_p2) {
        return;
    }
    volatile std::uint8_t* bytes = arena::host<volatile std::uint8_t>(kKeyBytes);
    for (int code = 0; code < 256; ++code) {
        s.saved[code] = bytes[code];
        if (hide_all || p2_key(static_cast<std::uint8_t>(code))) {
            bytes[code] = 0;
        }
    }
    s.hidden = true;
}

void split_after_bindings(const OtHalInputState& input) {
    State& s = state();
    if (!s.options.active) {
        return;
    }
    static const bool trace = std::getenv("OT_SPLIT_TRACE") != nullptr;   // a line at each change of the words a two-player run goes through, with the poll
    if (trace) {
        static std::uint32_t polls = 0;
        static std::uint32_t last[9] = {~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u};
        const std::uint32_t now[9] = {retail<std::uint8_t>(kKeyBytes + 0x1c), retail<std::uint32_t>(kControlMode), retail<std::uint32_t>(kGameMode), retail<std::uint32_t>(0x00533f3c), retail<std::uint32_t>(0x0056a928),
                                      retail<std::uint32_t>(0x0056a8d0), retail<std::uint32_t>(0x00561bfc), retail<std::uint32_t>(kHorseTurn),
                                      retail<std::uint32_t>(0x0056db5c)};
        if (std::memcmp(now, last, sizeof now) != 0) {
            std::printf("split: poll %u: enter %x control %u mode %u players %u layout %u status %u gstatus 0x%x turn %u it %x\n", polls, now[0], now[1], now[2], now[3], now[4],
                        now[5], now[6], now[7], now[8]);
            std::fflush(stdout);
            std::memcpy(last, now, sizeof now);
        }
        ++polls;
    }
    volatile std::uint8_t* bytes = arena::host<volatile std::uint8_t>(kKeyBytes);
    if (s.hidden) {
        for (int code = 0; code < 256; ++code) {
            bytes[code] = s.saved[code];
        }
        s.hidden = false;
    }
    // the game wrote player one's mask to port 0 (in control mode 0 the port select, in the menus the active player's port: the quick play changes neither)
    const bool menu = retail<std::uint32_t>(kControlMode) != 0;
    if (retail<std::uint32_t>(menu ? kPlayerPort : kPortSelect) != 0) {
        return;
    }
    std::uint32_t p2 = 0;
    if (s.p2.keyboard && s.p2_keys_given && input.focused != 0) {
        std::uint8_t keys[256];
        for (int code = 0; code < 256; ++code) {
            keys[code] = bytes[code];
        }
        p2 = keys_mask(keys);
    }
    if (s.p2.pad >= 0 && static_cast<std::uint32_t>(s.p2.pad) < OT_HAL_MAX_GAMEPADS) {
        p2 |= pad_mask(input.pads[s.p2.pad]);
    }
    std::uint32_t p1 = retail<std::uint16_t>(kActionMask);
    if (!menu && retail<std::uint32_t>(kGameMode) == 7 && (retail<std::uint32_t>(kHorseTurn) & 1) != 0) {
        std::swap(p1, p2);   // Horse: the one skater reads port 0, so on player two's turn port 0 is player two's (the menus read both ports' accept and back)
    }
    retail<std::uint16_t>(kActionMask) = static_cast<std::uint16_t>(p1);
    retail<std::uint16_t>(kActionMask + 2) = static_cast<std::uint16_t>(p2);
}

int split_rumble_pad(std::uint32_t port) {
    const State& s = state();
    if (!s.options.active) {
        return (port & 0xff) == 0 ? 0 : -1;
    }
    std::uint32_t player = port & 0xff;
    if (retail<std::uint32_t>(kGameMode) == 7) {   // Horse: one skater on port 0, played by whoever's turn it is
        player = player == 0 ? retail<std::uint32_t>(kHorseTurn) & 1 : -1u;
    }
    return player == 0 ? s.p1.pad : player == 1 ? s.p2.pad : -1;
}

}  // namespace opentony::kitdll
