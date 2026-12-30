#include "looks/symbiont/forms_grow.h"

#include <algorithm>
#include <execution>
#include <vector>

// A kind that is added to NodeKind has to get a body and a hue here: the switches have no
// default, and a missing case is an error in this file.
#ifdef _MSC_VER
#pragma warning(error : 4062)
#endif

namespace cx::wet::symbiont {
namespace {

void grow(Grower& g, NodeKind kind)
{
    switch (kind) {
    case NodeKind::Read:       return growRead(g);
    case NodeKind::Edit:       return growEdit(g);
    case NodeKind::Write:      return growWrite(g);
    case NodeKind::Search:     return growSearch(g);
    case NodeKind::Shell:      return growShell(g);
    case NodeKind::Background: return growBackground(g);
    case NodeKind::Monitor:    return growMonitor(g);
    case NodeKind::Web:        return growWeb(g);
    case NodeKind::Mcp:        return growMcp(g);
    case NodeKind::Skill:      return growSkill(g);
    case NodeKind::Spawn:      return growSpawn(g);
    case NodeKind::Send:       return growSend(g);
    case NodeKind::Tasks:      return growTasks(g);
    case NodeKind::Plan:       return growPlan(g);
    case NodeKind::Question:   return growQuestion(g);
    case NodeKind::Wakeup:     return growWakeup(g);
    case NodeKind::Tool:       return growTool(g);
    case NodeKind::Prompt:     return growPrompt(g);
    case NodeKind::Queued:     return growQueued(g);
    case NodeKind::Told:       return growTold(g);
    case NodeKind::Says:       return growSays(g);
    case NodeKind::Thinks:     return growThinks(g);
    case NodeKind::Starts:     return growStarts(g);
    case NodeKind::TurnEnds:   return growTurnEnds(g);
    case NodeKind::Notice:     return growNotice(g);
    case NodeKind::Permission: return growPermission(g);
    case NodeKind::Denied:     return growDenied(g);
    case NodeKind::Interrupt:  return growInterrupt(g);
    case NodeKind::Error:      return growError(g);
    case NodeKind::Compaction: return growCompaction(g);
    case NodeKind::Model:      return growModel(g);
    case NodeKind::Mode:       return growMode(g);
    case NodeKind::Hook:       return growHook(g);
    case NodeKind::Context:    return growContext(g);
    case NodeKind::FileChange: return growFileChange(g);
    case NodeKind::Place:      return growPlace(g);
    case NodeKind::Config:     return growConfig(g);
    case NodeKind::Elicit:     return growElicit(g);
    case NodeKind::Other:
    case NodeKind::kKinds:     break;
    }
    growOther(g);
}

// Has to match MOVE_ in node.hlsli.
enum class Motion { Still, Eye, Ring, Bell, Helix, Feelers, Tail, Net, Bead, Valves, Leaves, Mouth, Claw, Press, Embryo };

// What it does beyond breathing.
Motion motion(NodeKind kind)
{
    switch (kind) {
    case NodeKind::Monitor:    return Motion::Eye;
    case NodeKind::Background: return Motion::Ring;
    case NodeKind::Notice:     return Motion::Bell;
    case NodeKind::Model:      return Motion::Helix;
    case NodeKind::Search:
    case NodeKind::Prompt:     return Motion::Feelers;
    case NodeKind::Send:       return Motion::Tail;
    case NodeKind::Web:        return Motion::Net;
    case NodeKind::Question:
    case NodeKind::Told:       return Motion::Bead;
    case NodeKind::Permission: return Motion::Valves;
    case NodeKind::Starts:
    case NodeKind::Says:       return Motion::Leaves;
    case NodeKind::Elicit:     return Motion::Mouth;
    case NodeKind::Hook:
    case NodeKind::Skill:
    case NodeKind::Plan:       return Motion::Claw;
    case NodeKind::Compaction:
    case NodeKind::Context:
    case NodeKind::Wakeup:     return Motion::Press;
    case NodeKind::Spawn:      return Motion::Embryo;
    default:                   return Motion::Still;
    }
}

// Families. Red belongs to sessions that need the user, so amber stays well on the yellow
// side of it and magenta on the violet one.
constexpr Col kCyan{.10f, .86f, 1.f, 1}, kGold{1.f, .78f, .10f, 1}, kGreen{.16f, 1.f, .34f, 1};
constexpr Col kBlue{.12f, .38f, 1.f, 1}, kMagenta{1.f, .13f, .88f, 1}, kAmber{1.f, .54f, .04f, 1};
constexpr Col kWhite{.86f, .95f, 1.f, 1}, kWhiteViolet{.80f, .74f, 1.f, 1}, kWhiteGold{1.f, .80f, .38f, 1};
constexpr Col kPaleGreen{.58f, 1.f, .52f, 1}, kViolet{.46f, .22f, 1.f, 1}, kSulfur{.90f, 1.f, .10f, 1};
constexpr Col kGrayViolet{.70f, .62f, 1.f, 1};

} // namespace

// All forms, made once and at the same time: one after the other they would hold up the
// first picture for a third of a second.
static const std::vector<Form>& allForms()
{
    static const std::vector<Form> all = [] {
        std::vector<Form> forms(static_cast<std::size_t>(kNodeKinds) * 3);
        std::for_each(std::execution::par, forms.begin(), forms.end(), [&](Form& f) {
            const auto i = &f - forms.data();
            Grower     g(f, i % 3 != 0, i % 3 == 1 ? .7f : 1.f);
            grow(g, static_cast<NodeKind>(i / 3));
        });
        return forms;
    }();
    return all;
}

MeshPtr nodeForm(Solids& s, NodeKind kind, Detail detail)
{
    const std::size_t i = static_cast<std::size_t>(kind) * 3 + static_cast<std::size_t>(detail);
    return s.keep(0x5371u + i, 1, [&](Form& f) { f = allForms()[i]; });
}

Col nodeHue(NodeKind kind)
{
    switch (kind) {
    case NodeKind::Read:
    case NodeKind::Search:     return kCyan;
    case NodeKind::Edit:
    case NodeKind::Write:
    case NodeKind::FileChange: return kGold;
    case NodeKind::Shell:
    case NodeKind::Background:
    case NodeKind::Monitor:    return kGreen;
    case NodeKind::Web:
    case NodeKind::Model:
    case NodeKind::Mode:
    case NodeKind::Place:
    case NodeKind::Config:     return kBlue;
    case NodeKind::Mcp:
    case NodeKind::Skill:
    case NodeKind::Tool:
    case NodeKind::Hook:       return kMagenta;
    case NodeKind::Spawn:      return kWhiteViolet;
    case NodeKind::Send:
    case NodeKind::Question:   return kWhite;
    case NodeKind::Tasks:
    case NodeKind::Plan:
    case NodeKind::Wakeup:
    case NodeKind::Notice:
    case NodeKind::Permission:
    case NodeKind::Elicit:     return kAmber;
    case NodeKind::Prompt:
    case NodeKind::Queued:
    case NodeKind::Told:       return kWhiteGold;
    case NodeKind::Says:
    case NodeKind::Starts:     return kPaleGreen;
    case NodeKind::Thinks:
    case NodeKind::TurnEnds:
    case NodeKind::Compaction:
    case NodeKind::Context:    return kViolet;
    case NodeKind::Denied:
    case NodeKind::Interrupt:
    case NodeKind::Error:      return kSulfur;
    case NodeKind::Other:
    case NodeKind::kKinds:     break;
    }
    return kGrayViolet;
}

Mat nodeMat(NodeKind kind, const NodeLook& l)
{
    Mat m;
    m.color = nodeHue(kind);   // node.hlsli makes flesh of it
    m.rough = .35f;
    m.soft  = .8f;
    m.kind  = static_cast<float>(Skin::Node);
    m.scale = static_cast<float>(motion(kind));
    m.p[0]  = l.glow;
    m.p[1]  = l.scar;
    m.p[2]  = l.open;
    m.p[3]  = l.seed;
    return m;
}

} // namespace cx::wet::symbiont
