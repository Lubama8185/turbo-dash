// Low input delay (off by default): makes the CPU wait for the GPU after each
// frame when FPS is low (under ~500). Testing showed it costs a lot of speed
// when the CPU is the bottleneck, so it is opt-in.
// Also times swapBuffers for the profiler ("present").
#include "abtest.hpp"
#include "prof.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCEGLView.hpp>

#include <chrono>

using namespace geode::prelude;

namespace {
	using Clock = std::chrono::steady_clock;
	bool g_lowLatencySetting = false;
	bool g_lowLatencyActive = false;
	double g_avgFrameMs = 0.0;
	Clock::time_point g_lastSwap{};
}

class $modify(TurboFrameView, CCEGLView) {
	void swapBuffers() {
		turbo::prof::Scope scope(turbo::prof::Zone::Present);
		CCEGLView::swapBuffers();
		if (!g_lowLatencySetting) return;

		auto now = Clock::now();
		if (g_lastSwap != Clock::time_point{}) {
			double ms = std::chrono::duration<double, std::milli>(now - g_lastSwap).count();
			g_avgFrameMs = g_avgFrameMs == 0.0 ? ms : g_avgFrameMs * 0.95 + ms * 0.05;
			// Turn on below ~450 FPS, off above ~550 FPS (gap avoids flickering on/off).
			if (!g_lowLatencyActive && g_avgFrameMs > 2.2) g_lowLatencyActive = true;
			else if (g_lowLatencyActive && g_avgFrameMs < 1.8) g_lowLatencyActive = false;
		}
		g_lastSwap = now;

		if (g_lowLatencyActive) glFinish();
	}
};

$on_mod(Loaded) {
	// Off during the feature test: it switches itself with the FPS, which
	// would drown out the differences being measured.
	g_lowLatencySetting = Mod::get()->getSettingValue<bool>("low-latency-frames") && !turbo::ab::wanted();
	log::info("Low input delay frames: {}", g_lowLatencySetting ? "adaptive (only below ~500 FPS)" : "off");
}
