#pragma once
// "Test all features in one run": shared switches and the maths behind it.
// See abtest.cpp for how the test works.
#include <Geode/loader/Mod.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <random>
#include <string>
#include <vector>

namespace turbo::ab {
	enum Feature : int { DriverWaits, Quads, Sprites, Visibility, Moving, Particles, Text, VisibleLoop, FeatureCount };

	using Switch = void (*)(bool on);
	inline std::array<Switch, FeatureCount> g_switches{};

	// Called at startup by each feature that is really active. Features that
	// are turned off in the settings never register, so they aren't tested.
	inline void offer(Feature f, Switch s) { g_switches[f] = s; }

	inline bool wanted() {
#ifdef _WIN32
		static bool const on = geode::Mod::get()->getSettingValue<bool>("feature-test");
		return on;
#else
		return false; // the switchable features are Windows-only
#endif
	}
	// The profiler's own timers cost more in some features than in others,
	// which would make the comparison unfair, so the test turns it off.
	inline bool profilerWanted() {
		return geode::Mod::get()->getSettingValue<bool>("profiler") && !wanted();
	}

	// Drawing totals for the report (counted by quaddraw.cpp).
	struct DrawCounts { unsigned long long draws = 0, quads = 0, uploaded = 0, frames = 0; };
	inline DrawCounts g_drawCounts{};
	// Extra lines for the report.
	inline std::vector<std::vector<std::string> (*)()> g_extraReports;

	constexpr int kMaxVersions = FeatureCount + 2;

	struct VersionResult {
		double ms = 0;        // average frame time of this version
		double diffMs = 0;    // compared with version 0 in the same rounds
		double rangeMs = 0;   // 99% range of diffMs (+/-)
		double pct = 0;       // typical change in speed, %, each round counting equally
		double rangePct = 0;  // 99% range of pct (+/-)
	};

	// One stretch of frames with the same version, saved for later analysis.
	struct Block {
		int attempt, version, frames;
		float percent;
		double ms, worst;
	};

	// Shows every version once per round, in a new random order each round (so
	// a version can't keep landing on the same beat of the song), and compares
	// versions only within the same round, where the level looks the same.
	// Blocks are short because the level itself changes quickly: with 125 ms
	// blocks those changes hid everything smaller than about 10%.
	class Rounds {
	public:
		static constexpr double kBlockMs = 15.0;
		static constexpr double kWarmupMs = 2.0;
		static constexpr int kWarmupFrames = 3;
		static constexpr int kMinFrames = 5;

		void start(int versions, unsigned seed) {
			m_versions = versions;
			m_rng.seed(seed);
			m_rounds.clear();
			m_blocks.clear();
			m_dropped = 0;
			m_typical = 0;
			for (int i = 0; i < kMaxVersions; ++i) m_order[i] = i;
			newRound();
		}
		int current() const { return m_order[m_pos]; }
		int dropped() const { return m_dropped; }
		std::vector<Block> const& blocks() const { return m_blocks; }
		std::vector<std::array<double, kMaxVersions>> const& rounds() const { return m_rounds; }

		// Pause, restart, end of level: throw the unfinished round away.
		void interrupt() {
			if (m_pos == 0 && m_blockMs == 0) return;
			newRound();
		}

		// One finished frame of the current version.
		void frame(double ms, float percent = 0, int attempt = 0) {
			// A stutter would swamp the tiny differences measured here, and
			// can't be blamed on whichever version happened to be showing.
			if (ms > std::max(15.0, 4.0 * m_typical)) {
				++m_dropped;
				newRound();
				m_typical = m_typical == 0 ? ms : m_typical * 0.9 + ms * 0.1; // adapts if the FPS really dropped
				return;
			}
			m_typical = m_typical == 0 ? ms : m_typical * 0.99 + ms * 0.01;
			bool const warm = m_blockFrames >= kWarmupFrames && m_blockMs >= kWarmupMs;
			++m_blockFrames;
			m_blockMs += ms;
			if (warm) {
				m_sum += ms;
				m_worst = std::max(m_worst, ms);
				++m_frames;
			}
			if (m_blockMs < kBlockMs || m_frames < kMinFrames) return;
			m_round[current()] = m_sum / m_frames;
			m_blocks.push_back({attempt, current(), m_frames, percent, m_sum / m_frames, m_worst});
			clearBlock();
			if (++m_pos == m_versions) {
				m_rounds.push_back(m_round);
				newRound();
			}
		}

		// slowestQuarter: only the rounds where the level itself was heaviest,
		// picked by the average of all versions so no version is favored.
		std::vector<VersionResult> results(bool slowestQuarter, size_t& used) const {
			auto rows = m_rounds;
			if (slowestQuarter) {
				auto total = [this](auto const& r) {
					double t = 0;
					for (int v = 0; v < m_versions; ++v) t += r[v];
					return t;
				};
				std::sort(rows.begin(), rows.end(), [&](auto const& a, auto const& b) { return total(a) > total(b); });
				rows.resize(rows.size() / 4);
			}
			used = rows.size();
			std::vector<VersionResult> out(m_versions);
			if (rows.size() < 2) return out;
			double const n = static_cast<double>(rows.size());
			for (int v = 0; v < m_versions; ++v) {
				double mean = 0, diff = 0, var = 0, lg = 0, lgVar = 0;
				for (auto const& r : rows) { mean += r[v]; diff += r[v] - r[0]; lg += std::log(r[0] / r[v]); }
				mean /= n;
				diff /= n;
				lg /= n;
				for (auto const& r : rows) {
					double const d = r[v] - r[0] - diff, l = std::log(r[0] / r[v]) - lg;
					var += d * d;
					lgVar += l * l;
				}
				out[v] = {mean, diff, 2.6 * std::sqrt(var / (n - 1) / n),
				          100.0 * (std::exp(lg) - 1.0), 260.0 * std::sqrt(lgVar / (n - 1) / n)};
			}
			return out;
		}

	private:
		void clearBlock() { m_blockMs = m_sum = m_worst = 0; m_blockFrames = m_frames = 0; }
		void newRound() {
			clearBlock();
			m_pos = 0;
			std::shuffle(m_order.begin(), m_order.begin() + m_versions, m_rng);
		}

		int m_versions = 1, m_pos = 0, m_dropped = 0;
		int m_blockFrames = 0, m_frames = 0;
		double m_blockMs = 0, m_sum = 0, m_worst = 0, m_typical = 0;
		std::vector<Block> m_blocks;
		std::array<int, kMaxVersions> m_order{};
		std::array<double, kMaxVersions> m_round{};
		std::vector<std::array<double, kMaxVersions>> m_rounds;
		std::mt19937 m_rng;
	};
}
