#include "game/Level.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

using namespace carnage;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

// Every level needs a spawn and some ground; the tests add one so only the prop records are under test.
constexpr const char* kPreamble = "spawn pos=0,0,0\nblock min=-50,-50 max=50,50 top=0\n";

LevelLoad load(const std::string& text) { return parseLevel(std::string(kPreamble) + text); }

std::string issuesOf(const LevelLoad& r) {
    std::string s;
    for (const auto& i : r.issues) s += std::to_string(i.line) + ": " + i.message + "\n";
    return s;
}

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

TEST_CASE("A prop record places a model with a position, yaw, scale and snow share", "[props][level]") {
    const LevelLoad r = load("prop model=barrel_a pos=1,2,3 yaw=90 scale=1.5 snow=0.25\n");
    INFO(issuesOf(r));
    REQUIRE(r.clean());
    REQUIRE(r.level.props.size() == 1);
    const PropSpawn& p = r.level.props[0];
    CHECK(p.model == "barrel_a");
    CHECK(p.pos == glm::vec3(1, 2, 3));
    CHECK(p.yaw == Approx(glm::radians(90.0f)));
    CHECK(p.scale == Approx(1.5f));
    CHECK(p.snow == Approx(0.25f));
    CHECK(r.level.world.blocks().size() == 1);   // only the preamble's ground: no `solid`, no collision
}

TEST_CASE("A prop has defaults: yaw 0, scale 1, full snow", "[props][level]") {
    const LevelLoad r = load("prop model=jerrycan pos=0,0,0\n");
    REQUIRE(r.clean());
    CHECK(r.level.props[0].yaw == 0.0f);
    CHECK(r.level.props[0].scale == 1.0f);
    CHECK(r.level.props[0].snow == 1.0f);
}

TEST_CASE("A solid prop adds a collision-only block you can stand on, with no pillar drawn on it", "[props][level]") {
    const LevelLoad r = load("prop model=road_barrier pos=10,0.5,-20 solid=1.6,0.6,0.8\n");
    REQUIRE(r.clean());
    REQUIRE(r.level.world.blocks().size() == 2);
    const Block& b = r.level.world.blocks()[1];
    CHECK_FALSE(b.visible);
    CHECK(b.decor);
    CHECK(b.door < 0);
    CHECK(b.min.x == Approx(9.2f));
    CHECK(b.max.x == Approx(10.8f));
    CHECK(b.min.y == Approx(-20.3f));     // the block's 2D y is world Z
    CHECK(b.max.y == Approx(-19.7f));
    CHECK(b.base == Approx(0.5f));
    CHECK(b.topHeight() == Approx(1.3f));   // standing at y 0.5, 0.8 tall

    // it really blocks: a ray along X at chest height hits it, and the top is standable
    const auto hit = r.level.world.raycast({0.0f, 1.0f, -20.0f}, {1.0f, 0.0f, 0.0f}, 50.0f);
    REQUIRE(hit.has_value());
    CHECK(hit->t == Approx(9.2f).margin(0.01f));
    const auto g = r.level.world.ground({10.0f, -20.0f}, 5.0f);
    REQUIRE(g.has_value());
    CHECK(g->height == Approx(1.3f));
}

TEST_CASE("Bad prop records are reported and skipped, the rest of the level loads", "[props][level]") {
    const LevelLoad r = load(
        "prop pos=0,0,0\n"                                  // no model
        "prop model=Bad_Name pos=0,0,0\n"                   // capitals
        "prop model=../x pos=0,0,0\n"                       // a path
        "prop model=barrel_a\n"                             // no pos
        "prop model=barrel_a pos=0,0,0 scale=0\n"
        "prop model=barrel_a pos=0,0,0 scale=99\n"
        "prop model=barrel_a pos=0,0,0 snow=2\n"
        "prop model=barrel_a pos=0,0,0 solid=1,2\n"         // two numbers
        "prop model=barrel_a pos=0,0,0 solid=1,0,2\n"       // a zero size
        "prop model=barrel_a pos=0,0,0 solid=1,1,500\n"     // absurd
        "prop model=barrel_a pos=0,0,0 colour=red\n"        // unknown key
        "prop model=barrel_a pos=0,0,nan\n"
        "prop model=barrel_a pos=1,1,1\n");                 // the one good line
    INFO(issuesOf(r));
    CHECK(r.issues.size() == 12);   // one per bad line, and nothing else
    REQUIRE(r.level.props.size() == 1);
    CHECK(r.level.props[0].pos == glm::vec3(1, 1, 1));
    CHECK(r.level.world.blocks().size() == 1);              // none of the bad solids leaked a block (only the ground)
}

TEST_CASE("Props in an included piece are moved and turned with it", "[props][level][include]") {
    const IncludeReader reader = [](std::string_view path) -> std::optional<std::string> {
        if (path == "levels/pois/yard.lvl") return std::string("prop model=barrel_a pos=4,0,0 yaw=0 solid=1,1,1\n");
        return std::nullopt;
    };
    const LevelLoad r = parseLevel(std::string(kPreamble) + "include path=levels/pois/yard.lvl offset=100,0,50 yaw=90\n", reader);
    INFO(issuesOf(r));
    REQUIRE(r.clean());
    REQUIRE(r.level.props.size() == 1);
    // A quarter turn takes (4,0,0) to (0,0,-4) or (0,0,4) depending on the engine's convention; the offset is added after.
    const PropSpawn& p = r.level.props[0];
    CHECK(p.pos.x == Approx(100.0f).margin(1e-4f));
    CHECK(std::abs(p.pos.z - 50.0f) == Approx(4.0f).margin(1e-4f));
    CHECK(p.yaw == Approx(glm::radians(90.0f)));            // the model turns with the piece
    REQUIRE(r.level.world.blocks().size() == 2);
    const Block& b = r.level.world.blocks()[1];
    CHECK(b.decor);                                         // the collision block keeps its flag through the include
    CHECK(b.min.x == Approx(99.5f).margin(1e-4f));
}

// ---- the shipped levels -----------------------------------------------------------------------------

TEST_CASE("Every model a shipped level places exists on disk", "[props][assets]") {
    const fs::path assets = fs::path(CARNAGE_ASSET_DIR);
    std::set<std::string> missing;
    int placed = 0;
    for (const auto& e : fs::recursive_directory_iterator(assets / "levels")) {
        if (e.path().extension() != ".lvl") continue;
        std::istringstream in(readFile(e.path()));
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind("prop ", 0) != 0) continue;
            const auto at = line.find("model=");
            REQUIRE(at != std::string::npos);
            const auto end = line.find_first_of(" \t#", at);
            const std::string name = line.substr(at + 6, end == std::string::npos ? std::string::npos : end - (at + 6));
            ++placed;
            if (!fs::exists(assets / "models" / name / (name + ".gltf"))) missing.insert(e.path().filename().string() + ": " + name);
        }
    }
    for (const std::string& m : missing) FAIL_CHECK("missing model " << m);
    CHECK(missing.empty());
    (void)placed;
}

TEST_CASE("Shipped levels with props load without a single issue", "[props][assets]") {
    for (const char* id : {"kodiak_hub", "kodiak_island", "kodiak_whiteout", "level01_escape", "kodiak_range"}) {
        INFO(id);
        const LevelLoad r = loadLevelFile(levelPath(CARNAGE_ASSET_DIR, id));
        CHECK(r.clean());
    }
}
