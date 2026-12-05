// The Split Screen's rounds (docs/LAUNCHER.md, "Split Screen"; the plan: Splitscreen.md SS4 to SS6): what the game writes for each round that ends on its results
// screen, and what the launcher's Last run card says about them. One line a round, appended to the file OT_SPLIT_RESULT names (the launcher empties it before each
// Split Screen launch):
//
//   round <mode> <level> <p1> <p2> <winner>
//
// mode: the page's mode word as OT_SPLIT_SCREEN gives it (4 5 7 8 9, or combo, gaps); level: the level's number; p1 and p2: what the round is judged on (points, the
// best combo's points, gaps found, objects tagged; -1 when the game shows no number, Tag); winner: 1 or 2, 0 a draw. Shared by the game (standalone_split.cpp) and
// the launcher; nothing here reads the game's memory. The Gap Hunt's counter is here too, so a test drives it with made-up trick stacks.
#pragma once

#include <cstdint>
#include <cstdio>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace opentony::splitrounds {

struct Round {
    std::string mode;          // "5", "combo", ...
    int level = 0;
    std::int64_t p1 = -1;
    std::int64_t p2 = -1;
    int winner = 0;            // 1, 2; 0 a draw
};

inline std::string line_of(const Round& r) {
    return "round " + r.mode + " " + std::to_string(r.level) + " " + std::to_string(r.p1) + " " + std::to_string(r.p2) + " " + std::to_string(r.winner);
}

// a line back (false for anything else: a line from a later version, a torn last line)
inline bool parse_line(const std::string& line, Round& out) {
    std::istringstream in(line);
    std::string word;
    Round r;
    if (!(in >> word) || word != "round" || !(in >> r.mode >> r.level >> r.p1 >> r.p2 >> r.winner) || r.winner < 0 || r.winner > 2 || r.mode.empty()) {
        return false;
    }
    out = r;
    return true;
}

inline std::vector<Round> parse_text(const std::string& text) {
    std::vector<Round> rounds;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        Round r;
        if (parse_line(line, r)) {
            rounds.push_back(r);
        }
    }
    return rounds;
}

inline std::string mode_name(const std::string& mode) {
    if (mode == "5") return "Trick Attack";
    if (mode == "8") return "Graffiti";
    if (mode == "9") return "Tag";
    if (mode == "7") return "Horse";
    if (mode == "4") return "Free Skate";
    if (mode == "combo") return "Combo Duel";
    if (mode == "gaps") return "Gap Hunt";
    return "Split Screen";
}

// 12345 -> "12,345"
inline std::string grouped(std::int64_t value) {
    std::string digits = std::to_string(value < 0 ? -value : value);
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) {
        digits.insert(static_cast<std::size_t>(at), ",");
    }
    return (value < 0 ? "-" : "") + digits;
}

// what a round's numbers are, in the card's words: "12,345 to 9,800", "7 gaps to 4", "" for Tag
inline std::string score_text(const Round& r) {
    if (r.p1 < 0 || r.p2 < 0) {
        return "";
    }
    const std::string unit = r.mode == "gaps" ? (r.p1 == 1 ? " gap" : " gaps") : r.mode == "8" ? (r.p1 == 1 ? " object" : " objects") : "";
    return grouped(r.p1) + unit + " to " + grouped(r.p2);
}

// "Player 1 wins, 12,345 to 9,800" / "A draw, 300 to 300" / "Player 2 wins"
inline std::string round_text(const Round& r) {
    const std::string who = r.winner == 0 ? "A draw" : r.winner == 1 ? "Player 1 wins" : "Player 2 wins";
    const std::string score = score_text(r);
    return score.empty() ? who : who + ", " + score;
}

// the rounds' tally: "Player 1 2, Player 2 1" (draws left out); empty for a single round
inline std::string tally_text(const std::vector<Round>& rounds) {
    if (rounds.size() < 2) {
        return "";
    }
    int one = 0, two = 0;
    for (const Round& r : rounds) {
        one += r.winner == 1 ? 1 : 0;
        two += r.winner == 2 ? 1 : 0;
    }
    return std::to_string(rounds.size()) + " rounds: Player 1 won " + std::to_string(one) + ", Player 2 won " + std::to_string(two);
}

// Gap Hunt: the different gaps one player has landed in a round. A gap counts when the line it is in lands (the landed count grows); one bailed is lost. Fed at each
// poll with the player's landed count (+0x172), the trick stack's count (+0x2858) and a way to read the stack's entries' names, as the stats collector reads them
// (stats_collector.hpp, trick_lines): at a landing the stack is still whole when its count has not fallen, else the copy of the poll before is the line.
class GapCounter {
public:
    static constexpr std::uint32_t kStackMax = 200;
    struct Entry {
        bool gap = false;
        std::string name;
    };
    // `read(k)`: entry k of the stack now (whether it is a gap, and its name)
    template <typename Read>
    void poll(std::uint32_t landed, std::uint32_t bailed, std::uint32_t stack_count, Read&& read) {
        const std::uint32_t count = stack_count <= kStackMax ? stack_count : 0;
        if (!started_ || landed < landed_ || bailed < bailed_) {   // the first poll, or a new round (the skaters made again: the counts start over)
            if (started_ && landed < landed_) {
                found_.clear();
            }
            started_ = true;
            landed_ = landed;
            bailed_ = bailed;
            held_.clear();
        }
        const std::uint32_t growth = landed - landed_;
        if (growth > 0) {
            if (count == 0 && bailed == bailed_) {
                for (std::uint32_t k = 0; k < (growth < kStackMax ? growth : kStackMax); ++k) {
                    take(read(k));
                }
            } else {
                for (std::size_t k = 0; k < held_.size() && k < growth; ++k) {
                    take(held_[k]);
                }
            }
        }
        held_.clear();
        for (std::uint32_t k = 0; k < count; ++k) {
            held_.push_back(read(k));
        }
        landed_ = landed;
        bailed_ = bailed;
    }
    std::size_t found() const { return found_.size(); }
    void reset() {
        started_ = false;
        found_.clear();
        held_.clear();
    }

private:
    void take(const Entry& e) {
        if (e.gap && !e.name.empty()) {
            found_.insert(e.name);
        }
    }
    bool started_ = false;
    std::uint32_t landed_ = 0;
    std::uint32_t bailed_ = 0;
    std::vector<Entry> held_;
    std::set<std::string> found_;
};

}  // namespace opentony::splitrounds
