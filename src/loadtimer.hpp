#pragma once
// "Loading timer" (testing): see loadtimer.cpp.

namespace turbo::fastlevel {
	extern bool g_on; // Faster level loading, switched by the loading timer
}

namespace turbo::loadtimer {
	extern bool g_sampling; // The loading timer is using the CPU sampler: the feature test waits
}
