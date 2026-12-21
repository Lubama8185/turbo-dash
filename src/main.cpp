// Turbo Dash: smoother Geometry Dash on Windows without changing how it looks or plays.
// Nothing here touches rendering or physics. It only changes how Windows
// schedules and powers the game, and works alongside Blaze and Bismuth.
#include <Geode/Geode.hpp>
#include <Geode/loader/Loader.hpp>
#include <Geode/loader/Mod.hpp>

#include <cstdlib>

#include "tweaks.hpp"

using namespace geode::prelude;

// ---- Blaze (faster loading) and Bismuth (faster rendering) ----
// They stay separate mods so they keep getting their own updates.
namespace {
	void reportCompanion(char const* id, char const* label) {
		if (Loader::get()->getLoadedMod(id)) {
			log::info("{}: active", label);
		} else {
			log::info("{}: not installed (install it from the Geode mod browser for more speed)", label);
		}
	}

	void keepBismuthFullQuality() {
		auto self = Mod::get();
		if (!self->getSettingValue<bool>("tune-bismuth")) return;
		// Only adjust Bismuth once, so a player who turns the option back on keeps it.
		if (self->getSavedValue<bool>("bismuth-tuned", false)) return;

		auto bismuth = Loader::get()->getLoadedMod("iliashdz.bismuth");
		if (!bismuth) return;

		// Sprite meshes make spike edges look jagged.
		bismuth->setSettingValue<bool>("enable_sprite_meshes", false);
		self->setSavedValue<bool>("bismuth-tuned", true);
		log::info("Bismuth: turned off sprite meshes (jagged spike edges); applies after a restart");
	}
}

$on_mod(Loaded) {
	// Runs on GD's main thread, which also renders and runs physics,
	// so the thread-level tweaks land on the right thread.
	auto mod = Mod::get();

	turbo::TweakOptions options;
	options.timerResolution     = mod->getSettingValue<bool>("timer-resolution");
	options.noPowerThrottling   = mod->getSettingValue<bool>("no-power-throttling");
	options.gameThreadPriority  = mod->getSettingValue<bool>("game-thread-priority");
	options.aboveNormalPriority = mod->getSettingValue<bool>("above-normal-priority");
	options.highPerformanceGpu  = mod->getSettingValue<bool>("high-performance-gpu");

	for (auto const& line : turbo::applyTweaks(options)) {
		log::info("{}", line);
	}
	std::atexit(turbo::releaseTweaks);

	reportCompanion("dankmeme.blaze", "Blaze");
	reportCompanion("iliashdz.bismuth", "Bismuth");
	keepBismuthFullQuality();
}
