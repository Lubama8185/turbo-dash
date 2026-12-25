// Profiler: what runs between frames, plus audio loading. Only measures.
//
// "outside the frame" in the slow-frame list is time between one drawScene
// and the next. Two things cocos2d does there are timed here:
//   - CCEGLView::pollEvents: window and input messages
//   - CCPoolManager::pop: frees every object released during the frame
// Audio file loading (FMOD) is timed wherever it happens.
// These hooks are only installed while the profiler is on.
#include "abtest.hpp"
#include "prof.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCEGLView.hpp>
#include <Geode/modify/CCPoolManager.hpp>
#include <Geode/modify/FMODAudioEngine.hpp>

#include <chrono>
#include <initializer_list>

using namespace geode::prelude;
using namespace turbo::prof;

namespace {
	using Clock = std::chrono::steady_clock;

	// Times a zone inside a frame like Scope does; between frames it adds the
	// time to the frame that is ending.
	struct AnyScope {
		Zone z;
		bool inFrame;
		Clock::time_point t;
		explicit AnyScope(Zone zone) : z(zone), inFrame(active()) {
			if (inFrame) enter(z);
			else t = Clock::now();
		}
		~AnyScope() {
			if (inFrame) leave();
			else addOutside(z, std::chrono::duration<double, std::milli>(Clock::now() - t).count());
		}
		AnyScope(AnyScope const&) = delete;
		AnyScope& operator=(AnyScope const&) = delete;
	};

	template <class Self>
	void disableUnlessProfiling(Self& self, std::initializer_list<char const*> names) {
		if (turbo::ab::profilerWanted()) return;
		for (auto name : names) {
			auto res = self.getHook(name);
			if (res.isOk()) res.unwrap()->setAutoEnable(false);
		}
	}
}

class $modify(TurboProfEvents, CCEGLView) {
	static void onModify(auto& self) {
		disableUnlessProfiling(self, {"cocos2d::CCEGLView::pollEvents"});
	}
	void pollEvents() {
		AnyScope s(Zone::Events);
		CCEGLView::pollEvents();
	}
};

class $modify(TurboProfPool, CCPoolManager) {
	static void onModify(auto& self) {
		disableUnlessProfiling(self, {"cocos2d::CCPoolManager::pop"});
	}
	void pop() {
		AnyScope s(Zone::PoolDrain);
		CCPoolManager::pop();
	}
};

class $modify(TurboProfAudio, FMODAudioEngine) {
	static void onModify(auto& self) {
		disableUnlessProfiling(self, {
			"FMODAudioEngine::preloadEffect",
			"FMODAudioEngine::preloadMusic",
			"FMODAudioEngine::createStream",
			"FMODAudioEngine::loadMusic",
		});
	}
	FMODSound* preloadEffect(std::string path) {
		AnyScope s(Zone::Audio);
		return FMODAudioEngine::preloadEffect(path);
	}
	FMOD::Sound* preloadMusic(std::string path, bool noRelease, int musicID) {
		AnyScope s(Zone::Audio);
		return FMODAudioEngine::preloadMusic(path, noRelease, musicID);
	}
	FMOD::Sound* createStream(std::string path) {
		AnyScope s(Zone::Audio);
		return FMODAudioEngine::createStream(path);
	}
	void loadMusic(std::string path, float speed, float unknown, float volume, bool shouldLoop, int musicID, int channelID, bool dontReset) {
		AnyScope s(Zone::Audio);
		FMODAudioEngine::loadMusic(path, speed, unknown, volume, shouldLoop, musicID, channelID, dontReset);
	}
};
