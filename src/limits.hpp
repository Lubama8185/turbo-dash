#pragma once
// Feature test only: finds out what limits the FPS. Measures how busy the
// graphics card and the busiest threads are, and counts OpenGL calls.
namespace turbo::limits {
	void begin();             // a level starts
	void frame(int version);  // once per frame on the game thread; -1 = not measuring
}
