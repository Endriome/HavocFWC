#pragma once
// The look every screen of the mod is built from.
#include "hud.hpp"

#include <Geode/Geode.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>

namespace hfw {

using namespace geode::prelude;

inline constexpr ccColor3B kBack{14, 14, 24}, kDeep{9, 9, 16}, kCard{27, 28, 44}, kCardHot{58, 48, 110}, kLine{50, 53, 80};
inline constexpr ccColor3B kAccent{118, 86, 255}, kRed{235, 62, 96}, kGreen{44, 178, 120};
inline constexpr ccColor3B kText{240, 241, 252}, kDim{152, 157, 194}, kWarn{255, 196, 92};

// ---------------------------------------------------------------- building blocks

inline NineSlice* card(CCSize size, ccColor3B color, float corner = 0.35f, GLubyte opacity = 255) {
    auto* s = NineSlice::create("square02b_001.png");
    s->setScaleMultiplier(corner);
    s->setContentSize(size);
    s->setColor(color);
    s->setOpacity(opacity);
    return s;
}

inline CCLabelBMFont* text(std::string const& str, float scale, ccColor3B color, float maxWidth = 0.f, char const* font = "bigFont.fnt") {
    auto* l = CCLabelBMFont::create(str.c_str(), font);
    l->setScale(scale);
    l->setColor(color);
    if (maxWidth > 0.f) l->limitLabelWidth(maxWidth, scale, 0.05f);
    return l;
}
inline CCLabelBMFont* note(std::string const& str, float scale, ccColor3B color, float maxWidth = 0.f) {
    return text(str, scale, color, maxWidth, "chatFont.fnt");
}

template <class T>
T* put(CCNode* parent, T* node, float x, float y, CCPoint anchor = {0.5f, 0.5f}) {
    node->setAnchorPoint(anchor);
    node->setPosition({x, y});
    parent->addChild(node);
    return node;
}
inline constexpr CCPoint kLeft{0.f, 0.5f}, kRight{1.f, 0.5f}, kCorner{0.f, 0.f};

inline CCMenu* menuAt(CCNode* parent) {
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

inline CCNode* face(CCSize size) {
    auto* f = CCNode::create();
    f->setContentSize(size);
    f->setAnchorPoint({0.5f, 0.5f});
    return f;
}

inline CCNode* pill(char const* label, ccColor3B color, CCSize size) {
    auto* f = face(size);
    // A darker lip underneath makes it read as something to press.
    ccColor3B lip{static_cast<GLubyte>(color.r * 0.55f), static_cast<GLubyte>(color.g * 0.55f), static_cast<GLubyte>(color.b * 0.55f)};
    put(f, card(size, lip, 0.3f), size.width / 2, size.height / 2);
    put(f, card({size.width, size.height - 3.f}, color, 0.3f), size.width / 2, size.height / 2 + 1.5f);
    put(f, text(label, 0.42f, {255, 255, 255}, size.width - std::min(14.f, size.width * 0.35f)), size.width / 2, size.height / 2 + 2.f);
    return f;
}

// Entrances: bars grow from their left edge, everything else rises a little into place.
inline void grow(CCNode* node, float delay) {
    node->setScaleX(0.f);
    node->runAction(CCSequence::create(CCDelayTime::create(delay), CCEaseExponentialOut::create(CCScaleTo::create(0.6f, 1.f)), nullptr));
}
inline void rise(CCNode* node, float delay) {
    auto rest = node->getPosition();
    node->setPosition({rest.x, rest.y - 7.f});
    node->runAction(CCSequence::create(CCDelayTime::create(delay), CCEaseExponentialOut::create(CCMoveTo::create(0.45f, rest)), nullptr));
}

// Faint counter rings drifting up behind everything.
inline void ringField(CCNode* parent, CCSize size) {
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
inline void dress(NineSlice* back, CCNode* layer, CCSize size) {
    back->setColor(kBack);
    back->setOpacity(255);
    ringField(layer, size);
}

inline std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
inline std::string number(double v) { return v == std::floor(v) ? fmt::format("{:.0f}", v) : fmt::format("{:.2f}", v); }

// A labelled value with buttons to step it down and up.
inline void stepper(CCNode* parent, CCMenu* menu, float x, float y, float width, char const* name, std::string const& value, std::function<void(int)> const& step) {
    put(parent, note(name, 0.52f, kDim, width - 96.f), x, y, kLeft);
    put(parent, text(value, 0.3f, kText, 46.f), x + width - 45.f, y + 0.5f);
    button(pill("<", kLine, {19.f, 16.f}), x + width - 80.f, y, menu, [step] { step(-1); });
    button(pill(">", kLine, {19.f, 16.f}), x + width - 10.f, y, menu, [step] { step(1); });
}

// A switch. `set` is told the new state.
inline CCNode* toggle(CCSize size, std::string const& name, std::string const& about, bool on, std::shared_ptr<bool>& state, CCNode*& track, CCNode*& knob) {
    auto* f = face(size);
    bool tall = size.height > 30.f;
    put(f, card(size, kCard, 0.35f, 230), size.width / 2, size.height / 2);
    put(f, text(name, 0.37f, kText, size.width - 66.f), 12.f, tall ? size.height * 0.64f : size.height / 2 + 0.5f, kLeft);
    if (tall) put(f, note(about, 0.5f, kDim, size.width - 66.f), 12.f, size.height * 0.3f, kLeft);
    track = put(f, card({34.f, 17.f}, on ? kAccent : kLine, 0.24f), size.width - 28.f, size.height / 2);
    knob = put(f, card({12.f, 12.f}, {255, 255, 255}, 0.17f), size.width - 28.f + (on ? 8.5f : -8.5f), size.height / 2);
    state = std::make_shared<bool>(on);
    return f;
}
inline void toggleButton(CCMenu* menu, float x, float y, CCSize size, std::string const& name, std::string const& about, bool on, std::function<void(bool)> set) {
    std::shared_ptr<bool> state;
    CCNode *track = nullptr, *knob = nullptr;
    auto* f = toggle(size, name, about, on, state, track, knob);
    button(f, x, y, menu, [state, track, knob, set = std::move(set), at = size.width - 28.f] {
        bool now = *state = !*state;
        static_cast<NineSlice*>(track)->setColor(now ? kAccent : kLine);
        knob->stopAllActions();
        knob->runAction(CCEaseExponentialOut::create(CCMoveTo::create(0.25f, {at + (now ? 8.5f : -8.5f), knob->getPositionY()})));
        set(now);
    }, 1.02f);
}

} // namespace hfw
