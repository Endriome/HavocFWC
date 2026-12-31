#include "ui.hpp"
#include "hud.hpp"
#include "recorder.hpp"
#include "session.hpp"

#include <asp/fs/std.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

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
    for (int i = 0; i < 11; ++i) {
        auto frac = [&](float mul) { float v = static_cast<float>(i + 1) * mul; return v - std::floor(v); };
        float radius = 7.f + 15.f * frac(0.618f);
        float x = radius + 12.f + (size.width - 2.f * radius - 24.f) * frac(0.7549f);
        float bottom = radius + 10.f, top = size.height - radius - 10.f;
        float time = 9.f + 8.f * frac(0.437f);
        auto* ring = CCDrawNode::create();
        ring->m_bUseArea = false;
        drawRing(ring, {0.f, 0.f}, radius, radius * 0.24f, kBuckets[static_cast<size_t>(i) % kBuckets.size()].color, 0.13f);
        ring->setPosition({x, bottom});
        ring->setScale(0.f);
        field->addChild(ring);
        auto* drift = CCRepeatForever::create(CCSequence::create(
            CCSpawn::create(CCMoveTo::create(time, {x, top}),
                CCSequence::create(CCScaleTo::create(time / 2, 1.f), CCScaleTo::create(time / 2, 0.f), nullptr), nullptr),
            CCPlace::create({x, bottom}), nullptr));
        ring->runAction(drift);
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
// Eclipse saves the same press more than once; only the ones that do something are clicks.
size_t realClicks(Macro const& m) {
    auto* settings = PlayLayer::get()->m_levelSettings;
    auto actions = collectActions(m, settings && settings->m_twoPlayerMode);
    return static_cast<size_t>(std::ranges::count_if(actions, &Action::down));
}
std::string number(double v) { return v == std::floor(v) ? fmt::format("{:.0f}", v) : fmt::format("{:.2f}", v); }

std::filesystem::path replayFolder() {
    if (auto* eclipse = Loader::get()->getInstalledMod("eclipse.eclipse-menu"))
        return eclipse->getSaveDir().toStdPath().unwrapOrDefault() / "replays";
    return dirs::getModsSaveDir().toStdPath().unwrapOrDefault() / "eclipse.eclipse-menu" / "replays";
}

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
    createQuickPopup("Recording", "Recording needs <cy>ffmpeg.exe</c>. Choose it in this mod's settings.", "Cancel", "Settings",
        [](auto, bool settings) { if (settings) openSettingsPopup(Mod::get()); });
    return true;
}

} // namespace

CCNode* makeIcon(float size) {
    auto* node = face({size, size});
    auto* ring = CCDrawNode::create();
    ring->m_bUseArea = false;
    drawRing(ring, {size / 2, size / 2}, size * 0.4f, size * 0.11f, {255, 64, 80});
    node->addChild(ring);
    put(node, text("1", size / 52.f, {255, 255, 255}), size / 2, size / 2 + 0.5f);
    return node;
}

// ---------------------------------------------------------------- main popup

static constexpr CCSize kMain{484.f, 292.f};
static constexpr float kHead = 40.f, kPad = 12.f, kListW = 158.f, kRowH = 31.f;
static constexpr float kPageW = kMain.width - 2 * kPad, kPageH = kMain.height - kHead - kPad;

void MainPopup::open(PauseLayer* pause) {
    if (CCScene::get()->getChildByID("main-popup"_spr)) return;
    auto* p = new MainPopup();
    if (!p->init(pause)) { delete p; return; }
    p->autorelease();
    p->setID("main-popup"_spr);
    p->show();
}

bool MainPopup::init(PauseLayer* pause) {
    if (!Popup::init(kMain, "square02b_001.png")) return false;
    m_pause = pause;
    dress(m_bgSprite, m_mainLayer, kMain);

    auto* body = CCNode::create();
    m_mainLayer->addChild(body, 2);
    float headY = kMain.height - kHead / 2 - 1.f;
    auto* icon = put(body, makeIcon(24.f), 30.f, headY);
    icon->runAction(CCRepeatForever::create(CCSequence::create(CCEaseSineInOut::create(CCScaleTo::create(0.9f, 1.1f)),
        CCEaseSineInOut::create(CCScaleTo::create(0.9f, 1.f)), nullptr)));
    put(body, text("Havoc Counter", 0.48f, kText), 48.f, headY + 4.f, kLeft);
    put(body, note("Frame windows from your replays", 0.45f, kDim), 48.f, headY - 10.f, kLeft);

    auto* menu = menuAt(body);
    std::array<char const*, 3> names{"Replay", "Clicks", "Options"};
    constexpr CCSize kTab{70.f, 24.f};
    bool running = Session::get().active();
    for (size_t i = 0; i < names.size(); ++i) {
        auto* f = face(kTab);
        m_tabBacks[i] = put(f, card(kTab, kCard, 0.3f), kTab.width / 2, kTab.height / 2);
        m_tabNames[i] = put(f, text(names[i], 0.36f, kDim), kTab.width / 2, kTab.height / 2 + 1.f);
        button(f, kMain.width - kPad - kTab.width * (2.5f - static_cast<float>(i)) - 5.f * (2.f - static_cast<float>(i)), headY, menu,
            [this, i] { this->showTab(static_cast<Tab>(i)); }, 1.03f);
    }
    if (running) {
        button(pill("Stop", kRed, {44.f, 24.f}), kMain.width - kPad - 3 * kTab.width - 42.f, headY, menu, [this] {
            auto* paused = m_pause;
            this->onClose(nullptr);
            paused->onResume(nullptr);
            Session::get().stop();
        });
    }

    m_page = CCNode::create();
    m_page->setPosition({kPad, kPad});
    body->addChild(m_page);

    this->loadReplays();
    if (m_selected) m_scan = Session::loadScan(m_macros[*m_selected], PlayLayer::get()->m_level);
    this->showTab(Tab::Replay);
    return true;
}

void MainPopup::loadReplays() {
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> files;
    std::error_code ec;
    for (auto const& e : std::filesystem::directory_iterator(replayFolder(), ec))
        if (e.path().extension() == ".gdr2") files.emplace_back(e.last_write_time(ec), e.path());
    std::ranges::sort(files, std::greater{}, [](auto const& f) { return f.first; });

    auto* level = PlayLayer::get()->m_level;
    auto levelName = lower(std::string(level->m_levelName));
    for (auto const& [time, path] : files) {
        std::string error;
        auto name = asp::fs::Path::fromStdPath(path.stem()).string();
        auto macro = loadMacro(path, error);
        if (!macro) { log::warn("Skipping {}: {}", name, error); continue; }
        macro->fileName = name;
        bool same = (macro->levelID != 0 && static_cast<int>(macro->levelID) == level->m_levelID.value())
            || (!levelName.empty() && lower(macro->levelName) == levelName);
        // Start on the newest replay made for the level being played.
        if (same && !macro->inputs.empty() && !m_selected) m_selected = m_macros.size();
        m_macros.push_back(std::move(*macro));
    }
}

void MainPopup::showTab(Tab tab) {
    m_tab = tab;
    for (size_t i = 0; i < m_tabBacks.size(); ++i) {
        bool on = i == static_cast<size_t>(tab);
        m_tabBacks[i]->setColor(on ? kAccent : kCard);
        m_tabNames[i]->setColor(on ? ccColor3B{255, 255, 255} : kDim);
    }
    m_page->removeAllChildren();
    m_rows.clear();
    m_list = nullptr;
    m_details = m_table = nullptr;
    if (tab == Tab::Replay) this->buildReplayTab();
    else if (tab == Tab::Clicks) this->buildClicksTab();
    else this->buildOptionsTab();
}

// ---- Replay tab

void MainPopup::buildReplayTab() {
    auto* search = TextInput::create(kListW / 0.75f, "Search replays", "chatFont.fnt");
    search->setScale(0.75f);
    search->setString(m_filter);
    search->setCallback([this](std::string const& s) { m_filter = lower(s); this->fillList(); });
    put(m_page, search, kListW / 2, kPageH - 12.f);

    CCSize size{kListW - 6.f, kPageH - 34.f};
    put(m_page, card({kListW, kPageH - 28.f}, kDeep, 0.35f, 215), 0.f, 0.f, kCorner);
    m_list = ScrollLayer::create(size);
    m_list->setPosition({3.f, 3.f});
    m_page->addChild(m_list);

    m_details = CCNode::create();
    m_details->setPosition({kListW + 10.f, 0.f});
    m_page->addChild(m_details);
    this->fillList();
    this->fillDetails();
}

void MainPopup::fillList() {
    m_rows.clear();
    auto* content = m_list->m_contentLayer;
    content->removeAllChildren();
    std::vector<size_t> shown;
    for (size_t i = 0; i < m_macros.size(); ++i)
        if (m_filter.empty() || lower(m_macros[i].fileName).contains(m_filter)) shown.push_back(i);

    auto view = m_list->getContentSize();
    float height = std::max(view.height, kRowH * static_cast<float>(shown.size()));
    content->setContentSize({view.width, height});
    if (shown.empty())
        put(content, note(m_macros.empty() ? "No Eclipse replays found" : "No matches", 0.6f, kDim, view.width - 16.f), view.width / 2, height / 2);
    auto* menu = menuAt(content);
    menu->setContentSize({view.width, height});
    for (size_t n = 0; n < shown.size(); ++n) {
        size_t i = shown[n];
        auto const& m = m_macros[i];
        CCSize size{view.width, kRowH - 3.f};
        auto* f = face(size);
        auto* back = put(f, card(size, i == m_selected ? kCardHot : kCard, 0.28f), size.width / 2, size.height / 2);
        put(f, text(m.fileName, 0.34f, kText, size.width - 16.f), 8.f, size.height - 9.5f, kLeft);
        put(f, note(fmt::format("{} clicks", realClicks(m)), 0.45f, kDim), 8.f, 8.f, kLeft);
        put(f, note(number(m.tps) + " TPS", 0.45f, m.tps > 240.0 ? kWarn : kDim), size.width - 8.f, 8.f, kRight);
        button(f, view.width / 2, height - kRowH * (static_cast<float>(n) + 0.5f), menu, [this, i] { this->select(i); }, 1.f);
        m_rows.emplace_back(i, back);
    }
    m_list->scrollToTop();
}

void MainPopup::select(size_t index) {
    m_selected = index;
    m_pageNumber = 0;
    m_scan = Session::loadScan(m_macros[index], PlayLayer::get()->m_level);
    for (auto& [i, back] : m_rows) back->setColor(i == index ? kCardHot : kCard);
    this->fillDetails();
}

void MainPopup::fillDetails() {
    m_details->removeAllChildren();
    float w = kPageW - kListW - 10.f, h = kPageH;
    put(m_details, card({w, h}, kCard, 0.35f, 205), 0.f, 0.f, kCorner);
    if (!m_selected) {
        put(m_details, text("Pick a replay", 0.5f, kText), w / 2, h / 2 + 10.f);
        put(m_details, note("Anything you've recorded in Eclipse shows up on the left", 0.55f, kDim, w - 24.f), w / 2, h / 2 - 10.f);
        return;
    }
    auto const& m = m_macros[*m_selected];
    auto* level = PlayLayer::get()->m_level;
    put(m_details, text(m.fileName, 0.5f, kText, w - 24.f), 12.f, h - 15.f, kLeft);
    bool same = (m.levelID != 0 && static_cast<int>(m.levelID) == level->m_levelID.value())
        || lower(m.levelName) == lower(std::string(level->m_levelName));
    put(m_details, note(m.levelName.empty() ? "Unknown level" : same ? "Matches this level" : "Made for " + m.levelName, 0.5f,
        same ? ccColor3B{120, 232, 170} : kWarn, w - 24.f), 12.f, h - 29.f, kLeft);

    float gap = 5.f, inner = w - 20.f;
    CCSize chip{(inner - 3 * gap) / 4, 32.f};
    auto statAt = [&](int i, std::string const& value, char const* caption, ccColor3B color) {
        stat(m_details, 10.f + chip.width / 2 + (chip.width + gap) * static_cast<float>(i), h - 54.f, chip, value, caption, color);
    };
    statAt(0, number(m.tps), "TPS (auto)", kText);
    statAt(1, std::to_string(realClicks(m)), "Clicks", kText);
    statAt(2, fmt::format("{:.0f}s", m.seconds()), "Length", kText);
    statAt(3, m_scan ? fmt::format("{:.1f}", m_scan->precision) : "?", "Precision", m_scan ? cc({150, 255, 190}) : kDim);

    if (m.inputs.empty()) {
        put(m_details, text("This replay has no inputs", 0.36f, kWarn, w - 24.f), w / 2, h / 2 - 20.f);
        return;
    }
    auto* menu = menuAt(m_details);
    if (m_scan) {
        timeline(m_details, *m_scan, 10.f, h - 108.f, {inner, 34.f});
        bucketRows(m_details, *m_scan, 13.f, h - 118.f, inner - 6.f, 9.6f, 0.27f);
        CCSize third{(inner - 2 * gap) / 3, 25.f};
        auto at = [&](int i) { return 10.f + third.width / 2 + (third.width + gap) * static_cast<float>(i); };
        button(pill("Rescan", kLine, third), at(0), 20.f, menu, [this] { this->go(Goal::Scan, true); });
        button(pill("Play", kAccent, third), at(1), 20.f, menu, [this] { this->go(Goal::Play); });
        button(pill("Record", kRed, third), at(2), 20.f, menu, [this] { this->go(Goal::Record); });
    } else {
        auto* ring = CCDrawNode::create();
        ring->m_bUseArea = false;
        drawRing(ring, {0.f, 0.f}, 17.f, 5.f, {118, 86, 255});
        ring->setPosition({w / 2, h - 104.f});
        m_details->addChild(ring);
        ring->runAction(CCRepeatForever::create(CCSequence::create(CCScaleTo::create(0.8f, 1.14f), CCScaleTo::create(0.8f, 1.f), nullptr)));
        put(m_details, text("Ready to scan", 0.44f, kText), w / 2, h - 138.f);
        put(m_details, note("Tries every click earlier and later in the real game", 0.52f, kDim, w - 24.f), w / 2, h - 155.f);
        put(m_details, note("to see how many frames you'd have had", 0.52f, kDim, w - 24.f), w / 2, h - 166.f);
        CCSize half{(inner - gap) / 2, 28.f};
        button(pill("Scan", kAccent, half), 10.f + half.width / 2, 22.f, menu, [this] { this->go(Goal::Scan); });
        button(pill("Scan + Record", kRed, half), w - 10.f - half.width / 2, 22.f, menu, [this] { this->go(Goal::Record); });
    }
}

// ---- Clicks tab

static constexpr size_t kClicksPerPage = 9;

void MainPopup::buildClicksTab() {
    put(m_page, card({kPageW, kPageH}, kCard, 0.35f, 205), 0.f, 0.f, kCorner);
    if (!m_scan) {
        put(m_page, text("No clicks to show yet", 0.46f, kText), kPageW / 2, kPageH / 2 + 10.f);
        put(m_page, note(m_selected ? "Scan this replay first" : "Pick a replay and scan it first", 0.6f, kDim), kPageW / 2, kPageH / 2 - 10.f);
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
    put(m_table, text(m_macros[*m_selected].fileName, 0.4f, kText, 190.f), 12.f, kPageH - 16.f, kLeft);
    float x = kPageW - 10.f;
    auto tool = [&](char const* name, ccColor3B color, float width, auto&& callback) {
        button(pill(name, color, {width, 21.f}), x - width / 2, kPageH - 16.f, menu, callback);
        x -= width + 5.f;
    };
    tool("Export", kGreen, 60.f, [this] { this->exportClicks(); });
    tool("In order", m_hardestFirst ? kLine : kAccent, 68.f, [this] { m_hardestFirst = false; m_pageNumber = 0; this->fillClicks(); });
    tool("Hardest", m_hardestFirst ? kAccent : kLine, 68.f, [this] { m_hardestFirst = true; m_pageNumber = 0; this->fillClicks(); });

    constexpr std::array<float, 7> kCols{14.f, 62.f, 118.f, 186.f, 256.f, 326.f, 396.f};
    constexpr std::array<char const*, 7> kHeads{"No.", "At", "Input", "Window", "Frame perfect", "Time you had", "Precision"};
    for (size_t c = 0; c < kCols.size(); ++c) put(m_table, note(kHeads[c], 0.5f, kDim), kCols[c], kPageH - 37.f, kLeft);

    constexpr float kLineH = 17.2f;
    size_t first = m_pageNumber * kClicksPerPage;
    for (size_t n = first; n < std::min(clicks.size(), first + kClicksPerPage); ++n) {
        auto const& [index, w] = clicks[n];
        float y = kPageH - 53.f - kLineH * static_cast<float>(n - first);
        auto* row = CCNode::create();
        m_table->addChild(row);
        put(row, card({kPageW - 16.f, kLineH - 2.f}, kDeep, 0.18f, (n - first) % 2 ? 110 : 190), kPageW / 2, y);
        auto color = cc(markerColor(w->frames));
        auto cell = [&](size_t c, std::string const& s, ccColor3B tint, float scale = 0.29f) {
            put(row, text(s, scale, tint, (c + 1 < kCols.size() ? kCols[c + 1] : kPageW - 12.f) - kCols[c] - 5.f), kCols[c], y + 0.5f, kLeft);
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
    if (clicks.empty()) put(m_table, note("None of this replay's clicks were under 30 frames", 0.6f, kDim), kPageW / 2, kPageH / 2);

    put(m_table, text(fmt::format("{} / {}", m_pageNumber + 1, pages), 0.34f, kText), kPageW / 2, 16.f);
    button(pill("<", kLine, {30.f, 21.f}), kPageW / 2 - 52.f, 16.f, menu, [this, pages] { m_pageNumber = (m_pageNumber + pages - 1) % pages; this->fillClicks(); });
    button(pill(">", kLine, {30.f, 21.f}), kPageW / 2 + 52.f, 16.f, menu, [this, pages] { m_pageNumber = (m_pageNumber + 1) % pages; this->fillClicks(); });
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
    std::string name = m_macros[*m_selected].fileName;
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
    CCSize size{(kPageW - 8.f) / 2, 42.f};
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
        float cy = kPageH - size.height / 2 - (size.height + 6.f) * static_cast<float>(i / 2);
        button(f, cx, cy, menu, [this, key = o.key, track, knob, at = size.width - 28.f] {
            bool now = !Mod::get()->getSettingValue<bool>(key);
            Mod::get()->setSettingValue<bool>(key, now);
            track->setColor(now ? kAccent : kLine);
            knob->stopAllActions();
            knob->runAction(CCEaseExponentialOut::create(CCMoveTo::create(0.25f, {at + (now ? 8.5f : -8.5f), knob->getPositionY()})));
            if (m_selected) m_scan = Session::loadScan(m_macros[*m_selected], PlayLayer::get()->m_level);
        }, 1.02f);
    }
    CCSize half{(kPageW - 8.f) / 2, 26.f};
    button(pill("Sizes, hotkey and video", kLine, half), half.width / 2, 16.f, menu, [] { openSettingsPopup(Mod::get()); });
    button(pill("Open recordings folder", kLine, half), kPageW - half.width / 2, 16.f, menu, [] {
        std::error_code ec;
        std::filesystem::create_directories(Recorder::outputFolder(), ec);
        file::openFolder(asp::fs::Path::fromStdPath(Recorder::outputFolder()));
    });
}

void MainPopup::go(Goal goal, bool rescan) {
    if (needsFfmpeg(goal)) return;
    Session::get().request(m_macros[*m_selected], goal, rescan);
    auto* pause = m_pause;
    this->onClose(nullptr);
    pause->onResume(nullptr);
}

// ---------------------------------------------------------------- scan progress

ScanPopup* ScanPopup::create(std::string const& name) {
    auto* p = new ScanPopup();
    if (p->init(name)) { p->autorelease(); return p; }
    delete p;
    return nullptr;
}

bool ScanPopup::init(std::string const& name) {
    CCSize size{380.f, 216.f};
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
    CCSize size{440.f, 288.f};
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
    CCSize half{(size.width - 30.f) / 2, 26.f};
    float y = warning.empty() ? 25.f : 20.f;
    button(pill("Play", kAccent, half), 12.f + half.width / 2, y, menu, [this] { this->go(Goal::Play); });
    button(pill("Record", kRed, half), size.width - 12.f - half.width / 2, y, menu, [this] { this->go(Goal::Record); });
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
