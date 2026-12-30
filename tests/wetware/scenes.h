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
// kSceneNow, two that cooled) and conflicts, and a node for each call and for what
// happened between them, more of everything with more sessions. The same number always makes the same scene.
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

// Up to six sessions with short names that have all been in one state for a while, with
// nothing around them.
wet::Scene bare(int sessions, wet::State state);
// One node more, with words that fit its kind. A shell in the background and a monitor
// that run get their box in Scene::work.
wet::Scene withNode(wet::Scene s, int session, wet::NodeKind kind, std::int64_t atMs, wet::Outcome outcome);
// One node of each kind from `from` to before `to`, dealt out to that many sessions, the
// youngest 14 seconds old.
wet::Scene kinds(int from, int to, int sessions);
// An event of any kind with all that belongs to it, as the state it turns to or the
// message it is about. For two sessions and more. What has to be there before, a subagent
// that can finish or a call that can end, comes from readyFor().
wet::Scene readyFor(wet::Scene s, wet::EventKind kind, int session);
wet::Scene withEvent(wet::Scene s, wet::EventKind kind, std::int64_t atMs, int session);
// Every NodeKind and every EventKind, those that are added later too.
wet::Scene everyKind();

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
