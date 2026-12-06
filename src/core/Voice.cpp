#include "core/Voice.hpp"

#include "core/Record.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>

namespace carnage::voice {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

std::uint32_t le32(const unsigned char* p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}
std::uint16_t le16(const unsigned char* p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }

} // namespace

bool validClipName(std::string_view name) { return rec::validId(name); }

const Line* Manifest::find(std::string_view subtitle) const {
    for (const Line& l : lines)
        if (l.subtitle == subtitle) return &l;
    return nullptr;
}

Manifest parseManifest(std::string_view text) {
    Manifest m;
    int lineNo = 0;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t nl = text.find('\n', pos);
        std::string_view raw = text.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
        pos = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
        ++lineNo;

        const std::string_view line = trim(raw);
        if (line.empty() || line.front() == '#') continue;

        std::vector<std::string_view> f;
        for (std::size_t a = 0;;) {
            const std::size_t bar = line.find('|', a);
            f.push_back(trim(line.substr(a, bar == std::string_view::npos ? std::string_view::npos : bar - a)));
            if (bar == std::string_view::npos) break;
            a = bar + 1;
        }
        const auto fail = [&](const std::string& why) { m.errors.push_back("line " + std::to_string(lineNo) + ": " + why); };
        if (f.size() != 4 && f.size() != 5) { fail("expected 4 or 5 '|'-separated fields, got " + std::to_string(f.size())); continue; }

        Line l;
        l.lineNo   = lineNo;
        l.clip     = std::string(f[0]);
        l.speaker  = std::string(f[1]);
        l.subtitle = std::string(f[2]);
        l.spoken   = std::string(f[3]);
        if (!validClipName(l.clip)) { fail("bad clip name '" + l.clip + "' (lower-case letters, digits and _ only)"); continue; }
        if (l.speaker.empty())  { fail("empty speaker"); continue; }
        if (l.subtitle.empty()) { fail("empty subtitle"); continue; }
        if (l.spoken.empty())   { fail("empty spoken text"); continue; }
        if (f.size() == 5) {
            float v = 0.0f;
            if (!rec::parseFloat(f[4], v) || !(v > 0.0f) || v > 120.0f) { fail("bad max seconds '" + std::string(f[4]) + "'"); continue; }
            l.maxSeconds = v;
        }
        if (std::any_of(m.lines.begin(), m.lines.end(), [&](const Line& o) { return o.clip == l.clip; })) {
            fail("clip '" + l.clip + "' is already defined"); continue;
        }
        if (m.find(l.subtitle)) { fail("subtitle of '" + l.clip + "' is already voiced by another clip"); continue; }
        m.lines.push_back(std::move(l));
    }
    return m;
}

const Manifest& shipped() {
    static const Manifest m = [] {
        std::ifstream f(std::string(CARNAGE_ASSET_DIR) + "/voice/lines.txt", std::ios::binary);
        if (!f) return Manifest{};
        std::ostringstream ss;
        ss << f.rdbuf();
        return parseManifest(ss.str());
    }();
    return m;
}

std::optional<float> wavDurationSeconds(std::string_view bytes) {
    const auto* b = reinterpret_cast<const unsigned char*>(bytes.data());
    const std::size_t n = bytes.size();
    if (n < 12 || std::memcmp(b, "RIFF", 4) != 0 || std::memcmp(b + 8, "WAVE", 4) != 0) return std::nullopt;

    std::uint32_t rate = 0, blockAlign = 0, dataBytes = 0;
    bool haveFmt = false, haveData = false;
    for (std::size_t p = 12; p + 8 <= n;) {
        const std::uint32_t size = le32(b + p + 4);
        const std::size_t   body = p + 8;
        if (std::memcmp(b + p, "fmt ", 4) == 0 && size >= 16 && body + 16 <= n) {
            const unsigned fmt = le16(b + body);
            if (fmt != 1 && fmt != 3 && fmt != 0xFFFE) return std::nullopt;   // PCM, float, extensible
            rate       = le32(b + body + 4);
            blockAlign = le16(b + body + 12);
            haveFmt    = true;
        } else if (std::memcmp(b + p, "data", 4) == 0) {
            dataBytes = static_cast<std::uint32_t>(std::min<std::size_t>(size, n - body));   // tolerate a short file
            haveData  = true;
        }
        p = body + size + (size & 1u);
    }
    if (!haveFmt || !haveData || rate == 0 || blockAlign == 0) return std::nullopt;
    return static_cast<float>(static_cast<double>(dataBytes / blockAlign) / static_cast<double>(rate));
}

} // namespace carnage::voice
