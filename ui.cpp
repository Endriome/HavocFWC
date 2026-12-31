#include "ui.hpp"
#include "hud.hpp"
#include "recorder.hpp"
#include "session.hpp"

#include <asp/fs/std.hpp>

#include <algorithm>
#include <cctype>

using namespace geode::prelude;

namespace hfw {
namespace {

constexpr ccColor3B kBack{17, 18, 27}, kCard{28, 30, 44}, kCardHot{46, 49, 74};
constexpr ccColor3B kAccent{124, 92, 255}, kRed{228, 66, 92}, kQuiet{52, 56, 80};
constexpr ccColor3B kText{236, 238, 250}, kDim{146, 151, 184}, kWarn{255, 196, 92};

NineSlice* card(CCSize size, ccColor3B color, float corner = 0.35f) {
    auto* s = NineSlice::create("square02b_001.png");
    s->setScaleMultiplier(corner);
    s->setContentSize(size);
    s->setColor(color);
    s->setOpacity(255);
    return s;
}

CCLabelBMFont* text(std::string const& str, float scale, ccColor3B color, float maxWidth = 0.f, char const* font = "bigFont.fnt") {
    auto* l = CCLabelBMFont::create(str.c_str(), font);
    l->setScale(scale);
    l->setColor(color);
    if (maxWidth > 0.f) l->limitLabelWidth(maxWidth, scale, 0.05f);
    return l;
}

template <class T>
T* put(CCNode* parent, T* node, float x, float y, CCPoint anchor = {0.5f, 0.5f}) {
    node->setAnchorPoint(anchor);
    node->setPosition({x, y});
    parent->addChild(node);
    return node;
}

template <class F>
CCMenuItemSpriteExtra* pill(char const* label, ccColor3B color, CCSize size, F&& callback) {
    auto* face = CCNode::create();
    face->setContentSize(size);
    face->setAnchorPoint({0.5f, 0.5f});
    put(face, card(size, color, 0.3f), size.width / 2, size.height / 2);
    put(face, text(label, 0.42f, {255, 255, 255}, size.width - 14.f), size.width / 2, size.height / 2 + 1.f);
    auto* item = CCMenuItemExt::createSpriteExtra(face, [callback = std::forward<F>(callback)](auto) mutable { callback(); });
    item->m_scaleMultiplier = 1.06f;
    return item;
}

CCMenu* menuAt(CCNode* parent) {
    auto* m = CCMenu::create();
    m->setPosition({0.f, 0.f});
    parent->addChild(m, 5);
    return m;
}

// The nine ranges as rows with a proportional bar.
void bucketRows(CCNode* parent, Scan const& scan, float x, float top, float width, float pitch) {
    int most = std::max(1, *std::ranges::max_element(scan.counts));
    for (size_t row = 0; row < kBuckets.size(); ++row) {
        size_t i = kBuckets.size() - 1 - row;
        float y = top - pitch * static_cast<float>(row);
        auto color = cc(kBuckets[i].color);
        put(parent, text(kBuckets[i].label, 0.32f, color), x, y, {0.f, 0.5f});
        float barX = x + 46.f, full = width - 46.f - 32.f;
        put(parent, card({full, 7.f}, kQuiet, 0.12f), barX, y, {0.f, 0.5f})->setOpacity(110);
        if (scan.counts[i] > 0) {
            float w = std::max(7.f, full * static_cast<float>(scan.counts[i]) / static_cast<float>(most));
            put(parent, card({w, 7.f}, color, 0.12f), barX, y, {0.f, 0.5f});
        }
        put(parent, text(std::to_string(scan.counts[i]), 0.34f, color), x + width, y, {1.f, 0.5f});
    }
}

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::filesystem::path replayFolder() {
    if (auto* eclipse = Loader::get()->getInstalledMod("eclipse.eclipse-menu"))
        return eclipse->getSaveDir().toStdPath().unwrapOrDefault() / "replays";
    return dirs::getModsSaveDir().toStdPath().unwrapOrDefault() / "eclipse.eclipse-menu" / "replays";
}

std::string number(double v) {
    return v == std::floor(v) ? fmt::format("{:.0f}", v) : fmt::format("{:.2f}", v);
}

std::string note(Scan const& scan) {
    std::string out;
    if (scan.diedAt >= 0.0) out = fmt::format("The macro dies at {:.1f}%, so only clicks before that were measured. ", scan.diedAt);
    if (scan.unverified > 0) out += fmt::format("{} inputs couldn't be replayed consistently and aren't counted.", scan.unverified);
    return out;
}

} // namespace

CCNode* makeIcon(float size) {
    auto* node = CCNode::create();
    node->setContentSize({size, size});
    node->setAnchorPoint({0.5f, 0.5f});
    auto* ring = CCDrawNode::create();
    ring->m_bUseArea = false;
    drawRing(ring, {size / 2, size / 2}, size * 0.4f, size * 0.11f, {255, 64, 80});
    node->addChild(ring);
    put(node, text("1", size / 52.f, {255, 255, 255}), size / 2, size / 2 + 0.5f);
    return node;
}

// ---------------------------------------------------------------- main popup

static constexpr CCSize kMain{440.f, 280.f};
static constexpr float kListW = 176.f, kRowH = 30.f;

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
    m_bgSprite->setColor(kBack);
    m_bgSprite->setOpacity(255);

    put(m_mainLayer, makeIcon(22.f), 24.f, kMain.height - 22.f);
    put(m_mainLayer, text("Havoc Frame Window Counter", 0.5f, kText), 42.f, kMain.height - 21.f, {0.f, 0.5f});

    auto* search = TextInput::create(kListW / 0.8f, "Search replays", "chatFont.fnt");
    search->setScale(0.8f);
    search->setCallback([this](std::string const& s) { m_filter = lower(s); this->fillList(); });
    put(m_mainLayer, search, 14.f + kListW / 2, kMain.height - 52.f);

    CCSize listSize{kListW, kMain.height - 84.f};
    put(m_mainLayer, card({listSize.width + 4.f, listSize.height + 4.f}, {11, 12, 19}), 12.f, 12.f, {0.f, 0.f});
    m_list = ScrollLayer::create(listSize);
    m_list->setPosition({14.f, 14.f});
    m_mainLayer->addChild(m_list);

    m_details = CCNode::create();
    m_details->setPosition({14.f + kListW + 14.f, 12.f});
    m_mainLayer->addChild(m_details);

    if (Session::get().active()) {
        auto* stop = pill("Stop replay", kRed, {86.f, 20.f}, [this] {
            auto* paused = m_pause;
            this->onClose(nullptr);
            paused->onResume(nullptr);
            Session::get().stop();
        });
        stop->setPosition({kMain.width - 58.f, kMain.height - 21.f});
        menuAt(m_mainLayer)->addChild(stop);
    }

    this->loadReplays();
    this->fillList();
    this->fillDetails();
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
    if (shown.empty()) {
        put(content, text(m_macros.empty() ? "No Eclipse replays found" : "No matches", 0.32f, kDim, view.width - 16.f), view.width / 2, height / 2);
    }
    auto* menu = menuAt(content);
    menu->setContentSize({view.width, height});
    for (size_t n = 0; n < shown.size(); ++n) {
        size_t i = shown[n];
        auto const& m = m_macros[i];
        CCSize size{view.width - 4.f, kRowH - 3.f};
        auto* cell = CCNode::create();
        cell->setContentSize(size);
        cell->setAnchorPoint({0.5f, 0.5f});
        auto* back = put(cell, card(size, i == m_selected ? kCardHot : kCard), size.width / 2, size.height / 2);
        put(cell, text(m.fileName, 0.34f, kText, size.width - 16.f), 8.f, size.height - 9.f, {0.f, 0.5f});
        put(cell, text(fmt::format("{} TPS   {} clicks", number(m.tps), m.presses()), 0.5f, kDim, size.width - 16.f, "chatFont.fnt"), 8.f, 8.f, {0.f, 0.5f});
        auto* item = CCMenuItemExt::createSpriteExtra(cell, [this, i](auto) { this->select(i); });
        item->m_scaleMultiplier = 1.f;
        item->setPosition({view.width / 2, height - kRowH * (static_cast<float>(n) + 0.5f)});
        menu->addChild(item);
        m_rows.emplace_back(i, back);
    }
    m_list->scrollToTop();
}

void MainPopup::select(size_t index) {
    m_selected = index;
    for (auto& [i, back] : m_rows) back->setColor(i == index ? kCardHot : kCard);
    this->fillDetails();
}

void MainPopup::fillDetails() {
    m_details->removeAllChildren();
    float w = kMain.width - kListW - 42.f, h = kMain.height - 48.f;
    put(m_details, card({w, h}, kCard), 0.f, 0.f, {0.f, 0.f});
    if (!m_selected) {
        put(m_details, text("Pick a replay to start", 0.4f, kDim), w / 2, h / 2);
        return;
    }
    auto const& m = m_macros[*m_selected];
    auto* level = PlayLayer::get()->m_level;
    put(m_details, text(m.fileName, 0.5f, kText, w - 24.f), 12.f, h - 16.f, {0.f, 0.5f});

    bool same = (m.levelID != 0 && static_cast<int>(m.levelID) == level->m_levelID.value())
        || lower(m.levelName) == lower(std::string(level->m_levelName));
    auto where = m.levelName.empty() ? std::string("Unknown level") : same ? m.levelName : "Made for " + m.levelName;
    put(m_details, text(where, 0.6f, same ? kDim : kWarn, w - 24.f, "chatFont.fnt"), 12.f, h - 31.f, {0.f, 0.5f});

    // TPS comes from the replay file, so there's nothing to set by hand.
    std::array<std::pair<std::string, char const*>, 3> facts{{
        {number(m.tps), "TPS (auto)"}, {std::to_string(m.presses()), "Clicks"}, {fmt::format("{:.0f}s", m.seconds()), "Length"}}};
    float chip = (w - 24.f - 12.f) / 3;
    for (size_t i = 0; i < facts.size(); ++i) {
        float x = 12.f + (chip + 6.f) * static_cast<float>(i);
        put(m_details, card({chip, 32.f}, kBack), x, h - 58.f, {0.f, 0.5f});
        put(m_details, text(facts[i].first, 0.4f, kText, chip - 8.f), x + chip / 2, h - 52.f);
        put(m_details, text(facts[i].second, 0.45f, kDim, chip - 8.f, "chatFont.fnt"), x + chip / 2, h - 66.f);
    }

    auto* menu = menuAt(m_details);
    if (m.inputs.empty()) {
        put(m_details, text("This replay has no inputs", 0.36f, kWarn), w / 2, h / 2 - 20.f);
        return;
    }
    auto scan = Session::loadScan(m, level);
    CCSize third{(w - 24.f - 12.f) / 3, 26.f};
    auto place = [&](CCMenuItemSpriteExtra* b, float x) { b->setPosition({x, 22.f}); menu->addChild(b); };
    if (scan) {
        bucketRows(m_details, *scan, 14.f, h - 86.f, w - 28.f, 11.8f);
        place(pill("Rescan", kQuiet, third, [this] { this->go(Goal::Scan, true); }), 12.f + third.width / 2);
        place(pill("Play", kAccent, third, [this] { this->go(Goal::Play); }), w / 2);
        place(pill("Record", kRed, third, [this] { this->go(Goal::Record); }), w - 12.f - third.width / 2);
    } else {
        put(m_details, text("Not scanned yet", 0.42f, kText), w / 2, h / 2 - 6.f);
        put(m_details, text("Scanning tries every click earlier and later", 0.55f, kDim, w - 24.f, "chatFont.fnt"), w / 2, h / 2 - 24.f);
        put(m_details, text("to see how many frames it could have been on", 0.55f, kDim, w - 24.f, "chatFont.fnt"), w / 2, h / 2 - 36.f);
        CCSize half{(w - 24.f - 6.f) / 2, 26.f};
        place(pill("Scan", kAccent, half, [this] { this->go(Goal::Scan); }), 12.f + half.width / 2);
        place(pill("Scan + Record", kRed, half, [this] { this->go(Goal::Record); }), w - 12.f - half.width / 2);
    }
}

void MainPopup::go(Goal goal, bool rescan) {
    if (goal == Goal::Record && !Recorder::findFfmpeg()) {
        createQuickPopup("Recording", "Recording needs <cy>ffmpeg.exe</c>. Choose it in this mod's settings.", "Cancel", "Settings",
            [](auto, bool settings) { if (settings) openSettingsPopup(Mod::get()); });
        return;
    }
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
    CCSize size{340.f, 150.f};
    if (!Popup::init(size, "square02b_001.png")) return false;
    m_noElasticity = true;
    m_bgSprite->setColor(kBack);
    m_bgSprite->setOpacity(255);
    m_began = std::chrono::steady_clock::now();

    // Hide the level: it jumps back and forth hundreds of times a second while scanning.
    auto* cover = CCLayerColor::create({10, 10, 16, 255});
    this->addChild(cover, -10);

    put(m_mainLayer, text("Scanning " + name, 0.5f, kText, size.width - 60.f), size.width / 2, size.height - 24.f);
    m_status = put(m_mainLayer, text("Playing the macro", 0.65f, kDim, 0.f, "chatFont.fnt"), size.width / 2, size.height - 46.f);
    put(m_mainLayer, card({size.width - 40.f, 10.f}, kQuiet, 0.17f), 20.f, size.height - 66.f, {0.f, 0.5f});
    m_bar = put(m_mainLayer, card({10.f, 10.f}, kAccent, 0.17f), 20.f, size.height - 66.f, {0.f, 0.5f});

    float step = (size.width - 40.f) / static_cast<float>(kBuckets.size());
    for (size_t row = 0; row < kBuckets.size(); ++row) {
        size_t i = kBuckets.size() - 1 - row;
        float x = 20.f + step * (static_cast<float>(row) + 0.5f);
        put(m_mainLayer, card({step - 4.f, 38.f}, kCard, 0.25f), x, 38.f);
        put(m_mainLayer, text(kBuckets[i].label, 0.24f, cc(kBuckets[i].color)), x, 48.f);
        m_counts[i] = put(m_mainLayer, text("0", 0.38f, kText), x, 32.f);
    }
    return true;
}

void ScanPopup::setBar(float progress) {
    m_bar->setContentSize({10.f + (m_size.width - 50.f) * std::clamp(progress, 0.f, 1.f), 10.f});
}

void ScanPopup::playing(float progress) { this->setBar(progress * 0.08f); }

void ScanPopup::measuring(size_t done, size_t total, Scan const& scan) {
    float progress = static_cast<float>(done) / static_cast<float>(total);
    this->setBar(0.08f + 0.92f * progress);
    double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_began).count();
    std::string left;
    if (done >= 8) {
        int s = static_cast<int>(std::ceil(spent / progress * (1.0 - progress)));
        left = s >= 60 ? fmt::format("  -  about {}m {}s left", s / 60, s % 60) : fmt::format("  -  about {}s left", s);
    }
    m_status->setString(fmt::format("Input {} of {}{}", done, total, left).c_str());
    for (size_t i = 0; i < m_counts.size(); ++i) m_counts[i]->setString(std::to_string(scan.counts[i]).c_str());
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
    CCSize size{320.f, 268.f};
    if (!Popup::init(size, "square02b_001.png")) return false;
    m_bgSprite->setColor(kBack);
    m_bgSprite->setOpacity(255);

    int counted = 0;
    for (int c : scan.counts) counted += c;
    put(m_mainLayer, text(macro.fileName, 0.55f, kText, size.width - 70.f), size.width / 2, size.height - 22.f);
    put(m_mainLayer, text(fmt::format("{} timings counted at {} TPS, shown in 240ths of a second", counted, number(macro.tps)),
        0.55f, kDim, size.width - 30.f, "chatFont.fnt"), size.width / 2, size.height - 40.f);
    put(m_mainLayer, card({size.width - 24.f, 148.f}, kCard), size.width / 2, 142.f);
    bucketRows(m_mainLayer, scan, 24.f, 206.f, size.width - 48.f, 16.f);

    if (auto extra = note(scan); !extra.empty())
        put(m_mainLayer, text(extra, 0.5f, kWarn, size.width - 24.f, "chatFont.fnt"), size.width / 2, 57.f);

    auto* menu = menuAt(m_mainLayer);
    CCSize half{(size.width - 30.f) / 2, 30.f};
    auto* play = pill("Play", kAccent, half, [this] { this->go(Goal::Play); });
    play->setPosition({12.f + half.width / 2, 28.f});
    auto* record = pill("Record", kRed, half, [this] { this->go(Goal::Record); });
    record->setPosition({size.width - 12.f - half.width / 2, 28.f});
    menu->addChild(play);
    menu->addChild(record);
    return true;
}

void ResultsPopup::go(Goal goal) {
    if (goal == Goal::Record && !Recorder::findFfmpeg()) {
        createQuickPopup("Recording", "Recording needs <cy>ffmpeg.exe</c>. Choose it in this mod's settings.", "Cancel", "Settings",
            [](auto, bool settings) { if (settings) openSettingsPopup(Mod::get()); });
        return;
    }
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
