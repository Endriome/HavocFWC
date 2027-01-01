#pragma once
#include "window.hpp"

#include <Geode/Geode.hpp>
#include <array>

namespace hfw {

inline cocos2d::ccColor3B cc(RGB c) { return {c.r, c.g, c.b}; }

std::string hertzText(double hertz);     // "120 Hz", "26.7 Hz"
std::string millisText(double seconds);  // "8.33 ms"
std::string secondsText(double seconds); // "0.0083 s"

// What's on screen during a replay. Ranges follow NaN GD's layout down the left; the click card
// sits top right and the running precision bottom left.
class Hud : public cocos2d::CCNode {
public:
    static Hud* create();
    void show(std::array<int, kBuckets.size()> const& counts);
    void click(Window const& window, int number);
    void reset();
private:
    bool init() override;
    void buildCard(float scale);
    std::array<cocos2d::CCLabelBMFont*, kBuckets.size()> m_values{};
    cocos2d::CCNode* m_card = nullptr;
    geode::NineSlice* m_stripe = nullptr;
    cocos2d::CCLabelBMFont* m_window = nullptr;
    cocos2d::CCLabelBMFont* m_unit = nullptr;
    cocos2d::CCLabelBMFont* m_title = nullptr;
    cocos2d::CCLabelBMFont* m_hertz = nullptr;
    cocos2d::CCLabelBMFont* m_time = nullptr;
    cocos2d::CCLabelBMFont* m_gain = nullptr;
    cocos2d::CCLabelBMFont* m_precision = nullptr;
    cocos2d::CCLabelBMFont* m_difficulty = nullptr;
    float m_cardScale = 1.f;
};

// An outlined ring at `position` with the window's width just to its left, `line` lines down.
cocos2d::CCNode* makeMarker(cocos2d::CCPoint position, Window const& window, int line = 0);
// The marker's ring on its own, centred on the node. `radius` is to the middle of the band.
cocos2d::CCNode* makeRing(float radius, RGB color, GLubyte opacity = 255);
inline constexpr float kRingImage = 2.8f; // width of the ring images, in radii

} // namespace hfw
