// Times what a view asks of a TextStorage, in the system font: laying a text out, finding where
// an offset is drawn and which offset is at a position, and typing with a question after every
// keystroke. It runs on two texts: 100k lines of code-like text, and one megabyte with no
// newline in it, as a minified file has. It then times plain edits with a layout registered
// that nobody asks anything of. Build and run in release:
//
//   bin/ninja -C out/release text_storage_perftest && out/release/text_storage_perftest [seed]
//
// Each run picks a fresh seed and prints it; pass it back as the first argument to repeat the
// run exactly. A repeated run prints the same checksums, so a change can be checked against
// them as well as timed.

#include "base/compiler_specific.h"
#include "base/geometry.h"
#include "px/px.h"
#include "text/px_unicode_font.h"
#include "text/text_storage.h"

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

struct Workload {
    std::string_view name;
    std::string text;
    int lookups = 0;
    int keystrokes = 0;
    std::vector<size_t> offsets;  // For the lookups.
    std::vector<vec2> positions;  // Where those offsets are drawn, nudged off the boundary.
    // Where the two runs of typing begin, far enough apart not to meet.
    size_t typing_at = 0;
    size_t more_typing_at = 0;
};

// What the i-th keystroke of a run types: a line of 59 characters, then a newline.
std::string_view keystroke(int i) { return i % 60 == 59 ? "\n" : "x"; }

// One phase's result: its cost, and a checksum of what it computed.
struct Phase {
    std::string_view name;
    int ops;
    double ns_per_op;
    double checksum;
};

template <typename F>
Phase timed(std::string_view name, int ops, F f) {
    auto start = std::chrono::steady_clock::now();
    double checksum = f();
    std::chrono::duration<double, std::nano> elapsed = std::chrono::steady_clock::now() - start;
    return {name, ops, elapsed.count() / ops, checksum};
}

// Lines of varying length, as rope_perftest makes them.
std::string code_text(std::mt19937& rng, int lines) {
    std::string text;
    std::uniform_int_distribution<int> words(1, 12);
    for (int i = 0; i < lines; i++) {
        text += std::format("line {}:", i);
        for (int w = words(rng); w > 0; w--) text += " lorem";
        text += '\n';
    }
    text.pop_back();
    return text;
}

Workload make_workload(std::string_view name,
                       std::string text,
                       int lookups,
                       int keystrokes,
                       text::UnicodeFont* font,
                       std::mt19937& rng) {
    Workload w{
        .name = name, .text = std::move(text), .lookups = lookups, .keystrokes = keystrokes};
    std::uniform_int_distribution<size_t> any_offset(0, w.text.size());
    text::TextStorage reference(w.text);
    text::TextStorage::LayoutHandle layout = reference.add_layout(font);
    for (int i = 0; i < lookups; i++) {
        w.offsets.push_back(any_offset(rng));
        vec2 at = reference.offset_to_layout(layout, w.offsets.back());
        w.positions.push_back({at.x + 1, at.y + font->height() / 2});
    }
    w.typing_at = w.text.size() / 4;
    w.more_typing_at = w.text.size() / 2;
    return w;
}

void run(const Workload& w, text::UnicodeFont* font) {
    std::vector<Phase> phases;
    text::TextStorage storage(w.text);
    text::TextStorage::LayoutHandle layout = storage.add_layout(font);
    phases.push_back(timed("lay out, then width", 1, [&] { return storage.width(layout); }));
    phases.push_back(timed("x of an offset", w.lookups, [&] {
        double sum = 0;
        for (size_t offset : w.offsets) sum += storage.offset_to_layout(layout, offset).x;
        return sum;
    }));
    phases.push_back(timed("offset at an x", w.lookups, [&] {
        double sum = 0;
        for (vec2 position : w.positions) {
            sum += static_cast<double>(storage.layout_to_offset(layout, position));
        }
        return sum;
    }));
    phases.push_back(timed("type, then caret x", w.keystrokes, [&] {
        double sum = 0;
        for (int i = 0; i < w.keystrokes; i++) {
            size_t at = w.typing_at + static_cast<size_t>(i);
            storage.insert(at, keystroke(i));
            sum += storage.offset_to_layout(layout, at + 1).x;
        }
        return sum;
    }));
    phases.push_back(timed("type, then width", w.keystrokes, [&] {
        double sum = 0;
        for (int i = 0; i < w.keystrokes; i++) {
            storage.insert(w.more_typing_at + static_cast<size_t>(i), keystroke(i));
            sum += storage.width(layout);
        }
        return sum;
    }));

    std::println("{}: {} bytes", w.name, w.text.size());
    std::println("{:<22}{:>9}{:>14}{:>20}", "phase", "ops", "ns/op", "checksum");
    for (const Phase& phase : phases) {
        std::println("{:<22}{:>9}{:>14.1f}{:>20.1f}", phase.name, phase.ops, phase.ns_per_op,
                     phase.checksum);
    }
    std::println("");
}

// Random inserts and erases with a layout registered and nothing asked of it, and then the one
// question that makes the storage lay out everything those edits left.
void run_edits(const std::string& text, text::UnicodeFont* font, std::mt19937& rng) {
    std::uniform_int_distribution<size_t> any_offset(0, text.size());
    std::vector<size_t> offsets(100'000);
    for (size_t& offset : offsets) offset = any_offset(rng);
    text::TextStorage storage(text);
    text::TextStorage::LayoutHandle layout = storage.add_layout(font);
    storage.width(layout);

    int edits = static_cast<int>(offsets.size()) * 2;
    Phase edit = timed("edit, nothing asked", edits, [&] {
        for (size_t offset : offsets) storage.insert(offset, "word ");
        for (size_t offset : offsets) storage.erase(offset, offset + 8);
        return static_cast<double>(storage.text().size());
    });
    Phase catch_up = timed("then width", 1, [&] { return storage.width(layout); });
    std::println("{} random inserts and as many erases, with a layout registered:",
                 offsets.size());
    std::println("{:<22}{:>9}{:>14.1f}{:>20.1f}", edit.name, edit.ops, edit.ns_per_op,
                 edit.checksum);
    std::println("{:<22}{:>9}{:>14.1f}{:>20.1f}", catch_up.name, catch_up.ops, catch_up.ns_per_op,
                 catch_up.checksum);
}

}  // namespace

int main(int argc, char** argv) {
    // SAFETY: argv holds argc arguments.
    std::span<char*> args = UNSAFE_BUFFERS(std::span(argv, static_cast<size_t>(argc)));
    std::uint32_t seed =
        args.size() > 1 ? static_cast<std::uint32_t>(std::stoul(args[1])) : std::random_device{}();
    std::mt19937 rng{seed};
    px_font_t* px_font = px_create_font("system", 16.0f);
    if (!px_font) {
        std::println(stderr, "could not create the system font");
        return 1;
    }
    text::px_unicode_font font(px_font);
    std::println("seed {}", seed);
    std::println("");

    std::string code = code_text(rng, 100'000);
    run(make_workload("code, 100000 lines", code, 100'000, 2'000, &font, rng), &font);
    run(make_workload("one line", std::string(1 << 20, 'x'), 2'000, 20, &font, rng), &font);
    run_edits(code, &font, rng);
}
