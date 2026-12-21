// Profiler: per 10% of a level, logs FPS, worst frame, frames that missed a
// 165 Hz refresh, and where time went; plus the 10 slowest frames in detail.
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

	struct Spike { double ms = 0, logic = 0, vis = 0, draw = 0; float pct = 0; bool reset = false; };
	std::array<Spike, 10> g_spikes{};
	bool g_resetThisFrame = false;
	Spike g_prev{}; // breakdown of the previous frame; its full length is known one frame later

	void noteSpike(Spike const& sp) {
		auto it = std::min_element(g_spikes.begin(), g_spikes.end(),
			[](Spike const& a, Spike const& b) { return a.ms < b.ms; });
		if (sp.ms > it->ms) *it = sp;
	}
	Clock::time_point g_lastStart{};

	void resetAll() {
		g_sections = {};
		g_spikes = {};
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
		std::sort(g_spikes.begin(), g_spikes.end(),
			[](Spike const& a, Spike const& b) { return a.ms > b.ms; });
		for (auto const& sp : g_spikes) {
			if (sp.ms <= 0) continue;
			log::info(
				"Profiler [{}] slow frame at {:.0f}%: {:.2f} ms (logic {:.2f}, visibility {:.2f}, drawing {:.2f}){}",
				name, sp.pct, sp.ms, sp.logic, sp.vis, sp.draw, sp.reset ? " [restart]" : ""
			);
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
			float pct = 0;
			if (auto pl = PlayLayer::get()) pct = pl->getCurrentPercent();
			int idx = std::clamp(static_cast<int>(pct / 10.f), 0, 9);
			auto& s = g_sections[idx];
			s.interval += iv;
			s.work += work - g_frameVisOutside;
			s.logic += g_frameLogic - g_frameVisNested;
			s.vis += g_frameVisNested + g_frameVisOutside;
			s.worst = std::max(s.worst, iv);
			if (iv > kRefreshMs) s.missed++;
			s.frames++;
			g_prev.ms = iv;
			noteSpike(g_prev);
		}
		double lg = g_frameLogic - g_frameVisNested, vs = g_frameVisNested + g_frameVisOutside;
		float cur = 0;
		if (auto pl = PlayLayer::get()) cur = pl->getCurrentPercent();
		g_prev = {0, lg, vs, std::max(0.0, work - g_frameLogic - g_frameVisOutside), cur, g_resetThisFrame};
		g_frameLogic = g_frameVisNested = g_frameVisOutside = 0;
		g_resetThisFrame = false;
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

	void resetLevel() {
		g_resetThisFrame = true;
		PlayLayer::resetLevel();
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
	log::info("Profiler: {}", g_on ? "on (sections + slowest frames)" : "off");
}
