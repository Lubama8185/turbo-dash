#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <pdh.h>
#include <tlhelp32.h>

#include "abtest.hpp"
#include "limits.hpp"
#include "redirect.hpp"

#include <Geode/Geode.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cwchar>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <x86intrin.h>
#endif

using namespace geode::prelude;

namespace {
	// ---- threads ----
	struct Watched {
		HANDLE handle;
		DWORD id;
		std::string where; // module the thread started in
		ULONG64 last = 0;
		std::array<ULONG64, turbo::ab::kMaxVersions> cycles{};
	};
	std::vector<Watched> g_threads;
	std::array<ULONG64, turbo::ab::kMaxVersions> g_elapsed{};
	ULONG64 g_lastTsc = 0;
	int g_version = -1;
	int g_framesUntilScan = 0;

	std::string moduleOf(void* address) {
		HMODULE mod = nullptr;
		if (!address || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		                                    reinterpret_cast<LPCWSTR>(address), &mod)) return "?";
		wchar_t path[MAX_PATH]{};
		GetModuleFileNameW(mod, path, MAX_PATH);
		std::wstring w(path);
		if (auto s = w.find_last_of(L"\\/"); s != std::wstring::npos) w = w.substr(s + 1);
		std::string out;
		for (wchar_t c : w) out += c < 128 ? static_cast<char>(c) : '_';
		return out;
	}

	void closeThreads() {
		for (auto& t : g_threads) CloseHandle(t.handle);
		g_threads.clear();
	}

	// Slow (about a millisecond), so only done once, a moment into the level.
	void findThreads() {
		closeThreads();
		using QueryFn = LONG (NTAPI*)(HANDLE, int, void*, ULONG, ULONG*);
		auto const query = reinterpret_cast<QueryFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread"));
		HANDLE const snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
		if (snap == INVALID_HANDLE_VALUE) return;
		THREADENTRY32 e{};
		e.dwSize = sizeof(e);
		for (BOOL more = Thread32First(snap, &e); more; more = Thread32Next(snap, &e)) {
			if (e.th32OwnerProcessID != GetCurrentProcessId()) continue;
			HANDLE const h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, e.th32ThreadID);
			if (!h) continue;
			Watched t{h, e.th32ThreadID, "?"};
			void* start = nullptr;
			if (query && query(h, 9 /*ThreadQuerySetWin32StartAddress*/, &start, sizeof(start), nullptr) == 0) t.where = moduleOf(start);
			if (t.id == GetCurrentThreadId()) t.where = "GAME THREAD";
			g_threads.push_back(std::move(t));
		}
		CloseHandle(snap);
		// Keep the busiest ones: they have used the most CPU time so far.
		for (auto& t : g_threads) QueryThreadCycleTime(t.handle, &t.last);
		std::sort(g_threads.begin(), g_threads.end(), [](auto const& a, auto const& b) { return a.last > b.last; });
		while (g_threads.size() > 14) {
			CloseHandle(g_threads.back().handle);
			g_threads.pop_back();
		}
	}

	// ---- graphics card ----
	std::atomic<bool> g_measuring{false};
	std::mutex g_gpuMutex;
	double g_gpuGame = 0, g_gpuAll = 0;
	int g_gpuReadings = 0;
	double g_clockSum = 0, g_powerSum = 0;
	unsigned g_clockMax = 0;
	int g_clockReadings = 0, g_state = -1;
	bool g_gpuStarted = false;

	// NVIDIA only: clock speed, power and performance state (P0 = full speed).
	struct Nvml {
		void* device = nullptr;
		int (*clock)(void*, int, unsigned*) = nullptr;
		int (*maxClock)(void*, int, unsigned*) = nullptr;
		int (*power)(void*, unsigned*) = nullptr;
		int (*state)(void*, int*) = nullptr;

		void open() {
			auto const dll = LoadLibraryW(L"nvml.dll");
			if (!dll) return;
			auto const init = reinterpret_cast<int (*)()>(GetProcAddress(dll, "nvmlInit_v2"));
			auto const get = reinterpret_cast<int (*)(unsigned, void**)>(GetProcAddress(dll, "nvmlDeviceGetHandleByIndex_v2"));
			clock = reinterpret_cast<decltype(clock)>(GetProcAddress(dll, "nvmlDeviceGetClockInfo"));
			maxClock = reinterpret_cast<decltype(maxClock)>(GetProcAddress(dll, "nvmlDeviceGetMaxClockInfo"));
			power = reinterpret_cast<decltype(power)>(GetProcAddress(dll, "nvmlDeviceGetPowerUsage"));
			state = reinterpret_cast<decltype(state)>(GetProcAddress(dll, "nvmlDeviceGetPerformanceState"));
			if (!init || !get || !clock || !maxClock || init() != 0 || get(0, &device) != 0) device = nullptr;
		}
		void read() {
			if (!device) return;
			unsigned mhz = 0, top = 0, milliwatts = 0;
			int p = -1;
			if (clock(device, 0 /*graphics*/, &mhz) != 0) return;
			maxClock(device, 0, &top);
			if (power) power(device, &milliwatts);
			if (state) state(device, &p);
			std::lock_guard lock(g_gpuMutex);
			g_clockSum += mhz;
			g_powerSum += milliwatts / 1000.0;
			g_clockMax = top;
			g_state = p;
			++g_clockReadings;
		}
	};

	void gpuLoop() {
		Nvml nvml;
		nvml.open();
		auto const pdh = LoadLibraryW(L"pdh.dll");
		if (!pdh) return;
		auto const open = reinterpret_cast<decltype(&PdhOpenQueryW)>(GetProcAddress(pdh, "PdhOpenQueryW"));
		auto const add = reinterpret_cast<decltype(&PdhAddEnglishCounterW)>(GetProcAddress(pdh, "PdhAddEnglishCounterW"));
		auto const collect = reinterpret_cast<decltype(&PdhCollectQueryData)>(GetProcAddress(pdh, "PdhCollectQueryData"));
		auto const values = reinterpret_cast<decltype(&PdhGetFormattedCounterArrayW)>(GetProcAddress(pdh, "PdhGetFormattedCounterArrayW"));
		if (!open || !add || !collect || !values) return;
		PDH_HQUERY query = nullptr;
		PDH_HCOUNTER counter = nullptr;
		if (open(nullptr, 0, &query) != 0 || add(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter) != 0) return;
		std::wstring const mine = L"pid_" + std::to_wstring(GetCurrentProcessId()) + L"_";
		bool primed = false;
		std::vector<char> buffer;
		for (;;) {
			Sleep(1000);
			if (!g_measuring) { primed = false; continue; }
			nvml.read();
			if (collect(query) != 0) continue;
			if (!primed) { primed = true; continue; } // needs two readings
			DWORD size = 0, count = 0;
			values(counter, PDH_FMT_DOUBLE, &size, &count, nullptr);
			if (!size) continue;
			buffer.resize(size);
			auto items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
			if (values(counter, PDH_FMT_DOUBLE, &size, &count, items) != 0) continue;
			double game = 0, all = 0;
			for (DWORD i = 0; i < count; ++i) {
				if (!std::wcsstr(items[i].szName, L"engtype_3D")) continue;
				all += items[i].FmtValue.doubleValue;
				if (std::wcsstr(items[i].szName, mine.c_str())) game += items[i].FmtValue.doubleValue;
			}
			std::lock_guard lock(g_gpuMutex);
			g_gpuGame += game;
			g_gpuAll += all;
			++g_gpuReadings;
		}
	}

	// ---- OpenGL calls ----
	std::vector<std::pair<char const*, unsigned long long>> g_calls;

	template <int I, class F> struct Counted;
	template <int I, class R, class... A>
	struct Counted<I, R (__stdcall*)(A...)> {
		static inline R (__stdcall* real)(A...) = nullptr;
		static R __stdcall call(A... a) {
			++g_calls[I].second;
			return real(a...);
		}
	};
	using U = unsigned;
	using I = int;
	using Pf = float const*;
	using Pv = void const*;

	template <int N, class F>
	void countImport(HMODULE from, char const* name) {
		using C = Counted<N, F>;
		void* before = nullptr;
		g_calls.resize(std::max<size_t>(g_calls.size(), N + 1));
		g_calls[N].first = name;
		C::real = reinterpret_cast<F>(GetProcAddress(GetModuleHandleW(L"opengl32.dll"), name));
		if (!C::real) return;
		if (turbo::redirect(from, name, reinterpret_cast<void*>(&C::call), &before) && before) C::real = reinterpret_cast<F>(before);
	}
	template <int N, class F>
	void countGlew(HMODULE glew, char const* variable, char const* name) {
		using C = Counted<N, F>;
		g_calls.resize(std::max<size_t>(g_calls.size(), N + 1));
		g_calls[N].first = name;
		auto const slot = reinterpret_cast<F*>(GetProcAddress(glew, variable));
		if (!slot || !*slot) return;
		C::real = *slot;
		*slot = &C::call;
	}

	void countCalls() {
		auto const cocos = GetModuleHandleW(L"libcocos2d.dll");
		auto const glew = GetModuleHandleW(L"glew32.dll");
		if (!cocos || !glew) return;
		g_calls.reserve(32);
		countImport<0, void (__stdcall*)(U, I, I)>(cocos, "glDrawArrays");
		countImport<1, void (__stdcall*)(U, I, U, Pv)>(cocos, "glDrawElements");
		countImport<2, void (__stdcall*)(U)>(cocos, "glEnable");
		countImport<3, void (__stdcall*)(U)>(cocos, "glDisable");
		countImport<4, void (__stdcall*)(U, U)>(cocos, "glBlendFunc");
		countImport<5, void (__stdcall*)(U, U)>(cocos, "glBindTexture");
		countImport<6, void (__stdcall*)(U)>(cocos, "glClear");
		countGlew<7, void (__stdcall*)(U)>(glew, "__glewUseProgram", "glUseProgram");
		countGlew<8, void (__stdcall*)(I, I, unsigned char, Pf)>(glew, "__glewUniformMatrix4fv", "glUniformMatrix4fv");
		countGlew<9, void (__stdcall*)(I, float)>(glew, "__glewUniform1f", "glUniform1f");
		countGlew<10, void (__stdcall*)(I, float, float)>(glew, "__glewUniform2f", "glUniform2f");
		countGlew<11, void (__stdcall*)(I, float, float, float, float)>(glew, "__glewUniform4f", "glUniform4f");
		countGlew<12, void (__stdcall*)(I, I, Pf)>(glew, "__glewUniform4fv", "glUniform4fv");
		countGlew<13, void (__stdcall*)(U, U)>(glew, "__glewBindBuffer", "glBindBuffer");
		countGlew<14, void (__stdcall*)(U, ptrdiff_t, ptrdiff_t, Pv)>(glew, "__glewBufferSubData", "glBufferSubData");
		countGlew<15, void (__stdcall*)(U, ptrdiff_t, Pv, U)>(glew, "__glewBufferData", "glBufferData");
		countGlew<16, void (__stdcall*)(U, I, U, unsigned char, I, Pv)>(glew, "__glewVertexAttribPointer", "glVertexAttribPointer");
		countGlew<17, void (__stdcall*)(U)>(glew, "__glewActiveTexture", "glActiveTexture");
	}

	std::vector<std::string> describe() {
		std::vector<std::string> out;
		{
			std::lock_guard lock(g_gpuMutex);
			if (g_gpuReadings > 0) {
				out.push_back(fmt::format("graphics card: {:.0f}% busy with GD, {:.0f}% in total ({} readings)", g_gpuGame / g_gpuReadings,
				                          g_gpuAll / g_gpuReadings, g_gpuReadings));
			} else {
				out.push_back("graphics card: no reading");
			}
			if (g_clockReadings > 0) {
				out.push_back(fmt::format("graphics card speed: {:.0f} MHz on average (maximum {}), {:.0f} W, performance state P{}",
				                          g_clockSum / g_clockReadings, g_clockMax, g_powerSum / g_clockReadings, g_state));
			}
		}
		std::vector<std::pair<double, std::string>> rows;
		for (auto const& t : g_threads) {
			std::string line = fmt::format("thread {} ({}):", t.id, t.where);
			double top = 0;
			for (int v = 0; v < turbo::ab::kMaxVersions; ++v) {
				if (!g_elapsed[v]) continue;
				double const busy = 100.0 * static_cast<double>(t.cycles[v]) / static_cast<double>(g_elapsed[v]);
				top = std::max(top, busy);
				line += fmt::format(" version {} {:.0f}%", v, busy);
			}
			if (top >= 2) rows.push_back({top, line});
		}
		std::sort(rows.begin(), rows.end(), [](auto const& a, auto const& b) { return a.first > b.first; });
		for (auto const& r : rows) out.push_back(r.second + " busy");
		if (double const f = static_cast<double>(turbo::ab::g_drawCounts.frames); f > 0) {
			std::string line = "driver calls per frame:";
			for (auto const& [name, n] : g_calls) {
				if (name && n / f >= 0.05) line += fmt::format(" {} {:.1f},", name, n / f);
			}
			line.pop_back();
			out.push_back(line);
		}
		return out;
	}
}

void turbo::limits::begin() {
	{
		std::lock_guard lock(g_gpuMutex);
		g_gpuGame = g_gpuAll = 0;
		g_gpuReadings = 0;
		g_clockSum = g_powerSum = 0;
		g_clockReadings = 0;
	}
	g_elapsed = {};
	g_version = -1;
	g_framesUntilScan = 500;
	closeThreads();
	for (auto& c : g_calls) c.second = 0;
	if (!g_gpuStarted) {
		g_gpuStarted = true;
		std::thread(gpuLoop).detach();
	}
}

void turbo::limits::frame(int version) {
	g_measuring.store(version >= 0, std::memory_order_relaxed);
	if (g_framesUntilScan > 0 && version >= 0 && --g_framesUntilScan == 0) findThreads();
	if (version == g_version) return;
	// Everything since the last change belongs to the version that ends now.
	ULONG64 const tsc = __rdtsc();
	bool const count = g_version >= 0 && g_lastTsc && !g_threads.empty();
	if (count) g_elapsed[g_version] += tsc - g_lastTsc;
	for (auto& t : g_threads) {
		ULONG64 now = 0;
		if (!QueryThreadCycleTime(t.handle, &now)) continue;
		if (count && t.last) t.cycles[g_version] += now - t.last;
		t.last = now;
	}
	g_lastTsc = __rdtsc();
	g_version = version;
}

$on_mod(Loaded) {
	if (!turbo::ab::wanted()) return;
	queueInMainThread([] {
		countCalls();
		turbo::ab::g_extraReports.push_back(&describe);
	});
}
