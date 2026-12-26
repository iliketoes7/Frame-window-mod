#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/ui/MDPopup.hpp>

using namespace geode::prelude;

struct Input { int tick; bool down; int button; bool p1; };
static std::vector<Input> rec;
static int tick = 0, endTick = 0, limit = 0;
static size_t cur = 0, nextIn = 0;
static int off = 0, dir = -1, lo = 0, hi = 0;
static bool measuring = false, injecting = false, finished = false, passed = false;
static std::string rows;
static constexpr int MAX_SHIFT = 15;

static int tickOf(size_t i) { return rec[i].tick + (i == cur ? off : 0); }
static std::string frames(int n) { return std::to_string(n) + (n == 1 ? " frame" : " frames"); }

static void startTrial(PlayLayer* pl) {
    limit = cur + 2 < rec.size() ? rec[cur + 2].tick : endTick;
    finished = false;
    pl->resetLevel();
}

static void stop(PlayLayer* pl, bool show) {
    measuring = false;
    CCDirector::get()->getScheduler()->setTimeScale(1.f);
    if (!show) return;
    pl->resetLevel();
    MDPopup::create("Frame Windows", "Frames at 240 fps.\n\n" + rows, "OK")->show();
}

static void nextClick(PlayLayer* pl, std::string const& result) {
    rows += std::string(rec[cur].down ? "Click " : "Release ") +
        std::to_string(cur / 2 + 1) + ": **" + result + "**\n\n";
    cur++; off = 0; dir = -1; lo = 0; hi = 0;
    if (cur >= rec.size()) stop(pl, true);
    else startTrial(pl);
}

static void trialDone(PlayLayer* pl) {
    if (off == 0 && !passed) return nextClick(pl, "replay failed");
    if (off != 0 && passed) (dir < 0 ? lo : hi)++;
    int next = off + dir;
    int t = rec[cur].tick + next;
    bool inOrder = t >= 0 && (cur == 0 || t > rec[cur - 1].tick) &&
        (cur + 1 >= rec.size() || t < rec[cur + 1].tick);
    if ((off == 0 || passed) && inOrder && std::abs(next) <= MAX_SHIFT) {
        off = next;
    } else if (dir < 0) {
        dir = 1; off = 1;
        if (cur + 1 < rec.size() && rec[cur].tick + 1 >= rec[cur + 1].tick) {
            return nextClick(pl, frames(lo + 1));
        }
    } else {
        return nextClick(pl, frames(lo + hi + 1) + (hi >= MAX_SHIFT || lo >= MAX_SHIFT ? " or more" : ""));
    }
    startTrial(pl);
}

class $modify(GJBaseGameLayer) {
    void handleButton(bool down, int button, bool p1) {
        if (measuring && !injecting) return;
        if (!measuring) rec.push_back({tick, down, button, p1});
        GJBaseGameLayer::handleButton(down, button, p1);
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if (measuring && !finished) {
            injecting = true;
            while (nextIn < rec.size() && tickOf(nextIn) <= tick) {
                auto in = rec[nextIn++];
                this->handleButton(in.down, in.button, in.p1);
            }
            injecting = false;
        }
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        tick++;
        if (measuring && !finished && tick >= limit) { finished = true; passed = true; }
    }
};

class $modify(PlayLayer) {
    void resetLevel() {
        tick = 0; nextIn = 0;
        if (!measuring) rec.clear();
        PlayLayer::resetLevel();
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (!measuring || object == m_anticheatSpike) return PlayLayer::destroyPlayer(player, object);
        if (!finished) { finished = true; passed = false; }
    }

    void levelComplete() {
        if (!measuring) return PlayLayer::levelComplete();
        if (!finished) { finished = true; passed = true; }
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        if (measuring && finished) trialDone(this);
    }

    void onQuit() {
        if (measuring) stop(this, false);
        rec.clear();
        PlayLayer::onQuit();
    }
};

class $modify(FramePause, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        if (auto menu = this->getChildByID("right-button-menu")) {
            auto btn = CCMenuItemSpriteExtra::create(ButtonSprite::create(measuring ? "Stop" : "FW"),
                this, menu_selector(FramePause::onMeasure));
            menu->addChild(btn);
            menu->updateLayout();
        }
    }

    void onMeasure(CCObject*) {
        auto pl = PlayLayer::get();
        if (!pl) return;
        if (measuring) {
            this->onResume(nullptr);
            return stop(pl, true);
        }
        if (rec.empty() || pl->m_isPracticeMode) {
            FLAlertLayer::create("Frame Windows",
                "Play in normal mode, click a few times, then pause before you die.", "OK")->show();
            return;
        }
        endTick = tick;
        cur = 0; off = 0; dir = -1; lo = 0; hi = 0;
        rows.clear();
        measuring = true;
        this->onResume(nullptr);
        CCDirector::get()->getScheduler()->setTimeScale(4.f);
        startTrial(pl);
    }
};
