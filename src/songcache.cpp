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
//
// A song that has played before isn't quite like a fresh one, so:
//   - Playing it again makes FMOD rewind it in the background, and until that
//     is done, seeking fails with FMOD_ERR_NOTREADY. GD seeks right after
//     loadMusic and ignores the error, so the song would start from 0:00.
//     loadMusic below waits for the rewind (about 10 ms) before returning.
//   - Loop points set while it played stick to it, so songs with changed loop
//     points aren't kept.
//   - Song triggers open their song in the background without freezing the
//     game (preloadMusic with noRelease = true). There is nothing to gain
//     there, so those songs are neither kept nor reused.
#include <Geode/Geode.hpp>
#include <Geode/modify/FMODAudioEngine.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <chrono>
#include <deque>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

using namespace geode::prelude;

namespace {
	bool g_enabled = false;
	constexpr size_t kMaxKept = 3;
	constexpr size_t kReleaseList = 0x610; // FMODAudioEngine: std::vector<FMOD::Sound*> waiting to be released

	std::unordered_map<FMOD::Sound*, std::string> g_opened; // songs GD opened through createStream
	std::deque<std::pair<std::string, FMOD::Sound*>> g_kept;
	std::unordered_set<FMOD::Sound*> g_needsRewind; // handed back, not started again yet (compared only, never used)
	bool g_backgroundOpen = false; // inside preloadMusic for a song trigger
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

	bool hasDefaultLoop(FMOD::Sound* sound) {
		unsigned length = 0, start = 0, end = 0;
		if (sound->getLength(&length, FMOD_TIMEUNIT_PCM) != FMOD_OK || length == 0) return false;
		if (sound->getLoopPoints(&start, FMOD_TIMEUNIT_PCM, &end, FMOD_TIMEUNIT_PCM) != FMOD_OK) return false;
		return start == 0 && end == length - 1;
	}

	// Waits until FMOD can seek in the song again. Normally about 10 ms.
	void waitForRewind(FMOD::Sound* sound) {
		auto const giveUp = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
		for (;;) {
			FMOD_OPENSTATE state = FMOD_OPENSTATE_ERROR;
			if (sound->getOpenState(&state, nullptr, nullptr, nullptr) != FMOD_OK) return;
			if (state == FMOD_OPENSTATE_READY || state == FMOD_OPENSTATE_ERROR || state == FMOD_OPENSTATE_PLAYING) return;
			if (std::chrono::steady_clock::now() > giveUp) {
				log::warn("Keep song loaded: the song took too long to rewind");
				return;
			}
			std::this_thread::yield();
		}
	}

	void releaseAllKept() {
		for (auto& [path, sound] : g_kept) sound->release();
		if (!g_kept.empty() || g_reused) {
			log::info("Keep song loaded: reused the open song {} times this level", g_reused);
		}
		g_kept.clear();
		g_opened.clear();
		g_needsRewind.clear();
		g_reused = 0;
	}

	// Moves our songs out of GD's release list (before GD frees them).
	void keepFromReleaseList(FMODAudioEngine* engine) {
		auto& list = *reinterpret_cast<SoundVector*>(reinterpret_cast<char*>(engine) + kReleaseList);
		if (!list.begin || list.begin == list.end) return;
		FMOD::Sound** out = list.begin;
		for (FMOD::Sound** it = list.begin; it != list.end; ++it) {
			FMOD::Sound* sound = *it;
			g_needsRewind.erase(sound);
			auto found = g_opened.find(sound);
			if (found != g_opened.end() && isReady(sound) && hasDefaultLoop(sound)) {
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
	FMOD::Sound* preloadMusic(std::string path, bool noRelease, int musicID) {
		bool const before = g_backgroundOpen;
		g_backgroundOpen = noRelease;
		auto sound = FMODAudioEngine::preloadMusic(path, noRelease, musicID);
		g_backgroundOpen = before;
		return sound;
	}

	void loadMusic(std::string path, float speed, float unknown, float volume, bool shouldLoop, int musicID, int channelID, bool dontReset) {
		FMODAudioEngine::loadMusic(path, speed, unknown, volume, shouldLoop, musicID, channelID, dontReset);
		if (g_needsRewind.empty()) return;
		auto music = m_fmodMusic.find(musicID);
		if (music == m_fmodMusic.end() || !music->second.m_sound) return;
		// GD seeks to the start time right after this returns.
		if (g_needsRewind.erase(music->second.m_sound)) waitForRewind(music->second.m_sound);
	}

	FMOD::Sound* createStream(std::string path) {
		bool const useCache = g_enabled && !g_backgroundOpen && PlayLayer::get();
		if (useCache) {
			for (auto it = g_kept.begin(); it != g_kept.end(); ++it) {
				if (it->first == path) {
					FMOD::Sound* sound = it->second;
					g_kept.erase(it);
					g_opened[sound] = path;
					g_needsRewind.insert(sound);
					++g_reused;
					return sound;
				}
			}
		}
		FMOD::Sound* sound = FMODAudioEngine::createStream(path);
		if (useCache && sound) g_opened[sound] = path;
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
