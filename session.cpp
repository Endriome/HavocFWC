#include "session.hpp"
#include "sounds.hpp"

#include <Geode/binding/FMODAudioEngine.hpp>
#include <asp/fs/std.hpp>
#include <Geode/binding/GJEffectManager.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <utility>

using namespace geode::prelude;

namespace hfw {

Session& Session::get() {
    static Session s;
    return s;
}

// ---------------------------------------------------------------- saved scans

// Goes up when the way of measuring changes.
static constexpr uint64_t kMethod = 4;

static asp::fs::Path scanFile(Macro const& m, GJGameLevel* level, uint64_t method = kMethod, char const* ending = ".json") {
    // Anything that would change the answer is part of the name.
    uint64_t h = m.hash;
    auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    mix(static_cast<uint64_t>(level->m_levelID.value()));
    mix(static_cast<uint64_t>(level->m_levelVersion));
    mix(std::hash<std::string>{}(std::string(level->m_levelString)));
    mix(method);
    mix(static_cast<uint64_t>(Mod::get()->getSettingValue<int64_t>("follow-through")));
    mix(Mod::get()->getSettingValue<bool>("recovery-check") ? 1 : 0);
    mix(Mod::get()->getSettingValue<bool>("count-releases") ? 1 : 0);
    return Mod::get()->getSaveDir() / "scans" / fmt::format("{:016x}{}", h, ending);
}

// `next` is the first action that hasn't been measured yet, for a scan that isn't finished.
static void storeScan(Scan const& scan, asp::fs::Path const& path, std::string const& name, double tps, std::string const& cost, size_t next = 0) {
    auto list = matjson::Value::array();
    for (auto const& w : scan.windows) {
        auto row = matjson::Value::array();
        for (auto v : {static_cast<double>(w.input), w.frames, static_cast<double>(w.early), static_cast<double>(w.late),
                 w.time, w.percent, w.precision, w.gain, w.difficulty})
            row.push(v);
        for (bool v : {w.down, w.counted, w.verified, w.openEarly, w.openLate}) row.push(v);
        list.push(std::move(row));
    }
    auto root = matjson::makeObject({{"macro", name}, {"tps", tps}, {"next", static_cast<double>(next)}, {"diedAt", scan.diedAt},
        {"length", scan.length}, {"precision", scan.precision}, {"fast", scan.fast}, {"cost", cost}, {"windows", std::move(list)}});
    (void)file::createDirectoryAll(Mod::get()->getSaveDir() / "scans");
    if (auto res = file::writeString(path, root.dump(matjson::NO_INDENTATION)); !res)
        log::warn("Couldn't save the scan: {}", res.unwrapErr());
}

static std::optional<Scan> readScan(asp::fs::Path const& path, Macro const& macro, size_t* next = nullptr) {
    auto json = file::readJson(path);
    if (!json) return std::nullopt;
    auto root = json.unwrap();
    if (next) *next = static_cast<size_t>(std::max(0.0, root["next"].asDouble().unwrapOr(0.0)));
    Scan scan;
    scan.diedAt = root["diedAt"].asDouble().unwrapOr(-1.0);
    scan.length = root["length"].asDouble().unwrapOr(0.0);
    scan.precision = root["precision"].asDouble().unwrapOr(0.0);
    scan.fast = root["fast"].isBool() ? root["fast"].asBool().unwrapOr(false) : std::clamp(static_cast<int>(root["fast"].asDouble().unwrapOr(0.0)), 0, 2);
    if (!root["windows"].isArray()) return std::nullopt;
    for (auto& row : root["windows"]) {
        if (!row.isArray() || row.size() != 14) return std::nullopt;
        auto num = [&](size_t i) { return row[i].asDouble().unwrapOr(0.0); };
        auto flag = [&](size_t i) { return row[i].asBool().unwrapOr(false); };
        Window w;
        w.input = static_cast<size_t>(std::max(0.0, num(0)));
        w.frames = num(1);
        w.early = static_cast<int64_t>(num(2));
        w.late = static_cast<int64_t>(num(3));
        w.time = num(4);
        w.percent = num(5);
        w.precision = num(6);
        w.gain = num(7);
        w.difficulty = num(8);
        w.down = flag(9);
        w.counted = flag(10) && bucketFor(w.frames) >= 0;
        w.verified = flag(11);
        w.openEarly = flag(12);
        w.openLate = flag(13);
        if (w.input >= macro.inputs.size()) return std::nullopt;
        scan.windows.push_back(w);
    }
    scan.tally();
    scan.markSwift(macro);
    return scan;
}

std::optional<Scan> Session::loadScan(Macro const& macro, GJGameLevel* level) {
    if (!level) return std::nullopt;
    if (auto scan = readScan(scanFile(macro, level), macro)) return scan;
    return readScan(scanFile(macro, level, 3), macro); // from before 1.3.1. Rescanning replaces it
}

// An unfinished scan is kept, so closing the game or pressing stop doesn't throw the work away.
void Session::keepProgress() {
    m_keptAt = std::chrono::steady_clock::now();
    if (m_nextAction == 0 || m_scan.windows.empty() || !m_layer) return;
    storeScan(m_scan, scanFile(m_macro, m_layer->m_level, kMethod, ".part"), m_macro.fileName, m_macro.tps, "unfinished", m_nextAction);
}

// ---------------------------------------------------------------- lifecycle

void Session::request(Macro macro, Goal goal, Look const& look, GJGameLevel* level, bool rescan, std::optional<Scan> known) {
    stop(false);
    m_look = look;
    m_target = level;
    m_asked = std::chrono::steady_clock::now();
    m_known = std::move(known);
    m_pending = std::move(macro);
    m_goal = goal;
    m_rescan = rescan;
}

static bool sameLevel(GJGameLevel* a, GJGameLevel* b) {
    if (a == b) return true;
    if (!a || !b || a->m_levelID.value() != b->m_levelID.value()) return false;
    return a->m_levelID.value() != 0 || a->m_levelName == b->m_levelName;
}

bool Session::pendingFor(PlayLayer* layer) {
    if (!m_pending || !layer) return false;
    // Started from a menu, but then another level was opened, or nothing happened for a while.
    if (!sameLevel(m_target, layer->m_level) || std::chrono::steady_clock::now() - m_asked > std::chrono::seconds(60)) {
        m_pending.reset();
        return false;
    }
    return layer->m_started && !layer->m_isPaused;
}

void Session::begin(PlayLayer* layer) {
    m_layer = layer;
    m_macro = std::move(*m_pending);
    m_pending.reset();
    m_error.clear();
    m_nextAction = 0;
    m_twoPlayer = layer->m_levelSettings && layer->m_levelSettings->m_twoPlayerMode;
    m_actions = collectActions(m_macro, m_twoPlayer);
    takeOver();

    if (!m_rescan) {
        if (auto saved = m_known ? std::exchange(m_known, {}) : loadScan(m_macro, layer->m_level)) {
            m_scan = std::move(*saved);
            m_mode = Mode::Scan;
            finishScan();
            return;
        }
    }
    m_known.reset();
    m_scan = {};
    m_mode = Mode::Scan;
    if (!m_look.counter && m_goal != Goal::Scan) return finishScan(); // nothing to measure it for
    m_keptAt = m_shownAt = std::chrono::steady_clock::now();
    pauseMusic(true);
    dressLevel(false);
    m_markers = CCNode::create();
    m_markers->setID("markers"_spr);
    m_layer->m_objectLayer->addChild(m_markers, 100000);
    m_view = ScanView::create();
    if (auto* scene = m_layer->getParent()) scene->addChild(m_view, m_layer->getZOrder() + 1);
    m_popup = ScanPopup::create(m_macro.fileName);
    m_popup->show();
    PlatformToolbox::showCursor();
    m_job = scanJob();
}

void Session::takeOver() {
    if (m_before.taken) return;
    m_before.taken = true;
    m_before.testMode = m_layer->m_isTestMode;
    m_before.practice = m_layer->m_isPracticeMode;
    m_before.clickBetweenSteps = m_layer->m_clickBetweenSteps;
    // Test mode keeps a replay from ever being saved as a completion or a new best.
    m_layer->m_isTestMode = true;
    m_layer->m_clickBetweenSteps = false;
    // Click Between Frames replaces the physics loop, so it has to rest while a macro runs.
    if (auto* cbf = Loader::get()->getLoadedMod("syzzi.click_between_frames"); cbf && cbf->hasSetting("soft-toggle")) {
        m_before.cbf = cbf->getSettingValue<bool>("soft-toggle");
        cbf->setSettingValue<bool>("soft-toggle", true);
    }
}

void Session::handBack() {
    if (!m_before.taken) return;
    if (m_before.cbf)
        if (auto* cbf = Loader::get()->getLoadedMod("syzzi.click_between_frames"))
            cbf->setSettingValue<bool>("soft-toggle", *m_before.cbf);
    if (m_layer) {
        m_layer->m_isTestMode = m_before.testMode;
        m_layer->m_clickBetweenSteps = m_before.clickBetweenSteps;
    }
    m_before = {};
}

void Session::setMuted(bool muted) {
    FMOD::ChannelGroup* master = nullptr;
    auto* engine = FMODAudioEngine::sharedEngine();
    if (engine && engine->m_system && engine->m_system->getMasterChannelGroup(&master) == FMOD_OK && master)
        master->setMute(muted);
}

void Session::pauseMusic(bool paused) {
    if (paused == m_musicPaused) return;
    m_musicPaused = paused;
    if (auto* group = FMODAudioEngine::sharedEngine()->m_backgroundMusicChannel) group->setPaused(paused);
}

void Session::stop(bool resetLevel) {
    m_pending.reset();
    if (!active()) return;
    m_recorder.finish();
    if (scanning()) keepProgress();
    m_job = {};
    m_states.clear();
    m_saved.clear();
    if (m_view) { m_view->removeFromParent(); m_view = nullptr; }
    m_path = {};
    m_inputs = nullptr;
    m_fast = 0;
    m_layer->setVisible(true);
    pauseMusic(false);
    setMuted(false);
    setMusicSpeed(1.f);
    dressLevel(true);
    if (m_hitboxesOn) { m_layer->m_debugDrawNode->clear(); m_layer->m_debugDrawNode->setVisible(false); m_hitboxesOn = false; }
    if (m_speedLabel) { m_speedLabel->removeFromParent(); m_speedLabel = nullptr; }
    if (m_popup) { m_popup->dismiss(); m_popup = nullptr; }
    if (m_hud) { m_hud->removeFromParent(); m_hud = nullptr; }
    if (m_markers) { m_markers->removeFromParent(); m_markers = nullptr; }
    auto* layer = m_layer;
    bool practice = m_before.practice;
    handBack();
    m_mode = Mode::Off;
    m_layer = nullptr;
    if (layer && resetLevel) {
        layer->m_isPracticeMode = practice;
        layer->resetLevelFromStart();
        if (!GameManager::get()->getGameVariable("0024")) PlatformToolbox::hideCursor();
    }
}

void Session::forgetLayer(PlayLayer* layer) {
    if (owns(layer)) stop(false);
}

void Session::fail(std::string const& message) {
    log::warn("{}", message);
    stop();
    FLAlertLayer::create("Havoc Counter", message, "OK")->show();
}

// ---------------------------------------------------------------- stepping the game

bool Session::step(bool visuals) {
    // One call is exactly one physics tick at the macro's TPS. Since 2.208 the game's
    // progress counter goes up twice per tick, which is also how Eclipse numbers its frames.
    auto before = m_layer->m_gameState.m_currentProgress;
    m_layer->m_resumeTimer = 0;
    m_tickDelta = std::min<double>(m_layer->m_gameState.m_timeWarp, 1.0) / m_macro.tps;
    m_visuals = visuals;
    ++m_cost.ticks;
    m_stepping = true;
    m_layer->update(static_cast<float>(m_tickDelta));
    m_stepping = false;
    if (m_dead || m_finished || m_layer->m_player1->m_isDead) return true;
    return m_layer->m_gameState.m_currentProgress - before == 2;
}

bool Session::wantsPostUpdate() const {
    // postUpdate is visuals only, so refresh it about 60 times per second of game time.
    if (scanning()) return tick() % std::max<int64_t>(1, std::llround(m_macro.tps / 60.0)) == 0;
    return m_visuals;
}

bool Session::holdCamera(float& dt) {
    // Above 240 TPS there are many ticks to each drawn frame. The game moves its camera once a frame
    // no matter how many ticks were in it, so doing it every tick is wasted work.
    if (!m_fast) return false;
    m_cameraDebt += dt;
    bool due = m_fast == 2 && tick() % std::max<int64_t>(1, std::llround(m_macro.tps / 240.0)) == 0;
    if (!due && !wantsPostUpdate()) return true;
    dt = std::exchange(m_cameraDebt, 0.f);
    return false;
}

void Session::apply(Input const& in) {
    auto press = [&](PlayerObject* p) {
        auto button = static_cast<PlayerButton>(in.button);
        if (in.down) p->pushButton(button);
        else p->releaseButton(button);
    };
    bool player2 = in.player2 != GameManager::get()->getGameVariable("0010"); // flipped 2P controls
    if (m_twoPlayer) {
        press(player2 ? m_layer->m_player2 : m_layer->m_player1);
    } else {
        press(m_layer->m_player1);
        if (m_layer->m_gameState.m_isDualMode) press(m_layer->m_player2);
    }
    m_layer->m_effectManager->playerButton(in.down, !player2); // touch triggers
    if (in.down) {
        ++m_layer->m_clicks;
        if (in.button == 1) m_layer->m_jumping = true;
    }
}

void Session::feedInputs() {
    if (!m_inputs || !m_stepping || m_dead) return;
    while (m_cursor < m_inputs->size() && (*m_inputs)[m_cursor].frame <= tick()) {
        auto index = m_cursor++;
        auto const& in = (*m_inputs)[index];

        if (playing() && m_look.counter && index < m_windowOf.size() && m_windowOf[index] >= 0) {
            auto const& w = m_scan.windows[static_cast<size_t>(m_windowOf[index])];
            if (w.counted && w.verified) {
                auto* player = m_twoPlayer && in.player2 ? m_layer->m_player2 : m_layer->m_player1;
                // Markers in the same frame land on the same spot, so their numbers go under each other.
                if (m_stack == 0 || static_cast<double>(in.frame - m_stackFrom) * 240.0 >= m_macro.tps - 1e-6) { m_stack = 0; m_stackFrom = in.frame; }
                if (m_markers && Mod::get()->getSettingValue<bool>("show-markers")) m_markers->addChild(makeMarker(player->getPosition(), w, m_stack));
                if (m_stack++ == 0) this->ring(w); // one bell is plenty for clicks in the same frame
                ++m_shown[static_cast<size_t>(bucketFor(w.frames))];
                if (m_hud) { m_hud->show(m_shown); m_hud->click(w, ++m_clicksShown); }
            }
        }
        apply(in);
    }
}

void Session::toStart() {
    m_layer->m_checkpointArray->removeAllObjects();
    m_layer->m_isPracticeMode = false;
    m_layer->resetLevelFromStart();
    for (auto* p : {m_layer->m_player1, m_layer->m_player2})
        if (p) { p->m_holdingButtons.clear(); p->m_jumpBuffered = false; }
    m_dead = m_finished = false;
    m_debt = 0.0;
    m_cameraDebt = 0.f;
}

// ---------------------------------------------------------------- savestates

Session::SaveState Session::capture() {
    auto hold = [](PlayerObject* p) {
        Held h;
        if (!p) return h;
        h.buttons = p->m_holdingButtons;
        h.jumpBuffered = p->m_jumpBuffered;
        h.wasJumpBuffered = p->m_wasJumpBuffered;
        h.stateJumpBuffered = p->m_stateJumpBuffered;
        h.statePreJump = p->m_statePreJump;
        h.left = p->m_holdingLeft;
        h.right = p->m_holdingRight;
        return h;
    };
    SaveState s;
    s.checkpoint = m_layer->createCheckpoint();
    s.tick = tick();
    s.cursor = m_cursor;
    s.jumping = m_layer->m_jumping;
    s.clicks = m_layer->m_clicks;
    s.p1 = hold(m_layer->m_player1);
    s.p2 = hold(m_layer->m_player2);
    return s;
}

void Session::restore(SaveState const& s) {
    auto began = std::chrono::steady_clock::now();
    auto timed = [&] { ++m_cost.restores; m_cost.restoring += std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
    if (!s.checkpoint) {
        toStart();
        return timed();
    }
    m_layer->m_checkpointArray->removeAllObjects();
    m_layer->m_checkpointArray->addObject(s.checkpoint);
    m_layer->m_isPracticeMode = true;
    m_layer->resetLevel();
    m_layer->m_isPracticeMode = false;
    m_layer->m_checkpointArray->removeAllObjects();

    // Practice checkpoints forget which buttons were down.
    auto hold = [](PlayerObject* p, Held const& h) {
        if (!p) return;
        p->m_holdingButtons = h.buttons;
        p->m_jumpBuffered = h.jumpBuffered;
        p->m_wasJumpBuffered = h.wasJumpBuffered;
        p->m_stateJumpBuffered = h.stateJumpBuffered;
        p->m_statePreJump = h.statePreJump;
        p->m_holdingLeft = h.left;
        p->m_holdingRight = h.right;
    };
    hold(m_layer->m_player1, s.p1);
    hold(m_layer->m_player2, s.p2);
    m_layer->m_jumping = s.jumping;
    m_layer->m_clicks = s.clicks;
    m_dead = m_finished = false;
    m_cameraDebt = 0.f;
    timed();
}

Session::PathPoint Session::here() const {
    auto* a = m_layer->m_player1;
    PathPoint p;
    p.x = a->m_position.x;
    p.y = a->m_position.y;
    p.vy = a->m_yVelocity;
    if (m_layer->m_gameState.m_isDualMode) p.y2 = m_layer->m_player2->m_position.y;
    p.set = true;
    return p;
}

bool Session::onPath() const {
    auto t = static_cast<size_t>(tick());
    if (t >= m_path.size() || !m_path[t].set) return true;
    auto const& want = m_path[t];
    auto now = here();
    return std::abs(now.x - want.x) < 0.01f && std::abs(now.y - want.y) < 0.01f
        && std::abs(now.y2 - want.y2) < 0.01f && std::abs(now.vy - want.vy) < 0.001;
}

bool Session::rejoined() const {
    auto t = static_cast<size_t>(tick());
    if (t >= m_path.size() || !m_path[t].set) return false;
    auto const& want = m_path[t];
    auto now = here();
    return std::abs(now.x - want.x) < 0.0005f && std::abs(now.y - want.y) < 0.0005f
        && std::abs(now.y2 - want.y2) < 0.0005f && std::abs(now.vy - want.vy) < 0.00001;
}

// ---------------------------------------------------------------- scanning

double Session::percentNow() const {
    // The game's own percentage assumes 240 TPS, so work it out from the time or position instead.
    if (int length = m_layer->m_level->m_timestamp; length > 0)
        return std::clamp(m_layer->m_gameState.m_levelTime * 240.0 / length * 100.0, 0.0, 100.0);
    float end = m_layer->m_levelLength;
    return end > 0.f ? std::clamp(m_layer->m_player1->m_position.x / end * 100.0, 0.0, 100.0) : 0.0;
}

int64_t Session::checkUntil(size_t index, Trial const& trial) const {
    // A moved click works if the player is still alive when the next one of its kind is due.
    // In a recovery trial that next click is played too, up to when the one after it is due.
    auto const& a = m_actions[index];
    int64_t from = a.tick + trial.shift;
    int64_t end = from + ticks(1.5);
    if (auto next = follower(m_actions, index); next != kNone) {
        int64_t due = m_actions[static_cast<size_t>(next)].tick;
        int64_t stop = due;
        if (trial.recover) {
            auto after = follower(m_actions, static_cast<size_t>(next));
            stop = after != kNone ? m_actions[static_cast<size_t>(after)].tick : due + ticks(1.0);
            end = std::max(end, due + ticks(1.0));
        }
        auto extra = ticks(static_cast<double>(Mod::get()->getSettingValue<int64_t>("follow-through")) / 240.0);
        end = std::min(end, std::max(stop, from) + 1 + extra);
    }
    return std::min(end, m_lastGoodTick);
}

Session::SaveState const& Session::stateFor(int64_t firstChange) const {
    // Inputs only differ from `firstChange` on, so start as close before it as possible.
    auto const* best = &m_states.front();
    for (auto const& s : m_states) if (s.tick <= firstChange - 2) best = &s;
    return *best;
}

Job Session::trialJob(size_t index, Trial trial, SaveState const* from, bool compare, bool show) {
    m_fate = {};
    m_same = false;
    restore(*from);
    co_yield 0;
    int64_t end = checkUntil(index, trial);
    int64_t reach = static_cast<int64_t>(std::ceil(kMaxWindow * m_macro.tps / 240.0));
    int64_t settled = 0, moved = m_actions[index].tick + trial.shift;
    ++m_cost.trials;
    m_moved = applyTrial(m_macro, m_actions, m_twoPlayer, index, trial, from->cursor, end + 2 * reach, &settled);
    useInputs(&m_moved, 0);

    bool clicked = false;
    size_t stop = 0;
    int same = 0, calm = std::max(8, static_cast<int>(m_macro.tps / 30.0)), n = 0;
    while (tick() < end && !m_finished) {
        if (!step(false)) { m_error = "tick"; co_return; }
        if (!clicked && tick() >= moved) { clicked = true; m_clickedAt = m_layer->m_player1->getPosition(); }
        if (m_dead) {
            m_fate.death = tick();
            if (auto t = static_cast<size_t>(tick()); t < m_path.size() && m_path[t].set) {
                float off = m_layer->m_player1->m_position.y - m_path[t].y;
                m_fate.side = off > 0.001f ? 1 : off < -0.001f ? -1 : 0;
            }
            co_return;
        }
        if (compare) {
            if (!onPath()) co_return;
            if (stop < m_stops.size() && tick() >= m_stops[stop]) { ++stop; m_cursor += from->cursor; m_saved.push_back(capture()); m_cursor -= from->cursor; }
            // Show each click as it happens, but no faster than the eye can follow.
            if (show && clicked && wantsPostUpdate() && std::chrono::steady_clock::now() - m_shownAt > std::chrono::milliseconds(30)) { show = false; co_yield 2; }
        } else if (tick() > settled) {
            // Every input from here on is the macro's own. Once the player is back exactly where the
            // macro had them and stays there, the rest is a replay of a run that's known to survive.
            same = rejoined() ? same + 1 : 0;
            if (same >= calm) co_return;
        }
        if (++n % 16 == 0) co_yield 0;
    }
    m_same = compare;
}

// Plays the whole macro once and remembers where the player was on every tick.
Job Session::playThrough(int64_t end) {
    m_scan.diedAt = -1.0;
    m_path.assign(static_cast<size_t>(end) + 2, {});
    toStart();
    useInputs(&m_macro.inputs, 0);
    m_lastGoodTick = end;
    m_percents.assign(m_actions.size(), 0.0);
    size_t upcoming = 0;
    while (tick() < end && !m_finished) {
        if (!step(false)) { m_error = "tick"; co_return; }
        if (m_dead) {
            m_lastGoodTick = tick() - 1;
            m_scan.diedAt = percentNow();
            co_return;
        }
        if (auto t = static_cast<size_t>(tick()); t < m_path.size()) m_path[t] = here();
        while (upcoming < m_actions.size() && m_actions[upcoming].tick <= tick()) m_percents[upcoming++] = percentNow();
        if (wantsPostUpdate()) {
            m_popup->playing(static_cast<float>(tick()) / static_cast<float>(std::max<int64_t>(end, 1)));
            co_yield 1;
        }
    }
    if (m_finished) m_lastGoodTick = tick();
}

Job Session::scanJob() {
    constexpr char const* kTickError =
        "The game isn't running at the macro's TPS. Turn off <cy>Physics Bypass</c>, <cy>speedhack</c> and the "
        "<cy>replay bot</c> in Eclipse (or any other mod menu), then try again.";
    auto began = std::chrono::steady_clock::now();
    m_cost = {};
    int64_t lastInput = m_macro.inputs.empty() ? 0 : m_macro.inputs.back().frame;
    int64_t end = lastInput + ticks(1.5);

    // Pass 1. Above 240 TPS it isn't recorded how often the game moved its camera, and some levels play
    // out differently depending on that. Try the likely ways and keep the one that gets furthest.
    struct Run { int fast = 0; int64_t good = -1; double diedAt = -1.0; std::vector<PathPoint> path; std::vector<double> percents; } best;
    std::vector<int> ways{0};
    if (m_macro.tps > 240.5) ways = {1, 0, 2};
    for (int way : ways) {
        m_fast = way;
        auto run = playThrough(end);
        while (run.resume()) co_yield run.value();
        if (!m_error.empty()) { m_error = kTickError; co_return; }
        if (m_lastGoodTick > best.good) best = {way, m_lastGoodTick, m_scan.diedAt, std::move(m_path), std::move(m_percents)};
        if (!m_dead) break;
    }
    m_scan.fast = m_fast = best.fast;
    m_scan.diedAt = best.diedAt;
    m_lastGoodTick = best.good;
    m_path = std::move(best.path);
    m_percents = std::move(best.percents);
    m_scan.length = static_cast<double>(m_lastGoodTick) / m_macro.tps;

    size_t count = 0;
    while (count < m_actions.size() && m_actions[count].tick < m_lastGoodTick) ++count;
    if (count == 0) {
        m_error = m_scan.diedAt >= 0.0
            ? "The macro dies before its first click. Is this the right level?"
            : "This macro has no clicks to measure.";
        co_return;
    }

    // Pass 2: keep savestates just ahead of each click and try the click at other times.
    size_t current = 0;
    size_t left = 0;
    if (auto part = readScan(scanFile(m_macro, m_layer->m_level, kMethod, ".part"), m_macro, &left); part && left > 0 && left <= count && part->fast == m_fast) {
        m_scan.windows = std::move(part->windows); // carry on from where it stopped last time
        m_scan.tally();
        current = m_nextAction = left;
    }
    bool releases = Mod::get()->getSettingValue<bool>("count-releases");
    WindowFinder finder(m_actions, m_macro.tps, Mod::get()->getSettingValue<bool>("recovery-check"),
        [this](size_t i, int64_t shift) { return checkUntil(i, Trial{shift}); });
    SaveState base = beginning();
    // How far a trial may start from its click before it's too slow to be worth it.
    int64_t const longest = std::max<int64_t>(ticks(4.0), 12000);

    for (; current < count; ++current) {
        auto const& a = m_actions[current];
        if (!a.down && !releases) continue;
        int64_t want = std::max<int64_t>(0, a.tick - finder.reach() - 2);

        // Not every moment can be saved perfectly: mid-dash or on some moving objects, the game comes
        // back slightly different. If the savestate right before the click doesn't replay the recorded
        // run exactly, try some from a little earlier. Failing that, keep the last good one and simply
        // play for longer.
        bool consistent = false;
        // With many ticks to a frame, more savestates right at the click save playing up to it every time.
        m_stops.clear();
        if (m_macro.tps >= 480.0) m_stops = {a.tick - static_cast<int64_t>(6.0 * m_macro.tps / 240.0) - 2, a.tick - 2};
        for (bool careful : {false, true}) {
            if (consistent || want <= base.tick) break;
            restore(base);
            useInputs(&m_macro.inputs, base.cursor);
            co_yield 0;
            std::vector<SaveState> fresh;
            std::array<int64_t, 5> stops{want - ticks(1.5), want - ticks(0.6), want - ticks(0.25), want - ticks(0.08), want};
            size_t stop = careful ? 0 : stops.size() - 1;
            while (stop < stops.size() && stops[stop] <= base.tick) ++stop;
            while (tick() < want) {
                if (!step(false)) { m_error = kTickError; co_return; }
                if (m_dead || m_finished || !onPath()) break;
                if (stop < stops.size() && tick() >= stops[stop]) {
                    while (stop < stops.size() && stops[stop] <= tick()) ++stop;
                    fresh.push_back(capture());
                }
                if (wantsPostUpdate()) co_yield 1;
            }
            while (!consistent && !fresh.empty()) {
                m_saved.clear();
                auto check = trialJob(current, Trial{}, &fresh.back(), true, true);
                while (check.resume()) co_yield check.value();
                if (!m_error.empty()) { m_error = kTickError; co_return; }
                consistent = m_same;
                if (consistent) base = fresh.back();
                fresh.pop_back();
            }
        }
        if (!consistent && a.tick - base.tick <= longest) {
            m_saved.clear();
            auto check = trialJob(current, Trial{}, &base, true, true);
            while (check.resume()) co_yield check.value();
            consistent = m_same;
        }
        if (!consistent && m_error.empty() && base.checkpoint && a.tick <= longest) {
            auto start = beginning();
            m_saved.clear();
            auto check = trialJob(current, Trial{}, &start, true, true);
            while (check.resume()) co_yield check.value();
            consistent = m_same;
            if (consistent) base = start;
        }
        if (!m_error.empty()) { m_error = kTickError; co_return; }

        Window w;
        if (consistent) {
            m_states = {base};
            m_stops.clear();
            for (auto& s : std::exchange(m_saved, {})) { // only use the ones that replay perfectly too
                if (s.tick <= base.tick) continue;
                auto check = trialJob(current, Trial{}, &s, true, false);
                while (check.resume()) co_yield check.value();
                if (!m_error.empty()) { m_error = kTickError; co_return; }
                if (m_same) m_states.push_back(s);
            }
            finder.begin(current);
            std::optional<Window> found;
            while (!(found = finder.work())) {
                auto trial = finder.trial();
                auto run = trialJob(current, trial, &stateFor(a.tick + std::min<int64_t>(0, trial.shift)), false, false);
                while (run.resume()) co_yield run.value();
                if (!m_error.empty()) { m_error = kTickError; co_return; }
                finder.answer(m_fate);
                if (m_view) m_view->mark(m_clickedAt, m_fate.death == kSurvived);
            }
            w = *found;
        } else {
            w.input = a.input;
            w.down = a.down;
            w.verified = false;
        }
        w.time = static_cast<double>(a.tick) / m_macro.tps;
        w.percent = m_percents[current];
        m_scan.windows.push_back(w);
        m_scan.tally();
        m_nextAction = current + 1;
        m_popup->measuring(current + 1, count, m_scan);
        if (auto t = static_cast<size_t>(a.tick); w.counted && w.verified && t < m_path.size() && m_path[t].set)
            m_markers->addChild(makeMarker({m_path[t].x, m_path[t].y}, w));
        if (std::chrono::steady_clock::now() - m_keptAt > std::chrono::seconds(20)) keepProgress();
        co_yield 0;
    }

    // Pass 3: how much precision the level asks for, click by click.
    std::vector<Hurdle> hurdles;
    double precision = 0.0;
    for (auto& w : m_scan.windows) {
        if (w.counted && w.verified) {
            hurdles.push_back({w.time, w.seconds()});
            double now = solvePrecision(hurdles, hurdles.size(), precision);
            w.gain = now - precision;
            precision = now;
            co_yield 0;
        }
        w.precision = precision;
    }
    m_scan.precision = precision;
    m_cost.total = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    auto met = difficultySoFar(hurdles, precision);
    size_t next = 0;
    for (auto& w : m_scan.windows) {
        if (w.counted && w.verified) ++next;
        w.difficulty = next ? met[next - 1] : 0.0;
    }
}

void Session::finishScan() {
    m_job = {};
    m_scan.markSwift(m_macro);
    m_states.clear();
    m_saved.clear();
    m_path = {};
    m_layer->setVisible(true);
    dressLevel(true);
    if (m_view) { m_view->removeFromParent(); m_view = nullptr; }
    if (m_markers) { m_markers->removeFromParent(); m_markers = nullptr; }
    if (m_popup) { m_popup->dismiss(); m_popup = nullptr; }

    m_windowOf.assign(m_macro.inputs.size(), -1);
    for (size_t i = 0; i < m_scan.windows.size(); ++i)
        m_windowOf[m_scan.windows[i].input] = static_cast<int>(i);

    pauseMusic(false);
    if (m_goal == Goal::Scan) {
        m_mode = Mode::Results; // before the reset, so the game gets to stop its music
        toStart();
        setMuted(false);
        PlatformToolbox::showCursor();
        ResultsPopup::create(m_macro, m_scan)->show();
    } else {
        beginPlay(m_goal == Goal::Record);
    }
}

// ---------------------------------------------------------------- replaying

void Session::replay(Goal goal, Look const& look) {
    if (!active()) return;
    m_look = look;
    beginPlay(goal == Goal::Record);
}

void Session::beginPlay(bool record) {
    m_mode = Mode::Play;
    m_outro = 0.0;
    m_shown.fill(0);
    m_clicksShown = 0;
    m_stack = 0;
    setMuted(false);

    if (m_look.counter) {
        m_hud = Hud::create();
        m_layer->addChild(m_hud, 1000);
        m_hud->show(m_shown);
    }
    m_markers = CCNode::create();
    m_markers->setID("markers"_spr);
    m_layer->m_objectLayer->addChild(m_markers, 100000);

    m_fast = m_scan.fast;
    toStart();
    useInputs(&m_macro.inputs, 0);
    dressLevel(m_look.levelUI);
    if (!GameManager::get()->getGameVariable("0024")) PlatformToolbox::hideCursor();

    if (!record) {
        auto win = CCDirector::get()->getWinSize();
        m_speedLabel = CCLabelBMFont::create("", "bigFont.fnt");
        m_speedLabel->setAnchorPoint({1.f, 0.f});
        m_speedLabel->setPosition({win.width - 6.f, 5.f});
        m_speedLabel->setScale(0.4f);
        m_speedLabel->setOpacity(150);
        m_layer->addChild(m_speedLabel, 1001);
        changeSpeed(0);
    } else {
        std::string error;
        if (!m_recorder.start(m_layer, m_macro.fileName, {m_look.speed, m_look.song, m_look.height}, error)) return fail(error);
        setMuted(true); // rendering isn't real time, so the live audio would be out of step
    }
}

void Session::ring(Window const& w) {
    if (!m_look.bells || !Mod::get()->getSettingValue<bool>("click-sound")) return;
    auto bell = ringFor(w);
    if (!bell) return;
    if (m_recorder.running()) m_recorder.ring(std::move(*bell)); // mixed in once the picture is done
    else playSound(bell->path, bell->pitch, bell->volume);
}

float Session::slowed() const { return playing() && m_layer && !m_layer->m_isPaused ? m_look.speed : 1.f; }

void Session::changeSpeed(int direction) {
    if (!playing() || m_recorder.running()) return;
    auto at = std::ranges::min_element(kSpeeds, {}, [&](float s) { return std::abs(s - m_look.speed); }) - kSpeeds.begin();
    m_look.speed = kSpeeds[static_cast<size_t>(std::clamp<std::ptrdiff_t>(at + direction, 0, static_cast<std::ptrdiff_t>(kSpeeds.size()) - 1))];
    if (!m_speedLabel) return;
    m_speedLabel->setString(fmt::format("{}x", m_look.speed).c_str());
    m_speedLabel->setVisible(m_look.speed < 1.f);
}

void Session::setMusicSpeed(float speed) {
    // The song drops in pitch along with the game, like a record slowing down.
    if (speed == m_musicSpeed) return;
    m_musicSpeed = speed;
    if (auto* group = FMODAudioEngine::sharedEngine()->m_backgroundMusicChannel) group->setPitch(speed);
}

void Session::drawHitboxes() {
    auto* draw = m_layer->m_debugDrawNode;
    if (!draw) return;
    m_hitboxesOn = true;
    m_layer->updateDebugDraw(); // the game's own practice mode hitboxes
    auto box = [&](CCRect const& r, ccColor4F color) {
        std::array<CCPoint, 4> v{CCPoint{r.getMinX(), r.getMinY()}, {r.getMinX(), r.getMaxY()}, {r.getMaxX(), r.getMaxY()}, {r.getMaxX(), r.getMinY()}};
        draw->drawPolygon(v.data(), 4, {color.r, color.g, color.b, 0.2f}, 0.35f, color);
    };
    for (auto* p : {m_layer->m_player1, m_layer->m_gameState.m_isDualMode ? m_layer->m_player2 : nullptr}) {
        if (!p) continue;
        float inner = p->m_vehicleSize >= 1.f ? 0.25f : 0.4f;
        box(p->getObjectRect(), {1.f, 0.f, 0.f, 1.f});
        box(p->getObjectRect(inner, inner), {0.f, 1.f, 0.2f, 1.f});
    }
    draw->setVisible(true);
}

void Session::dressLevel(bool on) {
    if (on) {
        for (auto& [node, showing] : m_hidden) node->setVisible(showing);
        m_hidden.clear();
        return;
    }
    bool first = m_hidden.empty();
    for (CCNode* node : std::initializer_list<CCNode*>{m_layer->m_uiLayer, m_layer->m_progressBar, m_layer->m_percentageLabel, m_layer->m_attemptLabel}) {
        if (!node) continue;
        if (first) m_hidden.emplace_back(node, node->isVisible());
        node->setVisible(false);
    }
}

void Session::attemptReset() {
    if (!playing()) return;
    m_cursor = 0;
    m_debt = 0.0;
    m_dead = m_finished = false;
    m_shown.fill(0);
    m_clicksShown = 0;
    m_stack = 0;
    dressLevel(m_look.levelUI);
    if (m_hud) { m_hud->show(m_shown); m_hud->reset(); }
    if (m_markers) m_markers->removeAllChildren();
}

void Session::replayDied() {
    m_dead = true;
    if (m_recorder.running()) m_outro = 0.9; // show the death, then stop filming
}

void Session::replayFinished() {
    m_finished = true;
    m_outro = 3.0; // keep filming through the end screen
}

void Session::update(float dt) {
    if (scanning()) {
        // Just under one 60 Hz frame of work at a time, so the game keeps drawing and answering Windows.
        auto start = std::chrono::steady_clock::now();
        auto last = start;
        bool show = false;
        do {
            if (!m_job.resume()) {
                if (!m_error.empty()) return fail(m_error);
                auto cost = fmt::format("{:.1f}s: {} trials, {} ticks, {:.1f}s in {} restores, longest pause {:.0f}ms",
                    m_cost.total, m_cost.trials, m_cost.ticks, m_cost.restoring, m_cost.restores, m_cost.longest * 1000.0);
                log::info("Scanned {} in {}", m_macro.fileName, cost);
                storeScan(m_scan, scanFile(m_macro, m_layer->m_level), m_macro.fileName, m_macro.tps, cost);
                std::error_code ec;
                std::filesystem::remove(scanFile(m_macro, m_layer->m_level, kMethod, ".part").toStdPath().unwrapOrDefault(), ec);
                return finishScan();
            }
            auto now = std::chrono::steady_clock::now();
            m_cost.longest = std::max(m_cost.longest, std::chrono::duration<double>(now - last).count());
            last = now;
            show = m_job.value() > 0;
            if (m_job.value() == 2) break;
        } while (last - start < std::chrono::milliseconds(13));
        // In the middle of a try the level isn't worth looking at, so the last good picture stays up.
        m_layer->setVisible(show);
        if (show && m_view) {
            m_view->look(m_layer->m_objectLayer->nodeToWorldTransform());
            m_shownAt = last;
        }
        return;
    }
    if (!playing()) return;

    m_debt += dt;
    double tickTime = std::min<double>(m_layer->m_gameState.m_timeWarp, 1.0) / m_macro.tps;
    auto due = static_cast<int64_t>(m_debt / tickTime + 1e-4);
    if (!m_recorder.running()) {
        // After a hitch, slow down rather than trying to catch up on seconds of physics.
        auto most = std::max<int64_t>(1, ticks(0.1));
        if (due > most) { due = most; m_debt = static_cast<double>(due) * tickTime; }
    }
    m_debt -= static_cast<double>(due) * tickTime;
    auto giveUp = std::chrono::steady_clock::now() + std::chrono::milliseconds(24);
    for (int64_t i = 0; i < due; ++i) {
        // Too much physics for one frame: draw what there is instead of letting the game freeze up.
        bool late = !m_recorder.running() && i % 8 == 7 && std::chrono::steady_clock::now() > giveUp;
        if (!step(late || i + 1 == due))
            return fail("The game isn't running at the macro's TPS. Turn off <cy>Physics Bypass</c> and <cy>speedhack</c> "
                        "in Eclipse (or any other mod menu), then try again.");
        if (!active()) return;
        if (late) { m_debt = 0.0; break; }
    }

    setMusicSpeed(m_look.speed);
    if (m_look.hitboxes) drawHitboxes();

    if (m_recorder.running() && m_outro > 0.0) {
        m_outro -= dt / slowed();
        if (m_outro <= 0.0) {
            m_recorder.finish();
            setMuted(false);
        }
    }
}

} // namespace hfw
