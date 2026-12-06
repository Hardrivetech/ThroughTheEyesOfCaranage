#pragma once
#include "core/DrawTypes.hpp"
#include "core/InputMap.hpp"
#include "core/VideoSettings.hpp"
#include "ui/Options.hpp"
#include "ui/Settings.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace carnage::ui {

enum class Screen { Main, Pause, Options, Playing };

// What the game must do in response to a menu update.
enum class MenuAction {
    None,
    Play,   // start a new game, or resume: capture the cursor and run the simulation
    Pause,  // opened the pause menu: release the cursor
    Quit,
    MainMenu,  // pause -> main menu: the game must unload the level
    Continue,        // main menu: load the saved game (the menu is closed; call showMain() if the load fails)
    SelectLevel,     // main menu: go to the Kodiak hub (the menu is closed; call showMain() if that fails)
    LoadCheckpoint,  // pause: reload the last checkpoint and resume
    SaveCheckpoint,  // pause: write the save; the pause menu stays open
    RestartLevel,    // pause: restart the current level and resume
};

struct MenuInput {
    glm::vec2 cursor{0.0f};  // NDC
    bool      clicked = false;  // left button went down this tick
    bool      held    = false;  // left button is down
    bool      esc     = false;  // escape went down this tick
    int       key     = -1;     // first binding pressed this tick (a key, mouse button or wheel code, see InputMap.hpp), or -1
    // Keyboard navigation. On the main and pause menus Up/Down/Enter move and choose rows; on the settings screen
    // they move between settings (and Left/Right change the focused one).
    bool      up      = false;  // Up arrow or W
    bool      down    = false;  // Down arrow or S
    bool      confirm = false;  // Enter or Space
    bool      left    = false;  // Left arrow (repeats while held)
    bool      right   = false;  // Right arrow (repeats while held)
    bool      pageUp  = false;
    bool      pageDown = false;
    bool      home    = false;
    bool      end     = false;
    bool      tabNext = false;  // Tab, or E
    bool      tabPrev = false;  // Shift+Tab, or Q
    bool      del     = false;  // Delete: empties the focused secondary binding
    float     scroll  = 0.0f;   // wheel notches this tick, positive = up
    float     dt      = 1.0f / 60.0f;   // seconds since the last update (the display-confirmation countdown)
};

// What the game knows that changes the menus. The game sets it (Menu::setContext); the menu never
// touches the disk.
struct MenuContext {
    bool        canContinue = false;     // a save exists
    std::string continueDetail;          // shown on the Continue button, e.g. the saved level
    bool        canSelectLevel = false;  // the hub is unlocked (the first mission is complete)
};

// One row of a menu screen.
struct MenuItem {
    std::string label;
    std::string detail;            // small text at the right of the button (may be empty)
    MenuAction  action = MenuAction::None;
    bool        opensSettings = false;
    bool        enabled = true;    // a disabled row is drawn dim and cannot be chosen
    bool        danger  = false;

    bool operator==(const MenuItem&) const = default;
};

// The rows of the main menu and of the pause menu, top to bottom.
std::vector<MenuItem> mainMenuItems(const MenuContext& ctx);
std::vector<MenuItem> pauseMenuItems();

// Where row `index` is centred on screen (NDC y) and how big a row is. Shared by drawing,
// mouse hit-testing and the tests, so they cannot disagree.
float itemCenterY(Screen screen, std::size_t index);
inline constexpr float kItemHalfHeight = 0.065f;
inline float itemHalfWidth(float aspect) { return 0.74f / aspect; }

// A dialog over the settings screen.
enum class Modal { None, VideoConfirm, ResetAll };

// Immediate-mode style menu: update() both handles input and rebuilds the
// cached overlay rects, so draw() is a plain append.
class Menu {
public:
    Menu();

    MenuAction update(const MenuInput& in, float aspect);
    void       draw(std::vector<OverlayRect>& out) const;

    // One-shot UI sound requests raised by the last update().
    bool soundClick() const { return click_; }
    bool soundHover() const { return hoverChanged_; }

    bool active() const { return screen_ != Screen::Playing; }
    Screen screen() const { return screen_; }

    void                  setContext(MenuContext ctx) { ctx_ = std::move(ctx); }
    const MenuContext&    context() const { return ctx_; }
    // The rows of the current screen (empty on the settings screen and while playing).
    std::vector<MenuItem> items() const;
    // The row that Enter would choose, or -1 when there are no rows.
    int                   focus() const { return items().empty() ? -1 : static_cast<int>(focus_); }
    // A short message under the pause menu ("CHECKPOINT SAVED"), shown for a couple of seconds.
    void                  notify(std::string text) { notice_ = std::move(text); noticeTicks_ = kNoticeTicks; }
    const std::string&    notice() const { return noticeTicks_ > 0 ? notice_ : kNoNotice; }
    // Level end: drop back to the main menu (the caller resets the game).
    void showMain() { screen_ = Screen::Main; }
    bool atMainMenu() const { return screen_ == Screen::Main || (screen_ == Screen::Options && back_ == Screen::Main); }

    Settings&       settings() { return settings_; }
    const Settings& settings() const { return settings_; }

    // ---- the settings screen ----
    // What the machine supports (GL limits, monitor modes); rebuilds the options table. Call before showing the screen.
    void                          setOptionsContext(OptionsContext ctx);
    const OptionsContext&         optionsContext() const { return optCtx_; }
    const std::vector<OptionRow>& optionRows() const { return rows_; }
    Tab                           tab() const { return tab_; }
    void                          setTab(Tab t);
    bool                          capturing() const { return rebinding_ >= 0; }
    std::size_t                   optionFocus() const { return optFocus_; }       // position within the tab's rows
    int                           optionScroll() const { return optScroll_; }     // first visible row
    std::size_t                   tabRowCount() const { return tabRows_.size(); }
    const std::string&            optionNotice() const { return optNoticeTicks_ > 0 ? optNotice_ : kNoNotice; }
    Modal                         modal() const { return modal_; }
    const RevertCountdown&        displayConfirm() const { return revert_; }
    // Where settings are saved ("" = never; tests use that). Default "carnage_settings.ini" in the working directory.
    void                          setSavePath(std::string path) { savePath_ = std::move(path); }
    // The settings were changed on screen since the last save.
    bool                          dirty() const { return dirty_; }

private:
    static constexpr int         kNoticeTicks = 150;
    inline static const std::string kNoNotice{};

    MenuAction itemScreen();
    MenuAction activate(const MenuItem& item);
    void       drawItem(const MenuItem& item, float cy, bool focused);
    void       brackets(glm::vec2 lo, glm::vec2 hi, glm::vec4 color);
    void       optionsScreen();
    void       drawOptionRow(std::size_t pos, int slot, bool focused, bool hovered);
    void       optionsKeyboard();
    void       optionsMouse(int hoveredSlot);
    void       drawScrollbar();
    void       drawModal(const MenuInput& real);
    // Call after changing settings_: notes that something changed, and starts the display-confirmation
    // countdown when the display mode or resolution did. `before` is the settings from before the change.
    void       commit(const Settings& before);
    void       applyButton(ButtonId id);
    void       beginCapture(std::size_t pos, Slot slot);
    void       finishCapture(int code);
    void       setOptNotice(std::string t) { optNotice_ = std::move(t); optNoticeTicks_ = 240; }
    void       retab();
    void       scrollTo(int first);
    void       focusRow(std::size_t pos);
    void       moveFocus(int dir);
    std::size_t firstInteractive() const;
    bool       rowUsable(std::size_t pos) const;
    int        maxScroll() const;
    void       save();

    bool button(std::string_view label, float cy, bool danger = false, float cx = 0.0f, float halfX = -1.0f);
    bool tabButton(Tab t, std::string_view label, float cx, float halfX);

    void textCentered(std::string_view text, float cx, float cy, float px, glm::vec4 color);
    void textLeft(std::string_view text, float x, float cy, float px, glm::vec4 color);
    void textRight(std::string_view text, float x, float cy, float px, glm::vec4 color);
    // Text that is shrunk to fit `maxWidth` (NDC-x).
    void textLeftFit(std::string_view text, float x, float maxWidth, float cy, float px, glm::vec4 color);
    void textRightFit(std::string_view text, float x, float maxWidth, float cy, float px, glm::vec4 color);
    void textCenteredFit(std::string_view text, float cx, float maxWidth, float cy, float px, glm::vec4 color);
    void rect(glm::vec2 a, glm::vec2 b, glm::vec4 c) { rects_.push_back({a, b, c}); }
    bool hover(glm::vec2 center, glm::vec2 halfNdc) const;
    void leaveOptions();

    Screen    screen_ = Screen::Main;
    Screen    back_   = Screen::Main;
    Tab       tab_    = Tab::Gameplay;
    Settings  settings_;
    MenuContext ctx_;
    std::size_t focus_ = 0;                    // row Enter would choose
    Screen      focusScreen_ = Screen::Playing; // the screen focus_ belongs to
    glm::vec2   lastCursor_{9.0f, 9.0f};        // for noticing that the mouse moved
    std::string notice_;
    int         noticeTicks_ = 0;
    bool      dirty_    = false;
    int       dragging_ = -1;          // row position whose slider is being dragged, or -1
    bool      draggingScroll_ = false;
    std::string savePath_ = "carnage_settings.ini";

    // The options table and the screen's state.
    OptionsContext          optCtx_;
    std::vector<OptionRow>  rows_;
    std::vector<std::size_t> tabRows_;      // indices into rows_ for tab_
    std::size_t             optFocus_ = 0;  // position within tabRows_
    int                     optScroll_ = 0; // first visible position
    int                     rebinding_ = -1;     // position of the keybind row awaiting a press, or -1
    Slot                    rebindSlot_ = Slot::Primary;
    Slot                    bindCursor_ = Slot::Primary;   // which binding of the focused keybind row Enter / Delete act on
    std::string             optNotice_;
    int                     optNoticeTicks_ = 0;
    bool                    keyboardFocus_ = false;
    Modal                   modal_ = Modal::None;
    int                     modalChoice_ = 0;    // focused button of the modal
    RevertCountdown         revert_;

    bool      click_ = false, hoverChanged_ = false;
    int       hotId_ = -1, prevHotId_ = -1;  // hovered widget, for hover ticks
    std::string hoverDesc_;
    MenuInput in_{};
    float     aspect_ = 16.0f / 9.0f;
    float     tabPx_  = 0.0095f;

    std::vector<OverlayRect> rects_;
};

} // namespace carnage::ui
