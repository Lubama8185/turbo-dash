// faster sprite batch drawing ("Faster sprite drawing").
//
// Most of what GD draws goes through CCSpriteBatchNode::draw. Before handing
// the batch to the GPU, that function walks every sprite in the batch and
// calls updateTransform on it, which checks whether the sprite moved and, if
// so, rebuilds its 4 corners. For a sprite that didn't move this is only a
// few reads, but each sprite lives somewhere else in memory, so the CPU
// mostly waits for RAM, one sprite at a time. In the profiler this is a big
// part of "drawing".
//
// This replaces CCSpriteBatchNode::draw with a copy that does exactly the
// same calls in the same order, and only adds prefetch hints: while sprite N
// is being updated, the memory of sprite N+8 is already on its way, and for
// sprite N+4 we look ahead at whether it moved (then its corner data is
// fetched too) and at its child list. Prefetch hints never change data.
//
// Safety: only used when the game's draw function is byte-for-byte the one
// from GD 2.2091's libcocos2d.dll (apart from the hook at its start), and
// only for batches with 64+ sprites. Otherwise the original function runs.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <Geode/Geode.hpp>
#include <Geode/modify/CCSpriteBatchNode.hpp>

#include "abtest.hpp"
#include "prof.hpp"

#include <cstdint>
#include <cstring>
#include <xmmintrin.h>

using namespace geode::prelude;

namespace {
	bool g_enabled = false;

	// libcocos2d.dll (2.2091) RVAs
	constexpr uintptr_t kDraw = 0x915d0;           // CCSpriteBatchNode::draw
	// Compared from here to the end. The first 16 bytes are skipped: Geode's
	// hook (installed before this check runs) overwrites up to 14 of them.
	constexpr uintptr_t kDrawCheckFrom = 0x915e0;
	constexpr uintptr_t kGLEnable = 0x1f70;        // ccGLEnable (empty in this build)
	constexpr uintptr_t kUse = 0x8b180;            // CCGLProgram::use
	constexpr uintptr_t kUniforms = 0x8a800;       // CCGLProgram::setUniformsForBuiltins
	constexpr uintptr_t kBlendFunc = 0x8b240;      // ccGLBlendFunc
	constexpr uintptr_t kDrawQuads = 0xaa000;      // CCTextureAtlas::drawQuads

	// The original function from kDrawCheckFrom to its ret.
	constexpr uint8_t kDrawBytes[] = {
		0x48, 0x8b, 0x01, 0xff, 0x50, 0x48, 0x85, 0xc0, 0x0f, 0x84, 0xb3, 0x00, 0x00, 0x00, 0x8b, 0x8f, 0xf8, 0x00,
		0x00, 0x00, 0x48, 0x89, 0x5c, 0x24, 0x30, 0xe8, 0x72, 0x09, 0xf7, 0xff, 0x48, 0x8b, 0x07, 0x48, 0x8b, 0xcf,
		0xff, 0x90, 0x88, 0x02, 0x00, 0x00, 0x48, 0x8b, 0x07, 0x48, 0x8b, 0xcf, 0xff, 0x90, 0x88, 0x02, 0x00, 0x00,
		0x48, 0x8b, 0xc8, 0xe8, 0x62, 0x9b, 0xff, 0xff, 0x48, 0x8b, 0x07, 0x48, 0x8b, 0xcf, 0xff, 0x90, 0x88, 0x02,
		0x00, 0x00, 0x48, 0x8b, 0xc8, 0xe8, 0xce, 0x91, 0xff, 0xff, 0x48, 0x8b, 0x9f, 0xd0, 0x00, 0x00, 0x00, 0x48,
		0x85, 0xdb, 0x74, 0x41, 0x48, 0x8b, 0x5b, 0x38, 0x8b, 0x03, 0x85, 0xc0, 0x74, 0x37, 0x48, 0x8b, 0x5b, 0x10,
		0x48, 0x89, 0x74, 0x24, 0x38, 0x48, 0x8d, 0x70, 0xff, 0x48, 0x8d, 0x34, 0xf3, 0x48, 0x3b, 0xde, 0x77, 0x1c,
		0x66, 0x90, 0x48, 0x8b, 0x0b, 0x48, 0x85, 0xc9, 0x74, 0x12, 0x48, 0x8b, 0x01, 0xff, 0x90, 0x10, 0x03, 0x00,
		0x00, 0x48, 0x83, 0xc3, 0x08, 0x48, 0x3b, 0xde, 0x76, 0xe6, 0x48, 0x8b, 0x74, 0x24, 0x38, 0x8b, 0x97, 0x54,
		0x01, 0x00, 0x00, 0x8b, 0x8f, 0x50, 0x01, 0x00, 0x00, 0xe8, 0xb0, 0x9b, 0xff, 0xff, 0x48, 0x8b, 0x8f, 0x48,
		0x01, 0x00, 0x00, 0xe8, 0x64, 0x89, 0x01, 0x00, 0x48, 0x8b, 0x5c, 0x24, 0x30, 0x48, 0x83, 0xc4, 0x20, 0x5f,
		0xc3};

	// CCSpriteBatchNode fields
	constexpr size_t kChildren = 0xd0;    // CCArray*
	constexpr size_t kGLState = 0xf8;     // ccGLServerState
	constexpr size_t kAtlas = 0x148;      // CCTextureAtlas*
	constexpr size_t kBlendSrc = 0x150, kBlendDst = 0x154;
	// CCArray -> ccArray { unsigned num; unsigned max; CCObject** arr; }
	constexpr size_t kArrData = 0x38, kArrNum = 0x0, kArrArr = 0x10;
	// vtable slots
	constexpr size_t kVtTotalQuads = 0x48;   // CCTextureAtlas::getTotalQuads
	constexpr size_t kVtShader = 0x288;      // CCNode::getShaderProgram
	constexpr size_t kVtUpdateTransform = 0x310;
	// CCSprite fields read by updateTransform
	constexpr size_t kSDirty = 0x178;

	constexpr unsigned kMinSprites = 64;
	constexpr unsigned kAheadFar = 8, kAheadNear = 4;

	using VoidInt = void (*)(int);
	using VoidPtr = void (*)(void*);
	using VoidUU = void (*)(unsigned, unsigned);
	using GetU = unsigned (*)(void*);
	using GetP = void* (*)(void*);

	VoidInt g_glEnable = nullptr;
	VoidPtr g_use = nullptr, g_uniforms = nullptr, g_drawQuads = nullptr;
	VoidUU g_blendFunc = nullptr;

	template <class T>
	inline T& at(void* base, size_t offset) {
		return *reinterpret_cast<T*>(reinterpret_cast<char*>(base) + offset);
	}
	template <class F>
	inline F vfn(void* obj, size_t slot) {
		return reinterpret_cast<F>((*static_cast<void***>(obj))[slot / sizeof(void*)]);
	}

	// Same steps as the original 0x915d0, with prefetch hints in the loop.
	void fastDraw(void* self, void** arr, unsigned num) {
		void* atlas = at<void*>(self, kAtlas);
		g_glEnable(at<int>(self, kGLState));
		vfn<GetP>(self, kVtShader)(self); // the original calls this getter 3 times
		g_use(vfn<GetP>(self, kVtShader)(self));
		g_uniforms(vfn<GetP>(self, kVtShader)(self));

		turbo::prof::count(turbo::prof::CntSprites, static_cast<int>(num));
		{
		turbo::prof::Scope zone(turbo::prof::SpritePrep); // the rest counts as drawing
		void** const last = arr + (num - 1);
		void** const end = arr + num;
		for (void** p = arr; p <= last; ++p) {
			if (p + kAheadFar < end) {
				auto ahead = static_cast<char const*>(p[kAheadFar]);
				if (ahead) {
					_mm_prefetch(ahead, _MM_HINT_T0);          // vtable
					_mm_prefetch(ahead + 0xc0, _MM_HINT_T0);   // child list
					_mm_prefetch(ahead + 0x140, _MM_HINT_T0);  // dirty flag
				}
			}
			if (p + kAheadNear < end) {
				auto soon = static_cast<char const*>(p[kAheadNear]);
				if (soon) {
					if (soon[kSDirty]) { // it moved: its corners get rebuilt
						_mm_prefetch(soon + 0x180, _MM_HINT_T0);
						_mm_prefetch(soon + 0x1c0, _MM_HINT_T0);
						_mm_prefetch(soon + 0x200, _MM_HINT_T0);
						_mm_prefetch(soon + 0x240, _MM_HINT_T0);
					}
					auto kids = *reinterpret_cast<char const* const*>(soon + kChildren);
					if (kids) _mm_prefetch(kids + kArrData, _MM_HINT_T0);
				}
			}
			void* child = *p;
			if (!child) break; // the original stops at the first empty slot
			vfn<VoidPtr>(child, kVtUpdateTransform)(child);
		}
		}

		g_blendFunc(at<unsigned>(self, kBlendSrc), at<unsigned>(self, kBlendDst));
		g_drawQuads(atlas);
	}
}

class $modify(TDBatchDraw, CCSpriteBatchNode) {
	static void onModify(auto& self) {
		if (!Mod::get()->getSettingValue<bool>("fast-batch-draw")) {
			auto res = self.getHook("cocos2d::CCSpriteBatchNode::draw");
			if (res.isOk()) res.unwrap()->setAutoEnable(false);
		}
	}

	void draw() {
		if (!g_enabled) return CCSpriteBatchNode::draw();
		void* self = this;
		void* atlas = at<void*>(self, kAtlas);
		auto children = at<char*>(self, kChildren);
		if (!children) return CCSpriteBatchNode::draw();
		auto data = at<char*>(children, kArrData);
		unsigned const num = at<unsigned>(data, kArrNum);
		if (num < kMinSprites) return CCSpriteBatchNode::draw();
		// The original returns right away when the atlas is empty.
		if (vfn<GetU>(atlas, kVtTotalQuads)(atlas) == 0) return;
		fastDraw(self, at<void**>(data, kArrArr), num);
	}
};

$on_mod(Loaded) {
	if (!Mod::get()->getSettingValue<bool>("fast-batch-draw")) {
		log::info("Faster sprite drawing: off");
		return;
	}
	auto dll = reinterpret_cast<uintptr_t>(GetModuleHandleW(L"libcocos2d.dll"));
	if (!dll || std::memcmp(reinterpret_cast<void*>(dll + kDrawCheckFrom), kDrawBytes, sizeof(kDrawBytes)) != 0) {
		log::warn("Faster sprite drawing: libcocos2d doesn't match GD 2.2091, using the game's own code");
		return;
	}
	g_glEnable = reinterpret_cast<VoidInt>(dll + kGLEnable);
	g_use = reinterpret_cast<VoidPtr>(dll + kUse);
	g_uniforms = reinterpret_cast<VoidPtr>(dll + kUniforms);
	g_blendFunc = reinterpret_cast<VoidUU>(dll + kBlendFunc);
	g_drawQuads = reinterpret_cast<VoidPtr>(dll + kDrawQuads);
	g_enabled = true;
	turbo::ab::offer(turbo::ab::Sprites, [](bool on) { g_enabled = on; });
	log::info("Faster sprite drawing: ON (batches of {}+ sprites)", kMinSprites);
}
