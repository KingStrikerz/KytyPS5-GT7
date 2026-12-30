// KingStriker R1, 2026-12-31. GNU GPL v2, like the surrounding renderer.
// Process-wide immutable policy. No command, synchronization or upload decisions live here.
#pragma once
#include <cstdlib>
#include <cstring>

namespace Libs::Graphics::KSRace {
struct Options {
    bool requested;
    bool active;
    bool track_state;
};

inline Options ReadOptions() noexcept {
    const auto one = [](const char* name) {
        const auto* v = std::getenv(name);
        return v != nullptr && std::strcmp(v, "1") == 0;
    };
    // Standalone Win64 package. Launching from the original Qt launcher uses R1 by default.
    const bool requested = std::getenv("KYTY_KS_RACE") == nullptr || one("KYTY_KS_RACE");
    if (!requested) return {false, false, true};
    // Keep the full instrumented path for bisecting, timing and explicit diagnostics.
    // In particular, an F8 state:filter step can then use the normal shadow at any time.
    const auto* phases = std::getenv("KYTY_GPU_PHASES");
    if ((phases && phases[0] != '0') || std::getenv("KYTY_BISECT") ||
        std::getenv("KYTY_BISECT_AB") || std::getenv("KYTY_GPU_TIMING") ||
        std::getenv("KYTY_GPU_WATCH") || std::getenv("KYTY_SYNC_STATS") ||
        std::getenv("KYTY_OP_STATS")) {
        return {true, false, true};
    }
    // The upstream state filter needs the per-command-buffer shadow even without logs.
    return {true, true, one("KYTY_STATE_FILTER")};
}
[[nodiscard]] inline const Options& Get() noexcept {
    static const Options options = ReadOptions();
    return options;
}
[[nodiscard]] inline bool Detailed() noexcept { return !Get().active; }
} // namespace Libs::Graphics::KSRace
