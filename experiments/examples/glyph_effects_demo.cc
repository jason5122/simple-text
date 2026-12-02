#include "fx/fx.h"
#include "px/px.h"
#include <cstdio>

namespace {

constexpr float text_x = 150;
constexpr fcolor paper{1, 1, 1, 1};
constexpr fcolor ink{0.12f, 0.17f, 0.22f, 1};

struct GlyphEffectsDemo final : dummy_px_window_event_handler {
    px_font_t* font = px_create_font("system", 22);
    std::unique_ptr<fx_layout> path = px_shape_text(font, "src/render/glyph_cache.cc");

    void paint(px_render_context* rc, rect bounds, const rect*, int) override {
        // Both calls take x coordinates in the current drawing space, including the text origin.
        const float start = text_x + path->advance * 0.30f;
        const float end = text_x + path->advance * 0.78f;
        rc->draw_rect(bounds, paper);
        rc->draw_rect({start, 14, end - start, 158}, fcolor{0.88f, 0.94f, 0.98f, 1});

        rc->draw_text(font, {22, 48}, ink, "0  Normal");
        rc->draw_text(font, {22, 104}, ink, "1  Fade");
        rc->draw_text(font, {22, 160}, ink, "2  Clip");

        rc->draw_shaped_text(font, {text_x, 48}, ink, path.get(), true);
        rc->draw_shaped_text_faded(font, {text_x, 104}, ink, path.get(), true, start, end);
        rc->draw_shaped_text_clipped(font, {text_x, 160}, ink, path.get(), true, start, end);
    }
};

}  // namespace

int main(int argc, char** argv) {
    px_init("glyph_effects_demo", "com.example.glyph-effects-demo", argc, argv, 0);
    GlyphEffectsDemo demo;
    if (!demo.path) {
        std::fprintf(stderr, "Could not shape the sample path with the system font.\n");
        return 1;
    }
    auto* window = px_create_window(&demo, nullptr, text_x + demo.path->advance + 28, 188,
                                    "Glyph effects", paper, PX_WINDOW_DEFAULT);
    if (!window) return 1;
    px_show_window(window);
    px_mark_dirty(window);
    px_run_event_loop();
    px_destroy_window(window);
    return 0;
}
