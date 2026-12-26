// "Test all features in one run" (off by default). Only for testing.
//
// Comparing features by playing a level several times is slow, and two runs
// with the same settings already differ by a few percent. This compares them
// inside one run instead: the game switches between versions every 15 ms
//   - all off
//   - all on
//   - only one feature on, for the features that run in every level
// and measures the average frame time of each. When you leave the level, the
// result is written to the log, and the raw measurements to a "turbo-test"
// .csv file in the same folder. With a macro (same input every attempt), the
// same spot in the level can then be compared across attempts.
//
// Switching always happens between two frames, on the game thread. The
// features give the same picture and the same physics either way, so nothing
// visible changes.
//
// Not covered, because they can't be switched while playing: Windows timer and
// priority settings, loading, audio and restart features. Low input delay
// frames is off during the test: it switches itself on and off with the FPS.
// The small cost of having the hooks installed is in every version, "all off"
// included.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "abtest.hpp"
#include "cpusample.hpp"
#include "loadtimer.hpp"
#include "limits.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>

using namespace geode::prelude;
using namespace turbo::ab;

namespace {
	using Clock = std::chrono::steady_clock;
	constexpr char const* kFeatureNames[FeatureCount] = {
		"Skip graphics driver waits", "Faster batch drawing", "Faster sprite drawing", "Faster visibility check",
		"Object moving (multi-core, prefetching, section skip)",
		"Multi-core particles", "Skip unchanged text", "Visible object prefetching"};
	// Already measured, or only active in special cases: these are tested as
	// part of "All on", which leaves more time for the others.
	constexpr bool kTestAlone[FeatureCount] = {false, false, false, false, true, false, false, false};
	constexpr size_t kMinRounds = 100;

	struct Version {
		std::string name;
		unsigned mask;
	};
	std::vector<Version> g_versions;
	Rounds g_rounds;
	unsigned g_allMask = 0, g_applied = 0;
	bool g_ready = false, g_haveLast = false;
	int g_attempt = 0;
	bool g_logicRan = false, g_restarted = false;
	Clock::time_point g_last{};

	void applyVersion(unsigned mask) {
		for (int f = 0; f < FeatureCount; ++f) {
			unsigned const bit = 1u << f;
			if ((g_allMask & bit) && ((mask ^ g_applied) & bit)) g_switches[f]((mask & bit) != 0);
		}
		g_applied = mask;
	}

	void prepare() {
		g_ready = true;
		int count = 0;
		for (int f = 0; f < FeatureCount; ++f) {
			if (g_switches[f]) { g_allMask |= 1u << f; ++count; }
		}
		g_applied = g_allMask; // features start switched on
		g_versions.push_back({"All off", 0});
		if (count > 1) g_versions.push_back({"All on", g_allMask});
		for (int f = 0; f < FeatureCount; ++f) {
			if (g_switches[f] && (kTestAlone[f] || count == 1)) g_versions.push_back({std::string("Only ") + kFeatureNames[f], 1u << f});
		}
		if (count == 0) log::warn("Feature test: no testable feature is turned on");
	}

	void beginLevel() {
		g_rounds.start(static_cast<int>(g_versions.size()), std::random_device{}());
		g_haveLast = false;
		g_attempt = 0;
		g_drawCounts = {};
		if (!turbo::loadtimer::g_sampling) turbo::sample::clear();
		turbo::limits::begin();
	}

	void saveFiles(std::string const& level) {
		wchar_t exe[MAX_PATH]{};
		GetModuleFileNameW(nullptr, exe, MAX_PATH);
		SYSTEMTIME t{};
		GetLocalTime(&t);
		auto const folder = std::filesystem::path(exe).parent_path() / "geode" / "logs";
		auto const stamp = fmt::format("{:04}-{:02}-{:02} {:02}.{:02}.{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
		if (!turbo::sample::save((folder / ("turbo-cpu " + stamp + ".csv")).wstring(), level)) {
			log::warn("Feature test: could not save the CPU samples");
		}
		std::ofstream out(folder / ("turbo-test " + stamp + ".csv"));
		if (!out) {
			log::warn("Feature test: could not save the raw measurements");
			return;
		}
		out << "# " << level << "\n";
		for (size_t v = 0; v < g_versions.size(); ++v) out << "# " << v << " = " << g_versions[v].name << "\n";
		out << "attempt,percent,version,ms,frames,worst\n";
		for (auto const& b : g_rounds.blocks()) {
			out << fmt::format("{},{:.3f},{},{:.5f},{},{:.3f}\n", b.attempt, b.percent, b.version, b.ms, b.frames, b.worst);
		}
		log::info("Feature test [{}]: raw measurements saved ({} blocks, {} attempts)", level, g_rounds.blocks().size(), g_attempt);
	}

	void report(std::string const& level) {
		size_t const total = g_rounds.rounds().size();
		if (total < kMinRounds) {
			log::info("Feature test [{}]: only {} rounds, need {}. Play a longer part of the level.", level, total, kMinRounds);
			return;
		}
		if (double const f = static_cast<double>(g_drawCounts.frames); f > 0 && g_drawCounts.draws > 0) {
			log::info("Feature test [{}] drawing per frame: {:.1f} batches, {:.0f} sprites, {:.0f} sprites uploaded", level,
			          g_drawCounts.draws / f, g_drawCounts.quads / f, g_drawCounts.uploaded / f);
		}
		for (auto more : g_extraReports) {
			for (auto const& line : more()) log::info("Feature test [{}] {}", level, line);
		}
		for (bool slowest : {false, true}) {
			size_t used = 0;
			auto const res = g_rounds.results(slowest, used);
			if (used < kMinRounds) continue;
			log::info("Feature test [{}] {}: {} rounds{}", level, slowest ? "heaviest quarter" : "whole run", used,
			          slowest ? std::string() : fmt::format(", {} dropped because of a stutter", g_rounds.dropped()));
			for (size_t v = 0; v < res.size(); ++v) {
				auto const& r = res[v];
				if (v == 0) {
					log::info("Feature test [{}]   {}: {:.0f} FPS, {:.4f} ms per frame", level, g_versions[v].name, 1000.0 / r.ms, r.ms);
					continue;
				}
				char const* verdict = r.pct + r.rangePct < 0 ? "SLOWER" : r.pct - r.rangePct > 0 ? "FASTER" : "no clear difference";
				log::info("Feature test [{}]   {}: {:+.1f}% FPS (+/- {:.1f}) -> {} | {:+.4f} ms per frame (+/- {:.4f})", level,
				          g_versions[v].name, r.pct, r.rangePct, verdict, r.diffMs, r.rangeMs);
			}
		}
	}

	void disableUnlessTesting(auto& self, std::initializer_list<char const*> names) {
		if (wanted()) return;
		for (auto name : names) {
			if (auto res = self.getHook(name); res.isOk()) res.unwrap()->setAutoEnable(false);
		}
	}
}

class $modify(TurboTestDirector, CCDirector) {
	static void onModify(auto& self) { disableUnlessTesting(self, {"cocos2d::CCDirector::drawScene"}); }
	void drawScene() {
		auto pl = PlayLayer::get();
		if (!pl || !g_ready || g_versions.size() < 2 || turbo::loadtimer::g_sampling) {
			g_haveLast = false;
			if (!turbo::loadtimer::g_sampling) turbo::sample::setRunning(false);
			CCDirector::drawScene();
			return;
		}
		auto const now = Clock::now();
		float const pct = pl->getCurrentPercent();
		// Only frames where the level was really running count.
		bool const counts = g_logicRan && !g_restarted && pct < 100.f;
		if (g_haveLast && counts) {
			g_rounds.frame(std::chrono::duration<double, std::milli>(now - g_last).count(), pct, g_attempt);
		} else {
			g_rounds.interrupt();
		}
		turbo::sample::setRunning(counts);
		turbo::sample::setVersion(g_rounds.current());
		++g_drawCounts.frames;
		turbo::limits::frame(counts ? g_rounds.current() : -1);
		g_logicRan = false;
		g_restarted = false;
		g_last = now;
		g_haveLast = true;
		applyVersion(g_versions[g_rounds.current()].mask);
		CCDirector::drawScene();
	}
};

class $modify(TurboTestLayer, GJBaseGameLayer) {
	static void onModify(auto& self) { disableUnlessTesting(self, {"GJBaseGameLayer::update"}); }
	void update(float dt) {
		g_logicRan = true;
		GJBaseGameLayer::update(dt);
	}
};

class $modify(TurboTestLevel, PlayLayer) {
	static void onModify(auto& self) {
		disableUnlessTesting(self, {"PlayLayer::setupHasCompleted", "PlayLayer::resetLevel", "PlayLayer::onQuit"});
	}
	void setupHasCompleted() {
		PlayLayer::setupHasCompleted();
		if (!g_ready) prepare();
		beginLevel();
	}
	void resetLevel() {
		g_restarted = true;
		++g_attempt;
		PlayLayer::resetLevel();
	}
	void onQuit() {
		if (g_ready && g_versions.size() > 1) {
			turbo::sample::setRunning(false);
			turbo::limits::frame(-1);
			auto const level = m_level ? std::string(m_level->m_levelName) : std::string("level");
			report(level);
			if (!g_rounds.blocks().empty()) saveFiles(level);
			beginLevel();
			applyVersion(g_allMask);
		}
		PlayLayer::onQuit();
	}
};

$on_mod(Loaded) {
	if (wanted()) log::info("Feature test: ON (switches versions every {:.0f} ms, profiler paused)", Rounds::kBlockMs);
}
