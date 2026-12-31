#include "session.hpp"

#include <Geode/binding/FMODAudioEngine.hpp>
#include <Geode/binding/GJEffectManager.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace geode::prelude;

namespace hfw {

Session& Session::get() {
    static Session s;
    return s;
}

// ---------------------------------------------------------------- saved scans

static asp::fs::Path scanFile(Macro const& m, GJGameLevel* level) {
    // Anything that would change the answer is part of the name.
    uint64_t h = m.hash;
    auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    mix(static_cast<uint64_t>(level->m_levelID.value()));
    mix(static_cast<uint64_t>(level->m_levelVersion));
    mix(std::hash<std::string>{}(std::string(level->m_levelString)));
    mix(2); // measuring method; v1.0 scans are measured again
    mix(static_cast<uint64_t>(Mod::get()->getSettingValue<int64_t>("follow-through")));
    mix(Mod::get()->getSettingValue<bool>("recovery-check") ? 1 : 0);
    mix(Mod::get()->getSettingValue<bool>("count-releases") ? 1 : 0);
    return Mod::get()->getSaveDir() / "scans" / fmt::format("{:016x}.json", h);
}

static void storeScan(Scan const& scan, Macro const& m, GJGameLevel* level) {
    auto list = matjson::Value::array();
    for (auto const& w : scan.windows) {
        auto row = matjson::Value::array();
        for (auto v : {static_cast<double>(w.input), w.frames, static_cast<double>(w.early), static_cast<double>(w.late),
                 w.time, w.percent, w.precision, w.gain, w.difficulty})
            row.push(v);
        for (bool v : {w.down, w.counted, w.verified, w.openEarly, w.openLate}) row.push(v);
        list.push(std::move(row));
    }
    auto root = matjson::makeObject({{"macro", m.fileName}, {"tps", m.tps}, {"diedAt", scan.diedAt},
        {"length", scan.length}, {"precision", scan.precision}, {"windows", std::move(list)}});
    auto path = scanFile(m, level);
    (void)file::createDirectoryAll(Mod::get()->getSaveDir() / "scans");
    if (auto res = file::writeString(path, root.dump(matjson::NO_INDENTATION)); !res)
        log::warn("Couldn't save the scan: {}", res.unwrapErr());
}

std::optional<Scan> Session::loadScan(Macro const& macro, GJGameLevel* level) {
    if (!level) return std::nullopt;
    auto json = file::readJson(scanFile(macro, level));
    if (!json) return std::nullopt;
    auto root = json.unwrap();
    Scan scan;
    scan.diedAt = root["diedAt"].asDouble().unwrapOr(-1.0);
    scan.length = root["length"].asDouble().unwrapOr(0.0);
    scan.precision = root["precision"].asDouble().unwrapOr(0.0);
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
    return scan;
}

// ---------------------------------------------------------------- lifecycle

void Session::request(Macro macro, Goal goal, bool rescan) {
    stop(false);
    m_pending = std::move(macro);
    m_goal = goal;
    m_rescan = rescan;
}

void Session::begin(PlayLayer* layer) {
    m_layer = layer;
    m_macro = std::move(*m_pending);
    m_pending.reset();
    m_error.clear();
    m_twoPlayer = layer->m_levelSettings && layer->m_levelSettings->m_twoPlayerMode;
    m_actions = collectActions(m_macro, m_twoPlayer);
    takeOver();

    if (!m_rescan) {
        if (auto saved = loadScan(m_macro, layer->m_level)) {
            m_scan = std::move(*saved);
            m_mode = Mode::Scan;
            finishScan();
            return;
        }
    }
    m_scan = {};
    m_mode = Mode::Scan;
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

void Session::stop(bool resetLevel) {
    m_pending.reset();
    if (!active()) return;
    m_recorder.finish();
    m_job = {};
    m_state.reset();
    m_path = {};
    m_inputs = nullptr;
    setMuted(false);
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

        if (playing() && index < m_windowOf.size() && m_windowOf[index] >= 0) {
            auto const& w = m_scan.windows[static_cast<size_t>(m_windowOf[index])];
            if (w.counted && w.verified) {
                auto* player = m_twoPlayer && in.player2 ? m_layer->m_player2 : m_layer->m_player1;
                if (m_markers && Mod::get()->getSettingValue<bool>("show-markers")) m_markers->addChild(makeMarker(player->getPosition(), w.frames));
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
}

// ---------------------------------------------------------------- savestates

void Session::save() {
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
    m_state = std::move(s);
}

void Session::restore() {
    auto const& s = *m_state;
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

bool Session::survives(size_t index, Trial const& trial, bool compare) {
    restore();
    int64_t end = checkUntil(index, trial);
    int64_t reach = static_cast<int64_t>(std::ceil(kMaxWindow * m_macro.tps / 240.0));
    m_moved = applyTrial(m_macro, m_actions, m_twoPlayer, index, trial, m_state->cursor, end + 2 * reach);
    useInputs(&m_moved, 0);

    while (tick() < end && !m_finished) {
        if (!step(false)) { m_error = "tick"; return false; }
        if (m_dead) return false;
        if (compare && !onPath()) return false;
    }
    return true;
}

Job Session::scanJob() {
    constexpr char const* kTickError =
        "The game isn't running at the macro's TPS. Turn off <cy>Physics Bypass</c>, <cy>speedhack</c> and the "
        "<cy>replay bot</c> in Eclipse (or any other mod menu), then try again.";
    // Pass 1: play the macro once and remember where the player was on every tick.
    int64_t lastInput = m_macro.inputs.empty() ? 0 : m_macro.inputs.back().frame;
    int64_t end = lastInput + ticks(1.5);
    m_path.assign(static_cast<size_t>(end) + 2, {});
    toStart();
    useInputs(&m_macro.inputs, 0);
    m_lastGoodTick = end;
    m_percents.assign(m_actions.size(), 0.0);
    size_t upcoming = 0;
    int n = 0;
    while (tick() < end && !m_finished) {
        if (!step(false)) { m_error = kTickError; co_return; }
        if (m_dead) {
            m_lastGoodTick = tick() - 1;
            m_scan.diedAt = percentNow();
            break;
        }
        if (auto t = static_cast<size_t>(tick()); t < m_path.size()) m_path[t] = here();
        while (upcoming < m_actions.size() && m_actions[upcoming].tick <= tick()) m_percents[upcoming++] = percentNow();
        if (++n % 16 == 0) {
            m_popup->playing(static_cast<float>(tick()) / static_cast<float>(std::max<int64_t>(end, 1)));
            co_yield 0;
        }
    }
    if (m_finished) m_lastGoodTick = tick();
    m_scan.length = static_cast<double>(m_lastGoodTick) / m_macro.tps;

    size_t count = 0;
    while (count < m_actions.size() && m_actions[count].tick < m_lastGoodTick) ++count;
    if (count == 0) {
        m_error = m_scan.diedAt >= 0.0
            ? "The macro dies before its first click. Is this the right level?"
            : "This macro has no clicks to measure.";
        co_return;
    }

    // Pass 2: keep one savestate just ahead of each click and try the click at other times.
    toStart();
    useInputs(&m_macro.inputs, 0);
    save();
    size_t current = 0;
    bool consistent = true;
    int rebuilds = 0; // wasted ones in a row: a level with random triggers never becomes consistent
    bool releases = Mod::get()->getSettingValue<bool>("count-releases");
    WindowFinder finder(m_actions, m_macro.tps, Mod::get()->getSettingValue<bool>("recovery-check"),
        [&](Trial const& t) { return survives(current, t, false); });

    for (current = 0; current < count; ++current) {
        auto const& a = m_actions[current];
        if (!a.down && !releases) continue;
        int64_t want = std::max<int64_t>(0, a.tick - finder.reach() - 2);

        // First try rolling the savestate forward. If the game drifts from pass 1, rebuild it
        // from the very start, which is slower but has no savestate in it at all.
        for (bool fromStart : {false, true}) {
            if (fromStart && rebuilds >= 3) break;
            if (fromStart) toStart();
            else if (want > m_state->tick) restore();
            if (fromStart || want > m_state->tick) {
                useInputs(&m_macro.inputs, fromStart ? 0 : m_state->cursor);
                bool ok = true;
                while (tick() < want) {
                    if (!step(false)) { m_error = kTickError; co_return; }
                    if (m_dead || m_finished || !onPath()) { ok = false; break; }
                    if (++n % 16 == 0) co_yield 0;
                }
                consistent = ok;
                if (ok) save();
            }
            consistent = consistent && survives(current, Trial{}, true);
            if (m_error == "tick") { m_error = kTickError; co_return; }
            if (consistent) { rebuilds = 0; break; }
            if (fromStart) ++rebuilds;
            co_yield 0;
        }

        Window w;
        if (consistent) {
            w = finder.find(current);
            if (m_error == "tick") { m_error = kTickError; co_return; }
        } else {
            w.input = a.input;
            w.down = a.down;
            w.verified = false;
        }
        w.time = static_cast<double>(a.tick) / m_macro.tps;
        w.percent = m_percents[current];
        m_scan.windows.push_back(w);
        m_scan.tally();
        m_popup->measuring(current + 1, count, m_scan);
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
    auto met = difficultySoFar(hurdles, precision);
    size_t next = 0;
    for (auto& w : m_scan.windows) {
        if (w.counted && w.verified) ++next;
        w.difficulty = next ? met[next - 1] : 0.0;
    }
}

void Session::finishScan() {
    m_job = {};
    m_state.reset();
    m_path = {};
    if (m_popup) { m_popup->dismiss(); m_popup = nullptr; }

    m_windowOf.assign(m_macro.inputs.size(), -1);
    for (size_t i = 0; i < m_scan.windows.size(); ++i)
        m_windowOf[m_scan.windows[i].input] = static_cast<int>(i);

    toStart();
    if (m_goal == Goal::Scan) {
        m_mode = Mode::Results;
        setMuted(false);
        PlatformToolbox::showCursor();
        ResultsPopup::create(m_macro, m_scan)->show();
    } else {
        beginPlay(m_goal == Goal::Record);
    }
}

// ---------------------------------------------------------------- replaying

void Session::replay(Goal goal) {
    if (!active()) return;
    beginPlay(goal == Goal::Record);
}

void Session::beginPlay(bool record) {
    m_mode = Mode::Play;
    m_outro = 0.0;
    m_shown.fill(0);
    m_clicksShown = 0;
    setMuted(false);

    m_hud = Hud::create();
    m_layer->addChild(m_hud, 1000);
    m_hud->show(m_shown);
    m_markers = CCNode::create();
    m_markers->setID("markers"_spr);
    m_layer->m_objectLayer->addChild(m_markers, 100000);

    toStart();
    useInputs(&m_macro.inputs, 0);
    if (!GameManager::get()->getGameVariable("0024")) PlatformToolbox::hideCursor();

    if (record) {
        std::string error;
        if (!m_recorder.start(m_layer, m_macro.fileName, error)) return fail(error);
        setMuted(true); // rendering isn't real time, so the live audio would be out of step
    }
}

void Session::attemptReset() {
    if (!playing()) return;
    m_cursor = 0;
    m_debt = 0.0;
    m_dead = m_finished = false;
    m_shown.fill(0);
    m_clicksShown = 0;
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
        auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(28);
        do {
            if (!m_job.resume()) {
                if (!m_error.empty()) return fail(m_error);
                storeScan(m_scan, m_macro, m_layer->m_level);
                return finishScan();
            }
        } while (std::chrono::steady_clock::now() < until);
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
    for (int64_t i = 0; i < due; ++i) {
        if (!step(i + 1 == due))
            return fail("The game isn't running at the macro's TPS. Turn off <cy>Physics Bypass</c> and <cy>speedhack</c> "
                        "in Eclipse (or any other mod menu), then try again.");
        if (!active()) return;
    }

    if (m_recorder.running() && m_outro > 0.0) {
        m_outro -= dt;
        if (m_outro <= 0.0) {
            m_recorder.finish();
            setMuted(false);
        }
    }
}

} // namespace hfw
