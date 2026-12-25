#pragma once
// Samples what the game thread is doing during the feature test, about 500
// times a second, to show where the time in a frame really goes.
#include <string>

namespace turbo::sample {
	void setRunning(bool on);      // game thread only; the first call remembers the thread
	void setVersion(int version);  // which version of the feature test is showing
	void clear();
	// Writes "count,version,innermost function;its caller;..." lines.
	bool save(std::wstring const& file, std::string const& title);
}
