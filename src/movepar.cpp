// multi-core object moving.
//
// GJBaseGameLayer::moveObjects (GD 2.2091, win 0x3368d0) does, per object:
//   1. once per frame: remember the previous position and set two flags
//   2. add dx / dy to the object's position (doubles)
//   3. set two "position changed" flags
//   4. re-file the object into its level section (virtual call, shared data)
// and finally one more virtual call for the whole array.
//
// Steps 1-3 only touch the object itself, so for big groups they are split
// across all CPU threads. Step 4 changes shared section lists, so it runs
// afterwards on the main thread in the original order. The helpers already
// check which objects changed section (that only reads the object), so the
// main thread only visits those few. Small groups, or when the setting is
// off, use the game's own function.
//
// The field offsets below were read from the 2.2091 disassembly; this file
// must be re-checked for any other GD version.
#include "abtest.hpp"
#include "memopt.hpp"
#include "pool.hpp"
#include "prof.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
#include <cstring>
#include <emmintrin.h>
#include <xmmintrin.h>

using namespace geode::prelude;
using namespace turbo::prof;

namespace {
	bool g_parallel = false;
	bool g_active = true; // only turned off by the feature test
	constexpr size_t kMinObjects = 2048;  // below this, threading costs more than it saves
	constexpr size_t kChunk = 512;

	template <class T>
	T& field(void* base, size_t offset) {
		return *reinterpret_cast<T*>(reinterpret_cast<char*>(base) + offset);
	}

	// GameObject fields (2.2091)
	constexpr size_t kObjPosX = 0x3b8;        // double
	constexpr size_t kObjPosY = 0x3c0;        // double
	constexpr size_t kObjLastX = 0x4d0;       // float
	constexpr size_t kObjLastY = 0x4d4;       // float
	constexpr size_t kObjLastStamp = 0x4dc;   // int
	constexpr size_t kObjSkipLast = 0x512;    // bool
	constexpr size_t kObjLockX = 0x2c8;       // bool: X movement ignored
	constexpr size_t kObjLastFlags = 0x368;   // two bools, set to 1
	constexpr size_t kObjMovedFlags = 0x351;  // two bools, set to 1
	// GJBaseGameLayer fields / vtable slots (2.2091)
	constexpr size_t kLayerStamp = 0x3e0;     // int, current frame stamp
	constexpr size_t kLayerMoveCount = 0x3824;// int, running count of moved objects
	constexpr size_t kVtSection = 0x4c0;      // void(GJBaseGameLayer*, GameObject*)
	constexpr size_t kVtAfterArray = 0x4c8;   // void(GJBaseGameLayer*, CCArray*)

	// Memory prefetching: object fields are spread over ~7 cache lines per
	// object and objects are scattered in memory, so the CPU's own prefetcher
	// can't guess them. We ask for the lines of an object a few places ahead
	// while working on the current one, so the waits overlap.
	constexpr size_t kAhead = 8;
	constexpr size_t kMinPrefetch = 64; // smaller groups: game's own function
	inline void prefetchMoveLines(void* obj) {
		auto p = static_cast<char const*>(obj);
		_mm_prefetch(p + 0x240, _MM_HINT_T0); // section indices (0x278/0x27c)
		_mm_prefetch(p + 0x280, _MM_HINT_T0); // 0x2c8
		_mm_prefetch(p + 0x340, _MM_HINT_T0); // 0x351, 0x368
		_mm_prefetch(p + 0x380, _MM_HINT_T0); // posX 0x3b8
		_mm_prefetch(p + 0x3c0, _MM_HINT_T0); // posY 0x3c0, 0x3ee
		_mm_prefetch(p + 0x4c0, _MM_HINT_T0); // 0x4d0..0x4dc
		_mm_prefetch(p + 0x500, _MM_HINT_T0); // 0x512
	}

	// Skip unneeded section updates: updateObjectSection (win 0x330ba0) first
	// works out which section the object's position falls in and returns
	// straight away if it's the same as before (almost always: ~3k real
	// changes vs 30k-130k calls per frame). We do that same check inline and
	// only call the game when the section really changed. Only used when the
	// layer's vtable slot points at the original, unhooked function.
	bool g_fastSections = false;
	constexpr uintptr_t kSectionFn = 0x330ba0;
	constexpr uint8_t kSectionBytes[] = {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57};
	constexpr size_t kObjSectX = 0x278, kObjSectY = 0x27c;   // int
	constexpr size_t kLayerSectScaleX = 0x37a0, kLayerSectScaleY = 0x37a4; // float
	constexpr double kPosCap = 10000000.0;
	constexpr float kPosCapF = 10000000.0f;

	inline int sectionIndex(double pos, float scale) {
		double g;
		if (pos <= 0.0) g = 0.0;                                  // same as the game's comisd rules
		else if (pos >= kPosCap) g = static_cast<double>(scale * kPosCapF);
		else g = static_cast<double>(scale) * pos;               // NaN falls through here, like the game
		return _mm_cvttsd_si32(_mm_set_sd(g));                    // same truncation as cvttsd2si
	}
	// true = the game's function would return without doing anything
	inline bool sectionUnchanged(void* layer, void* obj) {
		int const sx = field<int>(obj, kObjSectX);
		if (sx < 0) return true;
		if (sectionIndex(field<double>(obj, kObjPosX), field<float>(layer, kLayerSectScaleX)) != sx) return false;
		return sectionIndex(field<double>(obj, kObjPosY), field<float>(layer, kLayerSectScaleY)) == field<int>(obj, kObjSectY);
	}
	// Checked once per moveObjects call (cheap), not per object.
	inline bool canInlineSections(void* section) {
		if (!g_fastSections) return false;
		auto const fn = geode::base::get() + kSectionFn;
		return reinterpret_cast<uintptr_t>(section) == fn &&
		       std::memcmp(reinterpret_cast<void const*>(fn), kSectionBytes, sizeof(kSectionBytes)) == 0;
	}

}

class $modify(TurboMoveObjects, GJBaseGameLayer) {
	void moveObjects(CCArray* objects, double dx, double dy, bool lockPlayerY) {
		if (objects) count(Counter::CntMoved, static_cast<int>(objects->count()));
		Scope scope(Zone::MoveObjs);

		bool const useParallel = g_active && g_parallel && objects && objects->data && objects->data->num >= kMinObjects;
		bool const useSerial = g_active && !useParallel && (turbo::mem::g_prefetch || g_fastSections) && objects && objects->data &&
		                       objects->data->num >= kMinPrefetch;
		if (useSerial) {
			moveSerialPrefetch(objects, dx, dy);
			return;
		}
		if (!useParallel) {
			GJBaseGameLayer::moveObjects(objects, dx, dy, lockPlayerY);
			return;
		}
		bool const prefetch = turbo::mem::g_prefetch;

		auto arr = objects->data->arr;
		size_t num = objects->data->num;
		// The original loop stops at the first empty slot.
		size_t n = 0;
		while (n < num && arr[n]) ++n;

		field<int>(this, kLayerMoveCount) += static_cast<int>(num);
		int const stamp = field<int>(this, kLayerStamp);
		bool const moveX = dx != 0.0;
		bool const moveY = dy != 0.0;

		auto vtable = *reinterpret_cast<void***>(this);
		using SectionFn = void (*)(GJBaseGameLayer*, CCObject*);
		using ArrayFn = void (*)(GJBaseGameLayer*, CCArray*);
		auto section = reinterpret_cast<SectionFn>(vtable[kVtSection / sizeof(void*)]);
		auto afterArray = reinterpret_cast<ArrayFn>(vtable[kVtAfterArray / sizeof(void*)]);
		bool const inlineSect = canInlineSections(reinterpret_cast<void*>(section));

		// 1 = this object needs step 4. Written by the helpers, one byte per
		// object; read by the main thread afterwards.
		static std::vector<uint8_t> refile;
		if (refile.size() < n + 8) refile.resize(n + 8);
		uint8_t* const mark = refile.data();
		void* const layer = this;

		turbo::sharedPool().run(n, kChunk, [=](size_t begin, size_t end) {
			for (size_t i = begin; i < end; ++i) {
				if (prefetch && i + kAhead < end) prefetchMoveLines(arr[i + kAhead]);
				void* obj = arr[i];
				if (!field<bool>(obj, kObjSkipLast) && field<int>(obj, kObjLastStamp) != stamp) {
					field<float>(obj, kObjLastX) = static_cast<float>(field<double>(obj, kObjPosX));
					field<float>(obj, kObjLastY) = static_cast<float>(field<double>(obj, kObjPosY));
					field<int>(obj, kObjLastStamp) = stamp;
					field<uint16_t>(obj, kObjLastFlags) = 0x0101;
				}
				if (moveX && !field<bool>(obj, kObjLockX)) {
					field<double>(obj, kObjPosX) += dx;
				}
				if (moveY) {
					field<double>(obj, kObjPosY) += dy;
				}
				field<uint16_t>(obj, kObjMovedFlags) = 0x0101;
				mark[i] = inlineSect && sectionUnchanged(layer, obj) ? 0 : 1;
			}
		});
		count(Counter::CntParallel, static_cast<int>(n));

		// Section re-filing: shared data, main thread, original order.
		std::memset(mark + n, 0, 8);
		for (size_t i = 0; i < n; i += 8) {
			uint64_t eight;
			std::memcpy(&eight, mark + i, 8);
			if (eight == 0) continue; // almost always
			for (size_t k = i; k < std::min(i + 8, n); ++k) {
				if (mark[k]) section(this, arr[k]);
			}
		}
		afterArray(this, objects);
	}

	// Same steps and order as the game's moveObjects (one pass, section
	// re-filing right after each object), plus prefetching.
	void moveSerialPrefetch(CCArray* objects, double dx, double dy) {
		auto arr = objects->data->arr;
		size_t const num = objects->data->num;
		field<int>(this, kLayerMoveCount) += static_cast<int>(num);
		bool const moveX = dx != 0.0;
		bool const moveY = dy != 0.0;

		auto vtable = *reinterpret_cast<void***>(this);
		using SectionFn = void (*)(GJBaseGameLayer*, CCObject*);
		using ArrayFn = void (*)(GJBaseGameLayer*, CCArray*);
		auto section = reinterpret_cast<SectionFn>(vtable[kVtSection / sizeof(void*)]);
		auto afterArray = reinterpret_cast<ArrayFn>(vtable[kVtAfterArray / sizeof(void*)]);
		bool const inlineSect = canInlineSections(reinterpret_cast<void*>(section));
		bool const prefetch = turbo::mem::g_prefetch;

		for (size_t i = 0; i < num; ++i) {
			void* obj = arr[i];
			if (!obj) break;
			if (prefetch && i + kAhead < num && arr[i + kAhead]) prefetchMoveLines(arr[i + kAhead]);
			if (!field<bool>(obj, kObjSkipLast) && field<int>(obj, kObjLastStamp) != field<int>(this, kLayerStamp)) {
				field<float>(obj, kObjLastX) = static_cast<float>(field<double>(obj, kObjPosX));
				field<float>(obj, kObjLastY) = static_cast<float>(field<double>(obj, kObjPosY));
				field<int>(obj, kObjLastStamp) = field<int>(this, kLayerStamp);
				field<uint16_t>(obj, kObjLastFlags) = 0x0101;
			}
			if (moveX && !field<bool>(obj, kObjLockX)) {
				field<double>(obj, kObjPosX) = dx + field<double>(obj, kObjPosX);
			}
			if (moveY) {
				field<double>(obj, kObjPosY) = dy + field<double>(obj, kObjPosY);
			}
			field<uint16_t>(obj, kObjMovedFlags) = 0x0101;
			if (inlineSect && sectionUnchanged(this, obj)) continue;
			section(this, static_cast<CCObject*>(obj));
		}
		afterArray(this, objects);
	}
};

$on_mod(Loaded) {
	if (turbo::mem::loadPrefetch()) {
		log::info("Memory prefetching: ON");
	}
	g_fastSections = Mod::get()->getSettingValue<bool>("fast-sections");
	log::info("Skip unneeded section updates: {}", g_fastSections ? "ON" : "off");
	g_parallel = Mod::get()->getSettingValue<bool>("parallel-move");
	if (g_parallel) {
		unsigned workers = turbo::sharedPool().workers();
		log::info("Multi-core object moving: ON ({} helper threads, groups of {}+ objects)", workers, kMinObjects);
	} else {
		log::info("Multi-core object moving: off");
	}
	if (g_parallel || g_fastSections || turbo::mem::g_prefetch) {
		turbo::ab::offer(turbo::ab::Moving, [](bool on) { g_active = on; });
	}
}
