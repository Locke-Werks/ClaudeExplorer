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

bool isBig(EventKind k) { return loudness(k) >= 3; }

constexpr float kLeads    = 1.2f;   // seconds that a big moment has for itself
constexpr float kFollows  = .4f;    // what others get that start within them
constexpr float kCallsGet = .5f;
constexpr float kGivesWay = .15f;   // seconds in which a leader steps back for a louder one

// `all` by time, oldest first. What leads does not depend on what comes later, except
// that something louder takes over.
void rank(std::vector<Beat>& all)
{
    std::vector<std::size_t> leaders;
    for (std::size_t i = 0; i < all.size(); ++i) {
        Beat&      b    = all[i];
        const int  loud = loudness(b.kind);
        const bool big  = isBig(b.kind);
        bool       led  = false;
        for (const std::size_t j : leaders) {
            Beat& a = all[j];
            if (a.age - b.age >= kLeads)
                continue;
            if (big && loud > loudness(a.kind))
                a.room = std::min(a.room, 1 - (1 - kFollows) * sat(b.age / kGivesWay));
            else
                led = true;
        }
        if (led)
            b.room = b.kind == EventKind::CallStarts || b.kind == EventKind::ResultArrives
                         ? kCallsGet
                         : kFollows;
        else if (big)
            leaders.push_back(i);
    }
}

// At most three big ones strike within a second, and a session lights up for its calls
// at most about three times in one.
void calm(std::vector<Beat>& all)
{
    constexpr float kTooMany = .35f, kTooSoon = .25f, kBetween = .34f;

    const auto strike = [](const Beat& b) { return strikeMs(b.kind) / 1000.f - b.age; };
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (!isBig(all[i].kind))
            continue;
        int before = 0;
        for (std::size_t j = 0; j < all.size(); ++j) {
            const float d = strike(all[i]) - strike(all[j]);
            before += j != i && isBig(all[j].kind) && d < 1 && (d > 0 || (d == 0 && j < i));
        }
        if (before >= 3)
            all[i].room *= kTooMany;
    }

    std::unordered_map<int, float> last;   // the age of the last call that lit its session
    for (Beat& b : all) {
        if (b.kind != EventKind::CallStarts && b.kind != EventKind::ResultArrives)
            continue;
        const auto at = last.find(b.session);
        if (at != last.end() && at->second - b.age < kBetween)
            b.flash = kTooSoon;
        else
            last[b.session] = b.age;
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
        b.atMs    = e->atMs;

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

    std::stable_sort(out.begin(), out.end(),
                     [](const Beat& a, const Beat& b) { return a.age > b.age; });
    rank(out);
    calm(out);

    // After the ranking, so that nothing live waits or steps back for them.
    const std::size_t live = out.size();
    for (const Message& m : s.messages) {
        if (!m.past || m.seenMs > now || now - m.seenMs > kEventMs)
            continue;
        Beat b;
        b.kind    = EventKind::MessageLaunches;
        b.session = b.from = m.from;
        b.subject = m.key;
        b.atMs    = m.atMs;
        b.age     = static_cast<float>(now - m.seenMs) / 1000;
        b.room    = kPastRoom;
        out.push_back(b);
    }
    if (out.size() > live)
        std::stable_sort(out.begin(), out.end(),
                         [](const Beat& a, const Beat& b) { return a.age > b.age; });
    return out;
}

float roomOf(const std::vector<Beat>& all, Key message)
{
    float room = 1;
    for (const Beat& b : all)
        if (b.subject == message &&
            (b.kind == EventKind::MessageLaunches || b.kind == EventKind::MessageLands))
            room = b.room;
    return room;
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
