#include "hud.hpp"

#include <Geode/binding/FMODAudioEngine.hpp>

using namespace geode::prelude;

namespace hfw {

std::string hertzText(double hertz) {
    return std::abs(hertz - std::round(hertz)) < 0.05 ? fmt::format("{:.0f} Hz", hertz) : fmt::format("{:.1f} Hz", hertz);
}
std::string millisText(double seconds) { return fmt::format("{:.2f} ms", seconds * 1000.0); }
std::string secondsText(double seconds) { return fmt::format("{:.4f} s", seconds); }

static CCLabelBMFont* label(CCNode* parent, char const* str, float scale, CCPoint at, CCPoint anchor, ccColor3B color = {255, 255, 255}) {
    auto* l = CCLabelBMFont::create(str, "bigFont.fnt");
    l->setScale(scale);
    l->setAnchorPoint(anchor);
    l->setPosition(at);
    l->setColor(color);
    parent->addChild(l, 1);
    return l;
}

Hud* Hud::create() {
    auto* ret = new Hud();
    if (ret->init()) { ret->autorelease(); return ret; }
    delete ret;
    return nullptr;
}

bool Hud::init() {
    if (!CCNode::init()) return false;
    this->setID("hud"_spr);
    auto* mod = Mod::get();
    auto win = CCDirector::get()->getWinSize();
    auto scale = static_cast<float>(mod->getSettingValue<double>("counter-scale"));
    constexpr float kRow = 21.8f, kText = 0.5f, kLeft = 5.5f;

    if (mod->getSettingValue<bool>("show-counter")) {
        float widest = 0.f;
        for (size_t i = 0; i < kBuckets.size(); ++i) {
            float y = win.height - (11.f + kRow * static_cast<float>(kBuckets.size() - 1 - i)) * scale;
            auto* name = label(this, fmt::format("{}:", kBuckets[i].label).c_str(), kText * scale, {kLeft * scale, y}, {0.f, 0.5f}, cc(kBuckets[i].color));
            m_values[i] = label(this, "0", kText * scale, {0.f, y}, {0.f, 0.5f}, cc(kBuckets[i].color));
            widest = std::max(widest, name->getScaledContentSize().width);
        }
        for (auto* v : m_values) v->setPositionX((kLeft + 9.f) * scale + widest);
    }
    if (mod->getSettingValue<bool>("show-precision")) {
        // NaN GD's pair: how much of the difficulty is behind you, and the precision it has taken.
        m_difficulty = label(this, "0.00%", kText * scale, {kLeft * scale, 32.8f * scale}, {0.f, 0.5f});
        m_precision = label(this, "0.00", kText * scale, {kLeft * scale, 11.f * scale}, {0.f, 0.5f});
    }
    if (mod->getSettingValue<bool>("show-card")) this->buildCard(scale);
    if (mod->getSettingValue<bool>("show-name"))
        label(this, "Havoc Counter", 0.3f, {win.width / 2, win.height - 23.f}, {0.5f, 0.5f})->setOpacity(90);
    return true;
}

void Hud::buildCard(float scale) {
    auto win = CCDirector::get()->getWinSize();
    constexpr CCSize kSize{176.f, 66.f};
    m_cardScale = scale;
    m_card = CCNode::create();
    m_card->setContentSize(kSize);
    m_card->setAnchorPoint({1.f, 1.f});
    m_card->setPosition({win.width - 5.f, win.height - 5.f});
    m_card->setScale(scale);
    m_card->setVisible(false);
    this->addChild(m_card);

    auto* back = NineSlice::create("square02b_001.png");
    back->setScaleMultiplier(0.35f);
    back->setContentSize(kSize);
    back->setColor({8, 8, 14});
    back->setOpacity(165);
    back->setPosition(kSize / 2);
    m_card->addChild(back);
    m_stripe = NineSlice::create("square02b_001.png");
    m_stripe->setScaleMultiplier(0.06f);
    m_stripe->setContentSize({3.5f, kSize.height - 14.f});
    m_stripe->setPosition({7.f, kSize.height / 2});
    m_card->addChild(m_stripe);

    m_window = label(m_card, "0", 0.9f, {34.f, 38.f}, {0.5f, 0.5f});
    m_unit = label(m_card, "frames", 0.26f, {34.f, 16.f}, {0.5f, 0.5f});
    m_title = label(m_card, "Click 1", 0.28f, {60.f, 56.f}, {0.f, 0.5f}, {150, 156, 190});
    m_hertz = label(m_card, "", 0.34f, {60.f, 42.5f}, {0.f, 0.5f});
    m_time = label(m_card, "", 0.28f, {60.f, 28.5f}, {0.f, 0.5f}, {226, 229, 246});
    m_gain = label(m_card, "", 0.28f, {60.f, 14.f}, {0.f, 0.5f}, {150, 255, 190});
}

void Hud::show(std::array<int, kBuckets.size()> const& counts) {
    for (size_t i = 0; i < counts.size(); ++i)
        if (m_values[i]) m_values[i]->setString(std::to_string(counts[i]).c_str());
}

void Hud::click(Window const& w, int number) {
    auto color = cc(markerColor(w.frames));
    auto text = windowText(w.frames);
    if (m_card) {
        m_card->setVisible(true);
        m_stripe->setColor(color);
        m_window->setString(text.c_str());
        m_window->setColor(color);
        m_window->limitLabelWidth(40.f, 0.9f, 0.1f);
        m_unit->setString(text == "1" ? "frame" : "frames");
        m_unit->setColor(color);
        m_title->setString(fmt::format("{} {}", w.down ? "Click" : "Release", number).c_str());
        auto fit = [](CCLabelBMFont* l, std::string const& s, float scale) {
            l->setString(s.c_str());
            l->limitLabelWidth(110.f, scale, 0.1f);
        };
        fit(m_hertz, hertzText(w.hertz()) + " frame perfect", 0.34f);
        m_hertz->setColor(color);
        fit(m_time, millisText(w.seconds()) + " / " + secondsText(w.seconds()), 0.28f);
        fit(m_gain, fmt::format("+{:.2f} precision", w.gain), 0.28f);
        m_card->stopAllActions();
        m_card->setScale(m_cardScale * 1.09f);
        m_card->runAction(CCEaseExponentialOut::create(CCScaleTo::create(0.25f, m_cardScale)));
    }
    if (m_precision) {
        m_precision->setString(fmt::format("{:.2f}", w.precision).c_str());
        m_difficulty->setString(fmt::format("{:.2f}%", w.difficulty).c_str());
    }
    if (int row = bucketFor(w.frames); row >= 0 && m_values[static_cast<size_t>(row)]) {
        auto* value = m_values[static_cast<size_t>(row)];
        float rest = 0.5f * m_cardScale;
        if (!m_card) rest = 0.5f * static_cast<float>(Mod::get()->getSettingValue<double>("counter-scale"));
        value->stopAllActions();
        value->setScale(rest * 1.3f);
        value->runAction(CCEaseExponentialOut::create(CCScaleTo::create(0.25f, rest)));
    }
    if (Mod::get()->getSettingValue<bool>("click-sound")) {
        float pitch = 0.62f + 0.11f * static_cast<float>(std::max(0, bucketFor(w.frames)));
        FMODAudioEngine::sharedEngine()->playEffect("hfw-click.wav"_spr, pitch, 0.f, 0.7f);
    }
}

void Hud::reset() {
    if (m_card) m_card->setVisible(false);
    if (m_precision) {
        m_precision->setString("0.00");
        m_difficulty->setString("0.00%");
    }
}

void drawRing(CCDrawNode* node, CCPoint center, float radius, float thickness, RGB color, float alpha) {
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
    band(radius - thickness / 2 - kOutline, radius + thickness / 2 + kOutline, {0.f, 0.f, 0.f, alpha});
    band(radius - thickness / 2, radius + thickness / 2, {color.r / 255.f * alpha, color.g / 255.f * alpha, color.b / 255.f * alpha, alpha});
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
