// Profiler: particles. Times particle updates (CPU) and particle drawing,
// and counts live particles and particle systems per frame. Only measures.
// These hooks are only installed while the profiler is on.
#include "abtest.hpp"
#include "prof.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCParticleSystem.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>
#include <Geode/modify/CCParticleBatchNode.hpp>

using namespace geode::prelude;
using namespace turbo::prof;

namespace {
	template <class Self>
	void disableUnlessProfiling(Self& self, char const* name) {
		if (turbo::ab::profilerWanted()) return;
		auto res = self.getHook(name);
		if (res.isOk()) res.unwrap()->setAutoEnable(false);
	}
}

class $modify(TurboProfParticles, CCParticleSystem) {
	static void onModify(auto& self) {
		disableUnlessProfiling(self, "cocos2d::CCParticleSystem::update");
	}
	void update(float dt) {
		{
			Scope scope(Zone::PartUpdate);
			CCParticleSystem::update(dt);
		}
		count(Counter::CntPartSystems);
		count(Counter::CntParticles, static_cast<int>(m_uParticleCount));
	}
};

class $modify(TurboProfParticleDraw, CCParticleSystemQuad) {
	static void onModify(auto& self) {
		disableUnlessProfiling(self, "cocos2d::CCParticleSystemQuad::draw");
	}
	void draw() {
		count(Counter::CntPartDraws);
		Scope scope(Zone::PartDraw);
		CCParticleSystemQuad::draw();
	}
};

class $modify(TurboProfParticleBatch, CCParticleBatchNode) {
	static void onModify(auto& self) {
		disableUnlessProfiling(self, "cocos2d::CCParticleBatchNode::draw");
	}
	void draw() {
		count(Counter::CntPartDraws);
		Scope scope(Zone::PartDraw);
		CCParticleBatchNode::draw();
	}
};
