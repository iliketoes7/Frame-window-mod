#include <Geode/Geode.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/ui/MDPopup.hpp>
#include "sim.hpp"

using namespace geode::prelude;

class $modify(FrameWindowLayer, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        if (auto menu = this->getChildByID("left-side-menu")) {
            auto button = CCMenuItemSpriteExtra::create(
                ButtonSprite::create("FW"), this, menu_selector(FrameWindowLayer::onFrameWindows));
            button->setID("frame-windows-button"_spr);
            menu->addChild(button);
            menu->updateLayout();
        }
        return true;
    }

    void onFrameWindows(CCObject*) {
        std::string data = m_level->m_levelString;
        if (data.starts_with("H4sI")) data = cocos2d::ZipUtils::decompressString(data, false, 0);
        if (data.empty()) {
            FLAlertLayer::create("Frame Windows", "Download the level first.", "OK")->show();
            return;
        }
        MDPopup::create("Frame Windows", fw::report(data), "OK")->show();
    }
};
