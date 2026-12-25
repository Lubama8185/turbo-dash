#include "pool.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <immintrin.h>
#include <mutex>
#include <thread>
#include <vector>

namespace {
	thread_local bool t_worker = false;

	unsigned physicalCores() {
		DWORD len = 0;
		GetLogicalProcessorInformation(nullptr, &len);
		std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> info(len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION) + 1);
		if (len && GetLogicalProcessorInformation(info.data(), &len)) {
			unsigned cores = 0;
			for (size_t i = 0; i < len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION); ++i) {
				if (info[i].Relationship == RelationProcessorCore) ++cores;
			}
			if (cores) return cores;
		}
		unsigned hw = std::thread::hardware_concurrency();
		return hw >= 4 ? hw / 2 : std::max(1u, hw);
	}

	class PoolImpl final : public turbo::Pool {
	public:
		explicit PoolImpl(unsigned n) {
			for (unsigned i = 0; i < n; ++i) m_threads.emplace_back([this, i] { loop(i); });
		}
		unsigned workers() const override { return static_cast<unsigned>(m_threads.size()); }

		void run(size_t count, size_t chunk, std::function<void(size_t, size_t)> const& body) override {
			if (count == 0) return;
			m_body = &body;
			m_count = count;
			m_chunk = std::max<size_t>(1, chunk);
			m_next.store(0, std::memory_order_relaxed);
			{
				std::lock_guard lock(m_mutex);
				uint64_t const gen = m_gen.load(std::memory_order_relaxed) + 1;
				m_open.store(gen, std::memory_order_seq_cst);
				m_gen.store(gen, std::memory_order_release);
			}
			if (m_sleepers.load(std::memory_order_acquire) > 0) m_cv.notify_all();
			work();
			// Every piece is taken now. Close the job, so a worker that is
			// still waking up skips it, and wait only for the workers that
			// joined. (Worker: join, then look at m_open. Here: close, then
			// look at m_joined. So one of the two always sees the other.)
			m_open.store(0, std::memory_order_seq_cst);
			while (m_joined.load(std::memory_order_seq_cst) != 0) _mm_pause();
			m_body = nullptr;
		}

	private:
		// About 50-100 microseconds of spinning before a worker sleeps.
		static constexpr int kSpins = 4000;

		void work() {
			for (;;) {
				size_t start = m_next.fetch_add(m_chunk, std::memory_order_relaxed);
				if (start >= m_count) break;
				(*m_body)(start, std::min(m_count, start + m_chunk));
			}
		}

		void loop(unsigned index) {
			t_worker = true;
			// rand() keeps separate state per thread; give each worker its own
			// seed so particles on different workers don't repeat each other.
			std::srand(static_cast<unsigned>(
				std::chrono::high_resolution_clock::now().time_since_epoch().count()) ^ (index * 2654435761u));
			uint64_t seen = 0;
			for (;;) {
				uint64_t gen;
				int spins = 0;
				while ((gen = m_gen.load(std::memory_order_acquire)) == seen) {
					if (++spins < kSpins) {
						_mm_pause();
						continue;
					}
					std::unique_lock lock(m_mutex);
					m_sleepers.fetch_add(1, std::memory_order_acq_rel);
					m_cv.wait(lock, [&] { return m_gen.load(std::memory_order_acquire) != seen; });
					m_sleepers.fetch_sub(1, std::memory_order_acq_rel);
					spins = 0;
				}
				seen = gen;
				m_joined.fetch_add(1, std::memory_order_seq_cst);
				if (m_open.load(std::memory_order_seq_cst) == gen) work();
				m_joined.fetch_sub(1, std::memory_order_seq_cst);
			}
		}

		std::vector<std::thread> m_threads;
		std::mutex m_mutex;
		std::condition_variable m_cv;
		std::atomic<uint64_t> m_gen{0};
		std::atomic<uint64_t> m_open{0}; // the job that can be joined now, 0 = none
		std::atomic<int> m_joined{0};    // workers inside a job
		std::atomic<int> m_sleepers{0};
		std::atomic<size_t> m_next{0};
		std::function<void(size_t, size_t)> const* m_body = nullptr;
		size_t m_count = 0;
		size_t m_chunk = 1;
	};
}

bool turbo::onPoolWorker() { return t_worker; }

turbo::Pool& turbo::sharedPool() {
	static PoolImpl* pool = [] {
		unsigned cores = physicalCores();
		unsigned n = cores > 1 ? std::min(cores - 1, 15u) : 1u;
		return new PoolImpl(n);
	}();
	return *pool;
}
