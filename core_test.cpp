#include "../src/macro.hpp"
#include "../src/window.hpp"
#include "../src/precision.hpp"
#include <cstdio>
#include <cstdlib>
using namespace hfw;
static int fails = 0;
#define CHECK(x) do { if (!(x)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

// Survives while every action stays inside its allowed [lo, hi] range, judged like the game would:
// from the final list of inputs, up to the moment the next click of the same kind is due.
struct Fake {
    Macro m; std::vector<std::pair<int64_t,int64_t>> ok; int runs = 0;
    Window run(size_t i, bool two = false, bool recovery = false) {
        auto acts = collectActions(m, two);
        return WindowFinder(acts, m.tps, recovery, [&](Trial const& t) {
            ++runs;
            auto list = applyTrial(m, acts, two, i, t, 0, 1ll << 40);
            CHECK(list.size() == m.inputs.size());
            for (size_t k = 1; k < list.size(); ++k) CHECK(list[k-1].frame <= list[k].frame && list[k-1].down != list[k].down);
            size_t until = i + (t.recover ? 3 : 1);
            for (size_t k = 0; k < list.size() && k < until; ++k)
                if (list[k].frame < ok[k].first || list[k].frame > ok[k].second) return false;
            return true;
        }).find(i);
    }
};

int main(int argc, char** argv) {
    constexpr int64_t inf = 1ll << 40;
    // bucket edges, exactly as the ranges were asked for
    double edge[][2] = {{0.1,0},{1,0},{1.1,1},{2,1},{3,2},{4,3},{5,4},{7,4},{8,5},{10,5},{11,6},{18,6},{19,7},{23,7},{24,8},{30,8},{31,-1}};
    for (auto& e : edge) CHECK(bucketFor(e[0]) == (int)e[1]);
    CHECK(windowText(6) == "6"); CHECK(windowText(0.5208) == "0.5");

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
        CHECK(WindowFinder(acts, 240, false, game).find(0).frames == 11);
        CHECK(WindowFinder(acts, 240, true, game).find(0).frames == 7);
        auto fixable = [&](Trial const& t) { return t.shift >= -2 && t.shift <= 8 && (!t.recover || t.shift <= 4 || t.nextShift == 7); };
        CHECK(WindowFinder(acts, 240, true, fixable).find(0).frames == 11);
        auto fine = [&](Trial const& t) { return t.shift >= -20 && t.shift <= 80 && (!t.recover || t.shift <= 37); };
        CHECK(WindowFinder(acts, 2400, true, fine).find(0).late == 37); // exact tick at high TPS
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
    // repeats ignored; players merged outside 2-player levels
    f.m.inputs = {{1,1,false,false},{5,1,false,true},{5,1,true,true},{9,1,true,false},{9,1,false,false}};
    CHECK(collectActions(f.m, false).size() == 2); CHECK(collectActions(f.m, true).size() == 4);
    // a hand-built replay whose second input is stored 5 ticks *before* the first
    std::string err;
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
        std::printf("%-46s %7.0f TPS %5zu inputs %5zu actions %6.1fs  [%s]\n", argv[i] + 30, m->tps, m->inputs.size(), a.size(), m->seconds(), m->levelName.c_str());
        FILE* fp = std::fopen(argv[i], "rb"); std::vector<uint8_t> b(700); b.resize(std::fread(b.data(), 1, 700, fp)); std::fclose(fp);
        for (size_t n = 0; n < b.size(); ++n) parseMacro({b.data(), n}, err);
        for (size_t n = 3; n < b.size(); ++n) { auto c = b; c[n] ^= 0xFF; parseMacro(c, err); }
    }
    std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
