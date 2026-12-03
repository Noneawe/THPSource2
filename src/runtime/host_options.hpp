// What the program hosting the runtime asks of it, kept apart from the ported game code: every value is the game's own behaviour until a host sets it (the
// standalone does from the player's options, standalone_options.cpp). Gates and scenarios never set one.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace opentony::runtime {

struct HostOptions {
    // Fixes of the retail game's own mistakes, the kind a player never chooses (OT_RETAIL_FIXES: the launcher always sets it, as it does OT_VEHICLE_SOUND_FIX; unset, as in
    // every gate and scenario, the game is retail's). Each use names the mistake it corrects.
    bool retail_fixes = false;
    bool unlock_movies = false;   // the movie list (OptionsScreen::movie_unlocked) offers every movie that exists, not only those the career has earned
    bool disable_controls = false;   // Options > Player and Display controls (the pad and key mapping screens) are greyed and answer with the error sound: the player's launcher has its own
    // The main menu wheel's Multiplayer entry (row 0, answer 0x27, the network lobby) is dimmed and answers with the error sound: retail's own state for it with no second
    // pad (MainMenu::poll_to, wheel_update). The network game does not work; the launcher has the Split Screen.
    bool disable_multiplayer = false;
    int default_camera = 0;       // the in-level camera the game starts each level on: 0 its first position, 1 the second (the one the pad's view toggle switches to)
    // What the host asks of the level in play, answered by the front end's update (FrontScreens::update) at its next frame; the game's own behaviour with none:
    //   1 pause: puts up the pause menu as the Start button does (the window lost its focus)
    //   2 retry: pause, then take the pause menu's Retry choice on its first frame (the retry hotkey), so the pause set-up and tear-down are retail's own
    //   3 retry, menu up (set by the update itself)
    int request = 0;
    // The launcher's quick start (OT_QUICK_START): the player is kept out of anything that writes the save file or leads back to the shell. The end-of-run menu's Level
    // Select, Update save file, Save Career and Spend Some Cash lines and the replay menus' Save Replay are greyed (CMenu's own "cannot be chosen", the cursor passes over them), the
    // career's "Save Career?" questions after an unlock message are answered No without being asked, and the pause menu has a Quit line: Quit there or on the end-of-run
    // menu, once confirmed, sets quit_to_launcher, and the host ends the program at its next poll (the launcher comes back, as with the Quit hotkey).
    bool quick_play = false;
    bool quit_to_launcher = false;
    // The launcher's Split Screen (OT_SPLIT_SCREEN; docs/LAUNCHER.md "Split Screen"): a quick play of one of the game's own two-player modes. The game's split screen is
    // switched off by CoreKit::display, which writes layout 0 to the viewport word every frame; with split_screen it keeps the word LaunchGame set (never one it did not:
    // Horse's one view has a single skater, and a second view of a null player faults). LaunchGame sets split_layout (1 side by side, 2 top / bottom) where retail sets 1.
    // The rules the game asks for in the level are answered before it: split_time (ticks, 0: the game asks) goes to 0x005685fc with the time select's flag 0x00568618 set,
    // and split_word (Horse, 1..10 letters, empty: the game asks) to the word entry's words with 0x0056a8c0 set. The results screen of Trick Attack, Graffiti and Tag goes
    // to the end-of-run menu (Retry plays again, Quit goes back to the launcher) instead of the shell, and the end menu's Main Menu is greyed.
    // The level's music plays as in a single session (CoreKit::game_level_loop and game_display; retail stops it in modes 5..9).
    bool split_screen = false;
    int split_layout = 1;
    std::uint32_t split_time = 0;
    std::string split_word;
    // Called once a frame by CoreKit::game_display just before the level is drawn, when set (the Split Screen's new modes, standalone_split.cpp): the input poll comes
    // before the frame's play, so a score word the host keeps would otherwise be drawn for one frame as the play left it (a landed line's points added). Null: nothing.
    void (*before_level_draw)() = nullptr;
    // The Split Screen's Gap Hunt: the score block's label reads GAPS (text where the SCORE sprite goes; Panel::display_score). Its number is the score
    // word, which the host keeps at the gaps found.
    bool hud_gaps_label = false;
    // The Split Screen's Combo Duel and Gap Hunt keep the score word themselves (before_level_draw): the HUD's score lets a landed line's points run out a step a frame
    // (the trick's points under its name show as long as ever) without adding them to the word, or the number would flash up by a step at each landing.
    bool hud_score_kept = false;
    // The goals screen (the career's level checklist, GoalScreens::goals_run) is up and waiting for the player. A Goals Speed Run waits there for Play instead of passing
    // the screen by itself (standalone_options.cpp); its clock starts once the screen is gone. In a quick start the screen's Back goes to the launcher, not to the shell.
    bool goals_screen_up = false;
    // The quick start's Goals Speed Run (OT_QUICK_MODE=speedrun): a career run whose clock counts up (the skater's +0x2cc8 holds the time so far, the count-up byte
    // 0x029da3a4 set: retail's own mode of the clock, standalone_options.cpp writes both every poll). Panel::display_holding draws it without the last-ten-seconds flash
    // and beep, which retail's count-up keeps from the countdown and which would sound in the run's first ten seconds.
    bool speed_run = false;
    // The quick start's Competition Session (OT_QUICK_MODE=competition), on any level (the host marks the level a contest for the session):
    //   judge_level   the level whose judging Competition::judge_score uses (its three score thresholds and its deduction rule), -1 the level in play: 7, The Bullring.
    //                 Set, GoalScreens::loading_start gives a contest that is not one of the three the plain loading picture (retail leaves its lines unset there)
    //   hold_intro    the level has no point for the competition's opening shot (its record's position and turns are all 0, as on every level that is not a contest but
    //                 Chopper Drop): CameraKit::point_mode keeps the shot where the first frame put it, behind the skater, instead of swinging in from the world's origin
    int judge_level = -1;
    bool hold_intro = false;
    // The custom soundtrack plays (standalone_music.cpp): the pause menu's Sound > TRACK line (FrontScreens::display, status 0x2f) shows "--" in place of the game's track
    // number, which names a disc track the playlist has replaced. The line still skips songs
    bool custom_soundtrack = false;
    bool hide_hud = false;        // the in-level HUD (Panel::display) is not drawn: its code still runs, only its draws are dropped (screenshots and video)
    // The game's own pointer (the arrow NetGame::mouse_draw_cursor draws in the menus) is not drawn: a pad was the last device used. The host sets it on a pad button or a
    // stick or trigger pushed, and clears it when the mouse moves or a mouse button goes down (standalone_platform.cpp). Only the draw is dropped: the pointer's position, its
    // drag state and the menus' hit tests go on as retail's.
    bool pointer_hidden = false;
    bool grind_meter = false;     // a horizontal balance bar is drawn while a skater grinds (CoreKit::display): the PlayStation game's, which the PC game's panel code has but never calls
    bool draws_muted = false;    // DrawKit::walk sets it while it takes a hidden packet: the packet is walked as usual (its state carries on) but DrawKit::emit draws nothing
    // The HUD's polygons are packets written to the polygon arena and drawn later, when the frame's ordering table is walked: the arena range Panel::display wrote with hide_hud
    // on, [begin, end), which DrawKit::walk does not draw. Cleared when the frame is presented. (Read only inside the runtime's own module: the video layer is another DLL with its own copy.)
    std::vector<std::pair<std::uint32_t, std::uint32_t>> hidden_packets;
    // The in-level HUD's layout (the launcher's "HUD anchor", "HUD size" and "HUD margin"). With none of the three asked for the HUD is drawn as it always was (4:3 in the
    // middle of a wide picture). Otherwise Panel::display records each of its elements (the score block, the switch icon, the clock, ...) as a group of arena packets, and
    // DrawKit::fit_flat places a group about one point: a left element hugs the picture's left edge, a right one its right edge, the rest stay where they are, and
    // `hud_scale` grows or shrinks the element about that point. Cleared when the frame is presented; read only inside the runtime's own module, like hidden_packets.
    bool hud_anchor = false;      // elements near an edge of the retail layout go to that edge of the (wide) picture
    float hud_scale = 1.0f;       // 1 is the game's size
    float hud_margin = 0.0f;      // the part of the picture's width and height kept clear at the edge an element is anchored to (a TV's overscan)
    [[nodiscard]] bool hud_layout() const { return hud_anchor || hud_scale != 1.0f || hud_margin > 0.0f; }
    struct HudGroup {
        std::uint32_t begin = 0;    // the arena range [begin, end) of the element's packets
        std::uint32_t end = 0;
        float fx = 0.5f;            // where Panel::display put the element, as a part of the picture's width and height (its x of 512 and y of 240 PlayStation units)
        float fy = 0.5f;
        int half = 0;               // the Split Screen side by side: 1 the element is in the left half's view, 2 the right's (placed within that half); 0 the whole picture
        float lay_fx = -1.0f;       // where it is laid out, if not at fx (a part of the width): the right player's score, drawn where the game puts it, is placed as the left one's
        bool placed = false;        // the point below is known (worked out by the first of its primitives that is drawn)
        float from_x = 0.0f;        // the element's point in the game's own layout, and where it goes: x' = to_x + (x - from_x) * scale, the same for y
        float to_x = 0.0f;
        float from_y = 0.0f;
        float to_y = 0.0f;
    };
    std::vector<HudGroup> hud_groups;
    // Panel::display sets it while the horse game's words are drawn into a laid-out HUD (Horse_DisplayWords draws both players' at once): the words then record each
    // player's label and letters as an element of its own, so the second player's follow the right edge as the first's follow the left, instead of riding along with the
    // first's group into the clock. Read only inside the runtime's own module, like hud_groups.
    bool hud_horse_words = false;
    // The host's own banner messages that are laid out with the HUD (the song's name, standalone_music.cpp): Mess::display records a message whose text is at `text` as one
    // more element of hud_groups about (x, y) in the 512 x 240 units of the layout, so on a wide picture it follows the anchor, size and margin like the score does. The
    // game's own messages are not touched. Set once by the host; read only inside the runtime's own module, like hud_groups.
    struct HudMessage {
        std::uint32_t text = 0;
        std::int32_t x = 0;
        std::int32_t y = 0;
    };
    std::vector<HudMessage> hud_messages;
    int detail_distance = 100;    // percent of the distance at which an object takes its rougher model or is dropped (RenderKit::render_objects); 100 is the game's
    bool sky_behind_yon = false;  // the background (the sky) is drawn at the far plane when that is beyond the game's fixed depth (background_depth); set with the player's fog distance
    float item_reach_scale = 0.0f;   // the player's fog distance as a multiple of the level's (0: the game's): the reach of a power-up (cash, letters, goal items; item_reach)
    // A level's trigger script hides whole areas of its geometry with boxes (CoreKit::update_visibility_bounds, TRG command 0x8d) and shows them again as the skater rides
    // through a trigger: with the game's fog they lie at or past the fog, with it pushed out or off a block of the city appears in one frame (NYC, 8 seconds from the start).
    // With draw_hidden_areas (set with the player's fog distance) the environment objects the boxes hid are drawn anyway (M3dKit::cull_objects_to_view, while the polygon
    // arena has room); `area_hidden` is each one's flag word as the boxes wrote it, so an object whose word another writer has changed since (a goal's crates and items share
    // the bits) keeps the game's rule, and so does an object a box drawn tight round it hid (area_sized_box: Hangar's chopper debris, hidden until the chopper comes through
    // the roof). Cleared at each level clean-up (CoreKit::init_cleanup).
    bool draw_hidden_areas = false;
    std::unordered_map<std::uint32_t, std::uint16_t> area_hidden;
    // A traffic car's road can leave the level where the game's fog hid it: New York's two elevated trains run off the far end of the track, climb to a node 6600 units
    // above anything in the level and dive back to the start of the track. With hide_traffic_sky_legs (set with the player's fog distance) a car is not drawn while the
    // segment it drives (its node, +0x1dc, to the node that names) has an end above the level's ceiling: kSkyLegMargin over the highest restart or rail point of the TRG
    // (traffic_on_sky_leg). Only the drawing changes: the car moves, sounds and records its position as the game's. `sky_records` / `sky_count` are the TRG the ceiling
    // was taken from (its record table and count; 0: none yet), cleared at each level clean-up (CoreKit::init_cleanup).
    bool hide_traffic_sky_legs = false;
    std::uint32_t sky_records = 0;
    std::uint32_t sky_count = 0;
    bool sky_has_ceiling = false;
    std::int32_t sky_ceiling = 0;
    // The polygon arena (RenderKit::db_init): each of its two buffers is poly_buffer_scale times the game's size, so the far scenery the options above add does not reach
    // the three-quarters guards of render_objects and cull_objects_to_view (School II with fog off filled 94% of retail's). At 1, retail: the area comes from the game's
    // heap. Above 1 it comes from the guest heap (the C runtime's operator new), outside the game's heap, kPolyBufferPad bytes longer. The standalone sets it once at its
    // boot (poly_buffer_scale_for). `poly_buffer_area_scale` is the scale of the area db_init holds: 0 while that is the game's own, or there is none.
    int poly_buffer_scale = 1;
    int poly_buffer_area_scale = 0;
    // With an enlarged area held, a polygon that finds the arena full is dropped (RenderKit::model_allocate_polygon) instead of stopping the program, as retail's overflow would. Faces
    // dropped since the level began, and whether retail's message was logged for this level (once). Cleared by CoreKit::init_cleanup. Never touched at poly_buffer_area_scale <= 1.
    std::uint32_t poly_overflows = 0;
    bool poly_overflow_logged = false;
};

inline HostOptions& host_options() {
    static HostOptions options;
    return options;
}

// A level-of-detail distance as the game works it out, stretched by HostOptions::detail_distance. At 100 it is the same value (no arithmetic); the product is made after the
// game's own 16-bit narrowing, so a large percentage cannot wrap, and is held to what a 32-bit compare can take.
inline std::int32_t detail_reach(std::int32_t limit) {
    const std::int64_t percent = host_options().detail_distance;
    if (percent == 100) {
        return limit;
    }
    const std::int64_t wide = static_cast<std::int64_t>(limit) * percent / 100;
    return static_cast<std::int32_t>(wide > INT32_MAX ? INT32_MAX : (wide < INT32_MIN ? INT32_MIN : wide));
}

// One limit of the box around the camera outside which an object is not drawn (M3dKit::cull_objects_to_view: -32767 and 32767 world units on each axis, the reach of the GTE's 16-bit
// vector), stretched by HostOptions::detail_distance when `room` (the polygon arena has room). At 100, or without room, the game's value. A distant block of School II sits 32800 to
// 34600 units from the start and came in object by object as the skater rode up to the first planter. RenderKit::render_objects rotates the position of an object past 16 bits
// in 64-bit arithmetic (the GTE would wrap it).
// The distance from the skater within which a power-up (cash, the letters, a goal's items) is shown (WorldKit::powerup_update). Retail's is the level's fog far distance unscaled, so
// with the far plane pushed out (yon = that distance times the fog scale) the item pops in well inside the drawn scenery (School II's cash). With the player's fog distance it is
// stretched by the same scale; at 0 (unset) or 1 and below, the game's value.
inline std::uint32_t item_reach(std::uint32_t limit) {
    const float scale = host_options().item_reach_scale;
    if (!(scale > 1.0f)) {
        return limit;
    }
    const double reach = static_cast<double>(limit) * scale;
    return reach >= 4294967295.0 ? 0xffffffffu : static_cast<std::uint32_t>(reach);
}

inline float cull_reach(float limit, bool room) {
    const int percent = host_options().detail_distance;
    if (percent == 100 || !room) {
        return limit;
    }
    return static_cast<float>(static_cast<double>(limit) * percent / 100.0);
}

// The depth the background's polygons (the sky: RenderKit::model_classify_depth, depth mode 4) are moved back by before the reciprocal is taken. Retail's is a fixed 16380, and the sky
// writes depth, so a world surface farther than that loses the depth test to the sky and is cut off with a hard edge that moves as the camera does. At the game's fog distances the
// far plane (yon) is nearer than 16380 and fog hides the cut; with fog pushed out or off it shows (School II's far buildings from the first planter). With sky_behind_yon the
// sky is put at the far plane when that is the farther: the same value whenever yon <= 16380, so the game's own fog distances are untouched. The draw order is the same either
// way (the bucket is held at its last, 0xfff, from 16380 on).
inline float background_depth(float forced, float yon) {
    return host_options().sky_behind_yon && yon > forced ? yon : forced;
}

// The polygon arena's scale (HostOptions::poly_buffer_scale) from the standalone's options. `requested` is OT_POLY_BUFFER: a whole number, held to 1 (retail) ..
// kPolyBufferScaleMax. Unset, empty or not a number: kPolyBufferScaleAuto when an option draws beyond retail (`beyond_retail`: a detail distance not 100, or a fog
// distance of the player's), else 1.
inline constexpr int kPolyBufferScaleMax = 16;
inline constexpr int kPolyBufferScaleAuto = 4;           // School II's 94% of retail's arena becomes about 24%; the guards then trip at three times retail's whole arena
inline constexpr std::uint32_t kPolyBufferPad = 0x100;   // a loose check (cursor < end, then a 0xc0-byte slot) can write past the second buffer's end, as retail's can
inline int poly_buffer_scale_for(const char* requested, bool beyond_retail) {
    const int automatic = beyond_retail ? kPolyBufferScaleAuto : 1;
    if (requested == nullptr || *requested == '\0') {
        return automatic;
    }
    int value = 0;
    for (const char* c = requested; *c != '\0'; ++c) {
        if (*c < '0' || *c > '9') {
            return automatic;
        }
        value = value > kPolyBufferScaleMax ? value : value * 10 + (*c - '0');
    }
    return value < 1 ? 1 : (value > kPolyBufferScaleMax ? kPolyBufferScaleMax : value);
}

// The bits of an object's flag word (+4) that hide it: 0x01 for the first skater's view, 0x40 for the second's (both in a one-player game).
inline constexpr std::uint16_t kAreaHiddenBits = 0x41;

// The same command (TRG 0x8d) also hides single objects until an event shows them: Hangar's chopper debris and roof pieces (boxes 166 and 372 units across) wait at the
// start for the chopper to come through the roof, NYC's, Philadelphia's and the 34-unit cubes of Marseille, Venice and others hold one object each. Those boxes are drawn
// tight round the object; an area's are the size of a room or a block. A box whose narrower side across the ground (x or z) is under kAreaBoxMinSide hides an object, and the
// game's rule stays for it. Every level's boxes (2026-11): objects at most 373 across, areas at least 830 (Hangar's), nearly all over 1500.
inline constexpr std::int32_t kAreaBoxMinSide = 512;
inline bool area_sized_box(std::int32_t min_x, std::int32_t min_z, std::int32_t max_x, std::int32_t max_z) {
    const std::int64_t x = static_cast<std::int64_t>(max_x) - min_x;
    const std::int64_t z = static_cast<std::int64_t>(max_z) - min_z;
    return x >= kAreaBoxMinSide && z >= kAreaBoxMinSide;
}

// CoreKit::update_visibility_bounds has written `flags` to the environment object at `object`: remember it while it hides the object (HostOptions::draw_hidden_areas only),
// when the box that did is an area's (`area`: area_sized_box); a box round a single object makes it forgotten, so the game's rule decides.
inline void note_area_visibility(std::uint32_t object, std::uint16_t flags, bool area = true) {
    HostOptions& o = host_options();
    if (!o.draw_hidden_areas) {
        return;
    }
    if (area && (flags & kAreaHiddenBits) != 0) {
        o.area_hidden[object] = static_cast<std::uint16_t>(flags & 0x7fff);
    } else {
        o.area_hidden.erase(object);
    }
}

// The object at `object` is outside the view only because of `hit` (its flag word `flags` met the cull's mask in those bits), and the area boxes are what hid it, its word
// unchanged since: M3dKit::cull_objects_to_view goes on to test it against the view as any other.
inline bool hidden_only_by_area(std::uint32_t object, std::uint16_t flags, std::uint16_t hit) {
    const HostOptions& o = host_options();
    if (!o.draw_hidden_areas || (hit & ~kAreaHiddenBits) != 0) {
        return false;
    }
    const auto found = o.area_hidden.find(object);
    return found != o.area_hidden.end() && found->second == (flags & 0x7fff);
}

// HostOptions::hide_traffic_sky_legs. The TRG's record table and count are at kTrgRecords and kTrgRecordCount; a record starts with its type (a short). Height is y,
// whole units, and smaller is higher (the game's y points down). Every level's TRG (2026-11): only New York's trains have a node above the ceiling, 9770 up against
// its highest rail point at 3116; every other car's road (School II, Marseille, Philadelphia, the Bullring) stays below its level's highest restart or rail point.
inline constexpr std::uint32_t kTrgRecords = 0x0056e210;
inline constexpr std::uint32_t kTrgRecordCount = 0x0056e214;
inline constexpr std::int32_t kSkyLegMargin = 2048;
inline constexpr std::uint32_t kSkyMaxRecords = 0x10000;

// The y of record `index` (as TRG_DecodeNodePosition, 0x004c8650, finds it, for the types a road or the ceiling uses: a baddy (1), a point (3), a restart (8), a rail
// point (10, and 11 once the level has built its rails from it), a road point (0x3e8, 0x3e9)); false for any other type or index. `read(address, bytes)` answers 1, 2 or 4 bytes of guest memory, zero-extended.
template <class Read>
bool trg_record_height(const Read& read, std::uint32_t records, std::uint32_t count, std::uint32_t index, std::int32_t& y) {
    if (index >= count) {
        return false;
    }
    const std::uint32_t record = read(records + 4 * index, 4);
    const std::uint32_t type = read(record, 2);
    std::uint32_t at = 0;
    if (type == 1) {
        at = record + 2 * read(record + 6, 2) + 8;
        for (int guard = 0; read(at, 1) != 0xff; ++at) {
            if (++guard > 0x400) {
                return false;
            }
        }
        at = (at + 4) & ~3u;
    } else if (type == 3 || type == 8 || type == 10 || type == 11 || type == 0x3e8 || type == 0x3e9) {
        at = (record + 2 * read(record + 2, 2) + 7) & ~3u;
    } else {
        return false;
    }
    y = static_cast<std::int32_t>(read(at + 4, 4));
    return true;
}

// The first link of record `index` (TRG_GetNodeLinks, 0x004c8550: after the baddy's six bytes, a point's or road point's two), when it has one.
template <class Read>
bool trg_first_link(const Read& read, std::uint32_t records, std::uint32_t count, std::uint32_t index, std::uint32_t& next) {
    if (index >= count) {
        return false;
    }
    const std::uint32_t record = read(records + 4 * index, 4);
    const std::uint32_t type = read(record, 2);
    const std::uint32_t links = type == 1 ? record + 6 : (type == 3 || type == 0x3e8 || type == 0x3e9) ? record + 2 : 0;
    if (links == 0 || read(links, 2) == 0) {
        return false;
    }
    next = read(links + 2, 2);
    return next < count;
}

// The car whose road node (+0x1dc) is `node` drives a segment with an end above the level's ceiling (HostOptions::hide_traffic_sky_legs). The ceiling is taken from the
// TRG the first time a level asks.
template <class Read>
bool traffic_on_sky_leg(const Read& read, std::uint32_t node) {
    HostOptions& o = host_options();
    if (!o.hide_traffic_sky_legs) {
        return false;
    }
    const std::uint32_t records = read(kTrgRecords, 4);
    const std::uint32_t count = read(kTrgRecordCount, 4);
    if (records == 0 || count == 0 || count > kSkyMaxRecords) {
        return false;
    }
    if (o.sky_records != records || o.sky_count != count) {
        o.sky_records = records;
        o.sky_count = count;
        o.sky_has_ceiling = false;
        for (std::uint32_t index = 0; index < count; ++index) {
            const std::uint32_t type = read(read(records + 4 * index, 4), 2);
            std::int32_t y = 0;
            if ((type == 8 || type == 10 || type == 11) && trg_record_height(read, records, count, index, y) && (!o.sky_has_ceiling || y < o.sky_ceiling)) {
                o.sky_ceiling = y;
                o.sky_has_ceiling = true;
            }
        }
        if (o.sky_has_ceiling) {
            o.sky_ceiling -= kSkyLegMargin;
        }
    }
    std::uint32_t next = 0;
    std::int32_t from = 0;
    std::int32_t to = 0;
    return o.sky_has_ceiling && trg_first_link(read, records, count, node, next) && trg_record_height(read, records, count, node, from) &&
           trg_record_height(read, records, count, next, to) && (from < o.sky_ceiling || to < o.sky_ceiling);
}

}  // namespace opentony::runtime
