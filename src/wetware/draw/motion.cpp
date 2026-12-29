#include "draw/motion.h"

#include <algorithm>
#include <unordered_map>

namespace cx::wet {
namespace {

constexpr std::int64_t kSharedFrontMs = 100;
constexpr std::int64_t kMostWaitMs    = 1000;

// How long after its beginning a big moment strikes. 0 for what is not one.
std::int64_t strikeMs(EventKind k)
{
    switch (k) {
    case EventKind::SessionAppears: return 1600;
    case EventKind::SessionEnds: return 1400;
    case EventKind::SessionCompacts: return 1550;
    case EventKind::SessionWaits: return 900;
    case EventKind::SessionWakes: return 100;
    case EventKind::MessageLands: return 60;
    default: return 0;
    }
}

} // namespace

int loudness(EventKind k)
{
    switch (k) {
    case EventKind::SessionAppears:
    case EventKind::SessionEnds: return 8;
    case EventKind::MessageLands: return 7;
    case EventKind::SessionWaits: return 6;
    case EventKind::AgentBorn:
    case EventKind::AgentFinishes: return 5;
    case EventKind::SessionCompacts: return 4;
    case EventKind::SessionWakes: return 3;
    case EventKind::CallStarts: return 2;
    case EventKind::ResultArrives: return 1;
    default: return 0;
    }
}

std::vector<Beat> beats(const Scene& s, std::int64_t now)
{
    std::vector<const Event*> order;
    for (const Event& e : s.events)
        if (e.seenMs != 0)
            order.push_back(&e);
    std::stable_sort(order.begin(), order.end(),
                     [](const Event* a, const Event* b) { return a->seenMs < b->seenMs; });

    std::unordered_map<int, std::int64_t> struck, front;   // by session
    std::vector<Beat>                     out;
    for (const Event* e : order) {
        Beat b;
        b.kind    = e->kind;
        b.session = e->kind == EventKind::MessageLands && e->to >= 0 ? e->to : e->session;
        b.from    = e->session;
        b.agent   = e->agent;
        b.subject = e->subject;

        std::int64_t at = e->seenMs;
        if (const std::int64_t strike = strikeMs(e->kind); strike > 0) {
            const auto last = struck.find(b.session);
            // A message flies on: its impact cannot wait.
            if (last != struck.end() && e->kind != EventKind::MessageLands)
                at = std::clamp(last->second, at, at + kMostWaitMs);
            struck[b.session] = at + strike;
        }
        if (e->kind == EventKind::CallStarts) {
            const auto last = front.find(b.session);
            b.front         = last == front.end() || at - last->second >= kSharedFrontMs;
            if (b.front)
                front[b.session] = at;
        }
        if (at > now)
            continue;
        b.age = static_cast<float>(now - at) / 1000;
        out.push_back(b);
    }

    for (Beat& b : out)
        for (const Beat& other : out)
            if (other.session == b.session && loudness(other.kind) > loudness(b.kind))
                b.room = std::min(b.room, 1 - .65f * hit(other.age, .05f, 1.6f));

    std::stable_sort(out.begin(), out.end(),
                     [](const Beat& a, const Beat& b) { return a.age > b.age; });
    return out;
}

const Beat* newest(const std::vector<Beat>& all, EventKind k, int session, Key subject)
{
    for (auto b = all.rbegin(); b != all.rend(); ++b)
        if (b->kind == k && b->session == session && (subject == 0 || b->subject == subject))
            return &*b;
    return nullptr;
}

FlightTime flightTime(std::int64_t ageMs)
{
    FlightTime t;
    if (ageMs < 0)
        return t;
    t.charge = sat(static_cast<float>(ageMs) / kChargeMs);
    if (ageMs < kChargeMs)
        return t;
    t.launch      = static_cast<float>(ageMs - kChargeMs) / 1000;
    const float u = sat(static_cast<float>(ageMs - kChargeMs) / (kFlyMs - kChargeMs));
    t.head        = u * u * (1.9f - .9f * u);
    if (ageMs >= kFlyMs)
        t.landed = static_cast<float>(ageMs - kFlyMs) / 1000;
    return t;
}

} // namespace cx::wet
