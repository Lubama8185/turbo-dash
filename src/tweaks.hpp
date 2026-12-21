#pragma once
#include <string>
#include <vector>

namespace turbo {

struct TweakOptions {
	bool timerResolution = true;
	bool noPowerThrottling = true;
	bool gameThreadPriority = true;
	bool aboveNormalPriority = true;
	bool highPerformanceGpu = true;
};

std::vector<std::string> applyTweaks(TweakOptions const& options);
void releaseTweaks();

namespace detail {
	std::string applyTimerResolution();
	std::string applyNoPowerThrottling();
	void releaseTimer();
}

} // namespace turbo
