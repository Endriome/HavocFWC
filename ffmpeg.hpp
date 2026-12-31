#pragma once
// Fetches FFmpeg when the player asks for it: a fixed version from gyan.dev, the Windows builds
// ffmpeg.org links to, checked against its known fingerprint before anything is kept.
#include <Geode/utils/web.hpp>

#include <atomic>
#include <string>

namespace hfw {

class FfmpegInstaller {
public:
    enum class State { Idle, Downloading, Installing, Done, Failed };
    static constexpr int kMegabytes = 92;

    static FfmpegInstaller& get();
    void start();
    void cancel();
    State state() const { return m_state; }
    float progress() const { return m_progress; }  // 0 to 1 while downloading
    std::string const& error() const { return m_error; }

private:
    void received(geode::utils::web::WebResponse response);
    void finish(State state, std::string error = {});
    State m_state = State::Idle;
    std::atomic<float> m_progress = 0.f;
    std::string m_error;
    geode::async::TaskHolder<geode::utils::web::WebResponse> m_task;
};

} // namespace hfw
