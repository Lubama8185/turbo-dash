// faster visibility check (GD 2.2091 only).
//
// GJBaseGameLayer::preUpdateVisibility (win 0x33f0f0) has one big loop that
// decides which objects are on screen. For every object in the sections near
// the camera it makes a virtual call to get the object's cached rectangle and
// then 4 calls into libcocos2d (getMinX/getMaxX/getMinY/getMaxY) to compare
// it with the screen. Those 4 getters are one load or one add each, but they
// sit in another DLL, so the compiler could never inline them.
//
// This file replaces only that loop (0x33f792 .. 0x33fc6a) with a copy that:
//   - reads the cached rectangle directly when the cache is valid and nobody
//     has hooked the getter (otherwise it calls the game's function as before)
//   - does the 4 comparisons inline, with the same float rules
//   - optionally prefetches the next objects' memory (see memory-prefetch)
// The visible list, the group set and every flag are written exactly as the
// game does, in the same order. Everything before and after the loop (camera,
// ground, shadows, linked objects) still runs the game's own code.
//
// Safety: the patch is only applied if the bytes at both ends of the loop
// match 2.2091 exactly. Otherwise it logs a warning and does nothing.
#include "abtest.hpp"
#include "prof.hpp"
#include "memopt.hpp"
#include "pool.hpp"

#include <Geode/Geode.hpp>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>
#include <xmmintrin.h>

using namespace geode::prelude;

namespace {
	// ---- 2.2091 addresses (RVA) ----
	constexpr uintptr_t kPatchAt = 0x33f792;   // start of the loop setup
	constexpr uintptr_t kResumeAt = 0x33fc6a;  // first instruction after the loop
	constexpr uintptr_t kTexRectFn = 0x294a90; // GameObject::getObjectTextureRect
	constexpr uintptr_t kPushBackFn = 0x0bd3c0;// std::vector<GameObject*> grow + push
	constexpr uintptr_t kSetInsertFn = 0x068190; // std::unordered_set<int>::insert

	constexpr uint8_t kPatchBytes[] = {0x48, 0x8b, 0x87, 0x98, 0x36, 0x00, 0x00,
	                                   0x4c, 0x8b, 0x8f, 0xa0, 0x36, 0x00, 0x00};
	constexpr uint8_t kResumeBytes[] = {0x48, 0x8b, 0x87, 0x48, 0x36, 0x00, 0x00};
	constexpr uint8_t kTexRectBytes[] = {0x40, 0x57, 0x48, 0x83, 0xec, 0x20};
	// getObjectTextureRect from +6: the "only the position changed" path,
	// which just moves the cached rectangle (no calls, no other objects).
	constexpr uintptr_t kTexRectPosPath = kTexRectFn + 6;
	constexpr uint8_t kTexRectPosBytes[] = {
		0x80, 0xb9, 0x50, 0x03, 0x00, 0x00, 0x00, 0x48, 0x8b, 0xf9, 0x75, 0x73, 0x80, 0xb9, 0x51, 0x03, 0x00, 0x00, 0x00, 0x48, 0x8d, 0x81, 0x40, 0x03, 0x00, 0x00, 0x0f, 0x84, 0x08, 0x02, 0x00, 0x00, 0xf2, 0x0f, 0x10, 0x89, 0xb8, 0x03, 0x00, 0x00, 0xf3, 0x0f, 0x10, 0x81, 0x48, 0x03, 0x00, 0x00, 0xf3, 0x0f, 0x59, 0x05, 0x52, 0x04, 0x5a, 0x00, 0xc6, 0x81, 0x51, 0x03, 0x00, 0x00, 0x00, 0xf3, 0x0f, 0x10, 0x91, 0x4c, 0x03, 0x00, 0x00, 0xf3, 0x0f, 0x59, 0x15, 0x3b, 0x04, 0x5a, 0x00, 0x0f, 0x5a, 0xc0, 0xf2, 0x0f, 0x5c, 0xc8, 0x66, 0x0f, 0x5a, 0xc1, 0xf2, 0x0f, 0x10, 0x89, 0xc0, 0x03, 0x00, 0x00, 0xf3, 0x0f, 0x11, 0x00, 0x0f, 0x5a, 0xc2, 0xf2, 0x0f, 0x5c, 0xc8, 0x66, 0x0f, 0x5a, 0xc1, 0xf3, 0x0f, 0x11, 0x81, 0x44, 0x03, 0x00, 0x00, 0x48, 0x83, 0xc4, 0x20, 0x5f, 0xc3};
	constexpr uintptr_t kHalfConst = 0x834f20; // the float that path multiplies by (0.5)

	// ---- GJBaseGameLayer fields ----
	constexpr size_t kLSectBegin = 0x3698;  // vector<vector<vector<GameObject*>*>*>
	constexpr size_t kLSectEnd = 0x36a0;
	constexpr size_t kLSectCounts = 0x3740; // vector<vector<int>*> (begin ptr)
	constexpr size_t kLOldX0 = 0x316c, kLOldX1 = 0x3170, kLOldY0 = 0x3174, kLOldY1 = 0x3178;
	constexpr size_t kLExtraData = 0xed8, kLExtraCount = 0xef0;
	constexpr size_t kLVisVec = 0x3380;     // vector<GameObject*>
	constexpr size_t kLVisCount = 0x3398, kLVisPushed = 0x339c;

	// ---- GameObject fields ----
	constexpr size_t kOSkip = 0x28e;        // bool: never visible this way
	constexpr size_t kOAlways = 0x305;      // bool: visible without a rect test (interior sections)
	constexpr size_t kOTexRect = 0x340;     // CCRect cache
	constexpr size_t kORectDirty = 0x350;   // bool: full rebuild needed
	constexpr size_t kOPosDirty = 0x351;    // bool: position changed
	constexpr size_t kOGroupKey = 0x374;    // int
	constexpr size_t kOForceVis = 0x388;    // bool: keep even if off screen
	constexpr size_t kOHidden = 0x3ee;      // bool: 1 = not visible
	constexpr size_t kVtTexRect = 0x4b0;
	constexpr size_t kOSize = 0x348, kOPosX = 0x3b8, kOPosY = 0x3c0; // float w,h; double x,y

	// ---- frame slots of preUpdateVisibility ----
	constexpr ptrdiff_t kRspY0 = 0x30, kRspX0 = 0x34, kRspX1 = 0x38; // from rsp
	constexpr ptrdiff_t kRbpY1 = 0x128;     // from rbp
	constexpr ptrdiff_t kRbpSet = -0x50;    // local unordered_set<int>
	constexpr ptrdiff_t kRbpNCols = -0x80;  // int64, read again after the loop

	using PushBackFn = void (*)(void* vec, void* const* obj);
	using SetInsertFn = void* (*)(void* set, void* out, int const* key);
	using TexRectFn = float const* (*)(void* obj);

	uintptr_t g_base = 0;
	bool g_inlinePos = false; // body of the position path matches 2.2091
	float g_half = 0.5f;      // read from the game at load

	PushBackFn g_pushBack = nullptr;
	SetInsertFn g_setInsert = nullptr;
	uintptr_t g_texRect = 0;

	template <class T>
	inline T& at(void* base, ptrdiff_t offset) {
		return *reinterpret_cast<T*>(reinterpret_cast<char*>(base) + offset);
	}

	struct Rows {
		void** data; // vector<GameObject*>* per row
		void** end;
	};
	struct Objs {
		void** data;
	};

	inline void prefetchObj(void* obj) {
		auto p = static_cast<char const*>(obj);
		_mm_prefetch(p, _MM_HINT_T0);          // vtable
		_mm_prefetch(p + 0x280, _MM_HINT_T0);  // 0x28e
		_mm_prefetch(p + 0x300, _MM_HINT_T0);  // 0x305
		_mm_prefetch(p + 0x340, _MM_HINT_T0);  // rect cache, flags, group key
		_mm_prefetch(p + 0x380, _MM_HINT_T0);  // 0x388
		_mm_prefetch(p + 0x3c0, _MM_HINT_T0);  // 0x3ee
	}
	// Same as the game's "position changed" path of getObjectTextureRect,
	// with the same float/double steps. Writes the new corner, then clears the
	// flag last, so another core that sees the flag cleared also sees the corner.
	inline void refreshMovedRect(void* obj) {
		float const tw = at<float>(obj, kOSize) * g_half;
		float const th = at<float>(obj, kOSize + 4) * g_half;
		at<float>(obj, kOTexRect) = static_cast<float>(at<double>(obj, kOPosX) - static_cast<double>(tw));
		at<float>(obj, kOTexRect + 4) = static_cast<float>(at<double>(obj, kOPosY) - static_cast<double>(th));
		std::atomic_signal_fence(std::memory_order_release);
		at<uint8_t>(obj, kOPosDirty) = 0;
	}
	constexpr int kAhead = 8;
	bool g_parVis = false;
	Patch* g_patch = nullptr;
	constexpr size_t kMinParallelVis = 4096; // fewer objects: one core is faster
}

// Called from the asm stub below, in the middle of preUpdateVisibility.
// bounds = screen minX, maxX, minY, maxY (the game keeps them in xmm11/12/10/9).
extern "C" __attribute__((used)) void turbo_previs_body(char* layer, char* gameRsp, char* gameRbp, float const* bounds) {
	bool const prefetch = turbo::mem::g_prefetch;

	auto cols = at<Rows**>(layer, kLSectBegin);
	int const ncols = static_cast<int>((at<char*>(layer, kLSectEnd) - reinterpret_cast<char*>(cols)) >> 3);
	auto counts = at<int***>(layer, kLSectCounts);

	auto rowsOf = [&](int x) -> int {
		Rows* col = cols[x];
		return col ? static_cast<int>(col->end - col->data) : -1;
	};

	// 1. Everything that was near the camera last frame starts hidden.
	for (int x = at<int>(layer, kLOldX0); x <= at<int>(layer, kLOldX1) && x < ncols; ++x) {
		int const rows = rowsOf(x);
		for (int y = at<int>(layer, kLOldY0); y <= at<int>(layer, kLOldY1) && y < rows; ++y) {
			auto cell = static_cast<Objs*>(cols[x]->data[y]);
			if (!cell) continue;
			int const n = (*counts[x])[y];
			void** objs = cell->data;
			for (int i = 0; i < n; ++i) {
				if (prefetch && i + kAhead < n) _mm_prefetch(static_cast<char const*>(objs[i + kAhead]) + 0x3c0, _MM_HINT_T0);
				// Only write when it changes: a cache line that isn't written
				// doesn't have to be written back to RAM later.
				auto& hidden = at<uint8_t>(objs[i], kOHidden);
				if (hidden != 1) hidden = 1;
			}
		}
	}
	{
		int const n = at<int>(layer, kLExtraCount);
		void** extra = at<void**>(layer, kLExtraData);
		for (int i = 0; i < n; ++i) {
			auto& hidden = at<uint8_t>(extra[i], kOHidden);
			if (hidden != 1) hidden = 1;
		}
	}

	// 2. Test every object in the new camera range against the screen.
	float const sMinX = bounds[0], sMaxX = bounds[1], sMinY = bounds[2], sMaxY = bounds[3];
	int const x0 = at<int>(gameRsp, kRspX0), x1 = at<int>(gameRsp, kRspX1);
	int const y0 = at<int>(gameRsp, kRspY0), y1 = at<int>(gameRbp, kRbpY1);
	void* const set = gameRbp + kRbpSet;
	void* const visVec = layer + kLVisVec;

	// The game decides "edge" from these exact comparisons (they don't depend
	// on x or y); copied as-is.
	bool const edgeX = !(ncols > x0 + 1 && ncols < x1 - 1);

	// Fast rect path only if the getter is the original, unhooked function.
	bool const fastRect = std::memcmp(reinterpret_cast<void*>(g_texRect), kTexRectBytes, sizeof(kTexRectBytes)) == 0;

	auto makeVisible = [&](void* obj) {
		at<uint8_t>(obj, kOHidden) = 0;
		int const count = at<int>(layer, kLVisCount);
		if (at<int>(layer, kLVisPushed) > count) {
			at<void**>(layer, kLVisVec)[count] = obj;
		} else {
			g_pushBack(visVec, &obj);
			++at<int>(layer, kLVisPushed);
		}
		++at<int>(layer, kLVisCount);
		if (at<int>(obj, kOGroupKey) > 0) {
			alignas(16) char out[16];
			g_setInsert(set, out, &at<int>(obj, kOGroupKey));
		}
	};

	auto onScreen = [&](void* obj) -> bool {
		float const* r;
		void** vt = *static_cast<void***>(obj);
		void* fn = vt[kVtTexRect / sizeof(void*)];
		if (fastRect && reinterpret_cast<uintptr_t>(fn) == g_texRect && !at<uint8_t>(obj, kORectDirty) &&
		    (!at<uint8_t>(obj, kOPosDirty) || g_inlinePos)) {
			if (at<uint8_t>(obj, kOPosDirty)) refreshMovedRect(obj);
			r = &at<float>(obj, kOTexRect);
		} else {
			r = reinterpret_cast<TexRectFn>(fn)(obj);
		}
		// Same order and float rules as the game: x, x+w, y, y+h
		if (r[0] > sMaxX) return false;
		if (sMinX > r[2] + r[0]) return false;
		if (r[1] > sMaxY) return false;
		if (sMinY > r[3] + r[1]) return false;
		return true;
	};

	if (g_parVis) {
		// Multi-core version. Same decisions, made in two passes:
		//   A (all cores): for each object, decide hidden / visible / "ask the
		//     game" using only reads. Objects whose cached rectangle isn't
		//     valid are left for the game's own function.
		//   B (game thread): in the original order, ask the game where needed,
		//     then write the flags and fill the visible list exactly as before.
		static std::vector<std::pair<void*, uint8_t>> items; // object, edge section
		static std::vector<uint8_t> verdict;                 // 0 hidden, 1 visible, 2 ask the game
		items.clear();
		for (int x = x0; x <= x1; ++x) {
			if (x >= ncols) break;
			int const rows = rowsOf(x);
			for (int y = y0; y <= y1; ++y) {
				if (y >= rows) break;
				bool const edge = edgeX || !(rows > y0 + 1 && rows < y1 - 1);
				auto cell = static_cast<Objs*>(cols[x]->data[y]);
				if (!cell) continue;
				int const n = (*counts[x])[y];
				for (int i = 0; i < n; ++i) items.emplace_back(cell->data[i], static_cast<uint8_t>(edge));
			}
		}
		size_t const total = items.size();
		verdict.resize(total);

		auto decide = [&](size_t k) -> uint8_t {
			void* obj = items[k].first;
			if (at<uint8_t>(obj, kOSkip)) return 0;
			if (!items[k].second && at<uint8_t>(obj, kOAlways)) return 1;
			void* fn = (*static_cast<void***>(obj))[kVtTexRect / sizeof(void*)];
			if (!fastRect || reinterpret_cast<uintptr_t>(fn) != g_texRect || at<uint8_t>(obj, kORectDirty)) {
				return 2;
			}
			if (at<uint8_t>(obj, kOPosDirty)) {
				if (!g_inlinePos) return 2;
				refreshMovedRect(obj); // only this object's own fields
			}
			float const* r = &at<float>(obj, kOTexRect);
			bool const on = !(r[0] > sMaxX) && !(sMinX > r[2] + r[0]) && !(r[1] > sMaxY) && !(sMinY > r[3] + r[1]);
			return (on || at<uint8_t>(obj, kOForceVis)) ? 1 : 0;
		};
		auto passA = [&](size_t begin, size_t end) {
			for (size_t k = begin; k < end; ++k) {
				if (prefetch && k + kAhead < end) prefetchObj(items[k + kAhead].first);
				verdict[k] = decide(k);
			}
		};
		if (total >= kMinParallelVis) turbo::sharedPool().run(total, 1024, passA);
		else passA(0, total);

		for (size_t k = 0; k < total; ++k) {
			void* obj = items[k].first;
			uint8_t v = verdict[k];
			if (v == 2) v = (onScreen(obj) || at<uint8_t>(obj, kOForceVis)) ? 1 : 0;
			if (v == 1) makeVisible(obj);
			else at<uint8_t>(obj, kOHidden) = 1;
		}
	} else {
		for (int x = x0; x <= x1; ++x) {
			if (x >= ncols) break;
			int const rows = rowsOf(x);
			for (int y = y0; y <= y1; ++y) {
				if (y >= rows) break;
				bool const edge = edgeX || !(rows > y0 + 1 && rows < y1 - 1);
				auto cell = static_cast<Objs*>(cols[x]->data[y]);
				if (!cell) continue;
				int const n = (*counts[x])[y];
				for (int i = 0; i < n; ++i) {
					void** objs = cell->data;
					if (prefetch && i + kAhead < n) prefetchObj(objs[i + kAhead]);
					void* obj = objs[i];
					if (at<uint8_t>(obj, kOSkip)) {
						at<uint8_t>(obj, kOHidden) = 1;
						continue;
					}
					if (!edge && at<uint8_t>(obj, kOAlways)) {
						makeVisible(obj);
						continue;
					}
					if (onScreen(obj) || at<uint8_t>(obj, kOForceVis)) {
						makeVisible(obj);
					} else {
						at<uint8_t>(obj, kOHidden) = 1;
					}
				}
			}
		}

	}

	// The code after the loop reads the column count from this frame slot.
	at<int64_t>(gameRbp, kRbpNCols) = ncols;
}

extern "C" __attribute__((used)) uintptr_t turbo_previs_resume = 0;

// Entered by a jmp from inside preUpdateVisibility (rsp is 16-byte aligned
// there). Saves the screen bounds, calls the body, then jumps back.
extern "C" __attribute__((naked)) void turbo_previs_stub() {
	asm volatile(
		".intel_syntax noprefix\n"
		"mov rcx, rdi\n"
		"mov rdx, rsp\n"
		"mov r8, rbp\n"
		"sub rsp, 0x40\n"
		"movss dword ptr [rsp + 0x20], xmm11\n"
		"movss dword ptr [rsp + 0x24], xmm12\n"
		"movss dword ptr [rsp + 0x28], xmm10\n"
		"movss dword ptr [rsp + 0x2c], xmm9\n"
		"lea r9, [rsp + 0x20]\n"
		"call turbo_previs_body\n"
		"add rsp, 0x40\n"
		"jmp qword ptr [rip + turbo_previs_resume]\n"
		".att_syntax prefix\n");
}

$on_mod(Loaded) {
	turbo::mem::loadPrefetch();
	if (!Mod::get()->getSettingValue<bool>("fast-visibility")) {
		log::info("Faster visibility check: off");
		return;
	}
	g_base = geode::base::get();
	auto patchAt = reinterpret_cast<uint8_t*>(g_base + kPatchAt);
	auto resumeAt = reinterpret_cast<uint8_t*>(g_base + kResumeAt);
	if (std::memcmp(patchAt, kPatchBytes, sizeof(kPatchBytes)) != 0 ||
	    std::memcmp(resumeAt, kResumeBytes, sizeof(kResumeBytes)) != 0) {
		log::warn("Faster visibility check: game code doesn't match GD 2.2091 (or another mod changed it), not applied");
		return;
	}
	g_pushBack = reinterpret_cast<PushBackFn>(g_base + kPushBackFn);
	g_setInsert = reinterpret_cast<SetInsertFn>(g_base + kSetInsertFn);
	g_texRect = g_base + kTexRectFn;
	g_inlinePos = std::memcmp(reinterpret_cast<void*>(g_base + kTexRectPosPath), kTexRectPosBytes, sizeof(kTexRectPosBytes)) == 0;
	if (g_inlinePos) g_half = *reinterpret_cast<float const*>(g_base + kHalfConst);
	turbo_previs_resume = g_base + kResumeAt;

	// mov rax, imm64 ; jmp rax
	auto target = reinterpret_cast<uint64_t>(&turbo_previs_stub);
	ByteVector bytes = {0x48, 0xb8};
	for (int i = 0; i < 8; ++i) bytes.push_back(static_cast<uint8_t>(target >> (i * 8)));
	bytes.push_back(0xff);
	bytes.push_back(0xe0);

	auto res = Mod::get()->patch(patchAt, bytes);
	if (!res) {
		log::error("Faster visibility check: patch failed: {}", res.unwrapErr());
		return;
	}
	auto patch = res.unwrap();
	if (!patch->isEnabled()) {
		if (auto en = patch->enable(); !en) {
			log::error("Faster visibility check: enabling patch failed: {}", en.unwrapErr());
			return;
		}
	}
	g_patch = patch;
	turbo::ab::offer(turbo::ab::Visibility, [](bool on) {
		// Only the game thread runs this code, and it is between two frames.
		auto res = on ? g_patch->enable() : g_patch->disable();
		if (!res) log::error("Faster visibility check: switching failed: {}", res.unwrapErr());
	});
	g_parVis = Mod::get()->getSettingValue<bool>("parallel-visibility");
	log::info("Faster visibility check: ON (memory prefetch {}, multi-core {}, moved objects {})",
	          turbo::mem::g_prefetch ? "on" : "off", g_parVis ? "on" : "off",
	          g_inlinePos ? "handled inline" : "via the game (code didn't match)");
}
