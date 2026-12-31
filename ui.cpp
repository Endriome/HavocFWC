#include "ui.hpp"
#include "ffmpeg.hpp"
#include "hud.hpp"
#include "recorder.hpp"
#include "session.hpp"

#include <asp/fs/std.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

using namespace geode::prelude;

namespace hfw {
namespace {

constexpr ccColor3B kBack{14, 14, 24}, kDeep{9, 9, 16}, kCard{27, 28, 44}, kCardHot{58, 48, 110}, kLine{50, 53, 80};
constexpr ccColor3B kAccent{118, 86, 255}, kRed{235, 62, 96}, kGreen{44, 178, 120};
constexpr ccColor3B kText{240, 241, 252}, kDim{152, 157, 194}, kWarn{255, 196, 92};

// ---------------------------------------------------------------- building blocks

NineSlice* card(CCSize size, ccColor3B color, float corner = 0.35f, GLubyte opacity = 255) {
    auto* s = NineSlice::create("square02b_001.png");
    s->setScaleMultiplier(corner);
    s->setContentSize(size);
    s->setColor(color);
    s->setOpacity(opacity);
    return s;
}

CCLabelBMFont* text(std::string const& str, float scale, ccColor3B color, float maxWidth = 0.f, char const* font = "bigFont.fnt") {
    auto* l = CCLabelBMFont::create(str.c_str(), font);
    l->setScale(scale);
    l->setColor(color);
    if (maxWidth > 0.f) l->limitLabelWidth(maxWidth, scale, 0.05f);
    return l;
}
CCLabelBMFont* note(std::string const& str, float scale, ccColor3B color, float maxWidth = 0.f) {
    return text(str, scale, color, maxWidth, "chatFont.fnt");
}

template <class T>
T* put(CCNode* parent, T* node, float x, float y, CCPoint anchor = {0.5f, 0.5f}) {
    node->setAnchorPoint(anchor);
    node->setPosition({x, y});
    parent->addChild(node);
    return node;
}
constexpr CCPoint kLeft{0.f, 0.5f}, kRight{1.f, 0.5f}, kCorner{0.f, 0.f};

CCMenu* menuAt(CCNode* parent) {
    auto* m = CCMenu::create();
    m->setPosition({0.f, 0.f});
    parent->addChild(m, 5);
    return m;
}

template <class F>
CCMenuItemSpriteExtra* button(CCNode* face, float x, float y, CCMenu* menu, F&& callback, float bounce = 1.06f) {
    auto* item = CCMenuItemExt::createSpriteExtra(face, [callback = std::forward<F>(callback)](auto) mutable { callback(); });
    item->m_scaleMultiplier = bounce;
    item->setPosition({x, y});
    menu->addChild(item);
    return item;
}

CCNode* face(CCSize size) {
    auto* f = CCNode::create();
    f->setContentSize(size);
    f->setAnchorPoint({0.5f, 0.5f});
    return f;
}

CCNode* pill(char const* label, ccColor3B color, CCSize size) {
    auto* f = face(size);
    // A darker lip underneath makes it read as something to press.
    ccColor3B lip{static_cast<GLubyte>(color.r * 0.55f), static_cast<GLubyte>(color.g * 0.55f), static_cast<GLubyte>(color.b * 0.55f)};
    put(f, card(size, lip, 0.3f), size.width / 2, size.height / 2);
    put(f, card({size.width, size.height - 3.f}, color, 0.3f), size.width / 2, size.height / 2 + 1.5f);
    put(f, text(label, 0.42f, {255, 255, 255}, size.width - 14.f), size.width / 2, size.height / 2 + 2.f);
    return f;
}

// Entrances: bars grow from their left edge, everything else rises a little into place.
void grow(CCNode* node, float delay) {
    node->setScaleX(0.f);
    node->runAction(CCSequence::create(CCDelayTime::create(delay), CCEaseExponentialOut::create(CCScaleTo::create(0.6f, 1.f)), nullptr));
}
void rise(CCNode* node, float delay) {
    auto rest = node->getPosition();
    node->setPosition({rest.x, rest.y - 7.f});
    node->runAction(CCSequence::create(CCDelayTime::create(delay), CCEaseExponentialOut::create(CCMoveTo::create(0.45f, rest)), nullptr));
}

// Faint counter rings drifting up behind everything.
void ringField(CCNode* parent, CCSize size) {
    auto* field = CCNode::create();
    parent->addChild(field, 1);
    for (int i = 0; i < 9; ++i) {
        auto frac = [&](float mul) { float v = static_cast<float>(i + 1) * mul; return v - std::floor(v); };
        float radius = 7.f + 13.f * frac(0.618f);
        float x = radius + 14.f + (size.width - 2.f * radius - 28.f) * frac(0.7549f);
        float bottom = radius + 12.f, top = size.height - radius - 12.f;
        float time = 9.f + 8.f * frac(0.437f);
        auto* ring = makeRing(radius, kBuckets[static_cast<size_t>(i) % kBuckets.size()].color, 34);
        ring->setPosition({x, bottom});
        ring->setScale(0.f);
        field->addChild(ring);
        ring->runAction(CCRepeatForever::create(CCSequence::create(
            CCSpawn::create(CCMoveTo::create(time, {x, top}),
                CCSequence::create(CCScaleTo::create(time / 2, 1.f), CCScaleTo::create(time / 2, 0.f), nullptr), nullptr),
            CCPlace::create({x, bottom}), nullptr)));
    }
}

// The dark window every screen starts from.
void dress(NineSlice* back, CCNode* layer, CCSize size) {
    back->setColor(kBack);
    back->setOpacity(255);
    ringField(layer, size);
}

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
std::string number(double v) { return v == std::floor(v) ? fmt::format("{:.0f}", v) : fmt::format("{:.2f}", v); }

// ---------------------------------------------------------------- shared pieces of a result

// A number with a caption under it.
void stat(CCNode* parent, float x, float y, CCSize size, std::string const& value, char const* caption, ccColor3B color = kText) {
    put(parent, card(size, kDeep, 0.3f, 215), x, y);
    put(parent, text(value, 0.42f, color, size.width - 10.f), x, y + 5.5f);
    put(parent, note(caption, 0.45f, kDim, size.width - 8.f), x, y - 9.f);
}

// The whole level left to right, one bar per counted click. Taller and hotter is tighter.
void timeline(CCNode* parent, Scan const& scan, float x, float y, CCSize size) {
    put(parent, card(size, kDeep, 0.3f, 215), x, y, kCorner);
    auto* draw = CCDrawNode::create();
    draw->m_bUseArea = false;
    draw->setPosition({x + 7.f, y + 5.f});
    float w = size.width - 14.f, h = size.height - 10.f;
    for (int q = 0; q <= 4; ++q) {
        float gx = w * static_cast<float>(q) / 4.f;
        draw->drawSegment({gx, 0.f}, {gx, h}, 0.25f, {0.16f, 0.17f, 0.26f, 1.f});
    }
    double length = std::max(scan.length, 0.001);
    // Widest first, so the tight ones end up on top.
    for (int row = static_cast<int>(kBuckets.size()) - 1; row >= 0; --row) {
        auto c = kBuckets[static_cast<size_t>(row)].color;
        float tall = h * (1.f - 0.1f * static_cast<float>(row));
        for (auto const& k : scan.windows) {
            if (!k.counted || !k.verified || bucketFor(k.frames) != row) continue;
            float px = w * static_cast<float>(std::clamp(k.time / length, 0.0, 1.0));
            draw->drawSegment({px, 0.f}, {px, tall}, 0.55f, {c.r / 255.f, c.g / 255.f, c.b / 255.f, 1.f});
        }
    }
    parent->addChild(draw, 2);
}

void bucketRows(CCNode* parent, Scan const& scan, float x, float top, float width, float pitch, float size = 0.32f) {
    int most = std::max(1, *std::ranges::max_element(scan.counts));
    float names = 150.f * size, values = 100.f * size, thick = pitch * 0.5f;
    for (size_t row = 0; row < kBuckets.size(); ++row) {
        size_t i = kBuckets.size() - 1 - row;
        float y = top - pitch * static_cast<float>(row);
        auto color = cc(kBuckets[i].color);
        put(parent, text(kBuckets[i].label, size, color), x, y, kLeft);
        float full = width - names - values;
        put(parent, card({full, thick}, kLine, 0.1f, 90), x + names, y, kLeft);
        if (scan.counts[i] > 0) {
            float w = std::max(thick, full * static_cast<float>(scan.counts[i]) / static_cast<float>(most));
            grow(put(parent, card({w, thick}, color, 0.1f), x + names, y, kLeft), 0.03f * static_cast<float>(row));
        }
        put(parent, text(std::to_string(scan.counts[i]), size * 1.06f, scan.counts[i] ? color : kDim), x + width, y, kRight);
    }
}

std::string caveat(Scan const& scan) {
    std::string out;
    if (scan.diedAt >= 0.0) out = fmt::format("The macro dies at {:.1f}%, so only clicks before that were measured. ", scan.diedAt);
    if (scan.unverified > 0) out += scan.unverified == 1 ? "1 input didn't replay the same way twice and isn't counted."
        : fmt::format("{} inputs didn't replay the same way twice and aren't counted.", scan.unverified);
    return out;
}

bool needsFfmpeg(Goal goal) {
    if (goal != Goal::Record || Recorder::findFfmpeg()) return false;
    FfmpegPopup::open();
    return true;
}

void saveAndTell(Macro const& macro, Scan const& scan) {
    std::string error;
    if (auto name = Library::get().save(macro, scan, error)) Notification::create("Saved " + *name, NotificationIcon::Success)->show();
    else Notification::create(error, NotificationIcon::Error)->show();
}

void openFolder(std::filesystem::path const& folder) {
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    file::openFolder(asp::fs::Path::fromStdPath(folder));
}

} // namespace

CCNode* makeIcon(float size) {
    auto* node = face({size, size});
    auto* ring = makeRing(size * 0.38f, {255, 64, 80});
    ring->setPosition({size / 2, size / 2});
    node->addChild(ring);
    put(node, text("1", size / 52.f, {255, 255, 255}), size / 2, size / 2 + 0.5f);
    return node;
}

// ---------------------------------------------------------------- main popup

static constexpr float kHead = 40.f, kPad = 12.f, kSelectorH = 36.f;

void MainPopup::open(PauseLayer* pause) {
    if (CCScene::get()->getChildByID("main-popup"_spr)) return;
    auto* p = new MainPopup();
    if (!p->init(pause)) { delete p; return; }
    p->autorelease();
    p->setID("main-popup"_spr);
    p->show();
}

bool MainPopup::init(PauseLayer* pause) {
    // Sized to the screen, which is only 427 wide on a 4:3 one.
    auto win = CCDirector::get()->getWinSize();
    CCSize size{std::min(460.f, win.width - 36.f), std::min(292.f, win.height - 22.f)};
    if (!Popup::init(size, "square02b_001.png")) return false;
    m_pause = pause;
    m_w = size.width - 2 * kPad;
    m_h = size.height - kHead - kPad;
    dress(m_bgSprite, m_mainLayer, size);

    auto* body = CCNode::create();
    m_mainLayer->addChild(body, 2);
    float headY = size.height - kHead / 2 - 1.f;
    auto* icon = put(body, makeIcon(24.f), 30.f, headY);
    icon->runAction(CCRepeatForever::create(CCSequence::create(CCEaseSineInOut::create(CCScaleTo::create(0.9f, 1.1f)),
        CCEaseSineInOut::create(CCScaleTo::create(0.9f, 1.f)), nullptr)));

    auto* menu = menuAt(body);
    std::array<char const*, 3> names{"Replay", "Clicks", "Options"};
    CCSize tab{size.width > 420.f ? 68.f : 58.f, 24.f};
    float x = size.width - kPad;
    for (size_t i = names.size(); i-- > 0;) {
        auto* f = face(tab);
        m_tabBacks[i] = put(f, card(tab, kCard, 0.3f), tab.width / 2, tab.height / 2);
        m_tabNames[i] = put(f, text(names[i], 0.36f, kDim, tab.width - 10.f), tab.width / 2, tab.height / 2 + 1.f);
        button(f, x - tab.width / 2, headY, menu, [this, i] { this->showTab(static_cast<Tab>(i)); }, 1.03f);
        x -= tab.width + 5.f;
    }
    if (Session::get().active()) {
        button(pill("Stop", kRed, {42.f, 24.f}), x - 21.f, headY, menu, [this] {
            auto* paused = m_pause;
            this->onClose(nullptr);
            paused->onResume(nullptr);
            Session::get().stop();
        });
        x -= 47.f;
    }
    put(body, text("Havoc Counter", 0.48f, kText, x - 52.f), 48.f, headY, kLeft);

    m_page = CCNode::create();
    m_page->setPosition({kPad, kPad});
    body->addChild(m_page);

    Library::get().refresh();
    this->pickFirst();
    this->showTab(Tab::Replay);
    this->setMouseEnabled(true);
    this->scheduleUpdate();
    return true;
}

// Replays are read in the background, so watch for them arriving.
void MainPopup::update(float) {
    auto& library = Library::get();
    if (m_seen == library.version()) return;
    bool first = !m_selected;
    m_seen = library.version();
    if (first) this->pickFirst();
    if (m_open) this->fillRows();
    else if (first) this->showTab(m_tab);
}

bool MainPopup::fits(Macro const& m) const {
    auto* level = PlayLayer::get()->m_level;
    auto name = lower(std::string(level->m_levelName));
    return (m.levelID != 0 && static_cast<int>(m.levelID) == level->m_levelID.value()) || (!name.empty() && lower(m.levelName) == name);
}

void MainPopup::pickFirst() {
    if (m_selected) return;
    m_seen = Library::get().version();
    // Start on the newest replay made for the level being played.
    for (auto const& e : Library::get().replays()) {
        if (e->macro.inputs.empty() || !this->fits(e->macro)) continue;
        m_selected = e;
        return this->loadScan();
    }
}

void MainPopup::loadScan() {
    m_scan.reset();
    if (!m_selected) return;
    m_scan = m_selected->scan ? m_selected->scan : Session::loadScan(m_selected->macro, PlayLayer::get()->m_level);
}

void MainPopup::showTab(Tab tab) {
    m_tab = tab;
    for (size_t i = 0; i < m_tabBacks.size(); ++i) {
        bool on = i == static_cast<size_t>(tab);
        m_tabBacks[i]->setColor(on ? kAccent : kCard);
        m_tabNames[i]->setColor(on ? ccColor3B{255, 255, 255} : kDim);
    }
    m_page->removeAllChildren();
    m_under = m_rows = m_table = nullptr;
    m_open = false;
    if (tab == Tab::Replay) this->buildReplayTab();
    else if (tab == Tab::Clicks) this->buildClicksTab();
    else this->buildOptionsTab();
}

// ---- Replay tab

void MainPopup::buildReplayTab() {
    m_page->removeAllChildren();
    m_rows = nullptr;
    this->buildSelector();
    m_under = CCNode::create();
    m_page->addChild(m_under);
    if (m_open) this->buildDropdown();
    else this->fillDetails();
}

void MainPopup::toggleDropdown() {
    m_open = !m_open;
    if (m_open) {
        m_filter.clear();
        m_firstRow = 0;
        Library::get().refresh();
    }
    this->buildReplayTab();
}

// The wide bar that shows what's picked. Pressing it drops the list down over the details.
void MainPopup::buildSelector() {
    CCSize size{m_w, kSelectorH};
    auto* f = face(size);
    put(f, card(size, m_open ? kAccent : kCardHot, 0.35f), size.width / 2, size.height / 2);
    float inner = size.width - 58.f;
    if (m_selected) {
        auto const& m = m_selected->macro;
        bool same = this->fits(m);
        put(f, text(m.fileName, 0.46f, kText, inner), 14.f, 23.5f, kLeft);
        std::string about = fmt::format("{}   {} clicks   {} TPS   {}", m_selected->scan ? "Saved counter" : "Eclipse replay",
            m_selected->clicks, number(m.tps), m.levelName.empty() ? "Unknown level" : same ? "Matches this level" : "Made for " + m.levelName);
        put(f, note(about, 0.5f, m_open ? kText : same ? ccColor3B{120, 232, 170} : kWarn, inner), 14.f, 9.5f, kLeft);
    } else {
        put(f, text("Choose a replay", 0.46f, kText, inner), 14.f, size.height / 2 + 1.f, kLeft);
    }
    auto* arrow = put(f, text(">", 0.55f, kText), size.width - 22.f, size.height / 2);
    arrow->setRotation(m_open ? -90.f : 90.f);
    button(f, m_w / 2, m_h - size.height / 2, menuAt(m_page), [this] { this->toggleDropdown(); }, 1.01f);
}

static constexpr float kRowH = 25.f;

void MainPopup::buildDropdown() {
    float h = m_h - kSelectorH - 5.f;
    put(m_under, card({m_w, h}, kDeep, 0.35f, 240), 0.f, 0.f, kCorner);
    auto* menu = menuAt(m_under);
    float y = h - 17.f;
    CCSize source{80.f, 22.f};
    button(pill("Eclipse", m_saved ? kLine : kAccent, source), 8.f + source.width / 2, y, menu, [this] {
        if (std::exchange(m_saved, false)) { m_firstRow = 0; this->buildReplayTab(); }
    });
    button(pill("Saved .fwc", m_saved ? kAccent : kLine, source), 13.f + source.width * 1.5f, y, menu, [this] {
        if (!std::exchange(m_saved, true)) { m_firstRow = 0; this->buildReplayTab(); }
    });
    button(pill("Folder", kLine, {56.f, 22.f}), m_w - 36.f, y, menu, [this] { openFolder(m_saved ? Library::counterFolder() : Library::replayFolder()); });
    float left = 18.f + 2 * source.width, room = m_w - 69.f - left;
    auto* search = TextInput::create(room / 0.72f, "Search", "chatFont.fnt");
    search->setScale(0.72f);
    search->setString(m_filter);
    search->setCallback([this](std::string const& s) { m_filter = lower(s); m_firstRow = 0; this->fillRows(); });
    put(m_under, search, left + room / 2, y);
    this->fillRows();
}

void MainPopup::fillRows() {
    if (!m_rows) {
        m_rows = CCNode::create();
        m_under->addChild(m_rows, 2);
    }
    m_rows->removeAllChildren();
    std::vector<std::shared_ptr<Entry const>> shown;
    // Ones for this level first, then the rest, newest first in each.
    for (bool match : {true, false})
        for (auto const& e : this->shelf())
            if (this->fits(e->macro) == match && (m_filter.empty() || lower(e->macro.fileName).contains(m_filter))) shown.push_back(e);

    float top = m_h - kSelectorH - 5.f - 33.f;
    auto visible = static_cast<size_t>(top / kRowH);
    size_t last = shown.size() > visible ? shown.size() - visible : 0;
    m_firstRow = std::min(m_firstRow, last);
    bool pages = last > 0;
    float width = m_w - 16.f - (pages ? 30.f : 0.f);
    auto* menu = menuAt(m_rows);
    if (shown.empty()) {
        bool searching = !m_filter.empty();
        put(m_rows, text(Library::get().loading() ? "Loading" : searching ? "No matches" : "Nothing here yet", 0.42f, kText), m_w / 2, top / 2 + 9.f);
        if (!searching && !Library::get().loading())
            put(m_rows, note(m_saved ? "Scan a replay and press Save, or drop .fwc files in the folder" : "Record a replay with Eclipse and it shows up here",
                0.55f, kDim, m_w - 30.f), m_w / 2, top / 2 - 9.f);
    }
    for (size_t n = 0; n < std::min(visible, shown.size() - m_firstRow); ++n) {
        auto const& e = shown[m_firstRow + n];
        bool same = this->fits(e->macro);
        CCSize size{width, kRowH - 3.f};
        auto* f = face(size);
        put(f, card(size, e == m_selected ? kCardHot : kCard, 0.24f), size.width / 2, size.height / 2);
        put(f, text(e->macro.fileName, 0.36f, kText, (size.width - 118.f) * 0.6f), 10.f, size.height / 2 + 0.5f, kLeft);
        put(f, note(same ? "This level" : e->macro.levelName, 0.48f, same ? ccColor3B{120, 232, 170} : kDim, (size.width - 118.f) * 0.34f), 14.f + (size.width - 118.f) * 0.62f, size.height / 2, kLeft);
        put(f, note(fmt::format("{} clicks", e->clicks), 0.48f, kDim), size.width - 56.f, size.height / 2, kRight);
        put(f, note(number(e->macro.tps) + " TPS", 0.48f, e->macro.tps > 240.0 ? kWarn : kDim), size.width - 8.f, size.height / 2, kRight);
        button(f, 8.f + width / 2, top - kRowH * (static_cast<float>(n) + 0.5f), menu, [this, e] { this->choose(e); }, 1.01f);
    }
    if (pages) {
        float x = m_w - 21.f;
        auto arrow = [&](float y, float turn, int by) {
            auto* f = face({24.f, 30.f});
            put(f, card({24.f, 30.f}, kLine, 0.26f), 12.f, 15.f);
            put(f, text(">", 0.42f, kText), 12.f, 15.f)->setRotation(turn);
            button(f, x, y, menu, [this, by, last] {
                auto next = static_cast<int64_t>(m_firstRow) + by;
                m_firstRow = static_cast<size_t>(std::clamp<int64_t>(next, 0, static_cast<int64_t>(last)));
                this->fillRows();
            });
        };
        float bottom = top - kRowH * static_cast<float>(visible);
        int by = static_cast<int>(visible) - 1;
        arrow(top - 17.f, -90.f, -by);
        arrow(bottom + 18.f, 90.f, by);
        // Where you are in the list.
        float track = top - bottom - 76.f, share = static_cast<float>(visible) / static_cast<float>(shown.size());
        if (track > 14.f) {
            float thumb = std::max(12.f, track * share);
            float at = (track - thumb) * static_cast<float>(m_firstRow) / static_cast<float>(last);
            put(m_rows, card({5.f, track}, kLine, 0.08f, 90), x, (top + bottom) / 2);
            put(m_rows, card({5.f, thumb}, kAccent, 0.08f), x, (top + bottom) / 2 + track / 2 - at - thumb / 2);
        }
    }
}

bool MainPopup::scrollWheel(float y, float) {
    if (!m_open || y == 0.f) return false;
    if (y < 0.f) m_firstRow = m_firstRow > 2 ? m_firstRow - 2 : 0;
    else m_firstRow += 2;
    this->fillRows();
    return true;
}

void MainPopup::choose(std::shared_ptr<Entry const> entry) {
    m_selected = std::move(entry);
    m_pageNumber = 0;
    m_open = false;
    this->loadScan();
    this->buildReplayTab();
}

void MainPopup::fillDetails() {
    float w = m_w, h = m_h - kSelectorH - 5.f;
    put(m_under, card({w, h}, kCard, 0.35f, 205), 0.f, 0.f, kCorner);
    if (!m_selected) {
        put(m_under, text(Library::get().loading() ? "Loading replays" : "No replay picked", 0.48f, kText), w / 2, h / 2 + 10.f);
        put(m_under, note("Press the bar above to choose one", 0.58f, kDim, w - 24.f), w / 2, h / 2 - 10.f);
        return;
    }
    auto const& m = m_selected->macro;
    float gap = 5.f, inner = w - 20.f;
    CCSize chip{(inner - 3 * gap) / 4, 32.f};
    auto statAt = [&](int i, std::string const& value, char const* caption, ccColor3B color) {
        stat(m_under, 10.f + chip.width / 2 + (chip.width + gap) * static_cast<float>(i), h - 25.f, chip, value, caption, color);
    };
    statAt(0, number(m.tps), "TPS (auto)", kText);
    statAt(1, fmt::format("{:.0f}s", m.seconds()), "Length", kText);
    statAt(2, m_scan ? std::to_string(m_scan->total()) : "?", "Timings counted", m_scan ? kText : kDim);
    statAt(3, m_scan ? fmt::format("{:.1f}", m_scan->precision) : "?", "Precision", m_scan ? ccColor3B{150, 255, 190} : kDim);

    if (m.inputs.empty()) {
        put(m_under, text("This replay has no inputs", 0.4f, kWarn, w - 24.f), w / 2, h / 2 - 12.f);
        return;
    }
    auto* menu = menuAt(m_under);
    if (m_scan) {
        timeline(m_under, *m_scan, 10.f, h - 76.f, {inner, 31.f});
        float top = h - 85.f, pitch = (top - 38.f) / 8.6f;
        bucketRows(m_under, *m_scan, 13.f, top, inner - 6.f, pitch, 0.27f);
        CCSize quarter{(inner - 3 * gap) / 4, 25.f};
        auto at = [&](int i) { return 10.f + quarter.width / 2 + (quarter.width + gap) * static_cast<float>(i); };
        button(pill("Rescan", kLine, quarter), at(0), 19.f, menu, [this] { this->go(Goal::Scan, true); });
        button(pill("Save .fwc", kGreen, quarter), at(1), 19.f, menu, [this] { this->saveCounter(); });
        button(pill("Play", kAccent, quarter), at(2), 19.f, menu, [this] { this->go(Goal::Play); });
        button(pill("Record", kRed, quarter), at(3), 19.f, menu, [this] { this->go(Goal::Record); });
    } else {
        auto* ring = makeRing(17.f, {118, 86, 255});
        ring->setPosition({w / 2, h - 72.f});
        m_under->addChild(ring);
        ring->runAction(CCRepeatForever::create(CCSequence::create(CCScaleTo::create(0.8f, 1.14f), CCScaleTo::create(0.8f, 1.f), nullptr)));
        put(m_under, text("Ready to scan", 0.46f, kText), w / 2, h - 108.f);
        put(m_under, note("Tries every click earlier and later in the real game", 0.54f, kDim, w - 24.f), w / 2, h - 126.f);
        put(m_under, note("to see how many frames you'd have had", 0.54f, kDim, w - 24.f), w / 2, h - 137.f);
        CCSize half{(inner - gap) / 2, 28.f};
        button(pill("Scan", kAccent, half), 10.f + half.width / 2, 21.f, menu, [this] { this->go(Goal::Scan); });
        button(pill("Scan + Record", kRed, half), w - 10.f - half.width / 2, 21.f, menu, [this] { this->go(Goal::Record); });
    }
}

void MainPopup::saveCounter() { saveAndTell(m_selected->macro, *m_scan); }

// ---- Clicks tab

static constexpr size_t kClicksPerPage = 9;

void MainPopup::buildClicksTab() {
    put(m_page, card({m_w, m_h}, kCard, 0.35f, 205), 0.f, 0.f, kCorner);
    if (!m_scan) {
        put(m_page, text("No clicks to show yet", 0.46f, kText), m_w / 2, m_h / 2 + 10.f);
        put(m_page, note(m_selected ? "Scan this replay first" : "Pick a replay and scan it first", 0.6f, kDim), m_w / 2, m_h / 2 - 10.f);
        return;
    }
    m_table = CCNode::create();
    m_page->addChild(m_table);
    this->fillClicks();
}

void MainPopup::fillClicks() {
    m_table->removeAllChildren();
    std::vector<std::pair<int, Window const*>> clicks; // with the number each has in the level
    for (auto const& w : m_scan->windows)
        if (w.counted && w.verified) clicks.emplace_back(static_cast<int>(clicks.size()) + 1, &w);
    if (m_hardestFirst) std::ranges::stable_sort(clicks, {}, [](auto const& c) { return c.second->frames; });
    size_t pages = std::max<size_t>(1, (clicks.size() + kClicksPerPage - 1) / kClicksPerPage);
    m_pageNumber = std::min(m_pageNumber, pages - 1);

    auto* menu = menuAt(m_table);
    put(m_table, text(m_selected->macro.fileName, 0.4f, kText, m_w - 235.f), 12.f, m_h - 16.f, kLeft);
    float x = m_w - 10.f;
    auto tool = [&](char const* name, ccColor3B color, float width, auto&& callback) {
        button(pill(name, color, {width, 21.f}), x - width / 2, m_h - 16.f, menu, callback);
        x -= width + 5.f;
    };
    tool("Export", kGreen, 60.f, [this] { this->exportClicks(); });
    tool("In order", m_hardestFirst ? kLine : kAccent, 68.f, [this] { m_hardestFirst = false; m_pageNumber = 0; this->fillClicks(); });
    tool("Hardest", m_hardestFirst ? kAccent : kLine, 68.f, [this] { m_hardestFirst = true; m_pageNumber = 0; this->fillClicks(); });

    std::array<float, 7> kCols{14.f, 56.f, 110.f, 172.f, 240.f, 308.f, 376.f};
    for (auto& c : kCols) c *= m_w / 436.f;
    constexpr std::array<char const*, 7> kHeads{"No.", "At", "Input", "Window", "Frame perfect", "Time you had", "Precision"};
    for (size_t c = 0; c < kCols.size(); ++c) put(m_table, note(kHeads[c], 0.5f, kDim, 64.f * m_w / 436.f), kCols[c], m_h - 37.f, kLeft);

    constexpr float kLineH = 17.2f;
    size_t first = m_pageNumber * kClicksPerPage;
    for (size_t n = first; n < std::min(clicks.size(), first + kClicksPerPage); ++n) {
        auto const& [index, w] = clicks[n];
        float y = m_h - 53.f - kLineH * static_cast<float>(n - first);
        auto* row = CCNode::create();
        m_table->addChild(row);
        put(row, card({m_w - 16.f, kLineH - 2.f}, kDeep, 0.18f, (n - first) % 2 ? 110 : 190), m_w / 2, y);
        auto color = cc(markerColor(w->frames));
        auto cell = [&](size_t c, std::string const& s, ccColor3B tint, float scale = 0.29f) {
            put(row, text(s, scale, tint, (c + 1 < kCols.size() ? kCols[c + 1] : m_w - 12.f) - kCols[c] - 5.f), kCols[c], y + 0.5f, kLeft);
        };
        cell(0, std::to_string(index), kDim);
        cell(1, fmt::format("{:.1f}%", w->percent), kText);
        cell(2, w->down ? "Click" : "Release", kText);
        cell(3, windowText(w->frames) + (windowText(w->frames) == "1" ? " frame" : " frames"), color);
        cell(4, hertzText(w->hertz()), color);
        cell(5, millisText(w->seconds()), kText);
        cell(6, fmt::format("+{:.2f}", w->gain), {150, 255, 190});
        rise(row, 0.018f * static_cast<float>(n - first));
    }
    if (clicks.empty()) put(m_table, note("None of this replay's clicks were under 30 frames", 0.6f, kDim), m_w / 2, m_h / 2);

    put(m_table, text(fmt::format("{} / {}", m_pageNumber + 1, pages), 0.34f, kText), m_w / 2, 16.f);
    button(pill("<", kLine, {30.f, 21.f}), m_w / 2 - 52.f, 16.f, menu, [this, pages] { m_pageNumber = (m_pageNumber + pages - 1) % pages; this->fillClicks(); });
    button(pill(">", kLine, {30.f, 21.f}), m_w / 2 + 52.f, 16.f, menu, [this, pages] { m_pageNumber = (m_pageNumber + 1) % pages; this->fillClicks(); });
}

void MainPopup::exportClicks() {
    std::string csv = "number,input,percent,seconds_into_level,window_frames_240,hz_perfect,window_ms,window_seconds,precision_added,precision_total,difficulty_so_far,ticks_early,ticks_late\n";
    int n = 0;
    for (auto const& w : m_scan->windows)
        if (w.counted && w.verified)
            csv += fmt::format("{},{},{:.2f},{:.4f},{:.4f},{:.2f},{:.4f},{:.6f},{:.4f},{:.4f},{:.2f},{},{}\n", ++n, w.down ? "click" : "release", w.percent,
                w.time, w.frames, w.hertz(), w.seconds() * 1000.0, w.seconds(), w.gain, w.precision, w.difficulty, w.early, w.late);
    auto folder = Mod::get()->getSaveDir() / "exports";
    (void)file::createDirectoryAll(folder);
    std::string name = m_selected->macro.fileName;
    for (auto& c : name) if (std::string_view("<>:\"/\\|?*").contains(c)) c = '_';
    if (auto res = file::writeString(folder / (name + ".csv"), csv); !res) {
        Notification::create("Couldn't save the file", NotificationIcon::Error)->show();
        return;
    }
    Notification::create("Exported " + name + ".csv", NotificationIcon::Success)->show();
    file::openFolder(folder);
}

// ---- Options tab

void MainPopup::buildOptionsTab() {
    struct Option { char const* key; char const* name; char const* about; };
    static constexpr std::array<Option, 8> kOptions{{
        {"show-counter", "Range counter", "Rows down the top left"},
        {"show-card", "Click card", "Details of each click, top right"},
        {"show-precision", "Precision counter", "Running score, bottom left"},
        {"show-markers", "Ring markers", "A ring where each click happens"},
        {"click-sound", "Click sounds", "Tighter clicks ring deeper"},
        {"show-name", "Show name", "Under the percentage"},
        {"recovery-check", "Recovery check", "Next click must work too (rescan)"},
        {"count-releases", "Count releases", "Measure letting go too (rescan)"},
    }};
    auto* menu = menuAt(m_page);
    CCSize size{(m_w - 8.f) / 2, 42.f};
    for (size_t i = 0; i < kOptions.size(); ++i) {
        auto const& o = kOptions[i];
        bool on = Mod::get()->getSettingValue<bool>(o.key);
        auto* f = face(size);
        put(f, card(size, kCard, 0.35f, 230), size.width / 2, size.height / 2);
        put(f, text(o.name, 0.37f, kText, size.width - 66.f), 12.f, 27.f, kLeft);
        put(f, note(o.about, 0.5f, kDim, size.width - 66.f), 12.f, 12.5f, kLeft);
        auto* track = put(f, card({34.f, 17.f}, on ? kAccent : kLine, 0.24f), size.width - 28.f, size.height / 2);
        auto* knob = put(f, card({12.f, 12.f}, {255, 255, 255}, 0.17f), size.width - 28.f + (on ? 8.5f : -8.5f), size.height / 2);
        float cx = size.width / 2 + (i % 2 ? size.width + 8.f : 0.f);
        float cy = m_h - size.height / 2 - (size.height + 6.f) * static_cast<float>(i / 2);
        button(f, cx, cy, menu, [this, key = o.key, track, knob, at = size.width - 28.f] {
            bool now = !Mod::get()->getSettingValue<bool>(key);
            Mod::get()->setSettingValue<bool>(key, now);
            track->setColor(now ? kAccent : kLine);
            knob->stopAllActions();
            knob->runAction(CCEaseExponentialOut::create(CCMoveTo::create(0.25f, {at + (now ? 8.5f : -8.5f), knob->getPositionY()})));
            this->loadScan();
        }, 1.02f);
    }
    CCSize third{(m_w - 16.f) / 3, 26.f};
    button(pill("More settings", kLine, third), third.width / 2, 15.f, menu, [] { openSettingsPopup(Mod::get()); });
    button(pill("Recordings", kLine, third), m_w / 2, 15.f, menu, [] { openFolder(Recorder::outputFolder()); });
    bool ready = Recorder::findFfmpeg().has_value();
    button(pill(ready ? "FFmpeg ready" : "Get FFmpeg", ready ? kLine : kGreen, third), m_w - third.width / 2, 15.f, menu, [] { FfmpegPopup::open(); });
}

void MainPopup::go(Goal goal, bool rescan) {
    if (needsFfmpeg(goal)) return;
    Session::get().request(m_selected->macro, goal, rescan, rescan ? std::nullopt : m_selected->scan);
    auto* pause = m_pause;
    this->onClose(nullptr);
    pause->onResume(nullptr);
}

// ---------------------------------------------------------------- FFmpeg

void FfmpegPopup::open() {
    auto* p = new FfmpegPopup();
    if (!p->init()) { delete p; return; }
    p->autorelease();
    p->show();
}

bool FfmpegPopup::init() {
    CCSize size{330.f, 158.f};
    if (!Popup::init(size, "square02b_001.png")) return false;
    dress(m_bgSprite, m_mainLayer, size);
    m_body = CCNode::create();
    m_mainLayer->addChild(m_body, 2);
    this->display(static_cast<int>(FfmpegInstaller::get().state()));
    this->scheduleUpdate();
    return true;
}

void FfmpegPopup::display(int shown) {
    using State = FfmpegInstaller::State;
    m_shown = shown;
    m_body->removeAllChildren();
    m_bar = nullptr;
    m_label = nullptr;
    float w = m_size.width, h = m_size.height;
    auto* menu = menuAt(m_body);
    auto title = [&](char const* s, ccColor3B color = kText) { put(m_body, text(s, 0.55f, color, w - 60.f), w / 2, h - 25.f); };
    auto line = [&](int n, std::string const& s, ccColor3B color = kDim) { put(m_body, note(s, 0.6f, color, w - 30.f), w / 2, h - 52.f - 14.f * static_cast<float>(n)); };
    CCSize half{(w - 30.f) / 2, 28.f};
    auto choices = [&](char const* download) {
        button(pill("I have it already", kLine, half), 12.f + half.width / 2, 25.f, menu, [this] { this->onClose(nullptr); openSettingsPopup(Mod::get()); });
        button(pill(download, kGreen, half), w - 12.f - half.width / 2, 25.f, menu, [] { FfmpegInstaller::get().start(); });
    };

    auto state = static_cast<State>(shown);
    if (state == State::Downloading || state == State::Installing) {
        title(state == State::Downloading ? "Downloading FFmpeg" : "Installing FFmpeg");
        put(m_body, card({w - 40.f, 14.f}, kLine, 0.22f), 20.f, h - 66.f, kLeft);
        m_bar = put(m_body, card({14.f, 14.f}, kGreen, 0.22f), 20.f, h - 66.f, kLeft);
        m_label = put(m_body, note("", 0.6f, kDim), w / 2, h - 88.f);
        if (state == State::Installing) m_bar->setContentSize({w - 40.f, 14.f});
        else button(pill("Cancel", kLine, half), w / 2, 25.f, menu, [] { FfmpegInstaller::get().cancel(); });
    } else if (state == State::Failed) {
        title("That didn't work", kWarn);
        line(0, FfmpegInstaller::get().error(), kText);
        choices("Try again");
    } else if (state == State::Done || Recorder::findFfmpeg()) {
        title("FFmpeg is ready", {150, 255, 190});
        line(0, "You can record videos now");
        button(pill("OK", kAccent, half), w / 2, 25.f, menu, [this] { this->onClose(nullptr); });
    } else {
        title("Get FFmpeg");
        line(0, "FFmpeg turns your replays into video files. It's free.", kText);
        line(1, fmt::format("Downloads about {} MB from gyan.dev's GitHub, the Windows", FfmpegInstaller::kMegabytes));
        line(2, "builds that ffmpeg.org links to");
        choices("Download");
    }
}

void FfmpegPopup::update(float) {
    auto& f = FfmpegInstaller::get();
    if (static_cast<int>(f.state()) != m_shown) this->display(static_cast<int>(f.state()));
    if (f.state() != FfmpegInstaller::State::Downloading || !m_bar) return;
    float full = m_size.width - 40.f;
    m_bar->setContentSize({14.f + (full - 14.f) * std::clamp(f.progress(), 0.f, 1.f), 14.f});
    m_label->setString(fmt::format("{:.0f} of {} MB. You can close this, it keeps going", f.progress() * FfmpegInstaller::kMegabytes, FfmpegInstaller::kMegabytes).c_str());
}

void FfmpegPopup::onClose(CCObject* sender) {
    this->unscheduleUpdate();
    Popup::onClose(sender);
}

// ---------------------------------------------------------------- scan progress

ScanPopup* ScanPopup::create(std::string const& name) {
    auto* p = new ScanPopup();
    if (p->init(name)) { p->autorelease(); return p; }
    delete p;
    return nullptr;
}

bool ScanPopup::init(std::string const& name) {
    CCSize size{376.f, 216.f};
    if (!Popup::init(size, "square02b_001.png")) return false;
    m_noElasticity = true;
    m_began = std::chrono::steady_clock::now();
    dress(m_bgSprite, m_mainLayer, size);
    // Hide the level: it jumps back and forth hundreds of times a second while scanning.
    this->addChild(CCLayerColor::create({8, 8, 14, 255}), -10);

    auto* body = CCNode::create();
    m_mainLayer->addChild(body, 2);
    put(body, text(name, 0.55f, kText, size.width - 70.f), size.width / 2, size.height - 22.f);

    m_dial = CCDrawNode::create();
    m_dial->m_bUseArea = false;
    m_dial->setPosition({78.f, 122.f});
    body->addChild(m_dial);
    m_percent = put(body, text("0%", 0.55f, kText), 78.f, 123.f);

    put(body, text("Scanning", 0.5f, kText), 146.f, 148.f, kLeft);
    m_status = put(body, note("Playing the macro once", 0.6f, kDim), 146.f, 128.f, kLeft);
    m_latest = put(body, text("", 0.4f, kText), 146.f, 105.f, kLeft);

    float step = (size.width - 24.f) / static_cast<float>(kBuckets.size());
    for (size_t row = 0; row < kBuckets.size(); ++row) {
        size_t i = kBuckets.size() - 1 - row;
        float x = 12.f + step * (static_cast<float>(row) + 0.5f);
        put(body, card({step - 4.f, 42.f}, kCard, 0.25f, 225), x, 34.f);
        put(body, text(kBuckets[i].label, 0.26f, cc(kBuckets[i].color), step - 8.f), x, 46.f);
        m_counts[i] = put(body, text("0", 0.42f, kText), x, 28.f);
    }
    this->setProgress(0.f);
    return true;
}

void ScanPopup::setProgress(float progress) {
    progress = std::clamp(progress, 0.f, 1.f);
    m_percent->setString(fmt::format("{:.0f}%", progress * 100.f).c_str());
    m_dial->clear();
    constexpr int kTicks = 60;
    for (int i = 0; i < kTicks; ++i) {
        float a = static_cast<float>(M_PI) / 2 - static_cast<float>(i) * 2.f * static_cast<float>(M_PI) / kTicks;
        bool lit = static_cast<float>(i) < progress * kTicks;
        // Runs through the counter's colours, from wide pink round to tight red.
        auto c = kBuckets[static_cast<size_t>((kTicks - 1 - i) * static_cast<int>(kBuckets.size()) / kTicks)].color;
        ccColor4F color = lit ? ccColor4F{c.r / 255.f, c.g / 255.f, c.b / 255.f, 1.f} : ccColor4F{0.17f, 0.18f, 0.28f, 1.f};
        m_dial->drawSegment({std::cos(a) * 35.f, std::sin(a) * 35.f}, {std::cos(a) * 45.f, std::sin(a) * 45.f}, 1.25f, color);
    }
}

void ScanPopup::playing(float progress) { this->setProgress(progress * 0.08f); }

void ScanPopup::measuring(size_t done, size_t total, Scan const& scan) {
    float progress = static_cast<float>(done) / static_cast<float>(total);
    this->setProgress(0.08f + 0.92f * progress);
    double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_began).count();
    std::string left;
    if (done >= 8) {
        int s = static_cast<int>(std::ceil(spent / progress * (1.0 - progress)));
        left = s >= 60 ? fmt::format(", about {}m {}s left", s / 60, s % 60) : fmt::format(", about {}s left", s);
    }
    m_status->setString(fmt::format("Input {} of {}{}", done, total, left).c_str());
    for (size_t i = 0; i < m_counts.size(); ++i) {
        if (scan.counts[i] == m_last[i]) continue;
        m_last[i] = scan.counts[i];
        m_counts[i]->setString(std::to_string(scan.counts[i]).c_str());
        m_counts[i]->setColor(cc(kBuckets[i].color));
        m_counts[i]->stopAllActions();
        m_counts[i]->setScale(0.62f);
        m_counts[i]->runAction(CCEaseExponentialOut::create(CCScaleTo::create(0.3f, 0.42f)));
    }
    if (!scan.windows.empty() && scan.windows.back().counted) {
        auto const& w = scan.windows.back();
        m_latest->setString(fmt::format("{}  -  {}", windowText(w.frames) + (windowText(w.frames) == "1" ? " frame" : " frames"), hertzText(w.hertz())).c_str());
        m_latest->setColor(cc(markerColor(w.frames)));
    }
}

void ScanPopup::dismiss() { Popup::onClose(nullptr); }

void ScanPopup::onClose(CCObject*) {
    // The close button cancels. Session::stop dismisses this popup itself.
    Session::get().stop();
}

// ---------------------------------------------------------------- results

ResultsPopup* ResultsPopup::create(Macro const& macro, Scan const& scan) {
    auto* p = new ResultsPopup();
    if (p->init(macro, scan)) { p->autorelease(); return p; }
    delete p;
    return nullptr;
}

bool ResultsPopup::init(Macro const& macro, Scan const& scan) {
    m_counter = {macro, scan};
    CCSize size{std::min(440.f, CCDirector::get()->getWinSize().width - 36.f), 288.f};
    if (!Popup::init(size, "square02b_001.png")) return false;
    dress(m_bgSprite, m_mainLayer, size);
    auto* body = CCNode::create();
    m_mainLayer->addChild(body, 2);
    put(body, text(macro.fileName, 0.6f, kText, size.width - 80.f), size.width / 2, size.height - 20.f);

    // Three headline numbers.
    auto const* best = scan.tightest();
    auto tint = best ? cc(markerColor(best->frames)) : kDim;
    float third = (size.width - 24.f - 12.f) / 3;
    auto hero = [&](int i, std::string const& value, std::string const& caption, ccColor3B color) {
        float x = 12.f + third / 2 + (third + 6.f) * static_cast<float>(i);
        auto* box = CCNode::create();
        body->addChild(box);
        put(box, card({third, 52.f}, kCard, 0.35f, 225), x, size.height - 64.f);
        put(box, text(value, 0.7f, color, third - 16.f), x, size.height - 57.f);
        put(box, note(caption, 0.52f, kDim, third - 12.f), x, size.height - 80.f);
        rise(box, 0.07f * static_cast<float>(i));
    };
    hero(0, fmt::format("{:.2f}", scan.precision), "Precision", {150, 255, 190});
    hero(1, best ? hertzText(best->hertz()) : "None", best ? fmt::format("Hardest click, at {:.1f}%", best->percent) : "No click under 30 frames", tint);
    hero(2, std::to_string(scan.total()), "Timings counted", kText);

    timeline(body, scan, 12.f, size.height - 134.f, {size.width - 24.f, 38.f});
    put(body, card({size.width - 24.f, 106.f}, kCard, 0.35f, 205), 12.f, 46.f, kCorner);
    bucketRows(body, scan, 22.f, 143.f, size.width - 44.f, 11.f, 0.31f);
    auto warning = caveat(scan);
    if (!warning.empty()) put(body, note(warning, 0.5f, kWarn, size.width - 24.f), size.width / 2, 40.f);

    auto* menu = menuAt(body);
    CCSize width{(size.width - 36.f) / 3, 26.f};
    float y = warning.empty() ? 25.f : 20.f;
    button(pill("Save .fwc", kGreen, width), 12.f + width.width / 2, y, menu, [this] { saveAndTell(m_counter.macro, m_counter.scan); });
    button(pill("Play", kAccent, width), size.width / 2, y, menu, [this] { this->go(Goal::Play); });
    button(pill("Record", kRed, width), size.width - 12.f - width.width / 2, y, menu, [this] { this->go(Goal::Record); });
    return true;
}

void ResultsPopup::go(Goal goal) {
    if (needsFfmpeg(goal)) return;
    m_leaving = true;
    this->onClose(nullptr);
    Session::get().replay(goal);
}

void ResultsPopup::onClose(CCObject* sender) {
    bool leaving = m_leaving;
    Popup::onClose(sender);
    if (!leaving) Session::get().stop();
}

} // namespace hfw
