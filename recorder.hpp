#pragma once
// Films the game window straight into an mp4 through ffmpeg.exe.
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

class PlayLayer;

namespace hfw {

class Recorder {
public:
    Recorder();
    ~Recorder();

    static std::optional<std::filesystem::path> findFfmpeg();
    static std::filesystem::path outputFolder();

    bool start(PlayLayer* layer, std::string const& name, std::string& error);
    void capture();   // once per drawn frame
    void finish();    // returns at once; the file is completed in the background
    bool running() const { return m_job != nullptr; }
    float frameTime() const { return 1.f / static_cast<float>(m_fps); }

private:
    struct Job;
    std::shared_ptr<Job> m_job;
    int m_fps = 60;
};

} // namespace hfw
