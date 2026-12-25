#pragma once
// The math of "Precise rotating objects" (see rotfix.cpp), kept separate so
// it can be tested outside the game.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace turbo::rot {
	struct Transform { float a, b, c, d, tx, ty; }; // cocos2d::CCAffineTransform

	// Turns the point (x, y) around (cx, cy) by `degrees` (clockwise, like
	// cocos2d), then moves it by (mx, my). All in double precision.
	// `game` is the transform the game calculated for the same rotation. If it
	// isn't a plain rotation around that center, nothing happens and false is
	// returned, so the caller can use the game's own way.
	inline bool turn(double& x, double& y, double cx, double cy, float degrees, float mx, float my, Transform const& game) {
		static float lastDegrees = 0;
		static double cosine = 1, sine = 0;
		if (degrees != lastDegrees) { // the same for every object of a group
			double const radians = -static_cast<double>(degrees) * (3.14159265358979323846 / 180.0);
			cosine = std::cos(radians);
			sine = std::sin(radians);
			lastDegrees = degrees;
		}
		double const slack = 1.0 + (std::fabs(cx) + std::fabs(cy)) * 1e-5;
		bool const plain = std::fabs(game.a - cosine) < 1e-4 && std::fabs(game.d - cosine) < 1e-4 &&
		                   std::fabs(game.b - sine) < 1e-4 && std::fabs(game.c + sine) < 1e-4 &&
		                   std::fabs(game.tx - cx) < slack * 0.01 && std::fabs(game.ty - cy) < slack * 0.01;
		if (!plain) return false;
		double const dx = x - cx, dy = y - cy;
		x = cosine * dx - sine * dy + cx + mx;
		y = sine * dx + cosine * dy + cy + my;
		return true;
	}

	// Same for the scale trigger: any scaling, skewing or turning around
	// (cx, cy). The shape of the transform is the game's own (its rounding
	// doesn't depend on how far into the level this is), the positions are doubles.
	inline bool stretch(double& x, double& y, double cx, double cy, float mx, float my, Transform const& game) {
		double const slack = 1.0 + (std::fabs(cx) + std::fabs(cy)) * 1e-5;
		if (!(std::fabs(game.tx - cx) < slack * 0.01 && std::fabs(game.ty - cy) < slack * 0.01)) return false;
		double const dx = x - cx, dy = y - cy;
		x = game.a * dx + game.c * dy + cx + mx;
		y = game.b * dx + game.d * dy + cy + my;
		return true;
	}

	// A float the game adds small steps to, plus its exact value. If the game
	// (reset, checkpoint, editor) set it to something else in between, it no
	// longer matches and the exact value starts over from the game's.
	struct Sum {
		double exact = 0;
		float last = 0;
		// `now`: the value after the game added `step`. Returns the better one.
		float added(float now, float step) {
			exact = last + step == now ? exact + step : static_cast<double>(now);
			return last = static_cast<float>(exact);
		}
	};
	struct Angles { Sum x, y, nodeX, nodeY; };

	// Object -> Angles. Never holds on to objects: a wrong or old entry is
	// noticed by Sum.
	class AngleTable {
		struct Slot { void const* key = nullptr; Angles value; };
		std::vector<Slot> m_slots;
		size_t m_used = 0;
		static size_t hash(void const* key) {
			return static_cast<size_t>((reinterpret_cast<uintptr_t>(key) >> 4) * 0x9e3779b97f4a7c15ull >> 20);
		}
		Slot& find(void const* key) {
			size_t const mask = m_slots.size() - 1;
			size_t i = hash(key) & mask;
			while (m_slots[i].key && m_slots[i].key != key) i = (i + 1) & mask;
			return m_slots[i];
		}
	public:
		Angles& of(void const* key) {
			if (m_used * 2 >= m_slots.size()) {
				std::vector<Slot> old(m_slots.empty() ? 1024 : m_slots.size() * 2);
				old.swap(m_slots);
				for (auto const& slot : old) if (slot.key) find(slot.key) = slot;
			}
			auto& slot = find(key);
			if (!slot.key) {
				slot.key = key;
				++m_used;
			}
			return slot.value;
		}
		void clear() {
			m_slots = {};
			m_used = 0;
		}
	};

	// The clock of a move/rotate/scale action. The game keeps it twice: `total`
	// (double, exact, includes the first step) and `clock` (float, without the
	// first step, the one it uses). Returns what `clock` should be before the
	// game adds `dt`. While the speed of time changes, it stays the game's.
	inline float steadyClock(double total, float clock, float dt) {
		if (std::fabs(total - clock - dt) > 3e-5) return clock;
		return static_cast<float>(total - dt);
	}
}
