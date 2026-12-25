#pragma once
// Feature test only: what do the sprites sent to the graphics card consist
// of? Counts quads that can't be seen, and how many screens' worth of pixels
// get filled.
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace turbo {
	struct QuadStats {
		unsigned long long frames = 0, quads = 0, empty = 0, offscreen = 0, colorless = 0, clear = 0;
		double screens = 0, colorlessScreens = 0, clearScreens = 0; // 1 = the whole screen once

		struct Vertex { float x, y, z; unsigned char r, g, b, a; float u, v; };

		// Area of a quad (corners 0,1,3,2 going round) inside the screen, in screens.
		static double visibleArea(float const (&p)[4][2]) {
			double poly[12][2], next[12][2];
			int n = 4;
			int const round[4] = {0, 1, 3, 2};
			for (int i = 0; i < 4; ++i) { poly[i][0] = p[round[i]][0]; poly[i][1] = p[round[i]][1]; }
			for (int side = 0; side < 4 && n; ++side) {
				int const axis = side / 2;
				double const sign = side % 2 ? 1.0 : -1.0; // keep sign*coordinate <= 1
				int m = 0;
				for (int i = 0; i < n; ++i) {
					auto const& a = poly[i];
					auto const& b = poly[(i + 1) % n];
					double const da = 1.0 - sign * a[axis], db = 1.0 - sign * b[axis];
					if (da >= 0) { next[m][0] = a[0]; next[m++][1] = a[1]; }
					if ((da >= 0) != (db >= 0)) {
						double const t = da / (da - db);
						next[m][0] = a[0] + t * (b[0] - a[0]);
						next[m++][1] = a[1] + t * (b[1] - a[1]);
					}
				}
				n = m;
				std::copy(&next[0][0], &next[0][0] + n * 2, &poly[0][0]);
			}
			double area = 0;
			for (int i = 0; i < n; ++i) area += poly[i][0] * poly[(i + 1) % n][1] - poly[(i + 1) % n][0] * poly[i][1];
			return std::fabs(area) / 2.0 / 4.0; // the screen is 2 x 2
		}

		// m: projection x modelview, column by column (as OpenGL stores it).
		void add(Vertex const* v, size_t count, float const* m) {
			for (size_t q = 0; q < count; ++q, v += 4) {
				++quads;
				if ((v[0].x == v[1].x && v[0].y == v[1].y) || (v[0].x == v[2].x && v[0].y == v[2].y)) { ++empty; continue; }
				float p[4][2];
				for (int i = 0; i < 4; ++i) {
					float const w = m[3] * v[i].x + m[7] * v[i].y + m[11] * v[i].z + m[15];
					p[i][0] = (m[0] * v[i].x + m[4] * v[i].y + m[8] * v[i].z + m[12]) / w;
					p[i][1] = (m[1] * v[i].x + m[5] * v[i].y + m[9] * v[i].z + m[13]) / w;
				}
				double const area = visibleArea(p);
				if (area <= 0) { ++offscreen; continue; }
				screens += area;
				bool noAlpha = true, nothing = true;
				for (int i = 0; i < 4; ++i) {
					noAlpha = noAlpha && v[i].a == 0;
					nothing = nothing && v[i].a == 0 && v[i].r == 0 && v[i].g == 0 && v[i].b == 0;
				}
				if (nothing) { ++colorless; colorlessScreens += area; }
				else if (noAlpha) { ++clear; clearScreens += area; }
			}
		}
	};
}
