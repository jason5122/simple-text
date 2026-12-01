#pragma once

#include "text/retained_text.h"
#include "text/text_buffer.h"

#include <array>
#include <string>
#include <string_view>

class window;

namespace editor {

struct Palette;

class FindPanel final {
public:
    static constexpr double kHeight = 40.0;
    enum class EventResult { ignored, handled, close };

    FindPanel(window& window, text::TextBuffer& buffer, px_font_t* label_font);
    ~FindPanel();
    FindPanel(const FindPanel&) = delete;
    FindPanel& operator=(const FindPanel&) = delete;

    void set_query_font(px_font_t* font);
    EventResult handle_event(const px_event_t& event, rect bounds);
    void draw(px_render_context* context, rect bounds, const Palette& palette);

private:
    struct Layout;
    Layout layout_for(rect bounds) const;
    void update_query_layout();
    void update_match_count();

    static constexpr std::array<std::string_view, 4> kToggleLabels = {".*", "Aa", "ab", "↩"};
    static constexpr std::array<std::string_view, 3> kButtonLabels = {"Find", "Find Prev",
                                                                      "Find All"};

    window& window_;
    text::TextBuffer& buffer_;
    px_font_t* label_font_;
    px_font_t* query_font_ = nullptr;
    std::string query_;
    retained_text query_layout_;
    retained_text count_layout_;
    retained_text close_layout_;
    std::array<retained_text, kToggleLabels.size()> toggle_layouts_;
    std::array<bool, kToggleLabels.size()> toggle_on_{};
    std::array<retained_text, kButtonLabels.size()> button_layouts_;
};

}  // namespace editor
