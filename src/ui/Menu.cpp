#include "ui/Menu.hpp"
#include "ui/Text.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace carnage::ui {

namespace {

int rowId(float cy) { return static_cast<int>(std::lround(cy * 100.0f)); }

// Palette: crimson #E63946, amber #F4A261, steel #1D2228 on near-black.
constexpr glm::vec4 kWhite {0.92f, 0.92f, 0.94f, 1.0f};
constexpr glm::vec4 kGrey  {0.62f, 0.62f, 0.66f, 1.0f};
constexpr glm::vec4 kDim   {0.40f, 0.40f, 0.44f, 1.0f};
constexpr glm::vec4 kRed   {0.902f, 0.224f, 0.275f, 1.0f};   // crimson
constexpr glm::vec4 kAmber {0.957f, 0.635f, 0.380f, 1.0f};
constexpr glm::vec4 kSteel {0.114f, 0.133f, 0.157f, 0.94f};
constexpr glm::vec4 kHot   {0.42f, 0.09f, 0.12f, 0.96f};   // a focused row

} // namespace

std::vector<MenuItem> mainMenuItems(const MenuContext& ctx) {
    return {
        {"NEW GAME", "", MenuAction::Play, false, true, false},
        {"CONTINUE", ctx.canContinue ? ctx.continueDetail : std::string{}, MenuAction::Continue, false, ctx.canContinue, false},
        {"SELECT LEVEL / HUB", "", MenuAction::SelectLevel, false, ctx.canSelectLevel, false},
        {"SETTINGS", "", MenuAction::None, true, true, false},
        {"QUIT GAME", "", MenuAction::Quit, false, true, true},
    };
}

std::vector<MenuItem> pauseMenuItems() {
    return {
        {"RESUME", "", MenuAction::Play, false, true, false},
        {"LOAD LAST CHECKPOINT", "", MenuAction::LoadCheckpoint, false, true, false},
        {"SAVE CHECKPOINT", "", MenuAction::SaveCheckpoint, false, true, false},
        {"RESTART LEVEL", "", MenuAction::RestartLevel, false, true, false},
        {"SETTINGS", "", MenuAction::None, true, true, false},
        {"QUIT TO MAIN MENU", "", MenuAction::MainMenu, false, true, true},
    };
}

float itemCenterY(Screen screen, std::size_t index) {
    const float top = screen == Screen::Pause ? 0.40f : 0.10f;
    return top - 0.15f * static_cast<float>(index);
}

std::vector<MenuItem> Menu::items() const {
    switch (screen_) {
        case Screen::Main:  return mainMenuItems(ctx_);
        case Screen::Pause: return pauseMenuItems();
        default:            return {};
    }
}

Menu::Menu() { setOptionsContext({}); }

// --- helpers ---------------------------------------------------------------

bool Menu::hover(glm::vec2 c, glm::vec2 halfNdc) const {
    return std::abs(in_.cursor.x - c.x) <= halfNdc.x && std::abs(in_.cursor.y - c.y) <= halfNdc.y;
}

void Menu::textCentered(std::string_view t, float cx, float cy, float px, glm::vec4 col) {
    const float w = textWidth(t, px, aspect_);
    drawText(rects_, t, {cx - w * 0.5f, cy + 3.5f * px}, px, aspect_, col);
}

void Menu::textLeft(std::string_view t, float x, float cy, float px, glm::vec4 col) {
    drawText(rects_, t, {x, cy + 3.5f * px}, px, aspect_, col);
}

void Menu::textRight(std::string_view t, float x, float cy, float px, glm::vec4 col) {
    drawText(rects_, t, {x - textWidth(t, px, aspect_), cy + 3.5f * px}, px, aspect_, col);
}

void Menu::textLeftFit(std::string_view t, float x, float maxWidth, float cy, float px, glm::vec4 col) {
    textLeft(t, x, cy, fitPx(t, px, maxWidth, aspect_), col);
}
void Menu::textRightFit(std::string_view t, float x, float maxWidth, float cy, float px, glm::vec4 col) {
    textRight(t, x, cy, fitPx(t, px, maxWidth, aspect_), col);
}
void Menu::textCenteredFit(std::string_view t, float cx, float maxWidth, float cy, float px, glm::vec4 col) {
    textCentered(t, cx, cy, fitPx(t, px, maxWidth, aspect_), col);
}

bool Menu::button(std::string_view label, float cy, bool danger, float cx, float halfX) {
    const glm::vec2 half{halfX > 0.0f ? halfX : 0.50f / aspect_, 0.065f};
    const bool      over = hover({cx, cy}, half);
    if (over) hotId_ = rowId(cy) + static_cast<int>(cx * 1000.0f);
    if (over && in_.clicked) click_ = true;

    const glm::vec4 base = danger ? glm::vec4(0.16f, 0.06f, 0.06f, 0.92f)
                                  : glm::vec4(0.09f, 0.09f, 0.11f, 0.92f);
    rect({cx - half.x, cy - half.y}, {cx + half.x, cy + half.y}, over ? kHot : base);
    // Accent bar on the left edge.
    rect({cx - half.x, cy - half.y}, {cx - half.x + 0.006f / aspect_ * 2.0f, cy + half.y},
         over ? kWhite : kRed);
    textCenteredFit(label, cx, 2.0f * half.x - 0.05f, cy, 0.0105f, kWhite);
    return over && in_.clicked;
}

bool Menu::tabButton(Tab t, std::string_view label, float cx, float halfX) {
    const float kHalfY = layout::kTabHalfY, y = layout::kTabY;
    const bool active = tab_ == t;
    const bool over   = hover({cx, y}, {halfX, kHalfY});
    if (over) hotId_ = 1000 + static_cast<int>(t);
    if (over && in_.clicked) click_ = true;

    rect({cx - halfX, y - kHalfY}, {cx + halfX, y + kHalfY},
         active ? glm::vec4(0.14f, 0.06f, 0.05f, 0.95f)
                : (over ? glm::vec4(0.12f, 0.12f, 0.15f, 0.9f) : glm::vec4(0.06f, 0.06f, 0.08f, 0.75f)));
    // Underline: bright red when selected, faint on hover.
    if (active || over)
        rect({cx - halfX, y - kHalfY}, {cx + halfX, y - kHalfY + 0.008f}, active ? kRed : kDim);
    textCenteredFit(label, cx, 2.0f * halfX - 0.03f, y, tabPx_, active ? kWhite : (over ? kWhite : kGrey));
    return over && in_.clicked;
}

// Sharp L-shaped corner brackets around a rectangle.
void Menu::brackets(glm::vec2 lo, glm::vec2 hi, glm::vec4 color) {
    const float t = 0.005f, lx = 0.028f / aspect_ * 2.0f, ly = 0.034f;
    rect({lo.x, hi.y - t}, {lo.x + lx, hi.y}, color);  rect({lo.x, hi.y - ly}, {lo.x + t / aspect_ * 2.0f, hi.y}, color);
    rect({hi.x - lx, hi.y - t}, {hi.x, hi.y}, color);  rect({hi.x - t / aspect_ * 2.0f, hi.y - ly}, {hi.x, hi.y}, color);
    rect({lo.x, lo.y}, {lo.x + lx, lo.y + t}, color);  rect({lo.x, lo.y}, {lo.x + t / aspect_ * 2.0f, lo.y + ly}, color);
    rect({hi.x - lx, lo.y}, {hi.x, lo.y + t}, color);  rect({hi.x - t / aspect_ * 2.0f, lo.y}, {hi.x, lo.y + ly}, color);
}

void Menu::drawItem(const MenuItem& item, float cy, bool focused) {
    const glm::vec2 half{itemHalfWidth(aspect_), kItemHalfHeight};
    const glm::vec2 lo{-half.x, cy - half.y}, hi{half.x, cy + half.y};
    if (!item.enabled) {
        rect(lo, hi, {0.07f, 0.08f, 0.09f, 0.70f});
        rect(lo, {lo.x + 0.006f / aspect_ * 2.0f, hi.y}, {0.22f, 0.22f, 0.25f, 1.0f});
        textCentered(item.label, 0.0f, cy, 0.0105f, kDim);
        return;
    }
    rect(lo, hi, focused ? kHot : (item.danger ? glm::vec4(0.16f, 0.09f, 0.10f, 0.94f) : kSteel));
    rect(lo, {lo.x + 0.006f / aspect_ * 2.0f, hi.y}, focused ? kAmber : kRed);
    if (focused) brackets(lo, hi, kAmber);
    const glm::vec4 text = focused ? kWhite : glm::vec4(0.82f, 0.82f, 0.85f, 1.0f);
    if (item.detail.empty()) {
        textCentered(item.label, 0.0f, cy, 0.0105f, text);
    } else {
        // A row with a detail (the saved level on CONTINUE): label on the left, detail on the right.
        textLeft(item.label, lo.x + 0.05f, cy, 0.0105f, text);
        textRight(item.detail, hi.x - 0.03f, cy, 0.0078f, kAmber);
    }
}

MenuAction Menu::activate(const MenuItem& item) {
    click_ = true;
    if (item.opensSettings) {
        back_   = screen_;
        screen_ = Screen::Options;
        setTab(Tab::Gameplay);
        modal_  = Modal::None;
        return MenuAction::None;
    }
    switch (item.action) {
        case MenuAction::MainMenu:       screen_ = Screen::Main; break;
        case MenuAction::SaveCheckpoint: break;   // the pause menu stays open
        case MenuAction::Quit:           break;
        case MenuAction::None:           break;
        default:                         screen_ = Screen::Playing; break;   // Play, Continue, SelectLevel, LoadCheckpoint, RestartLevel
    }
    return item.action;
}

// The main and pause menus: a title, a column of rows, mouse and keyboard focus.
MenuAction Menu::itemScreen() {
    const bool pause = screen_ == Screen::Pause;
    if (pause) {
        textCentered("PAUSED", 0.0f, 0.68f, 0.026f, kWhite);
        rect({-0.12f / aspect_ * 2.0f, 0.545f}, {0.12f / aspect_ * 2.0f, 0.552f}, kAmber);
    } else {
        textCentered("THROUGH THE EYES OF", 0.0f, 0.66f, 0.0095f, kGrey);
        textCentered("CARNAGE", 0.0f, 0.46f, 0.030f, kRed);
        rect({-0.30f / aspect_ * 2.0f, 0.335f}, {0.30f / aspect_ * 2.0f, 0.343f}, kAmber);
        brackets({-0.52f / aspect_ * 2.0f, 0.38f}, {0.52f / aspect_ * 2.0f, 0.75f}, kRed);
    }

    const std::vector<MenuItem> list = items();
    const auto enabledAt = [&](std::size_t i) { return list[i].enabled; };
    const auto firstEnabled = [&]() -> std::size_t {
        for (std::size_t i = 0; i < list.size(); ++i) if (enabledAt(i)) return i;
        return 0;
    };
    // Focus moved because the screen changed, or because the focused row just became unavailable (the
    // save disappeared). Either way an Enter in the same tick was meant for something else: ignore it.
    bool refocused = false;
    if (focusScreen_ != screen_ || focus_ >= list.size() || !enabledAt(focus_)) {
        refocused    = focusScreen_ == screen_;
        focusScreen_ = screen_;
        focus_       = firstEnabled();
    }

    const bool mouseMoved = lastCursor_ != in_.cursor;
    int hovered = -1;
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (hover({0.0f, itemCenterY(screen_, i)}, {itemHalfWidth(aspect_), kItemHalfHeight}) && enabledAt(i))
            hovered = static_cast<int>(i);
    }
    if (hovered >= 0) {
        if (mouseMoved) focus_ = static_cast<std::size_t>(hovered);
        hotId_ = 3000 + hovered;
    }

    // Keyboard: Up/Down move through the enabled rows, wrapping round.
    const std::size_t n = list.size();
    const auto step = [&](int dir) {
        for (std::size_t k = 1; k <= n; ++k) {
            const std::size_t i = (focus_ + (dir > 0 ? k : n - k)) % n;
            if (enabledAt(i)) { focus_ = i; return; }
        }
    };
    if (in_.down && !in_.up) { step(+1); hotId_ = 3000 + static_cast<int>(focus_); }
    if (in_.up && !in_.down) { step(-1); hotId_ = 3000 + static_cast<int>(focus_); }

    for (std::size_t i = 0; i < n; ++i) drawItem(list[i], itemCenterY(screen_, i), i == focus_);

    if (pause) {
        if (!notice().empty()) textCentered(notice(), 0.0f, -0.55f, 0.0085f, kAmber);
    } else {
        textCentered("UP/DOWN + ENTER, OR CLICK", 0.0f, -0.66f, 0.0072f, kDim);
        // The reminder shows the player's own bindings, not the defaults.
        const InputMap& k = settings_.keys;
        const auto n = [&](Action act) { return keyName(k.key(act)); };
        const std::string move = [&] {
            const std::string f = n(Action::Forward), l = n(Action::Left), b = n(Action::Back), r = n(Action::Right);
            const bool single = f.size() == 1 && l.size() == 1 && b.size() == 1 && r.size() == 1;
            return single ? f + l + b + r : f + "/" + l + "/" + b + "/" + r;
        }();
        textCenteredFit(move + " MOVE    " + n(Action::Jump) + " JUMP/VAULT    " + n(Action::Sprint) + " SPRINT    " + n(Action::Crouch) + " SLIDE",
                        0.0f, 1.9f, -0.76f, 0.0065f, kGrey);
        textCenteredFit(n(Action::FireRight) + " ATTACK    " + n(Action::FireLeft) + " LEFT HAND    " + n(Action::Grab) + " GRAB/THROW    " +
                        n(Action::Weapon1) + "-" + n(Action::Weapon5) + " WEAPONS    " + n(Action::LeftHandMod) + "+" + n(Action::Weapon2) + "-" +
                        n(Action::Weapon5) + " DUAL WIELD", 0.0f, 1.9f, -0.84f, 0.0065f, kGrey);
    }

    if (hovered >= 0 && in_.clicked) return activate(list[static_cast<std::size_t>(hovered)]);
    if (in_.confirm && !refocused && n > 0 && enabledAt(focus_)) return activate(list[focus_]);
    return MenuAction::None;
}

// --- the settings screen ----------------------------------------------------------------------------------

void Menu::setOptionsContext(OptionsContext ctx) {
    optCtx_ = std::move(ctx);
    rows_   = buildOptionRows(optCtx_);
    retab();
}

void Menu::setTab(Tab t) {
    tab_ = t;
    retab();
}

void Menu::retab() {
    tabRows_   = rowsOfTab(rows_, tab_);
    optScroll_ = 0;
    optFocus_  = firstInteractive();
    dragging_  = -1;
    draggingScroll_ = false;
    rebinding_ = -1;
    bindCursor_ = Slot::Primary;
}

std::size_t Menu::firstInteractive() const {
    for (std::size_t i = 0; i < tabRows_.size(); ++i)
        if (rows_[tabRows_[i]].interactive()) return i;
    return 0;
}

bool Menu::rowUsable(std::size_t pos) const {
    if (pos >= tabRows_.size()) return false;
    const OptionRow& r = rows_[tabRows_[pos]];
    return r.interactive() && rowEnabled(r, settings_);
}

int Menu::maxScroll() const {
    return std::max(0, static_cast<int>(tabRows_.size()) - layout::visibleRows());
}

void Menu::scrollTo(int first) { optScroll_ = std::clamp(first, 0, maxScroll()); }

void Menu::focusRow(std::size_t pos) {
    if (tabRows_.empty()) return;
    optFocus_ = std::min(pos, tabRows_.size() - 1);
    const int vis = layout::visibleRows(), p = static_cast<int>(optFocus_);
    if (p < optScroll_) optScroll_ = p;
    if (p >= optScroll_ + vis) optScroll_ = p - vis + 1;
    // Reaching the first setting under a section header brings the header into view too.
    bool onlyHeadersAbove = true;
    for (int i = 0; i < optScroll_; ++i)
        if (rows_[tabRows_[static_cast<std::size_t>(i)]].interactive()) onlyHeadersAbove = false;
    if (onlyHeadersAbove) optScroll_ = 0;
    scrollTo(optScroll_);
}

void Menu::moveFocus(int dir) {
    const int n = static_cast<int>(tabRows_.size());
    for (int p = static_cast<int>(optFocus_) + dir; p >= 0 && p < n; p += dir)
        if (rowUsable(static_cast<std::size_t>(p))) { focusRow(static_cast<std::size_t>(p)); hotId_ = 4000 + p; return; }
}

void Menu::save() {
    if (savePath_.empty()) { dirty_ = false; return; }
    if (saveSettings(settings_, savePath_.c_str())) dirty_ = false;
}

void Menu::leaveOptions() {
    if (dirty_) save();
    dragging_ = -1;
    draggingScroll_ = false;
    rebinding_ = -1;
    modal_    = Modal::None;
    screen_   = back_;
}

void Menu::commit(const Settings& before) {
    if (settings_ == before) return;
    dirty_ = true;
    if (displayChanged(before.video, settings_.video)) {
        revert_.begin(before.video);
        modal_       = Modal::VideoConfirm;
        modalChoice_ = 0;
        dragging_    = -1;
        rebinding_   = -1;
    }
}

void Menu::applyButton(ButtonId id) {
    click_ = true;
    if (id == ButtonId::ResetTab) {
        const Settings before = settings_;
        resetTab(rows_, tab_, settings_, Settings{});
        commit(before);
        setOptNotice(std::format("{} TAB RESET TO DEFAULTS", tabLabel(tab_)));
    } else if (id == ButtonId::ResetAll) {
        modal_       = Modal::ResetAll;
        modalChoice_ = 1;   // NO is the safe default
    }
}

void Menu::beginCapture(std::size_t pos, Slot slot) {
    rebinding_  = static_cast<int>(pos);
    rebindSlot_ = slot;
    bindCursor_ = slot;
    click_      = true;
    dragging_   = -1;
}

void Menu::finishCapture(int code) {
    const OptionRow& r = rows_[tabRows_[static_cast<std::size_t>(rebinding_)]];
    const Settings before = settings_;
    const BindOutcome o = settings_.keys.bind(r.action, rebindSlot_, code);
    const std::string name = keyName(code);
    const auto other = [&]() -> std::string {
        return o.other >= 0 ? kActionInfo[static_cast<std::size_t>(o.other)].label : "";
    };
    switch (o.result) {
        case BindResult::Swapped: setOptNotice(std::format("{} WAS ON {}: THE TWO WERE SWAPPED", name, other())); break;
        case BindResult::Moved:   setOptNotice(std::format("{} TAKEN FROM {}", name, other())); break;
        case BindResult::Refused: setOptNotice(std::format("{} IS THE ONLY BINDING OF {}", name, other())); break;
        case BindResult::Invalid: setOptNotice("THAT KEY CANNOT BE BOUND"); break;
        default: break;
    }
    if (o.applied()) click_ = true;
    rebinding_ = -1;
    commit(before);
}

// Keyboard on the settings screen: tabs, moving between rows, and changing the focused row.
void Menu::optionsKeyboard() {
    if (in_.tabNext || in_.tabPrev) {
        const int n = kTabCount, t = static_cast<int>(tab_);
        setTab(static_cast<Tab>(((t + (in_.tabNext ? 1 : -1)) % n + n) % n));
        click_ = true;
        keyboardFocus_ = true;
    }
    if (tabRows_.empty()) return;
    const int n = static_cast<int>(tabRows_.size());
    const int vis = layout::visibleRows();
    if (in_.down && !in_.up) { moveFocus(+1); keyboardFocus_ = true; }
    if (in_.up && !in_.down) { moveFocus(-1); keyboardFocus_ = true; }
    const auto jump = [&](int target, int dir) {
        target = std::clamp(target, 0, n - 1);
        for (int p = target; p >= 0 && p < n; p += dir)
            if (rowUsable(static_cast<std::size_t>(p))) { focusRow(static_cast<std::size_t>(p)); return; }
        for (int p = target; p >= 0 && p < n; p -= dir)
            if (rowUsable(static_cast<std::size_t>(p))) { focusRow(static_cast<std::size_t>(p)); return; }
    };
    if (in_.home)     { jump(0, +1); keyboardFocus_ = true; }
    if (in_.end)      { jump(n - 1, -1); keyboardFocus_ = true; }
    if (in_.pageDown) { jump(static_cast<int>(optFocus_) + vis - 1, +1); keyboardFocus_ = true; }
    if (in_.pageUp)   { jump(static_cast<int>(optFocus_) - vis + 1, -1); keyboardFocus_ = true; }

    if (!rowUsable(optFocus_)) return;
    const OptionRow& r = rows_[tabRows_[optFocus_]];
    const Settings before = settings_;
    const int dir = (in_.right ? 1 : 0) - (in_.left ? 1 : 0);
    switch (r.kind) {
        case RowKind::Slider:
            if (dir != 0) { stepSlider(r, settings_, dir); click_ = true; }
            break;
        case RowKind::Toggle:
            if (dir != 0 || in_.confirm) { setToggle(r, settings_, !toggleValue(r, settings_)); click_ = true; }
            break;
        case RowKind::Choice: {
            const int count = static_cast<int>(r.labels.size()), idx = choiceIndex(r, settings_);
            if (dir != 0) { setChoice(r, settings_, std::clamp(idx + dir, 0, count - 1)); click_ = true; }
            else if (in_.confirm && count > 0) { setChoice(r, settings_, (idx + 1) % count); click_ = true; }
            break;
        }
        case RowKind::Keybind:
            if (dir != 0) bindCursor_ = dir > 0 ? Slot::Secondary : Slot::Primary;
            if (in_.confirm) beginCapture(optFocus_, bindCursor_);
            if (in_.del && settings_.keys.secondary(r.action) != 0) {
                settings_.keys.clearSecondary(r.action);
                setOptNotice(std::format("SECONDARY BINDING OF {} CLEARED", r.label));
                click_ = true;
            }
            break;
        case RowKind::Button:
            if (in_.confirm) applyButton(r.button);
            break;
        case RowKind::Header: break;
    }
    commit(before);
}

// Mouse on the settings screen: hover, clicks on the controls, dragging sliders and the scrollbar, the wheel.
void Menu::optionsMouse(int hoveredSlot) {
    using namespace layout;
    const int n = static_cast<int>(tabRows_.size());
    if (in_.scroll != 0.0f && n > 0) scrollTo(optScroll_ - static_cast<int>(std::lround(in_.scroll * 2.0f)));

    // Scrollbar.
    if (maxScroll() > 0) {
        const bool onBar = in_.cursor.x >= kScrollX0 - 0.015f && in_.cursor.x <= kScrollX1 + 0.015f &&
                           in_.cursor.y <= kViewTop && in_.cursor.y >= kViewBottom;
        if (onBar && in_.clicked) { draggingScroll_ = true; dragging_ = -1; click_ = true; }
        if (draggingScroll_) {
            if (in_.held) {
                const float t = std::clamp((kViewTop - in_.cursor.y) / (kViewTop - kViewBottom), 0.0f, 1.0f);
                scrollTo(static_cast<int>(std::lround(t * static_cast<float>(maxScroll()))));
            } else {
                draggingScroll_ = false;
            }
        }
        if (onBar) hotId_ = 5000;
    }

    const std::size_t pos = hoveredSlot >= 0 ? static_cast<std::size_t>(optScroll_ + hoveredSlot) : tabRows_.size();
    const bool over = pos < tabRows_.size() && std::abs(in_.cursor.x) <= kRowX && !draggingScroll_;
    const OptionRow* hr = over ? &rows_[tabRows_[pos]] : nullptr;

    if (over && hr->interactive()) {
        hotId_ = 4000 + static_cast<int>(pos);
        if (lastCursor_ != in_.cursor && rowUsable(pos)) { optFocus_ = pos; keyboardFocus_ = false; }
    }

    // Dragging a slider.
    if (dragging_ >= 0) {
        const std::size_t dp = static_cast<std::size_t>(dragging_);
        if (in_.held && dp < tabRows_.size()) {
            const OptionRow& r = rows_[tabRows_[dp]];
            const Settings before = settings_;
            setSliderNorm(r, settings_, (in_.cursor.x - kTrackX0) / (kTrackX1 - kTrackX0));
            commit(before);
        } else {
            dragging_ = -1;
        }
    }

    if (!in_.clicked || !over || !hr->interactive() || !rowUsable(pos) || draggingScroll_) return;
    const OptionRow& r = *hr;
    const float x = in_.cursor.x;
    const Settings before = settings_;
    optFocus_ = pos;
    keyboardFocus_ = false;
    switch (r.kind) {
        case RowKind::Slider:
            if (x >= kTrackX0 - 0.03f && x <= kTrackX1 + 0.03f) {
                dragging_ = static_cast<int>(pos);
                click_ = true;
                setSliderNorm(r, settings_, (x - kTrackX0) / (kTrackX1 - kTrackX0));
            }
            break;
        case RowKind::Toggle:
            setToggle(r, settings_, !toggleValue(r, settings_));
            click_ = true;
            break;
        case RowKind::Choice: {
            const int count = static_cast<int>(r.labels.size()), idx = choiceIndex(r, settings_);
            if (x >= kCtlX0 && count > 0) {
                if (x <= kCtlX0 + kArrowW) setChoice(r, settings_, std::max(idx - 1, 0));
                else if (x >= kCtlX1 - kArrowW) setChoice(r, settings_, std::min(idx + 1, count - 1));
                else setChoice(r, settings_, (idx + 1) % count);
                click_ = true;
            }
            break;
        }
        case RowKind::Keybind:
            if (x >= kBindX0 && x <= kBindX1) beginCapture(pos, Slot::Primary);
            else if (x >= kBind2X0 && x <= kBind2X1) beginCapture(pos, Slot::Secondary);
            else if (x >= kClearX0 && x <= kClearX1 && settings_.keys.secondary(r.action) != 0) {
                settings_.keys.clearSecondary(r.action);
                setOptNotice(std::format("SECONDARY BINDING OF {} CLEARED", r.label));
                click_ = true;
            }
            break;
        case RowKind::Button:
            applyButton(r.button);
            break;
        case RowKind::Header: break;
    }
    commit(before);
}

void Menu::drawOptionRow(std::size_t pos, int slot, bool focused, bool hovered) {
    using namespace layout;
    const OptionRow& r = rows_[tabRows_[pos]];
    const float cy = rowCenterY(slot);

    if (r.kind == RowKind::Header) {
        const float px = kSmallPx;
        textLeft(r.label, kLabelX, cy, px, kAmber);
        const float x0 = kLabelX + textWidth(r.label, px, aspect_) + 0.03f;
        rect({x0, cy - 0.0025f}, {kRowX, cy + 0.0025f}, {0.35f, 0.20f, 0.12f, 0.8f});
        return;
    }

    const bool enabled = rowEnabled(r, settings_);
    const bool hot = enabled && (focused || hovered);
    rect({-kRowX, cy - kRowHalfH}, {kRowX, cy + kRowHalfH},
         !enabled ? glm::vec4(0.05f, 0.05f, 0.06f, 0.45f)
                  : (hot ? glm::vec4(0.17f, 0.06f, 0.05f, 0.78f) : glm::vec4(0.08f, 0.08f, 0.10f, 0.55f)));
    rect({-kRowX, cy - kRowHalfH}, {-kRowX + 0.005f / aspect_ * 2.0f, cy + kRowHalfH},
         !enabled ? glm::vec4(0.20f, 0.20f, 0.22f, 0.7f) : (hot ? (focused && keyboardFocus_ ? kAmber : kRed) : glm::vec4(0.30f, 0.06f, 0.05f, 0.7f)));
    const glm::vec4 labelCol = !enabled ? kDim : (hot ? kWhite : glm::vec4(0.80f, 0.80f, 0.83f, 1.0f));
    const glm::vec4 valueCol = !enabled ? kDim : (hot ? kWhite : kGrey);
    if (r.kind != RowKind::Button) textLeftFit(r.label, kLabelX, kLabelMaxX - kLabelX, cy, kTextPx, labelCol);

    switch (r.kind) {
        case RowKind::Slider: {
            const float norm = sliderNorm(r, settings_);
            const bool active = enabled && (hovered || dragging_ == static_cast<int>(pos));
            const float hx = kTrackX0 + (kTrackX1 - kTrackX0) * norm;
            rect({kTrackX0, cy - 0.006f}, {kTrackX1, cy + 0.006f}, {0.20f, 0.20f, 0.24f, 1.0f});
            rect({kTrackX0, cy - 0.006f}, {hx, cy + 0.006f}, !enabled ? kDim : (active ? glm::vec4(1.0f, 0.22f, 0.12f, 1.0f) : kRed));
            const float hw = 0.009f / aspect_;
            rect({hx - hw, cy - 0.028f}, {hx + hw, cy + 0.028f}, active ? kWhite : kGrey);
            textRightFit(valueText(r, settings_), kValueRight, kValueRight - kTrackX1 - 0.04f, cy, kTextPx, valueCol);
            break;
        }
        case RowKind::Toggle: {
            const bool on = toggleValue(r, settings_);
            const glm::vec2 c{kPillX, cy}, half{0.06f, 0.026f};
            rect(c - half, c + half, on ? glm::vec4(0.70f, 0.10f, 0.06f, 1.0f) : glm::vec4(0.18f, 0.18f, 0.22f, 1.0f));
            const float kw = 0.020f / aspect_ * 1.6f;
            const float kx = on ? c.x + half.x - kw - 0.006f : c.x - half.x + 0.006f;
            rect({kx, c.y - half.y + 0.006f}, {kx + kw, c.y + half.y - 0.006f}, kWhite);
            textRightFit(on ? "ON" : "OFF", kValueRight, kValueRight - kPillX - 0.09f, cy, kTextPx, on ? (enabled ? kWhite : kDim) : valueCol);
            break;
        }
        case RowKind::Choice: {
            const int count = static_cast<int>(r.labels.size()), idx = choiceIndex(r, settings_);
            const glm::vec4 arrowOn = enabled ? (hot ? kWhite : kGrey) : kDim, arrowOff{0.22f, 0.22f, 0.25f, 1.0f};
            textCentered("<", kCtlX0 + kArrowW * 0.5f, cy, kTextPx, idx > 0 ? arrowOn : arrowOff);
            textCentered(">", kCtlX1 - kArrowW * 0.5f, cy, kTextPx, idx + 1 < count ? arrowOn : arrowOff);
            textCenteredFit(valueText(r, settings_), (kCtlX0 + kCtlX1) * 0.5f, kCtlX1 - kCtlX0 - 2.0f * kArrowW - 0.02f, cy, kTextPx,
                            enabled ? (hot ? kWhite : kRed) : kDim);
            break;
        }
        case RowKind::Keybind: {
            for (const Slot s : {Slot::Primary, Slot::Secondary}) {
                const float x0 = s == Slot::Primary ? kBindX0 : kBind2X0, x1 = s == Slot::Primary ? kBindX1 : kBind2X1;
                const bool capturing = rebinding_ == static_cast<int>(pos) && rebindSlot_ == s;
                const bool cell = focused && bindCursor_ == s && keyboardFocus_;
                const bool cellHover = hovered && in_.cursor.x >= x0 && in_.cursor.x <= x1;
                const int  code = settings_.keys.slot(static_cast<std::size_t>(r.action), s);
                rect({x0, cy - kRowHalfH + 0.006f}, {x1, cy + kRowHalfH - 0.006f},
                     capturing ? glm::vec4(0.50f, 0.08f, 0.06f, 0.95f)
                               : ((cell || cellHover) ? glm::vec4(0.20f, 0.08f, 0.07f, 0.95f) : glm::vec4(0.04f, 0.04f, 0.05f, 0.7f)));
                if (cell) brackets({x0, cy - kRowHalfH + 0.006f}, {x1, cy + kRowHalfH - 0.006f}, kAmber);
                const std::string name = capturing ? std::string("PRESS A KEY") : (code == 0 ? std::string("-") : keyName(code));
                textCenteredFit(name, (x0 + x1) * 0.5f, x1 - x0 - 0.03f, cy, kSmallPx + 0.0008f,
                                capturing ? kWhite : (code == 0 ? kDim : kRed));
            }
            if (settings_.keys.secondary(r.action) != 0) {
                const bool over = hovered && in_.cursor.x >= kClearX0 && in_.cursor.x <= kClearX1;
                rect({kClearX0, cy - kRowHalfH + 0.006f}, {kClearX1, cy + kRowHalfH - 0.006f},
                     over ? glm::vec4(0.50f, 0.08f, 0.06f, 0.95f) : glm::vec4(0.12f, 0.05f, 0.05f, 0.9f));
                textCentered("X", (kClearX0 + kClearX1) * 0.5f, cy, kSmallPx, over ? kWhite : kGrey);
            }
            break;
        }
        case RowKind::Button:
            // The whole row is the button.
            rect({-kRowX + 0.02f, cy - kRowHalfH + 0.006f}, {kRowX, cy + kRowHalfH - 0.006f},
                 hot ? glm::vec4(0.35f, 0.07f, 0.05f, 0.9f) : glm::vec4(0.12f, 0.05f, 0.05f, 0.7f));
            textCenteredFit(r.label, 0.0f, 2.0f * kRowX - 0.1f, cy, kTextPx, hot ? kWhite : kGrey);
            break;
        case RowKind::Header: break;
    }
}

void Menu::drawScrollbar() {
    using namespace layout;
    if (maxScroll() <= 0) return;
    const float total = static_cast<float>(tabRows_.size()), vis = static_cast<float>(visibleRows());
    const float h = kViewTop - kViewBottom;
    rect({kScrollX0, kViewBottom}, {kScrollX1, kViewTop}, {0.08f, 0.08f, 0.10f, 0.8f});
    const float thumbH = std::max(0.06f, h * vis / total);
    const float t = static_cast<float>(optScroll_) / static_cast<float>(maxScroll());
    const float top = kViewTop - t * (h - thumbH);
    const bool hot = draggingScroll_ || (in_.cursor.x >= kScrollX0 && in_.cursor.x <= kScrollX1 && in_.cursor.y <= kViewTop && in_.cursor.y >= kViewBottom);
    rect({kScrollX0, top - thumbH}, {kScrollX1, top}, hot ? kRed : glm::vec4(0.55f, 0.12f, 0.12f, 0.95f));
}

void Menu::optionsScreen() {
    using namespace layout;
    if (tabRows_.empty()) retab();
    const MenuInput real = in_;
    const bool locked = modal_ != Modal::None;
    if (locked) {
        in_ = MenuInput{};
        in_.cursor = {9.0f, 9.0f};
    }

    // Capturing a binding: the next key, mouse button or wheel notch is the answer; nothing else reacts.
    const bool capturing = rebinding_ >= 0;
    if (capturing) {
        const std::size_t row = tabRows_[static_cast<std::size_t>(rebinding_)];
        hoverDesc_ = std::format("PRESS A KEY, MOUSE BUTTON OR THE WHEEL FOR {}. ESC CANCELS", rows_[row].label);
        if (in_.esc || in_.key == key::Escape) { rebinding_ = -1; }
        else if (in_.key >= 0) finishCapture(in_.key);
        MenuInput quiet;
        quiet.cursor = in_.cursor;
        quiet.dt     = in_.dt;
        in_ = quiet;
    }

    // Title, rule and tabs.
    textLeft("SETTINGS", -kPanelX, kTitleY, 0.026f, kWhite);
    rect({-kPanelX, kRuleY - 0.0025f}, {kPanelX, kRuleY + 0.0025f}, {0.55f, 0.08f, 0.05f, 0.9f});
    {
        const float cell = 2.0f * kPanelX / static_cast<float>(kTabCount);
        // One text size for every tab: the largest at which the longest label still fits its tab.
        float tabPx = 0.0095f;
        for (int i = 0; i < kTabCount; ++i) tabPx = fitPx(tabLabel(static_cast<Tab>(i)), tabPx, cell - 0.04f, aspect_);
        tabPx_ = tabPx;
        for (int i = 0; i < kTabCount; ++i) {
            const Tab t = static_cast<Tab>(i);
            if (tabButton(t, tabLabel(t), -kPanelX + cell * (static_cast<float>(i) + 0.5f), cell * 0.5f - 0.008f)) setTab(t);
        }
    }

    // Panel.
    rect({-kPanelX, kPanelBottom}, {kPanelX, kPanelTop}, {0.03f, 0.03f, 0.04f, 0.72f});
    rect({-kPanelX, kPanelTop - 0.005f}, {kPanelX, kPanelTop}, {0.25f, 0.25f, 0.30f, 0.8f});

    optionsKeyboard();
    const int hoveredSlot = slotAt(in_.cursor.y);
    optionsMouse(hoveredSlot);

    // Rows.
    const int n = static_cast<int>(tabRows_.size());
    for (int slot = 0; slot < visibleRows() && optScroll_ + slot < n; ++slot) {
        const std::size_t pos = static_cast<std::size_t>(optScroll_ + slot);
        const bool hovered = slot == hoveredSlot && std::abs(in_.cursor.x) <= kRowX && !draggingScroll_;
        drawOptionRow(pos, slot, pos == optFocus_, hovered);
    }
    drawScrollbar();

    // Description (or the latest notice) under the panel: the hovered row, else the focused one.
    {
        const std::string notice = optNoticeTicks_ > 0 ? optNotice_ : std::string{};
        std::string text = hoverDesc_;
        if (text.empty() && hoveredSlot >= 0 && optScroll_ + hoveredSlot < n && std::abs(in_.cursor.x) <= kRowX &&
            rows_[tabRows_[static_cast<std::size_t>(optScroll_ + hoveredSlot)]].interactive())
            text = rows_[tabRows_[static_cast<std::size_t>(optScroll_ + hoveredSlot)]].desc;
        if (text.empty() && optFocus_ < tabRows_.size()) text = rows_[tabRows_[optFocus_]].desc;
        const bool isNotice = !notice.empty() && !capturing;
        if (isNotice) text = notice;
        if (!text.empty()) {
            rect({-kRowX, kDescY - kDescHalfH}, {kRowX, kDescY + kDescHalfH}, {0.0f, 0.0f, 0.0f, 0.35f});
            const TextBlock block = layoutDescription(text, aspect_);
            const float px = block.px;
            const std::vector<std::string>& lines = block.lines;
            const float lineH = 7.0f * px + 0.016f;
            const float total = lineH * static_cast<float>(std::min<std::size_t>(lines.size(), 2));
            float y = kDescY + total * 0.5f - lineH * 0.5f;
            for (std::size_t i = 0; i < lines.size() && i < 2; ++i, y -= lineH)
                textLeft(lines[i], -kRowX + 0.04f, y, px, isNotice || capturing ? kAmber : kGrey);
        }
    }

    // Footer.
    if (button("BACK", kButtonY, false, -0.58f, 0.26f)) leaveOptions();
    if (button("RESET THIS TAB", kButtonY, true, 0.0f, 0.26f)) applyButton(ButtonId::ResetTab);
    if (button("RESET ALL", kButtonY, true, 0.58f, 0.26f)) applyButton(ButtonId::ResetAll);

    if (locked || modal_ != Modal::None) {
        // A dialog that opened this very tick must not see the key press or click that opened it.
        MenuInput modalIn = real;
        if (!locked) { modalIn = MenuInput{}; modalIn.cursor = real.cursor; modalIn.dt = 0.0f; }
        drawModal(modalIn);
    }
}

// The two dialogs. They get the real input; the screen under them was drawn with none.
void Menu::drawModal(const MenuInput& real) {
    in_ = real;
    rect({-1.0f, -1.0f}, {1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.55f});
    const glm::vec2 half{0.62f, 0.26f};
    rect({-half.x, -half.y}, {half.x, half.y}, {0.05f, 0.05f, 0.07f, 0.98f});
    brackets({-half.x, -half.y}, {half.x, half.y}, kRed);

    const bool video = modal_ == Modal::VideoConfirm;
    std::string title, body, a, b;
    if (video) {
        title = "KEEP THESE DISPLAY SETTINGS?";
        body  = std::format("REVERTING IN {} S", revert_.wholeSecondsLeft());
        a = "KEEP SETTINGS"; b = "REVERT";
    } else {
        title = "RESET ALL SETTINGS?";
        body  = "EVERY SETTING AND KEY BINDING GOES BACK TO ITS DEFAULT";
        a = "YES, RESET"; b = "NO";
    }
    textCenteredFit(title, 0.0f, 2.0f * half.x - 0.08f, 0.14f, 0.016f, kWhite);
    textCenteredFit(body, 0.0f, 2.0f * half.x - 0.08f, 0.02f, 0.0095f, video ? kAmber : kGrey);
    if (video) textCenteredFit("PRESS ENTER TO KEEP, ESC TO REVERT", 0.0f, 2.0f * half.x - 0.08f, -0.06f, 0.0072f, kDim);

    // Time runs while the dialog is up.
    int pick = -1;   // 0 = first button, 1 = second
    if (video) {
        if (revert_.tick(real.dt) == RevertCountdown::Outcome::Reverted) pick = 1;
    }
    // Buttons.
    const float by = -0.16f, bh = 0.055f, bx = 0.30f, bw = 0.26f;
    for (int i = 0; i < 2; ++i) {
        const float cx = i == 0 ? -bx : bx;
        const bool over = hover({cx, by}, {bw, bh});
        const bool focus = modalChoice_ == i;
        if (over && in_.clicked) pick = i;
        if (over && lastCursor_ != in_.cursor) modalChoice_ = i;
        rect({cx - bw, by - bh}, {cx + bw, by + bh}, (focus || over) ? kHot : glm::vec4(0.09f, 0.09f, 0.11f, 0.95f));
        rect({cx - bw, by - bh}, {cx - bw + 0.006f / aspect_ * 2.0f, by + bh}, (focus || over) ? kAmber : kRed);
        if (focus) brackets({cx - bw, by - bh}, {cx + bw, by + bh}, kAmber);
        textCenteredFit(i == 0 ? a : b, cx, 2.0f * bw - 0.04f, by, 0.0095f, kWhite);
    }
    if (in_.left && !in_.right) modalChoice_ = 0;
    if (in_.right && !in_.left) modalChoice_ = 1;
    if (in_.confirm) pick = modalChoice_;
    if (in_.esc) pick = 1;   // ESC always takes the safe way out: revert / do not reset

    if (pick < 0) return;
    click_ = true;
    if (video) {
        if (pick == 0) {
            (void)revert_.keep();
            modal_ = Modal::None;
            save();
            setOptNotice("DISPLAY SETTINGS KEPT");
        } else {
            (void)revert_.revert();
            const VideoSettings& prev = revert_.previous();
            settings_.video.displayMode = prev.displayMode;
            settings_.video.width       = prev.width;
            settings_.video.height      = prev.height;
            clampSettings(settings_);
            modal_ = Modal::None;
            setOptNotice("REVERTED TO THE PREVIOUS DISPLAY SETTINGS");
        }
    } else {
        modal_ = Modal::None;
        if (pick == 0) {
            const Settings before = settings_;
            settings_ = Settings{};
            clampSettings(settings_);
            commit(before);
            dirty_ = true;
            if (modal_ == Modal::None) setOptNotice("ALL SETTINGS RESET TO DEFAULTS");
        }
    }
}

MenuAction Menu::update(const MenuInput& in, float aspect) {
    rects_.clear();
    click_ = hoverChanged_ = false;
    hotId_ = -1;
    hoverDesc_.clear();

    if (screen_ == Screen::Playing) {
        if (in.esc) {
            screen_ = Screen::Pause;
            return MenuAction::Pause;
        }
        return MenuAction::None;
    }

    in_     = in;
    aspect_ = aspect;
    const bool wasCapturing = rebinding_ >= 0;
    const bool wasModal     = modal_ != Modal::None;

    const float dim = screen_ == Screen::Options ? (back_ == Screen::Main ? 0.55f : 0.82f)
                                                 : (atMainMenu() ? 0.20f : 0.74f);
    rect({-1.0f, -1.0f}, {1.0f, 1.0f}, {0.015f, 0.015f, 0.02f, dim});

    MenuAction act = MenuAction::None;
    if (noticeTicks_ > 0) --noticeTicks_;
    if (optNoticeTicks_ > 0) --optNoticeTicks_;
    switch (screen_) {
        case Screen::Main:
        case Screen::Pause:   act = itemScreen(); break;
        case Screen::Options: optionsScreen(); break;
        case Screen::Playing: break;
    }
    hoverChanged_ = hotId_ != -1 && hotId_ != prevHotId_;
    prevHotId_    = hotId_;
    lastCursor_   = in.cursor;

    // Escape: close options, or resume from pause.
    if (in.esc && act == MenuAction::None && !wasCapturing && !wasModal) {
        if (screen_ == Screen::Options) leaveOptions();
        else if (screen_ == Screen::Pause) { screen_ = Screen::Playing; act = MenuAction::Play; }
    }
    return act;
}

void Menu::draw(std::vector<OverlayRect>& out) const {
    out.insert(out.end(), rects_.begin(), rects_.end());
}

} // namespace carnage::ui
