#pragma once
#include "core/VideoSettings.hpp"
#include "ui/Settings.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// The data behind the options screen: a table of rows (header / slider / toggle / choice / keybind), each with a
// label, a description, how to read and write its value and when it is enabled, plus the layout numbers that
// drawing, mouse hit-testing and the layout tests share. Nothing here draws anything.

namespace carnage::ui {

enum class Tab { Gameplay, Video, Graphics, Audio, Controls, Accessibility };
inline constexpr int kTabCount = 6;
const char* tabLabel(Tab t);

enum class RowKind { Header, Slider, Toggle, Choice, Keybind, Button };
enum class Fmt { Percent, Decimal1, Decimal2, Int, Degrees };
enum class ButtonId { None, ResetTab, ResetAll };

// What the game knows about the machine that changes which choices exist. The menu never asks GL or GLFW.
struct OptionsContext {
    int   maxSamples     = 8;        // GL_MAX_SAMPLES
    int   maxTextureSize = 16384;    // GL_MAX_TEXTURE_SIZE
    float maxAnisotropy  = 16.0f;    // GL_MAX_TEXTURE_MAX_ANISOTROPY (< 2 = unsupported)
    std::vector<Resolution> resolutions;   // from the monitor's video modes; empty = a default list
};

struct OptionRow {
    Tab         tab = Tab::Gameplay;
    RowKind     kind = RowKind::Header;
    std::string label;
    std::string desc;                       // shown on hover / focus; at most two lines (see wrapLines)

    // Which settings-file fields this row edits (null for headers, keybinds and the derived preset row).
    const char*      key  = nullptr;
    const char*      key2 = nullptr;        // the second field of a row that edits two (the resolution)
    const FieldDesc* field = nullptr;

    // Slider
    float lo = 0.0f, hi = 1.0f, step = 0.01f;
    Fmt   fmt = Fmt::Percent;
    // Choice: what to show and what each choice stores (for enum fields the values are 0..n-1)
    std::vector<std::string> labels;
    std::vector<int>         values;
    std::function<int(const Settings&)>        getIndex;   // overrides the field lookup (derived / composite rows)
    std::function<void(Settings&, int)>        setIndex;
    std::function<std::string(const Settings&)> text;      // overrides the value text
    // Keybind
    Action action = Action::Forward;
    // Button
    ButtonId button = ButtonId::None;

    std::function<bool(const Settings&)> enabled;           // null = always

    bool interactive() const { return kind != RowKind::Header; }
};

std::vector<OptionRow> buildOptionRows(const OptionsContext& ctx);
std::vector<std::size_t> rowsOfTab(const std::vector<OptionRow>& rows, Tab t);   // indices, in order

bool        rowEnabled(const OptionRow& r, const Settings& s);
// Slider
float       sliderValue(const OptionRow& r, const Settings& s);
float       sliderNorm(const OptionRow& r, const Settings& s);           // 0..1 along the track
void        setSlider(const OptionRow& r, Settings& s, float value);     // snapped to the step, clamped
void        setSliderNorm(const OptionRow& r, Settings& s, float norm);
void        stepSlider(const OptionRow& r, Settings& s, int dir);        // +-1 step
// Toggle
bool        toggleValue(const OptionRow& r, const Settings& s);
void        setToggle(const OptionRow& r, Settings& s, bool on);
// Choice
int         choiceIndex(const OptionRow& r, const Settings& s);
void        setChoice(const OptionRow& r, Settings& s, int index);       // index clamped to the list
// The value as drawn at the right of the row.
std::string valueText(const OptionRow& r, const Settings& s);
// Puts the row's fields back to `defaults` (keybind rows are reset with their whole tab).
void        resetRow(const OptionRow& r, Settings& s, const Settings& defaults);
void        resetTab(const std::vector<OptionRow>& rows, Tab t, Settings& s, const Settings& defaults);

// Greedy word wrap into lines of at most `maxChars` characters (a longer word is cut).
std::vector<std::string> wrapLines(std::string_view text, std::size_t maxChars);

// The largest text size (NDC-y font pixel) <= px at which `text` still fits in `maxWidth` (NDC-x).
float fitPx(std::string_view text, float px, float maxWidth, float aspect);

// The description under the panel: at most two lines, at the largest size (down to a readable minimum) at which
// the words fit the box. `lines` may exceed two only if even the minimum size cannot hold the text (a test checks
// that no description or notice the game produces does).
struct TextBlock { float px = 0.0f; std::vector<std::string> lines; };
TextBlock layoutDescription(std::string_view text, float aspect);

// ---- layout (NDC) -----------------------------------------------------------------------------------------------
// One set of numbers for drawing, hit-testing and the tests. x is the same fraction of the screen at any aspect
// ratio; text, which is sized in screen height, gets wider in NDC-x as the screen gets narrower, so every piece of
// text is fitted into its cell with fitPx().
namespace layout {
inline constexpr float kPanelX = 0.86f, kPanelTop = 0.62f, kPanelBottom = -0.62f;
inline constexpr float kTitleY = 0.88f, kRuleY = 0.775f;
inline constexpr float kTabY = 0.715f, kTabHalfY = 0.042f;

inline constexpr float kViewTop = 0.60f, kViewBottom = -0.60f;   // rows live between these
inline constexpr float kRowStride = 0.088f, kRowHalfH = 0.038f;
inline constexpr float kRowX = 0.78f;                            // rows span -kRowX .. kRowX
inline constexpr float kScrollX0 = 0.805f, kScrollX1 = 0.835f;   // scrollbar track

inline constexpr float kLabelX = -0.74f, kLabelMaxX = -0.03f;    // label cell
inline constexpr float kCtlX0 = 0.04f, kCtlX1 = 0.74f;           // value cell (sliders, choices, toggles)
inline constexpr float kTrackX0 = 0.04f, kTrackX1 = 0.50f;       // slider track
inline constexpr float kValueRight = 0.74f;                      // right edge of a slider's / toggle's value text
inline constexpr float kPillX = 0.60f;                           // toggle pill centre
inline constexpr float kArrowW = 0.06f;                          // choice arrows
inline constexpr float kBindX0 = 0.0f, kBindX1 = 0.34f, kBind2X0 = 0.36f, kBind2X1 = 0.70f;
inline constexpr float kClearX0 = 0.715f, kClearX1 = 0.775f;     // the "x" that empties a secondary binding

inline constexpr float kDescY = -0.705f, kDescHalfH = 0.07f;     // description / notice box
inline constexpr float kButtonY = -0.885f, kButtonHalfY = 0.05f;
inline constexpr float kTextPx = 0.0085f, kSmallPx = 0.0072f;

inline int   visibleRows() { return static_cast<int>((kViewTop - kViewBottom) / kRowStride + 1e-4f); }
inline float rowCenterY(int slot) { return kViewTop - kRowStride * (static_cast<float>(slot) + 0.5f); }
// Which visible slot the cursor y is in (-1 outside the rows).
inline int   slotAt(float y) {
    if (y > kViewTop || y < kViewTop - kRowStride * static_cast<float>(visibleRows())) return -1;
    return static_cast<int>((kViewTop - y) / kRowStride);
}
} // namespace layout

} // namespace carnage::ui
