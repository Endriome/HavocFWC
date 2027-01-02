#pragma once
// Shows the level while it's being counted. The scanner jumps around hundreds of times a second, so
// this keeps the last picture worth looking at and marks on it where each try clicked.
#include <Geode/Geode.hpp>

namespace hfw {

class ScanView : public cocos2d::CCNode {
public:
    static ScanView* create();
    // The level is about to be drawn: keep that picture. `world` takes level positions to the screen.
    void look(cocos2d::CCAffineTransform const& world);
    void mark(cocos2d::CCPoint position, bool survived);
    void visit() override;
private:
    bool init() override;
    geode::Ref<cocos2d::CCTexture2D> m_texture;
    cocos2d::CCSprite* m_picture = nullptr;
    cocos2d::CCDrawNode* m_marks = nullptr;
    cocos2d::CCAffineTransform m_world{1, 0, 0, 1, 0, 0};
    bool m_fresh = false;
    int m_wide = 0, m_high = 0;
};

} // namespace hfw
