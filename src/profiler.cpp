// Profiler: per 10% of a level, logs FPS, worst frame, frames that missed a
// 165 Hz refresh, and a detailed breakdown of where frame time went
// (physics, each trigger type, particles, visibility, drawing, ...), plus the
// 10 slowest frames with their own breakdown. Restarts are split into steps.
#include "abtest.hpp"
#include "pool.hpp"
#include "prof.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

#include <Geode/Geode.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

using namespace geode::prelude;
using namespace turbo::prof;

namespace {
	using Clock = std::chrono::steady_clock;
	constexpr double kRefreshMs = 1000.0 / 165.0;
	constexpr int N = Zone::Count;
	constexpr char const* kNames[N] = {
		"drawing", "present", "scheduled", "logic", "physics", "move triggers",
		"area triggers", "follow/keyframe", "particle objects", "shaders", "colors",
		"camera", "visibility", "restart", "restart vars", "restart audio",
		"move trig", "rotate trig", "scale trig", "follow trig", "adv follow", "player follow",
		"moving objects", "re-sectioning", "pre-visibility", "enter effects", "area effects",
		"color channels", "apply enter fx", "invisible blocks",
		"particle update", "particle drawing",
		"events/input", "object cleanup", "audio loading", "sprite prep"
	};
	constexpr int NC = Counter::CntCount;
	constexpr char const* kCntNames[NC] = {
		"objects moved", "re-section checks", "color lookups", "opacity lookups", "enter fx",
		"section changes", "invisible blocks", "moved multi-core",
		"particles", "particle systems", "particle draws", "page faults", "sprites in batches"
	};
	static_assert(sizeof(kCntNames) / sizeof(kCntNames[0]) == NC, "counter names out of sync");
	using Counts = std::array<double, NC>;
	static_assert(sizeof(kNames) / sizeof(kNames[0]) == N, "zone names out of sync");
	Counts g_cnt{};

	double msBetween(Clock::time_point a, Clock::time_point b) {
		return std::chrono::duration<double, std::milli>(b - a).count();
	}

	using Zones = std::array<double, N>;

	struct Section {
		double interval = 0, worst = 0;
		long frames = 0, missed = 0;
		Zones z{};
		Counts c{};
	};

	struct Spike {
		double ms = 0;
		float pct = 0;
		bool reset = false;
		Zones z{};
		Counts c{};
	};

	std::string counts(Counts const& c, double divide) {
		std::string out;
		for (int i = 0; i < NC; ++i) {
			double v = c[i] / divide;
			if (v < 0.5) continue;
			if (!out.empty()) out += ", ";
			out += fmt::format("{} {:.0f}", kCntNames[i], v);
		}
		return out.empty() ? "" : " | per frame: " + out;
	}

	bool g_on = false, g_inLevel = false, g_logicRan = false, g_haveLast = false;
	bool g_framing = false, g_resetThisFrame = false;

	// Exclusive-time stack.
	struct Entry { Zone z; Clock::time_point t; };
	std::array<Entry, 64> g_stack{};
	int g_sp = 0, g_overflow = 0;
	Zones g_cur{};

	std::array<Section, 10> g_sections{};
	std::array<Spike, 10> g_spikes{};
	Spike g_prev{};
	Clock::time_point g_lastStart{};
	Zones g_outside{};          // between-frame time since the last drawScene
	unsigned long g_lastFaults = 0;
	size_t g_peakWorkingSet = 0;

	unsigned long pageFaults() {
#ifdef _WIN32
		PROCESS_MEMORY_COUNTERS pmc{};
		if (!K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) return 0;
		g_peakWorkingSet = pmc.PeakWorkingSetSize;
		return pmc.PageFaultCount;
#else
		rusage ru{};
		if (getrusage(RUSAGE_SELF, &ru) != 0) return 0;
		g_peakWorkingSet = static_cast<size_t>(ru.ru_maxrss) * 1024; // KB on Linux/Android
		return static_cast<unsigned long>(ru.ru_minflt + ru.ru_majflt);
#endif
	}

	void noteSpike(Spike const& sp) {
		auto it = std::min_element(g_spikes.begin(), g_spikes.end(),
			[](Spike const& a, Spike const& b) { return a.ms < b.ms; });
		if (sp.ms > it->ms) *it = sp;
	}

	void resetAll() {
		g_sections = {};
		g_spikes = {};
		g_prev = {};
		g_haveLast = false;
		g_cur = {};
		g_cnt = {};
		g_outside = {};
	}

	std::string breakdown(Zones const& z, double divide, size_t maxItems, double minMs) {
		std::vector<std::pair<double, int>> items;
		for (int i = 0; i < N; ++i) {
			double v = z[i] / divide;
			if (v >= minMs) items.push_back({v, i});
		}
		std::sort(items.begin(), items.end(), [](auto& a, auto& b) { return a.first > b.first; });
		std::string out;
		for (size_t i = 0; i < items.size() && i < maxItems; ++i) {
			if (!out.empty()) out += ", ";
			out += fmt::format("{} {:.2f}", kNames[items[i].second], items[i].first);
		}
		return out.empty() ? "nothing measurable" : out;
	}

	void report(std::string const& name) {
		Section total;
		for (auto const& s : g_sections) {
			total.interval += s.interval;
			total.frames += s.frames;
			total.missed += s.missed;
			total.worst = std::max(total.worst, s.worst);
			for (int i = 0; i < N; ++i) total.z[i] += s.z[i];
			for (int i = 0; i < NC; ++i) total.c[i] += s.c[i];
		}
		if (total.frames < 60) { resetAll(); return; }

		auto line = [&](std::string const& label, Section const& s) {
			double n = static_cast<double>(s.frames);
			log::info(
				"Profiler [{}] {}: {:.0f} FPS, worst frame {:.2f} ms, {} frames missed 165 Hz | ms per frame: {}{}",
				name, label, 1000.0 * n / s.interval, s.worst, s.missed, breakdown(s.z, n, N, 0.01), counts(s.c, n)
			);
		};
		line("whole level", total);
		log::info("Profiler [{}] memory: peak {:.0f} MB in RAM (working set)", name, g_peakWorkingSet / (1024.0 * 1024.0));
		for (size_t i = 0; i < g_sections.size(); ++i) {
			if (g_sections[i].frames > 0) {
				line(fmt::format("{}-{}%", i * 10, i * 10 + 10), g_sections[i]);
			}
		}

		std::sort(g_spikes.begin(), g_spikes.end(),
			[](Spike const& a, Spike const& b) { return a.ms > b.ms; });
		for (auto const& sp : g_spikes) {
			if (sp.ms <= 0) continue;
			double tracked = 0;
			for (double v : sp.z) tracked += v;
			log::info(
				"Profiler [{}] slow frame at {:.0f}%: {:.2f} ms{} | {}, outside the frame {:.2f}{}",
				name, sp.pct, sp.ms, sp.reset ? " [restart]" : "",
				breakdown(sp.z, 1.0, 8, 0.05), std::max(0.0, sp.ms - tracked), counts(sp.c, 1.0)
			);
		}
		resetAll();
	}

	float currentPercent() {
		if (auto pl = PlayLayer::get()) return pl->getCurrentPercent();
		return 0.f;
	}
}

// Only the game thread is measured; pool workers never touch profiler state.
bool turbo::prof::active() { return g_on && g_framing && !turbo::onPoolWorker(); }

void turbo::prof::addOutside(Zone z, double ms) {
	if (g_on && g_inLevel && !g_framing && g_haveLast && !turbo::onPoolWorker()) g_outside[z] += ms;
}

void turbo::prof::enter(Zone z) {
	auto now = Clock::now();
	if (g_sp >= static_cast<int>(g_stack.size())) { ++g_overflow; return; }
	if (g_sp > 0) {
		auto& top = g_stack[g_sp - 1];
		g_cur[top.z] += msBetween(top.t, now);
	}
	g_stack[g_sp++] = {z, now};
}

void turbo::prof::count(Counter c, int n) {
	if (g_on && g_framing && !turbo::onPoolWorker()) g_cnt[c] += n;
}

void turbo::prof::leave() {
	if (g_overflow > 0) { --g_overflow; return; }
	if (g_sp == 0) return;
	auto now = Clock::now();
	auto& top = g_stack[g_sp - 1];
	g_cur[top.z] += msBetween(top.t, now);
	--g_sp;
	if (g_sp > 0) g_stack[g_sp - 1].t = now;
}

class $modify(TurboProfDirector, CCDirector) {
	void drawScene() {
		if (!g_on || !g_inLevel) {
			CCDirector::drawScene();
			g_haveLast = false;
			g_outside = {};
			return;
		}
		auto start = Clock::now();
		unsigned long const faults = pageFaults();
		unsigned long const faultsBetween = g_haveLast ? faults - g_lastFaults : 0;
		g_cur = {};
		g_cnt = {};
		g_sp = 0;
		g_overflow = 0;
		g_framing = true;
		enter(Zone::Render);
		CCDirector::drawScene();
		leave();
		g_framing = false;

		// Paused or menu frames aren't counted.
		if (!g_logicRan) { g_haveLast = false; g_outside = {}; return; }
		g_logicRan = false;

		float pct = currentPercent();
		if (g_haveLast) {
			double iv = msBetween(g_lastStart, start);
			int idx = std::clamp(static_cast<int>(pct / 10.f), 0, 9);
			auto& s = g_sections[idx];
			s.interval += iv;
			s.worst = std::max(s.worst, iv);
			if (iv > kRefreshMs) s.missed++;
			s.frames++;
			for (int i = 0; i < N; ++i) s.z[i] += g_cur[i] + g_outside[i];
			for (int i = 0; i < NC; ++i) s.c[i] += g_cnt[i];
			s.c[Counter::CntPageFaults] += faultsBetween;
			// The interval ending now belongs to the previous frame,
			// including what ran between that frame and this one.
			g_prev.ms = iv;
			for (int i = 0; i < N; ++i) g_prev.z[i] += g_outside[i];
			g_prev.c[Counter::CntPageFaults] += faultsBetween;
			noteSpike(g_prev);
		}
		g_outside = {};
		g_lastFaults = faults;
		g_prev = {0, pct, g_resetThisFrame, g_cur, g_cnt};
		g_resetThisFrame = false;
		g_lastStart = start;
		g_haveLast = true;
	}
};

class $modify(TurboProfScheduler, CCScheduler) {
	void update(float dt) {
		Scope s(Zone::Sched);
		CCScheduler::update(dt);
	}
};

class $modify(TurboProfGameLayer, GJBaseGameLayer) {
	void update(float dt) {
		if (g_on && typeinfo_cast<PlayLayer*>(this)) {
			g_inLevel = true;
			g_logicRan = true;
		}
		Scope s(Zone::Logic);
		GJBaseGameLayer::update(dt);
	}
	void processCommands(float dt, bool isHalfTick, bool isLastTick) {
		Scope s(Zone::Physics);
		GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
	}
	void processMoveActionsStep(float dt, bool visibleFrame) {
		Scope s(Zone::Moves);
		GJBaseGameLayer::processMoveActionsStep(dt, visibleFrame);
	}
	void processAreaActions(float dt, bool visibleFrame) {
		Scope s(Zone::Area);
		GJBaseGameLayer::processAreaActions(dt, visibleFrame);
	}
	void processDynamicObjectActions(int type, float dt) {
		Scope s(Zone::Dynamic);
		GJBaseGameLayer::processDynamicObjectActions(type, dt);
	}
	void updateParticles(float dt) {
		Scope s(Zone::Particles);
		GJBaseGameLayer::updateParticles(dt);
	}
	void updateShaderLayer(float dt) {
		Scope s(Zone::Shader);
		GJBaseGameLayer::updateShaderLayer(dt);
	}
	void updateLevelColors() {
		Scope s(Zone::Colors);
		GJBaseGameLayer::updateLevelColors();
	}
	void updateCamera(float dt) {
		Scope s(Zone::Camera);
		GJBaseGameLayer::updateCamera(dt);
	}
	void resetLevelVariables() {
		Scope s(Zone::ResetVars);
		GJBaseGameLayer::resetLevelVariables();
	}
	void resetAudio() {
		Scope s(Zone::ResetAudio);
		GJBaseGameLayer::resetAudio();
	}
};

class $modify(TurboProfPlayLayer, PlayLayer) {
	void updateVisibility(float dt) {
		Scope s(Zone::Vis);
		PlayLayer::updateVisibility(dt);
	}

	void resetLevel() {
		g_resetThisFrame = true;
		Scope s(Zone::Reset);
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
	g_on = turbo::ab::profilerWanted();
	log::info("Profiler: {}", g_on ? "on (detailed breakdown + slowest frames)" : "off");
}
