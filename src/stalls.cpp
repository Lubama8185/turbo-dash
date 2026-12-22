// Profiler: stall sampler. Only measures.
//
// When a frame takes much longer than normal, the profiler can say which
// part of the frame was slow, but not what the game was actually doing,
// especially when the time is spent outside any timed zone (other mods,
// the graphics driver, Windows). This finds out directly:
//
// A background thread watches the game thread. If a frame is more than
// kStallMs late, it pauses the game thread for a few microseconds, reads
// where it is and the chain of functions that led there (the call stack),
// lets it continue, and writes that to the log as module+offset, e.g.
// "GeometryDash.exe+0x50de00 <- GeometryDash.exe+0x51b0b0 <- ...".
// Long stalls get up to kSamplesPerStall samples, a few ms apart.
//
// Only runs while the profiler is on and a level is open.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <Geode/Geode.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <array>
#include <atomic>
#include <string>
#include <thread>

using namespace geode::prelude;

namespace {
	constexpr double kStallMs = 12.0;       // first sample this long into a frame
	constexpr double kSampleEveryMs = 6.0;  // then every this often while still stuck
	constexpr int kSamplesPerStall = 4;
	constexpr int kMaxStallsLogged = 25;    // per level, to keep the log readable
	constexpr int kMaxFrames = 24;

	std::atomic<bool> g_running{false};
	std::atomic<bool> g_inLevel{false};    // level open AND finished loading
	std::atomic<bool> g_loaded{false};     // set when GD finishes setting the level up
	std::atomic<int> g_levelSerial{0};     // bumps each time a level finishes loading
	std::atomic<int64_t> g_frameStart{0};   // QueryPerformanceCounter at the last drawScene
	std::atomic<float> g_percent{0.f};
	HANDLE g_gameThread = nullptr;
	ULONG_PTR g_stackLow = 0, g_stackHigh = 0;
	int64_t g_qpcFreq = 1;

	int64_t qpcNow() {
		LARGE_INTEGER t;
		QueryPerformanceCounter(&t);
		return t.QuadPart;
	}
	double msSince(int64_t start) { return (qpcNow() - start) * 1000.0 / g_qpcFreq; }

	// Walks the paused thread's stack using the unwind tables every x64 module
	// has. Nothing here allocates memory or takes locks the paused thread
	// might be holding.
	int captureStack(HANDLE thread, DWORD64* out) {
		CONTEXT ctx{};
		ctx.ContextFlags = CONTEXT_FULL;
		if (!GetThreadContext(thread, &ctx)) return 0;
		int n = 0;
		for (; n < kMaxFrames && ctx.Rip; ++n) {
			out[n] = ctx.Rip;
			DWORD64 imageBase = 0;
			auto entry = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
			if (entry) {
				void* handlerData = nullptr;
				DWORD64 establisher = 0;
				RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, entry, &ctx, &handlerData, &establisher, nullptr);
			} else if (n == 0) {
				// Leaf function: the return address is right on top of the stack.
				if (ctx.Rsp < g_stackLow || ctx.Rsp + 8 > g_stackHigh) { ++n; break; }
				ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
				ctx.Rsp += 8;
			} else {
				++n; // code without unwind info (e.g. a hook trampoline): stop here
				break;
			}
			if (ctx.Rsp < g_stackLow || ctx.Rsp >= g_stackHigh) { ++n; break; }
		}
		return n;
	}

	std::string describe(DWORD64 address) {
		HMODULE mod = nullptr;
		if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		                        reinterpret_cast<LPCWSTR>(address), &mod) || !mod) {
			return fmt::format("0x{:x}", address);
		}
		wchar_t path[MAX_PATH]{};
		GetModuleFileNameW(mod, path, MAX_PATH);
		std::wstring w(path);
		auto slash = w.find_last_of(L"\\/");
		if (slash != std::wstring::npos) w = w.substr(slash + 1);
		std::string name(w.begin(), w.end()); // module names are ASCII
		return fmt::format("{}+0x{:x}", name, address - reinterpret_cast<DWORD64>(mod));
	}

	void samplerLoop() {
		int64_t sampledFrame = -1;
		int samplesThisStall = 0;
		double nextAt = kStallMs;
		int stallsLogged = 0;
		int serialSeen = 0;
		std::array<DWORD64, kMaxFrames> frames{};

		while (g_running.load(std::memory_order_relaxed)) {
			Sleep(1);
			if (int serial = g_levelSerial.load(std::memory_order_acquire); serial != serialSeen) {
				serialSeen = serial;
				stallsLogged = 0; // new level: new budget
			}
			if (!g_inLevel.load(std::memory_order_acquire) || stallsLogged >= kMaxStallsLogged) continue;
			int64_t const start = g_frameStart.load(std::memory_order_acquire);
			if (start == 0) continue;
			if (start != sampledFrame) {
				sampledFrame = start;
				samplesThisStall = 0;
				nextAt = kStallMs;
			}
			double const late = msSince(start);
			if (late < nextAt || samplesThisStall >= kSamplesPerStall) continue;
			// The frame may have just ended; make sure we're still in the same one.
			if (g_frameStart.load(std::memory_order_acquire) != start) continue;

			if (SuspendThread(g_gameThread) == static_cast<DWORD>(-1)) continue;
			int const n = captureStack(g_gameThread, frames.data());
			ResumeThread(g_gameThread);

			std::string chain;
			for (int i = 0; i < n; ++i) {
				if (i) chain += " <- ";
				chain += describe(frames[i]);
			}
			log::info("Stall sampler: frame {:.0f} ms late at {:.0f}% | {}", late, g_percent.load(), chain);
			if (samplesThisStall == 0) ++stallsLogged;
			++samplesThisStall;
			nextAt += kSampleEveryMs;
		}
	}
}

class $modify(TurboStallDirector, CCDirector) {
	static void onModify(auto& self) {
		if (Mod::get()->getSettingValue<bool>("profiler")) return;
		if (auto res = self.getHook("cocos2d::CCDirector::drawScene"); res.isOk()) res.unwrap()->setAutoEnable(false);
	}
	void drawScene() {
		if (!g_running.load(std::memory_order_relaxed)) {
			// First frame: remember the game thread and its stack bounds.
			DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_gameThread,
			                THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
			GetCurrentThreadStackLimits(&g_stackLow, &g_stackHigh);
			LARGE_INTEGER f;
			QueryPerformanceFrequency(&f);
			g_qpcFreq = f.QuadPart;
			g_running = true;
			std::thread(samplerLoop).detach();
		}
		auto pl = PlayLayer::get();
		if (!pl) g_loaded.store(false, std::memory_order_release);
		// Loading a level takes many slow frames on purpose; only watch once it's playable.
		g_inLevel.store(pl != nullptr && g_loaded.load(std::memory_order_acquire), std::memory_order_release);
		if (pl) g_percent.store(pl->getCurrentPercent(), std::memory_order_relaxed);
		g_frameStart.store(qpcNow(), std::memory_order_release);
		CCDirector::drawScene();
	}
};

class $modify(TurboStallLevel, PlayLayer) {
	void setupHasCompleted() {
		PlayLayer::setupHasCompleted();
		g_loaded.store(true, std::memory_order_release);
		g_levelSerial.fetch_add(1, std::memory_order_acq_rel);
	}
};
