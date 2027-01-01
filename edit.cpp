#include "edit.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace hfw {
namespace {

constexpr double kShortest = 0.1; // seconds

// Always with a full stop, whatever Windows' language is.
std::string num(double v) {
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, std::isfinite(v) ? v : 0.0, std::chars_format::fixed, 4);
    return {buf, r.ptr};
}
std::string num(int v) { return std::to_string(v); }

double clamped(double v, double lo, double hi, double fallback) {
    return std::isfinite(v) ? std::clamp(v, lo, std::max(lo, hi)) : fallback;
}

// atempo only takes half to double speed cleanly, so go there in steps.
std::string tempo(double speed) {
    std::string out;
    for (; speed < 0.5 - 1e-9; speed /= 0.5) out += "atempo=0.5,";
    for (; speed > 2.0 + 1e-9; speed /= 2.0) out += "atempo=2,";
    return out + "atempo=" + num(speed);
}

constexpr char const* kStereo = "aformat=sample_fmts=fltp:sample_rates=48000:channel_layouts=stereo";

struct Graph {
    Args inputs;
    std::string filter;
    int count = 0;
    int input(std::initializer_list<std::string> args) {
        inputs.insert(inputs.end(), args);
        return count++;
    }
    void add(std::string const& chain) {
        if (!filter.empty()) filter += ';';
        filter += chain;
    }
};

// Joins the clips into [v] and [a], whichever are asked for, and lays the sounds over [a].
void build(Graph& g, Project const& p, int width, int height, int fps, bool picture, bool sound) {
    std::string joined;
    auto size = num(width) + ":" + num(height);
    for (size_t i = 0; i < p.clips.size(); ++i) {
        auto const& c = p.clips[i];
        auto n = std::to_string(i);
        int in = g.input({"-ss", num(c.in), "-t", num(c.out - c.in), "-i", c.path});
        auto from = "[" + std::to_string(in);
        if (picture) {
            std::string fade;
            double f = std::min(0.4, c.length() / 2);
            if (c.fade) fade = ",fade=t=in:d=" + num(f) + ",fade=t=out:st=" + num(c.length() - f) + ":d=" + num(f);
            g.add(from + ":v:0]setpts=(PTS-STARTPTS)/" + num(c.speed) + ",fps=" + num(fps) + ",scale=" + size
                + ":force_original_aspect_ratio=decrease,pad=" + size + ":(ow-iw)/2:(oh-ih)/2,setsar=1,format=yuv420p,tpad=stop=-1:stop_mode=clone,trim=duration="
                + num(c.length()) + fade + "[v" + n + "]");
            joined += "[v" + n + "]";
        }
        if (sound) {
            if (c.info.audio && c.volume > 0.0)
                g.add(from + ":a:0]aresample=48000,asetpts=PTS-STARTPTS," + tempo(c.speed) + ",volume=" + num(c.volume) + "," + kStereo
                    + ",apad,atrim=duration=" + num(c.length()) + (c.fade ? ",afade=t=in:d=0.2" : "") + "[a" + n + "]");
            else
                g.add("anullsrc=r=48000:cl=stereo," + std::string(kStereo) + ",atrim=duration=" + num(c.length()) + "[a" + n + "]");
            joined += "[a" + n + "]";
        }
    }
    bool mixed = sound && !p.sounds.empty();
    g.add(joined + "concat=n=" + std::to_string(p.clips.size()) + ":v=" + (picture ? "1" : "0") + ":a=" + (sound ? "1" : "0")
        + (picture ? "[v]" : "") + (sound ? mixed ? "[base]" : "[a]" : ""));
    if (!mixed) return;
    std::string all = "[base]";
    for (size_t i = 0; i < p.sounds.size(); ++i) {
        auto const& s = p.sounds[i];
        auto tag = "[s" + std::to_string(i) + "]";
        int in = g.input({"-ss", num(s.in), "-t", num(s.out - s.in), "-i", s.path});
        g.add("[" + std::to_string(in) + ":a:0]aresample=48000,asetrate=" + std::to_string(std::lround(48000 * s.pitch)) + ",aresample=48000,volume="
            + num(s.volume) + "," + kStereo + ",adelay=" + std::to_string(std::llround(s.start * 1000)) + ":all=1" + tag);
        all += tag;
    }
    g.add(all + "amix=inputs=" + std::to_string(p.sounds.size() + 1) + ":normalize=0:duration=first,alimiter=limit=0.95:level=0[a]");
}

Args assemble(Graph const& g, std::initializer_list<std::string> tail) {
    Args out{"-y", "-hide_banner", "-loglevel", "warning", "-nostdin"};
    out.insert(out.end(), g.inputs.begin(), g.inputs.end());
    out.insert(out.end(), {"-filter_complex", g.filter});
    out.insert(out.end(), tail);
    return out;
}

} // namespace

std::optional<MediaInfo> parseMedia(std::string_view log) {
    MediaInfo m;
    std::istringstream in{std::string(log)};
    bool known = false;
    for (std::string line; std::getline(in, line);) {
        if (auto at = line.find("Duration: "); at != std::string::npos) {
            int h = 0, min = 0;
            double s = 0.0;
            if (std::sscanf(line.c_str() + at, "Duration: %d:%d:%lf", &h, &min, &s) == 3) m.duration = h * 3600.0 + min * 60.0 + s;
            known = true;
        }
        if (line.find("Stream #") == std::string::npos) continue;
        if (line.find(": Audio: ") != std::string::npos) m.audio = true;
        // Cover art in music files shows up as a video stream too.
        if (line.find(": Video: ") != std::string::npos && line.find("(attached pic)") == std::string::npos && !m.video) {
            for (size_t i = line.find(": Video: "); i < line.size(); ++i) {
                int w = 0, h = 0;
                if (i > 0 && line[i - 1] == ' ' && std::sscanf(line.c_str() + i, "%5dx%5d", &w, &h) == 2 && w > 0 && h > 0) {
                    m.video = true;
                    m.width = w;
                    m.height = h;
                    break;
                }
            }
        }
    }
    if (!known || (!m.video && !m.audio) || m.duration <= 0.0) return std::nullopt;
    return m;
}

double Project::duration() const { return startOf(clips.size()); }

double Project::startOf(size_t clip) const {
    double t = 0.0;
    for (size_t i = 0; i < std::min(clip, clips.size()); ++i) t += clips[i].length();
    return t;
}

std::optional<std::pair<size_t, double>> Project::at(double time) const {
    double start = 0.0;
    for (size_t i = 0; i < clips.size(); ++i) {
        double length = clips[i].length();
        if (time < start + length || i + 1 == clips.size())
            return std::pair{i, clips[i].in + std::clamp(time - start, 0.0, std::max(0.0, length - 0.03)) * clips[i].speed};
        start += length;
    }
    return std::nullopt;
}

bool Project::split(double time) {
    auto here = this->at(time);
    if (!here) return false;
    auto [i, inside] = *here;
    auto& c = clips[i];
    if (inside - c.in < kShortest * c.speed || c.out - inside < kShortest * c.speed) return false;
    auto second = c;
    second.in = inside;
    c.out = inside;
    clips.insert(clips.begin() + static_cast<std::ptrdiff_t>(i) + 1, second);
    return true;
}

Project Project::from(double time) const {
    auto p = *this;
    if (time <= 0.0) return p;
    if (auto here = this->at(time)) {
        p.clips.erase(p.clips.begin(), p.clips.begin() + static_cast<std::ptrdiff_t>(here->first));
        p.clips.front().in = here->second;
        p.clips.front().fade = false; // it would fade in from wherever you pressed play
    }
    std::erase_if(p.sounds, [&](Sound& s) {
        s.start -= time;
        if (s.start < 0.0) { s.in -= s.start * s.pitch; s.start = 0.0; }
        return s.out - s.in < 0.02;
    });
    for (auto& t : p.titles) t.start -= time;
    return p;
}

void Project::tidy() {
    if (height != 720 && height != 1080 && height != 1440 && height != 2160) height = 1080;
    fps = std::clamp(fps, 24, 240);
    std::erase_if(clips, [](Clip const& c) { return c.path.empty() || !(c.info.duration > 0.0) || c.info.duration > 1e6; });
    for (auto& c : clips) {
        c.speed = clamped(c.speed, 0.1, 4.0, 1.0);
        double least = std::min(kShortest * c.speed, c.info.duration);
        c.in = clamped(c.in, 0.0, c.info.duration - least, 0.0);
        c.out = clamped(c.out, c.in + least, c.info.duration, c.info.duration);
        c.volume = clamped(c.volume, 0.0, 2.0, 1.0);
    }
    for (auto& t : titles) {
        t.start = clamped(t.start, 0.0, 1e6, 0.0);
        t.length = clamped(t.length, kShortest, 1e6, 3.0);
        t.x = clamped(t.x, 0.0, 1.0, 0.5);
        t.y = clamped(t.y, 0.0, 1.0, 0.5);
        t.size = clamped(t.size, 0.03, 0.5, 0.12);
        t.color = std::clamp(t.color, 0, static_cast<int>(std::size(kTitleColors)) - 1);
        t.font = std::max(0, t.font);
    }
    std::erase_if(sounds, [](Sound const& s) { return s.path.empty() || !(s.full > 0.0) || s.full > 1e6; });
    for (auto& s : sounds) {
        s.start = clamped(s.start, 0.0, 1e6, 0.0);
        s.pitch = clamped(s.pitch, 0.25, 4.0, 1.0);
        double least = std::min(0.05, s.full);
        s.in = clamped(s.in, 0.0, s.full - least, 0.0);
        s.out = clamped(s.out, s.in + least, s.full, s.full);
        s.volume = clamped(s.volume, 0.0, 2.0, 1.0);
    }
}

// ---------------------------------------------------------------- saving: one item per line, fields split by tabs

static std::string clean(std::string s) {
    for (auto& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

std::string saveProject(Project const& p) {
    std::string out = "HavocEdit\t1\t" + num(p.height) + "\t" + num(p.fps) + "\n";
    auto row = [&](char const* kind, std::initializer_list<std::string> fields) {
        out += kind;
        for (auto const& f : fields) out += "\t" + clean(f);
        out += "\n";
    };
    for (auto const& c : p.clips)
        row("clip", {c.path, c.name, num(c.info.duration), num(c.info.width), num(c.info.height), num(c.info.audio), num(c.in), num(c.out), num(c.speed), num(c.volume), num(c.fade)});
    for (auto const& t : p.titles)
        row("text", {t.text, num(t.start), num(t.length), num(t.x), num(t.y), num(t.size), num(t.color), num(t.font), num(t.fade)});
    for (auto const& s : p.sounds)
        row("sound", {s.path, s.name, num(s.start), num(s.in), num(s.out), num(s.full), num(s.volume), num(s.pitch)});
    return out;
}

std::optional<Project> loadProject(std::string_view text) {
    Project p;
    std::istringstream in{std::string(text)};
    bool first = true;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> f;
        for (size_t at = 0;;) {
            auto tab = line.find('\t', at);
            f.push_back(line.substr(at, tab == std::string::npos ? tab : tab - at));
            if (tab == std::string::npos) break;
            at = tab + 1;
        }
        auto real = [&](size_t i) { double v = 0.0; std::from_chars(f[i].data(), f[i].data() + f[i].size(), v); return v; };
        auto whole = [&](size_t i) { int v = 0; std::from_chars(f[i].data(), f[i].data() + f[i].size(), v); return v; };
        if (first) {
            if (f.size() < 4 || f[0] != "HavocEdit" || f[1] != "1") return std::nullopt;
            p.height = whole(2);
            p.fps = whole(3);
            first = false;
        } else if (f[0] == "clip" && f.size() >= 12) {
            Clip c;
            c.path = f[1]; c.name = f[2];
            c.info = {real(3), whole(4), whole(5), true, whole(6) != 0};
            c.in = real(7); c.out = real(8); c.speed = real(9); c.volume = real(10); c.fade = whole(11) != 0;
            p.clips.push_back(std::move(c));
        } else if (f[0] == "text" && f.size() >= 10) {
            p.titles.push_back({f[1], real(2), real(3), real(4), real(5), real(6), whole(7), whole(8), whole(9) != 0});
        } else if (f[0] == "sound" && f.size() >= 9) {
            p.sounds.push_back({f[1], f[2], real(3), real(4), real(5), real(6), real(7), real(8)});
        }
    }
    if (first) return std::nullopt;
    p.tidy();
    return p;
}

// ---------------------------------------------------------------- commands

Args exportArgs(Project const& p, std::vector<TitleImage> const& images, int quality, std::string const& output) {
    Graph g;
    build(g, p, p.width(), p.height, p.fps, true, true);
    std::string last = "[v]";
    double total = p.duration();
    for (size_t i = 0; i < std::min(images.size(), p.titles.size()); ++i) {
        auto const& t = p.titles[i];
        auto const& image = images[i];
        double end = std::min(t.start + t.length, total);
        if (image.width <= 0 || image.height <= 0 || image.showWidth <= 0 || image.showHeight <= 0 || end - t.start < 0.02) continue;
        auto n = std::to_string(i);
        int in = g.input({"-f", "rawvideo", "-pix_fmt", "rgba", "-s", num(image.width) + "x" + num(image.height), "-r", num(p.fps), "-i", image.path});
        double length = end - t.start, f = std::min(0.3, length / 2);
        g.add("[" + std::to_string(in) + ":v]vflip,scale=" + num(image.showWidth) + ":" + num(image.showHeight) + ",loop=loop=-1:size=1:start=0,setpts=N/" + num(p.fps) + "/TB,trim=duration=" + num(length)
            + (t.fade ? ",fade=t=in:d=" + num(f) + ":alpha=1,fade=t=out:st=" + num(length - f) + ":d=" + num(f) + ":alpha=1" : "")
            + ",setpts=PTS+" + num(t.start) + "/TB[t" + n + "]");
        g.add(last + "[t" + n + "]overlay=x=" + num(t.x) + "*W-w/2:y=" + num(1.0 - t.y) + "*H-h/2:eof_action=pass:format=auto[o" + n + "]");
        last = "[o" + n + "]";
    }
    g.add(last + "format=yuv420p[final]");
    return assemble(g, {"-map", "[final]", "-map", "[a]", "-t", num(total), "-c:v", "libx264", "-preset", "veryfast", "-crf", num(quality), "-c:a", "aac", "-b:a", "256k",
        "-movflags", "+faststart", "-progress", "pipe:1", "-nostats", output});
}

Args previewArgs(Project const& p, int width, int height, int fps) {
    Graph g;
    build(g, p, width, height, fps, true, false);
    return assemble(g, {"-map", "[v]", "-f", "rawvideo", "-pix_fmt", "rgba", "pipe:1"});
}

Args audioArgs(Project const& p, std::string const& output) {
    Graph g;
    build(g, p, 2, 2, 1, false, true);
    return assemble(g, {"-map", "[a]", "-t", num(p.duration()), "-c:a", "pcm_s16le", output});
}

Args frameArgs(Clip const& clip, double at, int width, int height) {
    auto size = num(width) + ":" + num(height);
    return {"-hide_banner", "-loglevel", "error", "-nostdin", "-ss", num(std::max(0.0, at)), "-i", clip.path, "-frames:v", "1", "-vf",
        "scale=" + size + ":force_original_aspect_ratio=decrease,pad=" + size + ":(ow-iw)/2:(oh-ih)/2", "-f", "rawvideo", "-pix_fmt", "rgba", "pipe:1"};
}

std::optional<double> parseProgress(std::string_view line) {
    constexpr std::string_view kKey = "out_time_us=";
    if (!line.starts_with(kKey)) return std::nullopt;
    line.remove_prefix(kKey.size());
    int64_t us = 0;
    if (std::from_chars(line.data(), line.data() + line.size(), us).ec != std::errc{}) return std::nullopt; // "N/A" at first
    return std::max(0.0, static_cast<double>(us) / 1e6);
}

Args mixdownArgs(Mixdown const& m) {
    Args out{"-y", "-hide_banner", "-loglevel", "warning", "-nostdin", "-i", m.video};
    std::string filter, tags;
    int n = 0;
    auto add = [&](std::string const& chain) {
        ++n;
        auto tag = "[m" + std::to_string(n) + "]";
        filter += "[" + std::to_string(n) + ":a:0]" + chain + "," + kStereo + ",apad" + tag + ";";
        tags += tag;
    };
    if (!m.song.empty()) {
        out.insert(out.end(), {"-ss", num(m.songOffset), "-i", m.song});
        add("aresample=48000,asetrate=" + std::to_string(std::lround(48000 * m.speed)) + ",aresample=48000");
    }
    if (!m.bells.empty()) {
        out.insert(out.end(), {"-i", m.bells});
        add("aresample=48000");
    }
    out.insert(out.end(), {"-c:v", "copy"});
    if (n > 0) {
        filter += tags + "amix=inputs=" + std::to_string(n) + ":normalize=0,alimiter=limit=0.95:level=0,atrim=duration=" + num(m.length) + "[a]";
        out.insert(out.end(), {"-filter_complex", filter, "-map", "0:v:0", "-map", "[a]", "-c:a", "aac", "-b:a", "256k"});
    }
    out.insert(out.end(), {"-movflags", "+faststart", m.output});
    return out;
}

} // namespace hfw
