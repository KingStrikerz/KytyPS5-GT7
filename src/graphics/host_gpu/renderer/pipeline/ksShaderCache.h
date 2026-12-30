// KingStriker R2 for usa-ratt/KytyPS5-GT7, 2026-12-31. GPL-2.0.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_set>

namespace Libs::Graphics::KSShader {

struct Policy {
	bool enabled;
	bool stats;
};

inline Policy ReadPolicy() noexcept {
	const auto* mode  = std::getenv("KYTY_KS_SHADER_CACHE");
	const auto* stats = std::getenv("KYTY_KS_SHADER_STATS");
	return {(mode == nullptr || std::strcmp(mode, "1") == 0) && !std::getenv("KYTY_BISECT") &&
	            !std::getenv("KYTY_BISECT_AB"),
	        stats && std::strcmp(stats, "1") == 0};
}

inline const Policy& Options() noexcept {
	static const Policy policy = ReadPolicy();
	return policy;
}

struct Count {
	uint64_t probes = 0;
	uint64_t hits   = 0;
	uint64_t bypass = 0;
};
struct Counters {
	Count    programs;
	Count    graphics;
	uint64_t added = 0;
};
// Sampled at the main display flip on the GPU thread. No scanner/worker writes.
inline thread_local Counters counters;

inline constexpr std::size_t Slots = 256;

// These only choose a candidate. Neither signature is an identity test.
struct ProgramSlot {
	std::size_t operator()(const auto& key) const noexcept {
		const auto folded = key.hash ^ (key.hash >> 32u) ^ (key.hash >> 16u);
		return (folded + 73u * static_cast<uint32_t>(key.stage) + key.static_state.size() +
		        11u * key.function_code.size()) & (Slots - 1);
	}
};

struct GraphicsSlot {
	std::size_t operator()(const auto& key) const noexcept {
		const uint64_t mix = key.vertex_shader_ids[0] * 0x9e3779b97f4a7c15ull +
		                     key.ps_shader_id * 0xbf58476d1ce4e5b9ull;
		return ((mix >> 32u) ^ key.rendering.color_count ^ (key.static_params.color_mask[0] << 3u) ^
		        key.vertex_input.bindings[0].stride ^ key.static_params.aa_mask[0]) & (Slots - 1);
	}
};

// GPU-thread only. Each instance is tied to one append-only std::unordered_map.
// Rehash preserves node addresses, unlike iterators. Never retain a pointer into a
// permutation vector or a copy of a mutable resource plan or pending pipeline.
template <typename Map, typename Slot, Count Counters::*Metric>
class Recent {
	using Node = typename Map::value_type;
	Map&                     map;
	const Policy             policy;
	std::array<Node*, Slots> slots {};
	uint32_t                 probes = 0;
	uint32_t                 hits = 0;
	uint32_t                 cooldown = 0;

	Node* Lookup(const typename Map::key_type& key) {
		const auto it = map.find(key);
		return it == map.end() ? nullptr : std::addressof(*it);
	}

public:
	explicit Recent(Map& owner, Policy config = Options()) : map(owner), policy(config) {}
	Recent(const Recent&)            = delete;
	Recent& operator=(const Recent&) = delete;

	[[nodiscard]] Node* Find(const typename Map::key_type& key) {
		if (!policy.enabled) {
			return Lookup(key);
		}
		// Large, changing sets can spend more on failed comparisons than they save.
		// Periodically retry so a change of scene can restore the short path.
		if (cooldown != 0) {
			--cooldown;
			if (policy.stats) {
				++(counters.*Metric).bypass;
			}
			return Lookup(key);
		}
		auto&      slot = slots[Slot{}(key)];
		const bool hit  = slot && slot->first == key;
		if (policy.stats) {
			auto& count = counters.*Metric;
			++count.probes;
			count.hits += hit;
		}
		hits += hit;
		if (++probes == 256) {
			cooldown = hits < 48 ? 2048u : 0u;
			probes = hits = 0;
		}
		if (hit) {
			return slot;
		}
		auto* found = Lookup(key);
		if (found) {
			slot = found;
		}
		return found;
	}
};

// Avoid hashing the full shader key for an impossible rejection. All insertions
// go through this object. A positive slot always consults the original set.
template <typename Key, typename Hash>
class Rejected {
	std::unordered_set<Key, Hash> entries;
	std::array<bool, Slots>       possible {};
	const bool                    enabled;

public:
	explicit Rejected(bool active = Options().enabled) : enabled(active) {}
	void insert(const Key& key) {
		possible[ProgramSlot{}(key)] = true;
		entries.insert(key);
	}
	[[nodiscard]] bool contains(const Key& key) const {
		return (!enabled || possible[ProgramSlot{}(key)]) && entries.contains(key);
	}
};

} // namespace Libs::Graphics::KSShader
