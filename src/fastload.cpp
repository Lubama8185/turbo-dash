// Fast loading: instead of loading GD's sprite sheets and images one at a time,
// queue all of them at once on Async Load API's worker pool, which uses every
// CPU thread (decoding PNGs and parsing plists in parallel). GD's own loading
// steps then run as usual and find everything already in the texture cache,
// so the game ends up with exactly the same textures.
//
// GD also waits at least 10 ms (and one frame) between its loading steps, to
// move the progress bar. With "Faster startup" on (Windows), steps are run
// right after each other for up to 30 ms at a time instead.
#include <Geode/Geode.hpp>
#include <Geode/modify/LoadingLayer.hpp>
#include <AsyncLoad/Manager.hpp>
#include <AsyncLoad/TaskGroup.hpp>

#include <chrono>

using namespace geode::prelude;

namespace {
	bool fastLoadingWanted() {
		if (!Mod::get()->getSettingValue<bool>("fast-loading")) return false;
		// Blaze rewrites the loading screen itself; never run both at once.
		if (Loader::get()->isModLoaded("dankmeme.blaze")) {
			log::info("Fast loading: skipped because Blaze is handling loading");
			return false;
		}
		return true;
	}

	// Everything GD loads on its loading screen (GD 2.2091), plus a few
	// textures the main menu needs right after.
	constexpr char const* kSheets[] = {
		"GJ_GameSheet", "GJ_GameSheet02", "GJ_GameSheet03", "GJ_GameSheet04",
		"GJ_GameSheetEditor", "GJ_GameSheetGlow", "FireSheet_01", "GJ_ShopSheet",
		"GJ_ParticleSheet", "PixelSheet_01", "CCControlColourPickerSpriteSheet",
	};
	constexpr char const* kImages[] = {
		"smallDot.png", "square02_001.png", "GJ_gradientBG.png", "edit_barBG_001.png",
		"GJ_button_01.png", "slidergroove2.png", "GJ_square01.png", "GJ_square02.png",
		"GJ_square03.png", "GJ_square04.png", "GJ_square05.png", "gravityLine_001.png",
		"bigFont.png", "chatFont.png", "groundSquare_01_001.png", "square.png",
	};

	void preloadEverythingInParallel() {
		auto start = std::chrono::steady_clock::now();

		AsyncLoad::TaskGroup group;
		for (auto sheet : kSheets) {
			group.add(AsyncLoad::loadSpritesheet(sheet, [name = std::string(sheet)](auto result) {
				if (!result) log::warn("Fast loading: couldn't preload {}, GD will load it normally", name);
			}));
		}
		for (auto image : kImages) {
			// "Eager" returns an empty handle when the texture is already cached.
			auto handle = AsyncLoad::loadTextureEager(image, [name = std::string(image)](auto result) {
				if (!result) log::warn("Fast loading: couldn't preload {}, GD will load it normally", name);
			});
			if (handle) group.add(handle);
		}

		// Blocks the main thread, but it helps run tasks while waiting, and
		// texture uploads to the GPU must happen on this thread anyway.
		auto result = group.wait();

		auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - start
		).count();
		log::info(
			"Fast loading: preloaded {} sheets and images on all CPU threads in {} ms",
			result.results.size(), ms
		);
	}
}

class $modify(TurboLoadingLayer, LoadingLayer) {
	void loadAssets() {
		// Step 0 is the first real loading step (also after a texture reload).
		if (m_loadStep == 0 && fastLoadingWanted()) {
			preloadEverythingInParallel();
		}
		int before = m_loadStep;
		LoadingLayer::loadAssets();
#ifdef GEODE_IS_WINDOWS
		// Every step but the last ends by scheduling the next one. Do that one
		// now instead. The last one (14, opens the menu) is left to the game.
		constexpr int kLastStep = 14;
		if (!Mod::get()->getSettingValue<bool>("fast-saves")) return;
		auto const start = std::chrono::steady_clock::now();
		while (m_loadStep == before + 1 && m_loadStep < kLastStep &&
		       std::chrono::steady_clock::now() - start < std::chrono::milliseconds(30)) {
			CCDirector::sharedDirector()->getActionManager()->removeAllActionsFromTarget(this);
			before = m_loadStep;
			LoadingLayer::loadAssets();
		}
#endif
	}
};
