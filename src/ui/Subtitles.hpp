#pragma once
#include "core/DrawTypes.hpp"
#include "core/HudSettings.hpp"
#include "ui/Text.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <string_view>
#include <vector>

namespace carnage::ui {

// Where and how a subtitle is drawn. Pure geometry (it appends overlay rects), so the tests can check that it
// stays on screen at every size and aspect ratio.
struct SubtitleBox {
    glm::vec2 min{0.0f}, max{0.0f};   // the backing box
    float     px = 0.0f;              // font pixel size actually used
};

// `bottomInset` is how far above the bottom edge of the screen the line may sit (e.g. the cinema bar's height).
// The text is the player's chosen size but is shrunk when needed so one line never runs off the screen.
inline SubtitleBox drawSubtitle(std::vector<OverlayRect>& out, std::string_view line, float aspect, float bottomInset,
                                float alpha, SubtitleSize size, float background) {
    SubtitleBox box;
    if (line.empty() || alpha <= 0.0f) return box;
    const float px = std::min(subtitlePixel(size), 1.76f * aspect / (6.0f * static_cast<float>(line.size())));
    const float w  = textWidth(line, px, aspect);
    const glm::vec2 at{-0.5f * w, -1.0f + bottomInset + 0.07f + 7.0f * px};
    box.min = {at.x - 0.03f, at.y - 7.0f * px - 0.02f};
    box.max = {at.x + w + 0.03f, at.y + 0.02f};
    box.px  = px;
    const float bg = std::clamp(background, 0.0f, 1.0f) * alpha;
    if (bg > 0.0f) out.push_back({box.min, box.max, {0.0f, 0.0f, 0.0f, bg}});
    drawText(out, line, {at.x + 0.0015f / aspect, at.y - 0.0015f}, px, aspect, {0.0f, 0.0f, 0.0f, 0.6f * alpha});
    drawText(out, line, at, px, aspect, {0.95f, 0.93f, 0.88f, 0.95f * alpha});
    return box;
}

} // namespace carnage::ui
