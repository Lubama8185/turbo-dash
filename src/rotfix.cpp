// "Precise moving and rotating objects" (GD 2.2091 only, off by default).
//
// UNLIKE EVERYTHING ELSE IN THIS MOD, THIS CHANGES PHYSICS (slightly).
//
// GD 2.2 adds up rounded (float) numbers 240 times per second in four places,
// and the rounding errors add up with them:
//
// 1. Rotate trigger, positions (processRotationActions): objects' positions are
//    rounded on every step. Far into a level that is about 0.002 units.
// 2. Scale trigger (processTransformActions) and advanced follow
//    (rotateObjects): the same.
// 3. Object angles (GameObject::addRotation and the two angle fields).
// 4. The clock of every move/rotate/scale action (GroupCommandObject2::step).
//    1/240 isn't a round number in binary, and the error always goes the same
//    way for a while, so actions longer than 64 seconds run up to 0.05 seconds
//    late or early: half a block at normal speed.
//
// Everything around these calculations still runs the game's code.
#include "rotmath.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/GameObject.hpp>
#include <Geode/modify/GroupCommandObject2.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>

using namespace geode::prelude;

namespace {
	// 1. rotate trigger
	constexpr uint8_t kRotateBytes[] = {
		0xf2, 0x0f, 0x10, 0x93, 0xc0, 0x03, 0x00, 0x00, 0x48, 0x8d, 0x4c, 0x24, 0x68, 0xf2, 0x0f, 0x10, 0x9b, 0xb8,
		0x03, 0x00, 0x00, 0xf3, 0x0f, 0x10, 0x83, 0xa4, 0x02, 0x00, 0x00, 0x0f, 0x5a, 0xc0, 0xc6, 0x83, 0x50, 0x03,
		0x00, 0x00, 0x01, 0xc6, 0x83, 0x52, 0x03, 0x00, 0x00, 0x01, 0xf3, 0x0f, 0x10, 0x4c, 0x24, 0x4c, 0x0f, 0x5a,
		0xc9, 0xf2, 0x0f, 0x5c, 0xd0, 0xf3, 0x0f, 0x10, 0x83, 0xa0, 0x02, 0x00, 0x00, 0x0f, 0x5a, 0xc0, 0xf2, 0x0f,
		0x5c, 0xd1, 0xf3, 0x0f, 0x10, 0x4c, 0x24, 0x48, 0x0f, 0x5a, 0xc9, 0xf2, 0x0f, 0x5c, 0xd8, 0x66, 0x0f, 0x5a,
		0xd2, 0xf2, 0x0f, 0x5c, 0xd9, 0x66, 0x0f, 0x5a, 0xcb, 0xff, 0x15, 0xe1, 0xac, 0x39, 0x00, 0x4c, 0x8d, 0x45,
		0x80, 0x48, 0x8d, 0x54, 0x24, 0x68, 0x48, 0x8d, 0x4c, 0x24, 0x58, 0xff, 0x15, 0xbd, 0xa9, 0x39, 0x00, 0x0f,
		0x2e, 0xf7, 0xf3, 0x0f, 0x10, 0x44, 0x24, 0x50, 0xf3, 0x0f, 0x58, 0x44, 0x24, 0x58, 0xf2, 0x0f, 0x10, 0x9b,
		0xb8, 0x03, 0x00, 0x00, 0xf2, 0x0f, 0x10, 0xa3, 0xc0, 0x03, 0x00, 0x00, 0xf3, 0x0f, 0x10, 0x8b, 0xa0, 0x02,
		0x00, 0x00, 0x0f, 0x5a, 0xc9, 0x0f, 0x5a, 0xd0, 0xf2, 0x0f, 0x5c, 0xd3, 0xf2, 0x0f, 0x58, 0xd1, 0xf3, 0x0f,
		0x10, 0x8b, 0xa4, 0x02, 0x00, 0x00, 0x0f, 0x5a, 0xc9, 0xf2, 0x0f, 0x58, 0xd3, 0xf2, 0x0f, 0x11, 0x93, 0xb8,
		0x03, 0x00, 0x00, 0xf3, 0x0f, 0x10, 0x44, 0x24, 0x54, 0xf3, 0x0f, 0x58, 0x44, 0x24, 0x5c, 0x0f, 0x5a, 0xd0,
		0xf2, 0x0f, 0x5c, 0xd4, 0xf2, 0x0f, 0x58, 0xd1, 0xf2, 0x0f, 0x58, 0xd4, 0xf2, 0x0f, 0x11, 0x93, 0xc0, 0x03,
		0x00, 0x00};
	// 2. scale trigger: where the center is rounded, and the new position
	constexpr uint8_t kScaleCenterBytes[] = {
		0xf2, 0x0f, 0x5c, 0xc3, 0x66, 0x0f, 0x5a, 0xc8, 0x48, 0x8d, 0x4c, 0x24, 0x68};
	constexpr uint8_t kScaleBytes[] = {
		0x0f, 0x10, 0x30, 0xf2, 0x0f, 0x10, 0x48, 0x10, 0x0f, 0x28, 0xc1, 0xf3, 0x0f, 0x58, 0x44, 0x24,
		0x78, 0x0f, 0x57, 0xdb, 0xf3, 0x0f, 0x5a, 0xd8, 0xf2, 0x0f, 0x5c, 0xdf, 0xf2, 0x0f, 0x58, 0x9e,
		0xb8, 0x03, 0x00, 0x00, 0xf2, 0x0f, 0x11, 0x9e, 0xb8, 0x03, 0x00, 0x00, 0x0f, 0x28, 0xc1, 0x0f,
		0xc6, 0xc0, 0x55, 0xf2, 0x0f, 0x11, 0x4d, 0xb8, 0xf3, 0x0f, 0x58, 0x44, 0x24, 0x7c, 0x0f, 0x57,
		0xd2, 0xf3, 0x0f, 0x5a, 0xd0, 0xf2, 0x41, 0x0f, 0x5c, 0xd0, 0xf2, 0x0f, 0x58, 0x96, 0xc0, 0x03,
		0x00, 0x00, 0xf2, 0x0f, 0x11, 0x96, 0xc0, 0x03, 0x00, 0x00};
	// 2. advanced follow: the same two places
	constexpr uint8_t kFollowCenterBytes[] = {
		0xf2, 0x0f, 0x5c, 0xc3, 0x66, 0x0f, 0x5a, 0xd1, 0x66, 0x0f, 0x5a, 0xc8};
	constexpr uint8_t kFollowBytes[] = {
		0x0f, 0x57, 0xc0, 0x48, 0x8b, 0xd3, 0xf2, 0x0f, 0x10, 0x50, 0x10, 0x0f, 0x28, 0xca, 0xf3, 0x0f,
		0x58, 0x4d, 0x00, 0xf3, 0x0f, 0x5c, 0x4c, 0x24, 0x20, 0xf3, 0x0f, 0x5a, 0xc1, 0x0f, 0x28, 0xca,
		0x0f, 0x28, 0xd7, 0xf2, 0x0f, 0x58, 0x83, 0xb8, 0x03, 0x00, 0x00, 0x0f, 0xc6, 0xc9, 0x55, 0xf2,
		0x0f, 0x11, 0x83, 0xb8, 0x03, 0x00, 0x00, 0x0f, 0x57, 0xc0, 0xf3, 0x0f, 0x58, 0x4d, 0x04, 0xf3,
		0x0f, 0x5c, 0x4c, 0x24, 0x24, 0xf3, 0x0f, 0x5a, 0xc1, 0xf2, 0x0f, 0x58, 0x83, 0xc0, 0x03, 0x00,
		0x00, 0xf2, 0x0f, 0x11, 0x83, 0xc0, 0x03, 0x00, 0x00};

	template <class T>
	inline T& at(void* base, size_t offset) {
		return *reinterpret_cast<T*>(static_cast<char*>(base) + offset);
	}
	// GameObject fields
	constexpr size_t kPosX = 0x3b8, kPosY = 0x3c0;       // double
	constexpr size_t kOffsetX = 0x2a0, kOffsetY = 0x2a4; // float, box offset
	constexpr size_t kRectDirty = 0x350, kBoxDirty = 0x352;

	struct Used {
		bool scale = false, follow = false;
		double longest = 0; // seconds, the longest running action
		float dt = 0;
	} g_used;
}

// Called for every object of a rotating group.
// frame: the game's stack frame. transform: the rotation it calculated.
extern "C" __attribute__((used)) void turbo_rot_body(void* object, char* frame, turbo::rot::Transform const* transform) {
	float const degrees = at<float>(frame, 0x44);
	float const moveX = at<float>(frame, 0x50), moveY = at<float>(frame, 0x54);
	void* const center = at<void*>(frame, 0x60);
	at<uint8_t>(object, kRectDirty) = 1;
	at<uint8_t>(object, kBoxDirty) = 1;

	double const ox = at<float>(object, kOffsetX), oy = at<float>(object, kOffsetY);
	double x = at<double>(object, kPosX) - ox, y = at<double>(object, kPosY) - oy;
	// The game rounds the center to a float once, before the loop. The center
	// can be part of the group and move during the loop, so its exact position
	// is remembered from the first object of the loop, while it still matches.
	static void* knownCenter = nullptr;
	static float knownX = 0, knownY = 0;
	static double cx = 0, cy = 0;
	float const savedX = at<float>(frame, 0x48), savedY = at<float>(frame, 0x4c);
	double const nowX = at<double>(center, kPosX) - at<float>(center, kOffsetX);
	double const nowY = at<double>(center, kPosY) - at<float>(center, kOffsetY);
	if (static_cast<float>(nowX) == savedX && static_cast<float>(nowY) == savedY) {
		cx = nowX;
		cy = nowY;
		knownCenter = center;
		knownX = savedX;
		knownY = savedY;
	} else if (center != knownCenter || savedX != knownX || savedY != knownY) {
		cx = savedX;
		cy = savedY;
		knownCenter = nullptr;
	}

	if (!turbo::rot::turn(x, y, cx, cy, degrees, moveX, moveY, *transform)) {
		static bool told = false;
		if (!told) {
			told = true;
			log::warn("Precise moving objects: a rotation wasn't a plain one, used the game's own calculation for it");
		}
		// The game's own way, step by step.
		auto const& t = *transform;
		double const px = static_cast<float>(x - savedX), py = static_cast<float>(y - savedY);
		float const rx = static_cast<float>(t.c * py + t.a * px + t.tx), ry = static_cast<float>(t.b * px + t.d * py + t.ty);
		x = moveX + rx;
		y = moveY + ry;
	} else {
		static bool told = false;
		if (!told) {
			told = true;
			log::info("Precise moving objects: working (first object rotated)");
		}
	}
	at<double>(object, kPosX) = x + ox;
	at<double>(object, kPosY) = y + oy;
}

extern "C" __attribute__((used)) uintptr_t turbo_rot_resume = 0;

// Entered by a jmp from inside processRotationActions: rbx = object, stack
// aligned, with room for calls. xmm6-xmm15 and the other registers the game
// still needs are kept by the called function.
extern "C" __attribute__((naked)) void turbo_rot_stub() {
	asm volatile(
		".intel_syntax noprefix\n"
		"mov rcx, rbx\n"
		"mov rdx, rsp\n"
		"lea r8, [rbp - 0x80]\n"
		"call turbo_rot_body\n"
		"ucomiss xmm6, xmm7\n" // the game tests this right after
		"jmp qword ptr [rip + turbo_rot_resume]\n"
		".att_syntax prefix\n");
}

// The center of a scaling / following group, saved before the game rounds it.
extern "C" {
	__attribute__((used)) double turbo_scale_center[2] = {0, 0};
	__attribute__((used)) double turbo_follow_center[2] = {0, 0};
	__attribute__((used)) uintptr_t turbo_scale_center_resume = 0;
	__attribute__((used)) uintptr_t turbo_scale_resume = 0;
	__attribute__((used)) uintptr_t turbo_follow_center_resume = 0;
	__attribute__((used)) uintptr_t turbo_follow_resume = 0;
}

// xmm0 = x + offset, xmm3 = offset, xmm1 = y (doubles); then the game's code
extern "C" __attribute__((naked)) void turbo_scale_center_stub() {
	asm volatile(
		".intel_syntax noprefix\n"
		"subsd xmm0, xmm3\n"
		"movsd qword ptr [rip + turbo_scale_center], xmm0\n"
		"movsd qword ptr [rip + turbo_scale_center + 8], xmm1\n"
		"cvtpd2ps xmm1, xmm0\n"
		"lea rcx, [rsp + 0x68]\n"
		"jmp qword ptr [rip + turbo_scale_center_resume]\n"
		".att_syntax prefix\n");
}
extern "C" __attribute__((naked)) void turbo_follow_center_stub() {
	asm volatile(
		".intel_syntax noprefix\n"
		"subsd xmm0, xmm3\n"
		"movsd qword ptr [rip + turbo_follow_center], xmm0\n"
		"movsd qword ptr [rip + turbo_follow_center + 8], xmm1\n"
		"cvtpd2ps xmm2, xmm1\n"
		"cvtpd2ps xmm1, xmm0\n"
		"jmp qword ptr [rip + turbo_follow_center_resume]\n"
		".att_syntax prefix\n");
}

// Per object of a scaling group. `result`: the transform the game calculated
// for the object, its tx / ty are the new position.
extern "C" __attribute__((used)) void turbo_scale_body(void* object, char* frame, char* rbp, turbo::rot::Transform const* result) {
	float const moveX = at<float>(frame, 0x78), moveY = at<float>(frame, 0x7c);
	double const ox = at<float>(object, kOffsetX), oy = at<float>(object, kOffsetY);
	double x = at<double>(object, kPosX) - ox, y = at<double>(object, kPosY) - oy;
	double const cx = turbo_scale_center[0], cy = turbo_scale_center[1];
	bool const known = static_cast<float>(cx) == at<float>(frame, 0x68) && static_cast<float>(cy) == at<float>(frame, 0x6c);
	if (!known || !turbo::rot::stretch(x, y, cx, cy, moveX, moveY, at<turbo::rot::Transform>(rbp, -0x28))) {
		x = result->tx + moveX;
		y = result->ty + moveY;
	} else g_used.scale = true;
	at<double>(object, kPosX) = x + ox;
	at<double>(object, kPosY) = y + oy;
}
// rsi = object, rbp / rsp = the game's, rax = result (at rbp - 0x58). The game
// goes on with the result's first half in xmm6 and the position in xmm3, xmm2.
extern "C" __attribute__((naked)) void turbo_scale_stub() {
	asm volatile(
		".intel_syntax noprefix\n"
		"mov rcx, rsi\n"
		"mov rdx, rsp\n"
		"mov r8, rbp\n"
		"mov r9, rax\n"
		"call turbo_scale_body\n"
		"movups xmm6, xmmword ptr [rbp - 0x58]\n"
		"movsd xmm3, qword ptr [rsi + 0x3b8]\n"
		"movsd xmm2, qword ptr [rsi + 0x3c0]\n"
		"jmp qword ptr [rip + turbo_scale_resume]\n"
		".att_syntax prefix\n");
}

// Per object of a group turned by the advanced follow trigger.
extern "C" __attribute__((used)) void turbo_follow_body(void* object, char* frame, float const* move, float const* center, turbo::rot::Transform const* result, float degrees) {
	double const ox = at<float>(object, kOffsetX), oy = at<float>(object, kOffsetY);
	double x = at<double>(object, kPosX) - ox, y = at<double>(object, kPosY) - oy;
	double const cx = turbo_follow_center[0], cy = turbo_follow_center[1];
	bool const known = static_cast<float>(cx) == center[0] && static_cast<float>(cy) == center[1];
	if (!known || !turbo::rot::turn(x, y, cx, cy, degrees, move[0], move[1], at<turbo::rot::Transform>(frame, 0x68))) {
		at<double>(object, kPosX) += result->tx + move[0] - at<float>(frame, 0x20);
		at<double>(object, kPosY) += result->ty + move[1] - at<float>(frame, 0x24);
		return;
	}
	g_used.follow = true;
	at<double>(object, kPosX) = x + ox;
	at<double>(object, kPosY) = y + oy;
}
// rbx = object, rbp = move, r15 = rounded center, xmm7 = degrees, rax = result.
// The game then calls rotateObject(rcx, rdx, xmm2).
extern "C" __attribute__((naked)) void turbo_follow_stub() {
	asm volatile(
		".intel_syntax noprefix\n"
		"mov rcx, rbx\n"
		"mov rdx, rsp\n"
		"mov r8, rbp\n"
		"mov r9, r15\n"
		"sub rsp, 0x40\n"
		"mov qword ptr [rsp + 0x20], rax\n"
		"movss dword ptr [rsp + 0x28], xmm7\n"
		"call turbo_follow_body\n"
		"add rsp, 0x40\n"
		"mov rcx, rdi\n"
		"mov rdx, rbx\n"
		"movaps xmm2, xmm7\n"
		"jmp qword ptr [rip + turbo_follow_resume]\n"
		".att_syntax prefix\n");
}

namespace {
	turbo::rot::AngleTable g_angles;

	bool wanted() { return Mod::get()->getSettingValue<bool>("precise-rotation"); }

	template <class Self>
	void onlyIfWanted(Self& self, char const* name) {
		if (wanted()) return;
		if (auto res = self.getHook(name); res.isOk()) res.unwrap()->setAutoEnable(false);
	}

	struct Patch {
		uintptr_t at, resume;
		uint8_t const* bytes;
		size_t size;
		void (*stub)();
		uintptr_t* resumeSlot;
	};

	// All places of a group or none, so a center is never saved without use.
	bool apply(char const* what, std::initializer_list<Patch> patches) {
		auto const base = geode::base::get();
		for (auto const& p : patches) {
			if (std::memcmp(reinterpret_cast<void*>(base + p.at), p.bytes, p.size) != 0) {
				log::warn("Precise moving objects: {}: game code doesn't match GD 2.2091 (or another mod changed it), not applied", what);
				return false;
			}
		}
		for (auto const& p : patches) {
			*p.resumeSlot = base + p.resume;
			// mov rax, imm64 ; jmp rax
			auto const target = reinterpret_cast<uint64_t>(p.stub);
			ByteVector bytes = {0x48, 0xb8};
			for (int i = 0; i < 8; ++i) bytes.push_back(static_cast<uint8_t>(target >> (i * 8)));
			bytes.push_back(0xff);
			bytes.push_back(0xe0);
			auto res = Mod::get()->patch(reinterpret_cast<void*>(base + p.at), bytes);
			if (!res) {
				log::error("Precise moving objects: {}: patch failed: {}", what, res.unwrapErr());
				return false;
			}
			if (auto patch = res.unwrap(); !patch->isEnabled()) {
				if (auto en = patch->enable(); !en) {
					log::error("Precise moving objects: {}: enabling patch failed: {}", what, en.unwrapErr());
					return false;
				}
			}
		}
		return true;
	}
}

// 3. All callers have just added `rotation` to both angle fields.
class $modify(TurboPreciseAngles, GameObject) {
	static void onModify(auto& self) { onlyIfWanted(self, "GameObject::addRotation"); }

	void addRotation(float rotation) {
		auto& angles = g_angles.of(this);
		auto& fieldX = at<float>(this, 0x2a8);
		auto& fieldY = at<float>(this, 0x2b0);
		fieldX = angles.x.added(fieldX, rotation);
		fieldY = angles.y.added(fieldY, rotation);
		// The same as the game's function, with the exact sums
		float const nodeX = this->getRotationX(), nodeY = this->getRotationY();
		float const newX = angles.nodeX.added(nodeX + rotation, rotation);
		float const newY = angles.nodeY.added(nodeY + rotation, rotation);
		if (nodeX == nodeY && newX == newY) this->setRotation(newX);
		else {
			this->setRotationX(newX);
			this->setRotationY(newY);
		}
	}
};

// 4.
class $modify(TurboPreciseClock, GroupCommandObject2) {
	static void onModify(auto& self) { onlyIfWanted(self, "GroupCommandObject2::step"); }

	void step(float dt) {
		// m_alreadyUpdated: first step, which the game's float clock skips
		if (!m_disabled && !m_finished && !m_alreadyUpdated) {
			m_deltaTimeInFloat = turbo::rot::steadyClock(m_deltaTime, m_deltaTimeInFloat, dt);
			if (m_deltaTimeInFloat > g_used.longest) {
				g_used.longest = m_deltaTimeInFloat;
				g_used.dt = dt;
			}
		}
		GroupCommandObject2::step(dt);
	}
};

class $modify(TurboPreciseReport, PlayLayer) {
	static void onModify(auto& self) { onlyIfWanted(self, "PlayLayer::onQuit"); }

	void onQuit() {
		// What the game's own clock would have shown for the longest action
		float clock = 0;
		int steps = 0;
		if (g_used.dt > 0.0005f) {
			steps = static_cast<int>(std::min(g_used.longest / g_used.dt, 1e6));
			for (int i = 0; i < steps; ++i) clock += g_used.dt;
		}
		log::info(
			"Precise moving objects: scale trigger {}, advanced follow {}, longest action {:.1f} s ({:.6f} s per step), GD's clock would have been {:+.4f} s off",
			g_used.scale ? "used" : "not used", g_used.follow ? "used" : "not used", g_used.longest, g_used.dt,
			clock - static_cast<double>(g_used.dt) * steps
		);
		g_used = {};
		g_angles.clear();
		PlayLayer::onQuit();
	}
};

$on_mod(Loaded) {
	if (!wanted()) return;
	bool const rotate = apply("rotate trigger", {
		{0x3349ee, 0x334ada, kRotateBytes, sizeof(kRotateBytes), &turbo_rot_stub, &turbo_rot_resume},
	});
	bool const scale = apply("scale trigger", {
		{0x335735, 0x335742, kScaleCenterBytes, sizeof(kScaleCenterBytes), &turbo_scale_center_stub, &turbo_scale_center_resume},
		{0x335bcb, 0x335c25, kScaleBytes, sizeof(kScaleBytes), &turbo_scale_stub, &turbo_scale_resume},
	});
	bool const follow = apply("advanced follow", {
		{0x338f7b, 0x338f87, kFollowCenterBytes, sizeof(kFollowCenterBytes), &turbo_follow_center_stub, &turbo_follow_center_resume},
		{0x33515c, 0x3351b5, kFollowBytes, sizeof(kFollowBytes), &turbo_follow_stub, &turbo_follow_resume},
	});
	log::info(
		"Precise moving objects: ON (changes physics slightly): rotate {}, scale {}, advanced follow {}, angles and clock on",
		rotate ? "on" : "off", scale ? "on" : "off", follow ? "on" : "off"
	);
}
