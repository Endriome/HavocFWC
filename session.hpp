#pragma once
// Drives PlayLayer tick by tick: scanning a macro for windows, and replaying it with the counter.
#include "hud.hpp"
#include "recorder.hpp"
#include "scan.hpp"
#include "ui.hpp"

#include <Geode/Geode.hpp>

#include <array>
#include <coroutine>
#include <optional>
#include <vector>

namespace hfw {

// A job that can pause between ticks, so scanning never freezes the game.
class Job {
public:
    struct promise_type {
        Job get_return_object() { return Job(std::coroutine_handle<promise_type>::from_promise(*this)); }
        std::suspend_always initial_suspend() noexcept { return {}; }
        std::suspend_always final_suspend() noexcept { return {}; }
        std::suspend_always yield_value(int) noexcept { return {}; }
        void return_void() {}
        void unhandled_exception() { std::terminate(); }
    };
    Job() = default;
    explicit Job(std::coroutine_handle<promise_type> h) : m_h(h) {}
    Job(Job&& o) noexcept : m_h(std::exchange(o.m_h, {})) {}
    Job& operator=(Job&& o) noexcept { std::swap(m_h, o.m_h); return *this; }
    ~Job() { if (m_h) m_h.destroy(); }
    bool resume() { // false once finished
        if (!m_h || m_h.done()) return false;
        m_h.resume();
        return !m_h.done();
    }
private:
    std::coroutine_handle<promise_type> m_h;
};

class Session {
public:
    static Session& get();

    // Starts on the next game update. Play and Record scan first if there's no saved result.
    // A result can come along with the macro, as it does from a .fwc file.
    void request(Macro macro, Goal goal, bool rescan = false, std::optional<Scan> known = {});
    void replay(Goal goal);              // from the results screen
    void stop(bool resetLevel = true);
    void forgetLayer(PlayLayer* layer);  // the level is closing

    bool active() const { return m_mode != Mode::Off; }
    bool scanning() const { return m_mode == Mode::Scan; }
    bool frozen() const { return m_mode == Mode::Results; }
    bool playing() const { return m_mode == Mode::Play; }
    bool stepping() const { return m_stepping; }
    bool owns(void const* layer) const { return active() && static_cast<void const*>(m_layer) == layer; }
    bool pendingFor(PlayLayer* layer) const { return m_pending && layer && layer->m_started && !layer->m_isPaused; }
    bool wantsPostUpdate() const;
    bool holdCamera(float& dt);          // true if this camera update can wait for the frame's last tick
    double tickDelta() const { return m_tickDelta; }
    double tps() const { return m_macro.tps; }
    Recorder& recorder() { return m_recorder; }

    // Called from the hooks.
    void begin(PlayLayer* layer);
    void update(float dt);
    void feedInputs();
    void playerDied() { m_dead = true; }
    void levelFinished() { m_finished = true; }
    void attemptReset();                 // the game restarted the level while we were replaying
    void replayFinished();
    void replayDied();

    static std::optional<Scan> loadScan(Macro const& macro, GJGameLevel* level);

private:
    enum class Mode { Off, Scan, Results, Play };
    struct PathPoint { float x = 0, y = 0, y2 = 0; double vy = 0; bool set = false; };
    struct Held {
        std::map<int, bool> buttons;
        bool jumpBuffered = false, wasJumpBuffered = false, stateJumpBuffered = false, statePreJump = false;
        bool left = false, right = false;
    };
    struct SaveState {
        geode::Ref<CheckpointObject> checkpoint;
        int64_t tick = 0;
        size_t cursor = 0;
        bool jumping = false;
        int clicks = 0;
        Held p1, p2;
    };

    int64_t tick() const { return static_cast<int64_t>(m_layer->m_gameState.m_currentProgress / 2); }
    int64_t ticks(double seconds) const { return static_cast<int64_t>(seconds * m_macro.tps); }
    bool step(bool visuals);
    void apply(Input const& in);
    void toStart();
    void useInputs(std::vector<Input> const* list, size_t cursor) { m_inputs = list; m_cursor = cursor; }
    SaveState capture();
    SaveState beginning() const { return {}; }   // no checkpoint: replay from the very start
    void restore();
    PathPoint here() const;
    bool onPath() const;
    bool rejoined() const;
    int64_t checkUntil(size_t action, Trial const& trial) const;
    bool survives(size_t action, Trial const& trial, bool compare);
    double percentNow() const;
    Job scanJob();
    void finishScan();
    void beginPlay(bool record);
    void fail(std::string const& message);
    void takeOver();
    void handBack();
    void setMuted(bool muted);

    Mode m_mode = Mode::Off;
    std::optional<Macro> m_pending;
    std::optional<Scan> m_known;
    Goal m_goal = Goal::Scan;
    bool m_rescan = false;

    PlayLayer* m_layer = nullptr;
    Macro m_macro;
    Scan m_scan;
    std::vector<int> m_windowOf;         // input index -> m_scan.windows index, or -1
    bool m_twoPlayer = false;

    std::vector<Input> const* m_inputs = nullptr;
    std::vector<Input> m_moved;
    size_t m_cursor = 0;

    bool m_stepping = false, m_visuals = false, m_dead = false, m_finished = false;
    double m_tickDelta = 1.0 / 240.0, m_debt = 0.0;
    bool m_fast = false;
    float m_cameraDebt = 0.f;
    struct { int trials = 0; int64_t ticks = 0; double restoring = 0.0, total = 0.0; } m_cost;

    std::vector<Action> m_actions;
    std::vector<PathPoint> m_path;
    std::vector<double> m_percents;      // where in the level each action happens
    int64_t m_lastGoodTick = 0;
    std::optional<SaveState> m_state;
    Job m_job;
    std::string m_error;

    std::array<int, kBuckets.size()> m_shown{};
    int m_clicksShown = 0;
    geode::Ref<Hud> m_hud;
    geode::Ref<cocos2d::CCNode> m_markers;
    geode::Ref<ScanPopup> m_popup;
    Recorder m_recorder;
    double m_outro = 0.0;

    struct { bool taken = false, testMode = false, clickBetweenSteps = false, practice = false; std::optional<bool> cbf; } m_before;
};

} // namespace hfw
