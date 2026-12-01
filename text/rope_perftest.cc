// Times the rope on one workload: a synthetic file of 100k lines, a million lookups, and 100k
// edits of each kind, plus a few megabyte-sized pastes and deletes. Build and run in release:
//
//   bin/ninja -C out/release rope_perftest && out/release/rope_perftest [seed]
//
// Each run picks a fresh seed for the text and the edit positions and prints it; pass that seed
// back as the first argument to repeat the run exactly. A repeated run prints the same checksums,
// so a change to the rope can be checked against them as well as timed.

#include "base/compiler_specific.h"
#include "text/rope.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <print>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr int kLines = 100'000;
constexpr int kLookups = 1'000'000;
constexpr int kEdits = 100'000;
constexpr int kPastes = 5;
constexpr size_t kPasteBytes = 1 << 20;

// Lines of varying length, so that chunk boundaries fall everywhere relative to lines.
std::string make_text(std::mt19937& rng) {
    std::string text;
    std::uniform_int_distribution<int> words(1, 12);
    for (int i = 0; i < kLines; i++) {
        text += std::format("line {}:", i);
        for (int w = words(rng); w > 0; w--) text += " lorem";
        text += '\n';
    }
    text.pop_back();
    return text;
}

std::vector<size_t> random_offsets(std::mt19937& rng, int count, size_t max) {
    std::uniform_int_distribution<size_t> dist(0, max);
    std::vector<size_t> out(count);
    for (size_t& v : out) v = dist(rng);
    return out;
}

// The text is ASCII, so every offset is a code point boundary. Offsets drawn for the original
// text can fall past the end once erases have shrunk it; the rope clamps those.
struct Workload {
    std::string text;
    std::vector<size_t> offsets;       // For offset_to_point.
    std::vector<size_t> lines;         // For point_to_offset and line.
    std::vector<size_t> edit_offsets;  // For inserts and erases.
    std::vector<size_t> paste_offsets;
    std::string paste;
};

// One phase's result: its cost, and a checksum of what it computed.
struct Phase {
    std::string_view name;
    int ops;
    double ns_per_op;
    unsigned long long checksum;
};

template <typename F>
Phase timed(std::string_view name, int ops, F f) {
    auto start = std::chrono::steady_clock::now();
    unsigned long long checksum = f();
    std::chrono::duration<double, std::nano> elapsed = std::chrono::steady_clock::now() - start;
    return {name, ops, elapsed.count() / ops, checksum};
}

std::vector<Phase> run(const Workload& w) {
    std::vector<Phase> phases;
    text::Rope rope;
    phases.push_back(timed("build", kLines, [&] {
        rope = text::Rope(w.text);
        return rope.size();
    }));
    phases.push_back(timed("offset_to_point", kLookups, [&] {
        unsigned long long lines = 0;
        for (size_t offset : w.offsets) lines += rope.offset_to_point(offset).line;
        return lines;
    }));
    phases.push_back(timed("point_to_offset", kLookups, [&] {
        unsigned long long offsets = 0;
        for (size_t line : w.lines) offsets += rope.point_to_offset({line, 0});
        return offsets;
    }));
    phases.push_back(timed("line", kEdits, [&] {
        unsigned long long bytes = 0;
        for (int i = 0; i < kEdits; i++) bytes += rope.line(w.lines[i]).size();
        return bytes;
    }));
    phases.push_back(timed("substr 4K", kEdits, [&] {
        unsigned long long bytes = 0;
        for (int i = 0; i < kEdits; i++) {
            bytes += rope.substr(w.edit_offsets[i], w.edit_offsets[i] + 4096).size();
        }
        return bytes;
    }));
    phases.push_back(timed("insert random", kEdits, [&] {
        for (size_t offset : w.edit_offsets) rope.insert(offset, "word ");
        return rope.size();
    }));
    size_t typing_start = w.edit_offsets[0];
    phases.push_back(timed("insert sequential", kEdits, [&] {
        for (int i = 0; i < kEdits; i++) rope.insert(typing_start + i, i % 10 == 9 ? "\n" : "x");
        return rope.line_count();
    }));
    phases.push_back(timed("erase random", kEdits, [&] {
        for (size_t offset : w.edit_offsets) rope.erase(offset, offset + 8);
        return rope.size();
    }));
    phases.push_back(timed("paste 1M", kPastes, [&] {
        for (size_t offset : w.paste_offsets) rope.insert(offset, w.paste);
        return rope.size();
    }));
    phases.push_back(timed("delete 1M", kPastes, [&] {
        for (size_t offset : w.paste_offsets) rope.erase(offset, offset + kPasteBytes);
        return rope.size();
    }));
    phases.push_back(timed("str", 1, [&] { return rope.str().size(); }));
    phases.push_back(timed("check_invariants", 1, [&] {
        return static_cast<unsigned long long>(rope.check_invariants());
    }));
    return phases;
}

}  // namespace

int main(int argc, char** argv) {
    // SAFETY: argv holds argc arguments.
    std::span<char*> args = UNSAFE_BUFFERS(std::span(argv, static_cast<size_t>(argc)));
    std::uint32_t seed =
        args.size() > 1 ? static_cast<std::uint32_t>(std::stoul(args[1])) : std::random_device{}();
    std::mt19937 rng{seed};
    Workload w;
    w.text = make_text(rng);
    w.offsets = random_offsets(rng, kLookups, w.text.size());
    w.lines = random_offsets(rng, kLookups, kLines - 1);
    w.edit_offsets = random_offsets(rng, kEdits, w.text.size());
    w.paste_offsets = random_offsets(rng, kPastes, w.text.size());
    w.paste = std::string(kPasteBytes, 'p');
    for (size_t i = 60; i < kPasteBytes; i += 61) w.paste[i] = '\n';
    std::println("{} bytes in {} lines, seed {}", w.text.size(), kLines, seed);
    std::println("");

    std::println("{:<18}{:>9}{:>14}{:>16}", "phase", "ops", "ns/op", "checksum");
    for (const Phase& phase : run(w)) {
        std::println("{:<18}{:>9}{:>14.1f}{:>16}", phase.name, phase.ops, phase.ns_per_op,
                     phase.checksum);
    }
}
