#pragma once
// Spoken dialogue: which recorded clip goes with which subtitle. Pure data and logic (no audio device, no
// window), so the manifest and the clips can be checked by tests; playing a clip is audio::playVoice().
//
// The manifest is assets/voice/lines.txt (written by hand, rendered by scripts/gen_voices.py). A line is
//     clip | speaker | subtitle | spoken text | max seconds (optional)
// and the game plays assets/audio/voice/<clip>.wav when it shows a subtitle or prompt equal to `subtitle`.
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace carnage::voice {

struct Line {
    std::string clip;       // file name without the extension: [a-z0-9_]+
    std::string speaker;
    std::string subtitle;   // matched against the text the game shows, character for character
    std::string spoken;     // what the voice reads (not used by the game, kept for the generator and the tests)
    float       maxSeconds = 0.0f;   // 0 = no limit
    int         lineNo = 0;
};

struct Manifest {
    std::vector<Line>        lines;
    std::vector<std::string> errors;   // `line N: message`; a bad line is skipped, the rest still load

    // The line whose subtitle is exactly `text`, or null.
    const Line* find(std::string_view subtitle) const;
};

Manifest parseManifest(std::string_view text);

// The shipped manifest, read once from the asset directory (empty if the file is missing).
const Manifest& shipped();

// A clip name is safe to turn into a path: 1..64 characters of [a-z0-9_].
bool validClipName(std::string_view name);

// Length in seconds of a RIFF/WAVE file's audio, from its header only (PCM or float, any channel count).
// Nullopt for anything that is not a well-formed WAVE file.
std::optional<float> wavDurationSeconds(std::string_view bytes);

} // namespace carnage::voice
