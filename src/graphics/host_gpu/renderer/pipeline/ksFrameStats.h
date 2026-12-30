// KingStriker R2 for usa-ratt/KytyPS5-GT7, 2026-12-31. GPL-2.0.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace Libs::Graphics::KSShader {

// GPU-thread timing of non-held main-display flips. Count the full gap over
// held frames. No implication that a flip has reached the physical display.
struct FrameSample {
	double   flips_per_second;
	double   p95_ms;
	double   p99_ms;
	uint64_t intervals;
	uint64_t held;
	uint64_t lookup_skips;
	uint64_t compile_skips;
};

class FrameWindow {
	bool                       started = false;
	uint64_t                   start_us = 0;
	uint64_t                   last_us  = 0;
	uint64_t                   held = 0, lookup = 0, compile = 0;
	std::array<uint64_t, 4096> gaps {};
	std::size_t                n = 0;

public:
	bool Started() const noexcept { return started; }

	// Monotonic microseconds from the existing frame clock. Returns true when
	// a complete window is available. Keep the end flip as the next baseline.
	bool Push(uint64_t now_us, bool hold, uint64_t lookup_skips, uint64_t compile_skips,
	          FrameSample& out) {
		if (!started) {
			if (!hold) {
				started = true;
				start_us = last_us = now_us;
			}
			return false;
		}
		lookup += lookup_skips;
		compile += compile_skips;
		if (hold) {
			++held;
			return false;
		}
		gaps[n++] = now_us - last_us;
		last_us   = now_us;
		const uint64_t elapsed = now_us - start_us;
		if (elapsed < 10000000u && n < gaps.size()) {
			return false;
		}
		std::sort(gaps.begin(), gaps.begin() + n);
		const auto ms = [&](std::size_t pct) {
			return static_cast<double>(gaps[(n * pct + 99) / 100 - 1]) / 1000.0;
		};
		out = {elapsed ? 1000000.0 * static_cast<double>(n) / static_cast<double>(elapsed) : 0.0,
		       ms(95), ms(99), n, held, lookup, compile};
		start_us = now_us;
		n = held = lookup = compile = 0;
		return true;
	}
};

} // namespace Libs::Graphics::KSShader
