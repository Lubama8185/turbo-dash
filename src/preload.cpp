// Load the level's sound effects before it starts.
//
// GD loads an SFX trigger's sound the first time the trigger fires, which can
// freeze the game for a moment mid-level. GD does have its own preload pass
// (GJBaseGameLayer::processSFXObjects), but it only covers SFX triggers whose
// creator ticked "Pre Load", and stops after 2 minutes of audio in total.
//
// After the level finishes setting up, this loads every SFX trigger's sound
// into GD's own sound cache (FMODAudioEngine::preloadEffect, the same call
// GD's preload uses). GD only empties that cache when you leave the level, so
// it survives deaths, restarts and start-position changes.
//
// Order: sounds from the start position onward first (in level order), then
// the ones before it, so with a start position the part you'll actually play
// is covered first if the size limit is reached.
//
// Song triggers stream their song from disk instead of loading it, so for
// those the files are only read once on a background thread. That puts them
// in Windows' file cache so starting the stream is quick. GD's own state
// isn't touched.
#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

using namespace geode::prelude;

namespace {
	bool g_enabled = false;

	// 2.2091 layout, the same fields GD's own preload pass reads
	constexpr size_t kLevelObjects = 0xdd0;  // GJBaseGameLayer: CCArray* of all level objects
	constexpr size_t kObjectID = 0x40c;      // GameObject: object type ID
	constexpr size_t kSoundID = 0x760;       // SFXTriggerGameObject::m_soundID (song ID for song triggers)
	constexpr int kSFXTrigger = 3602;
	constexpr int kSongTrigger = 1934;

	// GD stops at 2 minutes; we allow 10 minutes of sound effects
	// (roughly 100 MB of RAM at most).
	constexpr int kMaxTotalMs = 10 * 60 * 1000;

	template <class T>
	T& at(void* base, size_t offset) {
		return *reinterpret_cast<T*>(reinterpret_cast<char*>(base) + offset);
	}

	bool fileExists(std::string const& path) {
		std::error_code ec;
		return !path.empty() && std::filesystem::is_regular_file(std::filesystem::path(path), ec);
	}

	void warmFilesInBackground(std::vector<std::string> paths) {
		if (paths.empty()) return;
		std::thread([paths = std::move(paths)] {
			std::vector<char> buffer(1 << 20);
			for (auto const& path : paths) {
				std::ifstream file(std::filesystem::path(path), std::ios::binary);
				while (file.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || file.gcount() > 0) {}
			}
		}).detach();
	}

	struct SoundRef {
		int id;
		float x;
	};
}

class $modify(TurboAudioPreload, PlayLayer) {
	void setupHasCompleted() {
		PlayLayer::setupHasCompleted();
		if (g_enabled) preloadLevelAudio();
	}

	void preloadLevelAudio() {
		auto objects = at<CCArray*>(this, kLevelObjects);
		if (!objects) return;
		auto const started = std::chrono::steady_clock::now();

		float const startX = m_startPosObject ? m_startPosObject->getPositionX() : -1e30f;
		std::vector<SoundRef> sfx;
		std::vector<int> songs;
		for (auto obj : CCArrayExt<GameObject*>(objects)) {
			if (!obj) break; // GD's own loop stops at the first empty slot too
			int const type = at<int>(obj, kObjectID);
			if (type != kSFXTrigger && type != kSongTrigger) continue;
			int const id = at<int>(obj, kSoundID);
			if (id <= 0) continue;
			if (type == kSFXTrigger) sfx.push_back({id, obj->getPositionX()});
			else songs.push_back(id);
		}

		std::stable_sort(sfx.begin(), sfx.end(), [&](SoundRef const& a, SoundRef const& b) {
			bool const aAhead = a.x >= startX, bAhead = b.x >= startX;
			if (aAhead != bAhead) return aAhead;
			return a.x < b.x;
		});

		auto music = MusicDownloadManager::sharedState();
		auto engine = FMODAudioEngine::sharedEngine();
		std::unordered_set<int> seen;
		int loaded = 0, missing = 0, totalMs = 0;
		bool capped = false;
		for (auto const& ref : sfx) {
			if (!seen.insert(ref.id).second) continue;
			std::string path = music->pathForSFX(ref.id);
			if (!fileExists(path)) {
				++missing; // not downloaded: left to GD, as before
				continue;
			}
			if (auto sound = engine->preloadEffect(path)) {
				totalMs += std::max(0, sound->m_length);
				++loaded;
			}
			if (totalMs >= kMaxTotalMs) {
				capped = true;
				break;
			}
		}

		std::vector<std::string> songPaths;
		std::unordered_set<int> seenSongs;
		for (int id : songs) {
			if (!seenSongs.insert(id).second) continue;
			std::string path = music->pathForSong(id);
			if (fileExists(path)) songPaths.push_back(std::move(path));
		}
		size_t const songCount = songPaths.size();
		warmFilesInBackground(std::move(songPaths));

		double const ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
		if (loaded || missing || songCount) {
			log::info("Audio preload: {} sound effects ({:.0f} s of audio) in {:.0f} ms{}{}, {} songs warming in the background",
			          loaded, totalMs / 1000.0, ms,
			          missing ? fmt::format(", {} not downloaded", missing) : std::string(),
			          capped ? ", stopped at the 10 minute limit" : "",
			          songCount);
		}
	}
};

$on_mod(Loaded) {
	g_enabled = Mod::get()->getSettingValue<bool>("preload-audio");
	log::info("Load level audio first: {}", g_enabled ? "on" : "off");
}
