#include "check.h"

#include "draw/motion.h"

#include <algorithm>
#include <cmath>

using namespace cx;
using namespace cx::wet;

namespace {

constexpr std::int64_t T0 = 1'000'000;

Scene with(std::initializer_list<Event> events)
{
    Scene s;
    for (Event e : events) {
        e.seenMs = e.atMs;
        s.events.push_back(e);
    }
    return s;
}

Event event(EventKind k, std::int64_t at, int session, int to = -1, Key subject = 1)
{
    Event e;
    e.kind = k, e.atMs = at, e.session = session, e.to = to, e.subject = subject;
    return e;
}

bool near(float a, float b) { return std::abs(a - b) < .002f; }

} // namespace

TEST(envelopes)
{
    CHECK(hit(-1, .06f, 3) == 0);
    CHECK(near(hit(.06f, .06f, 3), 1));
    CHECK(hit(.5f, .06f, 3) < .5f);
    CHECK(near(over(0), 0) && near(over(1), 1) && over(.7f) > 1);
    CHECK(near(in3(1), 1) && near(out3(1), 1) && out3(.5f) > .5f && in3(.5f) < .5f);
    CHECK(ringing(-1, 5, 3) == 0 && ringing(0, 5, 3) == 0);
}

TEST(crowdsShareTheirLight)
{
    CHECK(crowdLight(0) == 1 && crowdLight(120) == 1);
    CHECK(near(crowdLight(600), std::pow(.2f, .7f)));
}

TEST(nothingBeforeItBegan)
{
    const Scene s = with({event(EventKind::CallStarts, T0, 0)});
    CHECK(beats(s, T0 - 1).empty());
    CHECK(beats(s, T0).size() == 1);
    CHECK(near(beats(s, T0 + 250)[0].age, .25f));
}

TEST(callsCloseTogetherShareAFront)
{
    const Scene s = with({event(EventKind::CallStarts, T0, 0, -1, 1),
                          event(EventKind::CallStarts, T0 + 60, 0, -1, 2),
                          event(EventKind::CallStarts, T0 + 60, 1, -1, 3),
                          event(EventKind::CallStarts, T0 + 140, 0, -1, 4)});
    const std::vector<Beat> all = beats(s, T0 + 200);
    CHECK(all.size() == 4);
    CHECK(newest(all, EventKind::CallStarts, 0, 1)->front);
    CHECK(!newest(all, EventKind::CallStarts, 0, 2)->front);
    CHECK(newest(all, EventKind::CallStarts, 1)->front);
    CHECK(newest(all, EventKind::CallStarts, 0)->front);
}

TEST(bigMomentsOfASessionComeOneAfterTheOther)
{
    const Scene s = with({event(EventKind::SessionWaits, T0, 0),
                          event(EventKind::SessionCompacts, T0 + 100, 0),
                          event(EventKind::SessionCompacts, T0 + 100, 1)});
    std::vector<Beat> all = beats(s, T0 + 850);
    CHECK(!newest(all, EventKind::SessionCompacts, 0));
    CHECK(near(newest(all, EventKind::SessionCompacts, 1)->age, .75f));
    all = beats(s, T0 + 950);
    CHECK(near(newest(all, EventKind::SessionCompacts, 0)->age, .05f));

    // At most a second.
    const Scene t = with({event(EventKind::SessionAppears, T0, 0),
                          event(EventKind::SessionWaits, T0 + 100, 0)});
    CHECK(near(newest(beats(t, T0 + 1200), EventKind::SessionWaits, 0)->age, .1f));
}

TEST(aMessageStrikesItsReceiverAndDoesNotWait)
{
    const Scene s = with({event(EventKind::SessionWaits, T0, 1),
                          event(EventKind::MessageLands, T0 + 50, 0, 1)});
    const std::vector<Beat> all  = beats(s, T0 + 60);
    const Beat*             land = newest(all, EventKind::MessageLands, 1);
    CHECK(land && land->from == 0 && near(land->age, .01f));
}

TEST(oneBigMomentLeads)
{
    // Others that start with it get less, in the whole picture and for all their course.
    const Scene s = with({event(EventKind::MessageLands, T0, 0, 1),
                          event(EventKind::CallStarts, T0 + 100, 2, -1, 2),
                          event(EventKind::SessionWakes, T0 + 300, 3),
                          event(EventKind::SessionWakes, T0 + 1250, 4)});
    for (const std::int64_t later : {1300, 3000}) {
        const std::vector<Beat> all = beats(s, T0 + later);
        CHECK(newest(all, EventKind::MessageLands, 1)->room == 1);
        CHECK(near(newest(all, EventKind::CallStarts, 2)->room, .5f));
        CHECK(near(newest(all, EventKind::SessionWakes, 3)->room, .4f));
        // The one that followed does not make others follow.
        CHECK(newest(all, EventKind::SessionWakes, 4)->room == 1);
    }
}

TEST(theLouderOneTakesOver)
{
    const Scene s = with({event(EventKind::SessionWakes, T0, 0),
                          event(EventKind::MessageLands, T0 + 500, 1, 2)});
    CHECK(newest(beats(s, T0 + 499), EventKind::SessionWakes, 0)->room == 1);
    const std::vector<Beat> all = beats(s, T0 + 900);
    CHECK(near(newest(all, EventKind::SessionWakes, 0)->room, .4f));
    CHECK(newest(all, EventKind::MessageLands, 2)->room == 1);
}

TEST(aBurstDoesNotFlicker)
{
    Scene s;
    for (int i = 0; i < 12; ++i) {
        for (const EventKind k : {EventKind::CallStarts, EventKind::MessageLands}) {
            Event e = event(k, T0 + i * 80, 0, 1, static_cast<Key>(i + 1));
            e.seenMs = e.atMs;
            s.events.push_back(e);
        }
    }
    float strong = 0, lit = 0;
    for (const Beat& b : beats(s, T0 + 1000)) {
        if (b.kind == EventKind::MessageLands)
            strong += b.room > .3f;
        else
            lit += b.flash == 1;
    }
    CHECK(strong <= 3);
    CHECK(lit <= 3);
}

TEST(aMessageChargesThenFliesThenLands)
{
    CHECK(flightTime(-1).charge == 0);
    CHECK(near(flightTime(300).charge, .5f) && flightTime(300).head == 0 && flightTime(300).launch < 0);
    CHECK(near(flightTime(kChargeMs).launch, 0));
    CHECK(flightTime(kFlyMs - 1).landed < 0 && flightTime(kFlyMs - 1).head > .99f);
    CHECK(near(flightTime(kFlyMs + 500).landed, .5f) && flightTime(kFlyMs + 500).head == 1);
    float last = 0;
    for (std::int64_t ms = 0; ms <= kFlyMs; ms += 10) {
        CHECK(flightTime(ms).head >= last);
        last = flightTime(ms).head;
    }
}

TEST(callsLeaveRoomForLouderFronts)
{
    Canvas g;
    for (int i = 0; i < 20; ++i)
        g.shock({{}, 0, 8.f + static_cast<float>(i), 900, 120, 1.5f, true});
    CHECK(g.shocks.size() == Canvas::kMostCallShocks);
    CHECK(std::all_of(g.shocks.begin(), g.shocks.end(), [](const Shock& q) { return q.power >= 23; }));
    for (int i = 0; i < 20; ++i)
        g.shock({{}, 0, 40, 900, 120, 1.5f});
    CHECK(g.shocks.size() == Canvas::kMostShocks);
    CHECK(std::none_of(g.shocks.begin(), g.shocks.end(), [](const Shock& q) { return q.call; }));
}
