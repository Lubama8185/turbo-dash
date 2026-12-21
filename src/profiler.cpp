// Profiler: while you play a level, measures where each frame's time goes
// and writes a summary to the Geode log when you leave the level.
#include <Geode/Geode.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <string>
#include <vector>

using namespace geode::prelude;

namespace {
	using Clock = std::chrono::steady_clock;

	double msSince(Clock::time_point t) {
		return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
	}

	// ---- profiler ----
	bool g_profilerOn = false;
	bool g_inLevel = false;
	bool g_logicRan = false;
	int g_logicDepth = 0;

	struct Stats {
		double work = 0, logic = 0, visNested = 0, visOutside = 0, interval = 0;
		long frames = 0;
		std::vector<float> intervals;
	};
	Stats g_stats;
	Clock::time_point g_lastFrameStart{};
	bool g_haveLast = false;

	void resetStats() {
		g_stats = Stats{};
		g_haveLast = false;
	}

	void report(std::string const& name) {
		auto& s = g_stats;
		if (s.frames < 60 || s.interval <= 0) {
			resetStats();
			return;
		}
		double n = static_cast<double>(s.frames);
		double avgFps = 1000.0 * n / s.interval;

		// Average FPS of the slowest 1% of frames (the stutters you feel).
		double lowFps = avgFps;
		auto v = s.intervals;
		size_t k = v.size() / 100;
		if (k > 0) {
			std::nth_element(v.begin(), v.begin() + k, v.end(), std::greater<float>());
			double sum = 0;
			for (size_t i = 0; i < k; ++i) sum += v[i];
			lowFps = 1000.0 / (sum / static_cast<double>(k));
		}

		double logic = std::max(0.0, (s.logic - s.visNested) / n);
		double vis = (s.visNested + s.visOutside) / n;
		double draw = std::max(0.0, (s.work - s.logic - s.visOutside) / n);
		double wait = std::max(0.0, (s.interval - s.work) / n);

		log::info(
			"Profiler [{}]: {:.0f} avg FPS, {:.0f} FPS in the slowest 1% of frames | "
			"per frame: game logic {:.3f} ms, visibility {:.3f} ms, drawing {:.3f} ms, "
			"waiting {:.3f} ms ({} frames)",
			name, avgFps, lowFps, logic, vis, draw, wait, s.frames
		);
		resetStats();
	}
}

class $modify(TurboProfDirector, CCDirector) {
	void drawScene() {
		if (!g_profilerOn || !g_inLevel) {
			CCDirector::drawScene();
			g_haveLast = false;
			return;
		}

		auto start = Clock::now();
		CCDirector::drawScene();

		// Frames where the level didn't run (paused, menus) aren't counted.
		if (!g_logicRan) {
			g_haveLast = false;
			return;
		}
		g_logicRan = false;

		double work = msSince(start);
		if (g_haveLast) {
			float iv = static_cast<float>(
				std::chrono::duration<double, std::milli>(start - g_lastFrameStart).count()
			);
			g_stats.interval += iv;
			g_stats.work += work;
			g_stats.frames++;
			if (g_stats.intervals.size() < 2'000'000) g_stats.intervals.push_back(iv);
		}
		g_lastFrameStart = start;
		g_haveLast = true;
	}
};

class $modify(TurboProfGameLayer, GJBaseGameLayer) {
	void update(float dt) {
		if (!g_profilerOn || !typeinfo_cast<PlayLayer*>(this)) {
			GJBaseGameLayer::update(dt);
			return;
		}
		g_inLevel = true;
		g_logicRan = true;

		auto start = Clock::now();
		++g_logicDepth;
		GJBaseGameLayer::update(dt);
		--g_logicDepth;
		if (g_logicDepth == 0) g_stats.logic += msSince(start);
	}
};

class $modify(TurboProfPlayLayer, PlayLayer) {
	void updateVisibility(float dt) {
		if (!g_profilerOn) {
			PlayLayer::updateVisibility(dt);
			return;
		}
		auto start = Clock::now();
		PlayLayer::updateVisibility(dt);
		double t = msSince(start);
		if (g_logicDepth > 0) g_stats.visNested += t;
		else g_stats.visOutside += t;
	}

	void onQuit() {
		if (g_profilerOn && g_inLevel) {
			report(m_level ? std::string(m_level->m_levelName) : std::string("level"));
		}
		g_inLevel = false;
		resetStats();
		PlayLayer::onQuit();
	}
};

$on_mod(Loaded) {
	g_profilerOn = Mod::get()->getSettingValue<bool>("profiler");
	log::info("Profiler: {}", g_profilerOn ? "on" : "off");
}
