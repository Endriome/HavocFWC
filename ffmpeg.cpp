#include "ffmpeg.hpp"

#include <Geode/Geode.hpp>
#include <Geode/utils/crypto.hpp>
#include <asp/fs/std.hpp>

#include <filesystem>
#include <thread>

using namespace geode::prelude;

namespace hfw {

static constexpr char const* kUrl = "https://github.com/GyanD/codexffmpeg/releases/download/7.1.1/ffmpeg-7.1.1-essentials_build.zip";
static constexpr char const* kSha256 = "04861d3339c5ebe38b56c19a15cf2c0cc97f5de4fa8910e4d47e5e6404e4a2d4";
static constexpr char const* kEntry = "ffmpeg-7.1.1-essentials_build/bin/ffmpeg.exe";

FfmpegInstaller& FfmpegInstaller::get() {
    static auto* f = new FfmpegInstaller(); // outlives everything, so a download never does
    return *f;
}

void FfmpegInstaller::start() {
    if (m_state == State::Downloading || m_state == State::Installing) return;
    m_state = State::Downloading;
    m_progress = 0.f;
    m_error.clear();
    auto request = web::WebRequest();
    request.onProgress([this](web::WebProgress const& p) { m_progress = p.downloadProgress().value_or(0.f) / 100.f; });
    m_task.spawn("FFmpeg download", request.get(kUrl), [this](web::WebResponse response) { this->received(std::move(response)); });
}

void FfmpegInstaller::cancel() {
    if (m_state != State::Downloading) return;
    m_task.cancel();
    m_state = State::Idle;
}

void FfmpegInstaller::finish(State state, std::string error) {
    m_state = state;
    m_error = std::move(error);
    if (state == State::Failed) log::error("FFmpeg install failed: {}", m_error);
}

void FfmpegInstaller::received(web::WebResponse response) {
    if (!response.ok())
        return finish(State::Failed, fmt::format("The download didn't finish (code {}). Check your internet and try again.", response.code()));
    m_state = State::Installing;
    auto target = Mod::get()->getConfigDir() / "ffmpeg.exe";
    std::thread([response = std::move(response), target] {
        std::string error;
        auto const& zip = response.data();
        if (fmt::format("{}", geode::sha256(std::span<uint8_t const>(zip.data(), zip.size()))) != kSha256) {
            error = "The downloaded file wasn't the expected one, so it was thrown away.";
        } else if (auto open = file::Unzip::create(zip); !open) {
            error = "The download couldn't be opened.";
        } else {
            // Unpack beside the real name first, so a half-written ffmpeg.exe is never picked up.
            auto unzip = std::move(open).unwrap();
            auto part = asp::fs::Path(target.string() + ".part");
            if (auto res = unzip.extractTo(kEntry, part); !res) {
                error = "FFmpeg couldn't be unpacked. Is the disk full?";
            } else {
                std::error_code ec;
                std::filesystem::rename(part.toStdPath().unwrapOrDefault(), target.toStdPath().unwrapOrDefault(), ec);
                if (ec) error = "FFmpeg couldn't be put in place.";
            }
        }
        Loader::get()->queueInMainThread([error] {
            FfmpegInstaller::get().finish(error.empty() ? State::Done : State::Failed, error);
        });
    }).detach();
}

} // namespace hfw
