"""Exercise the production cache keys and R2 code outside Vulkan. Python 3.10+."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
gpu = root / 'src/graphics/host_gpu'
pipeline = gpu / 'renderer/pipeline'
header = (pipeline / 'pipelineCache.h').read_text(encoding='utf-8')
source = (pipeline / 'pipelineCache.cpp').read_text(encoding='utf-8')
shader = (gpu.parent / 'shader/shader.h').read_text(encoding='utf-8')
phases = (gpu / 'gpuPhases.cpp').read_text(encoding='utf-8')


def part(text, first, end):
    pos = text.index(first)
    return text[pos:text.index(end, pos)]


def fixture():
    # Only the Vulkan enum declarations, external constants, logger and bisect are stubbed.
    yield """#pragma once
#include "ksShaderCache.h"
#include "ksFrameStats.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cinttypes>
#include <type_traits>
#include <unordered_map>
#include <vector>
#ifdef KS_SYSTEM_XXHASH
extern "C" uint64_t XXH3_64bits(const void*, size_t);
#else
#define XXH_INLINE_ALL
#include <xxhash.h>
#endif
namespace vk {
enum class Format { eUndefined, A, B };
enum class PrimitiveTopology { ePointList };
enum class PolygonMode { eFill };
}
constexpr int RENDER_COLOR_ATTACHMENTS_MAX = 8;
using namespace Libs::Graphics;
"""
    yield part(shader, 'enum class ShaderType {', 'namespace ShaderRecompiler::IR')
    yield part(shader, 'struct ShaderVertexInputInfo {', 'ShaderBufferResource    resources[') + '};'
    yield part(header, '#pragma pack(push, 1)', 'struct ShaderProgram {')
    yield part(header, 'struct GraphicsPipelineKey {', 'GraphicContext&               m_graphics')
    yield part(source, 'bool PipelineStaticParameters::operator==', 'PipelineCache::Pipeline&')
    yield part(source, 'std::size_t PipelineCache::GraphicsPipelineKeyHash::operator()',
               'struct PipelineCache::ProgramCache').replace('PipelineCache::', '')
    yield part(source, 'struct ProgramKey {', 'struct Permutation {')
    yield part(source, 'struct ProgramKeyHash {', 'static constexpr std::size_t MaxStaticKeyWords')
    yield """namespace Bisect { bool FrameHoldOff() { return false; } }
#define LOGF(...) std::printf(__VA_ARGS__)
std::atomic<uint64_t> g_frame_lookup_skips {0}, g_frame_compile_skips {0};
constexpr auto ReportInterval = std::chrono::seconds(10);
"""
    yield part(phases, 'bool TakeFrameHold() noexcept {', '\n\treturn hold;') + '\n\treturn hold;\n}'
    # Compile the same block used for both fresh and disk-sourced permutations.
    yield """struct CountCheck {
    struct Entry { std::vector<int> permutations; size_t last_permutation = 0; };
    std::unordered_map<ProgramKey, Entry, ProgramKeyHash> programs;
    std::array<size_t, static_cast<size_t>(ShaderType::TessellationEvaluation) + 1> shader_counts {};
    void add(const ProgramKey& options) {
        auto& source = programs[options];
        source.permutations.push_back(1);
"""
    yield part(source, '// Both disk hits and fresh compiles append here.', 'const auto& counts = shader_counts;')
    yield '} };'


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--bench', action='store_true')
    cli.add_argument('--sanitize', action='store_true')
    args = cli.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp)
        (path / 'fixture.h').write_text('\n'.join(fixture()), encoding='utf-8')
        exe = path / 'check.exe'
        test = root / 'tests/ksShaderCache.cpp'
        xxh = root / '3rdparty/xxHash'
        if os.name == 'nt':
            cmd = ['clang-cl', '/nologo', '/EHsc', '/O2', '/std:c++20', '/utf-8',
                   '/I' + temp, '/I' + str(pipeline), '/I' + str(xxh), str(test), '/Fe' + str(exe)]
        else:
            flags = (['-O1', '-g', '-fno-omit-frame-pointer', '-fsanitize=address,undefined']
                     if args.sanitize else ['-O3', '-march=x86-64-v3'])
            lib = (['-I', str(xxh)] if (xxh / 'xxhash.h').exists() else
                   ['-DKS_SYSTEM_XXHASH', '-l:libxxhash.so.0'])
            cmd = [os.environ.get('CXX', 'g++'), '-std=c++20', '-Wall', '-Wextra', '-Werror',
                   *flags, '-I', temp, '-I', str(pipeline), str(test), *lib, '-o', str(exe)]
        subprocess.run(cmd, cwd=temp, check=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith('KYTY_')}
        for option, enabled, stats in [
            ({}, 1, 0), ({'SHADER_CACHE': '0', 'SHADER_STATS': '1'}, 0, 1),
            ({'SHADER_CACHE': '1', 'SHADER_STATS': '1'}, 1, 1), ({'SHADER_CACHE': 'x'}, 0, 0),
            ({'BISECT': '1'}, 0, 0), ({'BISECT_AB': '1'}, 0, 0)
        ]:
            overrides = {('KYTY_' if k.startswith('BISECT') else 'KYTY_KS_') + k: v
                         for k, v in option.items()}
            subprocess.run([exe, str(enabled), str(stats)], check=True, env=env | overrides)
        print('All six policies passed', flush=True)
        if args.bench:
            subprocess.run([exe, 'bench'], check=True, env=env)


if __name__ == '__main__':
    main()
