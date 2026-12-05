// The launcher's Split Screen (docs/LAUNCHER.md, "Split Screen"; the plan: Splitscreen.md): a quick play of one of the game's own two-player modes, started from the
// launcher's own page instead of the game's menus. Nothing here runs without OT_SPLIT_SCREEN, which the launcher sets only for a Split Screen launch (with OT_QUICK_START
// for the level and player one's skater, OT_P1_INPUT and OT_P2_INPUT for the two players' devices); every gate and scenario runs without it.
//
// OT_SPLIT_SCREEN = a comma list of key=value:
//   mode=4|5|7|8|9      the game's two-player mode: 4 Free Skate, 5 Trick Attack, 7 Horse, 8 Graffiti, 9 Tag (the shell's front mode 0x00561c74)
//   mode=combo|gaps     the new modes (SS5, SS6), each Trick Attack with what a player's score is: Combo Duel, the biggest single combo (the skater's own best combo,
//                       +0x178); Gap Hunt, the different gaps landed (split_rounds.hpp, GapCounter). Each poll the score word (+0x16c) is kept on it, so the game's
//                       HUD shows it and its GAME OVER judges it (split_each_poll)
//   layout=side|stack   side by side (the game's layout 1) or top / bottom (2); Horse plays on one full screen whatever it says
//   p2=SKATER:LOOK      player two's skater row (0..19) and style (0..3)
//   hcap=A:B            the two handicaps, -7..5 (0x0056a2f0 / 0x0056a2f4, added to every stat level; the launch sets every level to 8, so the launcher sends -7..0)
//   time=1|2|5|10       Trick Attack, Graffiti and Tag's time limit in minutes (the in-level time select is not shown)
//   word=HORSE          Horse's word, 1 to 10 letters A to Z (the in-level word entry is not shown)
//   tricks=<106 hex>    player two's trick set (OT_QUICK_TRICKS's form); player one's is OT_QUICK_TRICKS
// OT_SPLIT_RESULT = a file each round that ends on the game's results screen is appended to (split_rounds.hpp), for the launcher's Last run card
// OT_P1_INPUT = keyboard+pad1 (unset: retail's, the keyboard and the first controller) | keyboard | pad1 | pad2
// OT_P2_INPUT = pad1 | pad2 | keys:<14 fields> (the second key set: the actions in [KEYBOARD]'s order, JUMP GRIND GRAB KICK SPINLEFT NOLLIE SPINRIGHT SWITCH PAUSE
//               CAMERA UP DOWN LEFT RIGHT, each up to three DirectInput key codes in hex joined by '+', fields separated by ',')
#pragma once

#include "input.h"

#include <cstdint>
#include <string>

namespace opentony::kitdll {

enum class SplitVariant { none, combo, gaps };

struct SplitOptions {
    bool active = false;
    std::uint32_t mode = 4;           // the game's mode (Trick Attack for the new modes)
    SplitVariant variant = SplitVariant::none;
    std::string mode_word = "4";      // as OT_SPLIT_SCREEN gave it, for the rounds' file
    int layout = 2;
    int p2_skater = 1;
    int p2_look = 0;
    int handicap[2] = {0, 0};
    std::uint32_t time_ticks = 0;     // 0: the game asks
    std::string word;                 // empty: the game asks
    bool has_p2_tricks = false;
    std::uint8_t p2_tricks[0x35] = {};
};
const SplitOptions& split_options();   // read once (with the game's options: standalone_options.cpp read_options), and host_options() set from it

// The two-player launch at the quick start's level select (after player one's skater): the mode, player two's slot and style, the handicaps, the trick sets
// (each player's set to their own skater's career record). `select(character, player)` is SkaterManager_SelectCharacterChecked.
void split_level_select(void (*select)(std::uint32_t character, std::uint32_t player), const std::uint8_t* p1_tricks);
std::uint8_t split_two_player_byte();   // the shell's two-player byte (0x00561c70) for the mode: 1 for Free Skate and Horse, 0 for the rest (it sends them to the network form)

// The devices (standalone_platform.cpp). Player one's controller is the one the game's joystick wrapper reads (-1: none, player one is on the keyboard only); before
// the bindings the keys that are not player one's are hidden from the game's chords while a player skates; after them port 1's mask is player two's (Horse: port 0
// is the mask of the player whose turn it is), and the keys come back for everything else that reads them.
int split_p1_pad();
void split_before_bindings();
void split_after_bindings(const OtHalInputState& state);
int split_rumble_pad(std::uint32_t port);
// Every poll (options_each_poll): the new modes' score words, and a line in OT_SPLIT_RESULT for each round that reaches the game's results (modes 5, 8, 9 and the new ones)
void split_each_poll();   // the controller a port's rumble goes to, -1 none (without the split screen: pad 0 for port 0, as before)

}  // namespace opentony::kitdll
