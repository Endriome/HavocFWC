#include "library.hpp"
#include "session.hpp"

#include <Geode/modify/CCEGLView.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/FMODAudioEngine.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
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
    void loadAudioState(FMODAudioState& state) {
        if (Session::get().scanning()) return;
        FMODAudioEngine::loadAudioState(state);
    }
};

// While filming, every drawn frame is exactly one video frame of game time.
class $modify(CCScheduler) {
    void update(float dt) {
        auto& s = Session::get();
        if (s.playing() && s.recorder().running()) dt = s.recorder().frameTime();
        CCScheduler::update(dt);
    }
};

class $modify(CCEGLView) {
    void swapBuffers() {
        auto& s = Session::get();
        if (s.playing() && s.recorder().running()) s.recorder().capture();
        CCEGLView::swapBuffers();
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
        auto* button = CCMenuItemExt::createSpriteExtra(hfw::makeIcon(30.f), [this](auto) { hfw::MainPopup::open(this); });
        button->setID("open-button"_spr);
        if (auto* menu = this->getChildByID("right-button-menu")) {
            menu->addChild(button);
            menu->updateLayout();
            return;
        }
        // Without Node IDs, use a menu of our own at the right edge.
        auto win = CCDirector::get()->getWinSize();
        auto* menu = CCMenu::create();
        menu->setPosition({win.width - 26.f, win.height / 2});
        menu->addChild(button);
        this->addChild(menu, 10);
    }

    void onQuit(CCObject* sender) {
        if (auto* play = PlayLayer::get()) Session::get().forgetLayer(play);
        PauseLayer::onQuit(sender);
    }
};

$on_mod(Loaded) {
    listenForKeybindSettingPresses("open-key", [](Keybind const&, bool down, bool repeat, double) {
        if (!down || repeat) return;
        auto* play = PlayLayer::get();
        if (!play || play->m_hasCompletedLevel) return;
        auto& s = Session::get();
        if (s.scanning() || s.frozen()) return;
        if (!play->m_isPaused) play->pauseGame(false);
        if (auto* pause = CCScene::get()->getChildByType<PauseLayer>(0)) hfw::MainPopup::open(pause);
    });
}
