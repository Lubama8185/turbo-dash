#pragma once
// Unpacks a GD save file (every byte XOR 11 -> URL-safe base64 -> gzip) without
// any shared state, so it can run on any thread. Kept apart from the mod so it
// can be tested on its own. Refuses (returns false) anything out of the
// ordinary instead of guessing; the caller then uses the game's own code.
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace turbo::save {
	// zlib's z_stream (Windows x64 layout, 0x58 bytes)
	struct Stream {
		uint8_t const* nextIn;
		uint32_t availIn;
		uint32_t totalIn;
		uint8_t* nextOut;
		uint32_t availOut;
		uint32_t totalOut;
		char const* msg;
		void* state;
		void* alloc;
		void* free;
		void* opaque;
		int32_t dataType;
		uint32_t adler;
		uint32_t reserved;
	};

	struct Zlib {
		int (*init)(Stream*, int windowBits, char const* version, int size) = nullptr;
		int (*inflate)(Stream*, int flush) = nullptr;
		int (*end)(Stream*) = nullptr;
		explicit operator bool() const { return init && inflate && end; }
	};

	constexpr uint8_t kKey = 11;

	// Value of an encrypted character, 0xff = not part of the alphabet
	constexpr std::array<uint8_t, 256> makeTable() {
		std::array<uint8_t, 256> t{};
		t.fill(0xff);
		char const* chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
		for (int i = 0; i < 64; ++i) t[static_cast<uint8_t>(chars[i]) ^ kKey] = static_cast<uint8_t>(i);
		return t;
	}
	inline constexpr auto kTable = makeTable();

	inline bool decodeBase64(uint8_t const* in, size_t size, std::vector<uint8_t>& out) {
		if (size < 4 || size % 4) return false;
		size_t padding = 0;
		while (padding < 2 && in[size - 1 - padding] == ('=' ^ kKey)) ++padding;
		size_t const whole = size / 4 - (padding ? 1 : 0);
		out.resize(size / 4 * 3);
		uint8_t* o = out.data();
		uint8_t bad = 0; // stays below 64 as long as every character is valid
		for (size_t i = 0; i < whole; ++i, in += 4, o += 3) {
			uint8_t const a = kTable[in[0]], b = kTable[in[1]], c = kTable[in[2]], d = kTable[in[3]];
			bad |= a | b | c | d;
			o[0] = static_cast<uint8_t>(a << 2 | b >> 4);
			o[1] = static_cast<uint8_t>(b << 4 | c >> 2);
			o[2] = static_cast<uint8_t>(c << 6 | d);
		}
		if (padding) {
			uint8_t const a = kTable[in[0]], b = kTable[in[1]], c = padding == 1 ? kTable[in[2]] : 0;
			bad |= a | b | c;
			*o++ = static_cast<uint8_t>(a << 2 | b >> 4);
			if (padding == 1) *o++ = static_cast<uint8_t>(b << 4 | c >> 2);
		}
		out.resize(static_cast<size_t>(o - out.data()));
		return bad < 64;
	}

	// zlib checks the length and CRC-32 stored at the end of the data; only
	// Z_STREAM_END after that check counts.
	inline bool gunzip(Zlib const& z, std::vector<uint8_t> const& in, std::string& out) {
		if (in.size() < 18 || in.size() > 0x7fffffff || in[0] != 0x1f || in[1] != 0x8b) return false;
		uint32_t length;
		std::memcpy(&length, in.data() + in.size() - 4, 4);
		// The game counts in signed 32-bit numbers; deflate can't exceed ~1032:1
		if (length == 0 || length > 0x7ff00000u || length / 1100 > in.size()) return false;
		Stream s{};
		s.nextIn = in.data();
		s.availIn = static_cast<uint32_t>(in.size());
		if (z.init(&s, 47, "1.2.11", sizeof(Stream)) != 0) return false;
		int result = -1;
		uint32_t left = 0;
		out.resize_and_overwrite(length, [&](char* data, size_t) {
			s.nextOut = reinterpret_cast<uint8_t*>(data);
			s.availOut = length;
			result = z.inflate(&s, 4); // Z_FINISH
			left = s.availOut;
			return static_cast<size_t>(length);
		});
		bool const all = s.availIn == 0;
		z.end(&s);
		if (result == 1 && left == 0 && all) return true;
		out = {};
		return false;
	}

	inline bool unpack(Zlib const& z, uint8_t const* data, size_t size, std::string& out) {
		std::vector<uint8_t> packed;
		return decodeBase64(data, size, packed) && gunzip(z, packed, out);
	}
}
