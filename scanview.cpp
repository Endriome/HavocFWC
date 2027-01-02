#include "scanview.hpp"

#include <algorithm>
#include <utility>
#include <vector>

using namespace geode::prelude;

namespace hfw {

ScanView* ScanView::create() {
    auto* v = new ScanView();
    if (v->init()) { v->autorelease(); return v; }
    delete v;
    return nullptr;
}

bool ScanView::init() {
    if (!CCNode::init()) return false;
    m_marks = CCDrawNode::create();
    m_marks->m_bUseArea = false;
    this->addChild(m_marks, 1);
    return true;
}

void ScanView::look(CCAffineTransform const& world) {
    m_world = world;
    m_fresh = true;
    m_marks->clear();
}

void ScanView::mark(CCPoint position, bool survived) {
    auto at = CCPointApplyAffineTransform(position, m_world);
    m_marks->drawDot(at, 2.6f, {0.f, 0.f, 0.f, 0.7f});
    m_marks->drawDot(at, 1.8f, survived ? ccColor4F{0.35f, 1.f, 0.5f, 1.f} : ccColor4F{1.f, 0.25f, 0.3f, 1.f});
}

void ScanView::visit() {
    if (std::exchange(m_fresh, false)) {
        // The level has just been drawn and nothing else has yet, so copy it straight off the screen.
        GLint view[4] = {};
        glGetIntegerv(GL_VIEWPORT, view);
        if (view[2] <= 0 || view[3] <= 0) return;
        if (!m_texture || m_wide != view[2] || m_high != view[3]) {
            m_wide = view[2];
            m_high = view[3];
            std::vector<uint8_t> blank(static_cast<size_t>(m_wide) * static_cast<size_t>(m_high) * 4);
            auto* texture = new CCTexture2D();
            texture->initWithData(blank.data(), kCCTexture2DPixelFormat_RGBA8888, static_cast<unsigned int>(m_wide), static_cast<unsigned int>(m_high),
                {static_cast<float>(m_wide), static_cast<float>(m_high)});
            m_texture = texture;
            texture->release(); // the Ref holds it
            if (m_picture) m_picture->removeFromParent();
            m_picture = CCSprite::createWithTexture(m_texture);
            auto win = CCDirector::get()->getWinSize();
            m_picture->setPosition({win.width / 2, win.height / 2});
            m_picture->setScaleX(win.width / m_picture->getContentSize().width);
            m_picture->setScaleY(win.height / m_picture->getContentSize().height);
            m_picture->setFlipY(true); // the screen's rows start at the bottom
            m_picture->setBlendFunc({GL_ONE, GL_ZERO});
            this->addChild(m_picture, 0);
        }
        ccGLBindTexture2D(m_texture->getName());
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, view[0], view[1], m_wide, m_high);
        return;
    }
    CCNode::visit();
}

} // namespace hfw
