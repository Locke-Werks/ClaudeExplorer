#pragma once

#include "draw/canvas.h"
#include "scene/scene.h"

#include <cstdint>
#include <string>

// Scenes for the tests. All of it is made up: no session, path or word in here
// ever existed.
namespace cx::check {

inline constexpr std::int64_t kSceneNow = 1'797'897'600'000;

// `sessions` from 0 to 14, in all four states once there are four, with
// subagents, tools, shells, monitors, task lists, messages (one in the air at
// kSceneNow, two that cooled) and conflicts, more of everything with more
// sessions. The same number always makes the same scene.
wet::Scene madeUp(int sessions);

// Two sessions that both wait, with an old hour behind them.
wet::Scene quiet();

// One more tool panel on the first session, everything else as it was.
wet::Scene withOneMoreTool(wet::Scene s);

// The same with six big events and ten calls within one second, from five seconds before
// kSceneNow. For five sessions and more.
wet::Scene burst(wet::Scene s);

// For pictures of one event in any scene: a message that starts two seconds after madeMs,
// with the words of the last one between the two if there was one, and a session that
// opens half a second after it.
wet::Scene withMessage(wet::Scene s, int from, int to);
wet::Scene withArrival(wet::Scene s, int session);
// The same message as one that was delivered twenty minutes before madeMs, unseen.
wet::Scene withPast(wet::Scene s, int from, int to);

// Reads a scene in the format of the prototype's data folder. For pictures from
// recorded scenes that stay outside the repository. False with a message.
bool loadScene(const std::string& file, wet::Scene& out, std::string& error);

// Letters of a fixed width without a font: 0.6 em for Mono, 0.55 for the rest.
class PlainGlyphs : public wet::Glyphs {
public:
    float advance(wet::Font f, char32_t) const override
    {
        return f == wet::Font::Mono ? 0.6f : 0.55f;
    }
    bool find(wet::Font, char32_t, float, wet::GlyphBox& out) override
    {
        out = {0, -0.7f, 0.5f, 0.1f, 0, 0, 0, 0};
        return true;
    }
};

} // namespace cx::check
