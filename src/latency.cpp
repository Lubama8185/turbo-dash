// Lower input delay: after each frame is handed to the GPU, wait for the GPU to
// finish it before starting the next one. This stops the driver from queueing
// up extra frames (each queued frame adds a frame of delay between your click
// and what you see). Looks identical; costs a little GPU throughput, which a
// modern card has plenty of for GD.
#include <Geode/Geode.hpp>
#include <Geode/modify/CCEGLView.hpp>

using namespace geode::prelude;

namespace {
	bool g_lowLatency = false;
}

class $modify(TurboLatencyView, CCEGLView) {
	void swapBuffers() {
		CCEGLView::swapBuffers();
		if (g_lowLatency) {
			glFinish();
		}
	}
};

$on_mod(Loaded) {
	g_lowLatency = Mod::get()->getSettingValue<bool>("low-latency-frames");
	log::info("Low input delay frames: {}", g_lowLatency ? "on" : "off");
}
