// "Skip graphics driver waits": answers a few OpenGL questions from memory.
//
// Found with the CPU sampler (RTX 5060): the game's main thread spent 39% of
// its time in Anathema and 45% in Skeletal Shenanigans stopped inside
// NVIDIA's driver, waiting for an answer to glGetIntegerv/glGetFloatv:
//   - GD's shader effects (CCRenderTexture::begin and beginWithClear) ask for
//     the current framebuffer and the clear color, depth and stencil values,
//     only to put them back afterwards
//   - Mega Hack asks for the current framebuffer at the end of every frame
// Why that is slow, and what is remembered instead: see glstate.hpp.
//
// How: the calls that set these values are watched (through glew's function
// pointers and libcocos2d's import table), and the import table entries that
// ask for them point here. Only libcocos2d and Mega Hack are redirected,
// because they are known to switch framebuffers through glew, where it is
// seen. Overlays and other mods keep talking to the driver directly.
//
// Safety: every 128th question still goes to the driver. If the remembered
// value was wrong 3 times, that question always goes to the driver again.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "abtest.hpp"
#include "glstate.hpp"
#include "redirect.hpp"

#include <Geode/Geode.hpp>

#include <cstdint>
#include <cstring>

using namespace geode::prelude;
using turbo::redirect;

namespace {
	bool g_active = false;
	turbo::gl::StateMemory g_state;
	DWORD g_thread = 0;
	HGLRC g_context = nullptr;
	HGLRC (WINAPI* g_currentContext)() = nullptr;

	using BindFn = void (__stdcall*)(unsigned, unsigned);
	using DeleteFn = void (__stdcall*)(int, unsigned const*);
	BindFn* g_bindSlot = nullptr;
	BindFn* g_bindExtSlot = nullptr;
	DeleteFn* g_deleteSlot = nullptr;
	BindFn g_realBind = nullptr, g_realBindExt = nullptr;
	DeleteFn g_realDelete = nullptr;
	void (__stdcall* g_realClearColor)(float, float, float, float) = nullptr;
	void (__stdcall* g_realClearDepth)(double) = nullptr;
	void (__stdcall* g_realClearStencil)(int) = nullptr;

	// Only the game's own thread and OpenGL context are remembered.
	bool ours() {
		if (GetCurrentThreadId() != g_thread) return false;
		HGLRC const now = g_currentContext();
		if (now != g_context) {
			g_context = now;
			g_state.forgetAll();
		}
		return now != nullptr;
	}

	void __stdcall onBind(unsigned target, unsigned name) {
		g_realBind(target, name);
		if (ours()) g_state.bindFramebuffer(target, name);
	}
	void __stdcall onBindExt(unsigned target, unsigned name) {
		g_realBindExt(target, name);
		if (ours()) g_state.bindFramebuffer(target, name);
	}
	void __stdcall onDelete(int n, unsigned const* names) {
		g_realDelete(n, names);
		if (ours()) g_state.deleteFramebuffers();
	}
	void __stdcall onClearColor(float r, float g, float b, float a) {
		g_realClearColor(r, g, b, a);
		if (ours()) g_state.clearColor(r, g, b, a);
	}
	void __stdcall onClearDepth(double d) {
		g_realClearDepth(d);
		if (ours()) g_state.clearDepth(d);
	}
	void __stdcall onClearStencil(int s) {
		g_realClearStencil(s);
		if (ours()) g_state.clearStencil(s);
	}

	template <class T>
	bool watch(T* slot, T mine, T& real) {
		if (!slot || !*slot) return false;
		if (*slot == mine) return true;
		real = *slot;
		*slot = mine;
		g_state.forgetAll();
		return true;
	}
	// glew fills its pointers in again when the game makes a new context.
	bool watching() {
		bool const a = watch(g_bindSlot, &onBind, g_realBind);
		bool const b = watch(g_deleteSlot, &onDelete, g_realDelete);
		watch(g_bindExtSlot, &onBindExt, g_realBindExt); // not every driver has it
		return a && b;
	}

	void __stdcall onGetIntegerv(unsigned what, int* out) {
		if (!ours()) return g_state.realGetIntegerv(what, out);
		g_state.getIntegerv(what, out, watching() && g_active);
	}
	void __stdcall onGetFloatv(unsigned what, float* out) {
		if (!ours()) return g_state.realGetFloatv(what, out);
		g_state.getFloatv(what, out, g_active);
	}

	template <class T>
	bool load(T& fn, HMODULE dll, char const* name) {
		fn = reinterpret_cast<T>(GetProcAddress(dll, name));
		return fn != nullptr;
	}

	// Runs on the first frame, when every mod is loaded.
	void setUp() {
		auto const cocos = GetModuleHandleW(L"libcocos2d.dll");
		auto const gl = GetModuleHandleW(L"opengl32.dll");
		auto const glew = GetModuleHandleW(L"glew32.dll");
		bool ok = cocos && gl && glew;
		ok = ok && load(g_currentContext, gl, "wglGetCurrentContext") && load(g_state.realGetIntegerv, gl, "glGetIntegerv") &&
		     load(g_state.realGetFloatv, gl, "glGetFloatv") && load(g_realClearColor, gl, "glClearColor") &&
		     load(g_realClearDepth, gl, "glClearDepth") && load(g_realClearStencil, gl, "glClearStencil") &&
		     load(g_bindSlot, glew, "__glewBindFramebuffer") && load(g_deleteSlot, glew, "__glewDeleteFramebuffers");
		if (ok) load(g_bindExtSlot, glew, "__glewBindFramebufferEXT");
		g_thread = GetCurrentThreadId();
		if (!ok || !watching()) {
			log::warn("Skip graphics driver waits: something needed is missing, not applied");
			return;
		}
		// Watch first, then answer.
		bool const sets = redirect(cocos, "glClearColor", reinterpret_cast<void*>(&onClearColor)) &&
		                  redirect(cocos, "glClearDepth", reinterpret_cast<void*>(&onClearDepth)) &&
		                  redirect(cocos, "glClearStencil", reinterpret_cast<void*>(&onClearStencil));
		bool const asks = sets && redirect(cocos, "glGetFloatv", reinterpret_cast<void*>(&onGetFloatv)) &&
		                  redirect(cocos, "glGetIntegerv", reinterpret_cast<void*>(&onGetIntegerv));
		if (!asks) {
			log::warn("Skip graphics driver waits: the game's files don't look as expected, not applied");
			return;
		}
		bool megaHack = false;
		if (auto const mh = GetModuleHandleW(L"absolllute.megahack.dll")) {
			megaHack = redirect(mh, "glGetIntegerv", reinterpret_cast<void*>(&onGetIntegerv));
		}
		g_active = true;
		turbo::ab::offer(turbo::ab::DriverWaits, [](bool on) { g_active = on; });
		turbo::ab::g_extraReports.push_back([] {
			return std::vector<std::string>{fmt::format("{} driver waits skipped, {} wrong answers", g_state.answered, g_state.wrong)};
		});
		log::info("Skip graphics driver waits: ON (game{})", megaHack ? " and Mega Hack" : "");
	}
}

$on_mod(Loaded) {
	if (!Mod::get()->getSettingValue<bool>("skip-driver-waits")) {
		log::info("Skip graphics driver waits: off");
		return;
	}
	queueInMainThread([] { setUp(); });
}
