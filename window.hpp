#pragma once
// Finds how far each click can move. The game itself answers "does the player survive?".
#include "buckets.hpp"
#include "macro.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <tuple>
#include <vector>

namespace hfw {

inline constexpr int64_t kNone = -1;

// One real change of a button: a press that wasn't already held, or a release that was.
// Eclipse macros contain repeats of both, which do nothing and aren't clicks.
struct Action {
    size_t input = 0;       // index into Macro::inputs
    int64_t tick = 0;
    bool down = false;
    int64_t prev = kNone;   // index of the opposite action before / after it
    int64_t next = kNone;
};

struct Window {
    size_t input = 0;
    bool down = true;
    double frames = 0.0;     // width in 240ths of a second
    bool counted = false;    // false: too wide, or its timing never mattered
    bool verified = true;    // false: the game didn't replay this spot consistently
    int64_t early = 0;       // ticks it can move each way
    int64_t late = 0;
    bool openEarly = false;  // that side ended without a death
    bool openLate = false;
    double time = 0.0;       // seconds into the level
    double percent = 0.0;    // through the level
    double precision = 0.0;  // running precision after this click (see precision.hpp)
    double gain = 0.0;       // how much of it this click added
    int together = 1;        // clicks that have to happen in this one's 1/240 s, itself included
    double difficulty = 0.0; // percent of the level's difficulty met once this click is done

    double seconds() const { return frames / 240.0; }
    double hertz() const { return frames > 0.0 ? 240.0 / frames : 0.0; }
};

// The window with a ! for every extra click in the same frame: "1!!" is three clicks in one.
inline std::string swiftText(Window const& w) {
    auto extra = std::max(0, w.together - 1);
    auto text = windowText(w.frames);
    return extra > 9 ? text + "!x" + std::to_string(extra) : text + std::string(static_cast<size_t>(extra), '!');
}

// "1! frame", "6 frames"
inline std::string framesText(Window const& w) {
    return swiftText(w) + (windowText(w.frames) == "1" ? " frame" : " frames");
}

inline int buttonKey(Input const& in, bool twoPlayer) {
    return in.button * 2 + (twoPlayer && in.player2 ? 1 : 0);
}

inline std::vector<Action> collectActions(Macro const& m, bool twoPlayer) {
    std::vector<Action> out;
    std::map<int, int64_t> last; // per button (and player in 2-player levels)
    for (size_t i = 0; i < m.inputs.size(); ++i) {
        auto const& in = m.inputs[i];
        int key = buttonKey(in, twoPlayer);
        auto it = last.find(key);
        bool held = it != last.end() && out[static_cast<size_t>(it->second)].down;
        if (held == in.down) continue;
        Action a{i, in.frame, in.down, it == last.end() ? kNone : it->second, kNone};
        auto index = static_cast<int64_t>(out.size());
        if (a.prev != kNone) out[static_cast<size_t>(a.prev)].next = index;
        out.push_back(a);
        last[key] = index;
    }
    return out;
}

// One "what if": this action happens `shift` ticks away from where the macro has it.
struct Trial {
    int64_t shift = 0;
    bool carry = false;      // the press takes its release along
    bool recover = false;    // also play on through the next click...
    int64_t nextShift = 0;   // ...which the player makes this many ticks off to compensate
};

inline int64_t follower(std::vector<Action> const& a, size_t i) { // next action of the same kind
    auto n = a[i].next;
    return n == kNone ? kNone : a[static_cast<size_t>(n)].next;
}

// The macro's inputs from `from` up to `lastFrame`, as they'd be in that trial. Inputs in the way
// are pushed along, the way a player who clicks early has also let go of the last click early.
// `settled`, if given, gets the last tick at which the trial's inputs still differ from the macro's.
inline std::vector<Input> applyTrial(Macro const& m, std::vector<Action> const& actions, bool twoPlayer,
    size_t index, Trial const& t, size_t from, int64_t lastFrame, int64_t* settled = nullptr) {
    auto const& a = actions[index];
    int key = buttonKey(m.inputs[a.input], twoPlayer);
    int64_t moved = a.tick + t.shift;
    int64_t end = moved; // last tick the moved click occupies
    size_t carried = SIZE_MAX, again = SIZE_MAX, againUp = SIZE_MAX;
    if (t.carry && a.next != kNone) {
        carried = actions[static_cast<size_t>(a.next)].input;
        end = std::max(moved, actions[static_cast<size_t>(a.next)].tick + t.shift);
    }
    if (t.recover && t.nextShift != 0) {
        if (auto n = follower(actions, index); n != kNone) {
            auto const& next = actions[static_cast<size_t>(n)];
            again = next.input;
            if (next.next != kNone) againUp = actions[static_cast<size_t>(next.next)].input;
        }
    }

    std::vector<Input> out;
    int64_t floor = INT64_MIN;
    if (settled) *settled = 0;
    for (size_t i = from; i < m.inputs.size(); ++i) {
        auto in = m.inputs[i];
        if (in.frame > lastFrame) break;
        if (buttonKey(in, twoPlayer) == key) {
            if (i == a.input) in.frame = moved;
            else if (i == carried) in.frame = end;
            else if (i < a.input) in.frame = std::min(in.frame, moved);
            else {
                if (i == again || i == againUp) in.frame += t.nextShift;
                in.frame = std::max(in.frame, end);
            }
            if (i >= a.input) floor = in.frame = std::max(in.frame, floor); // never out of order
            if (settled && in.frame != m.inputs[i].frame) *settled = std::max({*settled, in.frame, m.inputs[i].frame});
        }
        out.push_back(in);
    }
    std::ranges::stable_sort(out, {}, &Input::frame);
    return out;
}

using Survives = std::function<bool(Trial const&)>;

class WindowFinder {
public:
    WindowFinder(std::vector<Action> const& actions, double tps, bool recovery, Survives survives)
        : m_a(actions), m_tps(tps), m_recovery(recovery), m_survives(std::move(survives)) {}

    int64_t reach() const { return static_cast<int64_t>(std::ceil(kMaxWindow * m_tps / 240.0)); }

    Window find(size_t index) {
        m_known.clear();
        auto const& a = m_a[index];
        Window w;
        w.input = a.input;
        w.down = a.down;

        auto early = side(index, -1, reach());
        w.early = early.ticks;
        w.openEarly = early.open;
        w.frames = width(w.early + 1);
        if (early.ticks >= reach()) return w;
        auto late = side(index, +1, reach() - early.ticks);
        w.late = late.ticks;
        w.openLate = late.open;
        w.frames = width(w.early + w.late + 1);
        // If neither direction ever killed the player, this input has no timing to measure.
        w.counted = !(early.open && late.open) && bucketFor(w.frames) >= 0;
        return w;
    }

private:
    struct Side { int64_t ticks; bool open; };

    std::vector<Action> const& m_a;
    double m_tps;
    bool m_recovery;
    Survives m_survives;
    mutable std::map<std::tuple<int64_t, bool, bool, int64_t>, bool> m_known; // answers for this action

    bool ask(Trial const& t) const {
        std::tuple key{t.shift, t.carry, t.recover, t.nextShift};
        if (auto it = m_known.find(key); it != m_known.end()) return it->second;
        return m_known[key] = m_survives(t);
    }

    double width(int64_t ticks) const { return static_cast<double>(ticks) * 240.0 / m_tps; }

    // Alive when the next click of this kind is due, with or without the release coming along.
    bool alive(size_t index, int64_t shift) const {
        if (ask({shift, false})) return true;
        return m_a[index].down && m_a[index].next != kNone && ask({shift, true});
    }

    // Alive isn't enough if you're already doomed: some timing of the next click has to work too.
    bool recoverable(size_t index, int64_t shift) const {
        if (!m_recovery || follower(m_a, index) == kNone) return true;
        double unit = std::max(1.0, m_tps / 240.0);
        for (bool carry : {false, true}) {
            if (carry && !m_a[index].down) break;
            if (!ask({shift, carry})) continue;
            // A player corrects by about as much as they were off, so try that before a wider sweep.
            for (int64_t next : {int64_t{0}, shift, -shift, shift / 2, -shift / 2, 2 * shift, -2 * shift})
                if (ask({shift, carry, true, next})) return true;
            for (double f : {1.0, -1.0, 2.0, -2.0, 4.0, -4.0, 7.0, -7.0, 11.0, -11.0})
                if (ask({shift, carry, true, std::llround(f * unit)})) return true;
        }
        return false;
    }

    Side side(size_t index, int dir, int64_t cap) const {
        auto const& a = m_a[index];
        // The level's start and, for a release, the presses around it are hard stops.
        int64_t limit = cap;
        if (dir < 0) limit = std::min(limit, a.tick - 1);
        if (!a.down) {
            if (dir < 0 && a.prev != kNone) limit = std::min(limit, a.tick - m_a[static_cast<size_t>(a.prev)].tick);
            if (dir > 0 && a.next != kNone) limit = std::min(limit, m_a[static_cast<size_t>(a.next)].tick - a.tick);
        }
        limit = std::max<int64_t>(limit, 0);

        // Walk outwards one 240 Hz frame at a time, then pin the edge to the exact tick.
        int64_t step = std::max<int64_t>(1, std::llround(m_tps / 240.0));
        int64_t good = 0;
        bool open = true;
        while (good < limit) {
            int64_t s = std::min(good + step, limit);
            if (alive(index, dir * s)) { good = s; continue; }
            open = false;
            int64_t bad = s;
            while (bad - good > 1) {
                int64_t mid = good + (bad - good) / 2;
                (alive(index, dir * mid) ? good : bad) = mid;
            }
            break;
        }
        // Come back in past any timings that only postpone the death.
        while (good > 0 && !recoverable(index, dir * good)) {
            open = false;
            int64_t back = std::max<int64_t>(0, good - step);
            int64_t bad = good;
            good = back;
            if (good > 0 && !recoverable(index, dir * good)) continue;
            while (bad - good > 1) {
                int64_t mid = good + (bad - good) / 2;
                (recoverable(index, dir * mid) ? good : bad) = mid;
            }
            break;
        }
        return {good, open};
    }
};

} // namespace hfw
