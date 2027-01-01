#include "studio.hpp"
#include "recorder.hpp"

#include <Geode/binding/FMODAudioEngine.hpp>

#include <condition_variable>
#include <fstream>
#include <utility>
#include <thread>

using namespace geode::prelude;

namespace hfw {

static std::filesystem::path projectFile() { return saveFolder() / "edit.txt"; }

Studio& Studio::get() {
    static auto* s = new Studio(); // outlives everything, so its background work never outlives it
    return *s;
}

Studio::Studio() {
    if (auto saved = loadProject(readText(projectFile()))) project = std::move(*saved);
    m_last = saveProject(project);
}

void Studio::commit() {
    project.tidy();
    auto now = saveProject(project);
    if (now == m_last) return;
    m_undo.push_back(std::exchange(m_last, now));
    if (m_undo.size() > 100) m_undo.erase(m_undo.begin());
    std::ofstream(projectFile(), std::ios::binary) << now;
}

bool Studio::undo() {
    if (m_undo.empty()) return false;
    m_last = std::move(m_undo.back());
    m_undo.pop_back();
    if (auto p = loadProject(m_last)) project = std::move(*p);
    std::ofstream(projectFile(), std::ios::binary) << m_last;
    return true;
}

void Studio::clear() {
    auto height = project.height, fps = project.fps;
    project = {};
    project.height = height;
    project.fps = fps;
    this->commit();
}

// ---------------------------------------------------------------- adding files

void Studio::probe(std::filesystem::path const& path, std::function<void(MediaInfo const&)> then) {
    auto ffmpeg = Recorder::findFfmpeg();
    if (!ffmpeg) return;
    std::thread([ffmpeg = *ffmpeg, path, then = std::move(then)] {
        std::error_code ec;
        auto log = scratchFile("probe", ".txt");
        std::filesystem::create_directories(log.parent_path(), ec);
        {
            Process p;
            if (p.start(ffmpeg, {"-hide_banner", "-nostdin", "-i", utf8(path)}, {}, log)) p.wait();
        }
        auto info = parseMedia(readText(log));
        std::filesystem::remove(log, ec);
        Loader::get()->queueInMainThread([info, then, name = utf8(path.filename())] {
            if (info) then(*info);
            else Notification::create("Couldn't read " + name, NotificationIcon::Error, 3.f)->show();
        });
    }).detach();
}

void Studio::addVideo(std::filesystem::path const& path) {
    this->probe(path, [this, path](MediaInfo const& info) {
        if (!info.video) return Notification::create("That file has no video in it", NotificationIcon::Error)->show();
        Clip c;
        c.path = utf8(path);
        c.name = utf8(path.stem());
        c.info = info;
        c.out = info.duration;
        project.clips.push_back(std::move(c));
        this->commit();
        this->touch();
    });
}

void Studio::addSound(std::filesystem::path const& path, std::string const& name, double at) {
    this->probe(path, [this, path, name, at](MediaInfo const& info) {
        if (!info.audio) return Notification::create("That file has no sound in it", NotificationIcon::Error)->show();
        Sound s;
        s.path = utf8(path);
        s.name = name;
        s.start = at;
        s.full = s.out = info.duration;
        project.sounds.push_back(std::move(s));
        this->commit();
        this->touch();
    });
}

// ---------------------------------------------------------------- one picture at a time, for scrubbing

void Studio::want(double time) {
    auto here = project.at(time);
    std::lock_guard guard(m_lock);
    if (!here) {
        m_wanted.reset();
        m_picture.assign(static_cast<size_t>(kPreviewW) * kPreviewH * 4, 0);
        m_fresh = true;
        return;
    }
    m_wanted = {project.clips[here->first], here->second};
    if (m_looking) return; // the one at work picks up the newest request when it's done
    auto ffmpeg = Recorder::findFfmpeg();
    if (!ffmpeg) return;
    m_looking = true;
    std::thread([this, ffmpeg = *ffmpeg] {
        while (true) {
            std::pair<Clip, double> job;
            {
                std::lock_guard guard(m_lock);
                if (!m_wanted) { m_looking = false; return; }
                job = std::move(*m_wanted);
                m_wanted.reset();
            }
            std::vector<uint8_t> picture(static_cast<size_t>(kPreviewW) * kPreviewH * 4);
            Process p;
            bool ok = p.start(ffmpeg, frameArgs(job.first, job.second, kPreviewW, kPreviewH), {false, true}) && p.readAll(picture.data(), picture.size());
            std::lock_guard guard(m_lock);
            if (ok) { m_picture = std::move(picture); m_fresh = true; }
        }
    }).detach();
}

bool Studio::takePicture(std::vector<uint8_t>& out) {
    std::lock_guard guard(m_lock);
    if (!std::exchange(m_fresh, false)) return false;
    std::swap(out, m_picture);
    return true;
}

// ---------------------------------------------------------------- playing it back

// Sound first, as one file, then pictures as they're needed. Both come out of the same
// commands the finished video does, so what you see is what you'll get.
struct Studio::Player {
    std::mutex lock;
    std::condition_variable changed;
    bool stop = false, soundReady = false, failed = false;
    std::filesystem::path audio;
    std::shared_ptr<Process> process;
    std::deque<std::vector<uint8_t>> frames;
    int64_t taken = 0; // frames handed out so far

    bool launch(std::filesystem::path const& ffmpeg, Args const& args, Process::Pipes pipes) {
        auto p = std::make_shared<Process>();
        std::lock_guard guard(lock);
        if (stop || !p->start(ffmpeg, args, pipes, saveFolder() / "editor.log")) return false;
        process = std::move(p);
        return true;
    }
    void run(std::filesystem::path const& ffmpeg, Project const& project) {
        bool ok = this->launch(ffmpeg, audioArgs(project, utf8(audio)), {}) && process->wait() == 0;
        {
            std::lock_guard guard(lock);
            if (stop) return;
            soundReady = ok;
            failed = !ok;
        }
        if (!ok || !this->launch(ffmpeg, previewArgs(project, kPreviewW, kPreviewH, kPreviewFps), {false, true})) return;
        while (true) {
            std::vector<uint8_t> frame(static_cast<size_t>(kPreviewW) * kPreviewH * 4);
            if (!process->readAll(frame.data(), frame.size())) return;
            std::unique_lock guard(lock);
            changed.wait(guard, [&] { return stop || frames.size() < 20; });
            if (stop) return;
            frames.push_back(std::move(frame));
        }
    }
};

void Studio::play(double from) {
    this->stop();
    auto ffmpeg = Recorder::findFfmpeg();
    if (!ffmpeg || project.clips.empty()) return;
    if (from >= project.duration() - 0.1) from = 0.0;
    m_from = from;
    m_player = std::make_shared<Player>();
    m_player->audio = scratchFile("listen", ".wav");
    std::error_code ec;
    std::filesystem::create_directories(m_player->audio.parent_path(), ec);
    std::thread([player = m_player, ffmpeg = *ffmpeg, part = project.from(from)] {
        player->run(ffmpeg, part);
        if (std::lock_guard guard(player->lock); player->stop) { std::error_code ec; std::filesystem::remove(player->audio, ec); }
    }).detach();
}

void Studio::stop() {
    if (m_channel) m_channel->stop();
    if (m_sound) m_sound->release();
    m_channel = nullptr;
    m_sound = nullptr;
    if (!m_player) return;
    {
        std::lock_guard guard(m_player->lock);
        m_player->stop = true;
        if (m_player->process) m_player->process->kill();
    }
    m_player->changed.notify_all();
    std::error_code ec;
    std::filesystem::remove(m_player->audio, ec);
    m_player.reset();
}

double Studio::time() {
    unsigned int ms = 0;
    if (m_channel) m_channel->getPosition(&ms, FMOD_TIMEUNIT_MS);
    return m_from + ms / 1000.0;
}

void Studio::update() {
    if (!m_player) return;
    if (!m_channel) {
        bool ready, failed;
        {
            std::lock_guard guard(m_player->lock);
            failed = m_player->failed;
            ready = m_player->soundReady && !m_player->frames.empty();
        }
        if (failed) {
            this->stop();
            return Notification::create("Couldn't play this (details in editor.log)", NotificationIcon::Error)->show();
        }
        if (!ready) return;
        auto* system = FMODAudioEngine::sharedEngine()->m_system;
        if (system->createStream(utf8(m_player->audio).c_str(), FMOD_DEFAULT, nullptr, &m_sound) != FMOD_OK
            || system->playSound(m_sound, nullptr, false, &m_channel) != FMOD_OK) return this->stop();
    }
    bool going = false;
    if (m_channel->isPlaying(&going) != FMOD_OK || !going) return this->stop();
    // The sound is the clock. Skip pictures to keep up with it.
    auto due = static_cast<int64_t>((this->time() - m_from) * kPreviewFps);
    std::vector<uint8_t> show;
    {
        std::lock_guard guard(m_player->lock);
        while (m_player->taken <= due && !m_player->frames.empty()) {
            show = std::move(m_player->frames.front());
            m_player->frames.pop_front();
            ++m_player->taken;
        }
    }
    m_player->changed.notify_all();
    if (show.empty()) return;
    std::lock_guard guard(m_lock);
    m_picture = std::move(show);
    m_fresh = true;
}

// ---------------------------------------------------------------- the finished video

void Studio::exportVideo(std::vector<TitleImage> images) {
    auto ffmpeg = Recorder::findFfmpeg();
    if (!ffmpeg || m_state == State::Working || project.clips.empty()) return;
    std::error_code ec;
    auto folder = Recorder::outputFolder();
    std::filesystem::create_directories(folder, ec);
    m_output = freeName(folder, "Edit", ".mp4");
    m_state = State::Working;
    m_progress = 0.f;
    m_cancelled = false;
    auto args = exportArgs(project, images, static_cast<int>(Mod::get()->getSettingValue<int64_t>("video-quality")), utf8(m_output));
    auto process = m_export = std::make_shared<Process>();
    if (!process->start(*ffmpeg, args, {false, true}, saveFolder() / "editor.log")) {
        m_state = State::Failed;
        return;
    }
    std::thread([this, process, images = std::move(images), output = m_output, total = project.duration()] {
        std::string line;
        char part[512];
        while (size_t n = process->read(part, sizeof part)) {
            for (char c : std::string_view(part, n)) {
                if (c != '\n') { line += c; continue; }
                if (auto done = parseProgress(line)) m_progress = static_cast<float>(std::clamp(*done / std::max(total, 0.01), 0.0, 1.0));
                line.clear();
            }
        }
        bool ok = process->wait() == 0;
        std::error_code ec;
        for (auto const& i : images) if (!i.path.empty()) std::filesystem::remove(fromUtf8(i.path), ec);
        if (!ok) std::filesystem::remove(output, ec);
        Loader::get()->queueInMainThread([this, ok, name = utf8(output.filename())] {
            m_export.reset();
            m_state = ok ? State::Done : m_cancelled ? State::Idle : State::Failed;
            if (ok) Notification::create("Saved " + name, NotificationIcon::Success, 4.f)->show();
        });
    }).detach();
}

void Studio::cancelExport() {
    if (m_state != State::Working || !m_export) return;
    m_cancelled = true;
    m_export->kill();
}

} // namespace hfw
