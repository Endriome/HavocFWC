#include "recorder.hpp"
#include "process.hpp"

#include <Geode/Geode.hpp>
#include <Geode/binding/MusicDownloadManager.hpp>
#include <asp/fs/std.hpp>
#include <Windows.h>

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

using namespace geode::prelude;

namespace hfw {

static constexpr size_t kQueueLimit = 6;

struct Recorder::Job {
    int width = 0, height = 0, fps = 60;
    std::filesystem::path ffmpeg, film, output, log;
    Mixdown mix;
    Process process;

    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::vector<uint8_t>> frames;
    std::vector<std::vector<uint8_t>> spare;
    bool done = false, broken = false;
    size_t written = 0;

    // Only touched by the game's thread until `done` is set, and by the writer after that.
    size_t captured = 0;
    std::vector<Ring> rings;

    void write() {
        std::unique_lock lock(mutex);
        while (true) {
            changed.wait(lock, [&] { return done || !frames.empty(); });
            if (frames.empty()) break;
            auto frame = std::move(frames.front());
            frames.pop_front();
            lock.unlock();
            bool ok = process.write(frame.data(), frame.size());
            lock.lock();
            if (ok) ++written;
            else { broken = true; frames.clear(); }
            spare.push_back(std::move(frame));
            changed.notify_all();
            if (broken) break;
        }
        changed.wait(lock, [&] { return done; });
        lock.unlock();

        process.closeInput(); // ffmpeg finishes the file and exits
        bool filmed = process.wait() == 0 && !broken && written > 0;
        bool sounded = filmed && this->addSound();
        std::error_code ec;
        if (filmed && !sounded) { // a silent video beats none
            std::filesystem::rename(film, output, ec);
            if (ec) std::filesystem::copy_file(film, output, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) filmed = false;
        }
        std::filesystem::remove(film, ec);
        if (!filmed) std::filesystem::remove(output, ec);
        Loader::get()->queueInMainThread([filmed, sounded, name = utf8(output.filename()), logName = utf8(log)] {
            if (filmed && sounded) return Notification::create("Saved " + name, NotificationIcon::Success, 4.f)->show();
            log::error("ffmpeg had a problem, see {}", logName);
            if (filmed) Notification::create("Saved " + name + " without sound (details in ffmpeg.log)", NotificationIcon::Warning, 5.f)->show();
            else Notification::create("Recording failed (details in ffmpeg.log)", NotificationIcon::Error, 5.f)->show();
        });
    }

    // The picture is done; put the song and the bells under it.
    bool addSound() {
        mix.length = static_cast<double>(written) / fps;
        std::filesystem::path bells;
        if (!rings.empty()) {
            std::map<std::string, Samples> sounds;
            for (auto const& r : rings) {
                if (sounds.contains(r.path)) continue;
                auto& samples = sounds[r.path];
                Process decode;
                if (!decode.start(ffmpeg, {"-hide_banner", "-loglevel", "error", "-nostdin", "-i", r.path, "-t", "20", "-vn", "-f", "s16le", "-ac", "2", "-ar", "48000", "pipe:1"}, {false, true})) continue;
                std::vector<uint8_t> raw, part(1 << 16);
                while (size_t n = decode.read(part.data(), part.size())) raw.insert(raw.end(), part.begin(), part.begin() + static_cast<std::ptrdiff_t>(n));
                decode.wait();
                samples.resize(raw.size() / 4 * 2);
                std::memcpy(samples.data(), raw.data(), samples.size() * 2);
            }
            bells = scratchFile("bells", ".wav");
            auto wav = wavFile(mixBells(rings, sounds, mix.length));
            std::ofstream file(bells, std::ios::binary);
            file.write(reinterpret_cast<char const*>(wav.data()), static_cast<std::streamsize>(wav.size()));
            file.close();
            if (file) mix.bells = utf8(bells);
        }
        Process join;
        bool ok = join.start(ffmpeg, mixdownArgs(mix), {}, log) && join.wait() == 0;
        std::error_code ec;
        if (!bells.empty()) std::filesystem::remove(bells, ec);
        return ok;
    }
};

Recorder::Recorder() = default;
Recorder::~Recorder() = default;

std::optional<std::filesystem::path> Recorder::findFfmpeg() {
    std::error_code ec;
    auto chosen = Mod::get()->getSettingValue<asp::fs::Path>("ffmpeg").toStdPath().unwrapOrDefault();
    if (chosen.filename() == L"ffmpeg.exe" && std::filesystem::is_regular_file(chosen, ec)) return chosen;
    auto own = Mod::get()->getConfigDir().toStdPath().unwrapOrDefault() / "ffmpeg.exe";
    if (std::filesystem::is_regular_file(own, ec)) return own;
    wchar_t found[MAX_PATH];
    auto n = SearchPathW(nullptr, L"ffmpeg.exe", nullptr, MAX_PATH, found, nullptr);
    if (n > 0 && n < MAX_PATH) return std::filesystem::path(found);
    return std::nullopt;
}

std::filesystem::path Recorder::outputFolder() {
    auto chosen = Mod::get()->getSettingValue<asp::fs::Path>("video-folder").toStdPath().unwrapOrDefault();
    if (!chosen.empty()) return chosen;
    return saveFolder() / "recordings";
}

static std::filesystem::path songPath(GJGameLevel* level) {
    std::string name = level->getAudioFileName();
    if (level->m_songID > 0) name = MusicDownloadManager::sharedState()->pathForSong(level->m_songID);
    std::string full = CCFileUtils::sharedFileUtils()->fullPathForFilename(name.c_str(), false);
    std::filesystem::path path = string::utf8ToWide(full);
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec) ? path : std::filesystem::path{};
}

bool Recorder::start(PlayLayer* layer, std::string const& name, Options const& options, std::string& error) {
    finish();
    auto ffmpeg = findFfmpeg();
    if (!ffmpeg) {
        error = "Recording needs <cy>FFmpeg</c>. Get it from the Options tab, then try again.";
        return false;
    }
    auto job = std::make_shared<Job>();
    GLint view[4] = {};
    glGetIntegerv(GL_VIEWPORT, view);
    job->width = view[2];
    job->height = view[3];
    if (job->width < 16 || job->height < 16) {
        error = "The game window is too small to record.";
        return false;
    }
    job->fps = m_fps = static_cast<int>(Mod::get()->getSettingValue<int64_t>("video-fps"));
    auto crf = Mod::get()->getSettingValue<int64_t>("video-quality");

    std::error_code ec;
    auto folder = outputFolder();
    std::filesystem::create_directories(folder, ec);
    job->ffmpeg = *ffmpeg;
    job->output = freeName(folder, name, ".mp4");
    job->film = scratchFile("film", ".mp4");
    std::filesystem::create_directories(job->film.parent_path(), ec);
    job->log = saveFolder() / "ffmpeg.log";
    job->mix.video = utf8(job->film);
    job->mix.output = utf8(job->output);
    job->mix.speed = options.speed;
    if (options.song) {
        job->mix.song = utf8(songPath(layer->m_level));
        job->mix.songOffset = layer->m_levelSettings ? std::max(0.f, layer->m_levelSettings->m_songOffset) : 0.f;
    }

    // OpenGL hands rows over bottom first, and H.264 needs even dimensions.
    std::string shape = options.height > 0 ? fmt::format("scale=-2:{}:flags=lanczos", options.height) : "crop=trunc(iw/2)*2:trunc(ih/2)*2";
    Args args{"-y", "-hide_banner", "-loglevel", "warning", "-f", "rawvideo", "-pix_fmt", "rgba", "-s", fmt::format("{}x{}", job->width, job->height),
        "-r", std::to_string(m_fps), "-i", "-", "-vf", "vflip," + shape + ",format=yuv420p", "-c:v", "libx264", "-preset", "veryfast",
        "-crf", std::to_string(crf), job->mix.video};
    if (!job->process.start(*ffmpeg, args, {true, false}, job->log)) {
        error = "ffmpeg.exe wouldn't start. Check the file chosen in this mod's settings.";
        return false;
    }
    { std::ofstream keep(job->output, std::ios::binary); } // holds the name until the video takes its place
    std::thread([job] { job->write(); }).detach();
    m_job = std::move(job);
    return true;
}

void Recorder::capture() {
    if (!m_job) return;
    GLint view[4] = {};
    glGetIntegerv(GL_VIEWPORT, view);
    if (view[2] != m_job->width || view[3] != m_job->height) {
        Notification::create("Window resized, recording stopped", NotificationIcon::Warning)->show();
        return finish();
    }

    std::vector<uint8_t> frame;
    {
        std::unique_lock lock(m_job->mutex);
        m_job->changed.wait(lock, [&] { return m_job->broken || m_job->frames.size() < kQueueLimit; });
        if (m_job->broken) { lock.unlock(); return finish(); }
        if (!m_job->spare.empty()) { frame = std::move(m_job->spare.back()); m_job->spare.pop_back(); }
    }
    frame.resize(static_cast<size_t>(m_job->width) * static_cast<size_t>(m_job->height) * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(view[0], view[1], m_job->width, m_job->height, GL_RGBA, GL_UNSIGNED_BYTE, frame.data());
    ++m_job->captured;
    {
        std::lock_guard lock(m_job->mutex);
        m_job->frames.push_back(std::move(frame));
    }
    m_job->changed.notify_all();
}

void Recorder::ring(Ring r) {
    if (!m_job) return;
    r.time = static_cast<double>(m_job->captured) / m_fps;
    m_job->rings.push_back(std::move(r));
}

void Recorder::finish() {
    if (!m_job) return;
    {
        std::lock_guard lock(m_job->mutex);
        m_job->done = true;
    }
    m_job->changed.notify_all();
    m_job.reset(); // the writer thread keeps its own reference until the file is complete
}

} // namespace hfw
