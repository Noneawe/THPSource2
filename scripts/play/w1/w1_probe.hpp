#pragma once
// TEMPORARY weather W1 probe (OT_W1_PROBE=<file>): logs which submit scope allocated each primitive-arena packet and what each draw is. Not committed.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace opentony::runtime::w1 {

inline std::FILE* out() {
    static std::FILE* f = [] {
        const char* path = std::getenv("OT_W1_PROBE");
        return path != nullptr ? std::fopen(path, "w") : nullptr;
    }();
    return f;
}
inline std::vector<const char*>& stack() {
    static std::vector<const char*> s;
    return s;
}
inline const char* top() { return stack().empty() ? "world?" : stack().back(); }
inline std::uint32_t frame = 0;
inline std::uint32_t forced_count = 0;
inline std::uint32_t forced = 0xffffffffu;   // a frame whose bit (effect) scope made packets: log its draws whatever the sampling
inline std::uint32_t every() {
    static const std::uint32_t n = [] { const char* e = std::getenv("OT_W1_EVERY"); return e != nullptr ? static_cast<std::uint32_t>(std::atoi(e)) : 1u; }();
    return n == 0 ? 1u : n;
}
// the file for the per-packet lines (A allocations, D draws): only the sampled frames and the forced ones
inline std::FILE* dout() { return (frame % every() == 0 || forced == frame) ? out() : nullptr; }
inline std::uint32_t packet = 0, command = 0, flags = 0, texrec = 0, view = 0;

template <typename Read>
struct Scope {
    const char* name;
    Read read;
    std::uint32_t start;
    Scope(const char* n, Read r, std::uint32_t extra = 0) : name(n), read(r), start(r()) {
        if (out() != nullptr) {
            stack().push_back(n);
            std::fprintf(out(), "S+ %s %08x extra=%08x\n", n, start, extra);
        }
    }
    ~Scope() {
        if (out() != nullptr) {
            stack().pop_back();
            const std::uint32_t end = read();
            if (name[0] == 'b' && name[1] == 'i' && end - start > 16 && forced_count < 60 && (forced == 0xffffffffu || frame - forced >= 100)) { forced = frame; ++forced_count; }
            std::fprintf(out(), "S- %s %08x %08x\n", name, start, end);
            std::fflush(out());
        }
    }
};

}  // namespace opentony::runtime::w1
