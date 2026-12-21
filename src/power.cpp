// Timer and power-throttling tweaks.
#include "tweaks.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <timeapi.h>
#include <avrt.h>
#include <cwchar>
#include <iterator>

// Older SDKs may lack these; the values are fixed by the Windows ABI.
#ifndef PROCESS_POWER_THROTTLING_CURRENT_VERSION
#define PROCESS_POWER_THROTTLING_CURRENT_VERSION 1
#endif
#ifndef PROCESS_POWER_THROTTLING_EXECUTION_SPEED
#define PROCESS_POWER_THROTTLING_EXECUTION_SPEED 0x1
#endif
#ifndef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
#define PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION 0x4
#endif
#endif

namespace turbo::detail {

#ifdef _WIN32

namespace {
	// Same layout as THREAD_POWER_THROTTLING_STATE; declared here because some
	// toolchains don't ship it. ThreadPowerThrottling is value 3 in the ABI.
	struct ThreadThrottleState {
		ULONG Version;
		ULONG ControlMask;
		ULONG StateMask;
	};
	constexpr auto kThreadPowerThrottling = static_cast<THREAD_INFORMATION_CLASS>(3);

	bool g_timerRaised = false;
	UINT g_timerPeriod = 1;
}

std::string applyTimerResolution() {
	TIMECAPS caps{};
	if (timeGetDevCaps(&caps, sizeof(caps)) == MMSYSERR_NOERROR && caps.wPeriodMin > 1) {
		g_timerPeriod = caps.wPeriodMin;
	}
	if (timeBeginPeriod(g_timerPeriod) == TIMERR_NOERROR) {
		g_timerRaised = true;
		return "Precise frame timing: on (" + std::to_string(g_timerPeriod) + " ms timer)";
	}
	return "Precise frame timing: failed";
}

std::string applyNoPowerThrottling() {
	// Opt the process out of EcoQoS / Efficiency Mode, and stop Windows 11 from
	// ignoring our timer request when the window is minimized or covered.
	PROCESS_POWER_THROTTLING_STATE process{};
	process.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
	process.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED |
		PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
	process.StateMask = 0; // 0 = explicitly NOT throttled

	bool processOk = SetProcessInformation(
		GetCurrentProcess(), ProcessPowerThrottling, &process, sizeof(process)
	) != 0;
	if (!processOk) {
		// Windows 10 before 21H2 rejects the timer flag; retry with speed only.
		process.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
		processOk = SetProcessInformation(
			GetCurrentProcess(), ProcessPowerThrottling, &process, sizeof(process)
		) != 0;
	}

	ThreadThrottleState thread{1, 0x1, 0};
	bool threadOk = SetThreadInformation(
		GetCurrentThread(), kThreadPowerThrottling, &thread, sizeof(thread)
	) != 0;

	if (processOk && threadOk) return "Block power throttling: on";
	if (processOk || threadOk) return "Block power throttling: partly on";
	return "Block power throttling: not supported on this Windows version";
}

void releaseTimer() {
	if (g_timerRaised) {
		timeEndPeriod(g_timerPeriod);
		g_timerRaised = false;
	}
}

#endif

} // namespace turbo::detail
