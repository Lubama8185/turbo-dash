// Faster startup: unpack the save files on other CPU cores (GD 2.2091, Windows).
//
// GD reads CCGameManager.dat and CCLocalLevels.dat one after the other on its
// main thread before the window is ready, and unpacking them (decrypt, base64,
// gunzip) takes a good part of the start when they are big. This mod loads
// before that ("early-load") and unpacks both at once in the background.
//
// Your save is safe: the files are only ever read here. When GD unpacks a file,
// it gets the prepared text only if the bytes GD itself just read are exactly
// the ones that were unpacked, and only if the checksum inside the file was
// right. Anything else runs GD's own code.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "savecodec.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/ZipUtils.hpp>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace geode::prelude;

namespace {
	struct Job {
		std::filesystem::path file;
		size_t size = 0;
		std::vector<uint8_t> raw;
		std::string text;
		bool good = false;
		double ms = 0;
		std::thread thread; // everything above belongs to it until joined
	};
	std::vector<std::unique_ptr<Job>> g_jobs; // main thread only

	bool wanted() { return Mod::get()->getSettingValue<bool>("fast-saves"); }

	double msSince(std::chrono::steady_clock::time_point t) {
		return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
	}

	void run(Job& job, turbo::save::Zlib zlib) {
		auto const start = std::chrono::steady_clock::now();
		try {
			std::ifstream in(job.file, std::ios::binary);
			job.raw.resize(job.size);
			if (in.read(reinterpret_cast<char*>(job.raw.data()), static_cast<std::streamsize>(job.size))) {
				job.good = turbo::save::unpack(zlib, job.raw.data(), job.raw.size(), job.text);
			}
		} catch (...) { // out of memory: leave it to the game
			job.good = false;
		}
		job.ms = msSince(start);
	}

	void dropAll() {
		for (auto& job : g_jobs) {
			if (job->thread.joinable()) job->thread.join();
		}
		g_jobs.clear();
	}

	// The prepared text for exactly these bytes, if there is one
	bool take(unsigned char const* data, int size, std::string& out) {
		for (auto it = g_jobs.begin(); it != g_jobs.end(); ++it) {
			if ((*it)->size != static_cast<size_t>(size)) continue;
			auto const start = std::chrono::steady_clock::now();
			auto job = std::move(*it);
			g_jobs.erase(it);
			job->thread.join();
			double const waited = msSince(start);
			auto const name = job->file.filename().string();
			if (!job->good || std::memcmp(job->raw.data(), data, job->size) != 0) {
				log::info("Faster startup: {} left to the game ({})", name, job->good ? "it changed meanwhile" : "not in the usual format");
				return false;
			}
			out = std::move(job->text);
			log::info("Faster startup: {} unpacked in the background in {:.0f} ms, the game waited {:.0f} ms for it", name, job->ms, waited);
			return true;
		}
		return false;
	}
}

class $modify(TurboFastSaves, ZipUtils) {
	static void onModify(auto& self) {
		if (wanted()) return;
		if (auto res = self.getHook("cocos2d::ZipUtils::decompressString2"); res.isOk()) res.unwrap()->setAutoEnable(false);
	}

	static std::string decompressString2(unsigned char* data, bool encrypted, int size, int key) {
		if (!g_jobs.empty() && data && size > 0 && encrypted && key == turbo::save::kKey) {
			std::string text;
			if (take(data, size, text)) return text;
		}
		return ZipUtils::decompressString2(data, encrypted, size, key);
	}
};

$on_mod(Loaded) {
	if (!wanted()) {
		log::info("Faster startup: off");
		return;
	}
	auto const dll = GetModuleHandleW(L"zlib1.dll");
	wchar_t appData[MAX_PATH]{};
	DWORD const n = GetEnvironmentVariableW(L"LOCALAPPDATA", appData, MAX_PATH);
	turbo::save::Zlib zlib;
	if (dll) {
		zlib.init = reinterpret_cast<decltype(zlib.init)>(GetProcAddress(dll, "inflateInit2_"));
		zlib.inflate = reinterpret_cast<decltype(zlib.inflate)>(GetProcAddress(dll, "inflate"));
		zlib.end = reinterpret_cast<decltype(zlib.end)>(GetProcAddress(dll, "inflateEnd"));
	}
	if (!zlib || n == 0 || n >= MAX_PATH) {
		log::warn("Faster startup: zlib or the save folder wasn't found, using the game's own code");
		return;
	}
	auto const folder = std::filesystem::path(appData) / "GeometryDash";
	for (auto name : {"CCGameManager.dat", "CCLocalLevels.dat"}) {
		std::error_code ec;
		auto const size = std::filesystem::file_size(folder / name, ec);
		if (ec || size < 256 * 1024 || size > 0x7fffffff) continue; // small ones take no time
		auto job = std::make_unique<Job>();
		job->file = folder / name;
		job->size = static_cast<size_t>(size);
		job->thread = std::thread([p = job.get(), zlib] { run(*p, zlib); });
		g_jobs.push_back(std::move(job));
	}
	log::info("Faster startup: unpacking {} save files in the background", g_jobs.size());
	// By the first frame the game has read its saves. Free what it didn't use.
	queueInMainThread([] { dropAll(); });
}
