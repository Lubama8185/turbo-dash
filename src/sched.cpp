// Thread scheduling, process priority and GPU choice, plus the entry points.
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

namespace turbo {

#ifdef _WIN32

namespace detail {

namespace {
	HANDLE g_mmcssHandle = nullptr;

	std::string lastError() {
		return "error " + std::to_string(GetLastError());
	}
}

std::string applyGameThreadPriority() {
	DWORD taskIndex = 0;
	g_mmcssHandle = AvSetMmThreadCharacteristicsW(L"Games", &taskIndex);
	if (!g_mmcssHandle) {
		return "Game thread scheduling: failed (" + lastError() + ")";
	}
	AvSetMmThreadPriority(g_mmcssHandle, AVRT_PRIORITY_HIGH);
	return "Game thread scheduling: on";
}

std::string applyAboveNormalPriority() {
	DWORD current = GetPriorityClass(GetCurrentProcess());
	// Never lower a priority the player already raised (e.g. with Task Manager).
	if (current == HIGH_PRIORITY_CLASS || current == REALTIME_PRIORITY_CLASS) {
		return "Process priority: left at the higher value you already set";
	}
	if (SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS)) {
		return "Process priority: above normal";
	}
	return "Process priority: failed (" + lastError() + ")";
}

std::string applyHighPerformanceGpu() {
	wchar_t exePath[MAX_PATH * 2]{};
	DWORD len = GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(std::size(exePath)));
	if (len == 0 || len >= std::size(exePath)) {
		return "Fast GPU: couldn't find GeometryDash.exe";
	}

	constexpr wchar_t const* keyPath = L"Software\\Microsoft\\DirectX\\UserGpuPreferences";
	constexpr wchar_t const* wanted = L"GpuPreference=2;";

	// If the player already picked a GPU for GD in Windows settings, respect it.
	wchar_t existing[128]{};
	DWORD size = sizeof(existing);
	LSTATUS read = RegGetValueW(
		HKEY_CURRENT_USER, keyPath, exePath, RRF_RT_REG_SZ, nullptr, existing, &size
	);
	if (read == ERROR_SUCCESS) {
		if (wcsstr(existing, L"GpuPreference=2;")) return "Fast GPU: already set";
		return "Fast GPU: left alone (you already chose a GPU for GD in Windows settings)";
	}

	LSTATUS write = RegSetKeyValueW(
		HKEY_CURRENT_USER, keyPath, exePath, REG_SZ, wanted,
		static_cast<DWORD>((wcslen(wanted) + 1) * sizeof(wchar_t))
	);
	if (write == ERROR_SUCCESS) return "Fast GPU: set, takes effect next time you start GD";
	return "Fast GPU: failed (registry error " + std::to_string(write) + ")";
}

void releaseMmcss() {
	if (g_mmcssHandle) {
		AvRevertMmThreadCharacteristics(g_mmcssHandle);
		g_mmcssHandle = nullptr;
	}
}

} // namespace detail

std::vector<std::string> applyTweaks(TweakOptions const& o) {
	using namespace detail;
	std::vector<std::string> report;
	if (o.timerResolution) report.push_back(applyTimerResolution());
	if (o.noPowerThrottling) report.push_back(applyNoPowerThrottling());
	if (o.gameThreadPriority) report.push_back(applyGameThreadPriority());
	if (o.aboveNormalPriority) report.push_back(applyAboveNormalPriority());
	if (o.highPerformanceGpu) report.push_back(applyHighPerformanceGpu());
	return report;
}

void releaseTweaks() {
	detail::releaseMmcss();
	detail::releaseTimer();
}

#else

std::vector<std::string> applyTweaks(TweakOptions const&) {
	return {"Turbo Dash only does anything on Windows"};
}
void releaseTweaks() {}

#endif

} // namespace turbo
