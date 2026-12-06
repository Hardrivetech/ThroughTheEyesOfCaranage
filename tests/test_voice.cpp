#include "core/Voice.hpp"

#include "game/Extraction.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

using namespace carnage;
namespace fs = std::filesystem;
using Catch::Approx;

namespace {

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

fs::path assetDir() { return fs::path(CARNAGE_ASSET_DIR); }

// A minimal 16-bit mono WAV of `frames` samples at `rate`.
std::string makeWav(std::uint32_t rate, std::uint32_t frames, std::uint16_t channels = 1) {
    const std::uint32_t dataBytes = frames * 2u * channels;
    std::string s;
    const auto u32 = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xFF)); };
    const auto u16 = [&](std::uint16_t v) { for (int i = 0; i < 2; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xFF)); };
    s += "RIFF"; u32(36 + dataBytes); s += "WAVE";
    s += "fmt "; u32(16); u16(1); u16(channels); u32(rate); u32(rate * 2u * channels); u16(static_cast<std::uint16_t>(2 * channels)); u16(16);
    s += "data"; u32(dataBytes); s.append(dataBytes, '\0');
    return s;
}

// Peak and RMS (0..1) of a 16-bit PCM WAV written by gen_voices.py (44-byte header).
struct Level { float peak, rms; };
Level measure(const std::string& wav) {
    const auto* d = reinterpret_cast<const unsigned char*>(wav.data());
    float peak = 0.0f; double sum = 0.0; std::size_t n = 0;
    for (std::size_t i = 44; i + 1 < wav.size(); i += 2) {
        const float v = static_cast<float>(static_cast<std::int16_t>(d[i] | (d[i + 1] << 8))) / 32768.0f;
        peak = std::max(peak, std::abs(v));
        sum += static_cast<double>(v) * v;
        ++n;
    }
    return {peak, n ? static_cast<float>(std::sqrt(sum / static_cast<double>(n))) : 0.0f};
}

} // namespace

TEST_CASE("The voice manifest reads clip, speaker, subtitle, spoken text and an optional limit", "[voice][manifest]") {
    const voice::Manifest m = voice::parseManifest(
        "# a comment\n"
        "\n"
        "a_one | vance | HELLO THERE | Hello there. | 3.5\n"
        "  b_two|vance|SECOND LINE|Second line.  \n");
    REQUIRE(m.errors.empty());
    REQUIRE(m.lines.size() == 2);
    CHECK(m.lines[0].clip == "a_one");
    CHECK(m.lines[0].speaker == "vance");
    CHECK(m.lines[0].subtitle == "HELLO THERE");
    CHECK(m.lines[0].spoken == "Hello there.");
    CHECK(m.lines[0].maxSeconds == Approx(3.5f));
    CHECK(m.lines[0].lineNo == 3);
    CHECK(m.lines[1].clip == "b_two");
    CHECK(m.lines[1].maxSeconds == 0.0f);   // no limit
    REQUIRE(m.find("SECOND LINE") != nullptr);
    CHECK(m.find("SECOND LINE")->clip == "b_two");
    CHECK(m.find("second line") == nullptr);    // exact match only
    CHECK(m.find("") == nullptr);
}

TEST_CASE("A bad manifest line is reported with its number and skipped; the rest still load", "[voice][manifest]") {
    const voice::Manifest m = voice::parseManifest(
        "ok_1 | vance | ONE | One.\n"
        "too | few\n"                                  // 2 fields
        "Bad Name | vance | TWO | Two.\n"              // clip name with a space and capitals
        "../escape | vance | THREE | Three.\n"         // a path, not a name
        " | vance | FOUR | Four.\n"                    // empty clip
        "ok_2 |  | FIVE | Five.\n"                     // empty speaker
        "ok_3 | vance |  | Six.\n"                      // empty subtitle
        "ok_4 | vance | SEVEN |  \n"                    // empty spoken text
        "ok_5 | vance | EIGHT | Eight. | -1\n"          // a negative limit
        "ok_6 | vance | NINE | Nine. | soon\n"          // not a number
        "ok_1 | vance | TEN | Ten.\n"                   // duplicate clip
        "ok_7 | vance | ONE | Eleven.\n"                // duplicate subtitle
        "ok_8 | vance | TWELVE | Twelve.\n");
    REQUIRE(m.lines.size() == 2);
    CHECK(m.lines[0].clip == "ok_1");
    CHECK(m.lines[1].clip == "ok_8");
    REQUIRE(m.errors.size() == 11);
    CHECK(m.errors[0].starts_with("line 2:"));
    CHECK(m.errors[1].starts_with("line 3:"));
    CHECK(m.errors[10].starts_with("line 12:"));
}

TEST_CASE("The parser survives empty and odd input", "[voice][manifest]") {
    CHECK(voice::parseManifest("").lines.empty());
    CHECK(voice::parseManifest("\n\n\n").errors.empty());
    CHECK(voice::parseManifest("|||||\n").errors.size() == 1);   // six empty fields
    CHECK(voice::parseManifest(std::string(100000, '|')).lines.empty());
    CHECK(voice::parseManifest("a | v | s | t").lines.size() == 1);   // no trailing newline
    CHECK(voice::parseManifest("a | v | s | t\r\nb | v | u | t\r\n").lines.size() == 2);   // Windows line ends
}

TEST_CASE("Clip names are safe to turn into paths", "[voice][manifest]") {
    CHECK(voice::validClipName("vance_pickup_0"));
    CHECK_FALSE(voice::validClipName(""));
    CHECK_FALSE(voice::validClipName("a/b"));
    CHECK_FALSE(voice::validClipName("a.b"));
    CHECK_FALSE(voice::validClipName(".."));
    CHECK_FALSE(voice::validClipName("A"));
    CHECK_FALSE(voice::validClipName(std::string(65, 'a')));
}

TEST_CASE("WAV durations come from the header", "[voice][wav]") {
    CHECK(*voice::wavDurationSeconds(makeWav(24000, 24000)) == Approx(1.0f));
    CHECK(*voice::wavDurationSeconds(makeWav(24000, 36000)) == Approx(1.5f));
    CHECK(*voice::wavDurationSeconds(makeWav(48000, 24000, 2)) == Approx(0.5f));   // stereo: frames, not samples
    CHECK(*voice::wavDurationSeconds(makeWav(44100, 0)) == Approx(0.0f));

    std::string truncated = makeWav(24000, 24000);
    truncated.resize(truncated.size() - 12000);   // the header claims more audio than the file has
    CHECK(*voice::wavDurationSeconds(truncated) == Approx(0.75f));

    // An odd-sized chunk (here a 3-byte LIST) is followed by one pad byte before the next chunk starts.
    std::string padded = makeWav(24000, 12000);
    const std::string list = std::string("LIST") + std::string("\x03\x00\x00\x00", 4) + "abc" + '\0';
    padded.insert(36, list);   // between "fmt " and "data"
    CHECK(*voice::wavDurationSeconds(padded) == Approx(0.5f));

    CHECK_FALSE(voice::wavDurationSeconds("").has_value());
    CHECK_FALSE(voice::wavDurationSeconds("RIFF").has_value());
    CHECK_FALSE(voice::wavDurationSeconds("not a wav file at all, but long enough").has_value());
    std::string noData = makeWav(24000, 100);
    noData.resize(36);
    CHECK_FALSE(voice::wavDurationSeconds(noData).has_value());
    std::string badRate = makeWav(24000, 100);
    std::memset(&badRate[24], 0, 4);   // sample rate 0
    CHECK_FALSE(voice::wavDurationSeconds(badRate).has_value());
    std::string compressed = makeWav(24000, 100);
    compressed[20] = 2;                // ADPCM, not PCM or float
    CHECK_FALSE(voice::wavDurationSeconds(compressed).has_value());
}

// ---- the shipped dialogue -------------------------------------------------------------------------

TEST_CASE("The shipped manifest loads cleanly", "[voice][assets]") {
    const voice::Manifest& m = voice::shipped();
    INFO((m.errors.empty() ? "" : m.errors.front()));
    CHECK(m.errors.empty());
    CHECK(m.lines.size() >= 10);
    for (const voice::Line& l : m.lines) {
        INFO(l.clip);
        CHECK(l.spoken.size() >= 4);
        CHECK(l.spoken.size() <= 240);
        CHECK(l.speaker == "vance");   // the only voiced character so far; add a speaker to gen_voices.py with a new one
    }
}

TEST_CASE("Every line has a clip, every clip has a line, and each is a real recording", "[voice][assets]") {
    const voice::Manifest& m = voice::shipped();
    const fs::path dir = assetDir() / "audio" / "voice";
    REQUIRE(fs::is_directory(dir));

    std::set<std::string> have;
    for (const auto& e : fs::directory_iterator(dir))
        if (e.path().extension() == ".wav") have.insert(e.path().stem().string());

    std::set<std::string> wanted;
    for (const voice::Line& l : m.lines) {
        INFO(l.clip);
        wanted.insert(l.clip);
        REQUIRE(have.count(l.clip) == 1);   // run scripts/gen_voices.sh

        const std::string wav = readFile(dir / (l.clip + ".wav"));
        const auto dur = voice::wavDurationSeconds(wav);
        REQUIRE(dur.has_value());
        CHECK(*dur >= 0.8f);                                          // not a stub
        CHECK(*dur <= 20.0f);
        if (l.maxSeconds > 0.0f) CHECK(*dur <= l.maxSeconds + 0.001f);   // fits the time it is on screen

        // About 12-20 characters of English a second is natural speech: a clip far off is cut short or runs on.
        const float cps = static_cast<float>(l.spoken.size()) / *dur;
        CHECK(cps > 6.0f);
        CHECK(cps < 26.0f);

        const Level lv = measure(wav);
        CHECK(lv.peak > 0.5f);     // loud enough
        CHECK(lv.peak < 0.995f);   // not clipped
        CHECK(lv.rms > 0.04f);     // actual speech, not near-silence
    }
    for (const std::string& h : have) {
        INFO(h);
        CHECK(wanted.count(h) == 1);   // no stale clip left behind after a line was renamed or removed
    }
}

TEST_CASE("Every line of the helicopter cutscenes is voiced and its clip fits its time on screen", "[voice][extraction]") {
    const voice::Manifest& m = voice::shipped();
    for (const bool rescue : {false, true}) {
        for (const ExtractionLine& line : extractionLines(rescue)) {
            INFO(line.text);
            const voice::Line* v = m.find(line.text);
            REQUIRE(v != nullptr);
            const std::string wav = readFile(assetDir() / "audio" / "voice" / (v->clip + ".wav"));
            const auto dur = voice::wavDurationSeconds(wav);
            REQUIRE(dur.has_value());
            CHECK(*dur <= line.end - line.start);     // the subtitle does not vanish while she is still talking
            CHECK(*dur >= (line.end - line.start) * 0.4f);   // and does not hang on long after she is done
        }
    }
}

TEST_CASE("Every voiced subtitle is text the game really shows", "[voice][assets]") {
    // A line whose subtitle matches nothing would be a clip that never plays: catch a renamed prompt.
    std::string levels;
    for (const auto& e : fs::recursive_directory_iterator(assetDir() / "levels"))
        if (e.path().extension() == ".lvl") levels += readFile(e.path());

    std::set<std::string> cutscene;
    for (const bool rescue : {false, true})
        for (const ExtractionLine& l : extractionLines(rescue)) cutscene.insert(l.text);

    for (const voice::Line& l : voice::shipped().lines) {
        INFO(l.clip << ": " << l.subtitle);
        const bool inLevel = levels.find("do=prompt") != std::string::npos &&
                             levels.find("text=\"" + l.subtitle + "\"") != std::string::npos;
        CHECK((inLevel || cutscene.count(l.subtitle) == 1));
    }
}
