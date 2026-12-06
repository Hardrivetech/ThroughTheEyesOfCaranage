#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "game/Enemy.hpp"
#include "game/Level.hpp"
#include "test_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace carnage;
using namespace carnage::test;
using Catch::Approx;

namespace {

constexpr float kPi = 3.14159265358979f;

// A flat world, its Combat and the Enemies, with helpers to place enemies and step time.
struct Arena {
    World   world = floorWorld();
    Combat  combat{world};
    Enemies enemies;

    explicit Arena(const ActivationConfig& a = {}) { enemies.setActivation(a); }
    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;

    std::size_t add(glm::vec3 feet, EnemyType type, int sector = -1) {
        enemies.add(combat, feet, type, sector);
        return enemies.enemies().size() - 1;
    }
    void tick(glm::vec3 player, int n = 1) {
        for (int i = 0; i < n; ++i) {
            combat.update(kDt);
            enemies.tick(kDt, combat, world, player, 1.7f);
            combat.clearEvents();
        }
    }
    const Enemy& at(std::size_t i) const { return enemies.enemies()[i]; }
    Target&      target(std::size_t i) { return *combat.targetAt(at(i).target); }
};

bool finite(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

const std::string kBase = "level name=t\nspawn pos=0,0,0\nblock min=-5,-5 max=5,5 top=0\n";

} // namespace

// ---------------------------------------------------------------------------
// Config: Heavy is heavier, and Melee / Ranged did not move
// ---------------------------------------------------------------------------

TEST_CASE("The Heavy is tougher, slower and harder to stagger than a Ranged enemy", "[enemy][heavy][config]") {
    const EnemyConfig c;
    const Target      grunt = Target::dummy({0.0f, 0.0f, 0.0f});
    CHECK(c.heavy.hp > grunt.maxHp * 2.0f);                         // far more hit points
    CHECK(c.heavy.chaseSpeed < c.chaseSpeed);                       // slower on foot
    CHECK(c.heavy.patrolSpeed < c.patrolSpeed);
    CHECK(c.heavy.staggerTime > c.staggerTime);                     // a longer window to grab it once it is down
    CHECK(c.heavy.staggerHpFraction < c.staggerHpFraction);         // needs to be hurt much more first ...
    CHECK(c.heavy.staggerDamage > c.staggerDamage);                 // ... or hit much harder
    CHECK(c.heavy.turnRate > 0.0f);
    CHECK(c.heavy.turnRate < kPi);                                  // slower than a half turn a second
    CHECK(c.heavy.radius >= c.radius);
    CHECK(c.heavy.half.y > grunt.half.y);                           // and a bigger body

    // Every value is usable: no zero or negative divisor hiding in the table.
    CHECK(c.heavy.hp > 0.0f);
    CHECK(c.heavy.chaseSpeed > 0.0f);
    CHECK(c.heavy.staggerTime > 0.0f);
    CHECK(c.heavy.staggerHpFraction > 0.0f);
    CHECK(c.heavy.staggerHpFraction < 1.0f);
}

TEST_CASE("Melee and Ranged tuning is exactly as it was before the Heavy was added", "[enemy][heavy][config]") {
    const EnemyConfig c;
    CHECK(c.sightRange == 18.0f);
    CHECK(c.attackRange == 1.7f);
    CHECK(c.chaseSpeed == 4.2f);
    CHECK(c.patrolSpeed == 1.6f);
    CHECK(c.accel == 14.0f);
    CHECK(c.attackWindup == 0.45f);
    CHECK(c.attackRecover == 0.80f);
    CHECK(c.radius == 0.45f);
    CHECK(c.meleeDamage == 12.0f);
    CHECK(c.rangedRange == 14.0f);
    CHECK(c.fireInterval == 1.1f);
    CHECK(c.rangedWindup == 0.35f);
    CHECK(c.rangedDamage == 8.0f);
    CHECK(c.spread == 0.07f);
    CHECK(c.staggerTime == 2.5f);
    CHECK(c.staggerHpFraction == 0.6f);
    CHECK(c.staggerDamage == 30.0f);
    const Target grunt = Target::dummy({0.0f, 0.0f, 0.0f});
    CHECK(grunt.maxHp == 100.0f);

    // The shared reach / windup / cooldown helpers give the old answers for the old types.
    Enemy melee, ranged, heavy;
    ranged.type = EnemyType::Ranged;
    heavy.type  = EnemyType::Heavy;
    CHECK(attackReach(melee, c) == c.attackRange);
    CHECK(attackReach(ranged, c) == c.rangedRange);
    CHECK(attackWindup(melee, c) == c.attackWindup);
    CHECK(attackWindup(ranged, c) == c.rangedWindup);
    CHECK(attackCooldown(melee, c) == c.attackRecover);
    CHECK(attackCooldown(ranged, c) == c.fireInterval);
    // The Heavy shoots like a Ranged enemy.
    CHECK(attackReach(heavy, c) == c.rangedRange);
    CHECK(attackWindup(heavy, c) == c.rangedWindup);
    CHECK(attackCooldown(heavy, c) == c.fireInterval);
    CHECK(isRanged(EnemyType::Heavy));
    CHECK(isRanged(EnemyType::Ranged));
    CHECK_FALSE(isRanged(EnemyType::Melee));
}

TEST_CASE("A Heavy is added with its own hit points and a bigger body; the others are untouched", "[enemy][heavy]") {
    Arena a;
    const std::size_t g = a.add({0.0f, 0.0f, 0.0f}, EnemyType::Ranged);
    const std::size_t h = a.add({10.0f, 0.0f, 0.0f}, EnemyType::Heavy, 3);
    const EnemyConfig c;
    CHECK(a.target(g).maxHp == 100.0f);
    CHECK(a.target(g).half == Target::dummy({0.0f, 0.0f, 0.0f}).half);
    CHECK(a.target(h).maxHp == Approx(c.heavy.hp));
    CHECK(a.target(h).hp == Approx(c.heavy.hp));
    CHECK(a.target(h).half == c.heavy.half);
    CHECK(a.target(h).center.y == Approx(c.heavy.half.y));          // its feet are on the floor
    CHECK(a.target(h).prevCenter == a.target(h).center);
    CHECK(a.at(h).type == EnemyType::Heavy);
    CHECK_FALSE(a.target(h).respawns);                              // an objective enemy never respawns
    CHECK(std::string(name(EnemyType::Heavy)) == "heavy");
}

// ---------------------------------------------------------------------------
// Stagger: harder to reach for a Heavy
// ---------------------------------------------------------------------------

TEST_CASE("wantsStagger keeps the old rule for Melee and Ranged and asks more of a Heavy", "[enemy][heavy][stagger]") {
    const EnemyConfig c;
    for (const EnemyType t : {EnemyType::Melee, EnemyType::Ranged}) {
        CHECK_FALSE(wantsStagger(t, 100.0f, 100.0f, 29.9f, c));    // the old rule: hp <= 60% or a blow of 30
        CHECK(wantsStagger(t, 100.0f, 100.0f, 30.0f, c));
        CHECK(wantsStagger(t, 60.0f, 100.0f, 1.0f, c));
        CHECK_FALSE(wantsStagger(t, 60.5f, 100.0f, 1.0f, c));
    }
    const float maxHp = c.heavy.hp;
    CHECK_FALSE(wantsStagger(EnemyType::Heavy, maxHp, maxHp, 30.0f, c));     // a blow that staggers a grunt does not
    CHECK_FALSE(wantsStagger(EnemyType::Heavy, 0.6f * maxHp, maxHp, 5.0f, c));   // nor does being at 60%
    CHECK(wantsStagger(EnemyType::Heavy, maxHp, maxHp, c.heavy.staggerDamage, c));
    CHECK(wantsStagger(EnemyType::Heavy, c.heavy.staggerHpFraction * maxHp, maxHp, 1.0f, c));
    CHECK_FALSE(wantsStagger(EnemyType::Heavy, c.heavy.staggerHpFraction * maxHp + 1.0f, maxHp, 1.0f, c));
}

TEST_CASE("wantsStagger never answers yes for a dead or broken target, and never produces NaN trouble", "[enemy][heavy][stagger]") {
    const EnemyConfig c;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    for (const EnemyType t : {EnemyType::Melee, EnemyType::Ranged, EnemyType::Heavy}) {
        INFO(name(t));
        CHECK_FALSE(wantsStagger(t, 0.0f, 100.0f, 1000.0f, c));     // already dead
        CHECK_FALSE(wantsStagger(t, -5.0f, 100.0f, 1000.0f, c));
        CHECK_FALSE(wantsStagger(t, 50.0f, 0.0f, 1000.0f, c));      // zero max hp
        CHECK_FALSE(wantsStagger(t, 50.0f, -1.0f, 1000.0f, c));
        CHECK_FALSE(wantsStagger(t, nan, 100.0f, 1000.0f, c));
        CHECK_FALSE(wantsStagger(t, 50.0f, nan, 1000.0f, c));
        CHECK_FALSE(wantsStagger(t, 90.0f, 100.0f, nan, c));         // a NaN blow is simply not big enough
        CHECK(wantsStagger(t, 1e-9f, 100.0f, 0.0f, c));              // the tiniest bit of life left, hp <= fraction
        CHECK(wantsStagger(t, 50.0f, 100.0f, inf, c));               // an infinite blow is a big blow
    }
}

TEST_CASE("staggerOnHit staggers a Ranged enemy at a blow that a Heavy shrugs off", "[enemy][heavy][stagger]") {
    Arena a;
    const std::size_t r = a.add({-3.0f, 0.0f, 0.0f}, EnemyType::Ranged);
    const std::size_t h = a.add({3.0f, 0.0f, 0.0f}, EnemyType::Heavy);
    const EnemyConfig c;
    CHECK_FALSE(a.enemies.staggerOnHit(a.combat, a.at(h).target, 35.0f));
    CHECK(a.at(h).state != AiState::Seized);
    CHECK(a.enemies.staggerOnHit(a.combat, a.at(r).target, 35.0f));
    CHECK(a.at(r).state == AiState::Seized);
    CHECK(a.at(r).seizeTimer == Approx(c.staggerTime));

    CHECK(a.enemies.staggerOnHit(a.combat, a.at(h).target, c.heavy.staggerDamage));
    CHECK(a.at(h).state == AiState::Seized);
    CHECK(a.at(h).sub == SeizeSub::Staggered);
    CHECK(a.at(h).seizeTimer == Approx(c.heavy.staggerTime));       // and it stays down longer
    CHECK(a.at(h).seizeTimer > a.at(r).seizeTimer);

    // Already seized: no second stagger. A target that is not an enemy: no stagger either.
    CHECK_FALSE(a.enemies.staggerOnHit(a.combat, a.at(h).target, 1000.0f));
    CHECK_FALSE(a.enemies.staggerOnHit(a.combat, 9999, 1000.0f));
}

TEST_CASE("A worn-down Heavy staggers on an ordinary blow", "[enemy][heavy][stagger]") {
    Arena a;
    const std::size_t h = a.add({3.0f, 0.0f, 0.0f}, EnemyType::Heavy);
    const EnemyConfig c;
    a.target(h).hp = c.heavy.hp * c.heavy.staggerHpFraction + 5.0f;
    CHECK_FALSE(a.enemies.staggerOnHit(a.combat, a.at(h).target, 12.0f));
    a.target(h).hp = c.heavy.hp * c.heavy.staggerHpFraction;
    CHECK(a.enemies.staggerOnHit(a.combat, a.at(h).target, 12.0f));
}

// ---------------------------------------------------------------------------
// Behaviour: slow turning, ranged attacks, seizing, the shield, limits, sleeping
// ---------------------------------------------------------------------------

TEST_CASE("A Heavy swings round no faster than its turn rate; a Ranged enemy snaps to face you", "[enemy][heavy][turn]") {
    const glm::vec3 player{0.0f, 0.0f, -3.0f};   // inside hearing range, behind a enemy that faces +Z
    const EnemyConfig c;

    Arena a;
    const std::size_t h = a.add({0.0f, 0.0f, 0.0f}, EnemyType::Heavy);
    float prev = a.at(h).yaw;
    float most = 0.0f;
    for (int i = 0; i < 400; ++i) {
        a.tick(player);
        most = std::max(most, std::abs(a.at(h).yaw - prev));
        prev = a.at(h).yaw;
    }
    CHECK(most <= c.heavy.turnRate * kDt + 1e-4f);
    CHECK(most > 0.0f);                                              // it does turn
    CHECK(std::abs(std::abs(a.at(h).yaw) - kPi) < 0.05f);            // and gets there in the end

    Arena b;
    const std::size_t r = b.add({0.0f, 0.0f, 0.0f}, EnemyType::Ranged);
    b.tick(player, 5);
    CHECK(std::abs(std::abs(b.at(r).yaw) - kPi) < 0.05f);            // already facing it after five ticks

    // After one second the Heavy has turned no more than turnRate radians.
    Arena d;
    const std::size_t h2 = d.add({0.0f, 0.0f, 0.0f}, EnemyType::Heavy);
    d.tick(player, 60);
    CHECK(std::abs(d.at(h2).yaw) <= c.heavy.turnRate * 1.0f + 1e-3f);
}

TEST_CASE("turnToward turns the short way round, never overshoots and is NaN-safe", "[enemy][heavy][turn]") {
    CHECK(turnToward(0.0f, 1.0f, 0.1f) == Approx(0.1f));
    CHECK(turnToward(0.0f, -1.0f, 0.1f) == Approx(-0.1f));
    CHECK(turnToward(0.0f, 0.05f, 0.1f) == Approx(0.05f));                         // arrives, does not overshoot
    CHECK(turnToward(3.0f, -3.0f, 0.1f) == Approx(3.1f));                          // 3 -> -3 is 0.28 rad through pi, not 6
    CHECK(turnToward(-3.0f, 3.0f, 0.1f) == Approx(-3.1f));
    CHECK(std::abs(turnToward(0.0f, 100.0f, 0.1f)) <= 0.1f + 1e-5f);
    CHECK(turnToward(1.0f, 2.0f, 0.0f) == 1.0f);
    CHECK(turnToward(1.0f, 2.0f, -1.0f) == 1.0f);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(turnToward(1.0f, nan, 0.1f) == 1.0f);
    CHECK(turnToward(1.0f, 2.0f, nan) == 1.0f);
    CHECK_FALSE(std::isfinite(turnToward(nan, 2.0f, 0.1f)));                        // garbage in is returned, not hidden or crashed
}

TEST_CASE("A Heavy attacks with the ranged hitscan from its range", "[enemy][heavy][attack]") {
    Arena a;
    const EnemyConfig c;
    a.add({0.0f, 0.0f, -10.0f}, EnemyType::Heavy);                   // faces +Z, the player is at +Z
    const glm::vec3 player{0.0f, 0.0f, 0.0f};
    int shots = 0;
    float hit = 0.0f;
    for (int i = 0; i < 60 * 12; ++i) {
        a.tick(player);
        for (const EnemyAttack& e : a.enemies.attacks()) {
            ++shots;
            CHECK(e.ranged);
            CHECK(finite(e.from));
            CHECK(finite(e.to));
            hit += e.damage;
            CHECK((e.damage == 0.0f || e.damage == Approx(c.rangedDamage)));
        }
    }
    CHECK(shots >= 5);                                                // windup 0.35 s + 1.1 s between shots
    CHECK(shots <= 12);
    CHECK(hit > 0.0f);                                                // some of them find the player
    // It stands and shoots rather than closing in: it stays near where it was inside range.
    CHECK(a.at(0).pos.z < -9.0f);
}

TEST_CASE("A staggered Heavy can be seized, and only a staggered one", "[enemy][heavy][seize]") {
    Arena a;
    const std::size_t h = a.add({0.0f, 0.0f, -1.5f}, EnemyType::Heavy);
    const glm::vec3 eye{0.0f, 1.6f, 0.0f}, fwd{0.0f, 0.0f, -1.0f};
    a.tick({0.0f, 0.0f, 0.0f});

    CHECK(a.enemies.findStaggered(eye, fwd) == -1);                  // standing: nothing to seize
    a.enemies.grab(static_cast<int>(h));
    CHECK(a.enemies.heldIndex() == -1);

    REQUIRE(a.enemies.stagger(a.at(h).target));
    CHECK(a.enemies.findStaggered(eye, fwd) == static_cast<int>(h));
    a.enemies.grab(static_cast<int>(h));
    CHECK(a.enemies.heldIndex() == static_cast<int>(h));
    CHECK(a.at(h).sub == SeizeSub::Held);
    a.enemies.setCarryPoint({0.0f, 0.0f, -1.2f});
    a.tick({0.0f, 0.0f, 0.0f});
    CHECK(a.target(h).held);                                         // the player's attacks ignore the shield

    a.enemies.throwHeld({0.0f, 4.0f, -10.0f});
    CHECK(a.at(h).sub == SeizeSub::Thrown);
    CHECK(a.enemies.heldIndex() == -1);
}

TEST_CASE("A Heavy shield soaks up several times the fire a Ranged one does", "[enemy][heavy][seize][shield]") {
    // A Ranged shooter 12 m away fires at the player, who holds the enemy `held` as a shield 1.5 m ahead.
    const auto run = [](EnemyType held) {
        Arena a;
        a.add({0.0f, 0.0f, -12.0f}, EnemyType::Ranged);
        const std::size_t s = a.add({0.0f, 0.0f, -30.0f}, held);
        const glm::vec3 player{0.0f, 0.0f, 0.0f};
        REQUIRE(a.enemies.stagger(a.at(s).target));
        a.enemies.grab(static_cast<int>(s));
        REQUIRE(a.enemies.heldIndex() == static_cast<int>(s));
        int absorbed = 0;
        for (int i = 0; i < 60 * 240 && a.target(s).alive(); ++i) {
            a.enemies.setCarryPoint({0.0f, 0.0f, -1.5f});
            a.tick(player);
            for (const EnemyAttack& e : a.enemies.attacks()) {
                if (e.shielded) { ++absorbed; CHECK(e.damage == 0.0f); }
            }
            CHECK(std::isfinite(a.target(s).hp));
        }
        CHECK_FALSE(a.target(s).alive());                            // it does give out in the end
        CHECK(a.enemies.heldIndex() == -1);                          // and the grip is released
        return absorbed;
    };
    const int ranged = run(EnemyType::Ranged);
    const int heavy  = run(EnemyType::Heavy);
    CHECK(ranged >= 8);
    CHECK(heavy >= 2 * ranged);                                      // 320 hit points against 100
}

TEST_CASE("A Heavy at the limits of its hit points and stagger timer never produces NaN", "[enemy][heavy][limits]") {
    const EnemyConfig c;
    for (const float hp : {1e-6f, 1.0f, c.heavy.hp * c.heavy.staggerHpFraction, c.heavy.hp - 1e-3f, c.heavy.hp}) {
        INFO("hp " << hp);
        Arena a;
        const std::size_t h = a.add({0.0f, 0.0f, -2.0f}, EnemyType::Heavy);
        a.target(h).hp = hp;
        const glm::vec3 player{0.0f, 0.0f, 0.0f};
        a.tick(player, 5);
        REQUIRE(a.enemies.stagger(a.at(h).target));
        a.tick(player, 30);
        a.enemies.grab(static_cast<int>(h));
        a.enemies.setCarryPoint({0.0f, 0.0f, -1.2f});
        a.tick(player, 30);
        a.enemies.throwHeld({0.0f, 30.0f, -60.0f});                  // thrown hard
        for (int i = 0; i < 600; ++i) {
            a.tick(player);
            REQUIRE(finite(a.at(h).pos));
            REQUIRE(finite(a.target(h).center));
            REQUIRE(std::isfinite(a.at(h).yaw));
            REQUIRE(std::isfinite(a.target(h).hp));
            REQUIRE(std::isfinite(a.at(h).seizeTimer));
        }
    }
}

TEST_CASE("A Heavy's stagger runs out and it gets up", "[enemy][heavy][limits]") {
    Arena a;
    const std::size_t h = a.add({0.0f, 0.0f, -2.0f}, EnemyType::Heavy);
    const EnemyConfig c;
    REQUIRE(a.enemies.stagger(a.at(h).target));
    const glm::vec3 player{0.0f, 0.0f, 0.0f};
    a.tick(player, static_cast<int>((c.heavy.staggerTime - 0.5f) * 60.0f));
    CHECK(a.at(h).state == AiState::Seized);                        // still down just before the time is up
    a.tick(player, 60);
    CHECK(a.at(h).state != AiState::Seized);                        // up again afterwards
    CHECK(a.at(h).sub == SeizeSub::None);
}

TEST_CASE("A sleeping Heavy does not tick, and wakes at 50 m, damage or an alert", "[enemy][heavy][wake]") {
    Arena a;                                                        // default activation: wake 50 m, sleep 65 m
    const std::size_t h = a.add({0.0f, 0.0f, 0.0f}, EnemyType::Heavy);
    const glm::vec3 far{0.0f, 0.0f, 120.0f};

    a.tick(far);
    CHECK(a.at(h).asleep);
    CHECK(a.enemies.activity().asleep == 1);
    CHECK(a.enemies.activity().awake == 0);
    const glm::vec3 where = a.at(h).pos;
    a.tick(far, 600);                                               // ten seconds
    CHECK(a.at(h).pos == where);
    CHECK(a.at(h).state == AiState::Idle);
    CHECK(a.at(h).stateTime == 0.0f);                               // its brain never ran
    CHECK(a.enemies.attacks().empty());

    // Inside the hysteresis band (50..65 m) it stays asleep; inside 50 m it wakes.
    a.tick({0.0f, 0.0f, 60.0f});
    CHECK(a.at(h).asleep);
    a.tick({0.0f, 0.0f, 45.0f});
    CHECK_FALSE(a.at(h).asleep);
    CHECK(a.enemies.activity().awake == 1);
    a.tick({0.0f, 0.0f, 45.0f}, 30);
    CHECK(a.at(h).stateTime > 0.0f);                                // now it thinks

    // Damage wakes a sleeper from any distance.
    Arena b;
    const std::size_t h2 = b.add({0.0f, 0.0f, 0.0f}, EnemyType::Heavy);
    b.tick(far);
    REQUIRE(b.at(h2).asleep);
    b.combat.damageTarget(b.at(h2).target, 5.0f, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 5.0f});
    b.tick(far);
    CHECK_FALSE(b.at(h2).asleep);

    // So does an alert (a gunshot or a blast nearby).
    Arena d;
    const std::size_t h3 = d.add({0.0f, 0.0f, 0.0f}, EnemyType::Heavy);
    d.tick(far);
    REQUIRE(d.at(h3).asleep);
    d.enemies.alert({0.0f, 0.0f, 10.0f}, 20.0f);
    d.tick(far);
    CHECK_FALSE(d.at(h3).asleep);
}

TEST_CASE("The Heavy is deterministic: the same fight twice gives the same result", "[enemy][heavy][determinism]") {
    const auto run = [] {
        Arena a;
        a.add({0.0f, 0.0f, -10.0f}, EnemyType::Heavy);
        a.add({4.0f, 0.0f, -9.0f}, EnemyType::Ranged);
        std::vector<glm::vec3> trace;
        float damage = 0.0f;
        for (int i = 0; i < 60 * 10; ++i) {
            a.tick({0.0f, 0.0f, 0.0f});
            for (const EnemyAttack& e : a.enemies.attacks()) { damage += e.damage; trace.push_back(e.to); }
            trace.push_back(a.at(0).pos);
            trace.push_back({a.at(0).yaw, 0.0f, 0.0f});
        }
        trace.push_back({damage, 0.0f, 0.0f});
        return trace;
    };
    CHECK(run() == run());
}

// ---------------------------------------------------------------------------
// The level loader: type=heavy, kind=heavy, and what is rejected
// ---------------------------------------------------------------------------

TEST_CASE("An enemy record accepts type=heavy and kind=heavy", "[enemy][heavy][parse]") {
    LevelLoad r = parseLevel(kBase + "enemy pos=0,0,0 type=heavy sector=0\nenemy pos=1,0,0 kind=heavy\n"
                                           "enemy pos=2,0,0 kind=ranged\nenemy pos=3,0,0 type=melee\n");
    REQUIRE(r.clean());
    REQUIRE(r.level.enemies.size() == 4);
    CHECK(r.level.enemies[0].type == EnemyType::Heavy);
    CHECK(r.level.enemies[0].sector == 0);
    CHECK(r.level.enemies[1].type == EnemyType::Heavy);
    CHECK(r.level.enemies[1].sector == -1);
    CHECK(r.level.enemies[2].type == EnemyType::Ranged);
    CHECK(r.level.enemies[3].type == EnemyType::Melee);

    // They spawn as real Heavies with the Heavy's hit points.
    Combat combat(r.level.world);
    Enemies enemies;
    spawnEnemies(r.level, enemies, combat);
    REQUIRE(enemies.enemies().size() == 4);
    CHECK(enemies.enemies()[0].type == EnemyType::Heavy);
    CHECK(combat.targets()[enemies.enemies()[0].target].maxHp == Approx(EnemyConfig{}.heavy.hp));
    CHECK(combat.targets()[enemies.enemies()[3].target].maxHp == Approx(100.0f));
}

TEST_CASE("A mistyped or doubled enemy kind is reported with its line and only that line is skipped", "[enemy][heavy][parse][malformed]") {
    const LevelLoad r = parseLevel(kBase +
        "enemy pos=0,0,0 kind=hevy\n"                       // line 4: a typo
        "enemy pos=1,0,0 type=heavy sector=0\n"             // line 5: fine
        "enemy pos=2,0,0 type=heavy kind=heavy\n"           // line 6: both keys
        "enemy pos=3,0,0 type=Heavy\n"                      // line 7: case matters
        "enemy pos=4,0,0\n"                                 // line 8: neither key
        "enemy pos=5,0,0 type=heavy hp=9000\n"              // line 9: hit points are not data-driven
        "enemy pos=6,0,0 type=melee\n");                    // line 10: fine
    const auto issueAt = [&](int line) -> std::string {
        for (const rec::Issue& i : r.issues) if (i.line == line) return i.message;
        return {};
    };
    CHECK(issueAt(4).find("unknown enemy type 'hevy'") != std::string::npos);
    CHECK(issueAt(4).find("heavy") != std::string::npos);   // the message lists what is valid
    CHECK(issueAt(5).empty());
    CHECK(issueAt(6).find("not both") != std::string::npos);
    CHECK(issueAt(7).find("unknown enemy type") != std::string::npos);
    CHECK(issueAt(8).find("missing 'type'") != std::string::npos);
    CHECK(issueAt(9).find("unknown key 'hp'") != std::string::npos);
    CHECK(issueAt(10).empty());
    CHECK(r.issues.size() == 5);

    REQUIRE(r.level.enemies.size() == 2);                   // the good lines loaded
    CHECK(r.level.enemies[0].type == EnemyType::Heavy);
    CHECK(r.level.enemies[1].type == EnemyType::Melee);
    CHECK_FALSE(r.clean());
}

TEST_CASE("A Heavy in an included file is moved and kept as a Heavy", "[enemy][heavy][parse][include]") {
    const IncludeReader reader = [](std::string_view path) -> std::optional<std::string> {
        if (path == "levels/pois/p.lvl") return std::string("enemy pos=1,0,2 type=heavy sector=0\nenemy pos=2,0,2 type=melee sector=0\n");
        return std::nullopt;
    };
    const LevelLoad r = parseLevel(kBase + "include path=levels/pois/p.lvl offset=100,0,50 yaw=0 sector_offset=3\n", reader);
    REQUIRE(r.clean());
    REQUIRE(r.level.enemies.size() == 2);
    CHECK(r.level.enemies[0].type == EnemyType::Heavy);
    CHECK(r.level.enemies[0].sector == 3);
    CHECK(r.level.enemies[0].pos.x == Approx(101.0f));
    CHECK(r.level.enemies[0].pos.z == Approx(52.0f));
    CHECK(r.level.enemies[1].type == EnemyType::Melee);
}

// ---------------------------------------------------------------------------
// How the Heavy looks (presentation only)
// ---------------------------------------------------------------------------

namespace {
float luma(glm::vec3 c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }
constexpr AiState kLiving[] = {AiState::Idle, AiState::Patrol, AiState::Chase, AiState::Attack};
} // namespace

TEST_CASE("The Heavy has its own dark tint, and the Melee and Ranged colours are exactly what they were", "[enemy][heavy][look]") {
    // The state colours of a plain (Melee) enemy, and the Ranged enemy's purple mix, as they were before the Heavy had a look.
    const glm::vec3 idle{0.35f, 0.40f, 0.55f}, patrol{0.30f, 0.50f, 0.50f}, chase{0.85f, 0.55f, 0.15f}, attack{0.95f, 0.12f, 0.08f};
    const glm::vec3 states[] = {idle, patrol, chase, attack};
    for (std::size_t i = 0; i < 4; ++i) {
        INFO(name(kLiving[i]));
        CHECK(enemyColor(EnemyType::Melee, kLiving[i]) == states[i]);                              // untouched
        CHECK(enemyColor(EnemyType::Ranged, kLiving[i]) == glm::mix(states[i], glm::vec3(0.6f, 0.1f, 0.7f), 0.5f));
        const glm::vec3 heavy = enemyColor(EnemyType::Heavy, kLiving[i]);
        CHECK(glm::length(heavy - enemyColor(EnemyType::Melee, kLiving[i])) > 0.2f);              // distinct from both
        CHECK(glm::length(heavy - enemyColor(EnemyType::Ranged, kLiving[i])) > 0.2f);
        CHECK(luma(heavy) < luma(enemyColor(EnemyType::Melee, kLiving[i])));                      // and darker than both
        CHECK(luma(heavy) < luma(enemyColor(EnemyType::Ranged, kLiving[i])));
        CHECK(heavy.b >= heavy.r - 0.08f);                                                        // steel, with at most a faint warm cast from the state
        CHECK(luma(heavy) < 0.35f);
    }
    // The Heavy keeps its tell: an attacking Heavy is still redder than an idle one.
    CHECK(enemyColor(EnemyType::Heavy, AiState::Attack).r > enemyColor(EnemyType::Heavy, AiState::Idle).r);

    CHECK(enemyLook(EnemyType::Melee).scale == 1.0f);
    CHECK(enemyLook(EnemyType::Melee).tintMix == 0.0f);
    CHECK(enemyLook(EnemyType::Ranged).scale == 1.0f);
    CHECK(enemyLook(EnemyType::Ranged).tint == glm::vec3(0.6f, 0.1f, 0.7f));
    CHECK(enemyLook(EnemyType::Ranged).tintMix == 0.5f);
    CHECK(enemyLook(EnemyType::Heavy).scale > 1.05f);                                             // drawn larger ...
    CHECK(enemyLook(EnemyType::Heavy).scale < 1.3f);                                              // ... but not absurdly
    CHECK(enemyLook(EnemyType::Heavy).tintMix > 0.5f);
}

TEST_CASE("The look reaches the draw path only: hit boxes, collision and the numbers are untouched", "[enemy][heavy][look]") {
    Arena a;
    const std::size_t g = a.add({-3.0f, 0.0f, 0.0f}, EnemyType::Ranged);
    const std::size_t h = a.add({3.0f, 0.0f, 0.0f}, EnemyType::Heavy);
    const std::size_t m = a.add({9.0f, 0.0f, 0.0f}, EnemyType::Melee);
    const EnemyConfig c;

    // Born with the right look; Melee and Ranged keep the colour a Target has always been born with.
    CHECK(a.target(h).drawScale == enemyLook(EnemyType::Heavy).scale);
    CHECK(a.target(h).color == enemyColor(EnemyType::Heavy, AiState::Idle));   // a sleeping Heavy never ticks, and must still read as one
    CHECK(a.target(g).drawScale == 1.0f);
    CHECK(a.target(m).drawScale == 1.0f);
    CHECK(a.target(g).color == Target::dummy({0.0f, 0.0f, 0.0f}).color);
    CHECK(a.target(m).color == Target::dummy({0.0f, 0.0f, 0.0f}).color);

    // The hit box is what it was.
    CHECK(a.target(h).half == c.heavy.half);
    CHECK(a.target(h).maxHp == Approx(c.heavy.hp));
    CHECK(a.target(m).half == Target::dummy({0.0f, 0.0f, 0.0f}).half);

    // Drawn: the Heavy's boxes stand on the same floor but reach higher than its hit box; the others are exactly as before.
    std::vector<DrawBox> boxes;
    a.combat.collect(1.0f, boxes);
    REQUIRE(boxes.size() == 6);                       // body and head for each of three enemies
    const auto topOf = [](const DrawBox& b) { return b.center.y + b.half.y; };
    const auto botOf = [](const DrawBox& b) { return b.center.y - b.half.y; };
    const float hitTop = c.heavy.half.y * 2.0f;
    CHECK(botOf(boxes[2]) == Approx(0.0f).margin(1e-4f));                       // the Heavy's feet are on the floor
    CHECK(topOf(boxes[3]) == Approx(hitTop * enemyLook(EnemyType::Heavy).scale).margin(1e-3f));
    CHECK(topOf(boxes[3]) > hitTop + 0.1f);
    CHECK(boxes[2].half.x == Approx(c.heavy.half.x * enemyLook(EnemyType::Heavy).scale).margin(1e-4f));
    const float meleeTop = Target::dummy({0.0f, 0.0f, 0.0f}).half.y * 2.0f;
    CHECK(botOf(boxes[4]) == Approx(0.0f).margin(1e-4f));
    CHECK(topOf(boxes[5]) == Approx(meleeTop).margin(1e-4f));                   // unchanged
    CHECK(boxes[4].half.x == Approx(Target::dummy({0.0f, 0.0f, 0.0f}).half.x).margin(1e-5f));

    // A shot between the hit box and the drawn box still misses the Heavy: collision is not scaled.
    a.combat.clearEvents();
    a.combat.hitscan({3.0f, hitTop + 0.12f, 10.0f}, {0.0f, 0.0f, -1.0f}, {3.0f, hitTop + 0.12f, 10.0f}, 30.0f, 10.0f, false);
    int bodyHits = 0;
    for (const HitEvent& e : a.combat.events()) bodyHits += e.kind == HitKind::Body || e.kind == HitKind::Head;
    CHECK(bodyHits == 0);
    a.combat.clearEvents();
    a.combat.hitscan({3.0f, hitTop - 0.3f, 10.0f}, {0.0f, 0.0f, -1.0f}, {3.0f, hitTop - 0.3f, 10.0f}, 30.0f, 10.0f, false);
    bodyHits = 0;
    for (const HitEvent& e : a.combat.events()) bodyHits += e.kind == HitKind::Body || e.kind == HitKind::Head;
    CHECK(bodyHits == 1);                                                        // inside the hit box it lands
}

TEST_CASE("The brain keeps each enemy in its own tint as its state changes, and a seized Heavy turns back", "[enemy][heavy][look]") {
    Arena a;
    const std::size_t h = a.add({0.0f, 0.0f, -10.0f}, EnemyType::Heavy);
    const std::size_t r = a.add({6.0f, 0.0f, -10.0f}, EnemyType::Ranged);
    const std::size_t m = a.add({-6.0f, 0.0f, -10.0f}, EnemyType::Melee);
    const glm::vec3 player{0.0f, 0.0f, 0.0f};
    a.tick(player, 1);
    CHECK(a.target(h).color == enemyColor(EnemyType::Heavy, a.at(h).state));
    CHECK(a.target(r).color == enemyColor(EnemyType::Ranged, a.at(r).state));
    CHECK(a.target(m).color == enemyColor(EnemyType::Melee, a.at(m).state));
    for (int i = 0; i < 240; ++i) {                    // a few seconds of fighting through every state
        a.tick(player, 1);
        for (const std::size_t i2 : {h, r, m})
            if (a.at(i2).state != AiState::Seized) CHECK(a.target(i2).color == enemyColor(a.at(i2).type, a.at(i2).state));
    }
    // Staggered: the shared "seized" colour, whatever the type; back to the tint when it gets up.
    REQUIRE(a.enemies.stagger(a.at(h).target));
    a.tick(player, 2);
    CHECK(a.target(h).color == glm::vec3(0.9f, 0.85f, 0.35f));
    a.tick(player, static_cast<int>((EnemyConfig{}.heavy.staggerTime + 1.0f) * 60.0f));
    CHECK(a.at(h).state != AiState::Seized);
    CHECK(a.target(h).color == enemyColor(EnemyType::Heavy, a.at(h).state));
}
