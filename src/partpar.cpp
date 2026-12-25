// multi-core particle updates.
//
// Each particle system (CCParticleSystem::update) moves and ages its own
// particles; systems don't touch each other. While the game's scheduler runs,
// particle updates are collected instead of run, then after the scheduler is
// done they are spread across the CPU cores.
//
// Kept on the game thread, because they touch shared things:
//   - systems inside a CCParticleBatchNode (shared vertex buffer)
//   - systems with auto-remove on (they may remove themselves from the scene)
//   - the GPU upload at the end of each update (postStep): worker threads only
//     note that it's needed; the game thread does it afterwards
//   - if the same system is updated twice in one frame, both run right away,
//     in order
// Before the parallel part, each system's on-screen transform is worked out
// on the game thread, so workers only read it.
//
// Only kicks in when the previous frame had at least kMinParticles live
// particles; below that, threading costs more than it saves and everything
// runs exactly as before.
//
// The field offsets/bytes below are from GD 2.2091's libcocos2d.dll; if they
// don't match, the feature turns itself off.
#include "abtest.hpp"
#include "pool.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <Geode/Geode.hpp>
#include <Geode/modify/CCParticleSystem.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>
#include <Geode/modify/CCScheduler.hpp>

#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

using namespace geode::prelude;

namespace {
	bool g_enabled = false;
	bool g_deferring = false;
	int g_depth = 0;
	unsigned g_lastTotal = 0, g_frameTotal = 0;
	constexpr unsigned kMinParticles = 3000;

	// CCParticleSystem fields in GD 2.2091's libcocos2d
	constexpr size_t kBatchNode = 0x1b8;   // CCParticleBatchNode*
	constexpr size_t kCount = 0x1d0;       // unsigned particle count
	constexpr size_t kAutoRemove = 0x2b8;  // bool

	template <class T>
	T& at(void* base, size_t offset) {
		return *reinterpret_cast<T*>(reinterpret_cast<char*>(base) + offset);
	}

	struct Job {
		CCParticleSystem* sys;
		float dt;
	};
	std::vector<Job> g_jobs;
	std::unordered_map<CCParticleSystem*, size_t> g_index;

	std::mutex g_postMutex;
	std::vector<CCParticleSystemQuad*> g_post;

	bool eligible(CCParticleSystem* sys) {
		return at<void*>(sys, kBatchNode) == nullptr && !at<bool>(sys, kAutoRemove);
	}

	// Checks that CCParticleSystem::update reads the fields where we expect.
	bool layoutMatches() {
		HMODULE cocos = GetModuleHandleA("libcocos2d.dll");
		if (!cocos) return false;
		auto fn = reinterpret_cast<uint8_t const*>(GetProcAddress(cocos, "?update@CCParticleSystem@cocos2d@@UEAAXM@Z"));
		if (!fn) return false;
		static constexpr uint8_t autoRemove[] = {0x41, 0x80, 0xbf, 0xb8, 0x02, 0x00, 0x00, 0x00}; // cmp byte [r15+0x2b8], 0
		static constexpr uint8_t batchLoad[] = {0x49, 0x8b, 0x8f, 0xb8, 0x01, 0x00, 0x00};        // mov rcx, [r15+0x1b8]
		static constexpr uint8_t batchCmp[] = {0x49, 0x83, 0xbf, 0xb8, 0x01, 0x00, 0x00, 0x00};   // cmp qword [r15+0x1b8], 0
		return std::memcmp(fn + 0xb1a, autoRemove, sizeof(autoRemove)) == 0 &&
		       std::memcmp(fn + 0xadb, batchLoad, sizeof(batchLoad)) == 0 &&
		       std::memcmp(fn + 0xbb5, batchCmp, sizeof(batchCmp)) == 0;
	}

	void runNow(Job& job) {
		if (!job.sys) return;
		bool const saved = g_deferring;
		g_deferring = false;
		job.sys->update(job.dt);
		g_deferring = saved;
		job.sys->release();
		job.sys = nullptr;
	}

	void flush() {
		if (g_jobs.empty()) return;

		std::vector<Job*> parallel;
		for (auto& job : g_jobs) {
			if (job.sys && eligible(job.sys)) parallel.push_back(&job);
		}

		if (parallel.size() >= 2) {
			// Settle every parent's transform on this thread first.
			for (auto* job : parallel) job->sys->convertToWorldSpace(CCPoint(0.f, 0.f));

			turbo::sharedPool().run(parallel.size(), 1, [&](size_t begin, size_t end) {
				for (size_t i = begin; i < end; ++i) parallel[i]->sys->update(parallel[i]->dt);
			});
			// GPU uploads that the workers skipped.
			for (auto* quad : g_post) quad->postStep();
			g_post.clear();
			for (auto* job : parallel) {
				job->sys->release();
				job->sys = nullptr;
			}
		}

		// Everything else (and everything, if there was only one eligible
		// system) on the game thread, in the original order.
		for (auto& job : g_jobs) runNow(job);

		g_jobs.clear();
		g_index.clear();
	}
}

class $modify(TurboParParticles, CCParticleSystem) {
	void update(float dt) {
		if (!g_enabled || turbo::onPoolWorker()) {
			CCParticleSystem::update(dt);
			return;
		}
		g_frameTotal += at<unsigned>(this, kCount);
		if (!g_deferring) {
			CCParticleSystem::update(dt);
			return;
		}
		if (auto it = g_index.find(this); it != g_index.end()) {
			// Second update this frame: keep the order, run both now.
			runNow(g_jobs[it->second]);
			bool const saved = g_deferring;
			g_deferring = false;
			CCParticleSystem::update(dt);
			g_deferring = saved;
			return;
		}
		this->retain();
		g_index[this] = g_jobs.size();
		g_jobs.push_back({this, dt});
	}
};

class $modify(TurboParParticleQuad, CCParticleSystemQuad) {
	void postStep() {
		if (turbo::onPoolWorker()) {
			std::lock_guard lock(g_postMutex);
			g_post.push_back(this);
			return;
		}
		CCParticleSystemQuad::postStep();
	}
};

class $modify(TurboParScheduler, CCScheduler) {
	void update(float dt) {
		if (!g_enabled || g_depth > 0) {
			CCScheduler::update(dt);
			return;
		}
		++g_depth;
		g_frameTotal = 0;
		g_deferring = g_lastTotal >= kMinParticles;
		CCScheduler::update(dt);
		g_deferring = false;
		flush();
		g_lastTotal = g_frameTotal;
		--g_depth;
	}
};

$on_mod(Loaded) {
	if (!Mod::get()->getSettingValue<bool>("parallel-particles")) {
		log::info("Multi-core particles: off");
		return;
	}
	if (!layoutMatches()) {
		log::warn("Multi-core particles: libcocos2d doesn't match GD 2.2091, not applied");
		return;
	}
	g_enabled = true;
	turbo::ab::offer(turbo::ab::Particles, [](bool on) { g_enabled = on; });
	log::info("Multi-core particles: ON ({} helper threads, from {}+ live particles)",
	          turbo::sharedPool().workers(), kMinParticles);
}
