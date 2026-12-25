// Profiler drill-down: times the routines inside "move triggers" and
// "visibility", and counts how many objects get moved / recolored per frame.
// Everything here only measures; it never changes what the game does.
#include "abtest.hpp"
#include "prof.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GameObject.hpp>
#include <Geode/modify/GJEffectManager.hpp>

#include <initializer_list>
#include <vector>

using namespace geode::prelude;
using namespace turbo::prof;

namespace {
	// Per-object hooks run 100,000+ times per frame in heavy levels, so they
	// are only installed when "Profiler: per-object counts" is on.
	bool perObjectHooksWanted() {
		auto mod = Mod::get();
		return turbo::ab::profilerWanted() && mod->getSettingValue<bool>("profiler-detail");
	}

	template <class Self>
	void disableUnlessWanted(Self& self, std::initializer_list<char const*> names) {
		if (perObjectHooksWanted()) return;
		for (auto name : names) {
			auto res = self.getHook(name);
			if (res.isOk()) res.unwrap()->setAutoEnable(false);
		}
	}
}

class $modify(TurboDrillGameLayer, GJBaseGameLayer) {
	static void onModify(auto& self) {
		disableUnlessWanted(self, {"GJBaseGameLayer::updateObjectSection"});
	}
	void processMoveActions() {
		Scope s(Zone::MoveTrig);
		GJBaseGameLayer::processMoveActions();
	}
	void processRotationActions() {
		Scope s(Zone::RotateTrig);
		GJBaseGameLayer::processRotationActions();
	}
	void processTransformActions(bool visibleFrame) {
		Scope s(Zone::ScaleTrig);
		GJBaseGameLayer::processTransformActions(visibleFrame);
	}
	void processFollowActions() {
		Scope s(Zone::FollowTrig);
		GJBaseGameLayer::processFollowActions();
	}
	void processAdvancedFollowActions(float dt) {
		Scope s(Zone::AdvFollow);
		GJBaseGameLayer::processAdvancedFollowActions(dt);
	}
	void processPlayerFollowActions(float dt) {
		Scope s(Zone::PlayerFollow);
		GJBaseGameLayer::processPlayerFollowActions(dt);
	}
	// moveObjects is measured in movepar.cpp (it also holds the multi-core version).
	// Called 100,000+ times per frame in heavy levels, so it is only counted
	// (timing every call made the game ~3x slower and distorted the results).
	void updateObjectSection(GameObject* object) {
		count(Counter::CntSection);
		if (!object || !active()) {
			GJBaseGameLayer::updateObjectSection(object);
			return;
		}
		int a = object->m_innerSectionIndex, b = object->m_outerSectionIndex, c = object->m_middleSectionIndex;
		GJBaseGameLayer::updateObjectSection(object);
		if (a != object->m_innerSectionIndex || b != object->m_outerSectionIndex || c != object->m_middleSectionIndex) {
			count(Counter::CntSectionChange);
		}
	}
	void preUpdateVisibility(float dt) {
		Scope s(Zone::PreVis);
		GJBaseGameLayer::preUpdateVisibility(dt);
	}
	void updateEnterEffects(float dt) {
		Scope s(Zone::EnterFx);
		GJBaseGameLayer::updateEnterEffects(dt);
	}
	void processAreaEffects(std::vector<EnterEffectInstance>* effects, GJAreaActionType type, float dt, bool visibleFrame) {
		Scope s(Zone::AreaFx);
		GJBaseGameLayer::processAreaEffects(effects, type, dt, visibleFrame);
	}
};

class $modify(TurboDrillPlayLayer, PlayLayer) {
	static void onModify(auto& self) {
		disableUnlessWanted(self, {"PlayLayer::applyEnterEffect", "PlayLayer::updateInvisibleBlock"});
	}
	void applyEnterEffect(GameObject* object, int enterType, bool isRight) {
		count(Counter::CntEnter);
		PlayLayer::applyEnterEffect(object, enterType, isRight);
	}
	void updateInvisibleBlock(GameObject* object, float rightFadeBound, float leftFadeBound,
		float rightFadeWidth, float leftFadeWidth, ccColor3B const& lbgColor) {
		count(Counter::CntInvis);
		PlayLayer::updateInvisibleBlock(object, rightFadeBound, leftFadeBound, rightFadeWidth, leftFadeWidth, lbgColor);
	}
};

// Counted only (these run once per object per frame).
class $modify(TurboDrillObject, GameObject) {
	static void onModify(auto& self) {
		disableUnlessWanted(self, {"GameObject::colorForMode", "GameObject::groupOpacityMod"});
	}
	ccColor3B const& colorForMode(int id, bool mainColor) {
		count(Counter::CntColor);
		return GameObject::colorForMode(id, mainColor);
	}
	float groupOpacityMod() {
		count(Counter::CntOpacity);
		return GameObject::groupOpacityMod();
	}
};

class $modify(TurboDrillEffects, GJEffectManager) {
	void processColors() {
		Scope s(Zone::ColorFx);
		GJEffectManager::processColors();
	}
};
