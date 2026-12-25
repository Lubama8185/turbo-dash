#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "cpusample.hpp"
#include "stackwalk.hpp"

#include <Geode/Geode.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace {
	constexpr int kMaxFrames = 40;
	std::atomic<bool> g_on{false};
	std::atomic<int> g_version{0};
	bool g_started = false;
	HANDLE g_thread = nullptr;
	ULONG_PTR g_low = 0, g_high = 0;
	std::mutex g_mutex; // never held while the game thread is paused
	std::map<std::pair<int, std::vector<DWORD64>>, unsigned> g_counts;

	void loop() {
		std::array<DWORD64, kMaxFrames> at{}, starts{};
		for (;;) {
			Sleep(2);
			if (!g_on.load(std::memory_order_acquire)) continue;
			int const version = g_version.load(std::memory_order_relaxed);
			if (SuspendThread(g_thread) == static_cast<DWORD>(-1)) continue;
			int const n = turbo::captureStack(g_thread, g_low, g_high, at.data(), kMaxFrames, starts.data());
			ResumeThread(g_thread);
			if (n <= 0) continue;
			std::vector<DWORD64> key(starts.begin(), starts.begin() + n);
			std::lock_guard lock(g_mutex);
			++g_counts[{version, std::move(key)}];
		}
	}

	std::string describe(DWORD64 address) {
		HMODULE mod = nullptr;
		if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		                        reinterpret_cast<LPCWSTR>(address), &mod) || !mod) {
			return "?";
		}
		wchar_t path[MAX_PATH]{};
		GetModuleFileNameW(mod, path, MAX_PATH);
		std::wstring w(path);
		if (auto slash = w.find_last_of(L"\\/"); slash != std::wstring::npos) w = w.substr(slash + 1);
		std::string name;
		for (wchar_t c : w) name += c < 128 ? static_cast<char>(c) : '_';
		return fmt::format("{}+{:x}", name, address - reinterpret_cast<DWORD64>(mod));
	}
}

void turbo::sample::setRunning(bool on) {
	if (on && !g_started) {
		if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_thread,
		                     THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0)) return;
		GetCurrentThreadStackLimits(&g_low, &g_high);
		g_started = true;
		std::thread(loop).detach();
	}
	g_on.store(on && g_started, std::memory_order_release);
}

void turbo::sample::setVersion(int version) { g_version.store(version, std::memory_order_relaxed); }

void turbo::sample::clear() {
	std::lock_guard lock(g_mutex);
	g_counts.clear();
}

bool turbo::sample::save(std::wstring const& file, std::string const& title) {
	std::lock_guard lock(g_mutex);
	std::ofstream out{std::filesystem::path(file)};
	if (!out) return false;
	out << "# " << title << "\n";
	std::map<DWORD64, std::string> names;
	for (auto const& [key, count] : g_counts) {
		out << count << "," << key.first << ",";
		for (size_t i = 0; i < key.second.size(); ++i) {
			auto& name = names[key.second[i]];
			if (name.empty()) name = describe(key.second[i]);
			out << (i ? ";" : "") << name;
		}
		out << "\n";
	}
	return true;
}
