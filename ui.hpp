#pragma once
#include "library.hpp"

#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>

#include <chrono>
#include <optional>

namespace hfw {

cocos2d::CCNode* makeIcon(float size);

// Three tabs: pick and run a replay, look through its clicks, change what's shown.
class MainPopup : public geode::Popup {
public:
    static void open(PauseLayer* pause);
    enum class Tab { Replay, Clicks, Options };
    void showTab(Tab tab);
    void toggleDropdown();
private:
    bool init(PauseLayer* pause);
    void update(float) override;
    bool scrollWheel(float y, float x) override;

    Shelf const& shelf() const { return m_saved ? Library::get().counters() : Library::get().replays(); }
    bool fits(Macro const& macro) const;      // made for the level being played
    void pickFirst();
    void buildReplayTab();
    void buildClicksTab();
    void buildOptionsTab();
    void buildSelector();
    void buildDropdown();
    void fillRows();
    void choose(std::shared_ptr<Entry const> entry);
    void loadScan();
    void fillDetails();
    void fillClicks();
    void exportClicks();
    void saveCounter();
    void go(Goal goal, bool rescan = false);

    PauseLayer* m_pause = nullptr;
    float m_w = 0.f, m_h = 0.f;               // size of a page
    Tab m_tab = Tab::Replay;
    std::array<geode::NineSlice*, 3> m_tabBacks{};
    std::array<cocos2d::CCLabelBMFont*, 3> m_tabNames{};
    cocos2d::CCNode* m_page = nullptr;
    cocos2d::CCNode* m_under = nullptr;       // below the selector: the details or the dropdown
    cocos2d::CCNode* m_rows = nullptr;
    cocos2d::CCNode* m_table = nullptr;
    std::shared_ptr<Entry const> m_selected;
    std::optional<Scan> m_scan;               // result for the selected entry, if there is one
    int m_seen = -1;                          // library version on screen
    bool m_open = false;                      // the dropdown
    bool m_saved = false;                     // it lists .fwc files rather than Eclipse replays
    std::string m_filter;
    size_t m_firstRow = 0;
    bool m_hardestFirst = true;
    size_t m_pageNumber = 0;
};

// Offers to download FFmpeg, then shows how it's going.
class FfmpegPopup : public geode::Popup {
public:
    static void open();
private:
    bool init() override;
    void update(float) override;
    void onClose(cocos2d::CCObject*) override;
    void display(int state);
    cocos2d::CCNode* m_body = nullptr;
    geode::NineSlice* m_bar = nullptr;
    cocos2d::CCLabelBMFont* m_label = nullptr;
    int m_shown = -1;
};

class ScanPopup : public geode::Popup {
public:
    static ScanPopup* create(std::string const& name);
    void playing(float progress);
    void measuring(size_t done, size_t total, Scan const& scan);
    void dismiss();
private:
    bool init(std::string const& name);
    void onClose(cocos2d::CCObject*) override;
    void setProgress(float progress);
    cocos2d::CCLabelBMFont* m_status = nullptr;
    cocos2d::CCLabelBMFont* m_percent = nullptr;
    cocos2d::CCLabelBMFont* m_latest = nullptr;
    cocos2d::CCDrawNode* m_dial = nullptr;
    std::array<cocos2d::CCLabelBMFont*, kBuckets.size()> m_counts{};
    std::array<int, kBuckets.size()> m_last{};
    std::chrono::steady_clock::time_point m_began;
};

class ResultsPopup : public geode::Popup {
public:
    static ResultsPopup* create(Macro const& macro, Scan const& scan);
private:
    bool init(Macro const& macro, Scan const& scan);
    void onClose(cocos2d::CCObject*) override;
    void go(Goal goal);
    Counter m_counter;
    bool m_leaving = false;
};

} // namespace hfw
