// keep the song open across restarts.
//
// On every restart GD reopens the level's song (PlayLayer::prepareMusic ->
// FMODAudioEngine::loadMusic -> preloadMusic -> createStream) and then waits,
// doing nothing else, until FMOD has opened it. Songs are opened with
// FMOD_ACCURATETIME, which makes FMOD scan the whole file so seeking is exact,
// and that scan is the 18-30 ms freeze the stall sampler found.
//
// GD doesn't free a removed song right away: it goes into a "to release" list
// (FMODAudioEngine +0x610) that FMODAudioEngine::update empties later. While
// a level is open, this takes songs that GD opened through createStream back
// out of that list before they are freed, and when GD asks createStream for
// the same file again, hands back the already-open song instead of opening
// and scanning it again. The kept songs are freed when you leave the level.
//
// At most kMaxKept songs are kept. Only fully opened songs are kept.
#include <Geode/Geode.hpp>
#include <Geode/modify/FMODAudioEngine.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <deque>
#include <string>
#include <unordered_map>
#include <utility>

using namespace geode::prelude;

namespace {
	bool g_enabled = false;
	constexpr size_t kMaxKept = 3;
	constexpr size_t kReleaseList = 0x610; // FMODAudioEngine: std::vector<FMOD::Sound*> waiting to be released

	std::unordered_map<FMOD::Sound*, std::string> g_opened; // songs GD opened through createStream
	std::deque<std::pair<std::string, FMOD::Sound*>> g_kept;
	int g_reused = 0;

	struct SoundVector {
		FMOD::Sound** begin;
		FMOD::Sound** end;
		FMOD::Sound** capacity;
	};

	bool isReady(FMOD::Sound* sound) {
		FMOD_OPENSTATE state = FMOD_OPENSTATE_ERROR;
		if (sound->getOpenState(&state, nullptr, nullptr, nullptr) != FMOD_OK) return false;
		return state == FMOD_OPENSTATE_READY;
	}

	void releaseAllKept() {
		for (auto& [path, sound] : g_kept) sound->release();
		if (!g_kept.empty() || g_reused) {
			log::info("Keep song loaded: reused the open song {} times this level", g_reused);
		}
		g_kept.clear();
		g_opened.clear();
		g_reused = 0;
	}

	// Moves our songs out of GD's release list (before GD frees them).
	void keepFromReleaseList(FMODAudioEngine* engine) {
		auto& list = *reinterpret_cast<SoundVector*>(reinterpret_cast<char*>(engine) + kReleaseList);
		if (!list.begin || list.begin == list.end) return;
		FMOD::Sound** out = list.begin;
		for (FMOD::Sound** it = list.begin; it != list.end; ++it) {
			FMOD::Sound* sound = *it;
			auto found = g_opened.find(sound);
			if (found != g_opened.end() && isReady(sound)) {
				g_kept.emplace_back(std::move(found->second), sound);
				g_opened.erase(found);
				if (g_kept.size() > kMaxKept) {
					g_kept.front().second->release();
					g_kept.pop_front();
				}
				continue; // taken out of GD's list
			}
			// GD frees this one as usual; forget it so a reused address can't match.
			if (found != g_opened.end()) g_opened.erase(found);
			*out++ = sound;
		}
		list.end = out;
	}
}

class $modify(TurboSongCache, FMODAudioEngine) {
	FMOD::Sound* createStream(std::string path) {
		if (g_enabled && PlayLayer::get()) {
			for (auto it = g_kept.begin(); it != g_kept.end(); ++it) {
				if (it->first == path) {
					FMOD::Sound* sound = it->second;
					g_kept.erase(it);
					g_opened[sound] = path;
					++g_reused;
					return sound;
				}
			}
		}
		FMOD::Sound* sound = FMODAudioEngine::createStream(path);
		if (g_enabled && sound && PlayLayer::get()) g_opened[sound] = path;
		return sound;
	}

	void update(float dt) {
		if (g_enabled) {
			if (PlayLayer::get()) keepFromReleaseList(this);
			else if (!g_kept.empty() || !g_opened.empty()) releaseAllKept();
		}
		FMODAudioEngine::update(dt);
	}
};

class $modify(TurboSongCacheQuit, PlayLayer) {
	void onQuit() {
		PlayLayer::onQuit();
		if (g_enabled) releaseAllKept();
	}
};

$on_mod(Loaded) {
	g_enabled = Mod::get()->getSettingValue<bool>("keep-song");
	log::info("Keep song loaded on restart: {}", g_enabled ? "ON" : "off");
}
