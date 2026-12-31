#include "../src/macro.hpp"
#include "../src/window.hpp"
#include <cstdio>
#include <cstdlib>
using namespace hfw;
static int fails = 0;
#define CHECK(x) do { if (!(x)) { ++fails; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

// Survives while every action stays inside its allowed [lo, hi] range.
struct Fake {
    Macro m; std::vector<std::pair<int64_t,int64_t>> ok;
    Window run(size_t i, bool two = false) {
        auto acts = collectActions(m, two);
        return WindowFinder(acts, m.tps, [&](std::vector<Move> const& mv) {
            for (auto& x : mv) { auto t = m.inputs[x.input].frame + x.delta; if (t < ok[x.input].first || t > ok[x.input].second) return false; }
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
    // short tap: the press can only move late if its release goes with it
    f.m.inputs = {{100,1,false,true},{101,1,false,false},{200,1,false,true},{220,1,false,false}};
    f.ok = {{98,104},{0,inf},{200,200},{0,inf}};
    CHECK(f.run(0).frames == 7);
    // 2304 TPS: 5 ticks is about half a 240 Hz frame, 48 ticks is exactly 5
    f.m.tps = 2304; f.ok = {{98,102},{0,inf},{0,inf},{0,inf}};
    CHECK(std::abs(f.run(0).frames - 5*240.0/2304) < 1e-9 && bucketFor(f.run(0).frames) == 0);
    f.m.inputs = {{5000,1,false,true},{6000,1,false,false}}; f.ok = {{4977,5024},{0,inf}};
    CHECK(f.run(0).frames == 5.0);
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
