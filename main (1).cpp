#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/ui/MDPopup.hpp>

using namespace geode::prelude;

struct Input { int tick; bool down; int button; bool p1; };
static std::vector<Input> rec;
static int tick = 0, endTick = 0, limit = 0, good = 0, failTick = 0;
static size_t cur = 0, nextIn = 0, done = 0;
static int off = 0, dir = -1, lo = 0, hi = 0;
static bool measuring = false, injecting = false, finished = false, passed = false, baselineRun = false;
static std::vector<int> groups[13];
static constexpr int MAX_WINDOW = 12;
static constexpr float SPEED = 8.f;

static std::vector<std::pair<int, int>> marks; // input tick, window

static void record(int window) {
    groups[window].push_back(cur + 1);
    marks.push_back({rec[cur].tick, window});
}

// On-screen counter. The "<=12" row holds windows 9 to 12.
static void updateCounter(CCNode* ui) {
    static const char* names[7] = {"<=12", "7-8", "5-6", "4", "3", "2", "1"};
    static const int low[7] = {9, 7, 5, 4, 3, 2, 1}, high[7] = {12, 8, 6, 4, 3, 2, 1};
    static const ccColor3B colors[7] = {{125,125,255}, {110,195,255}, {130,240,140},
        {255,255,255}, {255,245,120}, {255,180,70}, {255,95,75}};
    static int shown[7] = {};
    auto height = CCDirector::get()->getWinSize().height;
    for (int r = 0; r < 7; r++) {
        int count = 0;
        for (auto& [t, w] : marks) if (t <= tick && w >= low[r] && w <= high[r]) count++;
        auto id = fmt::format("{}fw-row-{}", Mod::get()->getID(), r);
        auto label = static_cast<CCLabelBMFont*>(ui->getChildByID(id));
        bool fresh = !label;
        if (fresh) {
            if (marks.empty()) continue;
            label = CCLabelBMFont::create("", "bigFont.fnt");
            label->setID(id);
            label->setAnchorPoint({0.f, 0.5f});
            label->setPosition({5.f, height - 12.f - r * 16.f});
            label->setScale(0.4f);
            label->setColor(colors[r]);
            ui->addChild(label, 100);
        }
        label->setVisible(!measuring && !marks.empty());
        if (fresh || count != shown[r]) {
            label->setString(fmt::format("{}: {}", names[r], count).c_str());
            if (count > shown[r]) {
                label->stopAllActions();
                label->setScale(0.55f);
                label->runAction(CCScaleTo::create(0.2f, 0.4f));
            }
            shown[r] = count;
        }
    }
}

static int tickOf(size_t i) { return rec[i].tick + (!baselineRun && i == cur ? off : 0); }
static int limitFor(size_t i) { return i + 2 < rec.size() ? rec[i + 2].tick : endTick; }

static void startTrial(PlayLayer* pl) {
    limit = baselineRun ? endTick : limitFor(cur);
    finished = false;
    pl->resetLevel();
}

static void stop(PlayLayer* pl, bool show) {
    measuring = false;
    CCDirector::get()->getScheduler()->setTimeScale(1.f);
    if (!show) return;
    pl->resetLevel();
    std::string text = "Frames at 240 fps. Numbers are your inputs in order.\n\n";
    bool any = false;
    for (int w = 1; w <= MAX_WINDOW; w++) {
        if (groups[w].empty()) continue;
        any = true;
        text += "**" + std::to_string(w) + (w == 1 ? " frame" : " frames") + "** (" +
            std::to_string(groups[w].size()) + "): ";
        for (size_t i = 0; i < groups[w].size(); i++)
            text += (i ? ", #" : "#") + std::to_string(groups[w][i]);
        text += "\n\n";
    }
    if (!any) text += "No windows of 1-12 frames found.\n\n";
    if (done < rec.size())
        text += "Only checked " + std::to_string(done) + " of " + std::to_string(rec.size()) + " inputs.\n\n";
    MDPopup::create("Frame Windows", text, "OK")->show();
}

static bool fits(int shift) {
    int t = rec[cur].tick + shift;
    return t >= 0 && (cur == 0 || t > rec[cur - 1].tick) &&
        (cur + 1 >= rec.size() || t < rec[cur + 1].tick);
}

// Picks the next replay to run, moving on through inputs as they are settled.
static void advance(PlayLayer* pl) {
    while (cur < rec.size() && (good > endTick || limitFor(cur) < good)) {
        if (lo + hi < MAX_WINDOW) {
            if (dir < 0) {
                if (fits(-(lo + 1))) { off = -(lo + 1); return startTrial(pl); }
                dir = 1;
            }
            if (fits(hi + 1)) { off = hi + 1; return startTrial(pl); }
            record(lo + hi + 1);
        }
        cur++; done++; dir = -1; lo = 0; hi = 0;
    }
    stop(pl, true);
}

static void trialDone(PlayLayer* pl) {
    if (baselineRun) {
        // one unchanged replay shows how far the replay stays accurate
        baselineRun = false;
        good = passed ? endTick + 1 : failTick;
    } else if (passed) {
        (dir < 0 ? lo : hi)++;
    } else if (dir < 0) {
        dir = 1;
    } else {
        if (lo + hi < MAX_WINDOW) record(lo + hi + 1);
        cur++; done++; dir = -1; lo = 0; hi = 0;
    }
    advance(pl);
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
        if (!finished) { finished = true; passed = false; failTick = tick; }
    }

    void levelComplete() {
        if (!measuring) return PlayLayer::levelComplete();
        if (!finished) { finished = true; passed = true; }
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        if (measuring && finished) trialDone(this);
        if (m_uiLayer) updateCounter(m_uiLayer);
    }

    void onQuit() {
        if (measuring) stop(this, false);
        rec.clear();
        marks.clear();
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
        cur = 0; done = 0; dir = -1; lo = 0; hi = 0; good = 0;
        for (auto& g : groups) g.clear();
        marks.clear();
        baselineRun = true;
        measuring = true;
        this->onResume(nullptr);
        CCDirector::get()->getScheduler()->setTimeScale(SPEED);
        startTrial(pl);
    }
};
