#include "stage/stage.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cx::wet {
namespace {

bool samePlaces(const std::vector<Place>& a, const std::vector<Place>& b)
{
    const auto near = [](float x, float y) { return std::fabs(x - y) < .25f; };
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const Place &p = a[i], &q = b[i];
        if (p.key != q.key || !near(p.x, q.x) || !near(p.y, q.y) || !near(p.z, q.z) ||
            !near(p.w, q.w) || !near(p.h, q.h) || p.v != q.v)
            return false;
    }
    return true;
}

bool sameLayout(const Layout& a, const Layout& b)
{
    return a.scale == b.scale && a.W == b.W && a.H == b.H && samePlaces(a.sessions, b.sessions) &&
           samePlaces(a.panels, b.panels) && samePlaces(a.nodes, b.nodes);
}

// Whether anything that is in both has another place. New things alone do not
// make the rest glide.
bool anyMoved(const Layout& a, const Layout& b)
{
    if (std::fabs(a.scale - b.scale) > 1e-5f)
        return true;
    const auto moved = [](const Place& p, const Place* q) {
        return q && (std::fabs(p.x - q->x) > .25f || std::fabs(p.y - q->y) > .25f ||
                     std::fabs(p.w - q->w) > .25f || std::fabs(p.h - q->h) > .25f);
    };
    for (const Place& p : a.sessions)
        if (moved(p, b.session(p.key)))
            return true;
    for (const Place& p : a.panels)
        if (moved(p, b.panel(p.key)))
            return true;
    for (const Place& p : a.nodes)
        if (moved(p, b.node(p.key)))
            return true;
    return false;
}

float along(std::int64_t now, std::int64_t from, std::int64_t length)
{
    return std::clamp(static_cast<float>(now - from) / static_cast<float>(length), 0.f, 1.f);
}

} // namespace

// ------------------------------------------------------------------- worker

LayoutWorker::LayoutWorker(std::shared_ptr<const Metrics> metrics)
    : metrics_(std::move(metrics)), thread_([this] { run(); })
{
}

LayoutWorker::~LayoutWorker()
{
    {
        const std::lock_guard hold(lock_);
        stop_ = true;
        jobs_.clear();
    }
    wake_.notify_all();
    thread_.join();
}

void LayoutWorker::add(Job job)
{
    {
        const std::lock_guard hold(lock_);
        std::erase_if(jobs_, [&](const Job& j) { return j.owner == job.owner; });
        jobs_.push_back(std::move(job));
    }
    wake_.notify_one();
}

void LayoutWorker::forget(const void* owner)
{
    std::unique_lock hold(lock_);
    std::erase_if(jobs_, [&](const Job& j) { return j.owner == owner; });
    idle_.wait(hold, [&] { return running_ != owner; });
}

void LayoutWorker::run()
{
    std::unique_lock hold(lock_);
    for (;;) {
        wake_.wait(hold, [&] { return stop_ || !jobs_.empty(); });
        if (stop_)
            return;
        Job job = std::move(jobs_.front());
        jobs_.erase(jobs_.begin());
        running_ = job.owner;
        hold.unlock();

        job.done(std::make_shared<const Layout>(findLayout(
            *job.look, *job.scene, *metrics_, job.W, job.H, job.ui, job.previous.get())));

        hold.lock();
        running_ = nullptr;
        idle_.notify_all();
    }
}

// -------------------------------------------------------------------- stage

Stage::Stage(const Metrics& metrics, LayoutWorker* worker) : metrics_(metrics), worker_(worker) {}

Stage::~Stage()
{
    if (worker_)
        worker_->forget(this);
}

void Stage::setLook(const Look& look)
{
    if (&look == (next_ ? next_ : look_))
        return;
    waiting_.reset();
    if (look_ == &look) {
        // Back before the switch was made: the old one fades in again.
        next_ = nullptr;
        inMs_ = now_ - static_cast<std::int64_t>(
                           (1 - along(now_, outMs_, kSwitchMs / 2)) * (kSwitchMs / 2));
        outMs_ = 0;
        ask();
        return;
    }
    next_  = &look;
    outMs_ = 0;
    ask();
}

void Stage::setScene(ScenePtr scene)
{
    scene_ = std::move(scene);
    ask();
}

void Stage::setSize(float W, float H, float ui)
{
    if (W == W_ && H == H_ && ui == ui_)
        return;
    W_  = W;
    H_  = H;
    ui_ = ui;
    waiting_.reset();
    snap_ = true;
    ask();
}

void Stage::setDim(bool on)
{
    if (on == dim_)
        return;
    dimFrom_ = dimAt(now_);
    dimMs_   = snap_ ? 0 : now_;
    dim_     = on;
}

float Stage::dimAt(std::int64_t now) const
{
    const float to = dim_ ? 1.f : 0.f;
    return dimMs_ ? dimFrom_ + (to - dimFrom_) * ease(along(now, dimMs_, kDimMs)) : to;
}

void Stage::settle()
{
    snap_  = true;
    outMs_ = inMs_ = dimMs_ = 0;
    from_.reset();
}

void Stage::ask()
{
    const Look* look = next_ ? next_ : look_;
    if (!look || !scene_ || W_ < 1 || H_ < 1)
        return;

    std::shared_ptr<const Layout> previous = next_ ? waiting_ : to_;
    if (previous && !fits(*previous))
        previous.reset();

    const auto done = [a = answer_, look](std::shared_ptr<const Layout> l) {
        const std::lock_guard hold(a->lock);
        a->layout = std::move(l);
        a->look   = look;
    };
    if (worker_)
        worker_->add({this, look, scene_, W_, H_, ui_, std::move(previous), done});
    else
        done(std::make_shared<const Layout>(
            findLayout(*look, *scene_, metrics_, W_, H_, ui_, previous.get())));
}

void Stage::take(std::int64_t now)
{
    std::shared_ptr<const Layout> l;
    const Look*                   look = nullptr;
    {
        const std::lock_guard hold(answer_->lock);
        l    = std::exchange(answer_->layout, nullptr);
        look = answer_->look;
    }
    if (l && fits(*l) && look == (next_ ? next_ : look_)) {
        if (next_)
            waiting_ = std::move(l);
        else
            put(std::move(l), now);
    }

    if (!next_ || !waiting_)
        return;
    // The old look goes once the new one is ready, so that the time in the dark
    // does not depend on how long the search took.
    if (look_ && !snap_) {
        if (!outMs_)
            outMs_ = now;
        if (along(now, outMs_, kSwitchMs / 2) < 1)
            return;
    }
    const bool fadeIn = look_ && !snap_;
    look_             = std::exchange(next_, nullptr);
    to_               = std::exchange(waiting_, nullptr);
    from_.reset();
    outMs_ = 0;
    inMs_  = fadeIn ? now : 0;
    // A scene that came while the old look faded was laid out into `waiting_`.
}

void Stage::put(std::shared_ptr<const Layout> next, std::int64_t now)
{
    if (!to_ || !fits(*to_) || snap_) {
        from_.reset();
        to_ = std::move(next);
        return;
    }
    if (sameLayout(*to_, *next))
        return;
    if (anyMoved(*to_, *next)) {
        // From where things are right now, also in the middle of a glide.
        if (from_ && fits(*from_))
            from_ = std::make_shared<const Layout>(
                blend(*from_, *to_, ease(along(now, glideMs_, kGlideMs))));
        else
            from_ = to_;
        glideMs_ = now;
    }
    to_ = std::move(next);
}

bool Stage::draw(Canvas& g, Glyphs& glyphs, std::int64_t now, double t, Shown& out)
{
    now_ = now;
    take(now);
    if (!look_ || !to_ || !scene_ || !fits(*to_))
        return false;
    snap_ = false;

    Layout        between;
    const Layout* on = to_.get();
    if (from_) {
        const float u = along(now, glideMs_, kGlideMs);
        if (u >= 1) {
            from_.reset();
        } else {
            between = blend(*from_, *to_, ease(u));
            on      = &between;
        }
    }

    out.look  = look_;
    out.style = {};
    out.fade  = 1;
    if (outMs_)
        out.fade = 1 - along(now, outMs_, kSwitchMs / 2);
    else if (inMs_)
        out.fade = along(now, inMs_, kSwitchMs / 2);
    out.fade = ease(out.fade);

    g.begin(glyphs, on->scale, out.style.dist);
    Frame f{*look_, g, *scene_, *on, now, t, on->W / on->scale, on->H / on->scale, out.style};
    dimQuiet(f, dimAt(now));
    look_->draw(f);
    // Again, since looks start their style from scratch.
    out.style.ambient = f.quiet;
    g.liftRaised();
    return true;
}

bool Stage::moving(std::int64_t now) const
{
    if (from_ || outMs_ || next_ || (inMs_ && now - inMs_ < kSwitchMs) ||
        (dimMs_ && now - dimMs_ < kDimMs))
        return true;
    if (!scene_)
        return false;
    if (std::any_of(scene_->messages.begin(), scene_->messages.end(),
                    [&](const Message& m) { return m.past && now - m.seenMs < kExitMs; }))
        return true;
    return std::any_of(scene_->events.begin(), scene_->events.end(), [&](const Event& e) {
        return e.atMs <= now && now - e.atMs < kExitMs;
    });
}

} // namespace cx::wet
