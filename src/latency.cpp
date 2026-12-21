// Adaptive low input delay: only makes the CPU wait for the GPU after each
// frame when FPS is low (under ~500). At high FPS a queued frame is a fraction
// of a millisecond old, so waiting would only cost FPS.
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
	g_lowLatencySetting = Mod::get()->getSettingValue<bool>("low-latency-frames");
	log::info("Low input delay frames: {}", g_lowLatencySetting ? "adaptive (only below ~500 FPS)" : "off");
}
