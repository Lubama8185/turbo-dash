// "Faster batch drawing": fewer graphics driver calls per batch of sprites.
//
// Replaces CCTextureAtlas::drawNumberOfQuads, which every sprite batch, text
// label and particle batch goes through. What it does and why is explained in
// quaddraw.hpp. The same quads are sent and the same triangles are drawn in
// the same order, so the picture is identical.
//
// Safety: only used when the game's function is byte-for-byte the one from
// GD 2.2091 (apart from the hook at its start) and the driver offers every
// function needed. Otherwise the original runs.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "abtest.hpp"
#include "quaddraw.hpp"
#include "quadstats.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCTextureAtlas.hpp>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using namespace geode::prelude;

namespace {
	bool g_matches = false; // game code checked
	bool g_active = false;  // switched by the feature test
	bool g_failed = false;  // the driver lacks something

	// libcocos2d.dll (2.2091) RVAs
	constexpr uintptr_t kCheckFrom = 0xa9e82; // the function starts at 0xa9e70; the hook covers its first bytes
	constexpr uintptr_t kBindTexture = 0x8b1b0; // ccGLBindTexture2D
	constexpr uintptr_t kDrawCounter = 0x1b3b98;
	constexpr uint8_t kBytes[] = {
		0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8b, 0xd9, 0x41, 0x8b, 0xf0, 0x48, 0x8b, 0x49, 0x58, 0x8b, 0xfa, 0x48,
		0x8b, 0x01, 0xff, 0x50, 0x60, 0x8b, 0xc8, 0xe8, 0x10, 0x13, 0xfe, 0xff, 0x48, 0x8b, 0x05, 0x99, 0x10, 0x04,
		0x00, 0xb9, 0x92, 0x88, 0x00, 0x00, 0x8b, 0x53, 0x40, 0x4c, 0x8b, 0x00, 0x41, 0xff, 0xd0, 0x80, 0x7b, 0x48,
		0x00, 0x74, 0x2d, 0x48, 0x8b, 0x05, 0xb6, 0x0f, 0x04, 0x00, 0x48, 0x8d, 0x14, 0x76, 0x4c, 0x8b, 0x4b, 0x60,
		0x4c, 0x8d, 0x04, 0x7f, 0x48, 0xc1, 0xe2, 0x05, 0xb9, 0x92, 0x88, 0x00, 0x00, 0x4c, 0x03, 0xca, 0x49, 0xc1,
		0xe0, 0x05, 0x4c, 0x8b, 0x10, 0x41, 0xff, 0xd2, 0xc6, 0x43, 0x48, 0x00, 0xb9, 0x07, 0x00, 0x00, 0x00, 0xe8,
		0xbe, 0x14, 0xfe, 0xff, 0x48, 0x8b, 0x05, 0x4f, 0x10, 0x04, 0x00, 0x45, 0x33, 0xc9, 0x48, 0xc7, 0x44, 0x24,
		0x28, 0x00, 0x00, 0x00, 0x00, 0xba, 0x03, 0x00, 0x00, 0x00, 0x33, 0xc9, 0xc7, 0x44, 0x24, 0x20, 0x18, 0x00,
		0x00, 0x00, 0x41, 0xb8, 0x06, 0x14, 0x00, 0x00, 0x4c, 0x8b, 0x10, 0x41, 0xff, 0xd2, 0x48, 0x8b, 0x05, 0x21,
		0x10, 0x04, 0x00, 0x41, 0xb1, 0x01, 0x48, 0xc7, 0x44, 0x24, 0x28, 0x0c, 0x00, 0x00, 0x00, 0xba, 0x04, 0x00,
		0x00, 0x00, 0xb9, 0x01, 0x00, 0x00, 0x00, 0xc7, 0x44, 0x24, 0x20, 0x18, 0x00, 0x00, 0x00, 0x41, 0xb8, 0x01,
		0x14, 0x00, 0x00, 0x4c, 0x8b, 0x10, 0x41, 0xff, 0xd2, 0x48, 0x8b, 0x05, 0xf0, 0x0f, 0x04, 0x00, 0xba, 0x02,
		0x00, 0x00, 0x00, 0x48, 0xc7, 0x44, 0x24, 0x28, 0x10, 0x00, 0x00, 0x00, 0x45, 0x33, 0xc9, 0x8b, 0xca, 0xc7,
		0x44, 0x24, 0x20, 0x18, 0x00, 0x00, 0x00, 0x41, 0xb8, 0x06, 0x14, 0x00, 0x00, 0x4c, 0x8b, 0x10, 0x41, 0xff,
		0xd2, 0x48, 0x8b, 0x05, 0xba, 0x0f, 0x04, 0x00, 0xb9, 0x93, 0x88, 0x00, 0x00, 0x8b, 0x53, 0x44, 0x4c, 0x8b,
		0x00, 0x41, 0xff, 0xd0, 0x8d, 0x04, 0x76, 0xb9, 0x04, 0x00, 0x00, 0x00, 0x8d, 0x14, 0x7f, 0x41, 0xb8, 0x03,
		0x14, 0x00, 0x00, 0x03, 0xd2, 0x44, 0x8d, 0x0c, 0x00, 0x4d, 0x03, 0xc9, 0xff, 0x15, 0x84, 0x06, 0x04, 0x00,
		0x48, 0x8b, 0x05, 0x85, 0x0f, 0x04, 0x00, 0x33, 0xd2, 0xb9, 0x92, 0x88, 0x00, 0x00, 0x4c, 0x8b, 0x00, 0x41,
		0xff, 0xd0, 0x48, 0x8b, 0x05, 0x71, 0x0f, 0x04, 0x00, 0x33, 0xd2, 0xb9, 0x93, 0x88, 0x00, 0x00, 0x4c, 0x8b,
		0x00, 0x41, 0xff, 0xd0, 0xff, 0x05, 0xb6, 0x9b, 0x10, 0x00, 0x48, 0x8b, 0x5c, 0x24, 0x40, 0x48, 0x8b, 0x74,
		0x24, 0x48, 0x48, 0x83, 0xc4, 0x30, 0x5f, 0xc3};

	// CCTextureAtlas fields
	constexpr size_t kVertexBuffer = 0x40, kIndexBuffer = 0x44, kDirty = 0x48, kTexture = 0x58, kQuads = 0x60;
	constexpr size_t kVtTextureName = 0x60; // CCTexture2D::getName

	using DeleteBuffers = void (__stdcall*)(int, unsigned const*);
	using ContextFn = HGLRC (__stdcall*)();
	using ProcFn = PROC (__stdcall*)(LPCSTR);

	uintptr_t g_cocos = 0;
	ContextFn g_currentContext = nullptr;
	ProcFn g_getProc = nullptr;
	HGLRC g_context = nullptr;
	DeleteBuffers* g_deleteSlot = nullptr; // glew's pointer to glDeleteBuffers
	DeleteBuffers g_realDelete = nullptr;
	turbo::gl::QuadDrawer g_drawer;

	template <class T>
	inline T& at(void* base, size_t offset) {
		return *reinterpret_cast<T*>(reinterpret_cast<char*>(base) + offset);
	}

	// ---- feature test: what is being drawn ----
	constexpr int kInspectEvery = 256; // frames
	turbo::QuadStats g_stats;
	using GetMatrix = void (*)(unsigned, float*);
	GetMatrix g_getMatrix = nullptr;

	void inspect(void* atlas, unsigned count, unsigned start) {
		float projection[16], view[16], both[16];
		g_getMatrix(0x1701, projection);
		g_getMatrix(0x1700, view);
		for (int c = 0; c < 4; ++c) {
			for (int r = 0; r < 4; ++r) {
				float sum = 0;
				for (int k = 0; k < 4; ++k) sum += projection[k * 4 + r] * view[c * 4 + k];
				both[c * 4 + r] = sum;
			}
		}
		auto const vertices = at<turbo::QuadStats::Vertex const*>(atlas, kQuads);
		g_stats.add(vertices + size_t{start} * 4, count, both);
	}

	std::vector<std::string> describeQuads() {
		auto const s = g_stats;
		g_stats = {};
		if (!s.frames || !s.quads) return {};
		double const f = static_cast<double>(s.frames);
		int box[4]{};
		if (auto get = reinterpret_cast<void (__stdcall*)(unsigned, int*)>(GetProcAddress(GetModuleHandleW(L"opengl32.dll"), "glGetIntegerv"))) {
			get(0x0BA2 /*viewport*/, box);
		}
		return {fmt::format("sprites per frame: {:.0f} sent = {:.0f} with no size + {:.0f} off-screen + {:.0f} fully invisible + {:.0f} zero alpha + {:.0f} visible ({} frames checked)",
		                    s.quads / f, s.empty / f, s.offscreen / f, s.colorless / f, s.clear / f,
		                    (s.quads - s.empty - s.offscreen - s.colorless - s.clear) / f, s.frames),
		        fmt::format("pixels filled per frame: {:.1f} screens, of which {:.1f} fully invisible and {:.1f} zero alpha; picture is {}x{}",
		                    s.screens / f, s.colorlessScreens / f, s.clearScreens / f, box[2], box[3])};
	}

	void __stdcall onDeleteBuffers(int n, unsigned const* names) {
		if (names && g_currentContext() == g_context) {
			for (int i = 0; i < n; ++i) g_drawer.forget(names[i]);
		}
		g_realDelete(n, names);
	}

	template <class T>
	void load(T& fn, char const* name) {
		auto p = reinterpret_cast<intptr_t>(g_getProc(name));
		// wglGetProcAddress may return these small numbers for "not found".
		fn = (p >= -1 && p <= 3) ? nullptr : reinterpret_cast<T>(p);
	}

	// First draw, and again if the game ever makes a new OpenGL context.
	bool setUp(HGLRC context) {
		g_drawer.contextLost();
		g_context = context;
		auto& api = g_drawer.api;
		load(api.genVertexArrays, "glGenVertexArrays");
		load(api.deleteVertexArrays, "glDeleteVertexArrays");
		load(api.bindVertexArray, "glBindVertexArray");
		load(api.bindBuffer, "glBindBuffer");
		load(api.bufferSubData, "glBufferSubData");
		load(api.namedBufferSubData, "glNamedBufferSubData");
		load(api.enableVertexAttribArray, "glEnableVertexAttribArray");
		load(api.vertexAttribPointer, "glVertexAttribPointer");
		api.drawElements = reinterpret_cast<decltype(api.drawElements)>(
			GetProcAddress(GetModuleHandleW(L"opengl32.dll"), "glDrawElements"));
		if (!api.complete()) {
			log::warn("Faster batch drawing: the graphics driver lacks a needed function, using the game's own code");
			return false;
		}
		log::info("Faster batch drawing: ready ({})", api.namedBufferSubData ? "direct uploads" : "normal uploads");
		return true;
	}

	bool ready() {
		if (g_failed) return false;
		HGLRC const context = g_currentContext();
		if (!context) return false;
		// glew fills this pointer in again when a context is created.
		if (*g_deleteSlot != &onDeleteBuffers) {
			if (!*g_deleteSlot) return false;
			g_realDelete = *g_deleteSlot;
			*g_deleteSlot = &onDeleteBuffers;
			g_context = nullptr;
		}
		if (context != g_context && !setUp(context)) {
			g_failed = true;
			return false;
		}
		return true;
	}
}

class $modify(TurboQuadDraw, CCTextureAtlas) {
	void drawNumberOfQuads(unsigned int n, unsigned int start) {
		if (g_matches && turbo::ab::wanted()) {
			auto& c = turbo::ab::g_drawCounts;
			if (n) { ++c.draws; c.quads += n; if (at<uint8_t>(this, kDirty)) c.uploaded += n; }
			if (n && g_getMatrix && c.frames % kInspectEvery == 0) {
				static unsigned long long lastFrame = ~0ull;
				if (lastFrame != c.frames) { lastFrame = c.frames; ++g_stats.frames; }
				inspect(this, n, start);
			}
		}
		if (!g_active || !ready()) {
			CCTextureAtlas::drawNumberOfQuads(n, start);
			return;
		}
		if (n == 0) return;
		void* const texture = at<void*>(this, kTexture);
		using GetName = unsigned (*)(void*);
		auto const getName = reinterpret_cast<GetName>((*static_cast<void***>(texture))[kVtTextureName / sizeof(void*)]);
		reinterpret_cast<void (*)(unsigned)>(g_cocos + kBindTexture)(getName(texture));

		auto& dirty = at<uint8_t>(this, kDirty);
		g_drawer.draw(at<unsigned>(this, kVertexBuffer), at<unsigned>(this, kIndexBuffer), at<void*>(this, kQuads), dirty != 0, n, start);
		dirty = 0;
		++*reinterpret_cast<unsigned*>(g_cocos + kDrawCounter);
	}
};

$on_mod(Loaded) {
	bool const want = Mod::get()->getSettingValue<bool>("fast-quads");
	if (!want) {
		log::info("Faster batch drawing: off");
		return;
	}
	g_cocos = reinterpret_cast<uintptr_t>(GetModuleHandleW(L"libcocos2d.dll"));
	auto const gl = GetModuleHandleW(L"opengl32.dll");
	auto const glew = GetModuleHandleW(L"glew32.dll");
	if (gl) {
		g_currentContext = reinterpret_cast<ContextFn>(GetProcAddress(gl, "wglGetCurrentContext"));
		g_getProc = reinterpret_cast<ProcFn>(GetProcAddress(gl, "wglGetProcAddress"));
	}
	if (glew) g_deleteSlot = reinterpret_cast<DeleteBuffers*>(GetProcAddress(glew, "__glewDeleteBuffers"));
	if (!g_cocos || !g_currentContext || !g_getProc || !g_deleteSlot ||
	    std::memcmp(reinterpret_cast<void*>(g_cocos + kCheckFrom), kBytes, sizeof(kBytes)) != 0) {
		log::warn("Faster batch drawing: the game's files don't match GD 2.2091, using the game's own code");
		return;
	}
	g_matches = g_active = true;
	if (turbo::ab::wanted()) {
		g_getMatrix = reinterpret_cast<GetMatrix>(GetProcAddress(GetModuleHandleW(L"libcocos2d.dll"), "kmGLGetMatrix"));
		if (g_getMatrix) turbo::ab::g_extraReports.push_back(&describeQuads);
	}
	turbo::ab::offer(turbo::ab::Quads, [](bool on) { g_active = on; });
	log::info("Faster batch drawing: ON");
}
