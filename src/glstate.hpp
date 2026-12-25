#pragma once
// The memory behind "Skip graphics driver waits" (see glstate.cpp). Kept
// separate so it can be tested outside the game.
//
// NVIDIA's driver runs OpenGL on its own thread. A question like "which
// framebuffer is bound?" makes the game stop until that thread has finished
// everything sent so far. The answers are values the game set itself, so they
// are remembered here and the question never has to be asked.
#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#define TURBO_GLAPI __stdcall
#else
#define TURBO_GLAPI
#endif

namespace turbo::gl {
	class StateMemory {
	public:
		void (TURBO_GLAPI* realGetIntegerv)(unsigned, int*) = nullptr;
		void (TURBO_GLAPI* realGetFloatv)(unsigned, float*) = nullptr;

		static constexpr unsigned kFramebuffer = 0x8CA6, kClearColor = 0x0C22, kClearDepth = 0x0B73, kClearStencil = 0x0B91;
		static constexpr int kCheckEvery = 128; // ask the driver this often anyway, to be sure
		static constexpr int kMaxWrong = 3;     // then stop answering that question

		long long answered = 0; // questions answered without the driver
		int wrong = 0;

		// ---- what the game sets ----
		void bindFramebuffer(unsigned target, unsigned name) {
			// 0x8D40 = both, 0x8CA9 = drawing only (0x8CA8, reading, isn't asked for)
			if (target == 0x8D40 || target == 0x8CA9) set(m_fb, {0.f}, static_cast<int>(name));
		}
		void deleteFramebuffers() { m_fb.known = false; } // deleting the bound one unbinds it
		void clearColor(float r, float g, float b, float a) { set(m_color, {r, g, b, a}, 0); }
		void clearDepth(double d) { set(m_depth, {static_cast<float>(std::clamp(d, 0.0, 1.0))}, 0); }
		void clearStencil(int s) {
			set(m_stencil, {0.f}, s);
			m_stencil.known = s >= 0 && s <= 255; // drivers disagree on what they report otherwise
		}
		void forgetAll() { m_fb.known = m_color.known = m_depth.known = m_stencil.known = false; }

		// ---- what the game asks ----
		void getIntegerv(unsigned what, int* out, bool allowed) {
			Value* v = what == kFramebuffer ? &m_fb : what == kClearStencil ? &m_stencil : nullptr;
			if (!v || !out) return realGetIntegerv(what, out);
			if (fromMemory(*v, allowed)) { *out = v->i; return; }
			realGetIntegerv(what, out);
			learn(*v, v->known && v->i != *out);
			v->i = *out;
		}
		void getFloatv(unsigned what, float* out, bool allowed) {
			Value* v = what == kClearColor ? &m_color : what == kClearDepth ? &m_depth : nullptr;
			if (!v || !out) return realGetFloatv(what, out);
			int const n = what == kClearColor ? 4 : 1;
			if (fromMemory(*v, allowed)) { std::memcpy(out, v->f, n * sizeof(float)); return; }
			realGetFloatv(what, out);
			bool differs = false;
			for (int k = 0; k < n; ++k) differs |= std::fabs(v->f[k] - out[k]) > 0.002f;
			learn(*v, v->known && differs);
			std::memcpy(v->f, out, n * sizeof(float));
		}

	private:
		struct Floats { float v[4]; };
		struct Value {
			bool known = false;
			int i = 0, sinceCheck = 0, wrong = 0;
			float f[4]{};
		};
		Value m_fb, m_color, m_depth, m_stencil;

		static void set(Value& v, Floats f, int i) {
			std::memcpy(v.f, f.v, sizeof(v.f));
			v.i = i;
			v.known = true;
		}
		bool fromMemory(Value& v, bool allowed) {
			if (!allowed || !v.known || v.wrong >= kMaxWrong || ++v.sinceCheck >= kCheckEvery) return false;
			++answered;
			return true;
		}
		void learn(Value& v, bool wasWrong) {
			if (wasWrong) { ++v.wrong; ++wrong; }
			v.sinceCheck = 0;
			v.known = true;
		}
	};
}
