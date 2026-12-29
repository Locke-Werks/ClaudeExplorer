#include "draw/core.h"

#include <algorithm>
#include <cmath>
#include <numeric>

// Moving boxes until none touches another.
namespace cx::wet {
namespace {

// Half the width and height of a box if it stood at (x, y).
float halfW(const Box& b, float x, const Room& r)
{
    const float u = std::min(std::fabs(x) / (r.W / 2), 1.f);
    return b.hw * (1 + b.bulge * u * u);
}
float halfH(const Box& b, float x, float y, const Room& r)
{
    const float u = std::min(std::fabs(x) / (r.W / 2), 1.f);
    return b.hh + b.lean * u * std::fabs(y);
}
float halfW(const Box& b, const Room& r) { return halfW(b, b.x, r); }
float halfH(const Box& b, const Room& r) { return halfH(b, b.x, b.y, r); }

// Where the middle of a box may be.
struct Range {
    float x0, x1, y0, y1;
};
Range rangeOf(const Box& b, const Room& r)
{
    const float hw = halfW(b, r), hh = halfH(b, r);
    return {-r.W / 2 + hw + r.margin, r.W / 2 - hw - r.margin, -r.H / 2 + hh + r.top,
            r.H / 2 - hh - r.margin};
}

} // namespace

void reach(Box& b, float w, float h, float z, float dist, float halfPicture, const Sway& s)
{
    // The edge that is turned towards the viewer is the largest.
    const float turned = w / 2 * std::sin(s.tilt) / dist;
    const float near   = dist / std::max(dist + z, dist * .2f);

    // Turning the camera shifts what is not in the picture plane, and brings one
    // side of the picture closer.
    const float closer = (1 + (s.yaw + s.pitch) * halfPicture / dist * .5f) * (1 + s.z / dist);

    // When the camera shifts, all that lies in the picture plane shifts alike, and
    // only the difference to that brings two panels together.
    const float apart = std::fabs(near - 1);
    b.hw = w / 2 * near * closer + s.yaw * std::fabs(z) * near + s.x * apart;
    b.hh = h / 2 * near * closer * (1 + turned) + s.pitch * std::fabs(z) * near + s.y * apart;

    // Seen from the middle, a panel at the side that faces it is wider than it
    // would be in the middle, and its near edge lands further out in both ways.
    b.bulge = std::max(0.f, std::cos(s.tilt) + halfPicture / dist * std::sin(s.tilt) - 1) + turned;
    b.lean  = turned * near;
}

float edgeSway(const Room& r, float dist, const Sway& s)
{
    return std::max(r.W * r.W * s.yaw, r.H * r.W * s.pitch) / 4 / dist + std::max(s.x, s.y) +
           r.W / 2 * s.z / dist;
}

void relax(std::vector<Box>& b, int rounds, const Room& r)
{
    for (int k = 0; k < rounds; ++k) {
        for (Box& p : b) {
            if (p.fixed)
                continue;
            p.x += (p.ax - p.x) * p.pull;
            p.y += (p.ay - p.y) * p.pull;
        }

        bool touched = false;
        for (std::size_t i = 0; i < b.size(); ++i) {
            for (std::size_t j = i + 1; j < b.size(); ++j) {
                Box&        p  = b[i];
                Box&        q  = b[j];
                const float dx = q.x - p.x, dy = q.y - p.y;
                const float ox = halfW(p, r) + halfW(q, r) + r.gap - std::fabs(dx);
                if (ox <= 0 || (p.fixed && q.fixed))
                    continue;
                const float oy = halfH(p, r) + halfH(q, r) + r.gap - std::fabs(dy);
                if (oy <= 0)
                    continue;
                touched = true;

                // Apart along the shorter way, the free one alone when the other
                // is fixed.
                float px = 0, py = 0;
                if (ox < oy * 1.3f)
                    px = (dx < 0 ? -ox : ox) * .5f;
                else
                    py = (dy < 0 ? -oy : oy) * .5f;
                const float fp = p.fixed ? 0.f : q.fixed ? 1.2f : .6f;
                const float fq = q.fixed ? 0.f : p.fixed ? 1.2f : .6f;
                p.x -= px * fp;
                p.y -= py * fp;
                q.x += px * fq;
                q.y += py * fq;
            }
        }

        bool pulled = false;
        for (Box& p : b) {
            if (p.fixed)
                continue;
            const Range a = rangeOf(p, r);
            p.x           = std::clamp(p.x, a.x0, std::max(a.x0, a.x1));
            p.y           = std::clamp(p.y, a.y0, std::max(a.y0, a.y1));
            pulled |= p.pull > 0;
        }
        if (!touched && !pulled)
            break;
    }
}

std::vector<Box> territories(const std::vector<float>& area, const Room& r)
{
    const std::size_t n = area.size();
    if (n == 0)
        return {};

    const float sum = std::accumulate(area.begin(), area.end(), 0.f);
    const float all = (r.W - 60) * (r.H - r.top - 40) * (n < 3 ? .5f : .80f);

    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return area[a] > area[b]; });

    // The largest near the middle, the rest on a spiral around it.
    std::vector<Box> b(n);
    for (std::size_t k = 0; k < n; ++k) {
        const std::size_t i = order[k];
        const float       A = all * area[i] / std::max(sum, 1.f);
        const float       a = k * 2.39996f + 2.6f;
        const float       d = n < 2 ? 0 : std::sqrt((k + (n < 5 ? .55f : .08f)) / n);

        Box& q = b[i];
        q.x    = r.W * .46f * d * std::cos(a);
        q.y    = r.H * .42f * d * std::sin(a) + r.top * .5f;
        q.hw   = .5f * std::sqrt(A * 1.5f);
        q.hh   = .5f * std::sqrt(A / 1.5f);
        q.ay   = r.top * .5f;
        q.pull = .004f;
    }
    Room tight = r;
    tight.gap  = 0;
    relax(b, 500, tight);
    for (Box& q : b)
        q.pull = 0;
    relax(b, 500, tight);
    return b;
}

int pack(std::vector<Box>& b, const Room& r)
{
    int homeless = 0;

    // Fixed ones first: they are in the way of all others.
    std::vector<std::size_t> placed;
    for (std::size_t i = 0; i < b.size(); ++i)
        if (b[i].fixed)
            placed.push_back(i);

    std::vector<float> xs, ys;

    for (std::size_t i = 0; i < b.size(); ++i) {
        Box& p = b[i];
        if (p.fixed)
            continue;

        const auto inside = [&](float x, float y) {
            const float hw = halfW(p, x, r), hh = halfH(p, x, y, r);
            return std::fabs(x) + hw + r.margin <= r.W / 2 + .01f &&
                   y - hh >= -r.H / 2 + r.top - .01f && y + hh + r.margin <= r.H / 2 + .01f;
        };
        const auto free = [&](float x, float y) {
            if (!inside(x, y))
                return false;
            const float hw = halfW(p, x, r), hh = halfH(p, x, y, r);
            for (const std::size_t j : placed) {
                const Box& q = b[j];
                if (std::fabs(q.x - x) < halfW(q, r) + hw + r.gap - .01f &&
                    std::fabs(q.y - y) < halfH(q, r) + hh + r.gap - .01f)
                    return false;
            }
            return true;
        };

        const Range a  = rangeOf(p, r);
        const float sx = std::clamp(p.x, a.x0, std::max(a.x0, a.x1));
        const float sy = std::clamp(p.y, a.y0, std::max(a.y0, a.y1));
        if (free(sx, sy)) {
            p.x = sx;
            p.y = sy;
            placed.push_back(i);
            continue;
        }

        // Where it is, drawn a little towards its owner.
        float tx = sx, ty = sy;
        if (p.owner >= 0) {
            const Box& o = b[static_cast<std::size_t>(p.owner)];
            tx           = (tx + .35f * o.x) / 1.35f;
            ty           = (ty + .35f * o.y) / 1.35f;
        }

        // The nearest free point among boxes lies on their edges or straight
        // beside the target, so those are the only ones to try. Its own size
        // depends on where it stands, hence the second look.
        const auto beside = [&](float edge, float side) {
            float x = edge + side * (p.hw + r.gap);
            for (int k = 0; k < 3; ++k)
                x = edge + side * (halfW(p, x, r) + r.gap);
            xs.push_back(x);
        };
        const auto above = [&](float edge, float side) {
            for (const float at : {tx, r.W / 2}) {
                float y = edge + side * (p.hh + r.gap);
                for (int k = 0; k < 3; ++k)
                    y = edge + side * (halfH(p, at, y, r) + r.gap);
                ys.push_back(y);
            }
        };
        xs.assign({tx, sx});
        ys.assign({ty, sy});
        beside(-r.W / 2 + r.margin - r.gap, 1);
        beside(r.W / 2 - r.margin + r.gap, -1);
        above(-r.H / 2 + r.top - r.gap, 1);
        above(r.H / 2 - r.margin + r.gap, -1);
        for (const std::size_t j : placed) {
            const Box& q = b[j];
            beside(q.x - halfW(q, r), -1);
            beside(q.x + halfW(q, r), 1);
            above(q.y - halfH(q, r), -1);
            above(q.y + halfH(q, r), 1);
        }

        // Outwards from the target, so that both loops end at the first spot that
        // is further away than the best one.
        const auto nearest = [](std::vector<float>& v, float to) {
            std::sort(v.begin(), v.end(), [to](float a1, float a2) {
                return std::fabs(a1 - to) < std::fabs(a2 - to);
            });
        };
        nearest(xs, tx);
        nearest(ys, ty);
        float best = 1e30f;
        p.x        = sx;
        p.y        = sy;
        for (const float x : xs) {
            const float dx = (x - tx) * (x - tx);
            if (dx >= best)
                break;
            for (const float y : ys) {
                const float d = dx + (y - ty) * (y - ty);
                if (d >= best)
                    break;
                if (free(x, y)) {
                    best = d;
                    p.x  = x;
                    p.y  = y;
                }
            }
        }
        homeless += best > 1e29f;
        placed.push_back(i);
    }
    return homeless;
}

int spread(std::vector<Box>& b, bool few, const Room& r)
{
    if (b.empty())
        return 0;

    for (int pass = 0; pass < 3; ++pass) {
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (const Box& q : b) {
            x0 = std::min(x0, q.x - halfW(q, r));
            x1 = std::max(x1, q.x + halfW(q, r));
            y0 = std::min(y0, q.y - halfH(q, r));
            y1 = std::max(y1, q.y + halfH(q, r));
        }
        const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
        const float sx = std::clamp((r.W - 2 * r.margin - 82) / (x1 - x0), .8f, few ? 1.f : 1.35f);
        const float sy =
            std::clamp((r.H - r.top - r.margin - 46) / (y1 - y0), .8f, few ? 1.f : 1.25f);
        for (Box& q : b) {
            q.x     = (q.x - cx) * sx;
            q.y     = (q.y - cy) * sy + (r.top - 40) / 2;
            q.pull  = 0;
            q.fixed = false;
        }
        Room inner = r;
        inner.W -= 60;
        relax(b, 700, inner);
    }
    return pack(b, r);
}

} // namespace cx::wet
