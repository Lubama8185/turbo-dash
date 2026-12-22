#pragma once
// Shared switch for "Memory prefetching (experimental)".
#include <Geode/loader/Mod.hpp>

namespace turbo::mem {
	inline bool g_prefetch = false;

	// Safe to call from any $on_mod(Loaded); the order between files isn't fixed.
	inline bool loadPrefetch() {
		g_prefetch = geode::Mod::get()->getSettingValue<bool>("memory-prefetch");
		return g_prefetch;
	}
}
