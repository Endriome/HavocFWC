#pragma once
#include "macro.hpp"
#include "scan.hpp"

#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ScrollLayer.hpp>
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
private:
    bool init(PauseLayer* pause);
    void loadReplays();
    void buildReplayTab();
    void buildClicksTab();
    void buildOptionsTab();
    void fillList();
    void select(size_t index);
    void fillDetails();
    void fillClicks();
    void exportClicks();
    void go(Goal goal, bool rescan = false);

    PauseLayer* m_pause = nullptr;
    Tab m_tab = Tab::Replay;
    std::array<geode::NineSlice*, 3> m_tabBacks{};
    std::array<cocos2d::CCLabelBMFont*, 3> m_tabNames{};
    cocos2d::CCNode* m_page = nullptr;
    std::vector<Macro> m_macros;   // newest first
    std::optional<size_t> m_selected;
    std::optional<Scan> m_scan;    // saved result for the selected replay
    std::string m_filter;
    geode::ScrollLayer* m_list = nullptr;
    cocos2d::CCNode* m_details = nullptr;
    cocos2d::CCNode* m_table = nullptr;
    std::vector<std::pair<size_t, geode::NineSlice*>> m_rows;
    bool m_hardestFirst = true;
    size_t m_pageNumber = 0;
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
    bool m_leaving = false;
};

} // namespace hfw
