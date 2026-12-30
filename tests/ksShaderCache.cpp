// KingStriker R2 for usa-ratt/KytyPS5-GT7. Run with ksShaderCache.py.
#include "fixture.h"
#include <cassert>
#include <cmath>
#include <random>
#include <string_view>
#include <utility>

using namespace KSShader;
using Programs = std::unordered_map<ProgramKey, uint64_t, ProgramKeyHash>;
using Graphics = std::unordered_map<GraphicsPipelineKey, uint64_t, GraphicsPipelineKeyHash>;
using ProgramRecent = Recent<Programs, ProgramSlot, &Counters::programs>;
using GraphicsRecent = Recent<Graphics, GraphicsSlot, &Counters::graphics>;

static ProgramKey Shader(uint32_t id) {
	ProgramKey key {};
	key.stage = (id & 1) ? ShaderType::Pixel : ShaderType::Vertex;
	key.hash = (id + 1ull) * 0x9e3779b97f4a7c15ull;
	key.user_data_count = 8;
	key.code_size = 512;
	key.static_state.resize(48, id);
	return key;
}

static GraphicsPipelineKey Draw(uint32_t id) {
	GraphicsPipelineKey key {};
	key.ps_shader_id = id + 10;
	key.vertex_shader_ids[0] = 1 + (id / 4);
	key.static_params.color_mask[0] = 15;
	key.rendering.color_count = 1;
	key.rendering.color_formats[0] = vk::Format::A;
	key.vertex_input.binding_count = 2;
	key.vertex_input.attribute_count = 8;
	key.vertex_input.bindings[0].stride = 48;
	for (uint32_t i = 0; i < 8; ++i) {
		key.vertex_input.attributes[i].offset = 4 * i;
	}
	return key;
}

static void CheckPrograms() {
	Programs map;
	ProgramRecent cache(map, {true, true});
	ProgramRecent off(map, {false, true});
	const auto initial = Shader(1);
	assert(!cache.Find(initial));
	map.emplace(initial, 55);
	auto* node = cache.Find(initial);
	assert(node && node->second == 55);
	assert(cache.Find(initial) == node && off.Find(initial) == node);
	assert(counters.programs.probes == 3 && counters.programs.hits == 1);
	for (uint32_t i = 100; i < 4096; ++i) {
		map.emplace(Shader(i), i);
	}
	map.rehash(20000);
	map.at(initial) = 56;
	assert(cache.Find(initial) == node && node->second == 56);
	Programs other;
	other.emplace(initial, 57);
	ProgramRecent fresh(other, {true, false});
	assert(fresh.Find(initial)->second == 57);
	auto key = initial;
	key.stage = ShaderType::Compute;
	assert(!cache.Find(key));
	key = initial;
	key.code_size++;
	assert(!cache.Find(key));
	key = initial;
	key.user_data_count++;
	assert(!cache.Find(key));
	key = initial;
	key.function_code = {1, 2, 3, 4};
	map.emplace(key, 89);
	assert(cache.Find(key)->second == 89);
	key.function_code.back()++;
	assert(!cache.Find(key));
	Rejected<ProgramKey, ProgramKeyHash> bad(true), plain(false);
	bad.insert(initial);
	plain.insert(initial);
	assert(bad.contains(initial) && plain.contains(initial));
	// Every key below has the same hash, stage, vector sizes and candidate slot.
	for (uint32_t i = 0; i < 512; ++i) {
		key = initial;
		key.static_state.back() = 200 + i;
		assert(!cache.Find(key) && !bad.contains(key));
		map.emplace(key, 100 + i);
		assert(cache.Find(key)->second == 100 + i);
		if (i % 5 == 0) {
			bad.insert(key);
			plain.insert(key);
		}
	}
	for (uint32_t i = 0; i < 512; ++i) {
		key.static_state.back() = 200 + i;
		assert(bad.contains(key) == (i % 5 == 0));
		assert(bad.contains(key) == plain.contains(key));
		assert(cache.Find(key) == off.Find(key));
		assert(cache.Find(initial) == node);
	}
}

static void CheckCooldown() {
	Programs map;
	ProgramRecent recent(map, {true, true});
	counters = {};
	auto key = Shader(7);
	for (unsigned i = 0; i < 256; ++i) {
		key.static_state[0] = i;
		map.emplace(key, i);
		assert(recent.Find(key)->second == i);
	}
	assert(counters.programs.hits == 0 && counters.programs.probes == 256);
	for (unsigned i = 0; i < 2048; ++i) {
		assert(recent.Find(key)->second == 255);
	}
	assert(counters.programs.bypass == 2048 && counters.programs.probes == 256);
	for (unsigned i = 0; i < 512; ++i) {
		assert(recent.Find(key)->second == 255);
	}
	assert(counters.programs.hits == 512 && counters.programs.bypass == 2048);
}

static void CheckGraphics() {
	// A cache hit observes a pipeline whose pending state changes in place.
	struct Pipeline { bool pending = true; };
	using Pipelines = std::unordered_map<GraphicsPipelineKey, std::unique_ptr<Pipeline>, GraphicsPipelineKeyHash>;
	Pipelines pipes;
	Recent<Pipelines, GraphicsSlot, &Counters::graphics> recent(pipes, {true, true});
	const auto key = Draw(42);
	assert(!recent.Find(key));
	pipes.emplace(key, std::make_unique<Pipeline>());
	auto* p = recent.Find(key);
	assert(p && p->second->pending);
	pipes.rehash(1009);
	pipes.at(key)->pending = false;
	assert(!recent.Find(key)->second->pending);
	assert(counters.graphics.hits == 1 && counters.graphics.probes == 3);
	auto change = [&](auto mutate) {
		auto alt = key;
		mutate(alt);
		assert(!recent.Find(alt));
		pipes.emplace(alt, std::make_unique<Pipeline>());
		assert(recent.Find(alt)->second->pending && !recent.Find(key)->second->pending);
	};
	change([](auto& k) { k.rendering.color_formats[0] = vk::Format::B; });
	change([](auto& k) { k.rendering.depth_samples = 4; });
	change([](auto& k) { k.rendering.layer_limit = 6; });
	change([](auto& k) { k.vertex_shader_ids[2] = 7; });
	change([](auto& k) { k.ps_shader_id++; });
	change([](auto& k) { k.static_params.aa_mask[1] ^= 8; });
	change([](auto& k) { k.static_params.depth_clip_enable = false; });
	change([](auto& k) { k.static_params.blend_enable[0] = true; });
	change([](auto& k) { k.vertex_input.bindings[0].instance = true; });
	change([](auto& k) { k.vertex_input.attributes[7].offset++; });
}

static void CheckCounts() {
	CountCheck check;
	for (uint32_t i = 0; i < 2048; ++i) {
		auto key = Shader(i % 37);
		key.stage = static_cast<ShaderType>(1 + (i % 8));
		check.add(key);
		decltype(check.shader_counts) expected {};
		for (const auto& [k, entry]: check.programs) {
			expected[static_cast<size_t>(k.stage)] += entry.permutations.size();
			assert(entry.last_permutation == (Options().enabled ? entry.permutations.size() - 1 : 0));
		}
		assert(expected == check.shader_counts);
	}
	assert(counters.added == (Options().stats ? 2048u : 0u));
}

static void CheckFrames() {
	FrameWindow window;
	FrameSample result {};
	assert(!window.Push(0, true, 99, 99, result));
	assert(!window.Started());
	assert(!window.Push(0, false, 0, 0, result));
	assert(window.Started());
	for (uint32_t i = 1; i <= 500; ++i) {
		const bool hold = i % 10 == 9;
		assert(window.Push(i * 20000, hold, 1, 2, result) == (i == 500));
	}
	assert(result.held == 50 && result.intervals == 450 && result.flips_per_second == 45);
	assert(result.p95_ms == 40 && result.p99_ms == 40);
	assert(result.lookup_skips == 500 && result.compile_skips == 1000);
	uint64_t t = 10000000;
	for (unsigned i = 1; i <= 100; ++i) {
		t += i * 2000;
		assert(window.Push(t, false, 0, 0, result) == (i == 100));
	}
	assert(result.p95_ms == 190 && result.p99_ms == 198);
	assert(!result.held && !result.compile_skips && !result.lookup_skips);
	for (unsigned i = 1; i <= 4096; ++i) {
		assert(window.Push(++t, false, 0, 0, result) == (i == 4096));
	}
	assert(result.intervals == 4096);
	assert(!TakeFrameHold());
	g_frame_lookup_skips.store(100);
	assert(TakeFrameHold());
	assert(!TakeFrameHold());
}

template <typename Map, typename Fast, typename Maker>
static void Bench(const char* label, Maker make, uint32_t working_set, uint32_t repeats) {
	Map map;
	std::vector<typename Map::key_type> keys;
	for (uint32_t i = 0; i < 4096; ++i) {
		map.emplace(make(i), i + 1);
		if (i < working_set) keys.push_back(make(i));
	}
	std::mt19937 rng(12345);
	std::vector<uint32_t> order;
	for (uint32_t i = 0; i < 262144; i += repeats) {
		const auto id = rng() % working_set;
		for (uint32_t j = 0; j < repeats; ++j) order.push_back(id);
	}
	Fast cache(map, {true, false});
	auto run = [&](auto find) {
		const auto start = std::chrono::steady_clock::now();
		uint64_t sum = 0;
		for (const auto idx: order) sum += find(keys[idx]);
		const auto elapsed = std::chrono::steady_clock::now() - start;
		return std::pair{sum, std::chrono::duration<double, std::nano>(elapsed).count() / order.size()};
	};
	auto baseline = [&] { return run([&](const auto& k) { return map.find(k)->second; }); };
	auto candidate = [&] { return run([&](const auto& k) { return cache.Find(k)->second; }); };
	const auto ref = baseline().first;
	assert(candidate().first == ref);
	std::array<double, 9> a {}, b {};
	for (unsigned i = 0; i < a.size(); ++i) {
		const auto x = i & 1 ? baseline() : candidate();
		const auto y = i & 1 ? candidate() : baseline();
		assert(x.first == ref && y.first == ref);
		a[i] = i & 1 ? x.second : y.second;
		b[i] = i & 1 ? y.second : x.second;
	}
	std::sort(a.begin(), a.end());
	std::sort(b.begin(), b.end());
	std::printf("%s set=%u repeat=%u ns/lookup %.2f -> %.2f  checksum=%" PRIu64 "\n",
	            label, working_set, repeats, a[4], b[4], ref);
}

int main(int argc, char** argv) {
	if (argc == 2 && std::string_view(argv[1]) == "bench") {
		for (auto [size, repeat]: {std::pair{64u, 4u}, {512u, 2u}, {4096u, 1u}}) {
			Bench<Programs, ProgramRecent>("shader", Shader, size, repeat);
			Bench<Graphics, GraphicsRecent>("graphics", Draw, size, repeat);
		}
		return 0;
	}
	assert(argc == 3);
	assert(Options().enabled == (argv[1][0] == '1') && Options().stats == (argv[2][0] == '1'));
	CheckPrograms();
	CheckCooldown();
	CheckGraphics();
	CheckCounts();
	CheckFrames();
}
