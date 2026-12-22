#pragma once
// Shared worker pool for the multi-core features.
//
// - One worker per physical CPU core minus one (the game's own thread is the
//   last core). Hyper-threads are skipped: this work mostly waits on RAM, and
//   two threads on one core just share the same memory queue.
// - Workers spin for a short moment after each job before going to sleep, so
//   back-to-back jobs in the same frame start in microseconds instead of
//   waiting for Windows to wake a thread.
// - The calling (game) thread always works on the job too.
#include <cstddef>
#include <functional>

namespace turbo {
	// True on pool worker threads (never on the game thread).
	bool onPoolWorker();

	class Pool;
	// Created on first use, never destroyed (joining threads while the game
	// unloads can hang; Windows ends them when the game exits).
	Pool& sharedPool();

	class Pool {
	public:
		virtual ~Pool() = default;
		virtual unsigned workers() const = 0;
		// Calls body(begin, end) over [0, count) in pieces of `chunk`,
		// spread over all workers plus the calling thread. Returns when done.
		virtual void run(size_t count, size_t chunk, std::function<void(size_t, size_t)> const& body) = 0;
	};
}
