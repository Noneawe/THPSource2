// The stats file (docs/LAUNCHER.md, "Stats"; the Stats plan, S2): what the game collects while the player skates, one `visit` line for each visit to a level, with
// `trick` and `record` lines after it. Written by the game (the collector, S3 to S5) and read by the launcher's Stats tab (S6 to S8). Shared by THPSource2.exe
// (64-bit) and the game's DLL (32-bit or 64-bit): the standard library only, no SDL, no Windows calls.
//
// <install>\Saves\stats.tsv, UTF-8, tab separated, the first column of a line its kind:
//
//   # THPSource2 stats v1
//   visit	id	date	mode	level	level_name	skater	skater_name	cheat	seconds	key=value ...
//   visit	1764180273	2026-11-26 21:04:33	free	12	Warehouse	0	Tony Hawk	0	312.5	tricks=41	bails=7	session=1764180200
//   trick	1764180273	kickflip	12	3
//   record	1764180273	top_speed	2110	Warehouse
//
// visit: the id (a number, unique to the visit: the game's start in unix time is a good one), the local date and time of the start, the mode (career, free or
//   single), the level number (0..13, 13 a park editor level) and name, the skater number and name, the cheat mark (1 when a cheat was on: the visit adds to the
//   totals but sets no record), the seconds skated (to the millisecond; level time only, never a pause or a menu), then any number of `key=value` counters. A
//   value is a whole number (distances are in the game's units); the keys are S3 to S5's, and a reader keeps one it does not know. The key `session` is the number
//   the visits of one game start share (the game's start in unix time): sessions are the visits with the same one.
// trick: the visit id, the trick's name, the times it was landed, the times done switch (S5), the times it was in a line that ended in a bail and the times it
//   was that line's last trick (S11; a file of S5 has the first four columns only).
// record: the visit id, the record's key, its value (a whole number, the larger the better) and an optional text. (S4, S5) Two keys are lists, not records:
//   `gap` (value the times landed, text the gap's name; S5) and `goal` (value the milliseconds of skating into the visit, text "N. the goal's words"; S12).
// cells: the visit id, the cell size in game units, then a column "cx,cz,ms" for each ride cell (S13).
// bails: the visit id, then a column "x,z,d" for each bail: where (game units) and what the skater was doing (a letter, Spot::doing) (S13).
//
// The same visit id may appear more than once: **the last `visit` line of an id wins**, and the `trick` and `record` lines after it replace those of the earlier
// ones. That is how the game writes a checkpoint during play without rewriting the file: it only ever appends. `cells` and `bails` are written at fewer
// checkpoints (they are long): the last line of each kind for an id wins, and a later `visit` line without them keeps the earlier ones. A reader skips a kind or a
// column it does not know (a later version's), and a line it cannot read is skipped and counted, never fatal: the file is the player's, plain text they may edit.
#pragma once

#include "launcher/scores.hpp"   // the level and skater names, and the small text helpers

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace opentony::stats {

inline constexpr const char* kMagic = "# THPSource2 stats v1";
inline constexpr const char* kFileName = "stats.tsv";   // not a *.SAV: the memory card's scan of "<Saves>\*.SAV" passes it by
inline constexpr const char* kSessionKey = "session";
inline constexpr const char* kGapKey = "gap";   // a record line per gap landed in the visit: value the times, text the gap's name (S5); not a record
inline constexpr const char* kGoalKey = "goal"; // a record line per career goal got in the visit: value the ms into it, text "N. the goal's words" (S12); not a record
inline constexpr int kLevelCount = opentony::scores::kLevelCount;

struct Trick {
    std::string name;
    std::int64_t landed = 0;
    std::int64_t switched = 0;   // of those, done switch
    std::int64_t bailed = 0;     // times in a line that ended in a bail (S11; 0 in a file written before it)
    std::int64_t bailed_on = 0;  // of those, the line's last trick: the one the skater was doing when they bailed (S11)
};

// Where a visit's skater rode and bailed (S13): ride cells of `cell_size` game units square over x and z, with the time in each, and a spot for each bail
struct Cell {
    std::int32_t cx = 0;   // the cell: floor(x / cell_size), floor(z / cell_size)
    std::int32_t cz = 0;
    std::int64_t millis = 0;
};
struct Spot {
    std::int32_t x = 0;    // game units (Q12 shifted off), y points down so x and z are the ground
    std::int32_t z = 0;
    char doing = '-';      // what the skater was doing at the bail: g ground, m manual, a air, r rail, w wall, l lip, - unknown
};

struct Record {
    std::string key;
    std::int64_t value = 0;
    std::string text;
};

struct Visit {
    std::int64_t id = 0;
    std::string date;            // local date and time of the start, "2026-11-26 21:04:33"
    std::string mode;            // career, free, single (a later version's mode is kept as it is written)
    int level = 0;               // 0..13
    std::string level_name;
    int skater = -1;             // the game's character number, -1 unknown
    std::string skater_name;
    bool cheat = false;          // a cheat was on: the visit counts in the totals and sets no record
    std::int64_t millis = 0;     // time skated
    std::map<std::string, std::int64_t> counters;
    std::vector<Trick> tricks;
    std::vector<Record> records;
    std::int32_t cell_size = 0;  // S13: the ride cells' size in game units (0: none)
    std::vector<Cell> cells;
    std::vector<Spot> bail_spots;
    std::size_t order = 0;       // the place of the visit's first line among the file's visits: the reader's, not written

    std::int64_t counter(const std::string& key) const {
        const auto found = counters.find(key);
        return found == counters.end() ? 0 : found->second;
    }
};

namespace detail {

using opentony::scores::detail::clean;
using opentony::scores::detail::number;
using opentony::scores::detail::split;

// "312.5" as milliseconds, by hand so that the locale never matters: whole seconds with up to three decimals
inline std::optional<std::int64_t> seconds_to_millis(std::string_view text) {
    const std::size_t dot = text.find('.');
    const auto whole = number(text.substr(0, dot));
    if (!whole || *whole < 0 || *whole > 100000000000LL) {
        return std::nullopt;
    }
    std::int64_t millis = *whole * 1000;
    if (dot != std::string_view::npos) {
        std::string_view fraction = text.substr(dot + 1);
        if (fraction.empty() || fraction.size() > 3) {
            return std::nullopt;
        }
        std::int64_t scale = 100;
        for (const char c : fraction) {
            if (c < '0' || c > '9') {
                return std::nullopt;
            }
            millis += (c - '0') * scale;
            scale /= 10;
        }
    }
    return millis;
}

inline std::string millis_to_seconds(std::int64_t millis) {
    if (millis < 0) {
        millis = 0;
    }
    std::string fraction = std::to_string(millis % 1000);
    fraction.insert(0, 3 - fraction.size(), '0');
    return std::to_string(millis / 1000) + "." + fraction;
}

// a counter's key: no tab, line end or '=' (a key is never empty)
inline std::string clean_key(std::string_view key) {
    std::string out = clean(key);
    std::replace(out.begin(), out.end(), '=', '_');
    return out.empty() ? "_" : out;
}

inline std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

}  // namespace detail

inline std::string trick_case(std::string_view name);   // below, with the other rules for a trick's name

inline std::string header_text() { return std::string(kMagic) + "\n"; }

inline std::string format_visit_line(const Visit& v) {
    std::string line = "visit\t" + std::to_string(v.id) + "\t" + detail::clean(v.date) + "\t" + detail::clean(v.mode) + "\t" + std::to_string(v.level) + "\t" +
                       detail::clean(v.level_name) + "\t" + std::to_string(v.skater) + "\t" + detail::clean(v.skater_name) + "\t" + (v.cheat ? "1" : "0") + "\t" +
                       detail::millis_to_seconds(v.millis);
    for (const auto& [key, value] : v.counters) {
        line += "\t" + detail::clean_key(key) + "=" + std::to_string(value);
    }
    return line;
}

inline std::string format_trick_line(std::int64_t visit_id, const Trick& t) {
    return "trick\t" + std::to_string(visit_id) + "\t" + detail::clean(t.name) + "\t" + std::to_string(t.landed) + "\t" + std::to_string(t.switched) + "\t" +
           std::to_string(t.bailed) + "\t" + std::to_string(t.bailed_on);
}

inline std::string format_cells_line(std::int64_t visit_id, std::int32_t cell_size, const std::vector<Cell>& cells) {
    std::string line = "cells\t" + std::to_string(visit_id) + "\t" + std::to_string(cell_size);
    for (const Cell& c : cells) {
        line += "\t" + std::to_string(c.cx) + "," + std::to_string(c.cz) + "," + std::to_string(c.millis);
    }
    return line;
}

inline std::string format_bails_line(std::int64_t visit_id, const std::vector<Spot>& spots) {
    std::string line = "bails\t" + std::to_string(visit_id);
    for (const Spot& s : spots) {
        const char d = (s.doing >= 'a' && s.doing <= 'z') ? s.doing : '-';
        line += "\t" + std::to_string(s.x) + "," + std::to_string(s.z) + "," + std::string(1, d);
    }
    return line;
}

inline std::string format_record_line(std::int64_t visit_id, const Record& r) {
    return "record\t" + std::to_string(visit_id) + "\t" + detail::clean_key(r.key) + "\t" + std::to_string(r.value) + (r.text.empty() ? "" : "\t" + detail::clean(r.text));
}

// A visit with its trick and record lines: one checkpoint as the text to append, every line ending in a line end
inline std::string format_visit(const Visit& v) {
    std::string text = format_visit_line(v) + "\n";
    for (const Trick& t : v.tricks) {
        text += format_trick_line(v.id, t) + "\n";
    }
    for (const Record& r : v.records) {
        text += format_record_line(v.id, r) + "\n";
    }
    if (v.cell_size > 0 && !v.cells.empty()) {
        text += format_cells_line(v.id, v.cell_size, v.cells) + "\n";
    }
    if (!v.bail_spots.empty()) {
        text += format_bails_line(v.id, v.bail_spots) + "\n";
    }
    return text;
}

// One `visit` line as a visit (its tricks and records empty); nothing when it cannot be read. The id, the level and the seconds must be there and valid.
inline std::optional<Visit> parse_visit_line(const std::vector<std::string_view>& f) {
    if (f.size() < 10 || f[0] != "visit") {
        return std::nullopt;
    }
    const auto id = detail::number(f[1]);
    const auto level = detail::number(f[4]);
    const auto millis = detail::seconds_to_millis(f[9]);
    if (!id || *id < 0 || !level || *level < 0 || *level >= kLevelCount || !millis || f[3].empty()) {
        return std::nullopt;
    }
    Visit v;
    v.id = *id;
    v.date = std::string(f[2]);
    v.mode = std::string(f[3]);
    v.level = static_cast<int>(*level);
    v.level_name = f[5].empty() ? opentony::scores::level_name(v.level) : std::string(f[5]);
    const auto skater = detail::number(f[6]);
    v.skater = skater && *skater >= 0 && *skater < 1000 ? static_cast<int>(*skater) : -1;
    v.skater_name = f[7].empty() ? opentony::scores::skater_name(v.skater) : std::string(f[7]);
    v.cheat = f[8] == "1";
    v.millis = *millis;
    for (std::size_t k = 10; k < f.size(); ++k) {
        const std::size_t eq = f[k].find('=');
        if (eq == std::string_view::npos || eq == 0) {
            continue;   // not a counter: a later version's column
        }
        if (const auto value = detail::number(f[k].substr(eq + 1))) {
            v.counters[std::string(f[k].substr(0, eq))] = *value;
        }
    }
    return v;
}

struct File {
    std::vector<Visit> visits;   // one a visit id, in the order of each id's first line (oldest first, as the game appends), its last line's content
    int bad_lines = 0;           // lines of a kind this version knows that cannot be read, and trick or record lines of a visit the file has no line for
    int unknown_lines = 0;       // lines of a kind this version does not know (a later version's): skipped, kept in the file
    bool missing = false;        // no file (or it cannot be opened)
};

namespace detail {
// "a,b,c" as three parts (no more, no fewer)
inline bool three_parts(std::string_view text, std::string_view out[3]) {
    for (int k = 0; k < 2; ++k) {
        const std::size_t comma = text.find(',');
        if (comma == std::string_view::npos) {
            return false;
        }
        out[k] = text.substr(0, comma);
        text.remove_prefix(comma + 1);
    }
    out[2] = text;
    return text.find(',') == std::string_view::npos;
}
inline bool small_int(std::string_view text, std::int32_t& out) {
    const auto n = number(text);
    if (!n || *n < -100000000 || *n > 100000000) {
        return false;
    }
    out = static_cast<std::int32_t>(*n);
    return true;
}
}  // namespace detail

inline File parse_text(std::string_view text) {
    File file;
    std::map<std::int64_t, std::size_t> at;   // visit id -> its place in file.visits
    std::map<std::int64_t, std::pair<bool, bool>> fresh;   // visit id -> its cells, its bails came after its last visit line (else a new line replaces them)
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(start, end - start);
        start = end + 1;
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xef && static_cast<unsigned char>(line[1]) == 0xbb && static_cast<unsigned char>(line[2]) == 0xbf) {
            line.remove_prefix(3);   // a byte order mark an editor added
        }
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::vector<std::string_view> f = detail::split(line);
        if (f[0] == "visit") {
            auto visit = parse_visit_line(f);
            if (!visit) {
                ++file.bad_lines;
                continue;
            }
            const std::int64_t vid = visit->id;
            fresh[vid] = {false, false};
            const auto known = at.find(vid);
            if (known == at.end()) {
                visit->order = file.visits.size();
                at[visit->id] = file.visits.size();
                file.visits.push_back(std::move(*visit));
            } else {
                visit->order = known->second;   // a checkpoint: replaces the visit, and with it the earlier trick and record lines
                Visit& old = file.visits[known->second];
                visit->cell_size = old.cell_size;   // the places stay until a later line of their own (they are written at fewer checkpoints)
                visit->cells = std::move(old.cells);
                visit->bail_spots = std::move(old.bail_spots);
                old = std::move(*visit);
            }
        } else if (f[0] == "cells" || f[0] == "bails") {
            const auto id = f.size() > 1 ? detail::number(f[1]) : std::nullopt;
            const auto known = id ? at.find(*id) : at.end();
            if (known == at.end()) {
                ++file.bad_lines;
                continue;
            }
            Visit& visit = file.visits[known->second];
            const bool cells = f[0] == "cells";
            std::int32_t size = 0;
            if (cells && (f.size() < 3 || !detail::small_int(f[2], size) || size <= 0)) {
                ++file.bad_lines;
                continue;
            }
            auto& [cells_fresh, bails_fresh] = fresh[*id];
            if (cells) {
                if (!cells_fresh) {
                    visit.cells.clear();
                }
                cells_fresh = true;
                visit.cell_size = size;
            } else {
                if (!bails_fresh) {
                    visit.bail_spots.clear();
                }
                bails_fresh = true;
            }
            for (std::size_t k = cells ? 3 : 2; k < f.size(); ++k) {   // a column that cannot be read is left out (the line counts)
                std::string_view part[3];
                if (!detail::three_parts(f[k], part)) {
                    continue;
                }
                std::int32_t a = 0, b = 0, c = 0;
                if (!detail::small_int(part[0], a) || !detail::small_int(part[1], b)) {
                    continue;
                }
                if (cells) {
                    if (detail::small_int(part[2], c) && c > 0) {
                        visit.cells.push_back(Cell{a, b, c});
                    }
                } else {
                    visit.bail_spots.push_back(Spot{a, b, part[2].size() == 1 && part[2][0] >= 'a' && part[2][0] <= 'z' ? part[2][0] : '-'});
                }
            }
        } else if (f[0] == "trick" || f[0] == "record") {
            const auto id = f.size() > 1 ? detail::number(f[1]) : std::nullopt;
            const auto known = id ? at.find(*id) : at.end();
            const bool is_trick = f[0] == "trick";
            if (known == at.end() || f.size() < 4 || f[2].empty()) {
                ++file.bad_lines;
                continue;
            }
            Visit& visit = file.visits[known->second];
            if (is_trick) {
                const auto landed = detail::number(f[3]);
                const auto switched = f.size() > 4 ? detail::number(f[4]) : std::optional<std::int64_t>(0);
                const auto bailed = f.size() > 5 ? detail::number(f[5]) : std::optional<std::int64_t>(0);      // S11's columns: absent before it
                const auto bailed_on = f.size() > 6 ? detail::number(f[6]) : std::optional<std::int64_t>(0);
                if (!landed || *landed < 0 || !switched || *switched < 0 || !bailed || *bailed < 0 || !bailed_on || *bailed_on < 0) {
                    ++file.bad_lines;
                    continue;
                }
                visit.tricks.push_back(Trick{trick_case(f[2]), *landed, *switched, *bailed, *bailed_on});
            } else {
                const auto value = detail::number(f[3]);
                if (!value) {
                    ++file.bad_lines;
                    continue;
                }
                visit.records.push_back(Record{std::string(f[2]), *value, f.size() > 4 ? (f[2] == "longest_line" ? trick_case(f[4]) : std::string(f[4])) : std::string()});
            }
        } else {
            ++file.unknown_lines;
        }
    }
    return file;
}

inline File load(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        File file;
        file.missing = true;
        return file;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return parse_text(text);
}

// Appends one checkpoint of a visit (its visit line, then its trick and record lines) in one write: the header first when the file is new or empty, a line end
// first when the last line has none (an edit by hand). Never rewrites or truncates the file. False (and `error` says why) when it could not be written.
inline bool append(const std::filesystem::path& path, const Visit& visit, std::string* error = nullptr) {
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    const std::uintmax_t size = exists ? std::filesystem::file_size(path, ec) : 0;
    std::string text;
    if (!exists || ec || size == 0) {
        text = header_text();
    } else {
        std::ifstream in(path, std::ios::binary);
        in.seekg(-1, std::ios::end);
        char last = '\n';
        if (in.get(last) && last != '\n') {
            text = "\n";
        }
    }
    text += format_visit(visit);
    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) {
        if (error != nullptr) {
            *error = "cannot open the file for appending";
        }
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    if (!out) {
        if (error != nullptr) {
            *error = "the write failed";
        }
        return false;
    }
    return true;
}

// ---- the totals (what the Stats tab shows) ----

// Sums over a set of visits
struct Totals {
    std::int64_t visits = 0;
    std::int64_t millis = 0;
    std::int64_t marked_visits = 0;                  // visits with a cheat on (they count here, and set no record)
    std::map<std::string, std::int64_t> counters;    // every counter key, summed
    std::int64_t counter(const std::string& key) const {
        const auto found = counters.find(key);
        return found == counters.end() ? 0 : found->second;
    }
};

inline void add(Totals& t, const Visit& v) {
    ++t.visits;
    t.millis += v.millis;
    t.marked_visits += v.cheat ? 1 : 0;
    for (const auto& [key, value] : v.counters) {
        if (key != kSessionKey) {   // a session's number is an id, not an amount
            t.counters[key] += value;
        }
    }
}

inline Totals lifetime(const std::vector<Visit>& visits) {
    Totals t;
    for (const Visit& v : visits) {
        add(t, v);
    }
    return t;
}

inline std::map<int, Totals> by_level(const std::vector<Visit>& visits) {
    std::map<int, Totals> out;
    for (const Visit& v : visits) {
        add(out[v.level], v);
    }
    return out;
}

// by the skater's number (-1 the visits whose skater is unknown)
inline std::map<int, Totals> by_skater(const std::vector<Visit>& visits) {
    std::map<int, Totals> out;
    for (const Visit& v : visits) {
        add(out[v.skater], v);
    }
    return out;
}

inline std::map<std::string, Totals> by_mode(const std::vector<Visit>& visits) {
    std::map<std::string, Totals> out;
    for (const Visit& v : visits) {
        add(out[v.mode], v);
    }
    return out;
}

// A trick's name in one case, as the game writes some in capitals and some in lower case ("360 FLIP", "360 flip"): each word capitalised
// ("360 Flip"), the stance prefixes in capitals ("BS", "FS"), and "the", "a", "of", "to" small inside a name ("Kissed the Rail"). The marks stay ("[Table Transfer]").
inline std::string trick_case(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    std::size_t k = 0;
    bool first = true;
    while (k < name.size()) {
        if (name[k] == ' ' || name[k] == '+') {
            out += name[k++];
            continue;
        }
        std::size_t end = k;
        while (end < name.size() && name[end] != ' ' && name[end] != '+') {
            ++end;
        }
        std::string word(name.substr(k, end - k));
        for (char& c : word) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        std::string bare = word;   // the word without the marks, to compare
        bare.erase(std::remove_if(bare.begin(), bare.end(), [](char c) { return c == '[' || c == ']' || c == '{' || c == '}'; }), bare.end());
        if (bare == "bs" || bare == "fs") {
            for (char& c : word) {
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
        } else if (first || (bare != "the" && bare != "a" && bare != "of" && bare != "to")) {
            for (char& c : word) {
                if (std::isalpha(static_cast<unsigned char>(c))) {
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    break;
                }
            }
        }
        first = false;
        out += word;
        k = end;
    }
    return out;
}

// ---- what a trick's name says (S9, S12; the plan's Standing facts) ----
// The game's stack names its entries in its own case, with two marks: a gap is in square brackets ("[TABLE TRANSFER]": some gaps come as ordinary entries, not
// as kind 2) and a special in braces ("{layback grind}": the trick scripts' names carry the braces and the stack keeps them). Grinds are named with the stance
// ("BS Boardslide", "fs 50-50"). A few entries are bonuses the game gives for a moment, not tricks ("BIG DROP", "Kissed the Rail").
enum class TrickKind { air, grind, manual, lip, wall, bonus, gap };
inline constexpr int kTrickKindCount = 7;
inline constexpr const char* kTrickKindNames[kTrickKindCount] = {"Air tricks", "Grinds", "Manuals", "Lip tricks", "Wall rides", "Bonuses", "Gaps"};

inline bool is_gap_name(std::string_view name) { return !name.empty() && name.front() == '['; }
inline bool is_special_name(std::string_view name) { return !name.empty() && name.front() == '{'; }

// The name to show: the marks taken off ("{layback grind}" -> "layback grind")
inline std::string shown_name(std::string_view name) {
    while (!name.empty() && (name.front() == '{' || name.front() == '[' || name.front() == ' ')) {
        name.remove_prefix(1);
    }
    while (!name.empty() && (name.back() == '}' || name.back() == ']' || name.back() == ' ')) {
        name.remove_suffix(1);
    }
    return std::string(name);
}

// A gap's name in sentence case, as the launcher shows it: the game writes them in capitals ("[TC'S ROOF GAP]"), an older file's trick line in title case
// ("[Table Transfer]"). The marks and doubled spaces go, the first word of each sentence (after ". ", "! ", "? ") is capitalised, the game's acronyms are kept
// in capitals ("TC's", "HP", "VB", "U.S.A.") and its places and people as names ("San Dieguito", "Joey's"). "Mr." and "Co." do not end a sentence.
inline std::string gap_case(std::string_view name) {
    static constexpr const char* kAcronyms[] = {"tc", "hp", "vb", "thps", "u.s.a.", "u.u.a."};
    static constexpr const char* kNames[] = {"tony", "tonys", "joey", "jamie", "muska", "bendy", "chen", "gonz", "san", "dieguito", "carlsbad",
                                             "venice", "phillyside", "sadlands", "rancho", "mr.", "co.", "opunsezmee"};
    const std::string shown = shown_name(name);
    std::string out;
    bool sentence = true;   // the next word starts a sentence
    std::size_t k = 0;
    while (k < shown.size()) {
        if (shown[k] == ' ') {
            ++k;
            continue;
        }
        std::size_t end = k;
        while (end < shown.size() && shown[end] != ' ') {
            ++end;
        }
        std::string word = detail::lower(shown.substr(k, end - k));
        std::string bare = word;   // without the trailing marks and a possessive 's, to compare
        while (!bare.empty() && (bare.back() == '!' || bare.back() == '?' || bare.back() == ',')) {
            bare.pop_back();
        }
        if (bare.size() > 2 && bare.compare(bare.size() - 2, 2, "'s") == 0) {
            bare.erase(bare.size() - 2);
        }
        const auto listed = [&bare](const auto& list) { return std::any_of(std::begin(list), std::end(list), [&bare](const char* w) { return bare == w; }); };
        if (listed(kAcronyms)) {
            const std::size_t upto = std::min(word.size(), bare.size());   // the 's stays small
            for (std::size_t c = 0; c < upto; ++c) {
                word[c] = static_cast<char>(std::toupper(static_cast<unsigned char>(word[c])));
            }
        } else if (sentence || listed(kNames)) {
            for (char& c : word) {
                if (std::isalpha(static_cast<unsigned char>(c))) {
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    break;
                }
            }
        }
        const char last = word.back();
        sentence = last == '!' || last == '?' || (last == '.' && bare != "mr." && bare != "co." && !listed(kAcronyms));
        out += (out.empty() ? "" : " ") + word;
        k = end;
    }
    return out;
}

// The key a trick is matched by: lower case, the marks off, a stance prefix ("bs ", "fs ") off
inline std::string match_key(std::string_view name) {
    std::string key = detail::lower(shown_name(name));
    if (key.size() > 3 && (key.rfind("bs ", 0) == 0 || key.rfind("fs ", 0) == 0)) {
        key.erase(0, 3);
    }
    return key;
}

// The lip tricks of the game's trick list (TRICKS.BIN; the launcher's catalog reads the same names): a lip trick's name has no other sign
inline constexpr const char* kLipTricks[] = {"180 rock n roll", "axle stall", "disaster", "eggplant", "gymnast plant", "handplant", "mute invert", "nosepick",
                                             "nosestall", "one foot invert", "rock n roll", "ho ho handplant"};
inline constexpr const char* kBonusNames[] = {"big drop", "kissed the rail"};

inline TrickKind trick_kind(std::string_view name) {
    if (is_gap_name(name)) {
        return TrickKind::gap;
    }
    const std::string lower = detail::lower(shown_name(name));
    for (const char* bonus : kBonusNames) {
        if (lower == bonus) {
            return TrickKind::bonus;
        }
    }
    if (lower == "wall ride" || lower == "wallie" || lower == "wallplant") {
        return TrickKind::wall;
    }
    const std::string key = match_key(name);
    for (const char* lip : kLipTricks) {
        if (key == lip) {
            return TrickKind::lip;
        }
    }
    if (key.find("manual") != std::string::npos || key.find("nose man.") != std::string::npos || key == "casper" || key.rfind("casper to", 0) == 0) {
        return TrickKind::manual;
    }
    static const char* const kGrindWords[] = {"grind", "slide", "50-50", "5-0", "smith", "feeble", "crook", "hang ten", "hurricane", "overturn", "big hitter",
                                              "fandangle"};
    const bool stance = lower.size() > 3 && (lower.rfind("bs ", 0) == 0 || lower.rfind("fs ", 0) == 0);
    for (const char* word : kGrindWords) {
        if (key.find(word) != std::string::npos) {
            return TrickKind::grind;
        }
    }
    if (stance && key != "shove it" && key != "540" && key.find("flip") == std::string::npos && key.find("shove") == std::string::npos) {
        return TrickKind::grind;   // a stance prefix and no flip: a grind the list above does not name
    }
    return TrickKind::air;
}

// A trick the player's picks count (the top lists, Signature Trick, the One-Trick Pony, Kryptonite, Most attempted): not a bonus ("BIG DROP"), not a manual,
// which links the others and would top every list, and not Boneless or No Comply, too much a part of skating itself (2026-12-03). The checklists keep them all.
inline bool is_pick_trick(std::string_view name) {
    const TrickKind kind = trick_kind(name);
    if (kind == TrickKind::bonus || kind == TrickKind::manual) {
        return false;
    }
    std::string lower;
    for (const char c : name) {
        lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return lower != "boneless" && lower != "no comply" && lower != "nocomply";
}

// A trick across all visits; tricks are the same without regard to case (the game's own spelling of a name varies: "varial kickflip", "VARIAL KICKFLIP"), and the
// name shown is the first one seen. Gaps ("[...]") are not tricks and are left out (gaps_found has them).
struct TrickCount {
    std::string name;
    std::int64_t landed = 0;
    std::int64_t switched = 0;
    std::int64_t bailed = 0;      // times in a bailed line (S11)
    std::int64_t bailed_on = 0;   // times the last trick of a bailed line
    std::int64_t attempts() const { return landed + bailed; }
};

// The visits with no cheat mark: what the checklists (tricks, specials, gaps found, career goals) go by, so a cheat ticks nothing
inline std::vector<Visit> clean_visits(const std::vector<Visit>& visits) {
    std::vector<Visit> out;
    for (const Visit& v : visits) {
        if (!v.cheat) {
            out.push_back(v);
        }
    }
    return out;
}

// Most landed first, ties by name
inline std::vector<TrickCount> trick_counts(const std::vector<Visit>& visits) {
    std::map<std::string, std::size_t> at;
    std::vector<TrickCount> out;
    for (const Visit& v : visits) {
        for (const Trick& t : v.tricks) {
            if (is_gap_name(t.name)) {
                continue;
            }
            const std::string key = detail::lower(t.name);
            auto found = at.find(key);
            if (found == at.end()) {
                found = at.emplace(key, out.size()).first;
                out.push_back(TrickCount{t.name, 0, 0, 0, 0});
            }
            out[found->second].landed += t.landed;
            out[found->second].switched += t.switched;
            out[found->second].bailed += t.bailed;
            out[found->second].bailed_on += t.bailed_on;
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const TrickCount& a, const TrickCount& b) {
        return a.landed != b.landed ? a.landed > b.landed : detail::lower(a.name) < detail::lower(b.name);
    });
    return out;
}

// The best of one record key: the largest value, with the visit it came from (a tie goes to the earlier visit). A visit marked for a cheat sets none.
struct BestRecord {
    std::int64_t value = 0;
    std::string text;
    std::int64_t visit_id = 0;
    std::string date;
    int level = 0;
    std::string level_name;
    int skater = -1;
    std::string skater_name;
};

inline std::map<std::string, BestRecord> best_records(const std::vector<Visit>& visits) {
    std::map<std::string, BestRecord> best;
    for (const Visit& v : visits) {
        if (v.cheat) {
            continue;
        }
        for (const Record& r : v.records) {
            if (r.key == kGapKey || r.key == kGoalKey) {
                continue;   // a gap landed or a goal got in the visit: lists (gaps_found, goal_times), not records
            }
            const auto found = best.find(r.key);
            if (found != best.end() && found->second.value >= r.value) {
                continue;
            }
            best[r.key] = BestRecord{r.value, r.text, v.id, v.date, v.level, v.level_name, v.skater, v.skater_name};
        }
    }
    return best;
}

// Visits a day ("2026-11-26"), oldest day first; a visit with no date is left out
inline std::vector<std::pair<std::string, int>> visits_per_day(const std::vector<Visit>& visits) {
    std::map<std::string, int> days;
    for (const Visit& v : visits) {
        if (v.date.size() >= 10) {
            ++days[v.date.substr(0, 10)];
        }
    }
    return {days.begin(), days.end()};
}

// The gaps landed: one a level and name (without case: the first spelling seen), with the times landed in the visits with no cheat mark, by level then name
struct GapFound {
    int level = 0;
    std::string name;
    std::int64_t times = 0;
};

// A gap is a `gap` record (S5: a kind 2 entry) or a trick line whose name is in square brackets (the game pushes some gaps as ordinary entries); the name is
// shown without the brackets
inline std::vector<GapFound> gaps_found(const std::vector<Visit>& visits) {
    std::map<std::pair<int, std::string>, GapFound> found;
    const auto add = [&found](int level, const std::string& name, std::int64_t times) {
        const std::string shown = gap_case(name);
        if (shown.empty()) {
            return;
        }
        GapFound& g = found[{level, detail::lower(shown)}];
        if (g.name.empty()) {
            g = GapFound{level, shown, 0};
        }
        g.times += std::max<std::int64_t>(times, 0);
    };
    for (const Visit& v : visits) {
        if (v.cheat) {
            continue;
        }
        for (const Record& r : v.records) {
            if (r.key == kGapKey && !r.text.empty()) {
                add(v.level, r.text, r.value);
            }
        }
        for (const Trick& t : v.tricks) {
            if (is_gap_name(t.name) && t.landed > 0) {
                add(v.level, t.name, t.landed);
            }
        }
    }
    std::vector<GapFound> out;
    for (auto& [key, g] : found) {
        out.push_back(std::move(g));
    }
    return out;
}

// The gaps a level has: the retail gap checklist's (the table at 0x00541990, its entries in each level's id range, the level record's +0xb0..+0xb4), counted by name
// as gaps_found counts them (Skatepark Heaven lists one name twice). Downhill Jam, the Skate Park and the Warehouse have no list of their own (their range is the Hangar's):
// 0: no gaps, so the launcher shows none for them. scripts/play/stats/gap_totals.py reads them out of a static image.
inline constexpr int kLevelGapTotals[13] = {21, 43, 33, 41, 41, 36, 41, 31, 9, 70, 0, 0, 0};
inline int level_gap_total(int level) { return level >= 0 && level < 13 ? kLevelGapTotals[level] : 0; }

// How many different gaps each level has had landed (gaps_found by level), indexed by level
inline std::array<int, kLevelCount> gaps_found_by_level(const std::vector<Visit>& visits) {
    std::array<int, kLevelCount> out{};
    for (const GapFound& g : gaps_found(visits)) {
        if (g.level >= 0 && g.level < kLevelCount) {
            ++out[static_cast<std::size_t>(g.level)];
        }
    }
    return out;
}

// Days as numbers (days since 1970-01-01, the proleptic Gregorian calendar: H. Hinnant's days_from_civil) so a streak crosses a month or a year end
inline std::int64_t days_from_civil(std::int64_t y, unsigned m, unsigned d) {
    y -= m <= 2 ? 1 : 0;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

// "2026-11-26 21:04:33" (or "2026-11-26") as its day; nothing when it is not a date
inline std::optional<std::int64_t> day_number(std::string_view date) {
    if (date.size() < 10 || date[4] != '-' || date[7] != '-') {
        return std::nullopt;
    }
    const auto y = detail::number(date.substr(0, 4));
    const auto m = detail::number(date.substr(5, 2));
    const auto d = detail::number(date.substr(8, 2));
    if (!y || !m || !d || *m < 1 || *m > 12 || *d < 1 || *d > 31) {
        return std::nullopt;
    }
    return days_from_civil(*y, static_cast<unsigned>(*m), static_cast<unsigned>(*d));
}

// "2026-11-26 21:04:33" as seconds on one scale (the day's number x 86,400 plus the time: only differences are used); nothing when it has no time
inline std::optional<std::int64_t> date_seconds(std::string_view date) {
    const auto day = day_number(date);
    if (!day || date.size() < 19 || date[10] != ' ' || date[13] != ':' || date[16] != ':') {
        return std::nullopt;
    }
    const auto h = detail::number(date.substr(11, 2));
    const auto m = detail::number(date.substr(14, 2));
    const auto s = detail::number(date.substr(17, 2));
    if (!h || !m || !s || *h > 23 || *m > 59 || *s > 60) {
        return std::nullopt;
    }
    return *day * 86400 + *h * 3600 + *m * 60 + *s;
}

// A session: one sitting at the game. The visits that share a game start (the `session` counter), and those of the game starts that follow it within
// kSittingGapSeconds of its end: every Quick Start, Retry aside, is a game start of its own, so an evening of quick starts is one session, not thirty. A game start's
// end is the latest of its visits' starts plus their skating time (menus and pauses are not in it, which the gap covers). A visit without the counter is a game
// start of its own. In the order of the file; a game start that begins before the one before it (a clock put back, two games at once) begins a new session.
inline constexpr std::int64_t kSittingGapSeconds = 30 * 60;
struct Session {
    std::int64_t key = 0;               // the first game start's `session` value, 0 when its visit had none
    std::vector<std::size_t> visits;    // indices into the visits given, in the file's order
};

inline std::vector<Session> sessions(const std::vector<Visit>& visits) {
    std::vector<Session> starts;   // the game starts
    std::map<std::int64_t, std::size_t> at;
    for (std::size_t i = 0; i < visits.size(); ++i) {
        const auto found = visits[i].counters.find(kSessionKey);
        if (found == visits[i].counters.end() || found->second == 0) {
            starts.push_back(Session{0, {i}});
            continue;
        }
        const auto known = at.find(found->second);
        if (known == at.end()) {
            at[found->second] = starts.size();
            starts.push_back(Session{found->second, {i}});
        } else {
            starts[known->second].visits.push_back(i);
        }
    }
    std::vector<Session> out;
    std::optional<std::int64_t> last_begin, last_end;   // of the session being built
    for (Session& start : starts) {
        std::optional<std::int64_t> begin, end;
        for (const std::size_t i : start.visits) {
            if (const auto when = date_seconds(visits[i].date)) {
                begin = begin ? std::min(*begin, *when) : *when;
                const std::int64_t done = *when + std::max<std::int64_t>(visits[i].millis, 0) / 1000;
                end = end ? std::max(*end, done) : done;
            }
        }
        if (!out.empty() && begin && last_begin && last_end && *begin >= *last_begin && *begin - *last_end <= kSittingGapSeconds) {
            Session& joined = out.back();
            joined.visits.insert(joined.visits.end(), start.visits.begin(), start.visits.end());
            std::sort(joined.visits.begin(), joined.visits.end());
            last_end = std::max(*last_end, *end);
            continue;
        }
        last_begin = begin;
        last_end = end;
        out.push_back(std::move(start));
    }
    return out;
}

// ------------------------------------------------------------ what the launcher's Stats page shows (S6)

// "12 h 34 min", "34 min", "45 s", "0 s": a time skated, to the minute above an hour
inline std::string duration_text(std::int64_t millis) {
    const std::int64_t seconds = std::max<std::int64_t>(millis, 0) / 1000;
    if (seconds >= 86400) {
        return std::to_string(seconds / 86400) + " d " + std::to_string(seconds % 86400 / 3600) + " h";
    }
    if (seconds >= 3600) {
        return std::to_string(seconds / 3600) + " h " + std::to_string(seconds % 3600 / 60) + " min";
    }
    if (seconds >= 60) {
        return std::to_string(seconds / 60) + " min";
    }
    return std::to_string(seconds) + " s";
}

// How the page shows distances and speeds: metric (m, km, km/h) or imperial (ft, mi, mph). The launcher's [Launcher] StatsUnits remembers the choice.
enum class Units { metric, imperial };

// The game's units to a distance: 291 units a metre (an estimate from the game's gravity, the plan's S1). Metric: "12.3 m" below 100 m, "123 m" below 1 km, "4.4 km"
// above. Imperial (a foot is 0.3048 m, a mile 5,280 ft): "12.3 ft" below 100 ft, "1,234 ft" below a mile, "12.3 mi" above
inline std::string distance_text(std::int64_t units, Units u = Units::metric) {
    units = std::max<std::int64_t>(units, 0);
    const auto tenths_text = [](std::int64_t tenths, const char* unit) {
        return opentony::scores::thousands(tenths / 10) + "." + std::to_string(tenths % 10) + " " + unit;
    };
    if (u == Units::imperial) {
        const std::int64_t tenth_feet = units * 10 * 10000 / (291 * 3048);   // units / 291 m / 0.3048 m a foot
        if (tenth_feet == 0) {
            return "0 ft";
        }
        if (tenth_feet < 1000) {
            return tenths_text(tenth_feet, "ft");
        }
        const std::int64_t feet = tenth_feet / 10;
        if (feet < 5280) {
            return opentony::scores::thousands(feet) + " ft";
        }
        return tenths_text(feet * 10 / 5280, "mi");
    }
    const std::int64_t decimetres = units * 10 / 291;
    if (decimetres == 0) {
        return "0 m";
    }
    if (decimetres < 1000) {
        return tenths_text(decimetres, "m");
    }
    const std::int64_t metres = decimetres / 10;
    if (metres < 1000) {
        return opentony::scores::thousands(metres) + " m";
    }
    return tenths_text(metres / 100, "km");
}

// A speed in the game's units a second, at 291 units a metre: "26 km/h", or "16 mph" (a mile is 1,609.344 m)
inline std::string speed_text(std::int64_t units_per_second, Units u = Units::metric) {
    const std::int64_t ups = std::max<std::int64_t>(units_per_second, 0);
    if (u == Units::imperial) {
        const std::int64_t divisor = 291LL * 1609344;   // units a mile, x 1000
        return std::to_string((ups * 3600 * 1000 + divisor / 2) / divisor) + " mph";
    }
    const std::int64_t kmh = (ups * 36 + 291 * 5) / (291 * 10);
    return std::to_string(kmh) + " km/h";
}

// A short time to a tenth of a second ("3.4 s"), a long one as duration_text
inline std::string moment_text(std::int64_t millis) {
    if (millis < 0) {
        millis = 0;
    }
    if (millis >= 60000) {
        return duration_text(millis);
    }
    const std::int64_t tenths = (millis + 50) / 100;
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " s";
}

// A counter or record key as the tab words it: the ones the collector writes get a name, any other (a later milestone's) is shown by its key
inline std::string key_label(const std::string& key) {
    static const std::pair<const char*, const char*> kNames[] = {
        {"tricks", "Tricks landed"}, {"bails", "Bails"}, {"dist", "Distance"}, {"grind_dist", "Grind distance"}, {"air_ms", "Time in the air"},
        {"grind_ms", "Time grinding"}, {"manual_ms", "Time in manuals"}, {"wall_ms", "Time riding walls"}, {"lip_ms", "Time on lips"},
        {"top_speed", "Top speed"}, {"biggest_drop", "Biggest drop"}, {"highest_air", "Highest air"}, {"longest_air_ms", "Longest air"}, {"longest_grind_ms", "Longest grind"},
        {"longest_grind_dist", "Furthest grind"}, {"longest_manual_ms", "Longest manual"}, {"longest_manual_dist", "Furthest manual"}, {"longest_clean_ms", "Longest clean run"},
        {"lines_landed", "Trick lines landed"}, {"perfect", "Perfect landings"}, {"sloppy", "Sloppy landings"}, {"switch", "Switch tricks"},
        {"gaps", "Gaps landed"}, {"cash", "Cash collected"}, {"longest_line", "Longest trick line"}, {"best_combo", "Biggest combo"},
        {"specials", "Specials landed"}, {"special_ms", "Time with special"}, {"goals", "Career goals completed"}, {"points", "Total points"},
    };
    for (const auto& [k, name] : kNames) {
        if (key == k) {
            return name;
        }
    }
    return key;
}

// One row of the Lifetime table: a label and its value as text
struct Row {
    std::string label;
    std::string value;
};

// How a counter's or a record's number reads: `_ms` ones are milliseconds (a total as "1 h 2 min", a moment as "3.4 s"), `_s` seconds, distances (`dist`,
// `grind_dist`, `longest_grind_dist`, `longest_manual_dist`, `highest_air`) the game's units, `top_speed` units a second, `cash` dollars, `longest_line` tricks, the rest counts with
// thousands separators
inline std::string counter_text(const std::string& key, std::int64_t value, Units u = Units::metric) {
    const auto ends = [&key](const char* tail) {
        const std::size_t n = std::char_traits<char>::length(tail);
        return key.size() > n && key.compare(key.size() - n, n, tail) == 0;
    };
    if (ends("_ms")) {
        return key.rfind("longest_", 0) == 0 ? moment_text(value) : duration_text(value);
    }
    if (ends("_s")) {
        return duration_text(value * 1000);
    }
    if (key == "dist" || ends("_dist") || key == "highest_air" || key == "biggest_drop") {
        return distance_text(value, u);
    }
    if (key == "top_speed") {
        return speed_text(value, u);
    }
    if (key == "cash") {
        return "$" + opentony::scores::thousands(value);
    }
    if (key == "longest_line") {
        return opentony::scores::thousands(value) + (value == 1 ? " trick" : " tricks");
    }
    if (key == "best_combo") {
        return opentony::scores::thousands(value) + " points";
    }
    return opentony::scores::thousands(value);
}

// Every total the file has, in a fixed order: the time and the visits, then the counters the plan lists first, then any other counter by its key
// The average speed: the distance over the time skating, of the visits that count distance (S4 on), in units a second; -1 with none. The time has the
// stops, the bails and the standing in it, so it is the pace of a run, not of the moving parts.
inline std::int64_t average_speed(const std::vector<Visit>& visits) {
    std::int64_t dist = 0, millis = 0;
    for (const Visit& v : visits) {
        if (v.counters.count("dist") != 0 && v.millis > 0) {
            dist += std::max<std::int64_t>(v.counter("dist"), 0);
            millis += v.millis;
        }
    }
    return millis > 0 ? (dist * 1000 + millis / 2) / millis : -1;
}

inline std::vector<Row> lifetime_rows(const std::vector<Visit>& visits, Units u = Units::metric) {
    const Totals t = lifetime(visits);
    std::vector<Row> rows;
    rows.push_back({"Time skating", duration_text(t.millis)});
    rows.push_back({"Level visits", opentony::scores::thousands(t.visits)});
    rows.push_back({"Sessions played", opentony::scores::thousands(static_cast<std::int64_t>(sessions(visits).size()))});
    rows.push_back({"Days played", opentony::scores::thousands(static_cast<std::int64_t>(visits_per_day(visits).size()))});
    static const char* const kFirst[] = {"dist", "grind_dist", "air_ms", "grind_ms", "manual_ms", "wall_ms", "lip_ms", "tricks", "bails", "lines_landed",
                                         "perfect", "sloppy", "switch", "gaps", "specials", "special_ms", "cash", "goals", "points"};
    // every tile shows from the start: a total nothing has counted yet reads "-"
    std::set<std::string> done;
    for (const char* key : kFirst) {
        const auto found = t.counters.find(key);
        if (found == t.counters.end()) {
            rows.push_back({key_label(key), "-"});
            done.insert(key);
        } else {
            std::int64_t value = found->second;
            if (std::string_view(key) == "gaps") {
                // a file from before S11 counted a gap the game pushes as an ordinary entry ("[TABLE TRANSFER]") as a trick, not in `gaps`: its trick lines
                // say so, and the Tricks page's gap list (gaps_found) counts them, so this total does too (the collector has not written such a line since)
                for (const Visit& v : visits) {
                    for (const Trick& tr : v.tricks) {
                        value += is_gap_name(tr.name) ? std::max<std::int64_t>(tr.landed, 0) : 0;
                    }
                }
            }
            rows.push_back({key_label(key), counter_text(key, value, u)});
            done.insert(key);
        }
        if (std::string_view(key) == "dist") {
            rows.push_back({"Average speed", average_speed(visits) >= 0 ? speed_text(average_speed(visits), u) : std::string("-")});
        }
        if (std::string_view(key) == "lines_landed") {
            // the share of trick lines that ended in a bail, over the visits that count lines (S5 on): every bail ends the line being built
            std::int64_t landed = 0, bailed = 0;
            for (const Visit& v : visits) {
                if (v.counters.count("lines_landed") != 0) {
                    landed += v.counter("lines_landed");
                    bailed += v.counter("bails");
                }
            }
            rows.push_back({"Lines bailed", landed + bailed > 0 ? std::to_string((bailed * 100 + (landed + bailed) / 2) / (landed + bailed)) + " %" : std::string("-")});
        }
        if (std::string_view(key) == "gaps") {
            const std::size_t distinct = gaps_found(visits).size();
            rows.push_back({"Unique gaps", distinct > 0 ? opentony::scores::thousands(static_cast<std::int64_t>(distinct)) : std::string("-")});
        }
    }
    for (const auto& [key, value] : t.counters) {
        if (done.count(key) == 0 && key != kSessionKey) {
            rows.push_back({key_label(key), counter_text(key, value, u)});
        }
    }
    return rows;
}

// The newest session (the last sitting: sessions()): what it added, and the records it holds now ("new record": the best of all the visits is one of its own)
struct SessionSummary {
    bool any = false;
    std::int64_t millis = 0;
    int visits = 0;
    std::vector<std::string> levels;                 // the levels visited, in the order of the first visit
    std::map<std::string, std::int64_t> counters;
    std::vector<std::pair<std::string, BestRecord>> new_records;   // by key
};

inline SessionSummary last_session(const std::vector<Visit>& visits) {
    SessionSummary out;
    const std::vector<Session> all = sessions(visits);
    if (all.empty()) {
        return out;
    }
    const Session& s = all.back();
    out.any = true;
    std::set<std::int64_t> ids;
    for (const std::size_t i : s.visits) {
        const Visit& v = visits[i];
        ids.insert(v.id);
        ++out.visits;
        out.millis += v.millis;
        for (const auto& [key, value] : v.counters) {
            if (key != kSessionKey) {
                out.counters[key] += value;
            }
        }
        const std::string name = v.level_name.empty() ? opentony::scores::level_name(v.level) : v.level_name;
        if (std::find(out.levels.begin(), out.levels.end(), name) == out.levels.end()) {
            out.levels.push_back(name);
        }
    }
    for (const auto& [key, best] : best_records(visits)) {
        if (ids.count(best.visit_id) != 0) {
            out.new_records.emplace_back(key, best);
        }
    }
    return out;
}

// ------------------------------------------------------------ the Overview sub-page (S7)

// What the skating time went on: the `_ms` counters, and ground = the seconds minus the rest. Only visits that have the motion counters (S4 on) count, so a file
// written before S4 shows no mix.
enum class Style { air, grind, manual, wall, lip, ground };
inline constexpr int kStyleCount = 6;
inline constexpr const char* kStyleKeys[kStyleCount] = {"air_ms", "grind_ms", "manual_ms", "wall_ms", "lip_ms", ""};
inline constexpr const char* kStyleNames[kStyleCount] = {"Air", "Grind", "Manual", "Wall", "Lip", "Ground"};

struct StyleMix {
    std::int64_t total = 0;                    // the seconds skated of the visits with motion counters, in ms
    std::int64_t millis[kStyleCount] = {};     // by Style
    bool any() const { return total > 0; }
    // a share in tenths of a percent (0..1000)
    std::int64_t permille(Style s) const { return total > 0 ? (millis[static_cast<int>(s)] * 1000 + total / 2) / total : 0; }
};

inline StyleMix style_mix(const std::vector<Visit>& visits) {
    StyleMix mix;
    for (const Visit& v : visits) {
        bool motion = false;
        for (int k = 0; k < kStyleCount - 1; ++k) {
            motion = motion || v.counters.count(kStyleKeys[k]) != 0;
        }
        if (!motion) {
            continue;
        }
        mix.total += v.millis;
        std::int64_t rest = 0;
        for (int k = 0; k < kStyleCount - 1; ++k) {
            const std::int64_t ms = std::max<std::int64_t>(v.counter(kStyleKeys[k]), 0);
            mix.millis[k] += ms;
            rest += ms;
        }
        mix.millis[static_cast<int>(Style::ground)] += std::max<std::int64_t>(v.millis - rest, 0);
    }
    // the parts never add to more than the whole (a hand edit, or a visit's rounding)
    std::int64_t parts = 0;
    for (const std::int64_t ms : mix.millis) {
        parts += ms;
    }
    mix.total = std::max(mix.total, parts);
    return mix;
}

// The archetype: the style the player leans to, measured against a typical share of each (the person's own file of 2026-12-02, 20 minutes of every kind of
// play: air 26 %, grind 7 %, manual 3.7 %, wall 0.2 %). A style leads when its share is at least 1.5 times its typical one and 1.25 times ahead of the next
// style's lean; else no title (no line under it: the style bar shows the mix). Ground and lip name none (ground is the rest of the time; lip tricks were never reached). Five minutes of motion first.
inline constexpr std::int64_t kArchetypeMinMillis = 5 * 60 * 1000;
struct ArchetypeRule {
    Style style;
    const char* title;
    std::int64_t typical_permille;   // tenths of a percent
};
inline constexpr ArchetypeRule kArchetypes[] = {
    {Style::air, "Air Junkie", 250}, {Style::grind, "Rail Rat", 70}, {Style::manual, "Manual Merchant", 40}, {Style::wall, "Wall Crawler", 15}};

struct Archetype {
    bool known = false;     // false: not enough skating yet (`need` says what)
    std::string title;      // "Air Junkie", ...; empty when no style leads
    std::string why;        // "38 % of your time in the air (typical: 25 %)"; empty with no title
    std::string need;
};

inline std::string percent_text(std::int64_t permille) {
    permille = std::max<std::int64_t>(permille, 0);
    if (permille < 100 && permille % 10 != 0) {   // below 10 %, a tenth
        return std::to_string(permille / 10) + "." + std::to_string(permille % 10) + " %";
    }
    return std::to_string((permille + 5) / 10) + " %";
}

inline Archetype archetype(const StyleMix& mix) {
    Archetype out;
    if (mix.total < kArchetypeMinMillis) {
        out.need = "5 minutes of skating (" + duration_text(mix.total) + " so far)";
        return out;
    }
    out.known = true;
    // the lean of each style: share / typical, compared as fractions (share_a * typical_b against share_b * typical_a)
    int best = -1, second = -1;
    const auto leans_more = [&mix](int a, int b) {
        return mix.permille(kArchetypes[a].style) * kArchetypes[b].typical_permille > mix.permille(kArchetypes[b].style) * kArchetypes[a].typical_permille;
    };
    const int n = static_cast<int>(std::size(kArchetypes));
    for (int k = 0; k < n; ++k) {
        if (best < 0 || leans_more(k, best)) {
            second = best;
            best = k;
        } else if (second < 0 || leans_more(k, second)) {
            second = k;
        }
    }
    const ArchetypeRule& rule = kArchetypes[best];
    const std::int64_t share = mix.permille(rule.style);
    const bool strong = share * 2 >= rule.typical_permille * 3;   // 1.5 x typical
    // 1.25 x ahead of the next lean: share_b / typ_b * 1.25 <= share_a / typ_a
    const bool ahead = second < 0 || share * kArchetypes[second].typical_permille * 4 >= mix.permille(kArchetypes[second].style) * rule.typical_permille * 5;
    static const char* const kWhere[] = {"in the air", "grinding", "in manuals", "on walls"};
    if (strong && ahead) {
        out.title = rule.title;
        out.why = percent_text(share) + " of your time " + kWhere[best] + " (average: " + percent_text(rule.typical_permille) + ")";
    } else {
        out.title.clear();   // no style leads: no title, the style bar says it (was "All-Rounder" with a "Balanced: ..." line, then "Shredder", then "Skater", 2026-12-03)
    }
    return out;
}

// One of the Overview's cards: a level, a skater or a trick, the number that chose it, or what it needs
struct Pick {
    bool any = false;
    int id = -1;               // the level or skater number
    std::string name;
    std::int64_t millis = 0;   // time on it (levels, skaters)
    std::int64_t value = 0;    // bails (Nemesis), times landed (Signature Trick), share in permille (Main Skater's Loyalty)
    std::string need;          // when not `any`: what it needs
};

// The level with the most time skated; a tie goes to the level visited first
inline Pick home_turf(const std::vector<Visit>& visits) {
    std::map<int, std::int64_t> time;
    std::vector<int> order;
    std::map<int, std::string> names;
    for (const Visit& v : visits) {
        if (time.count(v.level) == 0) {
            order.push_back(v.level);
            names[v.level] = v.level_name.empty() ? opentony::scores::level_name(v.level) : v.level_name;
        }
        time[v.level] += v.millis;
    }
    Pick out;
    for (const int level : order) {
        if (time[level] > 0 && (!out.any || time[level] > out.millis)) {
            out = Pick{true, level, names[level], time[level], 0, {}};
        }
    }
    if (!out.any) {
        out.need = "your first session";
    }
    return out;
}

// The level with the most bails a minute among those with at least 10 minutes; a tie goes to the level visited first. None when no such level has a bail.
inline constexpr std::int64_t kNemesisMinMillis = 10 * 60 * 1000;
inline Pick nemesis(const std::vector<Visit>& visits) {
    std::map<int, std::pair<std::int64_t, std::int64_t>> sums;   // level -> time, bails
    std::vector<int> order;
    std::map<int, std::string> names;
    for (const Visit& v : visits) {
        if (sums.count(v.level) == 0) {
            order.push_back(v.level);
            names[v.level] = v.level_name.empty() ? opentony::scores::level_name(v.level) : v.level_name;
        }
        sums[v.level].first += v.millis;
        sums[v.level].second += std::max<std::int64_t>(v.counter("bails"), 0);
    }
    Pick out;
    bool long_enough = false;
    for (const int level : order) {
        const auto [ms, bails] = sums[level];
        if (ms < kNemesisMinMillis) {
            continue;
        }
        long_enough = true;
        // bails / ms > out.value / out.millis
        if (bails > 0 && (!out.any || bails * out.millis > out.value * ms)) {
            out = Pick{true, level, names[level], ms, bails, {}};
        }
    }
    if (!out.any) {
        out.need = long_enough ? "a bail on a level with 10+ minutes" : "10 minutes on one level";
    }
    return out;
}

// Bails a minute, to a tenth: "1.4"
inline std::string per_minute_text(std::int64_t count, std::int64_t millis) {
    if (millis <= 0) {
        return "0";
    }
    const std::int64_t tenths = (count * 600000 + millis / 2) / millis;
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
}

// The trick landed most (trick_counts' order: ties by name); a bonus ("BIG DROP") or a manual is not a pick (is_pick_trick)
inline Pick signature_trick(const std::vector<Visit>& visits) {
    Pick out;
    for (const TrickCount& t : trick_counts(visits)) {
        if (t.landed > 0 && is_pick_trick(t.name)) {
            out.any = true;
            out.name = shown_name(t.name);
            out.value = t.landed;
            return out;
        }
    }
    out.need = "your first trick line";
    return out;
}

// The skater with the most time; `value` is the share of all the time skated (permille): the Loyalty. A tie goes to the skater played first. Visits whose
// skater is unknown count in the whole and never win.
inline Pick main_skater(const std::vector<Visit>& visits) {
    std::map<int, std::int64_t> time;
    std::vector<int> order;
    std::map<int, std::string> names;
    std::int64_t total = 0;
    for (const Visit& v : visits) {
        total += v.millis;
        if (v.skater < 0) {
            continue;
        }
        if (time.count(v.skater) == 0) {
            order.push_back(v.skater);
            names[v.skater] = v.skater_name.empty() ? opentony::scores::skater_name(v.skater) : v.skater_name;
        }
        time[v.skater] += v.millis;
    }
    Pick out;
    for (const int skater : order) {
        if (time[skater] > 0 && (!out.any || time[skater] > out.millis)) {
            out = Pick{true, skater, names[skater], time[skater], 0, {}};
        }
    }
    if (out.any) {
        out.value = total > 0 ? (out.millis * 1000 + total / 2) / total : 0;
    } else {
        out.need = "your first session";
    }
    return out;
}

// The fun facts: each worked out from the lifetime totals, and only those whose numbers exist. The page shows one, a different one each time it opens.
// Lengths at 291 units a metre (distance_text's estimate).
namespace detail {
inline constexpr std::int64_t kUnitsPerMetre = 291;
inline constexpr std::int64_t kHangarMetres = 86;        // the Hangar's world box, end to end (the plan's S1, from SKHAN.PSX): about 86 m
inline constexpr std::int64_t kSongMillis = 210000;      // a pop song: 3 min 30 s
inline constexpr std::int64_t kFilmMillis = 7200000;     // a feature film: 2 h

inline std::string times_text(std::int64_t n) { return opentony::scores::thousands(n) + (n == 1 ? " time" : " times"); }

// "every 45 s", "every 2 min" (seconds below two minutes)
inline std::string every_text(std::int64_t millis) {
    const std::int64_t seconds = (millis + 500) / 1000;
    return seconds < 120 ? std::to_string(seconds) + " s" : duration_text(millis);
}
}  // namespace detail

inline std::vector<std::string> fun_facts(const std::vector<Visit>& visits, Units u = Units::metric) {
    namespace sc = opentony::scores;
    const Totals t = lifetime(visits);
    std::vector<std::string> out;
    const std::int64_t dist = t.counter("dist");
    const std::int64_t hangar = dist / (detail::kHangarMetres * detail::kUnitsPerMetre);
    if (hangar >= 2) {
        out.push_back("You have skated the Hangar end to end " + detail::times_text(hangar) + ".");
    }
    const std::int64_t laps = dist / (400 * detail::kUnitsPerMetre);
    if (laps >= 1) {
        out.push_back("You have skated " + distance_text(dist, u) + ": " + sc::thousands(laps) + (laps == 1 ? " lap" : " laps") + " of a running track.");
    }
    const std::int64_t air = t.counter("air_ms");
    if (air >= detail::kFilmMillis) {
        const std::int64_t films = air / detail::kFilmMillis;
        out.push_back("Your air time is " + duration_text(air) + ": " + (films == 1 ? std::string("a feature film") : sc::thousands(films) + " feature films") + ".");
    } else if (air >= detail::kSongMillis) {
        const std::int64_t songs = air / detail::kSongMillis;
        out.push_back("Your air time is " + duration_text(air) + ": " + (songs == 1 ? std::string("a whole song") : sc::thousands(songs) + " songs") +
                      " spent off the ground.");
    }
    const std::int64_t bails = t.counter("bails");
    if (bails > 0 && t.millis > 0) {
        out.push_back("You bail once every " + detail::every_text(t.millis / bails) + " of skating.");
    }
    const std::int64_t tricks = t.counter("tricks");
    if (tricks > 0 && t.millis > 0) {
        out.push_back("You land a trick every " + detail::every_text(t.millis / tricks) + ".");
    }
    const std::int64_t grind = t.counter("grind_dist");
    static const std::pair<const char*, std::int64_t> kLengths[] = {   // metres; the longest the grinds pass
        {"the Golden Gate Bridge", 2737}, {"the Eiffel Tower is tall", 330}, {"a football pitch", 105}, {"an Olympic pool", 50}, {"a city bus", 12}};
    for (const auto& [what, metres] : kLengths) {
        if (grind >= metres * detail::kUnitsPerMetre) {
            out.push_back("Your grinds laid end to end: " + distance_text(grind, u) + ", longer than " + what + " (" +
                          distance_text(metres * detail::kUnitsPerMetre, u) + ").");
            break;
        }
    }
    const std::int64_t landed = t.counter("lines_landed");
    const std::int64_t perfect = t.counter("perfect");
    if (perfect > 0 && landed > 0) {
        out.push_back(percent_text(std::min<std::int64_t>((perfect * 1000 + landed / 2) / landed, 1000)) + " of your landings were Perfect.");
    }
    const std::int64_t switched = t.counter("switch");
    if (switched > 0 && tricks > 0) {
        out.push_back(percent_text((switched * 1000 + tricks / 2) / tricks) + " of your tricks were done switch.");
    }
    const std::size_t gaps = gaps_found(visits).size();
    if (gaps > 0) {
        out.push_back("You have found " + sc::thousands(static_cast<std::int64_t>(gaps)) + (gaps == 1 ? " gap." : " different gaps."));
    }
    return out;
}

// ------------------------------------------------------------ the Levels and Skaters sub-pages (S8, S9)

// The visits of one level, or of one skater (copies: a page works on its own subset with the same functions as the whole file)
template <typename Keep>
inline std::vector<Visit> visits_where(const std::vector<Visit>& visits, Keep keep) {
    std::vector<Visit> out;
    for (const Visit& v : visits) {
        if (keep(v)) {
            out.push_back(v);
        }
    }
    return out;
}
inline std::vector<Visit> level_visits(const std::vector<Visit>& visits, int level) {
    return visits_where(visits, [level](const Visit& v) { return v.level == level; });
}
inline std::vector<Visit> skater_visits(const std::vector<Visit>& visits, int skater) {
    return visits_where(visits, [skater](const Visit& v) { return v.skater == skater; });
}

// A level's or a skater's card: what was done there or with them
struct Place {
    int id = -1;
    std::string name;
    std::int64_t millis = 0;
    std::int64_t visits = 0;
    std::int64_t bails = 0;
    std::int64_t tricks = 0;
    std::int64_t dist = 0;
    bool has_dist = false;   // a visit with the motion counters (S4 on)
    bool any() const { return visits > 0; }
};

namespace detail {
inline void add_place(Place& p, const Visit& v) {
    ++p.visits;
    p.millis += v.millis;
    p.bails += std::max<std::int64_t>(v.counter("bails"), 0);
    p.tricks += std::max<std::int64_t>(v.counter("tricks"), 0);
    if (v.counters.count("dist") != 0) {
        p.has_dist = true;
        p.dist += std::max<std::int64_t>(v.counter("dist"), 0);
    }
}
}  // namespace detail

// Every level in the game's order (0..12), visited or not, and the custom park (13) once it has a visit
inline std::vector<Place> level_places(const std::vector<Visit>& visits) {
    std::vector<Place> out;
    for (int level = 0; level < kLevelCount; ++level) {
        Place p;
        p.id = level;
        p.name = opentony::scores::level_name(level);
        for (const Visit& v : visits) {
            if (v.level == level) {
                detail::add_place(p, v);
            }
        }
        if (level != opentony::scores::kCustomParkLevel || p.any()) {
            out.push_back(std::move(p));
        }
    }
    return out;
}

// Every skater in the game's order (0..19), skated or not, but the fourth created skater (16, kUnusedSkater below: the game offers three); visits of an unknown
// skater are not a card
inline std::vector<Place> skater_places(const std::vector<Visit>& visits) {
    std::vector<Place> out;
    for (int skater = 0; skater < static_cast<int>(opentony::scores::kSkaterNames.size()); ++skater) {
        if (skater == 16) {
            continue;
        }
        Place p;
        p.id = skater;
        p.name = opentony::scores::skater_name(skater);
        for (const Visit& v : visits) {
            if (v.skater == skater) {
                detail::add_place(p, v);
            }
        }
        out.push_back(std::move(p));
    }
    return out;
}

// "Tourist: 4 of 13 levels" (the custom park is not one of the game's levels): the places with a visit, of the ones given that are not the custom park
inline std::pair<int, int> visited_count(const std::vector<Place>& places, bool levels) {
    int visited = 0, of = 0;
    for (const Place& p : places) {
        if (levels && p.id == opentony::scores::kCustomParkLevel) {
            continue;
        }
        ++of;
        visited += p.any() ? 1 : 0;
    }
    return {visited, of};
}

// The records the Stats pages show, in this order: the single moments and the longest line. Never `best_combo`: a level's biggest combo is on its Levels card
// (level_best_combo), not a record. A key the page does not know (a later version's) comes after, by its key.
inline constexpr const char* kRecordKeys[] = {"longest_grind_ms",    "longest_grind_dist", "longest_manual_ms", "longest_manual_dist", "longest_air_ms",
                                              "highest_air",         "biggest_drop",       "longest_clean_ms",  "longest_line"};
// `top_speed` is still written but not shown (2026-12-03): the game caps the speed (about 2,450 units a second at any stat), so it was nearly the same everywhere
inline bool shown_record(const std::string& key) { return key != "best_combo" && key != "top_speed" && key != kGapKey && key != kGoalKey; }

// Every record the pages show, in kRecordKeys' order, each with its best when one is set (nullopt: not yet), then any other set record by its key: the
// tiles show from the start, a dash until the record is set
inline std::vector<std::pair<std::string, std::optional<BestRecord>>> record_slots(const std::vector<Visit>& visits) {
    const std::map<std::string, BestRecord> best = best_records(visits);
    std::vector<std::pair<std::string, std::optional<BestRecord>>> out;
    std::set<std::string> done;
    for (const char* key : kRecordKeys) {
        const auto found = best.find(key);
        out.emplace_back(key, found != best.end() ? std::optional<BestRecord>(found->second) : std::nullopt);
        done.insert(key);
    }
    for (const auto& [key, record] : best) {
        if (done.count(key) == 0 && shown_record(key)) {
            out.emplace_back(key, record);
        }
    }
    return out;
}

inline std::vector<std::pair<std::string, BestRecord>> record_list(const std::vector<Visit>& visits) {
    const std::map<std::string, BestRecord> best = best_records(visits);
    std::vector<std::pair<std::string, BestRecord>> out;
    std::set<std::string> done;
    for (const char* key : kRecordKeys) {
        const auto found = best.find(key);
        if (found != best.end()) {
            out.emplace_back(key, found->second);
        }
        done.insert(key);
    }
    for (const auto& [key, record] : best) {
        if (done.count(key) == 0 && shown_record(key)) {
            out.emplace_back(key, record);
        }
    }
    return out;
}

// A level's biggest combo (the `best_combo` records of its visits, in any mode): the points, -1 when none. A visit marked for a cheat sets none. The Records
// leave it out; the Levels cards show it beside the level's best score and speed run.
inline std::int64_t level_best_combo(const std::vector<Visit>& visits, int level) {
    std::int64_t best = -1;
    for (const Visit& v : visits) {
        if (v.cheat || v.level != level) {
            continue;
        }
        for (const Record& r : v.records) {
            if (r.key == "best_combo" && r.value > best) {
                best = r.value;
            }
        }
    }
    return best;
}

// One visit picked out of a list: the one with most bails ("Worst day at the office"), the longest ("Marathon"). A tie goes to the earlier visit.
struct VisitPick {
    bool any = false;
    std::size_t index = 0;     // into the visits given
    std::int64_t value = 0;    // its bails, its milliseconds
};

inline VisitPick worst_day(const std::vector<Visit>& visits) {
    VisitPick out;
    for (std::size_t k = 0; k < visits.size(); ++k) {
        const std::int64_t bails = visits[k].counter("bails");
        if (bails > 0 && (!out.any || bails > out.value)) {
            out = VisitPick{true, k, bails};
        }
    }
    return out;
}

inline VisitPick marathon(const std::vector<Visit>& visits) {
    VisitPick out;
    for (std::size_t k = 0; k < visits.size(); ++k) {
        if (visits[k].millis > 0 && (!out.any || visits[k].millis > out.value)) {
            out = VisitPick{true, k, visits[k].millis};
        }
    }
    return out;
}

// The skaters used on a level, or the levels skated by a skater: most time first, a tie to the one played first
struct UseRow {
    int id = -1;
    std::string name;
    std::int64_t millis = 0;
    std::int64_t visits = 0;
};

namespace detail {
template <typename Id, typename Name>
inline std::vector<UseRow> use_rows(const std::vector<Visit>& visits, Id id_of, Name name_of) {
    std::vector<UseRow> out;
    std::map<int, std::size_t> at;
    for (const Visit& v : visits) {
        const int id = id_of(v);
        auto found = at.find(id);
        if (found == at.end()) {
            found = at.emplace(id, out.size()).first;
            out.push_back(UseRow{id, name_of(v), 0, 0});
        }
        out[found->second].millis += v.millis;
        ++out[found->second].visits;
    }
    std::stable_sort(out.begin(), out.end(), [](const UseRow& a, const UseRow& b) { return a.millis > b.millis; });
    return out;
}
}  // namespace detail

inline std::vector<UseRow> skaters_used(const std::vector<Visit>& visits) {
    return detail::use_rows(visits, [](const Visit& v) { return v.skater; },
                            [](const Visit& v) { return v.skater_name.empty() ? std::string(opentony::scores::skater_name(v.skater)) : v.skater_name; });
}
inline std::vector<UseRow> levels_skated(const std::vector<Visit>& visits) {
    return detail::use_rows(visits, [](const Visit& v) { return v.level; },
                            [](const Visit& v) { return v.level_name.empty() ? std::string(opentony::scores::level_name(v.level)) : v.level_name; });
}

// The skater by level grid: the time and the visits of each pair that was played, keyed (skater, level)
struct GridCell {
    std::int64_t millis = 0;
    std::int64_t visits = 0;
};
inline std::map<std::pair<int, int>, GridCell> skater_level_grid(const std::vector<Visit>& visits) {
    std::map<std::pair<int, int>, GridCell> out;
    for (const Visit& v : visits) {
        GridCell& c = out[{v.skater, v.level}];
        c.millis += v.millis;
        ++c.visits;
    }
    return out;
}

// ---- tricks (S9) ----

// The landings by kind (air, grind, manual, lip, wall, bonus) from the trick lines, and the gaps from gaps_found
struct TrickSplit {
    std::int64_t landed[kTrickKindCount] = {};
    std::int64_t specials = 0;   // of all of them, specials (a special is also an air trick, a grind, ...)
    std::int64_t total() const {
        std::int64_t n = 0;
        for (const std::int64_t k : landed) {
            n += k;
        }
        return n;
    }
};

inline TrickSplit trick_split(const std::vector<Visit>& visits) {
    TrickSplit out;
    for (const Visit& v : visits) {
        for (const Trick& t : v.tricks) {
            if (!is_gap_name(t.name)) {
                out.landed[static_cast<int>(trick_kind(t.name))] += t.landed;
                out.specials += is_special_name(t.name) ? t.landed : 0;
            }
        }
    }
    for (const GapFound& g : gaps_found(visits)) {
        out.landed[static_cast<int>(TrickKind::gap)] += g.times;
    }
    return out;
}

// The different tricks landed (bonuses and gaps are not tricks)
inline std::int64_t vocabulary(const std::vector<Visit>& visits) {
    std::int64_t n = 0;
    for (const TrickCount& t : trick_counts(visits)) {
        n += t.landed > 0 && trick_kind(t.name) != TrickKind::bonus ? 1 : 0;
    }
    return n;
}

// The One-Trick Pony index: the top trick's share of every landing (bonuses and manuals left out), with a title. Twenty landings first.
inline constexpr std::int64_t kPonyMinLandings = 20;
struct Pony {
    bool known = false;
    std::string trick;
    std::int64_t permille = 0;
    std::string title;   // "One-Trick Pony" (a third or more), "Creature of Habit" (a sixth or more), "Mixed Bag"
    std::string need;
};
inline Pony one_trick_pony(const std::vector<Visit>& visits) {
    Pony out;
    std::int64_t all = 0, top = 0;
    std::string name;
    for (const TrickCount& t : trick_counts(visits)) {
        if (!is_pick_trick(t.name)) {
            continue;
        }
        all += t.landed;
        if (t.landed > top) {
            top = t.landed;
            name = shown_name(t.name);
        }
    }
    if (all < kPonyMinLandings) {
        out.need = std::to_string(kPonyMinLandings) + " tricks landed (" + std::to_string(all) + " so far)";
        return out;
    }
    out.known = true;
    out.trick = name;
    out.permille = (top * 1000 + all / 2) / all;
    out.title = out.permille >= 333 ? "One-Trick Pony" : out.permille >= 167 ? "Creature of Habit" : "Mixed Bag";
    return out;
}

// A trick of the game's own list (the launcher reads TRICKS.BIN through its trick catalog): its name as the list has it, its kind, a special or not
struct CatalogTrick {
    std::string name;     // the list's, lower case; a long one is cut short with a full stop ("front foot impos.")
    std::string label;    // as the launcher shows it
    TrickKind kind = TrickKind::air;
    bool special = false;
    std::string group;    // the trick menu's page: "Flip", "Grab", "Lip", "Manual" (empty: by `kind`)
};

// A landed name is a catalog trick when their words agree, a catalog word that ends in a full stop being the start of the landed one ("impos." of "impossible"),
// both without case, marks or a stance prefix
inline bool catalog_matches(const std::string& catalog_name, std::string_view landed_name) {
    const auto words = [](std::string_view text) {
        std::vector<std::string> out;
        std::string word;
        for (const char c : text) {
            if (c == ' ') {
                if (!word.empty()) {
                    out.push_back(word);
                }
                word.clear();
            } else {
                word += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
        }
        if (!word.empty()) {
            out.push_back(word);
        }
        return out;
    };
    const std::vector<std::string> a = words(match_key(catalog_name));
    const std::string landed_lower = detail::lower(shown_name(landed_name));
    for (const std::string& b_text : {match_key(landed_name), landed_lower}) {   // with and without a stance prefix ("fs shove it" is the list's own name)
        const std::vector<std::string> b = words(b_text);
        if (a.size() != b.size() || a.empty()) {
            continue;
        }
        bool same = true;
        for (std::size_t k = 0; k < a.size() && same; ++k) {
            if (a[k].size() > 1 && a[k].back() == '.') {
                same = b[k].compare(0, a[k].size() - 1, a[k], 0, a[k].size() - 1) == 0;
            } else {
                same = a[k] == b[k];
            }
        }
        if (same) {
            return true;
        }
    }
    return false;
}

// For each catalog trick, the times it was landed (by catalog_matches)
inline std::vector<std::int64_t> catalog_landed(const std::vector<Visit>& visits, const std::vector<CatalogTrick>& catalog) {
    std::vector<std::int64_t> out(catalog.size(), 0);
    const std::vector<TrickCount> counts = trick_counts(visits);
    for (std::size_t k = 0; k < catalog.size(); ++k) {
        for (const TrickCount& t : counts) {
            if (t.landed > 0 && catalog_matches(catalog[k].name, t.name)) {
                out[k] += t.landed;
            }
        }
    }
    return out;
}

// "Never landed yet": the catalog's ordinary flip, grab and lip tricks and manuals with no landing (indices into the catalog). Grinds are left out: the game
// names them by stance and a base the list does not hold (50-50, boardslide, smith...), so the list cannot say honestly which were never done. Specials are
// a list of their own (specials = true: the catalog's specials with no landing).
inline std::vector<std::size_t> never_landed(const std::vector<Visit>& visits, const std::vector<CatalogTrick>& catalog, bool specials = false) {
    const std::vector<std::int64_t> landed = catalog_landed(visits, catalog);
    std::vector<std::size_t> out;
    for (std::size_t k = 0; k < catalog.size(); ++k) {
        if (landed[k] == 0 && catalog[k].special == specials && (specials || catalog[k].kind != TrickKind::grind)) {
            out.push_back(k);
        }
    }
    return out;
}

// How many of the catalog's tricks of that kind (ordinary or specials) were landed, of how many: the never_landed rule's
inline std::pair<std::int64_t, std::int64_t> catalog_reach(const std::vector<Visit>& visits, const std::vector<CatalogTrick>& catalog, bool specials = false) {
    const std::vector<std::int64_t> landed = catalog_landed(visits, catalog);
    std::int64_t got = 0, of = 0;
    for (std::size_t k = 0; k < catalog.size(); ++k) {
        if (catalog[k].special == specials && (specials || catalog[k].kind != TrickKind::grind)) {
            ++of;
            got += landed[k] > 0 ? 1 : 0;
        }
    }
    return {got, of};
}

// The specials landed (names in braces), most first
inline std::vector<TrickCount> specials_landed(const std::vector<Visit>& visits) {
    std::vector<TrickCount> out;
    for (const TrickCount& t : trick_counts(visits)) {
        if (is_special_name(t.name) && t.landed > 0) {
            out.push_back(t);
        }
    }
    return out;
}

// ---- the trick checklist (Stats > Tricks) ----

// The grinds: the game names a grind by stance and base, and TRICKS.BIN's grind table holds these 26 (13 bases, BS and FS; the trick list itself has only
// bluntslide and nosebluntslide, without a stance, so its two are left out of the checklist for these). A landed grind is one of them by its name, case ignored.
inline constexpr const char* kGrindNames[] = {"BS 50-50",      "FS 50-50",      "BS 5-0",        "FS 5-0",         "BS NoseGrind",      "FS NoseGrind",
                                              "BS Boardslide", "FS Boardslide", "BS Lipslide",   "FS Lipslide",    "BS Noseslide",      "FS Noseslide",
                                              "BS Tailslide",  "FS Tailslide",  "BS Crooked",    "FS Crooked",     "BS Overcrook",      "FS Overcrook",
                                              "BS Smith",      "FS Smith",      "BS Feeble",     "FS Feeble",      "BS Bluntslide",     "FS Bluntslide",
                                              "BS Nosebluntslide", "FS Nosebluntslide"};

struct ChecklistTrick {
    std::string label;
    std::int64_t landed = 0;   // times
};
struct ChecklistGroup {
    std::string title;   // "Flip", "Grab", "Lip", "Manual", "Grind" (or "Air" for a catalog without pages)
    std::vector<ChecklistTrick> tricks;
    std::int64_t got() const {
        std::int64_t n = 0;
        for (const ChecklistTrick& t : tricks) {
            n += t.landed > 0 ? 1 : 0;
        }
        return n;
    }
};

// Every ordinary trick of the game, by page, each with the times it was landed in a visit with no cheat mark: the catalog's flip, grab, lip and manual tricks,
// then the 26 grinds. Specials are special_checklist's.
inline std::vector<ChecklistGroup> trick_checklist(const std::vector<Visit>& all, const std::vector<CatalogTrick>& catalog) {
    const std::vector<Visit> visits = clean_visits(all);
    const std::vector<std::int64_t> landed = catalog_landed(visits, catalog);
    std::vector<ChecklistGroup> out;
    const auto group = [&out](const std::string& title) -> ChecklistGroup& {
        for (ChecklistGroup& g : out) {
            if (g.title == title) {
                return g;
            }
        }
        out.push_back(ChecklistGroup{title, {}});
        return out.back();
    };
    for (const char* title : {"Flip", "Grab", "Lip"}) {   // the menu's order, whatever order the list has
        group(title);
    }
    for (std::size_t k = 0; k < catalog.size(); ++k) {
        const CatalogTrick& c = catalog[k];
        if (c.special || c.kind == TrickKind::grind || c.kind == TrickKind::manual) {   // manuals link the others: not on the list
            continue;
        }
        const std::string title = !c.group.empty() ? c.group : c.kind == TrickKind::lip ? "Lip" : c.kind == TrickKind::manual ? "Manual" : "Air";
        group(title).tricks.push_back(ChecklistTrick{trick_case(c.label), landed[k]});
    }
    ChecklistGroup& grinds = group("Grind");
    const std::vector<TrickCount> counts = trick_counts(visits);
    for (const char* name : kGrindNames) {
        ChecklistTrick t{name, 0};
        const std::string want = detail::lower(name);
        for (const TrickCount& c : counts) {
            if (c.landed > 0 && detail::lower(shown_name(c.name)) == want) {
                t.landed += c.landed;
            }
        }
        grinds.tricks.push_back(std::move(t));
    }
    std::erase_if(out, [](const ChecklistGroup& g) { return g.tricks.empty(); });
    return out;
}

// Every special of the game, in the list's order, each with the times it was landed in a visit with no cheat mark
inline std::vector<ChecklistTrick> special_checklist(const std::vector<Visit>& visits, const std::vector<CatalogTrick>& catalog) {
    const std::vector<std::int64_t> landed = catalog_landed(clean_visits(visits), catalog);
    std::vector<ChecklistTrick> out;
    for (std::size_t k = 0; k < catalog.size(); ++k) {
        if (catalog[k].special) {
            out.push_back(ChecklistTrick{trick_case(catalog[k].label), landed[k]});
        }
    }
    return out;
}

// A skater's own specials (the names of the set a new career gives them: TrickCatalog::skater_set), each with the times that skater landed it. Any skater can
// be given any special, so this is only the skater's own few; a name the catalog does not hold is left out.
inline std::vector<ChecklistTrick> own_specials(const std::vector<Visit>& visits, const std::vector<CatalogTrick>& catalog, int skater,
                                                const std::vector<std::string>& own) {
    const std::vector<Visit> mine = clean_visits(skater_visits(visits, skater));   // no cheat mark, as the checklists
    const std::vector<std::int64_t> landed = catalog_landed(mine, catalog);
    std::vector<ChecklistTrick> out;
    for (const std::string& name : own) {
        for (std::size_t k = 0; k < catalog.size(); ++k) {
            if (catalog[k].special && detail::lower(catalog[k].name) == detail::lower(name)) {
                out.push_back(ChecklistTrick{trick_case(catalog[k].label), landed[k]});
                break;
            }
        }
    }
    return out;
}

// ---- bailed lines (S11) ----

// The share of a trick's tries that landed, in permille (a trick with no bailed try is 1000)
inline std::int64_t landing_rate(const TrickCount& t) {
    const std::int64_t tries = t.attempts();
    return tries > 0 ? (t.landed * 1000 + tries / 2) / tries : 0;
}

// Whether the file has bailed lines' tricks at all (S11 on): before it, Kryptonite and the rates would read as "never bails"
inline bool has_bailed_tricks(const std::vector<Visit>& visits) {
    for (const Visit& v : visits) {
        for (const Trick& t : v.tricks) {
            if (t.bailed > 0) {
                return true;
            }
        }
    }
    return false;
}

// Kryptonite: the trick bailed on most (the last trick of a bailed line), at least five times; a tie to the one landed less, then by name
inline constexpr std::int64_t kKryptoniteMin = 5;
inline Pick kryptonite(const std::vector<Visit>& visits) {
    Pick out;
    std::optional<TrickCount> best;
    for (const TrickCount& t : trick_counts(visits)) {
        if (t.bailed_on < kKryptoniteMin || !is_pick_trick(t.name)) {
            continue;
        }
        if (!best || t.bailed_on > best->bailed_on || (t.bailed_on == best->bailed_on && t.landed < best->landed)) {
            best = t;
        }
    }
    if (!best) {
        out.need = "5 bails on one trick";
        return out;
    }
    out.any = true;
    out.name = shown_name(best->name);
    out.value = best->bailed_on;
    out.millis = best->landed;   // its landings, for the card's line
    return out;
}

// Most attempted: landed + bailed, the most; a tie to the trick_counts order (most landed, then by name)
inline Pick most_attempted(const std::vector<Visit>& visits) {
    Pick out;
    std::int64_t best = 0;
    for (const TrickCount& t : trick_counts(visits)) {
        if (is_pick_trick(t.name) && t.attempts() > best) {
            best = t.attempts();
            out.any = true;
            out.name = shown_name(t.name);
            out.value = t.attempts();
            out.millis = t.landed;
        }
    }
    if (!out.any) {
        out.need = "your first trick";
    }
    return out;
}

// ---- career goals (S12) ----

// Each goal got (the `goal` records: the ms of skating into the visit), one a level and goal, by level and goal number: the fastest, the times got (a career save
// gives a goal once a skater; a speed run every run) and the skaters who got it. A visit marked for a cheat counts for nothing.
struct GoalTime {
    int level = 0;
    int number = -1;          // the goal's place on its level (0..9), -1 when the text has none
    std::string words;        // "Collect S-K-A-T-E"
    std::int64_t best = -1;   // ms; -1 when no record had a time
    std::int64_t times = 0;   // visits that got it
    std::string date;         // of the fastest
    std::string skater_name;
    std::vector<std::string> skaters;   // the different skaters who got it, by skater number (the first name seen for each)
    std::vector<int> skater_ids;        // their numbers, in the same order
};

inline std::vector<GoalTime> goal_times(const std::vector<Visit>& visits) {
    std::map<std::pair<int, std::string>, GoalTime> found;
    std::map<std::pair<int, std::string>, std::map<int, std::string>> skaters;
    for (const Visit& v : visits) {
        if (v.cheat) {
            continue;
        }
        for (const Record& r : v.records) {
            if (r.key != kGoalKey || r.text.empty()) {
                continue;
            }
            int number = -1;
            std::string words = r.text;
            const std::size_t dot = r.text.find(". ");
            if (dot != std::string::npos && dot > 0 && dot <= 2 && std::isdigit(static_cast<unsigned char>(r.text[0]))) {
                number = std::stoi(r.text.substr(0, dot));
                words = r.text.substr(dot + 2);
            }
            const std::pair<int, std::string> key{v.level, detail::lower(words)};
            GoalTime& g = found[key];
            skaters[key].emplace(v.skater, v.skater_name);
            if (g.words.empty()) {
                g.level = v.level;
                g.number = number;
                g.words = words;
            }
            ++g.times;
            if (r.value >= 0 && (g.best < 0 || r.value < g.best)) {
                g.best = r.value;
                g.date = v.date;
                g.skater_name = v.skater_name;
            }
        }
    }
    std::vector<GoalTime> out;
    for (auto& [key, g] : found) {
        for (const auto& [number, name] : skaters[key]) {
            g.skaters.push_back(name);
            g.skater_ids.push_back(number);
        }
        out.push_back(std::move(g));
    }
    std::stable_sort(out.begin(), out.end(), [](const GoalTime& a, const GoalTime& b) {
        return a.level != b.level ? a.level < b.level : a.number != b.number ? a.number < b.number : a.words < b.words;
    });
    return out;
}

// A level's career goals as the level table words them (0x0053c1f8 + level x 0x1ac + 0xb8 + goal x 0x18, +0x10; scripts/play/stats/goal_names.py reads them
// out of a static image). Only the five goal levels: the contests (Marseille, Skate Street, the Bullring) give medals, Chopper Drop and Skatepark Heaven have no
// rows, and Downhill Jam, the Skate Park and the Warehouse carry copies of the Hangar's that no career reaches.
inline constexpr int kGoalsALevel = 10;
inline const char* const* level_goals(int level) {
    static constexpr const char* kHangar[kGoalsALevel] = {"High Score - 10,000", "Pro Score - 25,000", "SICK Score! - 75,000", "Collect S-K-A-T-E",
                                                         "Barrel Hunt", "Collect 5 Pilot Wings", "Nosegrind Over The Pipe", "Hit 3 Hangtime Gaps",
                                                         "Find The Secret Tape", "100% Goals and Cash"};
    static constexpr const char* kSchool[kGoalsALevel] = {"High Score - 15,000", "Pro Score - 40,000", "SICK Score! - 100,000", "Collect S-K-A-T-E",
                                                         "Wallride 5 Bells", "Collect 5 Hall Passes", "Kickflip TC's Roof Gap", "Grind 3 Roll Call Rails",
                                                         "Find the Secret Tape", "100% Goals and Cash"};
    static constexpr const char* kNewYork[kGoalsALevel] = {"High Score - 20,000", "Pro Score - 50,000", "SICK Score! - 150,000", "Collect S-K-A-T-E",
                                                          "Ollie the Hydrants", "5 Subway Tokens", "50-50 Joey's Sculpture", "Grind the Subway Rails",
                                                          "Find The Secret Tape", "100% Goals and Cash"};
    static constexpr const char* kVenice[kGoalsALevel] = {"High Score - 40,000", "Pro Score - 100,000", "SICK Score! - 200,000", "Collect S-K-A-T-E",
                                                         "Ollie the Magic Bum 5x", "Collect 5 Spray Cans", "Tailslide Venice Ledge", "Hit 4 VB Transfers",
                                                         "Find the Secret Tape", "100% Goals and Cash"};
    static constexpr const char* kPhilly[kGoalsALevel] = {"High Score - 50,000", "Pro Score - 125,000", "SICK Score! - 250,000", "Collect S-K-A-T-E",
                                                         "Drain the Fountain", "Collect 5 Bells", "Bluntslide the Awning", "Liptrick 4 Skatepark Lips",
                                                         "Find The Secret Tape", "100% Goals and Cash"};
    switch (level) {
        case 0: return kHangar;
        case 1: return kSchool;
        case 3: return kNewYork;
        case 4: return kVenice;
        case 6: return kPhilly;
        default: return nullptr;
    }
}

// A level's goals, each with goal_times' fastest when the stats saw it got (got = false: never seen got)
struct GoalRow {
    std::string words;
    bool got = false;
    GoalTime time;   // when got
};
inline std::vector<GoalRow> goal_checklist(const std::vector<Visit>& visits, int level) {
    std::vector<GoalRow> out;
    const char* const* goals = level_goals(level);
    if (goals == nullptr) {
        return out;
    }
    const std::vector<GoalTime> times = goal_times(visits);
    for (int n = 0; n < kGoalsALevel; ++n) {
        GoalRow row{goals[n], false, {}};
        for (const GoalTime& g : times) {
            if (g.level == level && (g.number == n || (g.number < 0 && detail::lower(g.words) == detail::lower(row.words)))) {
                row.got = true;
                row.time = g;
                break;
            }
        }
        out.push_back(std::move(row));
    }
    return out;
}

// A skater's career as the stats saw it: the ten goals of each goal level (got in a visit with this skater, goal_checklist's rule) and a gold at each contest
// (Marseille, Skate Street, the Bullring: a competition run on the scores board with this skater and a gold medal). 50 goals and 3 golds make 53.
inline constexpr int kContestLevels[3] = {2, 5, 7};
struct CareerRow {
    int level = 0;
    bool contest = false;
    int got = 0;          // goals got; a contest: 1 with a gold
    int total = 0;        // 10; a contest: 1
    std::string medal;    // a contest's best medal: "gold", "silver", "bronze", empty for none
    std::vector<std::string> missing;   // a goal level's goals not got, in the level table's words
};
struct Career {
    std::vector<CareerRow> rows;   // the goal levels, then the contests, in level order
    int got = 0;
    int total = 0;
};
inline Career skater_career(const std::vector<Visit>& visits, int skater, const std::vector<opentony::scores::Record>& runs) {
    namespace sc = opentony::scores;
    Career out;
    std::vector<Visit> mine;
    for (const Visit& v : visits) {
        if (v.skater == skater) {
            mine.push_back(v);
        }
    }
    const auto medal_rank = [](const std::string& m) { return m == "gold" ? 3 : m == "silver" ? 2 : m == "bronze" ? 1 : 0; };
    for (int level = 0; level < kLevelCount; ++level) {
        CareerRow row;
        row.level = level;
        if (level_goals(level) != nullptr) {
            for (const GoalRow& g : goal_checklist(mine, level)) {
                if (g.got) {
                    ++row.got;
                } else {
                    row.missing.push_back(g.words);
                }
            }
            row.total = kGoalsALevel;
        } else if (std::find(std::begin(kContestLevels), std::end(kContestLevels), level) != std::end(kContestLevels)) {
            row.contest = true;
            row.total = 1;
            for (const sc::Record& r : runs) {
                if (r.mode == sc::Mode::Competition && r.level == level && r.skater == skater && medal_rank(r.medal) > medal_rank(row.medal)) {
                    row.medal = r.medal;
                }
            }
            row.got = row.medal == "gold" ? 1 : 0;
        } else {
            continue;
        }
        out.got += row.got;
        out.total += row.total;
        out.rows.push_back(std::move(row));
    }
    return out;
}

// A contest level's golds on the scores board (a level's Stats page): every competition run there with a gold medal, and the different skaters who won one,
// in the roster's order. The board only grows, so every gold since it began is counted.
inline bool is_contest_level(int level) {
    return std::find(std::begin(kContestLevels), std::end(kContestLevels), level) != std::end(kContestLevels);
}
struct ContestGolds {
    int golds = 0;
    std::vector<int> skaters;   // the skaters with a gold here, by id
};
inline ContestGolds contest_golds(const std::vector<opentony::scores::Record>& runs, int level) {
    namespace sc = opentony::scores;
    ContestGolds out;
    std::vector<bool> won(sc::kSkaterNames.size(), false);
    for (const sc::Record& r : runs) {
        if (r.mode == sc::Mode::Competition && r.level == level && r.medal == "gold") {
            ++out.golds;
            if (r.skater >= 0 && r.skater < static_cast<int>(won.size())) {
                won[static_cast<std::size_t>(r.skater)] = true;
            }
        }
    }
    for (std::size_t k = 0; k < won.size(); ++k) {
        if (won[k]) {
            out.skaters.push_back(static_cast<int>(k));
        }
    }
    return out;
}

// ---- the skaters, completion and points ----

// The roster the launcher counts: the game's 20 character rows but the fourth created skater (character 16), which the game never offers (its create screens keep
// three): the 13 pros, the three created skaters and the three secret ones (Officer Dick, Private Carrera, Spider-Man). Each one counts toward completion.
inline constexpr int kUnusedSkater = 16;
inline constexpr int kSkaterCount = static_cast<int>(opentony::scores::kSkaterNames.size()) - 1;   // 19
inline bool is_listed_skater(int skater) { return skater >= 0 && skater < static_cast<int>(opentony::scores::kSkaterNames.size()) && skater != kUnusedSkater; }

// How many of the roster's skaters a set holds (each once)
inline int skater_count(const std::vector<int>& skaters) {
    std::set<int> seen;
    for (const int s : skaters) {
        if (is_listed_skater(s)) {
            seen.insert(s);
        }
    }
    return static_cast<int>(seen.size());
}
// "3 / 19 skaters"
inline std::string skater_count_text(int count) { return std::to_string(count) + " / " + std::to_string(kSkaterCount) + " skaters"; }

// A level's completion: every gap of the game's checklist found (any skater), every goal got with each of the 19 skaters, and on a contest a gold with each one,
// each one item. `total` 0: the level has none of them (Downhill Jam, the Skate Park, the Warehouse, a park)
struct Completion {
    int gaps = 0, gaps_total = 0;
    int goals = 0, goals_total = 0;   // goal-skater pairs: 10 goals x 19 skaters on a goal level
    int golds = 0, golds_total = 0;   // skaters with a gold: 19 on a contest
    int got() const { return gaps + goals + golds; }
    int total() const { return gaps_total + goals_total + golds_total; }
};
inline Completion level_completion(const std::vector<Visit>& visits, const std::vector<opentony::scores::Record>& runs, int level) {
    Completion out;
    std::vector<Visit> here;
    for (const Visit& v : visits) {
        if (v.level == level) {
            here.push_back(v);
        }
    }
    out.gaps_total = level_gap_total(level);
    if (out.gaps_total > 0) {
        out.gaps = std::min(static_cast<int>(gaps_found(here).size()), out.gaps_total);
    }
    if (level_goals(level) != nullptr) {
        out.goals_total = kGoalsALevel * kSkaterCount;
        for (const GoalRow& g : goal_checklist(here, level)) {
            out.goals += g.got ? skater_count(g.time.skater_ids) : 0;
        }
    }
    if (is_contest_level(level)) {
        out.golds_total = kSkaterCount;
        out.golds = skater_count(contest_golds(runs, level).skaters);
    }
    return out;
}

// A share as a whole percent, rounded down so 100% means all of it
inline std::string percent_of(int got, int total) {
    if (total <= 0) {
        return "-";
    }
    return std::to_string(static_cast<std::int64_t>(got) * 100 / total) + "%";
}

// Every point scored (the `points` counter: what each run's score gained) in the visits with no cheat mark
inline std::int64_t total_points(const std::vector<Visit>& visits) {
    std::int64_t sum = 0;
    for (const Visit& v : visits) {
        if (!v.cheat) {
            sum += std::max<std::int64_t>(v.counter("points"), 0);
        }
    }
    return sum;
}
// Whether any visit counted points (a file from before the counter has none: the launcher shows "-", not 0)
inline bool has_points(const std::vector<Visit>& visits) {
    return std::any_of(visits.begin(), visits.end(), [](const Visit& v) { return v.counters.count("points") != 0; });
}
// 999,999, then 1.2m, then 1.2b (one decimal, rounded down, so 1,999,999 is 1.9m)
inline std::string points_text(std::int64_t points) {
    if (points < 1000000) {
        return opentony::scores::thousands(points);
    }
    const bool billions = points >= 1000000000;
    const std::int64_t tenths = points / (billions ? 100000000 : 100000);
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + (billions ? "b" : "m");
}

// ---- where you skate and bail (S13) ----

// A level's ride cells summed over its visits (one cell size: a visit with another is left out), its bails, and the extent
struct Heat {
    std::int32_t cell_size = 0;
    std::map<std::pair<std::int32_t, std::int32_t>, std::int64_t> cells;   // (cx, cz) -> ms
    std::vector<Spot> bails;
    std::int32_t min_cx = 0, max_cx = 0, min_cz = 0, max_cz = 0;          // over the cells and the bails
    std::int64_t max_millis = 0;
    bool any() const { return !cells.empty() || !bails.empty(); }
};

inline std::int32_t cell_of(std::int32_t units, std::int32_t size) {
    return size > 0 ? static_cast<std::int32_t>(units >= 0 ? units / size : -((-static_cast<std::int64_t>(units) + size - 1) / size)) : 0;
}

inline Heat heat_map(const std::vector<Visit>& visits) {
    Heat out;
    for (const Visit& v : visits) {
        if (v.cell_size > 0 && out.cell_size == 0) {
            out.cell_size = v.cell_size;
        }
    }
    bool first = true;
    const auto extend = [&](std::int32_t cx, std::int32_t cz) {
        if (first) {
            out.min_cx = out.max_cx = cx;
            out.min_cz = out.max_cz = cz;
            first = false;
        }
        out.min_cx = std::min(out.min_cx, cx);
        out.max_cx = std::max(out.max_cx, cx);
        out.min_cz = std::min(out.min_cz, cz);
        out.max_cz = std::max(out.max_cz, cz);
    };
    for (const Visit& v : visits) {
        if (v.cell_size == out.cell_size && out.cell_size > 0) {
            for (const Cell& c : v.cells) {
                std::int64_t& ms = out.cells[{c.cx, c.cz}];
                ms += c.millis;
                out.max_millis = std::max(out.max_millis, ms);
                extend(c.cx, c.cz);
            }
        }
        for (const Spot& s : v.bail_spots) {
            out.bails.push_back(s);
            if (out.cell_size > 0) {
                extend(cell_of(s.x, out.cell_size), cell_of(s.z, out.cell_size));
            }
        }
    }
    return out;
}

// The bail hotspot: the patch of three by three cells (about 6 m across) with most bails, at least three; named by its middle cell, a tie to the cell first in
// (cx, cz) order. One cell (2 m) is too small a target: the same rail bailed off three times rarely lands in one.
inline constexpr std::int32_t kHotspotReach = 1;   // cells each way from the middle
struct Hotspot {
    bool any = false;
    std::int32_t cx = 0, cz = 0;   // the middle cell
    std::int64_t bails = 0;
    char doing = '-';   // what most of them were doing
};
inline Hotspot bail_hotspot(const Heat& heat) {
    Hotspot out;
    if (heat.cell_size <= 0) {
        return out;
    }
    std::map<std::pair<std::int32_t, std::int32_t>, std::map<char, std::int64_t>> at;
    for (const Spot& s : heat.bails) {
        ++at[{cell_of(s.x, heat.cell_size), cell_of(s.z, heat.cell_size)}][s.doing];
    }
    for (const auto& [cell, unused] : at) {
        std::map<char, std::int64_t> doing;
        std::int64_t n = 0;
        for (std::int32_t dx = -kHotspotReach; dx <= kHotspotReach; ++dx) {
            for (std::int32_t dz = -kHotspotReach; dz <= kHotspotReach; ++dz) {
                const auto near = at.find({cell.first + dx, cell.second + dz});
                if (near == at.end()) {
                    continue;
                }
                for (const auto& [d, count] : near->second) {
                    doing[d] += count;
                    n += count;
                }
            }
        }
        if (n >= 3 && n > out.bails) {
            std::int64_t most = 0;
            char what = '-';
            for (const auto& [d, count] : doing) {
                if (count > most) {
                    most = count;
                    what = d;
                }
            }
            out = Hotspot{true, cell.first, cell.second, n, what};
        }
    }
    return out;
}

inline const char* doing_text(char d) {
    switch (d) {
        case 'g': return "rolling";
        case 'm': return "in a manual";
        case 'a': return "in the air";
        case 'r': return "on a rail";
        case 'w': return "on a wall";
        case 'l': return "on a lip";
        default: return "skating";
    }
}

// ------------------------------------------------------------ the Records and History sub-pages (S10)

struct CivilDate {
    std::int64_t year = 1970;
    unsigned month = 1;
    unsigned day = 1;
};
inline CivilDate civil_from_days(std::int64_t z) {
    z += 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    return CivilDate{static_cast<std::int64_t>(yoe) + era * 400 + (m <= 2 ? 1 : 0), m, d};
}

// 0 Monday .. 6 Sunday (1970-01-01 was a Thursday)
inline int weekday(std::int64_t day) { return static_cast<int>(((day % 7) + 7 + 3) % 7); }
inline constexpr const char* kWeekdayNames[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
inline constexpr const char* kMonthNames[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

// "26 Nov 2026"
inline std::string day_text(std::int64_t day) {
    const CivilDate c = civil_from_days(day);
    return std::to_string(c.day) + " " + kMonthNames[c.month - 1] + " " + std::to_string(c.year);
}

// The start's hour (0..23), -1 when the date has none
inline int hour_of(std::string_view date) {
    if (date.size() < 13 || date[10] != ' ') {
        return -1;
    }
    const auto h = detail::number(date.substr(11, 2));
    return h && *h >= 0 && *h < 24 ? static_cast<int>(*h) : -1;
}

// A record's timeline: each visit that moved it (a larger value than any before, in the file's order; a tie does not move it; marked visits never do)
struct RecordStep {
    std::string date;
    std::int64_t value = 0;
    std::int64_t visit_id = 0;
};
inline std::vector<RecordStep> record_timeline(const std::vector<Visit>& visits, const std::string& key) {
    std::vector<RecordStep> out;
    for (const Visit& v : visits) {
        if (v.cheat) {
            continue;
        }
        for (const Record& r : v.records) {
            if (r.key == key && (out.empty() || r.value > out.back().value)) {
                out.push_back(RecordStep{v.date, r.value, v.id});
            }
        }
    }
    return out;
}

// "standing for 12 days": the days from the record's date to today (0 today)
inline std::int64_t standing_days(const std::string& date, std::int64_t today) {
    const auto day = day_number(date);
    return day ? std::max<std::int64_t>(today - *day, 0) : 0;
}
inline std::string standing_text(std::int64_t days) {
    return days == 0 ? std::string("set today") : days == 1 ? std::string("held 1 day") : "held " + std::to_string(days) + " days";
}

// Time skated each day (the visit's start's local date), oldest first
inline std::map<std::int64_t, std::int64_t> millis_per_day(const std::vector<Visit>& visits) {
    std::map<std::int64_t, std::int64_t> out;
    for (const Visit& v : visits) {
        if (const auto day = day_number(v.date)) {
            out[*day] += v.millis;
        }
    }
    return out;
}

// The streaks of days played in a row: the longest, and the current one (ending today, or yesterday: today may not be played yet)
struct Streaks {
    std::int64_t current = 0;
    std::int64_t longest = 0;
    std::int64_t longest_end = 0;   // the longest's last day
};
inline Streaks streaks(const std::vector<Visit>& visits, std::int64_t today) {
    Streaks out;
    std::int64_t run = 0, last = 0;
    bool any = false;
    for (const auto& [day, ms] : millis_per_day(visits)) {
        run = any && day == last + 1 ? run + 1 : 1;
        if (run > out.longest) {
            out.longest = run;
            out.longest_end = day;
        }
        last = day;
        any = true;
    }
    out.current = any && (last == today || last == today - 1) ? run : 0;
    return out;
}

// When you play: the time by the start's hour and by the day of the week
struct WhenProfile {
    std::int64_t by_hour[24] = {};
    std::int64_t by_weekday[7] = {};
    std::int64_t total = 0;
};
inline WhenProfile when_profile(const std::vector<Visit>& visits) {
    WhenProfile out;
    for (const Visit& v : visits) {
        const int hour = hour_of(v.date);
        const auto day = day_number(v.date);
        if (hour < 0 || !day) {
            continue;
        }
        out.by_hour[hour] += v.millis;
        out.by_weekday[weekday(*day)] += v.millis;
        out.total += v.millis;
    }
    return out;
}

// The title for when you play: "Weekend Warrior" (Saturday and Sunday two thirds of the time, three days played or more), "Night Owl" (22:00 to 04:59 two fifths),
// "Early Bird" (05:00 to 09:59 two fifths), else the part of the day with most: "Lunch Break Legend" (10 to 16), "Prime Time" (17 to 21). Ten minutes first.
inline constexpr std::int64_t kWhenMinMillis = 10 * 60 * 1000;
struct WhenTitle {
    bool known = false;
    std::string title;
    std::string why;
    std::string need;
};
inline WhenTitle when_title(const std::vector<Visit>& visits) {
    const WhenProfile p = when_profile(visits);
    WhenTitle out;
    if (p.total < kWhenMinMillis) {
        out.need = "10 minutes of skating (" + duration_text(p.total) + " so far)";
        return out;
    }
    out.known = true;
    const auto share = [&p](int from, int to) {   // hours from..to, wrapping past midnight; in permille
        std::int64_t ms = 0;
        for (int h = from;; h = (h + 1) % 24) {
            ms += p.by_hour[h];
            if (h == to) {
                break;
            }
        }
        return (ms * 1000 + p.total / 2) / p.total;
    };
    const std::int64_t weekend = ((p.by_weekday[5] + p.by_weekday[6]) * 1000 + p.total / 2) / p.total;
    const std::int64_t night = share(22, 4), early = share(5, 9), day = share(10, 16), evening = share(17, 21);
    if (weekend * 3 >= 2000 && millis_per_day(visits).size() >= 3) {
        out.title = "Weekend Warrior";
        out.why = percent_text(weekend) + " of your skating on weekends";
    } else if (night * 5 >= 2000) {
        out.title = "Night Owl";
        out.why = percent_text(night) + " of your skating between 10 pm and 5 am";
    } else if (early * 5 >= 2000) {
        out.title = "Early Bird";
        out.why = percent_text(early) + " of your skating between 5 and 10 am";
    } else if (day >= evening) {
        out.title = "Lunch Break Legend";
        out.why = percent_text(day) + " of your skating between 10 am and 5 pm";
    } else {
        out.title = "Prime Time";
        out.why = percent_text(evening) + " of your skating between 5 and 10 pm";
    }
    return out;
}

// Bails a minute by week (weeks from Monday), oldest first, and whether it is falling
struct WeekRate {
    std::int64_t start = 0;   // the Monday
    std::int64_t millis = 0;
    std::int64_t bails = 0;
};
inline std::vector<WeekRate> weekly_bails(const std::vector<Visit>& visits) {
    std::map<std::int64_t, WeekRate> weeks;
    for (const Visit& v : visits) {
        if (const auto day = day_number(v.date)) {
            const std::int64_t monday = *day - weekday(*day);
            WeekRate& w = weeks[monday];
            w.start = monday;
            w.millis += v.millis;
            w.bails += std::max<std::int64_t>(v.counter("bails"), 0);
        }
    }
    std::vector<WeekRate> out;
    for (const auto& [day, w] : weeks) {
        out.push_back(w);
    }
    return out;
}

// The trend over the weeks with five minutes or more, three such weeks first: the least-squares slope of their bails a minute. "Getting better" when it falls by
// a tenth or more from the first such week's fitted value to the last's, "More bails lately" when it rises as much, else "Steady".
inline constexpr std::int64_t kWeekMinMillis = 5 * 60 * 1000;
struct Trend {
    bool known = false;
    std::string title;
    std::string why;
    std::string need;
};
inline Trend bail_trend(const std::vector<WeekRate>& weeks) {
    std::vector<std::pair<double, double>> points;   // (week index, bails a minute)
    for (const WeekRate& w : weeks) {
        if (w.millis >= kWeekMinMillis) {
            points.emplace_back(static_cast<double>((w.start - weeks.front().start) / 7), static_cast<double>(w.bails) * 60000.0 / static_cast<double>(w.millis));
        }
    }
    Trend out;
    if (points.size() < 3) {
        out.need = "3 weeks of play (" + std::to_string(points.size()) + " so far)";
        return out;
    }
    out.known = true;
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (const auto& [x, y] : points) {
        sx += x;
        sy += y;
        sxx += x * x;
        sxy += x * y;
    }
    const double n = static_cast<double>(points.size());
    const double slope = (n * sxy - sx * sy) / std::max(n * sxx - sx * sx, 1e-9);
    const double mean = sy / n, first = mean + slope * (points.front().first - sx / n), last = mean + slope * (points.back().first - sx / n);
    const auto tenths = [](double rate) {
        const std::int64_t t = static_cast<std::int64_t>(std::max(rate, 0.0) * 10.0 + 0.5);
        return std::to_string(t / 10) + "." + std::to_string(t % 10);
    };
    out.why = "from " + tenths(first) + " to " + tenths(last) + " bails per minute over " + std::to_string(points.size()) + " weeks";
    out.title = last <= first * 0.9 ? "Improving" : last >= first * 1.1 ? "Bailing more" : "Steady";
    return out;
}

// The sessions, newest first, each with what it added
struct SessionRow {
    std::int64_t key = 0;
    std::string date;                  // its first visit's
    std::int64_t millis = 0;
    std::int64_t tricks = 0;
    std::int64_t bails = 0;
    std::vector<std::size_t> visits;   // indices into the visits given, in the file's order
};
inline std::vector<SessionRow> session_rows(const std::vector<Visit>& visits) {
    std::vector<SessionRow> out;
    for (const Session& s : sessions(visits)) {
        SessionRow row;
        row.key = s.key;
        row.visits = s.visits;
        row.date = visits[s.visits.front()].date;
        for (const std::size_t i : s.visits) {
            row.millis += visits[i].millis;
            row.tricks += std::max<std::int64_t>(visits[i].counter("tricks"), 0);
            row.bails += std::max<std::int64_t>(visits[i].counter("bails"), 0);
        }
        out.push_back(std::move(row));
    }
    std::reverse(out.begin(), out.end());
    return out;
}

}  // namespace opentony::stats
