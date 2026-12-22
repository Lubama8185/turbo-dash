// Memory prefetching for restarts (part of "Memory prefetching").
//
// On every restart, PlayLayer::resetLevel walks every object in the level
// (GJBaseGameLayer +0xdd0) and resets it. Objects are scattered in memory and
// most of them haven't been touched in a while, so the loop mostly waits on
// RAM: the stall sampler caught it 13-19 ms into restart frames, sitting on
// the first read of each object.
//
// Every object's reset goes through the base GameObject::resetObject (all
// overrides chain to it), so hooking it tells us where GD's loop is. Each
// time, we ask the CPU to start loading the objects a few places further
// along in the same list, so the waits overlap instead of happening one by
// one. Nothing GD does changes; only when memory is read.
#include "memopt.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/GameObject.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <algorithm>
#include <xmmintrin.h>

using namespace geode::prelude;

namespace {
	constexpr size_t kLevelObjects = 0xdd0; // GJBaseGameLayer: CCArray* of all level objects (2.2091)
	constexpr unsigned kAhead = 6;          // objects ahead
	constexpr unsigned kLines = 21;         // 64-byte lines per object prefetched (~1.3 KB)

	ccArray* g_list = nullptr;   // set only while resetLevel runs
	unsigned g_cursor = 0;

	inline void prefetchObject(void* obj) {
		auto p = static_cast<char const*>(obj);
		for (unsigned i = 0; i < kLines; ++i) _mm_prefetch(p + i * 64, _MM_HINT_T0);
	}

	inline void advance(void* obj) {
		unsigned const n = g_list->num;
		auto arr = g_list->arr;
		// GD resets objects in list order; find this one at (or just after) the cursor.
		for (unsigned k = g_cursor, end = std::min(n, g_cursor + 4); k < end; ++k) {
			if (arr[k] != obj) continue;
			g_cursor = k + 1;
			unsigned const ahead = k + kAhead;
			if (ahead < n && arr[ahead]) prefetchObject(arr[ahead]);
			return;
		}
	}
}

class $modify(TurboResetPrefetchLayer, PlayLayer) {
	void resetLevel() {
		auto objects = *reinterpret_cast<CCArray**>(reinterpret_cast<char*>(this) + kLevelObjects);
		if (!turbo::mem::g_prefetch || !objects || !objects->data) {
			PlayLayer::resetLevel();
			return;
		}
		g_list = objects->data;
		g_cursor = 0;
		// The first few objects get no "ahead" prefetch from the hook; start them now.
		for (unsigned k = 0; k < kAhead && k < g_list->num; ++k) {
			if (g_list->arr[k]) prefetchObject(g_list->arr[k]);
		}
		PlayLayer::resetLevel();
		g_list = nullptr;
	}
};

class $modify(TurboResetPrefetchObject, GameObject) {
	void resetObject() {
		if (g_list) advance(this);
		GameObject::resetObject();
	}
};
