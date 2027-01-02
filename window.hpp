#pragma once
// Finds how far each click can move. The game itself answers "does the player survive?".
#include "buckets.hpp"
#include "macro.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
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
    bool carry = false;      // the press takes its release along, or the release the next press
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

inline constexpr int64_t kSurvived = INT64_MAX;

// How a trial went: the tick the player died on, or kSurvived, and whether they were above (1) or
// below (-1) where the macro was at that tick. That tells an early click from a late one.
struct Fate {
    int64_t death = kSurvived;
    int side = 0;
};

// Searches for a click's window by asking for one trial at a time, so whoever plays them can take
// breaks. Every search runs from the top using the answers so far, until it needs one it hasn't got.
class WindowFinder {
public:
    // `aliveUntil(action, shift)`: the last tick that matters for just surviving a moved click.
    WindowFinder(std::vector<Action> const& actions, double tps, bool recovery, std::function<int64_t(size_t, int64_t)> aliveUntil)
        : m_a(actions), m_tps(tps), m_recovery(recovery), m_until(std::move(aliveUntil)) {}

    int64_t reach() const { return static_cast<int64_t>(std::ceil(kMaxWindow * m_tps / 240.0)); }

    void begin(size_t index) {
        m_index = index;
        m_known.clear();
    }
    // The finished window, or nothing if trial() has to be played first.
    std::optional<Window> work() {
        m_need.reset();
        m_warm = 0;
        auto w = this->find();
        if (m_need) return std::nullopt;
        return w;
    }
    Trial const& trial() const { return *m_need; }
    void answer(Fate fate) { m_known[key(*m_need)] = fate; }
    size_t asked() const { return m_known.size(); }

private:
    using Key = std::tuple<int64_t, bool, int64_t>; // shift, carry, nextShift
    struct Side { int64_t ticks; bool open; };

    static constexpr int kProbes = 5; // each way

    std::vector<Action> const& m_a;
    double m_tps;
    bool m_recovery;
    std::function<int64_t(size_t, int64_t)> m_until;
    size_t m_index = 0;
    std::map<Key, Fate> m_known;
    std::optional<Trial> m_need;
    int64_t m_warm = 0; // the correction that last worked

    static Key key(Trial const& t) { return {t.shift, t.carry, t.nextShift}; }
    bool recovers() const { return m_recovery && follower(m_a, m_index) != kNone; }
    double width(int64_t ticks) const { return static_cast<double>(ticks) * 240.0 / m_tps; }

    Fate fate(int64_t shift, bool carry, int64_t next) {
        if (m_need) return {0, 0}; // already stuck; what follows is thrown away
        if (auto it = m_known.find({shift, carry, next}); it != m_known.end()) return it->second;
        // If a run died before its inputs could differ from this one's, this one dies there too.
        for (auto it = m_known.lower_bound({shift, false, INT64_MIN}); it != m_known.end() && std::get<0>(it->first) == shift; ++it) {
            auto [s, otherCarry, otherNext] = it->first;
            if (it->second.death == kSurvived) continue;
            int64_t differ = INT64_MAX;
            if (carry != otherCarry) differ = std::min(differ, m_a[static_cast<size_t>(m_a[m_index].next)].tick + std::min<int64_t>(0, shift));
            if (next != otherNext) differ = std::min(differ, m_a[static_cast<size_t>(follower(m_a, m_index))].tick + std::min(next, otherNext));
            if (it->second.death < differ) return it->second;
        }
        m_need = Trial{shift, carry, recovers(), next};
        return {0, 0};
    }

    bool tryNext(int64_t shift, bool carry, int64_t next) {
        if (fate(shift, carry, next).death != kSurvived) return false;
        m_warm = next;
        return true;
    }

    // Is the level still beatable with this click moved? Staying alive isn't enough if you're already
    // doomed, and dying later on is fine if a slightly different next click would have saved you.
    bool beatable(int64_t shift, bool carry) {
        if (!recovers()) return fate(shift, carry, 0).death > m_until(m_index, shift); // alive when the next one is due
        // A player corrects by about as much as they were off, so try that before a wider sweep.
        for (int64_t next : {int64_t{0}, m_warm, shift, -shift, 2 * shift, -2 * shift})
            if (tryNext(shift, carry, next)) return true;
        // Then look coarsely from 20 frames early to 20 late, and close in wherever the player goes from
        // dying on one side to dying on the other. A next click that works has to be in between.
        double unit = std::max(1.0, m_tps / 240.0);
        std::array<int64_t, 2 * kProbes + 1> at{};
        std::array<Fate, 2 * kProbes + 1> got{};
        for (int k = 0; k <= kProbes; ++k)
            for (int sign : {1, -1}) {
                auto i = static_cast<size_t>(kProbes + sign * k);
                at[i] = std::llround(sign * k * 20.0 / kProbes * unit);
                if (tryNext(shift, carry, at[i])) return true;
                got[i] = fate(shift, carry, at[i]);
                if (m_need) return false;
            }
        int64_t finest = std::max<int64_t>(1, std::llround(unit / 8));
        for (size_t i = 0; i + 1 < at.size(); ++i) {
            auto lo = at[i], hi = at[i + 1];
            auto a = got[i], b = got[i + 1];
            while (hi - lo > finest && (a.side != b.side || a.side == 0)) {
                auto mid = lo + (hi - lo) / 2;
                if (tryNext(shift, carry, mid)) return true;
                auto m = fate(shift, carry, mid);
                if (m_need) return false;
                if (m.side == a.side) { lo = mid; a = m; }
                else { hi = mid; b = m; }
            }
        }
        return false;
    }

    // With or without the other half of the click (or the next press, for a release) coming along.
    bool works(int64_t shift) {
        return beatable(shift, false) || (!m_need && m_a[m_index].next != kNone && beatable(shift, true));
    }

    Window find() {
        auto const& a = m_a[m_index];
        Window w;
        w.input = a.input;
        w.down = a.down;
        auto early = side(-1, reach());
        w.early = early.ticks;
        w.openEarly = early.open;
        w.frames = width(w.early + 1);
        if (early.ticks >= reach() || m_need) return w;
        auto late = side(+1, reach() - early.ticks);
        w.late = late.ticks;
        w.openLate = late.open;
        w.frames = width(w.early + w.late + 1);
        // If neither direction ever killed the player, this input has no timing to measure.
        w.counted = !(early.open && late.open) && bucketFor(w.frames) >= 0;
        return w;
    }

    Side side(int dir, int64_t cap) {
        auto const& a = m_a[m_index];
        // The level's start and, for a release, the presses around it are hard stops.
        int64_t limit = cap;
        if (dir < 0) limit = std::min(limit, a.tick - 1);
        if (!a.down) {
            if (dir < 0 && a.prev != kNone) limit = std::min(limit, a.tick - m_a[static_cast<size_t>(a.prev)].tick);
            if (dir > 0 && a.next != kNone) limit = std::min(limit, m_a[static_cast<size_t>(a.next)].tick - a.tick);
        }
        limit = std::max<int64_t>(limit, 0);

        // Walk outwards one 240 Hz frame at a time, and pin the edge to the exact tick.
        int64_t step = std::max<int64_t>(1, std::llround(m_tps / 240.0));
        int64_t good = 0;
        m_warm = 0;
        while (good < limit) {
            int64_t s = std::min(good + step, limit);
            if (works(dir * s)) { good = s; continue; }
            if (m_need) return {good, false};
            for (int64_t bad = s; bad - good > 1;) {
                int64_t mid = good + (bad - good) / 2;
                (works(dir * mid) ? good : bad) = mid;
                if (m_need) return {good, false};
            }
            return {good, false};
        }
        return {good, true};
    }
};

} // namespace hfw
