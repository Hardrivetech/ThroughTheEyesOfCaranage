#pragma once
#include "core/DrawTypes.hpp"
#include "core/HudSettings.hpp"
#include "game/Effects.hpp"
#include "game/HudState.hpp"
#include "game/Weapon.hpp"

#include <glm/glm.hpp>

#include <span>
#include <string_view>
#include <vector>

namespace carnage {

// Builds screen-space overlay rectangles: crosshair, hit markers, projected
// impact flashes, muzzle tint, ammo pips and the reload bar.
class Hud {
public:
    void hitMarker(bool kill) { hit_ = 1.0f; kill_ = kill; }
    void update(float dt) { hit_ = hit_ > dt * 5.0f ? hit_ - dt * 5.0f : 0.0f; }

    // `left` is the off-hand weapon (null when empty or holding an item). `onFoot` false (driving)
    // leaves out the crosshair, the muzzle tint and the ammo pips; hit markers and impact flashes stay.
    // `opt` is the player's HUD settings: crosshair style, size, colour and opacity, hit markers on or off, and the
    // HUD scale (the ammo pips and reload bar grow about their screen corner; the crosshair has its own size).
    void build(const Weapon& weapon, const Weapon* left, const Effects& fx,
               const glm::mat4& viewProj, float aspect, std::vector<OverlayRect>& out, bool onFoot = true,
               const HudOptions& opt = {}) const;

    // The accent colours every HUD element is drawn with (see paletteFor()). Default: the original red and amber.
    static void setPalette(const HudPalette& p);

    // "PRESS [E] GRAB" style prompt, lower-centre.
    static void prompt(std::string_view key, std::string_view verb, float aspect,
                       std::vector<OverlayRect>& out);

    // Health/armor bars (bottom centre), red damage vignette and the death
    // fade. `damage01` is the recent-hit intensity, `fade` the death fade.
    // `scale` resizes the bars about the bottom edge of the screen (the HUD scale setting); the vignette and the
    // fade always cover the screen.
    static void vitals(float health01, float armor01, float damage01, float fade,
                       bool dead, float aspect, std::vector<OverlayRect>& out, float scale = 1.0f);

    // Horizontal speed gauge above the health bars: fills towards sprint, with ticks at sprint,
    // wall-run and the speed-line threshold, and turns crimson in the overdrive tier.
    static void momentum(const MomentumGauge& g, float aspect, std::vector<OverlayRect>& out);

    // "[F] SEIZE" while a staggered enemy is in reach; while holding one as a shield, its
    // integrity bar and the "[F] THROW" prompt. `key` is the player's bound grab/throw key.
    static void seize(const SeizeHud& s, std::string_view key, float aspect, std::vector<OverlayRect>& out);

    // "[E] ENTER SNOWCAT" when a vehicle is in reach; while driving, the speed and boost bars and
    // "[E] EXIT". `key` is the player's bound grab/interact key.
    static void vehicle(const VehicleHud& v, std::string_view key, float aspect, std::vector<OverlayRect>& out);

    // A compass strip at the top of the screen with a marker where the objective lies and its distance in
    // metres below. Straight ahead is the middle; up to 90 degrees either way it slides along the strip; further
    // round (or behind) it stays at the edge with an arrow showing which way to turn. Draws nothing unless
    // `m.visible`. Pure drawing: the numbers come from objectiveMarker() (HudState.hpp).
    static void objectiveMarker(const ObjectiveMarker& m, float aspect, std::vector<OverlayRect>& out);

    // What a mission gate says when looked at: its level and, when that level is in the progress list, [CLEARED].
    static void gate(std::string_view levelLabel, bool cleared, float aspect, std::vector<OverlayRect>& out);

    // Fading crimson arcs around the crosshair, one per recent attacker direction.
    static void damageArcs(std::span<const DamageArc> arcs, float aspect, std::vector<OverlayRect>& out);

    // Corner brackets around the crosshair that pulse with the heartbeat below 25 HP.
    static void crosshairWarning(const CrosshairWarning& w, float aspect, std::vector<OverlayRect>& out);

    // Objective line, top centre.
    static void objective(std::string_view text, float aspect, std::vector<OverlayRect>& out);

    // Tutorial hint, upper centre, on a dim backing strip. `alpha` is 0..1.
    static void tutorial(std::string_view text, float alpha, float aspect,
                         std::vector<OverlayRect>& out);

private:
    static void drawAmmo(const Weapon& w, float side, float aspect, std::vector<OverlayRect>& out);
    float hit_  = 0.0f;
    bool  kill_ = false;
};

} // namespace carnage
