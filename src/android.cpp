// Android (EXPERIMENTAL, untested on real devices): the system tweaks that
// replace the Windows ones (timer, power throttling, MMCSS, process priority).
//
//   - Game thread priority: raises the nice value of GD's main thread (which
//     runs logic and rendering) so background work interrupts it less. Apps
//     may do this to their own threads; if Android refuses the stronger value,
//     a milder one is tried, and if that fails too nothing changes.
//   - Fast cores (off by default): phones mix fast and slow CPU cores. This
//     keeps GD's main thread on the fast ones. Android's scheduler usually
//     does this already, so it's opt-in for beta testers to compare.
//
// None of the Windows-only patches (visibility, sections, sprite drawing,
// multi-core moving/particles, audio preload, song cache) are built for
// Android: they patch machine code found in the Windows game, and the
// Android game is a different binary.
#include "tweaks.hpp"

#include <Geode/Geode.hpp>

#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>

#include <fstream>
#include <string>
#include <vector>

using namespace geode::prelude;

namespace turbo {
	// The multi-core pool isn't built on Android, so no thread is a pool worker.
	bool onPoolWorker() { return false; }
}

namespace {
	std::string raiseThreadPriority() {
		pid_t const tid = gettid();
		int const before = getpriority(PRIO_PROCESS, tid);
		for (int nice : {-10, -4}) {
			if (setpriority(PRIO_PROCESS, tid, nice) == 0) {
				return fmt::format("Game thread priority: on (nice {} -> {})", before, nice);
			}
		}
		return "Game thread priority: Android didn't allow it, unchanged";
	}

	long maxFreqKHz(int cpu) {
		std::ifstream f("/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/cpufreq/cpuinfo_max_freq");
		long v = 0;
		if (f >> v) return v;
		return 0;
	}

	std::string pinToFastCores() {
		long const n = sysconf(_SC_NPROCESSORS_CONF);
		if (n <= 1 || n > CPU_SETSIZE) return "Fast cores: skipped (single core)";
		std::vector<long> freq(n);
		long lo = 0, hi = 0;
		for (int i = 0; i < n; ++i) {
			freq[i] = maxFreqKHz(i);
			if (!freq[i]) continue;
			if (!lo || freq[i] < lo) lo = freq[i];
			if (freq[i] > hi) hi = freq[i];
		}
		if (!hi || lo == hi) return "Fast cores: skipped (all cores are the same speed, or speeds unreadable)";

		cpu_set_t set;
		CPU_ZERO(&set);
		std::string list;
		for (int i = 0; i < n; ++i) {
			if (freq[i] > lo) { // every core faster than the slowest group
				CPU_SET(i, &set);
				list += (list.empty() ? "" : ",") + std::to_string(i);
			}
		}
		if (sched_setaffinity(gettid(), sizeof(set), &set) != 0) {
			return "Fast cores: Android didn't allow it, unchanged";
		}
		return fmt::format("Fast cores: on (game thread on cores {}, up to {} MHz)", list, hi / 1000);
	}
}

std::vector<std::string> turbo::applyTweaks(TweakOptions const& options) {
	std::vector<std::string> lines;
	lines.push_back("Android build: EXPERIMENTAL beta. Windows-only features are not included.");
	lines.push_back(options.gameThreadPriority ? raiseThreadPriority() : "Game thread priority: off");
	lines.push_back(Mod::get()->getSettingValue<bool>("android-fast-cores") ? pinToFastCores() : "Fast cores: off");
	return lines;
}

void turbo::releaseTweaks() {}
