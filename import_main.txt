#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/ui/MDPopup.hpp>
#include <fstream>
#include <algorithm>

using namespace geode::prelude;

struct Input { int tick; bool down; int button; bool p1; };
static std::vector<Input> rec;
static int tick = 0, endTick = 0, limit = 0, good = 0, failTick = 0;
static size_t cur = 0, nextIn = 0, done = 0;
static int off = 0, dir = -1, lo = 0, hi = 0;
static bool measuring = false, injecting = false, finished = false, passed = false, baselineRun = false;
static std::vector<int> groups[13];
static bool replaying = false, imported = false;
static int shift = 0, tries = 0, bestShift = 0, bestGood = 0;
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

// one saved path per level
static auto macroPath(PlayLayer* pl) {
    return Mod::get()->getSaveDir() / fmt::format("{}_{}.txt",
        pl->m_level->m_levelID.value(), std::string(pl->m_level->m_levelName));
}

static void saveMacro(PlayLayer* pl) {
    std::ofstream out(macroPath(pl));
    out << endTick << ' ' << rec.size() << '\n';
    for (auto& in : rec) out << in.tick << ' ' << in.down << ' ' << in.button << ' ' << in.p1 << '\n';
    for (auto& [t, w] : marks) out << t << ' ' << w << '\n';
}

static bool loadMacro(PlayLayer* pl) {
    std::ifstream file(macroPath(pl));
    size_t count = 0;
    if (!(file >> endTick >> count) || count > 100000) return false;
    rec.assign(count, {});
    for (auto& in : rec) file >> in.tick >> in.down >> in.button >> in.p1;
    marks.clear();
    int t, w;
    while (file >> t >> w) marks.push_back({t, w});
    return true;
}

// reads .gdr2 macros (GDReplayFormat 2)
struct Reader {
    std::vector<uint8_t> const& d; size_t p = 0; bool ok = true;
    uint8_t byte() { if (p >= d.size()) { ok = false; return 0; } return d[p++]; }
    uint64_t var() {
        uint64_t v = 0;
        for (int s = 0; s < 64; s += 7) { auto b = byte(); v |= uint64_t(b & 127) << s; if (!(b & 128)) break; }
        return v;
    }
    void skip(uint64_t n) { if (n > d.size() - p) { ok = false; p = d.size(); } else p += n; }
    void str() { while (byte()) {} }
};

// durationSize and rateSize: bytes used by those header fields, 0 = varint
static bool parseGdr(std::vector<uint8_t> const& data, int durationSize, int rateSize, std::vector<Input>& out) {
    if (data.size() < 3 || data[0] != 'G' || data[1] != 'D' || data[2] != 'R') return false;
    Reader r{data, 3};
    r.var();
    bool tagged = r.byte() != 0;
    if (tagged) r.str();
    r.str(); r.str();
    if (durationSize) r.skip(durationSize); else r.var();
    r.var();
    if (rateSize) r.skip(rateSize); else r.var();
    r.var(); r.var(); r.byte();
    bool platformer = r.byte();
    r.str(); r.var(); r.var(); r.str();
    r.skip(r.var());
    for (uint64_t n = r.var(); n > 0 && r.ok; n--) r.var();
    uint64_t count = r.var(), first = r.var(), frame = 0;
    if (platformer || !count || count > 50000 || first > count) return false;
    out.clear();
    bool held[2] = {};
    for (uint64_t i = 0; i < count && r.ok; i++) {
        if (i == first) frame = 0;
        uint64_t packed = r.var();
        if (tagged) r.skip(r.var());
        frame += packed >> 1;
        bool down = packed & 1, p1 = i < first;
        if (frame > 1000000 || held[p1] == down) return false;
        held[p1] = down;
        out.push_back({int(frame), down, 1, p1});
    }
    std::stable_sort(out.begin(), out.end(), [](Input const& a, Input const& b) { return a.tick < b.tick; });
    return r.ok && r.p == data.size();
}

static bool loadGdr(std::filesystem::path const& file) {
    std::ifstream in(file, std::ios::binary);
    std::vector<uint8_t> data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    std::vector<Input> inputs;
    for (int duration : {4, 0}) for (int rate : {8, 0})
        if (parseGdr(data, duration, rate, inputs)) { rec = inputs; return true; }
    return false;
}

// bots may count frames a step or two differently, so imports can be nudged
static void moveTo(int target) {
    for (auto& in : rec) in.tick = std::max(0, in.tick + target - shift);
    endTick += target - shift;
    shift = target;
}

static void stop(PlayLayer* pl, bool show) {
    measuring = false;
    CCDirector::get()->getScheduler()->setTimeScale(1.f);
    bool saved = good > endTick;
    if (saved) saveMacro(pl);
    if (!show) return;
    std::string text = "Frames at 240 fps.\n\n";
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
    if (saved) text += "Path saved. Pause and tap Replay to watch it.\n\n";
    pl->resetLevel();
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
        good = passed ? endTick + 1 : failTick;
        if (imported) {
            static constexpr int nudges[] = {-1, 1, -2, 2};
            if (good > bestGood) { bestGood = good; bestShift = shift; }
            if (!passed && tries < 4) { moveTo(nudges[tries++]); return startTrial(pl); }
            moveTo(bestShift);
            good = bestGood;
        }
        baselineRun = false;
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
        if ((measuring || replaying) && !injecting) return;
        if (!measuring && !replaying) rec.push_back({tick, down, button, p1});
        GJBaseGameLayer::handleButton(down, button, p1);
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if ((measuring || replaying) && !finished) {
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
        if (replaying && tick >= endTick) finished = true;
    }
};

class $modify(PlayLayer) {
    void resetLevel() {
        tick = 0; nextIn = 0;
        if (replaying) finished = false;
        else if (!measuring) rec.clear();
        PlayLayer::resetLevel();
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        // replays never reach the game's death or completion code, so no progress is saved
        if (replaying && object != m_anticheatSpike) { finished = true; return; }
        if (!measuring || object == m_anticheatSpike) return PlayLayer::destroyPlayer(player, object);
        if (!finished) { finished = true; passed = false; failTick = tick; }
    }

    void levelComplete() {
        if (replaying) { finished = true; return; }
        if (!measuring) return PlayLayer::levelComplete();
        if (!finished) { finished = true; passed = true; }
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        if (measuring && finished) trialDone(this);
        if (replaying && finished) {
            replaying = false;
            this->resetLevel();
        }
        if (m_uiLayer) updateCounter(m_uiLayer);
    }

    void onQuit() {
        if (measuring) stop(this, false);
        replaying = false;
        rec.clear();
        marks.clear();
        PlayLayer::onQuit();
    }
};

class $modify(FramePause, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        // own menu on the right edge, so other mods' buttons don't overlap these
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        menu->setID("fw-menu"_spr);
        this->addChild(menu, 10);
        auto add = [&](char const* text, SEL_MenuHandler handler, float height) {
            auto sprite = ButtonSprite::create(text);
            sprite->setScale(0.7f);
            auto button = CCMenuItemSpriteExtra::create(sprite, this, handler);
            button->setPosition({win.width - 45.f, win.height * height});
            menu->addChild(button);
        };
        add(measuring || replaying ? "Stop" : "FW", menu_selector(FramePause::onMeasure), 0.58f);
        if (!measuring && !replaying) add("Replay", menu_selector(FramePause::onReplay), 0.43f);
        if (!measuring && !replaying) add("Import", menu_selector(FramePause::onImport), 0.28f);
    }

    void onReplay(CCObject*) {
        auto pl = PlayLayer::get();
        if (!pl) return;
        if (pl->m_isPracticeMode || !loadMacro(pl)) {
            FLAlertLayer::create("Frame Windows",
                "Use normal mode, and measure this level once first.", "OK")->show();
            return;
        }
        cur = rec.size();
        replaying = true;
        finished = false;
        this->onResume(nullptr);
        pl->resetLevel();
    }

    void onMeasure(CCObject*) {
        auto pl = PlayLayer::get();
        if (!pl) return;
        if (replaying) {
            replaying = false;
            this->onResume(nullptr);
            return pl->resetLevel();
        }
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
        imported = false;
        begin(pl);
    }

    void onImport(CCObject*) {
        auto pl = PlayLayer::get();
        if (!pl) return;
        auto file = Mod::get()->getConfigDir() / "macro.gdr2";
        if (pl->m_isPracticeMode || !loadGdr(file)) {
            FLAlertLayer::create("Frame Windows", fmt::format(
                "Put a .gdr2 file named macro.gdr2 here, and use normal mode:\n{}",
                file.parent_path().string()), "OK")->show();
            return;
        }
        endTick = rec.back().tick + 480;
        imported = true;
        shift = 0; tries = 0; bestShift = 0; bestGood = 0;
        begin(pl);
    }

    void begin(PlayLayer* pl) {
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
