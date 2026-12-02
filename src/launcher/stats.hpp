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
// trick: the visit id, the trick's name, the times it was landed, the times done switch. (S5)
// record: the visit id, the record's key, its value (a whole number, the larger the better) and an optional text. (S4, S5)
//
// The same visit id may appear more than once: **the last `visit` line of an id wins**, and the `trick` and `record` lines after it replace those of the earlier
// ones. That is how the game writes a checkpoint during play without rewriting the file: it only ever appends. A reader skips a kind or a column it does not
// know (a later version's), and a line it cannot read is skipped and counted, never fatal: the file is the player's, plain text they may edit.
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
inline constexpr int kLevelCount = opentony::scores::kLevelCount;

struct Trick {
    std::string name;
    std::int64_t landed = 0;
    std::int64_t switched = 0;   // of those, done switch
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
    return "trick\t" + std::to_string(visit_id) + "\t" + detail::clean(t.name) + "\t" + std::to_string(t.landed) + "\t" + std::to_string(t.switched);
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

inline File parse_text(std::string_view text) {
    File file;
    std::map<std::int64_t, std::size_t> at;   // visit id -> its place in file.visits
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
            const auto known = at.find(visit->id);
            if (known == at.end()) {
                visit->order = file.visits.size();
                at[visit->id] = file.visits.size();
                file.visits.push_back(std::move(*visit));
            } else {
                visit->order = known->second;   // a checkpoint: replaces the visit, and with it the earlier trick and record lines
                file.visits[known->second] = std::move(*visit);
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
                if (!landed || *landed < 0 || !switched || *switched < 0) {
                    ++file.bad_lines;
                    continue;
                }
                visit.tricks.push_back(Trick{std::string(f[2]), *landed, *switched});
            } else {
                const auto value = detail::number(f[3]);
                if (!value) {
                    ++file.bad_lines;
                    continue;
                }
                visit.records.push_back(Record{std::string(f[2]), *value, f.size() > 4 ? std::string(f[4]) : std::string()});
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

// A trick across all visits; tricks are the same without regard to case (the game's own spelling of a name varies: "varial kickflip", "VARIAL KICKFLIP"), and the name shown is the first one seen
struct TrickCount {
    std::string name;
    std::int64_t landed = 0;
    std::int64_t switched = 0;
};

// Most landed first, ties by name
inline std::vector<TrickCount> trick_counts(const std::vector<Visit>& visits) {
    std::map<std::string, std::size_t> at;
    std::vector<TrickCount> out;
    for (const Visit& v : visits) {
        for (const Trick& t : v.tricks) {
            const std::string key = detail::lower(t.name);
            auto found = at.find(key);
            if (found == at.end()) {
                found = at.emplace(key, out.size()).first;
                out.push_back(TrickCount{t.name, 0, 0});
            }
            out[found->second].landed += t.landed;
            out[found->second].switched += t.switched;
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
            if (r.key == kGapKey) {
                continue;   // a gap landed in the visit: a list (gaps_found), not a record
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

// The gaps landed: one a level and name (without case: the first spelling seen), with the times landed in every visit (cheat or not: a gap found is found),
// by level then name
struct GapFound {
    int level = 0;
    std::string name;
    std::int64_t times = 0;
};

inline std::vector<GapFound> gaps_found(const std::vector<Visit>& visits) {
    std::map<std::pair<int, std::string>, GapFound> found;
    for (const Visit& v : visits) {
        for (const Record& r : v.records) {
            if (r.key != kGapKey || r.text.empty()) {
                continue;
            }
            GapFound& g = found[{v.level, detail::lower(r.text)}];
            if (g.name.empty()) {
                g = GapFound{v.level, r.text, 0};
            }
            g.times += std::max<std::int64_t>(r.value, 0);
        }
    }
    std::vector<GapFound> out;
    for (auto& [key, g] : found) {
        out.push_back(std::move(g));
    }
    return out;
}

// A session: the visits that share a game start (the `session` counter), in the order of the file. A visit without the counter is a session of its own.
struct Session {
    std::int64_t key = 0;               // the `session` value, 0 when the visit had none
    std::vector<std::size_t> visits;    // indices into the visits given
};

inline std::vector<Session> sessions(const std::vector<Visit>& visits) {
    std::vector<Session> out;
    std::map<std::int64_t, std::size_t> at;
    for (std::size_t i = 0; i < visits.size(); ++i) {
        const auto found = visits[i].counters.find(kSessionKey);
        if (found == visits[i].counters.end() || found->second == 0) {
            out.push_back(Session{0, {i}});
            continue;
        }
        const auto known = at.find(found->second);
        if (known == at.end()) {
            at[found->second] = out.size();
            out.push_back(Session{found->second, {i}});
        } else {
            out[known->second].visits.push_back(i);
        }
    }
    return out;
}


// ------------------------------------------------------------ what the launcher's Stats page shows (S6)

// "12 h 34 min", "34 min", "45 s", "0 s": a time skated, to the minute above an hour
inline std::string duration_text(std::int64_t millis) {
    const std::int64_t seconds = std::max<std::int64_t>(millis, 0) / 1000;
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

// The game's units to a distance: 291 units a metre (an estimate from the game's gravity, the plan's S1). Metric: "12.3 m" below 100 m, "1,234 m" below 10 km, "12.3 km"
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
    if (metres < 10000) {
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
        {"tricks", "Tricks landed"}, {"bails", "Bails"}, {"dist", "Distance"}, {"grind_dist", "Distance ground"}, {"air_ms", "Time in the air"},
        {"grind_ms", "Time grinding"}, {"manual_ms", "Time in manuals"}, {"wall_ms", "Time riding walls"}, {"lip_ms", "Time on lips"},
        {"top_speed", "Top speed"}, {"highest_air", "Highest air"}, {"longest_air_ms", "Longest air"}, {"longest_grind_ms", "Longest grind"},
        {"longest_grind_dist", "Longest grind (distance)"}, {"longest_manual_ms", "Longest manual"}, {"longest_clean_ms", "Longest without a bail"},
        {"lines_landed", "Trick lines landed"}, {"perfect", "Perfect landings"}, {"sloppy", "Sloppy landings"}, {"switch", "Tricks done switch"},
        {"gaps", "Gaps landed"}, {"cash", "Cash collected"}, {"longest_line", "Longest trick line"}, {"best_combo", "Biggest combo"},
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
// `grind_dist`, `longest_grind_dist`, `highest_air`) the game's units, `top_speed` units a second, `cash` dollars, `longest_line` tricks, the rest counts with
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
    if (key == "dist" || ends("_dist") || key == "highest_air") {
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
inline std::vector<Row> lifetime_rows(const std::vector<Visit>& visits, Units u = Units::metric) {
    const Totals t = lifetime(visits);
    std::vector<Row> rows;
    rows.push_back({"Time skating", duration_text(t.millis)});
    rows.push_back({"Visits to levels", opentony::scores::thousands(t.visits)});
    rows.push_back({"Sessions played", opentony::scores::thousands(static_cast<std::int64_t>(sessions(visits).size()))});
    rows.push_back({"Days played", opentony::scores::thousands(static_cast<std::int64_t>(visits_per_day(visits).size()))});
    static const char* const kFirst[] = {"dist", "grind_dist", "air_ms", "grind_ms", "manual_ms", "wall_ms", "lip_ms", "tricks", "bails", "lines_landed",
                                         "perfect", "sloppy", "switch", "gaps", "cash"};
    std::set<std::string> done;
    for (const char* key : kFirst) {
        const auto found = t.counters.find(key);
        if (found != t.counters.end()) {
            rows.push_back({key_label(key), counter_text(key, found->second, u)});
            done.insert(key);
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
            if (landed + bailed > 0) {
                rows.push_back({"Trick lines that ended in a bail", std::to_string((bailed * 100 + (landed + bailed) / 2) / (landed + bailed)) + " %"});
            }
        }
        if (std::string_view(key) == "gaps") {
            const std::size_t distinct = gaps_found(visits).size();
            if (distinct > 0) {
                rows.push_back({"Different gaps found", opentony::scores::thousands(static_cast<std::int64_t>(distinct))});
            }
        }
    }
    for (const auto& [key, value] : t.counters) {
        if (done.count(key) == 0 && key != kSessionKey) {
            rows.push_back({key_label(key), counter_text(key, value, u)});
        }
    }
    return rows;
}

// The newest session (the visits of the last game start): what it added, and the records it holds now ("new record": the best of all the visits is one of its own)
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
// style's lean; else "All-Rounder". Ground and lip name none (ground is the rest of the time; lip tricks were never reached). Five minutes of motion first.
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
    std::string title;      // "Air Junkie", ..., "All-Rounder"
    std::string why;        // "38 % of your time in the air (typical: 25 %)"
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
        out.why = percent_text(share) + " of your time " + kWhere[best] + " (typical: " + percent_text(rule.typical_permille) + ")";
    } else {
        out.title = "All-Rounder";
        out.why = "No style leads: " + percent_text(mix.permille(Style::air)) + " air, " + percent_text(mix.permille(Style::grind)) + " grind, " +
                  percent_text(mix.permille(Style::manual)) + " manual";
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
        out.need = "a visit to a level";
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
        out.need = long_enough ? "a bail on a level you have skated 10 minutes" : "10 minutes on a level";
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

// The trick landed most (trick_counts' order: ties by name)
inline Pick signature_trick(const std::vector<Visit>& visits) {
    const std::vector<TrickCount> counts = trick_counts(visits);
    Pick out;
    if (counts.empty() || counts.front().landed <= 0) {
        out.need = "a landed trick line";
        return out;
    }
    out.any = true;
    out.name = counts.front().name;
    out.value = counts.front().landed;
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
        out.need = "a visit to a level";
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

}  // namespace opentony::stats
