#pragma once
#include "buckets.hpp"
#include <Geode/Geode.hpp>
#include <array>

namespace hfw {

inline cocos2d::ccColor3B cc(RGB c) { return {c.r, c.g, c.b}; }

// NaN GD's layout: one row per range down the top left, widest at the top.
class Hud : public cocos2d::CCNode {
public:
    static Hud* create();
    void show(std::array<int, kBuckets.size()> const& counts);
private:
    bool init() override;
    std::array<cocos2d::CCLabelBMFont*, kBuckets.size()> m_values{};
};

// An outlined ring at `position` with the window's width just to its left.
cocos2d::CCNode* makeMarker(cocos2d::CCPoint position, double frames);
void drawRing(cocos2d::CCDrawNode* node, cocos2d::CCPoint center, float radius, float thickness, RGB color);

} // namespace hfw
