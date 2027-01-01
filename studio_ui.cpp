#include "studio.hpp"
#include "ffmpeg.hpp"
#include "recorder.hpp"
#include "sounds.hpp"
#include "ui.hpp"
#include "widgets.hpp"

#include <Geode/binding/FMODAudioEngine.hpp>

#include <fstream>
#include <utility>

using namespace geode::prelude;

namespace hfw {

namespace {

constexpr ccColor3B kPink{206, 76, 170}, kVideo{84, 66, 190}, kTitle{206, 76, 170}, kSound{38, 140, 104};
constexpr float kRuler = 12.f, kVideoH = 25.f, kLane = 12.5f;

struct Font { char const* name; char const* file; };
constexpr std::array<Font, 9> kFonts{{{"Pusab", "bigFont.fnt"}, {"Gold", "goldFont.fnt"}, {"Plain", "chatFont.fnt"}, {"Font 1", "gjFont01.fnt"}, {"Font 4", "gjFont04.fnt"},
    {"Font 7", "gjFont07.fnt"}, {"Font 9", "gjFont09.fnt"}, {"Font 12", "gjFont12.fnt"}, {"Font 16", "gjFont16.fnt"}}};

std::string clock(double t) {
    t = std::max(0.0, t);
    int minutes = static_cast<int>(t / 60.0);
    return fmt::format("{}:{:04.1f}", minutes, std::floor((t - minutes * 60) * 10.0) / 10.0);
}

CCLabelBMFont* titleLabel(Title const& t, float lineHeight) {
    auto* l = CCLabelBMFont::create(t.text.c_str(), kFonts[static_cast<size_t>(t.font) % kFonts.size()].file);
    l->setScale(lineHeight / std::max(1.f, l->getContentSize().height));
    auto c = kTitleColors[t.color];
    l->setColor({c.r, c.g, c.b});
    return l;
}

// Draws a title the way it'll look in the video and writes its pixels to a file.
std::optional<TitleImage> drawTitle(Title const& t, int pictureHeight) {
    if (t.text.empty()) return std::nullopt;
    auto* label = titleLabel(t, 100.f);
    auto natural = label->getScaledContentSize(); // at 100 points high
    float want = static_cast<float>(t.size) * static_cast<float>(pictureHeight);
    // No bigger than needed, nor than a graphics card will take. FFmpeg stretches the rest of the way.
    float factor = CCDirector::get()->getContentScaleFactor();
    float high = std::min({want / factor, 400.f, 3600.f / factor / std::max(1.f, natural.width) * 100.f});
    label->setScale(label->getScale() * high / 100.f);
    float pad = high * 0.12f;
    int w = static_cast<int>(std::ceil(natural.width * high / 100.f + 2 * pad)), h = static_cast<int>(std::ceil(high + 2 * pad));
    label->setPosition({static_cast<float>(w) / 2, static_cast<float>(h) / 2});

    // Drawn once over black and once over white: the difference says how see-through each pixel is,
    // without having to know how the game blends its fonts.
    auto* target = CCRenderTexture::create(w, h);
    if (!target) return std::nullopt;
    std::array<std::vector<uint8_t>, 2> shots;
    GLint view[4] = {};
    for (int i = 0; i < 2; ++i) {
        float back = static_cast<float>(i);
        target->beginWithClear(back, back, back, 1.f);
        label->visit();
        glGetIntegerv(GL_VIEWPORT, view);
        shots[static_cast<size_t>(i)].resize(static_cast<size_t>(std::max(0, view[2])) * static_cast<size_t>(std::max(0, view[3])) * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, view[2], view[3], GL_RGBA, GL_UNSIGNED_BYTE, shots[static_cast<size_t>(i)].data());
        target->end();
    }
    auto& black = shots[0];
    auto const& white = shots[1];
    if (black.empty()) return std::nullopt;
    for (size_t p = 0; p < black.size(); p += 4) {
        int gap = 0;
        for (size_t c = 0; c < 3; ++c) gap += white[p + c] - black[p + c];
        int alpha = std::clamp(255 - gap / 3, 0, 255);
        for (size_t c = 0; c < 3; ++c) black[p + c] = alpha ? static_cast<uint8_t>(std::min(255, black[p + c] * 255 / alpha)) : 0;
        black[p + 3] = static_cast<uint8_t>(alpha);
    }
    TitleImage out;
    auto path = scratchFile("title", ".raw");
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<char const*>(black.data()), static_cast<std::streamsize>(black.size()));
    file.close();
    if (!file) return std::nullopt;
    out.path = utf8(path);
    out.width = view[2];
    out.height = view[3];
    float grow = want / high;
    out.showWidth = std::max(2, static_cast<int>(std::lround(static_cast<float>(w) * grow)));
    out.showHeight = std::max(2, static_cast<int>(std::lround(static_cast<float>(h) * grow)));
    return out;
}

template <class T>
T cycle(T value, int by, T count) { return static_cast<T>((value + by % count + count) % count); }

float stepped(std::initializer_list<float> steps, double now, int by) {
    float out = by > 0 ? *(steps.end() - 1) : *steps.begin();
    if (by > 0) { for (float s : steps) if (s > now + 1e-4) { out = s; break; } }
    else for (float s : steps) if (s < now - 1e-4) out = s;
    return out;
}

} // namespace

// ---------------------------------------------------------------- the screen

void StudioPopup::open() {
    if (CCScene::get()->getChildByID("studio"_spr)) return;
    if (!Recorder::findFfmpeg()) return FfmpegPopup::open(); // nothing in here works without it
    auto* p = new StudioPopup();
    if (!p->init()) { delete p; return; }
    p->autorelease();
    p->setID("studio"_spr);
    p->show();
}

bool StudioPopup::init() {
    auto win = CCDirector::get()->getWinSize();
    CCSize size{win.width - 30.f, win.height - 20.f};
    if (!Popup::init(size, "square02b_001.png")) return false;
    m_noElasticity = true;
    m_bgSprite->setColor(kBack);
    m_bgSprite->setOpacity(255);
    m_body = CCNode::create();
    m_mainLayer->addChild(m_body, 2);

    // Preview on the left, settings of whatever is selected on the right, the timeline below.
    float w = size.width, h = size.height;
    float tracks = kRuler + kVideoH + 4 * kLane + 8.f;
    float room = h - 30.f - 30.f - tracks - 18.f;
    float viewW = std::min(room * 16.f / 9.f, w * 0.52f), viewH = viewW * 9.f / 16.f;
    m_view = {12.f, h - 30.f - viewH, viewW, viewH};
    m_side = {20.f + viewW, h - 30.f - room, w - viewW - 32.f, room};
    m_area = {12.f, 11.f, w - 24.f, tracks};

    put(m_body, text("Video Editor", 0.45f, kText, std::min(110.f, m_view.getMaxX() - 128.f)), 28.f, h - 15.f, kLeft);
    m_clock = put(m_body, text("", 0.36f, kDim), m_view.getMaxX(), h - 15.f, kRight);

    put(m_body, card(m_view.size, {0, 0, 0}, 0.05f), m_view.getMidX(), m_view.getMidY());
    m_pixels.assign(static_cast<size_t>(kPreviewW) * kPreviewH * 4, 0);
    m_texture = new CCTexture2D();
    m_texture->initWithData(m_pixels.data(), kCCTexture2DPixelFormat_RGBA8888, kPreviewW, kPreviewH, {static_cast<float>(kPreviewW), static_cast<float>(kPreviewH)});
    m_texture->release(); // the Ref holds it
    m_screen = CCSprite::createWithTexture(m_texture);
    m_screen->setScaleX(viewW / m_screen->getContentSize().width);
    m_screen->setScaleY(viewH / m_screen->getContentSize().height);
    m_screen->setVisible(false);
    put(m_body, m_screen, m_view.getMidX(), m_view.getMidY());
    auto* stencil = CCLayerColor::create({255, 255, 255, 255}, viewW, viewH);
    auto* clip = CCClippingNode::create(stencil);
    clip->setPosition(m_view.origin);
    m_body->addChild(clip, 1);
    m_titles = CCNode::create();
    clip->addChild(m_titles);
    m_status = put(m_body, text("", 0.4f, kText, viewW - 20.f), m_view.getMidX(), m_view.getMidY());
    m_status->setZOrder(2);

    for (auto** node : {&m_tools, &m_inspector, &m_tracks}) {
        *node = CCNode::create();
        m_body->addChild(*node, 2);
    }
    m_head = CCNode::create();
    put(m_head, card({1.6f, m_area.size.height - 2.f}, {255, 255, 255}, 0.03f), 0.f, m_area.size.height / 2 - 1.f);
    put(m_head, card({7.f, 7.f}, kRed, 0.1f), 0.f, m_area.size.height - 5.f);
    m_body->addChild(m_head, 4);

    // The menu song would play over the video otherwise.
    if (auto* music = FMODAudioEngine::sharedEngine()->m_backgroundMusicChannel) {
        bool paused = true;
        music->getPaused(&paused);
        m_musicWasOn = !paused;
        if (m_musicWasOn) music->setPaused(true);
    }
    Studio::get().forgetExport();
    this->fitTimeline();
    this->changed();
    this->setMouseEnabled(true);
    this->setKeypadEnabled(true);
    this->scheduleUpdate();
    return true;
}

void StudioPopup::onClose(CCObject* sender) {
    this->unscheduleUpdate();
    Studio::get().commit();
    Studio::get().stop();
    if (m_musicWasOn)
        if (auto* music = FMODAudioEngine::sharedEngine()->m_backgroundMusicChannel) music->setPaused(false);
    Popup::onClose(sender);
}

void StudioPopup::update(float) {
    auto& s = Studio::get();
    s.update();
    if (m_seen != s.version) {
        bool first = m_seen < 0;
        m_seen = s.version;
        if (!first) { this->fitTimeline(); this->changed(); }
    }
    if (s.playing()) {
        m_time = s.time();
        this->moveHead();
        this->fillTitles();
        float x = this->timeToX(m_time);
        if (x > m_area.getMaxX() - 10.f || x < m_area.getMinX()) { m_left = m_time; this->fillTimeline(); }
    }
    if (m_wasPlaying != s.playing()) { m_wasPlaying = s.playing(); this->fillTools(); }
    if (s.takePicture(m_pixels) && m_pixels.size() == static_cast<size_t>(kPreviewW) * kPreviewH * 4) {
        ccGLBindTexture2D(m_texture->getName());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kPreviewW, kPreviewH, GL_RGBA, GL_UNSIGNED_BYTE, m_pixels.data());
        m_screen->setVisible(!s.project.clips.empty());
    }
    m_status->setString(s.project.clips.empty() ? "Add a video to start" : s.preparing() ? "Getting ready" : "");
}

void StudioPopup::changed() {
    auto& p = Studio::get().project;
    size_t count = m_kind == Kind::Clip ? p.clips.size() : m_kind == Kind::Title ? p.titles.size() : m_kind == Kind::Sound ? p.sounds.size() : 1;
    if (m_index >= count) { m_kind = Kind::None; m_index = 0; }
    Studio::get().commit();
    this->fillTools();
    this->fillInspector();
    this->fillTimeline();
    this->seek(m_time);
}

void StudioPopup::select(Kind kind, size_t index) {
    m_kind = kind;
    m_index = index;
    this->fillInspector();
    this->fillTimeline();
    this->fillTitles();
}

void StudioPopup::seek(double time) {
    auto& s = Studio::get();
    s.stop();
    m_time = std::clamp(time, 0.0, s.project.duration());
    s.want(m_time);
    this->moveHead();
    this->fillTitles();
}

void StudioPopup::moveHead() {
    float x = this->timeToX(m_time);
    m_head->setPosition({x, m_area.origin.y});
    m_head->setVisible(x >= m_area.getMinX() - 1.f && x <= m_area.getMaxX() + 1.f);
    m_clock->setString((clock(m_time) + " / " + clock(Studio::get().project.duration())).c_str());
}

void StudioPopup::fillTitles() {
    m_titles->removeAllChildren();
    auto const& p = Studio::get().project;
    for (size_t i = 0; i < p.titles.size(); ++i) {
        auto const& t = p.titles[i];
        double in = m_time - t.start;
        bool mine = m_kind == Kind::Title && m_index == i && !Studio::get().playing();
        if (!mine && (in < 0.0 || in >= t.length)) continue;
        auto* l = put(m_titles, titleLabel(t, static_cast<float>(t.size) * m_view.size.height), static_cast<float>(t.x) * m_view.size.width, static_cast<float>(t.y) * m_view.size.height);
        double f = std::min(0.3, t.length / 2);
        double shown = t.fade && !mine ? std::clamp(std::min(in, t.length - in) / f, 0.0, 1.0) : 1.0;
        l->setOpacity(static_cast<GLubyte>(255 * shown));
        if (!mine) continue;
        auto size = l->getScaledContentSize();
        auto* frame = put(m_titles, card({size.width + 8.f, size.height + 4.f}, kPink, 0.12f, 70), l->getPositionX(), l->getPositionY());
        frame->setZOrder(-1);
    }
}

// ---- buttons under the preview

void StudioPopup::fillTools() {
    m_tools->removeAllChildren();
    auto& s = Studio::get();
    auto* menu = menuAt(m_tools);
    float y = m_area.getMaxY() + 15.f, x = m_area.getMinX();
    float unit = m_area.size.width / 515.f;
    auto tool = [&](char const* name, ccColor3B color, float width, std::function<void()> action) {
        width *= unit;
        button(pill(name, color, {width, 21.f}), x + width / 2, y, menu, std::move(action));
        x += width + 5.f * unit;
    };
    tool(s.playing() ? "Stop" : "Play", s.playing() ? kRed : kAccent, 58.f, [this] {
        if (Studio::get().playing()) this->seek(m_time);
        else Studio::get().play(m_time);
    });
    tool("+ Video", kVideo, 68.f, [this] { this->addMedia(true); });
    tool("+ Text", kTitle, 62.f, [this] { this->addText(); });
    tool("+ Sound", kSound, 68.f, [this] { this->addMedia(false); });
    tool("Split", kLine, 50.f, [this] { if (Studio::get().project.split(m_time)) this->changed(); });
    tool("Delete", kLine, 56.f, [this] { this->remove(); });
    tool("Undo", kLine, 50.f, [this] { if (Studio::get().undo()) this->changed(); });
    tool("-", kLine, 24.f, [this] { m_scale = std::max(0.5, m_scale / 1.5); this->fillTimeline(); });
    tool("+", kLine, 24.f, [this] { m_scale = std::min(400.0, m_scale * 1.5); m_left = std::max(0.0, m_time - m_area.size.width / m_scale / 2); this->fillTimeline(); });
    float top = m_size.height - 15.f, right = m_size.width - 12.f;
    button(pill("Export", kGreen, {72.f, 21.f}), right - 36.f, top, menu, [this] { this->startExport(); });
    button(pill("New", kLine, {42.f, 21.f}), right - 98.f, top, menu, [this] {
        createQuickPopup("New video", "Start over with an empty timeline? You can still press <cy>Undo</c>.", "Cancel", "Start over", [self = Ref(this)](FLAlertLayer*, bool yes) {
            if (!yes) return;
            Studio::get().clear();
            self->changed();
        });
    });
}

void StudioPopup::addText() {
    Title t;
    t.start = m_time;
    Studio::get().project.titles.push_back(t);
    m_kind = Kind::Title;
    m_index = Studio::get().project.titles.size() - 1;
    this->changed();
}

void StudioPopup::addMedia(bool video) {
    std::vector<ListPopup::Row> rows;
    std::error_code ec;
    auto folder = video ? Recorder::outputFolder() : saveFolder() / "sounds";
    double at = m_time;
    auto add = [video, at](std::filesystem::path const& path, std::string const& name) {
        if (video) Studio::get().addVideo(path);
        else Studio::get().addSound(path, name, at);
    };
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> found;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        auto type = lower(utf8(it->path().extension()));
        bool fits = video ? type == ".mp4" || type == ".mov" || type == ".mkv" || type == ".webm" || type == ".avi"
                          : type == ".wav" || type == ".mp3" || type == ".ogg" || type == ".flac" || type == ".m4a";
        std::error_code skip;
        if (fits) found.emplace_back(it->last_write_time(skip), it->path());
    }
    std::ranges::sort(found, std::greater{});
    for (auto const& [time, path] : found) rows.push_back({utf8(path.stem()), video ? "Recording" : "Your sound", [add, path] { add(path, utf8(path.stem())); }});
    if (!video)
        for (auto slot : {kReapers + 0, kBells + 0})
            for (size_t i = 0, n = slot == kReapers ? std::size(kReapers) : std::size(kBells); i < n; ++i)
                rows.push_back({slot[i].name, "Built in", [add, c = slot[i]] { add(fromUtf8(resourcePath(c.file)), c.name); }});
    ListPopup::open(video ? "Add a video" : "Add a sound", video ? "No recordings yet. Press Browse to pick any video" : "", std::move(rows), [video, add] {
        auto types = video ? std::vector<std::string>{"*.mp4", "*.mov", "*.mkv", "*.webm", "*.avi"} : std::vector<std::string>{"*.wav", "*.mp3", "*.ogg", "*.flac", "*.m4a"};
        pickFile(video ? "Videos" : "Sounds", types, [add](std::filesystem::path const& path) { add(path, utf8(path.stem())); });
    }, folder);
}

void StudioPopup::remove() {
    auto& p = Studio::get().project;
    auto drop = [&](auto& list) { if (m_index < list.size()) list.erase(list.begin() + static_cast<std::ptrdiff_t>(m_index)); };
    if (m_kind == Kind::None) return Notification::create("Press something on the timeline first", NotificationIcon::Info)->show();
    if (m_kind == Kind::Clip) drop(p.clips);
    else if (m_kind == Kind::Title) drop(p.titles);
    else drop(p.sounds);
    m_kind = Kind::None;
    this->changed();
}

void StudioPopup::startExport() {
    auto& s = Studio::get();
    if (s.state() == Studio::State::Working) return ExportPopup::open();
    if (s.project.clips.empty()) return Notification::create("Add a video first", NotificationIcon::Info)->show();
    this->seek(m_time);
    std::vector<TitleImage> images;
    for (auto const& t : s.project.titles) images.push_back(drawTitle(t, s.project.height).value_or(TitleImage{}));
    s.exportVideo(std::move(images));
    ExportPopup::open();
}

// ---- settings of what's selected

void StudioPopup::fillInspector() {
    m_inspector->removeAllChildren();
    auto& p = Studio::get().project;
    put(m_inspector, card(m_side.size, kCard, 0.35f, 215), m_side.origin.x, m_side.origin.y, kCorner);
    auto* menu = menuAt(m_inspector);
    float x = m_side.origin.x + 10.f, w = m_side.size.width - 20.f, y = m_side.getMaxY() - 12.f;
    auto heading = [&](std::string const& s, ccColor3B color) { put(m_inspector, text(s, 0.36f, color, w), x, y, kLeft); y -= 17.f; };
    auto row = [&](char const* name, std::string const& value, std::function<void(int)> const& step) {
        stepper(m_inspector, menu, x, y, w, name, value, [this, step](int by) { step(by); this->changed(); });
        y -= 17.f;
    };
    auto percent = [](double v) { return fmt::format("{:.0f}%", v * 100.0); };

    if (m_kind == Kind::Clip) {
        auto& c = p.clips[m_index];
        heading(c.name, {190, 176, 255});
        row("Speed", fmt::format("{:.3g}x", c.speed), [&c](int by) { c.speed = stepped({0.1f, 0.25f, 0.5f, 0.75f, 1.f, 1.25f, 1.5f, 2.f, 3.f, 4.f}, c.speed, by); });
        row("Volume", c.info.audio ? percent(c.volume) : "None", [&c](int by) { c.volume = std::clamp(c.volume + 0.1 * by, 0.0, 2.0); });
        row("Fade in and out", c.fade ? "On" : "Off", [&c](int) { c.fade = !c.fade; });
        row("Starts at", clock(c.in), [&c](int by) { c.in += 0.1 * by; });
        row("Ends at", clock(c.out), [&c](int by) { c.out += 0.1 * by; });
        row("Order", fmt::format("{} of {}", m_index + 1, p.clips.size()), [this, &p](int by) {
            auto to = static_cast<std::ptrdiff_t>(m_index) + by;
            if (to < 0 || to >= static_cast<std::ptrdiff_t>(p.clips.size())) return;
            std::swap(p.clips[m_index], p.clips[static_cast<size_t>(to)]);
            m_index = static_cast<size_t>(to);
        });
    } else if (m_kind == Kind::Title) {
        auto& t = p.titles[m_index];
        auto* input = TextInput::create(w / 0.75f, "Your text", "chatFont.fnt");
        input->setScale(0.75f);
        input->setCommonFilter(CommonFilter::Any);
        input->setMaxCharCount(120);
        input->setString(t.text);
        input->setCallback([this](std::string const& s) {
            auto& titles = Studio::get().project.titles;
            if (m_kind != Kind::Title || m_index >= titles.size()) return;
            titles[m_index].text = s;
            this->fillTitles();
            this->fillTimeline();
        });
        put(m_inspector, input, x + w / 2, y - 1.f);
        y -= 20.5f;
        row("Size", percent(t.size), [&t](int by) { t.size = std::clamp(t.size + 0.01 * by, 0.03, 0.5); });
        row("Font", kFonts[static_cast<size_t>(t.font) % kFonts.size()].name, [&t](int by) { t.font = cycle(t.font, by, static_cast<int>(kFonts.size())); });
        static constexpr std::array<char const*, std::size(kTitleColors)> kNames{"White", "Red", "Orange", "Yellow", "Green", "Blue", "Purple", "Pink", "Black"};
        row("Color", kNames[static_cast<size_t>(t.color)], [&t](int by) { t.color = cycle(t.color, by, static_cast<int>(kNames.size())); });
        row("Fade in and out", t.fade ? "On" : "Off", [&t](int) { t.fade = !t.fade; });
        row("Lasts", clock(t.length), [&t](int by) { t.length += 0.1 * by; });
    } else if (m_kind == Kind::Sound) {
        auto& s = p.sounds[m_index];
        heading(s.name, {130, 236, 190});
        row("Volume", percent(s.volume), [&s](int by) { s.volume = std::clamp(s.volume + 0.1 * by, 0.0, 2.0); });
        row("Pitch", fmt::format("{:.3g}x", s.pitch), [&s](int by) { s.pitch = stepped({0.25f, 0.5f, 0.75f, 0.9f, 1.f, 1.1f, 1.25f, 1.5f, 2.f, 3.f, 4.f}, s.pitch, by); });
        row("Plays at", clock(s.start), [&s](int by) { s.start += 0.1 * by; });
        row("Skip the first", clock(s.in), [&s](int by) { s.in += 0.1 * by; });
        row("Stop it at", clock(s.out), [&s](int by) { s.out += 0.1 * by; });
    } else {
        heading("Finished video", kText);
        row("Size", fmt::format("{}p", p.height), [&p](int by) { p.height = static_cast<int>(stepped({720.f, 1080.f, 1440.f, 2160.f}, p.height, by)); });
        row("FPS", std::to_string(p.fps), [&p](int by) { p.fps = static_cast<int>(stepped({24.f, 30.f, 60.f, 120.f, 144.f, 240.f}, p.fps, by)); });
        for (auto const* tip : {"Press something on the timeline to", "change it. Drag it to move it, or drag", "its ends to trim it. Scroll to zoom."}) {
            put(m_inspector, note(tip, 0.5f, kDim, w), x, y - 2.f, kLeft);
            y -= 12.f;
        }
    }
}

// ---- timeline

void StudioPopup::fitTimeline() {
    double length = std::max(10.0, Studio::get().project.duration());
    m_scale = (m_area.size.width - 30.f) / length;
    m_left = 0.0;
}

void StudioPopup::fillTimeline() {
    m_tracks->removeAllChildren();
    m_blocks.clear();
    auto const& p = Studio::get().project;
    put(m_tracks, card(m_area.size, kDeep, 0.25f), m_area.origin.x, m_area.origin.y, kCorner);
    float top = m_area.getMaxY(), left = m_area.getMinX(), right = m_area.getMaxX();

    // Time marks, at least 42 points apart.
    double gap = 600.0;
    for (double g : {0.1, 0.5, 1.0, 2.0, 5.0, 10.0, 30.0, 60.0, 120.0, 300.0}) if (g * m_scale >= 42.0) { gap = g; break; }
    for (double t = std::ceil(m_left / gap) * gap; this->timeToX(t) < right - 12.f; t += gap) {
        float x = this->timeToX(t);
        put(m_tracks, card({0.8f, kRuler - 3.f}, kLine, 0.02f), x, top - kRuler / 2);
        put(m_tracks, note(clock(t), 0.38f, kDim), x + 3.f, top - kRuler / 2, kLeft);
    }
    auto block = [&](Kind kind, size_t i, double start, double length, float y, float height, std::string const& name, ccColor3B color) {
        float a = std::max(left, this->timeToX(start)), b = std::min(right, this->timeToX(start + length));
        if (b - a < 1.f) { if (b < left || a > right) return; b = a + 1.f; }
        bool on = m_kind == kind && m_index == i;
        CCSize size{std::max(1.5f, b - a - 1.f), height - 1.5f};
        if (on) put(m_tracks, card({size.width + 2.f, size.height + 2.f}, {255, 255, 255}, 0.16f), (a + b) / 2, y);
        put(m_tracks, card(size, color, std::min(0.16f, size.width / 60.f)), (a + b) / 2, y);
        if (size.width > 16.f) put(m_tracks, text(name.empty() ? " " : name, height > 20.f ? 0.3f : 0.24f, kText, size.width - 8.f), a + 4.f, y + 0.5f, kLeft);
        m_blocks.push_back({kind, i, {a, y - height / 2, b - a, height}});
    };
    float y = top - kRuler - kVideoH / 2;
    for (size_t i = 0; i < p.clips.size(); ++i) block(Kind::Clip, i, p.startOf(i), p.clips[i].length(), y, kVideoH, p.clips[i].name, i % 2 ? ccColor3B{104, 86, 214} : kVideo);
    y -= kVideoH / 2 + 2.f;
    // Things that overlap go on two lanes.
    auto lanes = [&](auto const& list, Kind kind, auto name, ccColor3B color) {
        std::array<double, 2> busy{-1.0, -1.0};
        std::vector<size_t> order(list.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::ranges::stable_sort(order, {}, [&](size_t i) { return list[i].start; });
        for (size_t i : order) {
            double length;
            if constexpr (requires { list[i].pitch; }) length = list[i].length();
            else length = list[i].length;
            size_t lane = list[i].start >= busy[0] - 1e-6 ? 0 : 1;
            busy[lane] = std::max(busy[lane], list[i].start + length);
            block(kind, i, list[i].start, length, y - kLane * (static_cast<float>(lane) + 0.5f), kLane, name(list[i]), color);
        }
        y -= 2 * kLane + 2.f;
    };
    lanes(p.titles, Kind::Title, [](Title const& t) { return t.text; }, kTitle);
    lanes(p.sounds, Kind::Sound, [](Sound const& s) { return s.name; }, kSound);
    if (p.clips.empty()) put(m_tracks, note("Your videos go here", 0.55f, kDim), m_area.getMidX(), top - kRuler - kVideoH / 2);
    if (p.titles.empty()) put(m_tracks, note("Text", 0.48f, kLine), left + 8.f, top - kRuler - kVideoH - 2.f - kLane, kLeft);
    if (p.sounds.empty()) put(m_tracks, note("Sounds", 0.48f, kLine), left + 8.f, top - kRuler - kVideoH - 4.f - 3 * kLane, kLeft);
    this->moveHead();
}

// Sticks to the playhead and to where clips meet, when close.
double StudioPopup::snap(double time) const {
    auto const& p = Studio::get().project;
    double best = time, reach = 4.0 / m_scale;
    auto check = [&](double t) { if (std::abs(t - time) < reach) { reach = std::abs(t - time); best = t; } };
    check(m_time);
    for (size_t i = 0; i <= p.clips.size(); ++i) check(p.startOf(i));
    return best;
}

bool StudioPopup::ccTouchBegan(CCTouch* touch, CCEvent*) {
    auto at = m_mainLayer->convertToNodeSpace(touch->getLocation());
    m_grab = at;
    m_drag = Drag::None;
    auto& s = Studio::get();
    m_before = s.project;
    if (m_view.containsPoint(at)) {
        s.stop();
        // Topmost title under the finger, if there is one.
        for (size_t i = s.project.titles.size(); i-- > 0;) {
            auto const& t = s.project.titles[i];
            bool mine = m_kind == Kind::Title && m_index == i;
            if (!mine && (m_time < t.start || m_time >= t.start + t.length)) continue;
            auto* l = titleLabel(t, static_cast<float>(t.size) * m_view.size.height);
            auto size = l->getScaledContentSize();
            CCPoint mid{m_view.getMinX() + static_cast<float>(t.x) * m_view.size.width, m_view.getMinY() + static_cast<float>(t.y) * m_view.size.height};
            if (std::abs(at.x - mid.x) > size.width / 2 + 4.f || std::abs(at.y - mid.y) > size.height / 2 + 4.f) continue;
            this->select(Kind::Title, i);
            m_drag = Drag::Place;
            break;
        }
    } else if (m_area.containsPoint(at)) {
        for (size_t n = m_blocks.size(); n-- > 0 && m_drag == Drag::None;) {
            auto b = m_blocks[n]; // a copy, as selecting redraws them
            if (!b.box.containsPoint(at)) continue;
            s.stop();
            this->select(b.kind, b.index);
            float edge = std::min(5.f, b.box.size.width / 4);
            m_drag = at.x < b.box.getMinX() + edge ? Drag::Start : at.x > b.box.getMaxX() - edge ? Drag::End : Drag::Move;
        }
        if (m_drag == Drag::None) {
            m_drag = Drag::Seek;
            if (at.y < m_area.getMaxY() - kRuler && m_kind != Kind::None) this->select(Kind::None, 0);
            this->seek(this->xToTime(at.x));
        }
    }
    return true; // and nothing behind this screen gets it
}

void StudioPopup::ccTouchMoved(CCTouch* touch, CCEvent*) {
    if (m_drag == Drag::None) return;
    auto at = m_mainLayer->convertToNodeSpace(touch->getLocation());
    if (m_drag == Drag::Seek) return this->seek(this->xToTime(at.x));
    auto& p = Studio::get().project;
    double by = (at.x - m_grab.x) / m_scale;

    if (m_drag == Drag::Place) {
        auto& t = p.titles[m_index];
        auto const& old = m_before.titles[m_index];
        t.x = std::clamp(old.x + (at.x - m_grab.x) / m_view.size.width, 0.0, 1.0);
        t.y = std::clamp(old.y + (at.y - m_grab.y) / m_view.size.height, 0.0, 1.0);
        if (std::abs(t.x - 0.5) < 0.015) t.x = 0.5;
        if (std::abs(t.y - 0.5) < 0.02) t.y = 0.5;
        return this->fillTitles();
    }
    if (m_kind == Kind::Clip) {
        auto const& old = m_before.clips[m_index];
        if (m_drag == Drag::Move) {
            // Clips stay end to end, so dragging one changes the order once it's let go.
            return;
        }
        auto& c = p.clips[m_index];
        double least = 0.1 * c.speed;
        if (m_drag == Drag::Start) c.in = std::clamp(old.in + by * c.speed, 0.0, std::max(0.0, old.out - least));
        else c.out = std::clamp(old.out + by * c.speed, std::min(old.in + least, c.info.duration), c.info.duration);
    } else if (m_kind == Kind::Title) {
        auto& t = p.titles[m_index];
        auto const& old = m_before.titles[m_index];
        if (m_drag == Drag::Move) t.start = std::max(0.0, this->snap(old.start + by));
        else if (m_drag == Drag::Start) {
            t.start = std::clamp(this->snap(old.start + by), 0.0, old.start + old.length - 0.1);
            t.length = old.start + old.length - t.start;
        } else t.length = std::max(0.1, this->snap(old.start + old.length + by) - old.start);
    } else if (m_kind == Kind::Sound) {
        auto& s = p.sounds[m_index];
        auto const& old = m_before.sounds[m_index];
        if (m_drag == Drag::Move) s.start = std::max(0.0, this->snap(old.start + by));
        else if (m_drag == Drag::Start) {
            double shift = std::clamp(by, std::max(-old.start, -old.in / old.pitch), old.length() - 0.05);
            s.start = old.start + shift;
            s.in = old.in + shift * old.pitch;
        } else s.out = std::clamp(old.out + by * old.pitch, old.in + 0.05, std::max(old.in + 0.05, old.full));
    }
    this->fillTimeline();
    this->fillTitles();
}

void StudioPopup::ccTouchEnded(CCTouch* touch, CCEvent*) {
    auto drag = std::exchange(m_drag, Drag::None);
    if (drag == Drag::None || drag == Drag::Seek) return;
    auto& p = Studio::get().project;
    if (m_kind == Kind::Clip && drag == Drag::Move) {
        auto at = m_mainLayer->convertToNodeSpace(touch->getLocation());
        if (std::abs(at.x - m_grab.x) < 4.f) return this->seek(this->xToTime(at.x));
        // Goes wherever it was dropped.
        double time = this->xToTime(at.x);
        size_t to = 0;
        while (to + 1 < p.clips.size() && p.startOf(to + 1) <= time) ++to;
        auto c = p.clips[m_index];
        p.clips.erase(p.clips.begin() + static_cast<std::ptrdiff_t>(m_index));
        p.clips.insert(p.clips.begin() + static_cast<std::ptrdiff_t>(to), c);
        m_index = to;
    }
    this->changed();
}

bool StudioPopup::scrollWheel(float y, float) {
    if (y == 0.f) return false;
    double middle = m_time;
    float x = std::clamp(this->timeToX(middle), m_area.getMinX(), m_area.getMaxX());
    m_scale = std::clamp(m_scale * (y < 0.f ? 1.25 : 0.8), 0.5, 400.0);
    m_left = std::max(0.0, middle - (x - m_area.getMinX()) / m_scale);
    this->fillTimeline();
    return true;
}

void StudioPopup::keyDown(enumKeyCodes key, double p1) {
    // Not while a title is selected, since you may be typing it.
    if (m_kind != Kind::Title) {
        if (key == KEY_Space) {
            if (Studio::get().playing()) this->seek(m_time);
            else Studio::get().play(m_time);
            return;
        }
        if (key == KEY_Delete && m_kind != Kind::None) return this->remove();
    }
    Popup::keyDown(key, p1);
}

// ---------------------------------------------------------------- pick from a list

void ListPopup::open(std::string const& title, std::string const& empty, std::vector<Row> rows, std::function<void()> browse, std::filesystem::path folder) {
    auto* p = new ListPopup();
    if (!p->init(title, empty, std::move(rows), std::move(browse), std::move(folder))) { delete p; return; }
    p->autorelease();
    p->show();
}

bool ListPopup::init(std::string const& title, std::string const& empty, std::vector<Row> rows, std::function<void()> browse, std::filesystem::path folder) {
    CCSize size{340.f, 246.f};
    if (!Popup::init(size, "square02b_001.png")) return false;
    dress(m_bgSprite, m_mainLayer, size);
    m_empty = empty;
    m_rows = std::move(rows);
    auto* body = CCNode::create();
    m_mainLayer->addChild(body, 2);
    put(body, text(title, 0.5f, kText), size.width / 2, size.height - 19.f);
    auto* menu = menuAt(body);
    button(pill("Browse...", kAccent, {110.f, 24.f}), size.width - 67.f, 21.f, menu, [this, browse] { browse(); this->onClose(nullptr); });
    button(pill("Folder", kLine, {70.f, 24.f}), 47.f, 21.f, menu, [folder] { openFolder(folder); });
    m_list = CCNode::create();
    body->addChild(m_list, 2);
    this->fill();
    return true;
}

void ListPopup::fill() {
    m_list->removeAllChildren();
    auto* menu = menuAt(m_list);
    constexpr size_t kPer = 8;
    size_t pages = std::max<size_t>(1, (m_rows.size() + kPer - 1) / kPer);
    float w = m_size.width, top = m_size.height - 46.f;
    if (m_rows.empty()) put(m_list, note(m_empty, 0.56f, kDim, w - 30.f), w / 2, m_size.height / 2);
    for (size_t i = m_page * kPer; i < std::min(m_rows.size(), (m_page + 1) * kPer); ++i) {
        CCSize size{w - 24.f, 18.5f};
        auto* f = face(size);
        put(f, card(size, kCard, 0.2f), size.width / 2, size.height / 2);
        put(f, text(m_rows[i].name, 0.32f, kText, size.width - 90.f), 10.f, size.height / 2 + 0.5f, kLeft);
        put(f, note(m_rows[i].about, 0.48f, kDim), size.width - 8.f, size.height / 2, kRight);
        button(f, w / 2, top - 20.5f * static_cast<float>(i % kPer), menu, [this, pick = m_rows[i].pick] { pick(); this->onClose(nullptr); }, 1.02f);
    }
    if (pages < 2) return;
    put(m_list, text(fmt::format("{} / {}", m_page + 1, pages), 0.3f, kText), 148.f, 21.f);
    button(pill("<", kLine, {22.f, 21.f}), 112.f, 21.f, menu, [this, pages] { m_page = (m_page + pages - 1) % pages; this->fill(); });
    button(pill(">", kLine, {22.f, 21.f}), 184.f, 21.f, menu, [this, pages] { m_page = (m_page + 1) % pages; this->fill(); });
}

// ---------------------------------------------------------------- export progress

void ExportPopup::open() {
    auto* p = new ExportPopup();
    if (!p->init()) { delete p; return; }
    p->autorelease();
    p->show();
}

bool ExportPopup::init() {
    CCSize size{320.f, 140.f};
    if (!Popup::init(size, "square02b_001.png")) return false;
    dress(m_bgSprite, m_mainLayer, size);
    m_body = CCNode::create();
    m_mainLayer->addChild(m_body, 2);
    this->display();
    this->scheduleUpdate();
    return true;
}

void ExportPopup::display() {
    using State = Studio::State;
    auto state = Studio::get().state();
    m_shown = static_cast<int>(state);
    m_body->removeAllChildren();
    m_bar = nullptr;
    m_label = nullptr;
    float w = m_size.width, h = m_size.height;
    auto* menu = menuAt(m_body);
    CCSize half{(w - 30.f) / 2, 27.f};
    if (state == State::Working) {
        put(m_body, text("Making your video", 0.5f, kText), w / 2, h - 24.f);
        put(m_body, card({w - 40.f, 14.f}, kLine, 0.22f), 20.f, h - 58.f, kLeft);
        m_bar = put(m_body, card({14.f, 14.f}, kGreen, 0.22f), 20.f, h - 58.f, kLeft);
        m_label = put(m_body, note("", 0.58f, kDim), w / 2, h - 80.f);
        button(pill("Cancel", kLine, half), w / 2, 24.f, menu, [] { Studio::get().cancelExport(); });
    } else if (state == State::Done) {
        put(m_body, text("Your video is ready", 0.5f, {150, 255, 190}), w / 2, h - 24.f);
        put(m_body, text(utf8(Studio::get().output().filename()), 0.4f, kText, w - 40.f), w / 2, h - 58.f);
        put(m_body, note("Saved in your video folder", 0.56f, kDim), w / 2, h - 78.f);
        button(pill("Open folder", kGreen, half), w / 2, 24.f, menu, [this] { openFolder(Studio::get().output().parent_path()); this->onClose(nullptr); });
    } else if (state == State::Failed) {
        put(m_body, text("That didn't work", 0.5f, kWarn), w / 2, h - 24.f);
        put(m_body, note("FFmpeg couldn't make the video. A clip or sound may", 0.56f, kText), w / 2, h - 54.f);
        put(m_body, note("have been moved or deleted. Details are in editor.log", 0.56f, kText), w / 2, h - 68.f);
        button(pill("Show editor.log", kLine, half), w / 2, 24.f, menu, [this] { openFolder(saveFolder()); this->onClose(nullptr); });
    }
}

void ExportPopup::update(float) {
    auto& s = Studio::get();
    if (s.state() == Studio::State::Idle) { // cancelled
        this->unscheduleUpdate();
        return this->onClose(nullptr);
    }
    if (static_cast<int>(s.state()) != m_shown) this->display();
    if (!m_bar) return;
    m_bar->setContentSize({14.f + (m_size.width - 54.f) * s.progress(), 14.f});
    m_label->setString(fmt::format("{:.0f}%. You can close this, it keeps going", s.progress() * 100.f).c_str());
}

} // namespace hfw
