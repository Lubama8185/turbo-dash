// Faster level loading (GD 2.2091, Windows).
//
// When a level is opened from its info page, GD creates its objects in 10 to
// 100 portions and draws a whole frame between two portions. With VSync or an
// FPS cap that is mostly waiting: up to 100 frames, 0.6 s at 165 FPS. This
// creates portions for up to 33 ms before the next frame is drawn, so the
// progress bar still moves. The same portions run in the same order.
#include "loadtimer.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <chrono>

using namespace geode::prelude;

bool turbo::fastlevel::g_on = false;

namespace {
	// PlayLayer: share of the objects created so far. The game's own loops stop at 1.
	constexpr size_t kProgress = 0x32e4;

	bool wanted() { return Mod::get()->getSettingValue<bool>("fast-level-loading"); }
}

class $modify(TurboFastLevel, PlayLayer) {
	static void onModify(auto& self) {
		if (wanted()) return;
		if (auto res = self.getHook("PlayLayer::processCreateObjectsFromSetup"); res.isOk()) res.unwrap()->setAutoEnable(false);
	}

	void processCreateObjectsFromSetup() {
		PlayLayer::processCreateObjectsFromSetup();
		if (!turbo::fastlevel::g_on) return;
		auto const& progress = *reinterpret_cast<float const*>(reinterpret_cast<char const*>(this) + kProgress);
		auto const start = std::chrono::steady_clock::now();
		while (progress < 1.f && std::chrono::steady_clock::now() - start < std::chrono::milliseconds(33)) {
			PlayLayer::processCreateObjectsFromSetup();
		}
	}
};

$on_mod(Loaded) {
	turbo::fastlevel::g_on = wanted();
	log::info("Faster level loading: {}", wanted() ? "ON" : "off");
}
