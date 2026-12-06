#pragma once
// Headless-play helpers shared by the mission tests (island, whiteout): a walkability search over the real World
// queries, a scratch folder for saves, and what main.cpp does with the trigger events that matter to a mission.
#include "game/Enemy.hpp"
#include "game/SessionFlow.hpp"
#include "game/Triggers.hpp"
#include "game/World.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <queue>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace carnage::test {

// Whether a player on foot can walk from `from` to `to`. A greedy grid search over the real World queries: 1 m
// cells, steps up to a vault, a wall in the way of a move counts (the midpoint is tested too). The search stays
// inside the disc (`centre`, `radius`), so an unreachable target gives up in a bounded number of cells.
inline bool canWalk(const World& w, glm::vec3 from, glm::vec3 to, glm::vec2 centre, float radius) {
    constexpr float kClimb = 1.2f, kDrop = 3.0f;
    struct Cell { int x, z; float y; };
    const auto key = [](int x, int z) { return (static_cast<std::int64_t>(x) << 32) ^ static_cast<std::uint32_t>(z); };
    const auto cellOf = [](float v) { return static_cast<int>(std::lround(v)); };
    const auto g0 = w.ground({from.x, from.z}, from.y + 0.5f);
    if (!g0) return false;
    const int tx = cellOf(to.x), tz = cellOf(to.z);
    using Item = std::pair<float, Cell>;
    const auto worse = [](const Item& a, const Item& b) { return a.first > b.first; };
    std::priority_queue<Item, std::vector<Item>, decltype(worse)> open(worse);
    std::unordered_set<std::int64_t> seen;
    const Cell start{cellOf(from.x), cellOf(from.z), g0->height};
    seen.insert(key(start.x, start.z));
    open.push({0.0f, start});
    while (!open.empty()) {
        const Cell c = open.top().second;
        open.pop();
        if (std::abs(c.x - tx) <= 1 && std::abs(c.z - tz) <= 1) return true;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dz) continue;
                const int nx = c.x + dx, nz = c.z + dz;
                const glm::vec2 p{static_cast<float>(nx), static_cast<float>(nz)};
                if (glm::length(p - centre) > radius || !seen.insert(key(nx, nz)).second) continue;
                const auto g = w.ground(p, c.y + kClimb);
                if (!g || g->height < c.y - kDrop || g->height < -1.0f) continue;
                glm::vec2 q = p, vel{0.0f};
                if (w.resolveWalls(q, g->height, 0.4f, kClimb, vel) && glm::length(q - p) > 0.05f) continue;
                const glm::vec2 mid = (glm::vec2(static_cast<float>(c.x), static_cast<float>(c.z)) + p) * 0.5f;
                glm::vec2 m = mid, v2{0.0f};
                if (w.resolveWalls(m, std::max(g->height, c.y), 0.4f, kClimb, v2) && glm::length(m - mid) > 0.05f) continue;
                open.push({std::hypot(static_cast<float>(nx - tx), static_cast<float>(nz - tz)), Cell{nx, nz, g->height}});
            }
    }
    return false;
}

// A temp folder that is wiped before and after the test.
struct Scratch {
    std::filesystem::path path;
    explicit Scratch(const std::string& name) {
        path = std::filesystem::temp_directory_path() / ("carnage_test_" + name);
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    ~Scratch() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

// What main.cpp does with trigger events that matter to the mission, so a session can be played headless.
inline void pump(GameSession& s) {
    for (const TriggerEvent& e : s.triggers.update(s.player.position(), [&](int sec) { return s.enemies.aliveInSector(s.combat, sec); })) {
        if (e.action == TriggerAction::OpenDoor) s.world().setDoorOpen(e.param, true);
        if (e.action == TriggerAction::Complete) s.markComplete();
    }
}

inline void killSector(GameSession& s, int sector) {
    for (const Enemy& e : s.enemies.enemies())
        if (e.sector == sector) s.combat.targetAt(e.target)->hp = 0.0f;
}

// Whether a helicopter can set down at `landing`: within `radius` metres (the rotor disc) nothing stands taller than
// 0.35 m above the landing height (no wall, roof, lamp or crate), and the ground is flat to within 0.35 m. Returns a
// sentence about the first problem found, or an empty string.
inline std::string pickupObstruction(const World& w, glm::vec3 landing, float radius = 6.0f) {
    for (const Block& b : w.blocks()) {
        if (!b.enabled) continue;
        const float cx = std::clamp(landing.x, b.min.x, b.max.x), cz = std::clamp(landing.z, b.min.y, b.max.y);
        if (std::hypot(cx - landing.x, cz - landing.z) > radius) continue;   // does not reach the disc
        if (b.topHeight() > landing.y + 0.35f && b.base < landing.y + 12.0f)
            return "a block (x " + std::to_string(b.min.x) + ".." + std::to_string(b.max.x) + ", z " + std::to_string(b.min.y) + ".." +
                   std::to_string(b.max.y) + ", top " + std::to_string(b.topHeight()) + ") stands in the landing zone";
    }
    for (float dz = -radius; dz <= radius; dz += 1.0f)
        for (float dx = -radius; dx <= radius; dx += 1.0f) {
            if (std::hypot(dx, dz) > radius) continue;
            const auto g = w.ground({landing.x + dx, landing.z + dz}, landing.y + 3.0f);
            if (!g) return "no ground at an offset of " + std::to_string(dx) + ", " + std::to_string(dz);
            if (std::abs(g->height - landing.y) > 0.35f) return "the ground is not flat at an offset of " + std::to_string(dx) + ", " + std::to_string(dz);
        }
    return {};
}

} // namespace carnage::test
