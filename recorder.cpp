#include "recorder.hpp"

#include <Geode/Geode.hpp>
#include <Geode/binding/MusicDownloadManager.hpp>
#include <asp/fs/std.hpp>
#include <Windows.h>

#include <algorithm>

using namespace geode::prelude;

namespace hfw {

namespace {
struct HandleCloser {
    void operator()(HANDLE h) const { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
using Handle = std::unique_ptr<void, HandleCloser>;

constexpr size_t kQueueLimit = 6;
}

struct Recorder::Job {
    int width = 0, height = 0;
    std::filesystem::path output, log;
    Handle pipe, process;

    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::vector<uint8_t>> frames;
    std::vector<std::vector<uint8_t>> spare;
    bool done = false, broken = false;
    size_t written = 0;

    void write() {
        std::unique_lock lock(mutex);
        while (true) {
            changed.wait(lock, [&] { return done || !frames.empty(); });
            if (frames.empty()) break;
            auto frame = std::move(frames.front());
            frames.pop_front();
            lock.unlock();
            bool ok = true;
            for (size_t at = 0; ok && at < frame.size();) {
                DWORD n = 0;
                ok = WriteFile(pipe.get(), frame.data() + at, static_cast<DWORD>(frame.size() - at), &n, nullptr) && n > 0;
                at += n;
            }
            lock.lock();
            if (ok) ++written;
            else { broken = true; frames.clear(); }
            spare.push_back(std::move(frame));
            changed.notify_all();
            if (broken) break;
        }
        lock.unlock();

        pipe.reset(); // end of input: ffmpeg finishes the file and exits
        WaitForSingleObject(process.get(), INFINITE);
        DWORD code = 1;
        GetExitCodeProcess(process.get(), &code);
        bool ok = code == 0 && !broken && written > 0;
        auto name = asp::fs::Path::fromStdPath(output.filename()).string();
        auto logName = asp::fs::Path::fromStdPath(log).string();
        Loader::get()->queueInMainThread([ok, name, logName] {
            if (ok) Notification::create("Saved " + name, NotificationIcon::Success, 4.f)->show();
            else {
                log::error("ffmpeg failed, see {}", logName);
                Notification::create("Recording failed (details in ffmpeg.log)", NotificationIcon::Error, 5.f)->show();
            }
        });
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
    return Mod::get()->getSaveDir().toStdPath().unwrapOrDefault() / "recordings";
}

static std::filesystem::path songPath(GJGameLevel* level) {
    std::string name = level->getAudioFileName();
    if (level->m_songID > 0) name = MusicDownloadManager::sharedState()->pathForSong(level->m_songID);
    std::string full = CCFileUtils::sharedFileUtils()->fullPathForFilename(name.c_str(), false);
    std::filesystem::path path = string::utf8ToWide(full);
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec) ? path : std::filesystem::path{};
}

static std::wstring safeName(std::string const& name) {
    auto wide = string::utf8ToWide(name);
    for (auto& c : wide)
        if (c < 32 || std::wstring_view(L"<>:\"/\\|?*").find(c) != std::wstring_view::npos) c = L'_';
    while (!wide.empty() && (wide.back() == L' ' || wide.back() == L'.')) wide.pop_back();
    return wide.empty() ? L"replay" : wide;
}

bool Recorder::start(PlayLayer* layer, std::string const& name, std::string& error) {
    finish();
    auto ffmpeg = findFfmpeg();
    if (!ffmpeg) {
        error = "Recording needs <cy>ffmpeg.exe</c>. Pick it in this mod's settings, then try again.";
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
    m_fps = static_cast<int>(Mod::get()->getSettingValue<int64_t>("video-fps"));
    auto crf = Mod::get()->getSettingValue<int64_t>("video-quality");

    std::error_code ec;
    auto folder = outputFolder();
    std::filesystem::create_directories(folder, ec);
    auto stem = safeName(name);
    job->output = folder / (stem + L".mp4");
    for (int i = 2; std::filesystem::exists(job->output, ec); ++i)
        job->output = folder / (stem + L" (" + std::to_wstring(i) + L").mp4");
    job->log = Mod::get()->getSaveDir().toStdPath().unwrapOrDefault() / "ffmpeg.log";

    std::wstring cmd = L"\"" + ffmpeg->wstring() + L"\" -y -hide_banner -loglevel warning -f rawvideo -pix_fmt rgba -s "
        + std::to_wstring(job->width) + L"x" + std::to_wstring(job->height) + L" -r " + std::to_wstring(m_fps) + L" -i -";
    if (auto song = songPath(layer->m_level); !song.empty()) {
        float offset = layer->m_levelSettings ? std::max(0.f, layer->m_levelSettings->m_songOffset) : 0.f;
        cmd += L" -ss " + std::to_wstring(offset) + L" -i \"" + song.wstring() + L"\" -map 0:v -map 1:a -af apad -shortest -c:a aac -b:a 256k";
    }
    // OpenGL hands rows over bottom first, and H.264 needs even dimensions.
    cmd += L" -vf vflip,crop=trunc(iw/2)*2:trunc(ih/2)*2,format=yuv420p -c:v libx264 -preset veryfast -crf " + std::to_wstring(crf)
        + L" -movflags +faststart \"" + job->output.wstring() + L"\"";

    SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &inherit, 1 << 22)) {
        error = "Windows couldn't open a pipe to ffmpeg.";
        return false;
    }
    Handle childInput(readEnd);
    job->pipe.reset(writeEnd);
    SetHandleInformation(writeEnd, HANDLE_FLAG_INHERIT, 0);
    Handle childLog(CreateFileW(job->log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));

    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = childInput.get();
    startup.hStdOutput = childLog.get();
    startup.hStdError = childLog.get();
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(ffmpeg->c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
        error = "ffmpeg.exe wouldn't start. Check the file chosen in this mod's settings.";
        return false;
    }
    CloseHandle(process.hThread);
    job->process.reset(process.hProcess);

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
    {
        std::lock_guard lock(m_job->mutex);
        m_job->frames.push_back(std::move(frame));
    }
    m_job->changed.notify_all();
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
