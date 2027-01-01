#pragma once
// Films the game window straight into an mp4 through ffmpeg.exe.
#include "bells.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class PlayLayer;

namespace hfw {

class Recorder {
public:
    struct Options {
        double speed = 1.0;   // of the game; the song is slowed to match
        bool song = true;
        int height = 0;       // scale the video to this, 0 for the window's own size
    };
    Recorder();
    ~Recorder();

    static std::optional<std::filesystem::path> findFfmpeg();
    static std::filesystem::path outputFolder();

    bool start(PlayLayer* layer, std::string const& name, Options const& options, std::string& error);
    void capture();             // once per drawn frame
    void ring(Ring ring);       // a bell, at the frame about to be drawn
    void finish();              // returns at once; the file is completed in the background
    bool running() const { return m_job != nullptr; }
    float frameTime() const { return 1.f / static_cast<float>(m_fps); } // of video

private:
    struct Job;
    std::shared_ptr<Job> m_job;
    int m_fps = 60;
};

} // namespace hfw
