#include "check.h"
#include "scenes.h"

#include "stage/stage.h"

#include <chrono>
#include <cmath>
#include <thread>

using namespace cx;
using namespace cx::wet;

namespace {

constexpr float        kW = 2940, kH = 1848;
constexpr std::int64_t kNow = check::kSceneNow;

ScenePtr share(Scene s) { return std::make_shared<const Scene>(std::move(s)); }

// Two looks that place sessions side by side and draw nothing but a glow each.
bool rowLayout(LayoutTask& task, Layout& out)
{
    out.scale     = 1;
    const float n = static_cast<float>(task.sessions.size());
    for (std::size_t i = 0; i < task.sessions.size(); ++i) {
        Place p;
        p.key = task.scene.sessions[static_cast<std::size_t>(task.sessions[i])].key;
        p.x   = (static_cast<float>(i) + .5f) / n * task.W - task.W / 2;
        out.sessions.push_back(p);
    }
    return true;
}
void rowDraw(Frame& f)
{
    for (const Place& p : f.layout.sessions)
        f.g.glow({p.x, p.y, 0}, 10, {1, 1, 1});
}
const Look kOne{"one", L"One", {}, rowLayout, rowDraw, {}};
const Look kTwo{"two", L"Two", {}, rowLayout, rowDraw, {}};

float firstX(const Canvas& g) { return g.inst.front().o.x; }

Scene plain(int n)
{
    Scene s = check::madeUp(n);
    s.events.clear();
    for (Session& q : s.sessions)
        q.life = {};
    return s;
}

} // namespace

TEST(nothingToShowBeforeSceneLookAndSize)
{
    check::PlainGlyphs m;
    Stage              s(m);
    Canvas             g;
    Stage::Shown       out;
    CHECK(!s.draw(g, m, kNow, 0, out));
    s.setLook(kOne);
    CHECK(!s.draw(g, m, kNow, 0, out));
    s.setSize(kW, kH, 1);
    CHECK(!s.draw(g, m, kNow, 0, out));
    s.setScene(share(plain(3)));
    CHECK(s.draw(g, m, kNow, 0, out));
    CHECK(out.look == &kOne && out.fade == 1);
    CHECK(!s.moving(kNow));
}

TEST(aNewSessionMakesTheRestGlide)
{
    check::PlainGlyphs m;
    Stage              s(m);
    Canvas             g;
    Stage::Shown       out;
    s.setLook(kOne);
    s.setSize(kW, kH, 1);
    s.setScene(share(plain(1)));
    s.draw(g, m, kNow, 0, out);
    const float before = firstX(g);

    s.setScene(share(plain(2)));
    s.draw(g, m, kNow + 100, 0, out);
    CHECK(std::fabs(firstX(g) - before) < 1);
    CHECK(s.moving(kNow + 100));
    s.draw(g, m, kNow + 400, 0, out);
    const float middle = firstX(g);
    s.draw(g, m, kNow + 100 + Stage::kGlideMs, 0, out);
    const float after = firstX(g);
    CHECK(after < middle && middle < before);
    CHECK(std::fabs(after - (-kW / 4 - 10)) < 1);
    CHECK(!s.moving(kNow + 100 + Stage::kGlideMs));
}

TEST(aGlideThatIsInterruptedDoesNotJump)
{
    check::PlainGlyphs m;
    Stage              s(m);
    Canvas             g;
    Stage::Shown       out;
    s.setLook(kOne);
    s.setSize(kW, kH, 1);
    s.setScene(share(plain(1)));
    s.draw(g, m, kNow, 0, out);
    s.setScene(share(plain(2)));
    s.draw(g, m, kNow, 0, out);
    s.draw(g, m, kNow + 300, 0, out);
    const float middle = firstX(g);
    s.setScene(share(plain(4)));
    s.draw(g, m, kNow + 301, 0, out);
    CHECK(std::fabs(firstX(g) - middle) < 6);
}

TEST(settlingEndsAGlide)
{
    check::PlainGlyphs m;
    Stage              s(m);
    Canvas             g;
    Stage::Shown       out;
    s.setLook(kOne);
    s.setSize(kW, kH, 1);
    s.setScene(share(plain(1)));
    s.draw(g, m, kNow, 0, out);
    s.setScene(share(plain(2)));
    s.settle();
    s.draw(g, m, kNow + 1, 0, out);
    CHECK(std::fabs(firstX(g) - (-kW / 4 - 10)) < 1);
    CHECK(!s.moving(kNow + 1));
}

TEST(looksFadeOutAndIn)
{
    check::PlainGlyphs m;
    Stage              s(m);
    Canvas             g;
    Stage::Shown       out;
    s.setLook(kOne);
    s.setSize(kW, kH, 1);
    s.setScene(share(plain(2)));
    s.draw(g, m, kNow, 0, out);

    s.setLook(kTwo);
    s.draw(g, m, kNow + 10, 0, out);
    CHECK(out.look == &kOne && out.fade > .99f);
    s.draw(g, m, kNow + 110, 0, out);
    CHECK(out.look == &kOne && out.fade < .6f && out.fade > .4f);
    s.draw(g, m, kNow + 210, 0, out);
    CHECK(out.look == &kTwo && out.fade < .01f);
    s.draw(g, m, kNow + 310, 0, out);
    CHECK(out.look == &kTwo && out.fade < .6f && out.fade > .4f);
    CHECK(s.moving(kNow + 310));
    s.draw(g, m, kNow + 410, 0, out);
    CHECK(out.look == &kTwo && out.fade == 1);
}

TEST(dimmingFadesInAndOut)
{
    check::PlainGlyphs m;
    Stage              s(m);
    Canvas             g;
    Stage::Shown       out;
    Scene              scene = plain(1);
    scene.sessions[0].state = scene.sessions[0].before = State::Idle;
    s.setLook(kOne);
    s.setSize(kW, kH, 1);
    s.setScene(share(scene));
    const auto light = [&](std::int64_t at) {
        s.draw(g, m, at, 0, out);
        // kOne draws at the level it finds, so it is as quiet as the background.
        CHECK(std::fabs(g.inst.front().col.r - out.style.ambient) < .001f);
        return out.style.ambient;
    };
    CHECK(light(kNow) == 1);
    s.setDim(true);
    CHECK(light(kNow + 10) > .98f);
    CHECK(s.moving(kNow + 10));

    // On, off again on the way, and on: never a jump.
    float before = 1;
    for (int ms = 20; ms <= 4000; ms += 20) {
        if (ms == 600 || ms == 1000)
            s.setDim(ms == 1000);
        const float now = light(kNow + ms);
        CHECK_NOTE(std::fabs(now - before) < .06f, std::to_string(ms));
        before = now;
    }
    CHECK(before < .4f && !s.moving(kNow + 4000));
    s.setDim(false);
    light(kNow + 4010);
    CHECK(light(kNow + 4010 + Stage::kDimMs) == 1);
}

TEST(aWallpaperThatStartsDimmedDoesNotFade)
{
    check::PlainGlyphs m;
    Stage              s(m);
    Canvas             g;
    Stage::Shown       out;
    s.setDim(true);
    s.setLook(kOne);
    s.setSize(kW, kH, 1);
    s.setScene(share(plain(1)));
    s.draw(g, m, kNow, 0, out);
    const float first = out.style.ambient;
    s.draw(g, m, kNow + 5000, 0, out);
    CHECK(first < .4f && first == out.style.ambient);
}

TEST(goingBackInTheMiddleOfASwitchDoesNotJump)
{
    check::PlainGlyphs m;
    Stage              s(m);
    Canvas             g;
    Stage::Shown       out;
    s.setLook(kOne);
    s.setSize(kW, kH, 1);
    s.setScene(share(plain(2)));
    s.draw(g, m, kNow, 0, out);
    s.setLook(kTwo);
    s.draw(g, m, kNow + 10, 0, out);
    s.draw(g, m, kNow + 90, 0, out);
    const float fade = out.fade;
    s.setLook(kOne);
    s.draw(g, m, kNow + 91, 0, out);
    CHECK(out.look == &kOne && std::fabs(out.fade - fade) < .05f);
    s.draw(g, m, kNow + 400, 0, out);
    CHECK(out.look == &kOne && out.fade == 1);
}

TEST(aWorkerFindsTheSameLayout)
{
    const auto   m = std::make_shared<check::PlainGlyphs>();
    LayoutWorker worker(m);
    Canvas       g;
    Stage::Shown out;
    {
        Stage s(*m, &worker);
        s.setLook(kOne);
        s.setSize(kW, kH, 1);
        for (int n = 1; n <= 6; ++n)
            s.setScene(share(plain(n)));
        bool shown = false;
        for (int i = 0; i < 500 && !shown; ++i) {
            shown = s.draw(g, *m, kNow, 0, out);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(shown);
        for (int i = 0; i < 500 && g.inst.size() != 6; ++i) {
            s.settle();
            s.draw(g, *m, kNow, 0, out);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(g.inst.size() == 6);
        s.setScene(share(plain(3)));   // leaves with a job under way
    }
}
