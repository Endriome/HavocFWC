#pragma once
// Finds how far each click can move. The game itself answers "does the player survive?".
#include "buckets.hpp"
#include "macro.hpp"

#include <algorithm>
#include <functional>
#include <map>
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
};

inline std::vector<Action> collectActions(Macro const& m, bool twoPlayer) {
    std::vector<Action> out;
    std::map<int, int64_t> last; // per button (and player in 2-player levels)
    for (size_t i = 0; i < m.inputs.size(); ++i) {
        auto const& in = m.inputs[i];
        int key = in.button * 2 + (twoPlayer && in.player2 ? 1 : 0);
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

struct Move { size_t input; int64_t delta; };

// Runs the macro around one action with some inputs moved. True if the player survives.
using Survives = std::function<bool(std::vector<Move> const&)>;

class WindowFinder {
public:
    WindowFinder(std::vector<Action> const& actions, double tps, Survives survives)
        : m_a(actions), m_tps(tps), m_survives(std::move(survives)) {}

    int64_t reach() const { return static_cast<int64_t>(std::ceil(kMaxWindow * m_tps / 240.0)); }

    Window find(size_t index) const {
        auto const& a = m_a[index];
        Window w;
        w.input = a.input;
        w.down = a.down;

        auto early = side(a, -1, reach());
        auto width = [&](int64_t ticks) { return static_cast<double>(ticks) * 240.0 / m_tps; };
        if (early.ticks >= reach()) return w;
        auto late = side(a, +1, reach() - early.ticks);

        w.frames = width(early.ticks + late.ticks + 1);
        // If neither direction ever killed the player, this input has no timing to measure.
        w.counted = !(early.open && late.open) && bucketFor(w.frames) >= 0;
        return w;
    }

private:
    struct Side { int64_t ticks; bool open; };

    std::vector<Action> const& m_a;
    double m_tps;
    Survives m_survives;

    Action const* at(int64_t i) const { return i == kNone ? nullptr : &m_a[static_cast<size_t>(i)]; }

    Side side(Action const& a, int dir, int64_t cap) const {
        auto* prev = at(a.prev);
        auto* next = at(a.next);
        constexpr int64_t kFar = int64_t{1} << 50;

        // Moving it alone must not cross its neighbours. A press may also carry its release
        // with it, because a player who taps late lets go late too.
        int64_t alone, held = -1;
        if (dir < 0) {
            alone = a.tick - (prev ? prev->tick : 0) - 1;
            if (a.down && next) held = alone;
        } else {
            alone = next ? next->tick - a.tick - 1 : kFar;
            if (a.down && next) {
                auto* after = at(next->next);
                held = after ? after->tick - next->tick - 1 : kFar;
            }
        }
        int64_t limit = std::min(cap, std::max<int64_t>({alone, held, 0}));

        auto alive = [&](int64_t s) {
            if (s <= alone && m_survives({{a.input, dir * s}})) return true;
            return s <= held && m_survives({{a.input, dir * s}, {next->input, dir * s}});
        };

        // Walk outwards one 240 Hz frame at a time, then pin the edge to the exact tick.
        int64_t step = std::max<int64_t>(1, std::llround(m_tps / 240.0));
        int64_t good = 0;
        while (good < limit) {
            int64_t s = std::min(good + step, limit);
            if (alive(s)) { good = s; continue; }
            int64_t bad = s;
            while (bad - good > 1) {
                int64_t mid = good + (bad - good) / 2;
                (alive(mid) ? good : bad) = mid;
            }
            return {good, false};
        }
        return {good, true};
    }
};

} // namespace hfw
