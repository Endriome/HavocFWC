#include "../src/macro.hpp"
#include "../src/window.hpp"
#include "../src/fwc.hpp"
#include "../src/precision.hpp"
#include <cstdio>
#include <cstdlib>
using namespace hfw;
static int fails = 0;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

// Survives while every action stays inside its allowed [lo, hi] range, judged like the game would:
// from the final list of inputs, up to the moment the next click of the same kind is due.
static Window solve(std::vector<Action> const& acts, double tps, bool recovery, size_t i, std::function<bool(Trial const&)> const& game) {
    auto until = [&](size_t k, int64_t shift) -> int64_t { auto n = follower(acts, k); return std::max<int64_t>(acts[k].tick + shift, n == kNone ? int64_t{1} << 40 : acts[static_cast<size_t>(n)].tick); };
    WindowFinder f(acts, tps, recovery, until);
    f.begin(i);
    for (;;) {
        if (auto w = f.work()) return *w;
        auto t = f.trial();
        // Lives on, dies only after the next click was due, or dies before that.
        f.answer({game(t) ? kSurvived : t.recover && game({t.shift, t.carry}) ? until(i, t.shift) + 40 : until(i, t.shift), 0});
    }
}
struct Fake {
    Macro m; std::vector<std::pair<int64_t,int64_t>> ok; int runs = 0;
    Window run(size_t i, bool two = false, bool recovery = false) {
        auto acts = collectActions(m, two);
        return solve(acts, m.tps, recovery, i, [&](Trial const& t) {
            ++runs;
            int64_t settled = -1;
            auto list = applyTrial(m, acts, two, i, t, 0, 1ll << 40, &settled);
            for (size_t k = 0; k < list.size(); ++k) // after `settled` nothing may differ any more
                CHECK(list[k].frame == m.inputs[k].frame || (settled >= list[k].frame && settled >= m.inputs[k].frame));
            CHECK(list.size() == m.inputs.size());
            for (size_t k = 1; k < list.size(); ++k) CHECK(list[k-1].frame <= list[k].frame && list[k-1].down != list[k].down);
            size_t until = i + (t.recover ? 3 : 1);
            for (size_t k = 0; k < list.size() && k < until; ++k)
                if (list[k].frame < ok[k].first || list[k].frame > ok[k].second) return false;
            return true;
        });
    }
};

int main(int argc, char** argv) {
    constexpr int64_t inf = 1ll << 40;
    // bucket edges, exactly as the ranges were asked for
    double edge[][2] = {{0.1,0},{1,0},{1.1,1},{2,1},{3,2},{4,3},{5,4},{7,4},{8,5},{10,5},{11,6},{18,6},{19,7},{23,7},{24,8},{30,8},{31,-1}};
    for (auto& e : edge) CHECK(bucketFor(e[0]) == (int)e[1]);
    CHECK(windowText(6) == "6"); CHECK(windowText(0.5208) == "0.5");

    std::string err;
    Fake f; f.m.tps = 240;
    f.m.inputs = {{100,1,false,true},{120,1,false,false},{200,1,false,true},{220,1,false,false}};
    f.ok = {{100,100},{0,inf},{197,202},{0,inf}};
    CHECK(f.run(0).frames == 1 && f.run(0).counted);          // frame perfect
    CHECK(f.run(2).frames == 6 && bucketFor(f.run(2).frames) == 4);
    CHECK(!f.run(1).counted);                                 // release that doesn't matter
    // short tap: the press can move late past its own release
    f.m.inputs = {{100,1,false,true},{101,1,false,false},{200,1,false,true},{220,1,false,false}};
    f.ok = {{98,104},{0,inf},{200,200},{0,inf}};
    CHECK(f.run(0).frames == 7);
    // spam: neighbours one tick away must not shrink the window (v1.0 said 1 here)
    f.m.inputs = {{100,1,false,true},{101,1,false,false},{102,1,false,true},{103,1,false,false},{104,1,false,true},{105,1,false,false}};
    f.ok = {{0,inf},{0,inf},{99,105},{0,inf},{0,inf},{0,inf}};
    CHECK(f.run(2).frames == 7 && !f.run(2).openEarly && !f.run(2).openLate);
    // same-tick release and press, as Eclipse often records
    f.m.inputs = {{98,1,false,true},{100,1,false,false},{100,1,false,true},{102,1,false,false}};
    f.ok = {{0,inf},{0,inf},{98,101},{0,inf}};
    CHECK(f.run(2).frames == 4);
    // a release can't come before its own press or after the next one
    f.m.inputs = {{100,1,false,true},{103,1,false,false},{105,1,false,true},{120,1,false,false}};
    f.ok = {{0,inf},{0,104},{0,inf},{0,inf}};
    { auto w = f.run(1); CHECK(w.early == 3 && w.openEarly && w.late == 1 && !w.openLate && w.frames == 5 && w.counted); }
    // recovery: +5..+8 stays alive but leaves no way to make the next click
    f.m.inputs = {{100,1,false,true},{110,1,false,false},{200,1,false,true},{210,1,false,false}};
    {
        auto acts = collectActions(f.m, false);
        auto game = [&](Trial const& t) {
            if (t.shift < -2 || t.shift > 8) return false;
            return !t.recover || t.shift <= 4 || false;
        };
        CHECK(solve(acts, 240, false, 0, game).frames == 11);
        CHECK(solve(acts, 240, true, 0, game).frames == 7);
        auto fixable = [&](Trial const& t) { return t.shift >= -2 && t.shift <= 8 && (!t.recover || t.shift <= 4 || t.nextShift == 7); };
        CHECK(solve(acts, 240, true, 0, fixable).frames == 11);
        // at high TPS a correction can be a single tick, far finer than a 240 Hz frame
        auto tiny = [&](Trial const& t) { return t.shift >= -3 && t.shift <= 9 && (!t.recover || t.nextShift == -t.shift); };
        CHECK(solve(acts, 2400, true, 0, tiny).late == 9);
        int asked = 0;
        std::map<std::tuple<int64_t, bool, bool, int64_t>, int> seen;
        auto once = [&](Trial const& t) { ++asked; if (t.recover) CHECK(++seen[{t.shift, t.carry, t.recover, t.nextShift}] == 1); return std::abs(t.shift) < 5; };
        solve(acts, 240, true, 0, once);
        auto fine = [&](Trial const& t) { return t.shift >= -20 && t.shift <= 80 && (!t.recover || t.shift <= 37); };
        CHECK(solve(acts, 2400, true, 0, fine).late == 37); // exact tick at high TPS
    }
    // 2304 TPS: 5 ticks is about half a 240 Hz frame, 48 ticks is exactly 5
    f.m.inputs = {{100,1,false,true},{101,1,false,false},{900,1,false,true},{920,1,false,false}};
    f.m.tps = 2304; f.ok = {{98,102},{0,inf},{0,inf},{0,inf}};
    CHECK(std::abs(f.run(0).frames - 5*240.0/2304) < 1e-9 && bucketFor(f.run(0).frames) == 0);
    f.m.inputs = {{5000,1,false,true},{6000,1,false,false}}; f.ok = {{4977,5024},{0,inf}};
    CHECK(f.run(0).frames == 5.0);
    { auto w = f.run(0); CHECK(std::abs(w.hertz() - 48) < 1e-9 && std::abs(w.seconds() - 5/240.0) < 1e-12); }

    // precision: one click has a closed form, and more or tighter clicks never lower it
    {
        std::vector<Hurdle> h{{9.5, 2/240.0}};
        double L = solvePrecision(h, 1), p = std::erf(0.5 * h[0].window * L / std::numbers::sqrt2);
        CHECK(std::abs(10.0 / p / kGoal - 1) < 1e-3);
        double prev = 0;
        h.clear();
        for (int i = 0; i < 300; ++i) { h.push_back({1 + i * 0.2, (1 + i % 9) / 240.0}); double v = solvePrecision(h, h.size(), prev); CHECK(v >= prev); prev = v; }
        CHECK(std::abs(expectedClear(h, h.size(), prev) / kGoal - 1) < 1e-2);
        CHECK(std::abs(solvePrecision(h, h.size()) / prev - 1) < 1e-4); // same answer from scratch
        auto met = difficultySoFar(h, prev);
        CHECK(std::ranges::is_sorted(met) && met.front() > 0 && std::abs(met.back() - 100) < 1e-9);
        CHECK(met[9] - met[8] > 5 * (met[10] - met[9])); // a 1-frame click weighs far more than a 2-frame one
        for (auto& x : h) x.window /= 2;
        CHECK(std::abs(solvePrecision(h, h.size()) / prev - 2) < 1e-3); // half the window, twice the precision
        std::printf("300-click precision %.3f\n", prev);
    }
    // swift clicks
    {
        auto marks = [](double tps, std::vector<int64_t> presses, bool walk = false) {
            Macro m; m.tps = tps; Scan s;
            for (auto f : presses) for (bool down : {true, false}) {
                m.inputs.push_back({f, static_cast<uint8_t>(walk && f % 2 ? 3 : 1), false, down});
                Window w; w.input = m.inputs.size() - 1; w.down = down; w.frames = 1; w.counted = true; s.windows.push_back(w);
            }
            s.markSwift(m);
            std::string out;
            for (auto& w : s.windows) { if (w.down) out += swiftText(w) + " "; else CHECK(w.together == 1); }
            return out;
        };
        CHECK(marks(240, {5, 6, 7}) == "1 1 1 ");
        CHECK(marks(240, {5, 5, 6}) == "1! 1! 1 ");
        CHECK(marks(240, {5, 5, 5, 9, 9}) == "1!! 1!! 1!! 1! 1! ");
        CHECK(marks(2400, {15, 24, 25}) == "1! 1! 1 ");  // ten ticks to a frame
        CHECK(marks(60, {5, 6}) == "1 1 ");
        CHECK(marks(480, {4, 5}, true) == "1 1 ");       // walking
        CHECK(marks(240, {}).empty());
        CHECK(marks(240, std::vector<int64_t>(13, 5)).starts_with("1!x12 "));
        Window w; w.frames = 2; w.together = 2; CHECK(framesText(w) == "2! frames");
        w.frames = 1; CHECK(framesText(w) == "1! frame");
    }
    // .fwc: what goes in comes out, and no damaged or hostile file gets past the reader
    {
        Counter c;
        c.macro.fileName = "a \"test\" \xe2\x99\xa5"; c.macro.levelName = "L"; c.macro.levelID = 4000000000u; c.macro.tps = 2304; c.macro.duration = 3.5;
        c.macro.inputs = {{100,1,false,true},{100,1,true,false},{7000,2,false,true},{1ll << 39,3,true,true}};
        Window w; w.input = 2; w.frames = 0.52; w.counted = true; w.early = -1; w.late = 900; w.openLate = true; w.precision = 12.5; w.difficulty = 40;
        Window v; v.input = 3; v.verified = false; v.down = false;
        c.scan.windows = {w, v}; c.scan.precision = 99.25; c.scan.diedAt = 71.5; c.scan.fast = true;
        auto bytes = writeCounter(c);
        auto back = readCounter(bytes, err);
        CHECK(back && writeCounter(*back) == bytes);
        CHECK(back && back->macro.inputs[3].frame == 1ll << 39 && back->macro.inputs[1].player2 && back->scan.windows[0].late == 900 && back->scan.counts[0] == 1 && back->scan.unverified == 1);
        for (size_t n = 0; n < bytes.size(); ++n) CHECK(!readCounter({bytes.data(), n}, err));
        unsigned seed = 1;
        for (int i = 0; i < 200000; ++i) {
            auto b = bytes;
            for (int k = 0; k < 1 + i % 4; ++k) { seed = seed * 1103515245 + 12345; b[4 + (seed >> 8) % (b.size() - 4)] = static_cast<uint8_t>(seed >> 20); }
            if (auto r = readCounter(b, err)) for (auto& x : r->scan.windows) CHECK(x.input < r->macro.inputs.size() && (!x.counted || bucketFor(x.frames) >= 0));
        }
    }
    // repeats ignored; players merged outside 2-player levels
    f.m.inputs = {{1,1,false,false},{5,1,false,true},{5,1,true,true},{9,1,true,false},{9,1,false,false}};
    CHECK(collectActions(f.m, false).size() == 2); CHECK(collectActions(f.m, true).size() == 4);
    // a hand-built replay whose second input is stored 5 ticks *before* the first
    auto build = [](std::vector<uint64_t> packed) {
        std::vector<uint8_t> b{'G','D','R'};
        auto v = [&](uint64_t x) { do { b.push_back((x & 127) | (x > 127 ? 128 : 0)); x >>= 7; } while (x); };
        for (int i = 0; i < 4; ++i) v(i ? 0 : 2);          // version, tag, author, description
        for (int i = 0; i < 4; ++i) b.push_back(0);        // duration
        v(0); for (uint8_t x : {0x40,0x6E,0,0,0,0,0,0}) b.push_back(x); // 240.0
        for (int i = 0; i < 9; ++i) v(0);                  // seed .. extension size
        v(0); v(packed.size()); v(packed.size());
        for (auto p : packed) v(p);
        return b;
    };
    auto odd = parseMacro(build({uint64_t(100) << 1 | 1, uint64_t(-5) << 1}), err);
    CHECK(odd && odd->tps == 240 && odd->inputs.size() == 2 && odd->inputs[0].frame == 95 && odd->inputs[1].frame == 100);
    CHECK(!parseMacro(build({uint64_t(-5) << 1}), err));
    // damaged files must fail cleanly at every length
    for (int i = 1; i < argc; ++i) {
        auto m = loadMacro(argv[i], err);
        CHECK(m.has_value());
        if (!m) { std::printf("%s: %s\n", argv[i], err.c_str()); continue; }
        auto a = collectActions(*m, false);
        Scan sw; for (auto& x : a) { Window w; w.input = x.input; w.down = x.down; sw.windows.push_back(w); }
        sw.markSwift(*m); std::map<int, int> groups; for (auto& w : sw.windows) if (w.together > 1) ++groups[w.together];
        for (auto [size, n] : groups) std::printf("   %d frames with %d clicks\n", n / size, size);
        std::printf("%-46s %7.0f TPS %5zu inputs %5zu actions %6.1fs  [%s]\n", argv[i] + 30, m->tps, m->inputs.size(), a.size(), m->seconds(), m->levelName.c_str());
        FILE* fp = std::fopen(argv[i], "rb"); std::vector<uint8_t> b(700); b.resize(std::fread(b.data(), 1, 700, fp)); std::fclose(fp);
        for (size_t n = 0; n < b.size(); ++n) parseMacro({b.data(), n}, err);
        for (size_t n = 3; n < b.size(); ++n) { auto c = b; c[n] ^= 0xFF; parseMacro(c, err); }
    }
    std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
