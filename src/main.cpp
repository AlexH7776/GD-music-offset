// Music Offset — shifts level music by a user-set number of milliseconds so
// Bluetooth headphone latency doesn't throw off the sync.
//
// How it works: every time Geometry Dash seeks the level song (level start,
// restart, start pos, practice checkpoint), we add the offset to the position
// it asks for. A positive offset makes the song run ahead of the gameplay by
// that much, which cancels out audio that reaches your ears late.

#include <Geode/Geode.hpp>
#include <Geode/modify/FMODAudioEngine.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/ui/BasedButtonSprite.hpp>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <string>

using namespace geode::prelude;

namespace {
    constexpr int kMinOffset = -2000;
    constexpr int kMaxOffset = 2000;
    constexpr int kMainSong = 0; // GD's main level song lives on music channel 0

    // >0 while we are inside one of our own calls, so we never add the offset twice
    int s_hookDepth = 0;
    // Counts seeks of the main song that we offset; lets PlayLayer notice when
    // GD started the song without a seek we could catch.
    unsigned s_mainSeekCount = 0;

    struct DepthGuard {
        DepthGuard() { ++s_hookDepth; }
        ~DepthGuard() { --s_hookDepth; }
    };

    int getOffset() {
        auto v = Mod::get()->getSettingValue<int64_t>("offset-ms");
        return static_cast<int>(std::clamp<int64_t>(v, kMinOffset, kMaxOffset));
    }

    bool offsetApplies() {
        if (!Mod::get()->getSettingValue<bool>("enabled")) return false;
        if (PlayLayer::get()) return true;
        if (LevelEditorLayer::get()) return Mod::get()->getSettingValue<bool>("apply-in-editor");
        return false;
    }

    unsigned int withOffset(long long ms, int offset) {
        return static_cast<unsigned int>(std::max<long long>(ms + offset, 0));
    }

    // Seek without our hook adding the offset again.
    void rawSeek(unsigned int ms, int musicID) {
        DepthGuard guard;
        FMODAudioEngine::get()->setMusicTimeMS(ms, true, musicID);
    }

    // Move the currently playing (or paused) level song by `delta` ms.
    // Used when you change the offset mid-level so it takes effect right away.
    void shiftMainSong(int delta) {
        if (delta == 0 || !offsetApplies()) return;
        auto engine = FMODAudioEngine::get();
        long long cur = engine->getMusicTimeMS(kMainSong);
        if (cur <= 0) return; // song hasn't started yet; the next start uses the new value
        rawSeek(withOffset(cur, delta), kMainSong);
    }

    void setOffset(int value) {
        value = std::clamp(value, kMinOffset, kMaxOffset);
        int old = getOffset();
        if (value == old) return;
        Mod::get()->setSettingValue<int64_t>("offset-ms", value);
        shiftMainSong(value - old);
    }

    std::string formatOffset(int v) {
        return fmt::format("{}{} ms", v > 0 ? "+" : "", v);
    }
}

// ---------------------------------------------------------------------------
// Audio hooks
// ---------------------------------------------------------------------------

class $modify(MOAudioEngine, FMODAudioEngine) {
    void setMusicTimeMS(unsigned int time, bool dontWait, int musicID) {
        int offset = getOffset();
        if (s_hookDepth > 0 || offset == 0 || !offsetApplies()) {
            return FMODAudioEngine::setMusicTimeMS(time, dontWait, musicID);
        }

        unsigned int target = withOffset(time, offset);
        if (musicID == kMainSong) ++s_mainSeekCount;

        // If GD asks for a spot the song is already at (offset included), skip
        // the re-seek so a repeated resync can never cause stutter.
        if (dontWait && this->isMusicPlaying(musicID)) {
            long long cur = this->getMusicTimeMS(musicID);
            if (std::llabs(cur - static_cast<long long>(target)) <= 15) return;
        }

        DepthGuard guard;
        FMODAudioEngine::setMusicTimeMS(target, dontWait, musicID);
    }

    void loadAndPlayMusic(gd::string path, unsigned int time, int musicID) {
        int offset = getOffset();
        if (s_hookDepth > 0 || offset == 0 || !offsetApplies()) {
            return FMODAudioEngine::loadAndPlayMusic(path, time, musicID);
        }
        if (musicID == kMainSong) ++s_mainSeekCount;

        DepthGuard guard;
        FMODAudioEngine::loadAndPlayMusic(path, withOffset(time, offset), musicID);
    }
};

class $modify(MOPlayLayer, PlayLayer) {
    struct Fields {
        unsigned seenSeekCount = 0;
    };

    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        m_fields->seenSeekCount = s_mainSeekCount;
        return PlayLayer::init(level, useReplay, dontCreateObjects);
    }

    void startMusic() {
        PlayLayer::startMusic();

        int offset = getOffset();
        if (offset != 0 && offsetApplies() && s_mainSeekCount == m_fields->seenSeekCount) {
            // GD started the song without going through a seek we could offset
            // (e.g. plain start from 0:00), so nudge it ourselves.
            long long cur = FMODAudioEngine::get()->getMusicTimeMS(kMainSong);
            rawSeek(withOffset(cur, offset), kMainSong);
        }
        m_fields->seenSeekCount = s_mainSeekCount;
    }
};

// ---------------------------------------------------------------------------
// Pause menu popup
// ---------------------------------------------------------------------------

class MusicOffsetPopup : public Popup {
protected:
    CCLabelBMFont* m_valueLabel = nullptr;
    TextInput* m_input = nullptr;

    bool initPopup() {
        if (!Popup::init(340.f, 220.f)) return false;
        this->setTitle("Music Offset");

        m_valueLabel = CCLabelBMFont::create("", "bigFont.fnt");
        m_valueLabel->setScale(0.85f);
        m_mainLayer->addChildAtPosition(m_valueLabel, Anchor::Center, {0.f, 48.f});

        // Step buttons around a text box:  -50 -10 -1 [ box ] +1 +10 +50
        struct Step { int delta; float x; char const* bg; };
        Step steps[] = {
            {-50, -140.f, "GJ_button_06.png"},
            {-10, -100.f, "GJ_button_04.png"},
            {-1,   -62.f, "GJ_button_04.png"},
            {1,     62.f, "GJ_button_04.png"},
            {10,   100.f, "GJ_button_04.png"},
            {50,   140.f, "GJ_button_06.png"},
        };
        for (auto const& s : steps) {
            auto text = fmt::format("{}{}", s.delta > 0 ? "+" : "", s.delta);
            auto spr = ButtonSprite::create(text.c_str(), "bigFont.fnt", s.bg, 0.6f);
            spr->setScale(0.7f);
            auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(MusicOffsetPopup::onStep));
            btn->setTag(s.delta);
            m_buttonMenu->addChildAtPosition(btn, Anchor::Center, {s.x, 8.f});
        }

        m_input = TextInput::create(70.f, "ms");
        m_input->setCommonFilter(CommonFilter::Int);
        m_input->setScale(0.85f);
        m_input->setCallback([this](std::string const& text) { this->onTyped(text); });
        m_mainLayer->addChildAtPosition(m_input, Anchor::Center, {0.f, 8.f});

        auto hint = CCLabelBMFont::create(
            "Positive = music plays earlier.\nBluetooth usually needs about 100-250 ms.",
            "chatFont.fnt"
        );
        hint->setAlignment(kCCTextAlignmentCenter);
        hint->setScale(0.6f);
        hint->setColor({200, 200, 200});
        m_mainLayer->addChildAtPosition(hint, Anchor::Center, {0.f, -32.f});

        auto resetSpr = ButtonSprite::create("Reset", "goldFont.fnt", "GJ_button_05.png", 0.8f);
        resetSpr->setScale(0.75f);
        auto resetBtn = CCMenuItemSpriteExtra::create(resetSpr, this, menu_selector(MusicOffsetPopup::onReset));
        m_buttonMenu->addChildAtPosition(resetBtn, Anchor::Bottom, {-50.f, 28.f});

        auto doneSpr = ButtonSprite::create("Done", "goldFont.fnt", "GJ_button_01.png", 0.8f);
        doneSpr->setScale(0.75f);
        auto doneBtn = CCMenuItemSpriteExtra::create(doneSpr, this, menu_selector(MusicOffsetPopup::onClose));
        m_buttonMenu->addChildAtPosition(doneBtn, Anchor::Bottom, {50.f, 28.f});

        this->refresh(true);
        return true;
    }

    void refresh(bool updateInput) {
        int v = getOffset();
        m_valueLabel->setString(formatOffset(v).c_str());
        if (v > 0) m_valueLabel->setColor({120, 255, 120});
        else if (v < 0) m_valueLabel->setColor({255, 140, 120});
        else m_valueLabel->setColor({255, 255, 255});
        if (updateInput) m_input->setString(std::to_string(v));
    }

    void onStep(CCObject* sender) {
        setOffset(getOffset() + sender->getTag());
        this->refresh(true);
    }

    void onReset(CCObject*) {
        setOffset(0);
        this->refresh(true);
    }

    void onTyped(std::string const& text) {
        int value = 0;
        auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (ec != std::errc() || ptr != text.data() + text.size()) return; // "", "-", etc.
        setOffset(value);
        this->refresh(false);
    }

public:
    static MusicOffsetPopup* create() {
        auto ret = new MusicOffsetPopup();
        if (ret->initPopup()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

class $modify(MOPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        auto label = CCLabelBMFont::create("ms", "bigFont.fnt");
        label->setScale(0.55f);
        auto spr = CircleButtonSprite::create(label, CircleBaseColor::Green, CircleBaseSize::Small);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(MOPauseLayer::onMusicOffset));
        btn->setID("music-offset-button"_spr);

        // Use the right-side menu when node IDs are available, otherwise our own menu.
        if (auto rightMenu = this->getChildByID("right-button-menu")) {
            rightMenu->addChild(btn);
            rightMenu->updateLayout();
        } else {
            auto winSize = CCDirector::get()->getWinSize();
            auto ownMenu = CCMenu::create();
            ownMenu->setID("music-offset-menu"_spr);
            ownMenu->addChild(btn);
            ownMenu->setPosition({winSize.width - 32.f, 32.f});
            this->addChild(ownMenu);
        }
    }

    void onMusicOffset(CCObject*) {
        if (auto popup = MusicOffsetPopup::create()) popup->show();
    }
};
