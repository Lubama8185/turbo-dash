#pragma once
// Include <windows.h> first.
#include <cstdint>
#include <cstring>

namespace turbo {
	// Points a module's import of an OpenGL function somewhere else.
	// before (optional): receives the address that was there.
	inline bool redirect(HMODULE module, char const* function, void* to, void** before = nullptr) {
		auto const base = reinterpret_cast<uint8_t*>(module);
		auto const dos = reinterpret_cast<IMAGE_DOS_HEADER const*>(base);
		if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
		auto const nt = reinterpret_cast<IMAGE_NT_HEADERS const*>(base + dos->e_lfanew);
		auto const& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
		if (!dir.VirtualAddress) return false;
		for (auto d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR const*>(base + dir.VirtualAddress); d->Name; ++d) {
			if (lstrcmpiA(reinterpret_cast<char const*>(base + d->Name), "opengl32.dll") != 0 || !d->OriginalFirstThunk) continue;
			auto names = reinterpret_cast<IMAGE_THUNK_DATA const*>(base + d->OriginalFirstThunk);
			auto slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
			for (; names->u1.AddressOfData; ++names, ++slots) {
				if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
				auto const entry = reinterpret_cast<IMAGE_IMPORT_BY_NAME const*>(base + names->u1.AddressOfData);
				if (std::strcmp(reinterpret_cast<char const*>(entry->Name), function) != 0) continue;
				if (before) *before = reinterpret_cast<void*>(slots->u1.Function);
				DWORD old = 0;
				if (!VirtualProtect(&slots->u1.Function, sizeof(void*), PAGE_READWRITE, &old)) return false;
				slots->u1.Function = reinterpret_cast<ULONGLONG>(to);
				VirtualProtect(&slots->u1.Function, sizeof(void*), old, &old);
				return true;
			}
		}
		return false;
	}
}
