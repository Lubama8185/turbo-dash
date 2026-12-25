#pragma once
// The OpenGL part of "Faster batch drawing" (see quaddraw.cpp). Kept separate
// so it can be tested outside the game.
//
// GD draws a batch of sprites with about 9 driver calls: bind the vertex
// buffer, upload it if it changed, describe the 3 vertex fields, bind the
// index buffer, draw, and unbind both buffers. All of that except the upload
// and the draw is the same every time for a given batch, so it is recorded
// once in a vertex array object (VAO): bind VAO, upload if changed, draw,
// unbind VAO.
#include <cstddef>
#include <vector>

#ifdef _WIN32
#define TURBO_GL __stdcall
#else
#define TURBO_GL
#endif

namespace turbo::gl {
	using Enum = unsigned;
	using Uint = unsigned;

	struct Api {
		void (TURBO_GL* genVertexArrays)(int, Uint*) = nullptr;
		void (TURBO_GL* deleteVertexArrays)(int, Uint const*) = nullptr;
		void (TURBO_GL* bindVertexArray)(Uint) = nullptr;
		void (TURBO_GL* bindBuffer)(Enum, Uint) = nullptr;
		void (TURBO_GL* bufferSubData)(Enum, ptrdiff_t, ptrdiff_t, void const*) = nullptr;
		void (TURBO_GL* namedBufferSubData)(Uint, ptrdiff_t, ptrdiff_t, void const*) = nullptr; // optional
		void (TURBO_GL* enableVertexAttribArray)(Uint) = nullptr;
		void (TURBO_GL* vertexAttribPointer)(Uint, int, Enum, unsigned char, int, void const*) = nullptr;
		void (TURBO_GL* drawElements)(Enum, int, Enum, void const*) = nullptr;

		bool complete() const {
			return genVertexArrays && deleteVertexArrays && bindVertexArray && bindBuffer && bufferSubData &&
			       enableVertexAttribArray && vertexAttribPointer && drawElements;
		}
	};

	constexpr size_t kQuadBytes = 96;   // 4 corners x (3 floats, 4 color bytes, 2 floats)
	constexpr int kVertexBytes = 24;

	class QuadDrawer {
	public:
		Api api;

		// Same result as CCTextureAtlas::drawNumberOfQuads, after its texture bind.
		void draw(Uint vertices, Uint indices, void const* quads, bool changed, unsigned count, unsigned start) {
			Uint const vao = find(vertices, indices);
			if (changed) {
				ptrdiff_t const at = static_cast<ptrdiff_t>(start * kQuadBytes);
				ptrdiff_t const size = static_cast<ptrdiff_t>(count * kQuadBytes);
				auto const from = static_cast<char const*>(quads) + at;
				if (api.namedBufferSubData) {
					api.namedBufferSubData(vertices, at, size, from);
				} else {
					api.bindBuffer(0x8892, vertices);
					api.bufferSubData(0x8892, at, size, from);
					api.bindBuffer(0x8892, 0);
				}
			}
			api.bindVertexArray(vao);
			api.drawElements(4 /*triangles*/, static_cast<int>(count * 6), 0x1403 /*unsigned short*/,
			                 reinterpret_cast<void const*>(static_cast<size_t>(start) * 6 * 2));
			// The rest of the game expects no VAO to be bound.
			api.bindVertexArray(0);
		}

		// The driver may hand a deleted buffer's number to a new buffer, so its
		// VAO must go at the same time.
		void forget(Uint vertices) {
			if (vertices >= m_known.size() || !m_known[vertices].vao) return;
			api.deleteVertexArrays(1, &m_known[vertices].vao);
			m_known[vertices] = {};
		}

		// The OpenGL context is gone, and all VAOs with it.
		void contextLost() { m_known.clear(); }

	private:
		struct Entry { Uint vao = 0, indices = 0; };
		std::vector<Entry> m_known; // by vertex buffer number (small integers)

		Uint find(Uint vertices, Uint indices) {
			if (vertices < m_known.size() && m_known[vertices].vao) {
				if (m_known[vertices].indices == indices) return m_known[vertices].vao;
				forget(vertices);
			}
			if (vertices >= m_known.size()) m_known.resize(vertices + 64);
			Entry e;
			e.indices = indices;
			api.genVertexArrays(1, &e.vao);
			api.bindVertexArray(e.vao);
			api.bindBuffer(0x8892, vertices);
			for (Uint i = 0; i < 3; ++i) api.enableVertexAttribArray(i);
			api.vertexAttribPointer(0, 3, 0x1406, 0, kVertexBytes, nullptr);                             // position
			api.vertexAttribPointer(1, 4, 0x1401, 1, kVertexBytes, reinterpret_cast<void const*>(12));  // color
			api.vertexAttribPointer(2, 2, 0x1406, 0, kVertexBytes, reinterpret_cast<void const*>(16));  // texture position
			api.bindBuffer(0x8893, indices); // remembered by the VAO
			api.bindVertexArray(0);
			api.bindBuffer(0x8892, 0);
			m_known[vertices] = e;
			return e.vao;
		}
	};
}
