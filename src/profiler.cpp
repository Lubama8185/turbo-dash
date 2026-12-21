// Profiler: splits each level into 10 sections by progress and logs, per
// section, the FPS, the worst frame, how many frames missed a 165 Hz refresh
// (what you feel as lag), and where frame time went.
#include <Geode/Geode.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <string>

using namespace geode::prelude;

namespace {
	using Clock = std::chrono::steady_clock;
	constexpr double kRefreshMs = 1000.0 / 165.0;

	double msSince(Clock::time_point t) {
		return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
	}

	struct Section {
		double interval = 0, work = 0, logic = 0, vis = 0, worst = 0;
		long frames = 0, missed = 0;
	};

	bool g_on = false, g_inLevel = false, g_logicRan = false, g_haveLast = false;
	int g_depth = 0;
	double g_frameLogic = 0, g_frameVisNested = 0, g_frameVisOutside = 0;
	std::array<Section, 10> g_sections{};
	Clock::time_point g_lastStart{};

	void resetAll() {
		g_sections = {};
		g_haveLast = false;
		g_frameLogic = g_frameVisNested = g_frameVisOutside = 0;
	}

	void report(std::string const& name) {
		Section total;
		for (auto const& s : g_sections) {
			total.interval += s.interval; total.work += s.work; total.logic += s.logic;
			total.vis += s.vis; total.frames += s.frames; total.missed += s.missed;
			total.worst = std::max(total.worst, s.worst);
		}
		if (total.frames < 60) { resetAll(); return; }

		auto line = [&](std::string const& label, Section const& s) {
			double n = static_cast<double>(s.frames);
			log::info(
				"Profiler [{}] {}: {:.0f} FPS, worst frame {:.2f} ms, {} frames missed 165 Hz | "
				"logic {:.3f} ms, visibility {:.3f} ms, drawing {:.3f} ms",
				name, label, 1000.0 * n / s.interval, s.worst, s.missed,
				s.logic / n, s.vis / n, std::max(0.0, (s.work - s.logic) / n)
			);
		};
		line("whole level", total);
		for (size_t i = 0; i < g_sections.size(); ++i) {
			if (g_sections[i].frames > 0) {
				line(fmt::format("{}-{}%", i * 10, i * 10 + 10), g_sections[i]);
			}
		}
		resetAll();
	}
}

class $modify(TurboProfDirector, CCDirector) {
	void drawScene() {
		if (!g_on || !g_inLevel) {
			CCDirector::drawScene();
			g_haveLast = false;
			return;
		}
		auto start = Clock::now();
		CCDirector::drawScene();

		// Paused or menu frames aren't counted.
		if (!g_logicRan) { g_haveLast = false; return; }
		g_logicRan = false;

		double work = msSince(start);
		if (g_haveLast) {
			double iv = std::chrono::duration<double, std::milli>(start - g_lastStart).count();
			int idx = 0;
			if (auto pl = PlayLayer::get()) {
				idx = std::clamp(static_cast<int>(pl->getCurrentPercent() / 10.f), 0, 9);
			}
			auto& s = g_sections[idx];
			s.interval += iv;
			s.work += work - g_frameVisOutside;
			s.logic += g_frameLogic - g_frameVisNested;
			s.vis += g_frameVisNested + g_frameVisOutside;
			s.worst = std::max(s.worst, iv);
			if (iv > kRefreshMs) s.missed++;
			s.frames++;
		}
		g_frameLogic = g_frameVisNested = g_frameVisOutside = 0;
		g_lastStart = start;
		g_haveLast = true;
	}
};

class $modify(TurboProfGameLayer, GJBaseGameLayer) {
	void update(float dt) {
		if (!g_on || !typeinfo_cast<PlayLayer*>(this)) {
			GJBaseGameLayer::update(dt);
			return;
		}
		g_inLevel = true;
		g_logicRan = true;
		auto start = Clock::now();
		++g_depth;
		GJBaseGameLayer::update(dt);
		--g_depth;
		if (g_depth == 0) g_frameLogic += msSince(start);
	}
};

class $modify(TurboProfPlayLayer, PlayLayer) {
	void updateVisibility(float dt) {
		if (!g_on) { PlayLayer::updateVisibility(dt); return; }
		auto start = Clock::now();
		PlayLayer::updateVisibility(dt);
		(g_depth > 0 ? g_frameVisNested : g_frameVisOutside) += msSince(start);
	}

	void onQuit() {
		if (g_on && g_inLevel) {
			report(m_level ? std::string(m_level->m_levelName) : std::string("level"));
		}
		g_inLevel = false;
		resetAll();
		PlayLayer::onQuit();
	}
};

$on_mod(Loaded) {
	g_on = Mod::get()->getSettingValue<bool>("profiler");
	log::info("Profiler: {}", g_on ? "on (per-section, 165 Hz stutter count)" : "off");
}
