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

// Pick an Eclipse replay, see what's in it, then scan, play or record it.
class MainPopup : public geode::Popup {
public:
    static void open(PauseLayer* pause);
private:
    bool init(PauseLayer* pause);
    void loadReplays();
    void fillList();
    void select(size_t index);
    void fillDetails();
    void go(Goal goal, bool rescan = false);

    PauseLayer* m_pause = nullptr;
    std::vector<Macro> m_macros;   // newest first
    std::optional<size_t> m_selected;
    std::string m_filter;
    geode::ScrollLayer* m_list = nullptr;
    cocos2d::CCNode* m_details = nullptr;
    std::vector<std::pair<size_t, geode::NineSlice*>> m_rows;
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
    void setBar(float progress);
    cocos2d::CCLabelBMFont* m_status = nullptr;
    geode::NineSlice* m_bar = nullptr;
    std::array<cocos2d::CCLabelBMFont*, kBuckets.size()> m_counts{};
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
