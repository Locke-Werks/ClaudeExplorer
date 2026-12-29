#pragma once

#include "draw/core.h"

#include <cmath>
#include <vector>

// How things move, for every look. The rules are in the design, section Motion.
//
// All of it follows from the clock and the scene, without a state from frame to
// frame: a dropped frame changes nothing, and any moment can be drawn alone.
namespace cx::wet {

// ---------------------------------------------------------------- envelopes
// `age` in seconds, below 0 is before it happened. `u` runs from 0 to 1.

inline float sat(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

// Up within `attack`, then it falls off. 1 at its peak.
inline float hit(float age, float attack, float decay)
{
    if (age < 0)
        return 0;
    const float u = age / attack;
    return u < 1 ? u * (2 - u) : std::exp(-(age - attack) * decay);
}

// A struck spring: starts at 0, swings and dies. For recoil and wobble.
inline float ringing(float age, float hz, float decay)
{
    return age < 0 ? 0 : std::sin(age * hz * kTau) * std::exp(-age * decay);
}

// Goes past its end and comes back. For what arrives.
inline float over(float u, float by = 1.9f)
{
    u = sat(u) - 1;
    return u * u * ((by + 1) * u + by) + 1;
}

inline float in3(float u)
{
    u = sat(u);
    return u * u * u;
}
inline float out3(float u)
{
    u = 1 - sat(u);
    return 1 - u * u * u;
}

inline float breathe(double t, float seconds, float phase = 0)
{
    return ease(.5f + .5f * static_cast<float>(std::sin(t * kTau / seconds + phase)));
}

// Many calls of one session share their light.
inline float crowdLight(std::size_t calls)
{
    return calls <= 120 ? 1.f : std::pow(120.f / static_cast<float>(calls), .7f);
}

// ------------------------------------------------------------------- events

// An event of the scene as it is to be shown.
struct Beat {
    EventKind kind = EventKind::CallStarts;
    float     age  = 0;       // seconds since it began on screen, never below 0
    int       session = -1;   // where it strikes: the receiver for MessageLands
    int       from    = -1;   // the sender of a message
    int       agent   = -1;
    Key       subject = 0;
    std::int64_t atMs = 0;       // of its record
    bool      front   = true;    // false for a call that shares the front of another
    // How much of its light, particles and front it gets. One big moment leads in the
    // whole picture, others that start with it run their course at less strength. This
    // also keeps a burst of events from flickering, so every look multiplies by it.
    float     room    = 1;
    // For calls and results: how much a whole session may light up for it. Below 1 when
    // the last one of the same session was a moment ago.
    float     flash   = 1;
};

// Louder is higher. Rests, charges and launches are only the way to something.
int loudness(EventKind k);

// The room of a past message. Far below the .4 that a live one gets when it follows
// another, or the two would look alike.
inline constexpr float kPastRoom = .12f;

// The room of a message that began to charge, while it charges and flies: that of its
// launch, and from the impact on that of its impact.
float roomOf(const std::vector<Beat>& all, Key message);

// All that has begun, oldest first. Two big moments of one session come one after
// the other: the second waits until the first has struck, at most a second.
//
// A past message has its launch in here, with kPastRoom, and nothing else. It changes
// nothing about the others.
std::vector<Beat> beats(const Scene& s, std::int64_t now);

// The youngest of a kind at a session or, with `subject`, about one thing. Null
// when there is none.
const Beat* newest(const std::vector<Beat>& all, EventKind k, int session, Key subject = 0);

// ----------------------------------------------------------------- messages

struct FlightTime {
    float charge = 0;    // 0 to 1, how far the sender has gathered light
    float head   = 0;    // where the head is on the path: slow off the mark, then fast
    float launch = -1;   // seconds since it left, below 0 before
    float landed = -1;   // seconds since the impact, below 0 before
};
FlightTime flightTime(std::int64_t ageMs);

} // namespace cx::wet
