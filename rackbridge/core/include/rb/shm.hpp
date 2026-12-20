// rackbridge core: named shared memory between processes.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace rb {

// A named block of memory, shared by every process that opens the same name.
// The first opener creates it, zero-filled. Not real-time safe: open and close
// from a non-audio thread.
class SharedMemory {
public:
	SharedMemory() = default;
	~SharedMemory() { close(); }
	SharedMemory(const SharedMemory&) = delete;
	SharedMemory& operator=(const SharedMemory&) = delete;

	// `name` must already be sanitised (see sanitizeName). Returns false on failure.
	bool open(const std::string& name, size_t size) {
		close();
#ifdef _WIN32
		std::wstring wname = L"Local\\";
		for (char ch : name) wname += static_cast<wchar_t>(static_cast<unsigned char>(ch));
		// Everyone may read/write; low integrity label, so an elevated host and a
		// normal one can still share the stream.
		SECURITY_ATTRIBUTES sa{};
		sa.nLength = sizeof(sa);
		PSECURITY_DESCRIPTOR sd = nullptr;
		if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
		        L"D:P(A;;GA;;;WD)S:(ML;;NW;;;LW)", SDDL_REVISION_1, &sd, nullptr)) {
			sa.lpSecurityDescriptor = sd;
		}
		uint64_t sz = size;
		HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, sd ? &sa : nullptr, PAGE_READWRITE,
		                                static_cast<DWORD>(sz >> 32), static_cast<DWORD>(sz & 0xffffffffu),
		                                wname.c_str());
		DWORD err = GetLastError();
		if (sd) LocalFree(sd);
		if (!map) return false;
		void* view = MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, size);
		if (!view) {
			CloseHandle(map);
			return false;
		}
		map_ = map;
		created_ = (err != ERROR_ALREADY_EXISTS);
#else
		std::string pname = "/" + name;
		int fd = shm_open(pname.c_str(), O_RDWR | O_CREAT | O_EXCL, 0666);
		created_ = fd >= 0;
		if (fd < 0) fd = shm_open(pname.c_str(), O_RDWR, 0666);
		if (fd < 0) return false;
		if (created_ && ftruncate(fd, static_cast<off_t>(size)) != 0) {
			::close(fd);
			return false;
		}
		void* view = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		::close(fd);
		if (view == MAP_FAILED) return false;
#endif
		ptr_ = view;
		size_ = size;
		return true;
	}

	void close() {
		if (!ptr_) return;
#ifdef _WIN32
		UnmapViewOfFile(ptr_);
		CloseHandle(map_);
		map_ = nullptr;
#else
		munmap(ptr_, size_);
		// The POSIX object outlives its users; it is reused by name, never unlinked here.
#endif
		ptr_ = nullptr;
		size_ = 0;
		created_ = false;
	}

	void* data() const { return ptr_; }
	size_t size() const { return size_; }
	bool created() const { return created_; }

	// Keeps [A-Za-z0-9._-], maps everything else to '_', at most 48 characters.
	static std::string sanitizeName(const std::string& in) {
		std::string out;
		for (char ch : in) {
			if (out.size() >= 48) break;
			bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
			          ch == '.' || ch == '_' || ch == '-';
			out += ok ? ch : '_';
		}
		return out.empty() ? std::string("default") : out;
	}

private:
	void* ptr_ = nullptr;
	size_t size_ = 0;
	bool created_ = false;
#ifdef _WIN32
	HANDLE map_ = nullptr;
#endif
};

}  // namespace rb
