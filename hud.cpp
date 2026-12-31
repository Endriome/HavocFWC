#include "hud.hpp"

using namespace geode::prelude;

namespace hfw {

Hud* Hud::create() {
    auto* ret = new Hud();
    if (ret->init()) { ret->autorelease(); return ret; }
    delete ret;
    return nullptr;
}

bool Hud::init() {
    if (!CCNode::init()) return false;
    this->setID("hud"_spr);
    auto win = CCDirector::get()->getWinSize();
    auto scale = static_cast<float>(Mod::get()->getSettingValue<double>("counter-scale"));
    constexpr float kRow = 21.8f, kText = 0.5f, kLeft = 5.5f;

    std::array<CCLabelBMFont*, kBuckets.size()> names{};
    float widest = 0.f;
    for (size_t i = 0; i < kBuckets.size(); ++i) {
        float y = win.height - (11.f + kRow * static_cast<float>(kBuckets.size() - 1 - i)) * scale;
        for (bool value : {false, true}) {
            auto* label = CCLabelBMFont::create(value ? "0" : fmt::format("{}:", kBuckets[i].label).c_str(), "bigFont.fnt");
            label->setScale(kText * scale);
            label->setColor(cc(kBuckets[i].color));
            label->setAnchorPoint({0.f, 0.5f});
            label->setPosition({kLeft * scale, y});
            this->addChild(label);
            (value ? m_values : names)[i] = label;
        }
        widest = std::max(widest, names[i]->getScaledContentSize().width);
    }
    for (auto* v : m_values) v->setPositionX(kLeft * scale + widest + 9.f * scale);

    if (Mod::get()->getSettingValue<bool>("show-name")) {
        auto* name = CCLabelBMFont::create("Havoc Counter", "bigFont.fnt");
        name->setScale(0.3f);
        name->setOpacity(90);
        name->setPosition({win.width / 2, win.height - 23.f});
        this->addChild(name);
    }
    return true;
}

void Hud::show(std::array<int, kBuckets.size()> const& counts) {
    for (size_t i = 0; i < counts.size(); ++i) m_values[i]->setString(std::to_string(counts[i]).c_str());
}

void drawRing(CCDrawNode* node, CCPoint center, float radius, float thickness, RGB color) {
    // Built from quads so the outline sits evenly on both sides of the ring.
    auto band = [&](float inner, float outer, ccColor4F fill) {
        constexpr int kSegments = 56;
        for (int i = 0; i < kSegments; ++i) {
            float a = static_cast<float>(i) * 2.f * static_cast<float>(M_PI) / kSegments;
            float b = static_cast<float>(i + 1) * 2.f * static_cast<float>(M_PI) / kSegments;
            CCPoint quad[4] = {
                center + ccp(std::cos(a) * inner, std::sin(a) * inner), center + ccp(std::cos(a) * outer, std::sin(a) * outer),
                center + ccp(std::cos(b) * outer, std::sin(b) * outer), center + ccp(std::cos(b) * inner, std::sin(b) * inner),
            };
            node->drawPolygon(quad, 4, fill, 0.f, fill);
        }
    };
    constexpr float kOutline = 1.1f;
    band(radius - thickness / 2 - kOutline, radius + thickness / 2 + kOutline, {0.f, 0.f, 0.f, 1.f});
    band(radius - thickness / 2, radius + thickness / 2, {color.r / 255.f, color.g / 255.f, color.b / 255.f, 1.f});
}

CCNode* makeMarker(CCPoint position, double frames) {
    auto color = markerColor(frames);
    auto scale = static_cast<float>(Mod::get()->getSettingValue<double>("marker-scale"));
    constexpr float kRadius = 8.6f, kThickness = 2.6f;

    auto* marker = CCNode::create();
    marker->setPosition(position);
    marker->setScale(scale);

    auto* ring = CCDrawNode::create();
    ring->m_bUseArea = false;
    drawRing(ring, {0.f, 0.f}, kRadius, kThickness, color);
    marker->addChild(ring);

    auto* label = CCLabelBMFont::create(windowText(frames).c_str(), "bigFont.fnt");
    label->setScale(0.33f);
    label->setColor(cc(color));
    label->setAnchorPoint({1.f, 0.5f});
    label->setPosition({-(kRadius + kThickness / 2 + 2.6f), 0.f});
    marker->addChild(label);

    marker->runAction(CCSequence::create(CCDelayTime::create(6.f), CCRemoveSelf::create(), nullptr));
    return marker;
}

} // namespace hfw
