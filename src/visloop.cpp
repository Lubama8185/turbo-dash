// Memory prefetching for the visible-object loop (GD 2.2091 only).
// Part of the "memory-prefetch" setting.
//
// Every frame, PlayLayer::updateVisibility (win 0x50de00) goes through all
// visible objects to update their color, opacity and enter effect. Each object
// is over 1 KB, and the loop reads about 14 separate places in it plus a few
// small blocks it points to. In levels with many objects the CPU mostly waits
// for that memory.
//
// This adds one step at the top of the loop: ask for the data of the objects
// that come up next, so it is there when the loop reaches them. Prefetching is
// only a hint to the CPU. It changes no values, so the result is identical.
//
// How: the first 3 instructions of the loop are replaced by a jump to the stub
// below, which prefetches, runs those same 3 instructions and jumps back.
// Only applied if the bytes there match 2.2091 exactly.
#include "abtest.hpp"
#include "memopt.hpp"

#include <Geode/Geode.hpp>

#include <cstdint>
#include <cstring>

using namespace geode::prelude;

namespace {
	constexpr uintptr_t kPatchAt = 0x50e2e0;  // top of the loop
	constexpr uintptr_t kResumeAt = 0x50e2f2; // after the 3 replaced instructions
	constexpr uint8_t kPatchBytes[] = {
		0x48, 0x8b, 0x86, 0x80, 0x33, 0x00, 0x00, // mov rax, [rsi+0x3380]  visible objects
		0x48, 0x8b, 0x3c, 0xd0,                   // mov rdi, [rax+rdx*8]   this object
		0x48, 0x63, 0x87, 0x30, 0x05, 0x00, 0x00, // movsxd rax, dword ptr [rdi+0x530]
		0x85, 0xc0};                              // test eax, eax (kept)
}

extern "C" __attribute__((used)) uintptr_t turbo_visloop_resume = 0;
extern "C" __attribute__((used)) uint8_t turbo_visloop_on = 0;

// In: rsi = layer, rdx = index. Free to use here, because the game sets them
// again before reading them: rax, rcx, r8-r11 and the flags.
extern "C" __attribute__((naked)) void turbo_visloop_stub() {
	asm volatile(
		".intel_syntax noprefix\n"
		"mov rax, qword ptr [rsi + 0x3380]\n"
		"mov rdi, qword ptr [rax + rdx*8]\n"
		"cmp byte ptr [rip + turbo_visloop_on], 0\n"
		"je .Lturbo_visloop_done\n"
		"movsxd r9, dword ptr [rsi + 0x3398]\n" // number of visible objects
		// 12 objects ahead: the fields of the object itself
		"lea r8, [rdx + 12]\n"
		"cmp r8, r9\n"
		"jge .Lturbo_visloop_near\n"
		"mov rcx, qword ptr [rax + r8*8]\n"
		"prefetcht0 byte ptr [rcx]\n"
		"prefetcht0 byte ptr [rcx + 0x14c]\n"
		"prefetcht0 byte ptr [rcx + 0x294]\n"
		"prefetcht0 byte ptr [rcx + 0x2f0]\n"
		"prefetcht0 byte ptr [rcx + 0x305]\n"
		"prefetcht0 byte ptr [rcx + 0x378]\n"
		"prefetcht0 byte ptr [rcx + 0x3d0]\n"
		"prefetcht0 byte ptr [rcx + 0x3f8]\n"
		"prefetcht0 byte ptr [rcx + 0x411]\n"
		"prefetcht0 byte ptr [rcx + 0x439]\n"
		"prefetcht0 byte ptr [rcx + 0x450]\n"
		"prefetcht0 byte ptr [rcx + 0x4a8]\n"
		"prefetcht0 byte ptr [rcx + 0x4f8]\n"
		"prefetcht0 byte ptr [rcx + 0x530]\n"
		".Lturbo_visloop_near:\n"
		// 5 objects ahead: what those fields point to (may be null, which is
		// fine: a prefetch of a bad address does nothing)
		"lea r8, [rdx + 5]\n"
		"cmp r8, r9\n"
		"jge .Lturbo_visloop_done\n"
		"mov rcx, qword ptr [rax + r8*8]\n"
		"mov r10, qword ptr [rcx + 0x450]\n"
		"mov r11, qword ptr [rcx + 0x4a0]\n"
		"prefetcht0 byte ptr [r10 + 8]\n"
		"prefetcht0 byte ptr [r11]\n"
		"mov r10, qword ptr [rcx + 0x4b0]\n"
		"mov r11, qword ptr [rcx + 0x380]\n"
		"prefetcht0 byte ptr [r10]\n"
		"prefetcht0 byte ptr [r11 + 0x14c]\n"
		".Lturbo_visloop_done:\n"
		"movsxd rax, dword ptr [rdi + 0x530]\n"
		"jmp qword ptr [rip + turbo_visloop_resume]\n"
		".att_syntax prefix\n");
}

$on_mod(Loaded) {
	turbo::mem::loadPrefetch();
	if (!turbo::mem::g_prefetch) return;
	auto const base = geode::base::get();
	auto const patchAt = reinterpret_cast<uint8_t*>(base + kPatchAt);
	if (std::memcmp(patchAt, kPatchBytes, sizeof(kPatchBytes)) != 0) {
		log::warn("Visible object prefetching: game code doesn't match GD 2.2091 (or another mod changed it), not applied");
		return;
	}
	turbo_visloop_resume = base + kResumeAt;

	// mov rax, imm64 ; jmp rax
	auto const target = reinterpret_cast<uint64_t>(&turbo_visloop_stub);
	ByteVector bytes = {0x48, 0xb8};
	for (int i = 0; i < 8; ++i) bytes.push_back(static_cast<uint8_t>(target >> (i * 8)));
	bytes.push_back(0xff);
	bytes.push_back(0xe0);
	auto res = Mod::get()->patch(patchAt, bytes);
	if (!res) {
		log::error("Visible object prefetching: patch failed: {}", res.unwrapErr());
		return;
	}
	if (auto patch = res.unwrap(); !patch->isEnabled()) {
		if (auto en = patch->enable(); !en) {
			log::error("Visible object prefetching: enabling patch failed: {}", en.unwrapErr());
			return;
		}
	}
	turbo_visloop_on = 1;
	turbo::ab::offer(turbo::ab::VisibleLoop, [](bool on) { turbo_visloop_on = on ? 1 : 0; });
	log::info("Visible object prefetching: ON");
}
