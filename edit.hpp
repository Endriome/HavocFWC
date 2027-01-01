#pragma once
// The video editor's project, and the FFmpeg commands that turn it into pictures and sound.
// Knows nothing about the game, so it can be tested on its own.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hfw {

using Args = std::vector<std::string>; // UTF-8, unquoted

struct MediaInfo {
    double duration = 0.0;
    int width = 0, height = 0;
    bool video = false, audio = false;
};
// Reads what `ffmpeg -i file` prints about a file.
std::optional<MediaInfo> parseMedia(std::string_view log);

struct Clip {
    std::string path, name;
    MediaInfo info;
    double in = 0.0, out = 0.0;   // the part of the file that's used, in seconds
    double speed = 1.0;
    double volume = 1.0;
    bool fade = false;            // from and to black
    double length() const { return (out - in) / speed; }
};

struct Title {
    std::string text = "Text";
    double start = 0.0, length = 3.0;
    double x = 0.5, y = 0.5;      // centre, as a part of the picture, from the bottom left
    double size = 0.12;           // height of a line, as a part of the picture's height
    int color = 0;                // index into kTitleColors
    int font = 0;
    bool fade = true;
};
struct TitleColor { uint8_t r, g, b; };
inline constexpr TitleColor kTitleColors[] = {{255, 255, 255}, {255, 92, 88}, {255, 176, 80}, {255, 255, 110}, {138, 250, 150},
    {116, 196, 255}, {186, 122, 255}, {255, 132, 236}, {20, 20, 26}};

struct Sound {
    std::string path, name;
    double start = 0.0;
    double in = 0.0, out = 0.0;   // the part of the file that's used
    double full = 0.0;            // how long the file is
    double volume = 1.0, pitch = 1.0;
    double length() const { return (out - in) / pitch; }
};

struct Project {
    int height = 1080, fps = 60;  // always 16:9
    std::vector<Clip> clips;      // one after the other
    std::vector<Title> titles;
    std::vector<Sound> sounds;

    int width() const { return height * 16 / 9 / 2 * 2; }
    double duration() const;
    double startOf(size_t clip) const;
    // The clip showing at a time, and how far into its file that is.
    std::optional<std::pair<size_t, double>> at(double time) const;
    // Cuts the clip under `time` in two. False if that's too close to one of its ends.
    bool split(double time);
    // The project as it would be if it began at `time`.
    Project from(double time) const;
    void tidy();                  // puts every value in range
};

std::string saveProject(Project const& p);
std::optional<Project> loadProject(std::string_view text);

// A title drawn by the game: raw RGBA, bottom row first, as OpenGL gives it.
struct TitleImage {
    std::string path;
    int width = 0, height = 0;          // of the file
    int showWidth = 0, showHeight = 0;  // in the finished video
};

// The finished video. `images` holds one picture per title.
Args exportArgs(Project const& p, std::vector<TitleImage> const& images, int quality, std::string const& output);
// Small raw RGBA frames on stdout, paced by whoever reads them. Titles are left out: the editor draws those itself.
Args previewArgs(Project const& p, int width, int height, int fps);
// Everything you'd hear, as a WAV file.
Args audioArgs(Project const& p, std::string const& output);
// One raw RGBA frame on stdout.
Args frameArgs(Clip const& clip, double at, int width, int height);

// Seconds done, from a line of `-progress` output.
std::optional<double> parseProgress(std::string_view line);

// Puts a recording together: the filmed picture, the level's song and the click bells.
struct Mixdown {
    std::string video, song, bells;  // the last two may be empty
    double songOffset = 0.0;
    double speed = 1.0;              // the song slows down and drops in pitch with the game
    double length = 0.0;
    std::string output;
};
Args mixdownArgs(Mixdown const& m);

} // namespace hfw
