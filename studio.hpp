#pragma once
// The video editor: what's being edited and its background work, and the screen on top of it.
#include "edit.hpp"
#include "process.hpp"

#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>

#include <atomic>
#include <functional>
#include <memory>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>

namespace hfw {

inline constexpr int kPreviewW = 480, kPreviewH = 270, kPreviewFps = 30;

class Studio {
public:
    static Studio& get();

    Project project;
    int version = 0;                  // goes up when the project changes behind the screen's back
    void commit();                    // after a change: remembers it for undo, and saves
    bool undo();
    void clear();
    void addVideo(std::filesystem::path const& path);
    void addSound(std::filesystem::path const& path, std::string const& name, double at);

    void want(double time);           // asks for the picture at that time
    bool takePicture(std::vector<uint8_t>& out); // true if there's a new one

    void play(double from);
    void stop();
    bool playing() const { return m_player != nullptr; }
    bool preparing() const { return m_player && !m_channel; }
    double time();                    // where playback is
    void update();                    // once per frame while the screen is open

    enum class State { Idle, Working, Done, Failed };
    void exportVideo(std::vector<TitleImage> images);
    void cancelExport();
    State state() const { return m_state; }
    float progress() const { return m_progress; }
    std::filesystem::path const& output() const { return m_output; }
    void forgetExport() { if (m_state != State::Working) m_state = State::Idle; }

private:
    struct Player;
    Studio();
    void probe(std::filesystem::path const& path, std::function<void(MediaInfo const&)> then);
    void touch() { ++version; }

    std::string m_last;               // the project as last committed
    std::vector<std::string> m_undo;

    std::mutex m_lock;                // guards the picture request and its answer
    std::optional<std::pair<Clip, double>> m_wanted;
    bool m_looking = false;
    std::vector<uint8_t> m_picture;
    bool m_fresh = false;

    std::shared_ptr<Player> m_player;
    FMOD::Sound* m_sound = nullptr;
    FMOD::Channel* m_channel = nullptr;
    double m_from = 0.0;

    std::atomic<State> m_state = State::Idle;
    std::atomic<float> m_progress = 0.f;
    std::shared_ptr<Process> m_export;
    bool m_cancelled = false;
    std::filesystem::path m_output;
};

class StudioPopup : public geode::Popup {
public:
    static void open();
    enum class Kind { None, Clip, Title, Sound };
    void select(Kind kind, size_t index);
private:
    enum class Drag { None, Seek, Move, Start, End, Place };
    struct Block { Kind kind; size_t index; cocos2d::CCRect box; };

    bool init() override;
    void onClose(cocos2d::CCObject*) override;
    void update(float) override;
    bool scrollWheel(float y, float x) override;
    void keyDown(cocos2d::enumKeyCodes key, double p1) override;
    bool ccTouchBegan(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
    void ccTouchMoved(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
    void ccTouchEnded(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;

    void changed();                   // after every edit
    void seek(double time);
    void fillTools();
    void fillInspector();
    void fillTimeline();
    void fillTitles();
    void moveHead();
    void fitTimeline();
    void addText();
    void addMedia(bool video);
    void remove();
    void startExport();
    float timeToX(double t) const { return m_area.origin.x + static_cast<float>((t - m_left) * m_scale); }
    double xToTime(float x) const { return std::max(0.0, m_left + (x - m_area.origin.x) / m_scale); }
    double snap(double time) const;

    cocos2d::CCNode* m_body = nullptr;
    cocos2d::CCNode* m_tools = nullptr;
    cocos2d::CCNode* m_inspector = nullptr;
    cocos2d::CCNode* m_tracks = nullptr;
    cocos2d::CCNode* m_titles = nullptr;
    cocos2d::CCNode* m_head = nullptr;
    cocos2d::CCLabelBMFont* m_clock = nullptr;
    cocos2d::CCLabelBMFont* m_status = nullptr;
    cocos2d::CCSprite* m_screen = nullptr;
    geode::Ref<cocos2d::CCTexture2D> m_texture;
    cocos2d::CCRect m_view, m_side, m_area;   // preview, inspector, timeline
    std::vector<Block> m_blocks;
    std::vector<uint8_t> m_pixels;

    Kind m_kind = Kind::None;
    size_t m_index = 0;
    double m_time = 0.0;
    double m_left = 0.0;                      // time at the timeline's left edge
    double m_scale = 20.0;                    // points per second
    bool m_wasPlaying = false;
    bool m_musicWasOn = false;
    int m_seen = -1;

    Drag m_drag = Drag::None;
    cocos2d::CCPoint m_grab;
    Project m_before;                         // as it was when the drag began
};

// Pick something from a list, or browse for it.
class ListPopup : public geode::Popup {
public:
    struct Row { std::string name, about; std::function<void()> pick; };
    static void open(std::string const& title, std::string const& empty, std::vector<Row> rows, std::function<void()> browse, std::filesystem::path folder);
private:
    bool init(std::string const& title, std::string const& empty, std::vector<Row> rows, std::function<void()> browse, std::filesystem::path folder);
    void fill();
    std::string m_empty;
    std::vector<Row> m_rows;
    cocos2d::CCNode* m_list = nullptr;
    size_t m_page = 0;
};

class ExportPopup : public geode::Popup {
public:
    static void open();
private:
    bool init() override;
    void update(float) override;
    void display();
    cocos2d::CCNode* m_body = nullptr;
    geode::NineSlice* m_bar = nullptr;
    cocos2d::CCLabelBMFont* m_label = nullptr;
    int m_shown = -1;
};

} // namespace hfw
