#include "build/build_config.h"
#include "conformance/capture.h"
#include "px/gl_render_context.h"
#include "px/px.h"
#include "px/px_offscreen.h"
#if BUILDFLAG(IS_MAC)
#include "px/metal_render_context.h"
#endif
#include "text/retained_text.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <clocale>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if BUILDFLAG(IS_WIN)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

constexpr double kWindowWidth = 300.0;
constexpr double kWindowHeight = 290.0;
// The captures are device pixels from a 2x backing scale, as in the buffer harness.
constexpr double kScale = 2.0;
// Align the borderless test window with Sublime's sidebar after the standard y=80 Retina crop.
#if BUILDFLAG(IS_MAC)
constexpr double kSidebarContentTop = 28.0;
#else
constexpr double kSidebarContentTop = 0.0;
#endif
constexpr double kSidebarTopPadding = 10.0;
#if BUILDFLAG(IS_WIN)
constexpr double kSidebarRowTopPadding = 2.0;
constexpr double kSidebarRowBottomPadding = 2.0;
#else
constexpr double kSidebarRowTopPadding = 3.0;
constexpr double kSidebarRowBottomPadding = 3.0;
#endif
constexpr double kSidebarLeftPadding = 16.0;
constexpr double kSidebarIndentWidth = 12.0;
constexpr double kSidebarIndentOffset = 5.0;

constexpr fcolor kSidebarBackground = {1.0f, 1.0f, 1.0f, 1.0f};
constexpr fcolor kSidebarHeading = {0.0f, 0.0f, 0.0f, 1.0f};
constexpr fcolor kSidebarLabel = {0.0f, 0.0f, 0.0f, 1.0f};

struct TestCase {
    std::string stem;
    std::string face;
    std::string size_label;
    float size = 0.0f;
    std::vector<std::string> labels;
};

#if BUILDFLAG(IS_WIN)
constexpr std::string_view kFacesFilename = "faces-win.txt";
#elif BUILDFLAG(IS_LINUX)
constexpr std::string_view kFacesFilename = "faces-linux.txt";
#else
constexpr std::string_view kFacesFilename = "faces-mac.txt";
#endif

std::string read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        std::fprintf(stderr, "cannot read %s\n", path.c_str());
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

std::vector<std::string> split_lines(std::string_view text) {
    if (!text.empty() && text.back() == '\n') {
        text.remove_suffix(1);
    }
    std::vector<std::string> result;
    for (size_t start = 0; start < text.size();) {
        const size_t newline = text.find('\n', start);
        std::string line(text.substr(start, newline - start));
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        result.push_back(std::move(line));
        if (newline == std::string_view::npos) {
            break;
        }
        start = newline + 1;
    }
    return result;
}

std::string trim(std::string_view text) {
    const size_t begin = text.find_first_not_of(" \t\r");
    if (begin == std::string_view::npos) {
        return {};
    }
    const size_t end = text.find_last_not_of(" \t\r");
    return std::string(text.substr(begin, end - begin + 1));
}

std::vector<std::string> read_config(const std::string& path) {
    std::vector<std::string> result;
    for (const std::string& raw_line : split_lines(read_file(path))) {
        const std::string line = trim(raw_line);
        if (!line.empty() && line[0] != '#') {
            result.push_back(line);
        }
    }
    return result;
}

std::vector<TestCase> read_test_cases(const std::string& tests_dir) {
    std::vector<TestCase> result;
    const std::vector<std::string> faces =
        read_config(tests_dir + "/" + std::string(kFacesFilename));
    const std::vector<std::string> sizes = read_config(tests_dir + "/sizes.txt");
    std::error_code error;
    std::vector<std::filesystem::path> text_paths;
    for (const auto& entry : std::filesystem::directory_iterator(tests_dir + "/texts", error)) {
        if (entry.path().extension() == ".txt") {
            text_paths.push_back(entry.path());
        }
    }
    std::sort(text_paths.begin(), text_paths.end());
    if (faces.empty() || sizes.empty() || text_paths.empty()) {
        return {};
    }

    for (const std::filesystem::path& text_path : text_paths) {
        const std::vector<std::string> labels = split_lines(read_file(text_path.string()));
        if (labels.empty()) {
            std::fprintf(stderr, "empty UI test corpus: %s\n", text_path.string().c_str());
            return {};
        }
        for (const std::string& face : faces) {
            for (const std::string& size_label : sizes) {
                result.push_back({
                    .stem = text_path.stem().string(),
                    .face = face,
                    .size_label = size_label,
                    .size = std::stof(size_label),
                    .labels = labels,
                });
            }
        }
    }
    return result;
}

class SidebarPage final : public px_window_event_handler {
public:
    void attach(px_window_t* window) { window_ = window; }

    bool set_content(const std::vector<std::string>& labels, std::string_view face, float size) {
        font_ = px_create_font(std::string(face).c_str(), size);
        if (!font_) {
            return false;
        }
        metrics_ = px_font_get_metrics(font_);
        heading_layout_ = prepare_retained_text(font_, "FOLDERS");
        label_layouts_.clear();
        label_layouts_.reserve(labels.size());
        for (const std::string& label : labels) {
            retained_text layout = prepare_retained_text(font_, label);
            if (layout.batches.empty()) {
                return false;
            }
            label_layouts_.push_back(std::move(layout));
        }
        if (window_) {
            px_mark_dirty(window_);
        }
        return !heading_layout_.batches.empty();
    }

    bool handle_event(px_event_t*) override { return false; }

    void paint(px_render_context* context,
               rect bounds,
               const rect* dirty,
               int dirty_count) override {
        context->draw_rect(bounds, kSidebarBackground);
        if (!font_ || heading_layout_.batches.empty()) {
            return;
        }

        context->begin_text_batch();
        draw_row(context, bounds, 0, kSidebarLeftPadding, kSidebarHeading, &heading_layout_);
        for (size_t i = 0; i < label_layouts_.size(); ++i) {
            draw_row(context, bounds, i + 1,
                     kSidebarLeftPadding + kSidebarIndentOffset + kSidebarIndentWidth,
                     kSidebarLabel, &label_layouts_[i]);
        }
        context->end_text_batch();
    }

private:
    void draw_row(px_render_context* context,
                  rect bounds,
                  size_t index,
                  double x,
                  fcolor color,
                  retained_text* layout) const {
#if BUILDFLAG(IS_LINUX)
        context->push_state(true);
        context->restrict_clip_rect(rect{x, row_top(index) + kSidebarRowTopPadding,
                                         std::max(0.0, bounds.right() - x), metrics_.line_height});
#endif
        draw_retained_text(context, font_, vec2{x, text_baseline(index)}, color, layout);
#if BUILDFLAG(IS_LINUX)
        context->pop_state();
#endif
    }

    double row_height() const {
        return kSidebarRowTopPadding + metrics_.line_height + kSidebarRowBottomPadding;
    }

    double row_top(size_t index) const {
        return kSidebarContentTop + kSidebarTopPadding + index * row_height();
    }

    double text_baseline(size_t index) const {
        return row_top(index) + kSidebarRowTopPadding + text_ascent();
    }

    double text_ascent() const {
#if BUILDFLAG(IS_WIN)
        // Match Sublime's DirectWrite baseline: snap the unrounded ascent after applying the 2x
        // conformance-capture scale. The public ascent is rounded too early for half sizes.
        return std::floor(metrics_.raster_ascent * 2.0 + 0.4999999999999998) / 2.0;
#else
        return metrics_.ascent;
#endif
    }

    px_window_t* window_ = nullptr;
    px_font_t* font_ = nullptr;
    px_font_metrics metrics_;
    retained_text heading_layout_;
    std::vector<retained_text> label_layouts_;
};

// See the notes on buffer.cc's copies: Windows needs px_init for the hidden window that carries its
// GL context, and Linux needs only the locale that gtk_init would otherwise have set.
bool platform_init_before_headless() {
#if BUILDFLAG(IS_WIN)
    return true;
#else
    return false;
#endif
}

void prepare_headless_locale() {
#if BUILDFLAG(IS_LINUX)
    std::setlocale(LC_ALL, "");
#endif
}

// Renders every case into an offscreen surface and writes the crop straight out, with no window
// and no settle loop. See run_headless in buffer.cc: same shape, same guarantees.
int run_headless(const std::vector<TestCase>& test_cases,
                 capture::Crop crop,
                 const std::string& out_dir) {
    px_offscreen_t* surface = px_create_offscreen(kWindowWidth, kWindowHeight, kScale);
    if (!surface) {
        std::fprintf(stderr, "no offscreen surface on this platform\n");
        return 1;
    }
    const int width = px_offscreen_width(surface);
    const int height = px_offscreen_height(surface);
    if (crop.w <= 0 || crop.h <= 0) {
        crop = {.x = 0, .y = 0, .w = width, .h = height};
    }
    if (crop.x < 0 || crop.y < 0 || crop.x + crop.w > width || crop.y + crop.h > height) {
        std::fprintf(stderr, "crop %d,%d,%d,%d does not fit the %dx%d surface\n", crop.x, crop.y,
                     crop.w, crop.h, width, height);
        px_destroy_offscreen(surface);
        return 2;
    }

    SidebarPage page;
    int failures = 0;
    for (size_t i = 0; i < test_cases.size(); ++i) {
        const TestCase& test_case = test_cases[i];
        gl_render_context::reset_glyph_atlas_for_testing();
#if BUILDFLAG(IS_MAC)
        metal_render_context::reset_glyph_atlas_for_testing();
#endif
        if (!page.set_content(test_case.labels, test_case.face, test_case.size)) {
            std::fprintf(stderr, "could not create font %s\n", test_case.face.c_str());
            ++failures;
            continue;
        }
        const std::string out_path = out_dir + "/" + test_case.stem + "-" + test_case.face + "-" +
                                     test_case.size_label + ".png";
        bool ok = px_offscreen_paint(surface, &page);
        if (ok) {
            const uint32_t* pixels = px_offscreen_pixels(surface) +
                                     static_cast<size_t>(crop.y) * static_cast<size_t>(width) +
                                     static_cast<size_t>(crop.x);
            ok = capture::pixels_to_png(pixels, crop.w, crop.h, width, out_path.c_str());
        }
        std::fprintf(stderr, "[%zu/%zu] %s%s\n", i + 1, test_cases.size(), out_path.c_str(),
                     ok ? "" : "  (FAILED)");
        failures += ok ? 0 : 1;
    }
    px_destroy_offscreen(surface);
    return failures == 0 ? 0 : 1;
}

int run_tests(int argc, char* argv[]) {
    capture::Crop crop{.x = 0, .y = 80, .w = 600, .h = 500};
    bool headless = false;
    bool usage_error = argc < 3;
    for (int i = 3; i < argc && !usage_error; ++i) {
        const std::string_view flag = argv[i];
        if (flag == "--headless") {
            headless = true;
        } else if (flag == "--crop" && i + 1 < argc) {
            usage_error = std::sscanf(argv[++i], "%d,%d,%d,%d", &crop.x, &crop.y, &crop.w,
                                      &crop.h) != 4;
        } else {
            usage_error = true;
        }
    }
    if (usage_error) {
        std::fprintf(stderr,
                     "usage: ui_conformance <tests_dir> <out_dir> [--crop x,y,w,h] [--headless]\n");
        return 2;
    }

    const std::string tests_dir = argv[1];
    const std::string out_dir = argv[2];
    const std::vector<TestCase> test_cases = read_test_cases(tests_dir);
    if (test_cases.empty()) {
        std::fprintf(stderr, "no UI test cases found in %s\n", tests_dir.c_str());
        return 2;
    }
    std::error_code error;
    std::filesystem::create_directories(out_dir, error);

    if (!headless || platform_init_before_headless()) {
        px_init("ui-conformance", "com.example.ui-conformance", argc, argv, 0);
    }
    if (headless) {
        prepare_headless_locale();
        return run_headless(test_cases, crop, out_dir);
    }

    SidebarPage page;
    px_window_t* window = px_create_window(&page, nullptr, kWindowWidth, kWindowHeight,
                                           "UI conformance", kSidebarBackground, 0);
    page.attach(window);
    px_set_window_position(window, vec2{0.0, 0.0});
    px_show_window_without_focus(window);
    px_mark_dirty(window);

    for (int i = 0; i < 8; ++i) {
        capture::pump(0.008);
    }
#if BUILDFLAG(IS_WIN)
    const int process_id = _getpid();
#else
    const int process_id = getpid();
#endif
    const capture::WindowId window_id = capture::find_window_for_pid(process_id);
    if (!window_id) {
        std::fprintf(stderr, "could not find the UI conformance window\n");
        px_destroy_window(window);
        return 1;
    }

    capture::Frame baseline = capture::capture_frame(window_id, crop);
    int failures = 0;
    for (size_t i = 0; i < test_cases.size(); ++i) {
        const TestCase& test_case = test_cases[i];
        gl_render_context::reset_glyph_atlas_for_testing();
#if BUILDFLAG(IS_MAC)
        metal_render_context::reset_glyph_atlas_for_testing();
#endif
        if (!page.set_content(test_case.labels, test_case.face, test_case.size)) {
            std::fprintf(stderr, "could not create font %s\n", test_case.face.c_str());
            ++failures;
            continue;
        }

        capture::Frame settled = capture::wait_settled(window_id, crop, baseline);
        const std::string out_path = out_dir + "/" + test_case.stem + "-" + test_case.face + "-" +
                                     test_case.size_label + ".png";
        const bool ok = settled && capture::frame_to_png(settled, out_path.c_str());
        std::fprintf(stderr, "[%zu/%zu] %s%s\n", i + 1, test_cases.size(), out_path.c_str(),
                     ok ? "" : "  (FAILED)");
        failures += ok ? 0 : 1;
        capture::release_frame(baseline);
        baseline = settled;
    }
    capture::release_frame(baseline);
    px_destroy_window(window);
    return failures == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char* argv[]) { return run_tests(argc, argv); }
