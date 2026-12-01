#include "experiments/editor/editor_control.h"
#include "px/px.h"
#include "text/text_buffer.h"
#include "ui/window.h"

#include <array>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>

namespace {

constexpr float kMainFontSize = 16.0f;
constexpr float kSidebarTitleFontSize = 13.0f;
constexpr float kSidebarFontSize = 12.0f;

// How many lines the document starts with.
constexpr size_t kSampleLineCount = 500;

// The text the document starts with, repeated until it is kSampleLineCount lines long.
constexpr std::array<std::string_view, 32> kSampleLines = {
    "namespace editor {",
    "",
    "struct GlyphPosition {",
    "    uint32_t glyph_id = 0;",
    "    float x = 0.0f;",
    "    float advance = 0.0f;",
    "};",
    "",
    "class LineRenderer {",
    "public:",
    "    explicit LineRenderer(FontAtlas* atlas) : atlas_(atlas) {}",
    "",
    "    void draw_line(std::string_view text, vec2 origin) {",
    "        const ShapedLine& line = cache_.shape(text);",
    "        for (const GlyphPosition& glyph : line.glyphs()) {",
    "            const AtlasEntry entry = atlas_->lookup(glyph.glyph_id);",
    "            batch_.push(entry, origin.x + glyph.x, origin.y);",
    "        }",
    "        batch_.flush();",
    "    }",
    "",
    "private:",
    "    // Shaping and rasterization stay cached while scrolling.",
    "    ShapeCache cache_;",
    "    FontAtlas* atlas_ = nullptr;",
    "    GlyphBatch batch_;",
    "};",
    "",
    "constexpr double kLineHeight = 24.0;",
    "constexpr size_t kVisiblePadding = 2;",
    "",
    "}  // Emoji and color glyphs: 👋 🌍 ✨ 🚀",
};

std::string sample_text() {
    std::string text;
    for (size_t i = 0; i < kSampleLineCount; ++i) {
        if (i > 0) {
            text += '\n';
        }
        text += kSampleLines[i % kSampleLines.size()];
    }
    return text;
}

}  // namespace

int main(int argc, char** argv) {
    px_init("text_buffer_example", "com.example.text-buffer-example", argc, argv, 0);

    window_impl window(1000.0, 700.0, "text_buffer_example", fcolor{1.0f, 1.0f, 1.0f, 1.0f});
    window_basic_aspect basic(&window);
    window.add_window_aspect(&basic);

    px_font_t* sidebar_title_font = px_create_font("system", kSidebarTitleFontSize, PX_FONT_BOLD);
    px_font_t* sidebar_font = px_create_font("system", kSidebarFontSize);
    // EDITOR_FONT_SIZE starts the body font at that size.
    float body_font_size = kMainFontSize;
    if (const char* requested = std::getenv("EDITOR_FONT_SIZE")) {
        float parsed = std::strtof(requested, nullptr);
        if (parsed > 0.0f) {
            body_font_size = parsed;
        }
    }
    auto buffer = std::make_shared<text::TextBuffer>(sample_text());
    editor::EditorControl root(&window, buffer, sidebar_title_font, sidebar_font, body_font_size);
    window.set_root_control(&root);
    window.set_maximized(true);
    window.show();
    px_run_event_loop();
    return 0;
}
