#include "library.hpp"
#include "process.hpp"
#include "session.hpp"

#include <Geode/modify/CCEGLView.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/EditLevelLayer.hpp>
#include <Geode/modify/FMODAudioEngine.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

using namespace geode::prelude;
using hfw::Session;

class $modify(HfwGameLayer, GJBaseGameLayer) {
    static void onModify(auto& self) {
        // Outermost, so other physics mods only ever see our one-tick updates.
        (void)self.setHookPriority("GJBaseGameLayer::update", Priority::First);
        (void)self.setHookPriority("GJBaseGameLayer::getModifiedDelta", Priority::First);
    }

    void update(float dt) {
        auto& s = Session::get();
        if (auto* play = typeinfo_cast<PlayLayer*>(this); play && s.pendingFor(play)) s.begin(play);
        if (!s.owns(this) || s.stepping()) return GJBaseGameLayer::update(dt);
        s.update(dt);
    }

    double getModifiedDelta(float dt) {
        auto& s = Session::get();
        if (s.owns(this) && s.stepping()) return s.tickDelta();
        return GJBaseGameLayer::getModifiedDelta(dt);
    }

    void updateCamera(float dt) {
        auto& s = Session::get();
        if (s.owns(this) && s.stepping() && s.holdCamera(dt)) return;
        GJBaseGameLayer::updateCamera(dt);
    }

    void processQueuedButtons(float dt, bool clearInputQueue) {
        auto& s = Session::get();
        if (s.owns(this)) m_queuedButtons.clear(); // real key presses don't mix with the macro
        GJBaseGameLayer::processQueuedButtons(dt, clearInputQueue);
        if (s.owns(this)) s.feedInputs();
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        if (Session::get().owns(this)) return;
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
};

class $modify(HfwPlayLayer, PlayLayer) {
    void postUpdate(float dt) {
        auto& s = Session::get();
        if (s.owns(this) && s.stepping() && !s.wantsPostUpdate()) return;
        PlayLayer::postUpdate(dt);
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        auto& s = Session::get();
        // The game "kills" the player on a hidden spike at the start as a noclip check.
        if (s.owns(this) && object != m_anticheatSpike) {
            if (s.scanning()) return s.playerDied();
            m_isTestMode = true;
            s.replayDied();
        }
        PlayLayer::destroyPlayer(player, object);
    }

    void updateProgressbar() {
        // The percentage counts ticks as if there were 240 a second, so it races ahead at higher TPS.
        auto& s = Session::get();
        if (!s.owns(this)) return PlayLayer::updateProgressbar();
        auto real = m_gameState.m_currentProgress;
        m_gameState.m_currentProgress = static_cast<unsigned int>(real * 240.0 / s.tps());
        PlayLayer::updateProgressbar();
        m_gameState.m_currentProgress = real;
    }

    void levelComplete() {
        auto& s = Session::get();
        if (s.owns(this)) {
            if (s.scanning()) return s.levelFinished();
            m_isTestMode = true;
            s.replayFinished();
        }
        PlayLayer::levelComplete();
    }

    void playEndAnimationToPos(CCPoint position) {
        auto& s = Session::get();
        if (s.owns(this)) {
            if (s.scanning()) return s.levelFinished();
            s.levelFinished();
        }
        PlayLayer::playEndAnimationToPos(position);
    }

    void playPlatformerEndAnimationToPos(CCPoint position, bool instant) {
        auto& s = Session::get();
        if (s.owns(this)) {
            if (s.scanning()) return s.levelFinished();
            s.levelFinished();
        }
        PlayLayer::playPlatformerEndAnimationToPos(position, instant);
    }

    CheckpointObject* markCheckpoint() {
        if (Session::get().owns(this)) return nullptr;
        return PlayLayer::markCheckpoint();
    }

    void resetLevel() {
        auto& s = Session::get();
        PlayLayer::resetLevel();
        if (s.owns(this)) s.attemptReset();
    }

    void startMusic() {
        auto& s = Session::get();
        if (s.owns(this) && (s.scanning() || s.frozen())) return;
        PlayLayer::startMusic();
    }

    void prepareMusic(bool dontWait) {
        if (Session::get().scanning()) return;
        PlayLayer::prepareMusic(dontWait);
    }

    void pauseGame(bool unfocused) {
        auto& s = Session::get();
        if (s.owns(this)) {
            if (s.scanning() || s.frozen()) return;
            if (s.recorder().running()) {
                if (unfocused) return; // alt-tabbing shouldn't ruin a render
                s.recorder().finish();
            }
        }
        PlayLayer::pauseGame(unfocused);
    }

    void onQuit() {
        Session::get().forgetLayer(this);
        PlayLayer::onQuit();
    }
};

// Thousands of practice runs would otherwise mean thousands of sound effects and song seeks.
class $modify(FMODAudioEngine) {
    int playEffectAdvanced(std::string path, float speed, float unknown, float volume, float pitch, bool fft, bool reverb,
        int startMillis, int endMillis, int fadeIn, int fadeOut, bool loopEnabled, int effectID, bool override,
        bool noPreload, int channelID, int uniqueID, float minInterval, int sfxGroup) {
        if (Session::get().scanning()) return 0;
        return FMODAudioEngine::playEffectAdvanced(path, speed, unknown, volume, pitch, fft, reverb, startMillis, endMillis,
            fadeIn, fadeOut, loopEnabled, effectID, override, noPreload, channelID, uniqueID, minInterval, sfxGroup);
    }
    void queueStartMusic(std::string file, float pitch, float unknown, float volume, bool loop, int start, int end, int fadeIn,
        int fadeOut, int musicID, bool p10, int channelID, bool noPrepare, bool dontReset) {
        if (Session::get().scanning()) return;
        FMODAudioEngine::queueStartMusic(file, pitch, unknown, volume, loop, start, end, fadeIn, fadeOut, musicID, p10,
            channelID, noPrepare, dontReset);
    }
    // Every try puts the level back, and waiting for the sound system to stop, load and seek each time
    // took longer than playing the try itself.
    void stopAllMusic(bool clear) { if (!Session::get().scanning()) FMODAudioEngine::stopAllMusic(clear); }
    void stopAllEffects() { if (!Session::get().scanning()) FMODAudioEngine::stopAllEffects(); }
    void unloadAllEffects() { if (!Session::get().scanning()) FMODAudioEngine::unloadAllEffects(); }
    void stopAndRemoveMusic(int id) { if (!Session::get().scanning()) FMODAudioEngine::stopAndRemoveMusic(id); }
    void setMusicTimeMS(unsigned int time, bool dontWait, int musicID) {
        if (!Session::get().scanning()) FMODAudioEngine::setMusicTimeMS(time, dontWait, musicID);
    }
    void loadMusic(std::string path, float speed, float unknown, float volume, bool shouldLoop, int musicID, int channelID, bool dontReset) {
        if (!Session::get().scanning()) FMODAudioEngine::loadMusic(path, speed, unknown, volume, shouldLoop, musicID, channelID, dontReset);
    }
    void loadAudioState(FMODAudioState& state) {
        if (Session::get().scanning()) return;
        FMODAudioEngine::loadAudioState(state);
    }
};

// While filming, every drawn frame is exactly one video frame.
class $modify(CCScheduler) {
    void update(float dt) {
        auto& s = Session::get();
        if (s.playing() && s.recorder().running()) dt = s.recorder().frameTime();
        // Slowing the whole game's clock keeps particles and animations in step with the physics.
        CCScheduler::update(dt * s.slowed());
    }
};

class $modify(CCEGLView) {
    void swapBuffers() {
        auto& s = Session::get();
        if (s.playing() && s.recorder().running()) s.recorder().capture();
        CCEGLView::swapBuffers();
    }
};

// Puts the mod's button in one of the game's own rows, which then centres itself again.
static void addButton(CCNode* layer, CCNode* row, float size, std::function<void()> open) {
    auto* button = CCMenuItemExt::createSpriteExtra(hfw::makeIcon(size), [open = std::move(open)](auto) { open(); });
    button->setID("open-button"_spr);
    if (row) {
        row->addChild(button);
        row->updateLayout();
        return;
    }
    // Without Node IDs there's no telling the rows apart, so use a menu of our own at the right edge.
    auto win = CCDirector::get()->getWinSize();
    auto* menu = CCMenu::create();
    menu->setPosition({win.width - 26.f, win.height / 2});
    menu->addChild(button);
    layer->addChild(menu, 10);
}

class $modify(MenuLayer) {
    static void onModify(auto& self) { (void)self.setHookPriorityAfterPost("MenuLayer::init", "geode.node-ids"); }
    bool init() {
        if (!MenuLayer::init()) return false;
        hfw::Library::get().refresh();
        addButton(this, this->getChildByID("bottom-menu"), 44.f, [] { hfw::MainPopup::open({}); });
        return true;
    }
};

class $modify(HfwLevelInfo, LevelInfoLayer) {
    static void onModify(auto& self) { (void)self.setHookPriorityAfterPost("LevelInfoLayer::init", "geode.node-ids"); }
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        addButton(this, this->getChildByID("left-side-menu"), 38.f, [this] { hfw::MainPopup::open({nullptr, m_level, [this] { this->onPlay(nullptr); }}); });
        return true;
    }
};

// The same page for levels you've made yourself.
class $modify(HfwEditLevel, EditLevelLayer) {
    static void onModify(auto& self) { (void)self.setHookPriorityAfterPost("EditLevelLayer::init", "geode.node-ids"); }
    bool init(GJGameLevel* level) {
        if (!EditLevelLayer::init(level)) return false;
        addButton(this, this->getChildByID("level-actions-menu"), 36.f, [this] { hfw::MainPopup::open({nullptr, m_level, [this] { this->onPlay(nullptr); }}); });
        return true;
    }
};

class $modify(HfwPauseLayer, PauseLayer) {
    static void onModify(auto& self) {
        // The menu's ID only exists once Node IDs has labelled the pause screen.
        (void)self.setHookPriorityAfterPost("PauseLayer::customSetup", "geode.node-ids");
    }

    void customSetup() {
        PauseLayer::customSetup();
        hfw::Library::get().refresh(); // ready by the time the menu opens
        // In the row with the play, practice and exit buttons, as tall as the smaller ones there.
        auto* row = this->getChildByID("center-button-menu");
        float size = 42.f;
        if (row) if (auto* other = row->getChildByID("exit-button")) size = other->getScaledContentSize().height;
        addButton(this, row, size, [this] { hfw::MainPopup::open({this, PlayLayer::get()->m_level, {}}); });
    }

    void onQuit(CCObject* sender) {
        if (auto* play = PlayLayer::get()) Session::get().forgetLayer(play);
        PauseLayer::onQuit(sender);
    }
};

$on_mod(Loaded) {
    { std::error_code ec; std::filesystem::remove_all(hfw::saveFolder() / "temp", ec); } // left over if the game closed mid-recording
    listenForKeybindSettingPresses("open-key", [](Keybind const&, bool down, bool repeat, double) {
        if (!down || repeat) return;
        auto* play = PlayLayer::get();
        if (!play || play->m_hasCompletedLevel) return;
        auto& s = Session::get();
        if (s.scanning() || s.frozen()) return;
        if (!play->m_isPaused) play->pauseGame(false);
        if (auto* pause = CCScene::get()->getChildByType<PauseLayer>(0)) hfw::MainPopup::open({pause, play->m_level, {}});
    });
    listenForKeybindSettingPresses("slower-key", [](Keybind const&, bool down, bool repeat, double) { if (down && !repeat) Session::get().changeSpeed(-1); });
    listenForKeybindSettingPresses("faster-key", [](Keybind const&, bool down, bool repeat, double) { if (down && !repeat) Session::get().changeSpeed(1); });
}
