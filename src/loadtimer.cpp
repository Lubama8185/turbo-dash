// "Loading timer" (testing, off by default): how long does starting the game and
// opening a level take, and on what?
//
// Writes the times to the Geode log, and what the game thread was doing (about
// 500 samples a second) to turbo-load <what> <time>.csv next to it. Levels are
// opened alternately without and with "Faster level loading", so opening the
// same level a few times compares both.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "cpusample.hpp"
#include "loadtimer.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/DS_Dictionary.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/LoadingLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <chrono>
#include <filesystem>
#include <string>

using namespace geode::prelude;

bool turbo::loadtimer::g_sampling = false;

namespace {
	using Clock = std::chrono::steady_clock;

	bool wanted() { return Mod::get()->getSettingValue<bool>("loading-timer"); }

	void startSamples(int version) {
		turbo::sample::clear();
		turbo::sample::setVersion(version);
		turbo::loadtimer::g_sampling = true;
		turbo::sample::setRunning(true);
	}

	double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

	double fileTimeMs(FILETIME t) {
		return static_cast<double>((static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e4;
	}
	// How long the game thread really worked (as opposed to waited)
	double busyMs() {
		FILETIME created, ended, kernel, user;
		if (!GetThreadTimes(GetCurrentThread(), &created, &ended, &kernel, &user)) return 0;
		return fileTimeMs(kernel) + fileTimeMs(user);
	}
	double msSinceProcessStart() {
		FILETIME created, ended, kernel, user, now;
		if (!GetProcessTimes(GetCurrentProcess(), &created, &ended, &kernel, &user)) return 0;
		GetSystemTimePreciseAsFileTime(&now);
		return fileTimeMs(now) - fileTimeMs(created);
	}

	void saveSamples(std::string const& what) {
		turbo::sample::setRunning(false);
		SYSTEMTIME t;
		GetLocalTime(&t);
		auto const name = fmt::format("turbo-load {} {:04}-{:02}-{:02} {:02}.{:02}.{:02}.csv", what, t.wYear, t.wMonth, t.wDay,
		                              t.wHour, t.wMinute, t.wSecond);
		wchar_t exe[MAX_PATH]{};
		GetModuleFileNameW(nullptr, exe, MAX_PATH);
		auto const file = std::filesystem::path(exe).parent_path() / "geode" / "logs" / name;
		if (!turbo::sample::save(file.wstring(), what)) log::warn("Loading timer: couldn't save {}", name);
		turbo::sample::clear();
		turbo::loadtimer::g_sampling = false;
	}

	// ---- starting the game
	bool g_starting = false;
	double g_loadedAt = 0, g_menuMs = 0;
	int g_menuFrames = -1;

	// ---- opening a level
	struct Level {
		bool running = false, fast = false;
		Clock::time_point start, initDone;
		double busyAtStart = 0, prepare = 0, init = 0, create = 0, setup = 0, ready = 0;
		int calls = 0, frames = 0;
	} g_level;
	Clock::time_point g_pressed{};
	bool g_havePressed = false, g_nextFast = false;

	void startLevel() {
		if (g_level.running) return;
		g_level = {};
		g_level.running = true;
		g_level.fast = g_nextFast && Mod::get()->getSettingValue<bool>("fast-level-loading");
		g_nextFast = !g_nextFast;
		turbo::fastlevel::g_on = g_level.fast;
		g_level.start = Clock::now();
		g_level.busyAtStart = busyMs();
		startSamples(g_level.fast ? 1 : 0);
	}

	void onlyIfWanted(auto& self, std::initializer_list<char const*> names) {
		if (wanted()) return;
		for (auto name : names) {
			if (auto res = self.getHook(name); res.isOk()) res.unwrap()->setAutoEnable(false);
		}
	}
}

// Save files (needs the mod to load before the game reads them: "early-load")
class $modify(TurboTimerSaves, DS_Dictionary) {
	static void onModify(auto& self) { onlyIfWanted(self, {"DS_Dictionary::loadRootSubDictFromCompressedFile"}); }
	bool loadRootSubDictFromCompressedFile(char const* fileName, bool compressed) {
		double const at = msSinceProcessStart();
		auto const start = Clock::now();
		bool const ok = DS_Dictionary::loadRootSubDictFromCompressedFile(fileName, compressed);
		if (g_starting) log::info("Loading timer: [start] save file {} at {:.0f} ms, reading and unpacking took {:.0f} ms", fileName, at, msSince(start));
		return ok;
	}
};

class $modify(TurboTimerLoading, LoadingLayer) {
	static void onModify(auto& self) { onlyIfWanted(self, {"LoadingLayer::loadAssets"}); }
	void loadAssets() {
		int const step = m_loadStep;
		double const at = msSinceProcessStart();
		auto const start = Clock::now();
		LoadingLayer::loadAssets();
		if (g_starting && m_loadStep != step) {
			log::info("Loading timer: [start] step {} to {} at {:.0f} ms, took {:.1f} ms", step, m_loadStep - 1, at, msSince(start));
		}
	}
};

class $modify(TurboTimerMenu, MenuLayer) {
	static void onModify(auto& self) { onlyIfWanted(self, {"MenuLayer::init"}); }
	bool init() {
		auto const start = Clock::now();
		bool const ok = MenuLayer::init();
		if (g_starting && g_menuFrames < 0) {
			g_menuMs = msSince(start);
			g_menuFrames = 0;
		}
		return ok;
	}
};

class $modify(TurboTimerDirector, CCDirector) {
	static void onModify(auto& self) { onlyIfWanted(self, {"cocos2d::CCDirector::drawScene"}); }
	void drawScene() {
		CCDirector::drawScene();
		if (g_level.running) ++g_level.frames;
		if (g_starting && g_menuFrames >= 0 && ++g_menuFrames == 3) {
			g_starting = false;
			log::info("Loading timer: [start] main menu on screen {:.0f} ms after the program started: {:.0f} ms before this mod loaded, "
			          "{:.0f} ms after (of which creating the menu {:.0f} ms). Game thread worked {:.0f} ms",
			          msSinceProcessStart(), g_loadedAt, msSinceProcessStart() - g_loadedAt, g_menuMs, busyMs());
			saveSamples("start");
		}
	}
};

class $modify(TurboTimerInfo, LevelInfoLayer) {
	static void onModify(auto& self) { onlyIfWanted(self, {"LevelInfoLayer::onPlay", "LevelInfoLayer::playStep2"}); }
	void onPlay(CCObject* sender) {
		g_pressed = Clock::now();
		g_havePressed = true;
		LevelInfoLayer::onPlay(sender);
	}
	void playStep2() {
		startLevel();
		LevelInfoLayer::playStep2();
	}
};

class $modify(TurboTimerLevel, PlayLayer) {
	static void onModify(auto& self) {
		onlyIfWanted(self, {"PlayLayer::init", "PlayLayer::prepareCreateObjectsFromSetup", "PlayLayer::processCreateObjectsFromSetup",
		                    "PlayLayer::setupHasCompleted", "PlayLayer::onEnterTransitionDidFinish"});
	}
	bool init(GJGameLevel* level, bool dontCreateObjects) {
		startLevel(); // levels that weren't opened from an info page
		auto const start = Clock::now();
		bool const ok = PlayLayer::init(level, dontCreateObjects);
		g_level.init = msSince(start) - g_level.create; // some levels create their objects in here
		return ok;
	}
	void prepareCreateObjectsFromSetup(std::string& levelString) {
		auto const start = Clock::now();
		PlayLayer::prepareCreateObjectsFromSetup(levelString);
		g_level.prepare = msSince(start);
	}
	void processCreateObjectsFromSetup() {
		auto const start = Clock::now();
		PlayLayer::processCreateObjectsFromSetup();
		g_level.create += msSince(start);
		++g_level.calls;
	}
	void setupHasCompleted() {
		auto const start = Clock::now();
		PlayLayer::setupHasCompleted();
		g_level.setup = msSince(start);
		g_level.ready = msSince(g_level.start);
	}
	void onEnterTransitionDidFinish() {
		PlayLayer::onEnterTransitionDidFinish();
		if (!g_level.running) return;
		g_level.running = false;
		auto const& l = g_level;
		bool const pressed = g_havePressed && l.start - g_pressed < std::chrono::seconds(3) && l.start >= g_pressed;
		g_havePressed = false;
		auto const name = m_level ? std::string(m_level->m_levelName) : std::string("level");
		log::info("Loading timer: [{}] {} objects, faster level loading {}: ready after {:.0f} ms, playable after {:.0f} ms{}", name,
		          m_objects ? m_objects->count() : 0, l.fast ? "ON" : "off", l.ready, msSince(l.start),
		          pressed ? fmt::format(" (plus {:.0f} ms after pressing play)", std::chrono::duration<double, std::milli>(l.start - g_pressed).count())
		                  : std::string());
		log::info("Loading timer: [{}]   setting up {:.0f} ms (of which reading the level {:.0f} ms), creating objects {:.0f} ms, finishing {:.0f} ms, "
		          "{} frames drawn, game thread worked {:.0f} ms",
		          name, l.init, l.prepare, l.create - l.setup, l.setup, l.frames, busyMs() - l.busyAtStart);
		saveSamples("level");
	}
};

$on_mod(Loaded) {
	if (!wanted()) return;
	g_loadedAt = msSinceProcessStart();
	g_starting = true;
	log::info("Loading timer: ON. This mod loaded {:.0f} ms after the program started, game thread worked {:.0f} ms of that", g_loadedAt, busyMs());
	wchar_t appData[MAX_PATH]{};
	if (DWORD const n = GetEnvironmentVariableW(L"LOCALAPPDATA", appData, MAX_PATH); n > 0 && n < MAX_PATH) {
		auto const saves = std::filesystem::path(appData) / "GeometryDash";
		for (auto file : {"CCGameManager.dat", "CCLocalLevels.dat"}) {
			std::error_code ec;
			auto const size = std::filesystem::file_size(saves / file, ec);
			if (!ec) log::info("Loading timer: {} is {:.1f} MB", file, static_cast<double>(size) / 1e6);
		}
	}
	startSamples(0);
}
