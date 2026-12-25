#pragma once
// Reads the call stack of a paused thread (used by the stall sampler and the
// feature test). Include <windows.h> first.
#include <cstdint>

namespace turbo {
	// Walks the paused thread's stack using the unwind tables every x64 module
	// has. Nothing here allocates memory or takes locks the paused thread
	// might be holding.
	// starts (optional): where the function containing each address begins.
	inline int captureStack(HANDLE thread, ULONG_PTR stackLow, ULONG_PTR stackHigh, DWORD64* out, int maxFrames,
	                        DWORD64* starts = nullptr) {
		CONTEXT ctx{};
		ctx.ContextFlags = CONTEXT_FULL;
		if (!GetThreadContext(thread, &ctx)) return 0;
		int n = 0;
		for (; n < maxFrames && ctx.Rip; ++n) {
			out[n] = ctx.Rip;
			DWORD64 imageBase = 0;
			auto entry = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
			if (starts) starts[n] = entry ? imageBase + entry->BeginAddress : ctx.Rip;
			if (entry) {
				void* handlerData = nullptr;
				DWORD64 establisher = 0;
				RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, entry, &ctx, &handlerData, &establisher, nullptr);
			} else if (n == 0) {
				// Leaf function: the return address is right on top of the stack.
				if (ctx.Rsp < stackLow || ctx.Rsp + 8 > stackHigh) { ++n; break; }
				ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
				ctx.Rsp += 8;
			} else {
				++n; // code without unwind info (e.g. a hook trampoline): stop here
				break;
			}
			if (ctx.Rsp < stackLow || ctx.Rsp >= stackHigh) { ++n; break; }
		}
		return n;
	}
}
