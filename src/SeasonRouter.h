#pragma once

#include "Config.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <string>
#include <string_view>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

namespace SGC::SeasonRouter
{
	using CreateFileW_t = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
	using CreateFileA_t = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
	using FindFirstFileW_t = HANDLE(WINAPI*)(LPCWSTR, LPWIN32_FIND_DATAW);
	using FindFirstFileA_t = HANDLE(WINAPI*)(LPCSTR, LPWIN32_FIND_DATAA);
	using FindFirstFileExW_t = HANDLE(WINAPI*)(LPCWSTR, FINDEX_INFO_LEVELS, LPVOID, FINDEX_SEARCH_OPS, LPVOID, DWORD);
	using GetFileAttributesW_t = DWORD(WINAPI*)(LPCWSTR);
	using GetFileAttributesA_t = DWORD(WINAPI*)(LPCSTR);
	using GetFileAttributesExW_t = BOOL(WINAPI*)(LPCWSTR, GET_FILEEX_INFO_LEVELS, LPVOID);
	using GetFileAttributesExA_t = BOOL(WINAPI*)(LPCSTR, GET_FILEEX_INFO_LEVELS, LPVOID);
	using CreateDirectoryW_t = BOOL(WINAPI*)(LPCWSTR, LPSECURITY_ATTRIBUTES);
	using CreateDirectoryA_t = BOOL(WINAPI*)(LPCSTR, LPSECURITY_ATTRIBUTES);
	using DeleteFileW_t = BOOL(WINAPI*)(LPCWSTR);
	using DeleteFileA_t = BOOL(WINAPI*)(LPCSTR);
	using MoveFileExW_t = BOOL(WINAPI*)(LPCWSTR, LPCWSTR, DWORD);
	using CopyFileW_t = BOOL(WINAPI*)(LPCWSTR, LPCWSTR, BOOL);
	using Wfopen_t = std::FILE*(__cdecl*)(const wchar_t*, const wchar_t*);
	using Fopen_t = std::FILE*(__cdecl*)(const char*, const char*);

	inline Config*          g_cfg = nullptr;
	inline std::atomic<int> g_activeSeason{ -1 };  // -1 = flat Data\Grass\ passthrough
	inline std::atomic<bool> g_exePatched{ false };
	inline std::atomic<bool> g_breakerPatched{ false };
	inline std::atomic<bool> g_breakerCrtPatched{ false };
	inline void (*g_seasonRefreshFn)() = nullptr;
	inline std::atomic<std::uint64_t> g_lastSeasonPollMs{ 0 };

	inline CreateFileW_t          g_realCreateFileW = nullptr;
	inline CreateFileA_t          g_realCreateFileA = nullptr;
	inline FindFirstFileW_t       g_realFindFirstFileW = nullptr;
	inline FindFirstFileA_t       g_realFindFirstFileA = nullptr;
	inline FindFirstFileExW_t     g_realFindFirstFileExW = nullptr;
	inline GetFileAttributesW_t   g_realGetFileAttributesW = nullptr;
	inline GetFileAttributesA_t   g_realGetFileAttributesA = nullptr;
	inline GetFileAttributesExW_t g_realGetFileAttributesExW = nullptr;
	inline GetFileAttributesExA_t g_realGetFileAttributesExA = nullptr;
	inline CreateDirectoryW_t     g_realCreateDirectoryW = nullptr;
	inline CreateDirectoryA_t     g_realCreateDirectoryA = nullptr;
	inline DeleteFileW_t          g_realDeleteFileW = nullptr;
	inline DeleteFileA_t          g_realDeleteFileA = nullptr;
	inline MoveFileExW_t          g_realMoveFileExW = nullptr;
	inline CopyFileW_t            g_realCopyFileW = nullptr;
	inline Wfopen_t               g_realWfopen = nullptr;
	inline Fopen_t                g_realFopen = nullptr;

	inline std::string NarrowUtf8(std::wstring_view a_w)
	{
		if (a_w.empty()) {
			return {};
		}
		const int bytes = WideCharToMultiByte(CP_UTF8, 0, a_w.data(), static_cast<int>(a_w.size()), nullptr, 0, nullptr, nullptr);
		if (bytes <= 0) {
			return {};
		}
		std::string out(static_cast<std::size_t>(bytes), '\0');
		WideCharToMultiByte(CP_UTF8, 0, a_w.data(), static_cast<int>(a_w.size()), out.data(), bytes, nullptr, nullptr);
		return out;
	}

	inline std::wstring WidenAcp(LPCSTR a_s)
	{
		if (!a_s || !*a_s) {
			return {};
		}
		const int len = static_cast<int>(std::strlen(a_s));
		const int wlen = MultiByteToWideChar(CP_ACP, 0, a_s, len, nullptr, 0);
		if (wlen <= 0) {
			return {};
		}
		std::wstring out(static_cast<std::size_t>(wlen), L'\0');
		MultiByteToWideChar(CP_ACP, 0, a_s, len, out.data(), wlen);
		return out;
	}

	inline bool FastContainsGrassW(LPCWSTR a_s) noexcept
	{
		if (!a_s) {
			return false;
		}
		for (const wchar_t* p = a_s; *p; ++p) {
			if ((p[0] == L'g' || p[0] == L'G') &&
				(p[1] == L'r' || p[1] == L'R') &&
				(p[2] == L'a' || p[2] == L'A') &&
				(p[3] == L's' || p[3] == L'S') &&
				(p[4] == L's' || p[4] == L'S')) {
				return true;
			}
			if (p[0] == L'.' &&
				(p[1] == L'g' || p[1] == L'G') &&
				(p[2] == L'i' || p[2] == L'I') &&
				(p[3] == L'd' || p[3] == L'D')) {
				return true;
			}
		}
		return false;
	}

	inline bool FastContainsGrassA(LPCSTR a_s) noexcept
	{
		if (!a_s) {
			return false;
		}
		for (const char* p = a_s; *p; ++p) {
			if ((p[0] == 'g' || p[0] == 'G') &&
				(p[1] == 'r' || p[1] == 'R') &&
				(p[2] == 'a' || p[2] == 'A') &&
				(p[3] == 's' || p[3] == 'S') &&
				(p[4] == 's' || p[4] == 'S')) {
				return true;
			}
			if (p[0] == '.' &&
				(p[1] == 'g' || p[1] == 'G') &&
				(p[2] == 'i' || p[2] == 'I') &&
				(p[3] == 'd' || p[3] == 'D')) {
				return true;
			}
		}
		return false;
	}

	inline bool EqualsInsensitive(std::wstring_view a, std::wstring_view b) noexcept
	{
		if (a.size() != b.size()) {
			return false;
		}
		for (std::size_t i = 0; i < a.size(); ++i) {
			if (std::towlower(a[i]) != std::towlower(b[i])) {
				return false;
			}
		}
		return true;
	}

	inline std::wstring NormalizeSlashes(std::wstring_view a_path)
	{
		std::wstring out(a_path);
		for (auto& ch : out) {
			if (ch == L'/') {
				ch = L'\\';
			}
		}
		return out;
	}

	inline bool TryRewriteGrassPath(LPCWSTR a_input, std::wstring& a_outRewritten, std::wstring& a_outSeasonDir, bool a_allowBareDir = false)
	{
		if (!a_input || !g_cfg || !g_cfg->seasonsEnabled) {
			return false;
		}
		if (g_seasonRefreshFn) {
			const auto now = GetTickCount64();
			const auto last = g_lastSeasonPollMs.load(std::memory_order_relaxed);
			if (now - last >= 150) {
				if (g_lastSeasonPollMs.exchange(now, std::memory_order_acq_rel) == last) {
					g_seasonRefreshFn();
				}
			}
		}
		const int idx = g_activeSeason.load(std::memory_order_acquire);
		if (idx < 0 || idx >= 4) {
			return false;
		}
		const std::wstring& seasonName = g_cfg->seasonFolders[static_cast<std::size_t>(idx)];
		if (seasonName.empty()) {
			return false;
		}

		const std::wstring norm = NormalizeSlashes(a_input);
		constexpr std::wstring_view kMarker = L"\\data\\grass";
		std::size_t matchPos = std::wstring::npos;

		if (norm.size() >= kMarker.size()) {
			for (std::size_t i = 0; i + kMarker.size() <= norm.size(); ++i) {
				if (EqualsInsensitive(std::wstring_view(norm).substr(i, kMarker.size()), kMarker)) {
					const std::size_t after = i + kMarker.size();
					if (after == norm.size() || norm[after] == L'\\') {
						matchPos = i;
					}
				}
			}
		}

		std::wstring prefix;
		std::wstring rest;
		if (matchPos != std::wstring::npos) {
			const std::size_t after = matchPos + kMarker.size();
			prefix = norm.substr(0, after);
			rest = (norm.size() > after + 1) ? norm.substr(after + 1) : std::wstring{};
		} else {
			constexpr std::wstring_view kRelMarker = L"data\\grass";
			if (norm.size() >= kRelMarker.size() &&
				EqualsInsensitive(std::wstring_view(norm).substr(0, kRelMarker.size()), kRelMarker) &&
				(norm.size() == kRelMarker.size() || norm[kRelMarker.size()] == L'\\')) {
				prefix = norm.substr(0, kRelMarker.size());
				rest = (norm.size() > kRelMarker.size() + 1) ? norm.substr(kRelMarker.size() + 1) : std::wstring{};
			} else {
				return false;
			}
		}

		if (rest.empty()) {
			if (!a_allowBareDir) {
				return false;
			}
			a_outSeasonDir = prefix + L"\\" + seasonName;
			a_outRewritten = a_outSeasonDir;
			return true;
		}

		for (const auto& s : g_cfg->seasonFolders) {
			if (!s.empty() && rest.size() >= s.size() &&
				EqualsInsensitive(std::wstring_view(rest).substr(0, s.size()), s) &&
				(rest.size() == s.size() || rest[s.size()] == L'\\')) {
				return false;
			}
		}

		a_outSeasonDir = prefix + L"\\" + seasonName;
		a_outRewritten = a_outSeasonDir + L"\\" + rest;
		return true;
	}

	inline bool RealFileExists(LPCWSTR a_path)
	{
		if (!a_path) {
			return false;
		}
		const DWORD attrs = g_realGetFileAttributesW ? g_realGetFileAttributesW(a_path) : GetFileAttributesW(a_path);
		return attrs != INVALID_FILE_ATTRIBUTES;
	}

	inline void EnsureDirExists(const std::wstring& a_dir)
	{
		if (a_dir.empty() || RealFileExists(a_dir.c_str())) {
			return;
		}
		if (g_realCreateDirectoryW) {
			g_realCreateDirectoryW(a_dir.c_str(), nullptr);
		} else {
			CreateDirectoryW(a_dir.c_str(), nullptr);
		}
	}

	inline HANDLE WINAPI HookedCreateFileW(
		LPCWSTR a_lpFileName, DWORD a_dwDesiredAccess, DWORD a_dwShareMode,
		LPSECURITY_ATTRIBUTES a_lpSecurityAttributes, DWORD a_dwCreationDisposition,
		DWORD a_dwFlagsAndAttributes, HANDLE a_hTemplateFile)
	{
		std::wstring rewritten, seasonDir;
		if (TryRewriteGrassPath(a_lpFileName, rewritten, seasonDir, false)) {
			const bool isWrite = (a_dwDesiredAccess & (GENERIC_WRITE | FILE_WRITE_DATA | FILE_APPEND_DATA)) != 0 ||
			                     a_dwCreationDisposition == CREATE_ALWAYS ||
			                     a_dwCreationDisposition == CREATE_NEW ||
			                     a_dwCreationDisposition == OPEN_ALWAYS ||
			                     a_dwCreationDisposition == TRUNCATE_EXISTING;
			if (isWrite) {
				EnsureDirExists(seasonDir);
				if (g_cfg->logRewrites) {
					REX::INFO("SGC [CreateFileW/W]: {} -> {}"sv, NarrowUtf8(a_lpFileName), NarrowUtf8(rewritten));
				}
				return g_realCreateFileW(rewritten.c_str(), a_dwDesiredAccess, a_dwShareMode, a_lpSecurityAttributes, a_dwCreationDisposition, a_dwFlagsAndAttributes, a_hTemplateFile);
			}
			if (g_cfg->fallbackToRoot && !RealFileExists(rewritten.c_str()) && RealFileExists(a_lpFileName)) {
				if (g_cfg->logRewrites) {
					REX::INFO("SGC [CreateFileW/R fallback]: {}"sv, NarrowUtf8(a_lpFileName));
				}
				return g_realCreateFileW(a_lpFileName, a_dwDesiredAccess, a_dwShareMode, a_lpSecurityAttributes, a_dwCreationDisposition, a_dwFlagsAndAttributes, a_hTemplateFile);
			}
			if (g_cfg->logRewrites) {
				REX::INFO("SGC [CreateFileW/R]: {} -> {}"sv, NarrowUtf8(a_lpFileName), NarrowUtf8(rewritten));
			}
			return g_realCreateFileW(rewritten.c_str(), a_dwDesiredAccess, a_dwShareMode, a_lpSecurityAttributes, a_dwCreationDisposition, a_dwFlagsAndAttributes, a_hTemplateFile);
		}
		if (g_cfg->logRewrites && FastContainsGrassW(a_lpFileName)) {
			REX::INFO("SGC [CreateFileW/MISS]: {}"sv, NarrowUtf8(a_lpFileName));
		}
		return g_realCreateFileW(a_lpFileName, a_dwDesiredAccess, a_dwShareMode, a_lpSecurityAttributes, a_dwCreationDisposition, a_dwFlagsAndAttributes, a_hTemplateFile);
	}

	inline HANDLE WINAPI HookedCreateFileA(
		LPCSTR a_lpFileName, DWORD a_dwDesiredAccess, DWORD a_dwShareMode,
		LPSECURITY_ATTRIBUTES a_lpSecurityAttributes, DWORD a_dwCreationDisposition,
		DWORD a_dwFlagsAndAttributes, HANDLE a_hTemplateFile)
	{
		if (FastContainsGrassA(a_lpFileName)) {
			const std::wstring wide = WidenAcp(a_lpFileName);
			std::wstring rewritten, seasonDir;
			if (TryRewriteGrassPath(wide.c_str(), rewritten, seasonDir, false)) {
				const bool isWrite = (a_dwDesiredAccess & (GENERIC_WRITE | FILE_WRITE_DATA | FILE_APPEND_DATA)) != 0 ||
				                     a_dwCreationDisposition == CREATE_ALWAYS ||
				                     a_dwCreationDisposition == CREATE_NEW ||
				                     a_dwCreationDisposition == OPEN_ALWAYS ||
				                     a_dwCreationDisposition == TRUNCATE_EXISTING;
				if (isWrite) {
					EnsureDirExists(seasonDir);
					if (g_cfg->logRewrites) {
						REX::INFO("SGC [CreateFileA/W]: {} -> {}"sv, a_lpFileName, NarrowUtf8(rewritten));
					}
					return (g_realCreateFileW ? g_realCreateFileW : &CreateFileW)(rewritten.c_str(), a_dwDesiredAccess, a_dwShareMode, a_lpSecurityAttributes, a_dwCreationDisposition, a_dwFlagsAndAttributes, a_hTemplateFile);
				}
				if (g_cfg->fallbackToRoot && !RealFileExists(rewritten.c_str()) && RealFileExists(wide.c_str())) {
					if (g_cfg->logRewrites) {
						REX::INFO("SGC [CreateFileA/R fallback]: {}"sv, a_lpFileName);
					}
					return g_realCreateFileA(a_lpFileName, a_dwDesiredAccess, a_dwShareMode, a_lpSecurityAttributes, a_dwCreationDisposition, a_dwFlagsAndAttributes, a_hTemplateFile);
				}
				if (g_cfg->logRewrites) {
					REX::INFO("SGC [CreateFileA/R]: {} -> {}"sv, a_lpFileName, NarrowUtf8(rewritten));
				}
				return (g_realCreateFileW ? g_realCreateFileW : &CreateFileW)(rewritten.c_str(), a_dwDesiredAccess, a_dwShareMode, a_lpSecurityAttributes, a_dwCreationDisposition, a_dwFlagsAndAttributes, a_hTemplateFile);
			}
			if (g_cfg->logRewrites) {
				REX::INFO("SGC [CreateFileA/MISS]: {}"sv, a_lpFileName);
			}
		}
		return g_realCreateFileA(a_lpFileName, a_dwDesiredAccess, a_dwShareMode, a_lpSecurityAttributes, a_dwCreationDisposition, a_dwFlagsAndAttributes, a_hTemplateFile);
	}

	inline HANDLE WINAPI HookedFindFirstFileW(LPCWSTR a_lpFileName, LPWIN32_FIND_DATAW a_lpFindFileData)
	{
		std::wstring rewritten, seasonDir;
		if (TryRewriteGrassPath(a_lpFileName, rewritten, seasonDir, false) && (RealFileExists(seasonDir.c_str()) || !g_cfg->fallbackToRoot)) {
			return g_realFindFirstFileW(rewritten.c_str(), a_lpFindFileData);
		}
		return g_realFindFirstFileW(a_lpFileName, a_lpFindFileData);
	}

	inline HANDLE WINAPI HookedFindFirstFileA(LPCSTR a_lpFileName, LPWIN32_FIND_DATAA a_lpFindFileData)
	{
		if (FastContainsGrassA(a_lpFileName)) {
			const std::wstring wide = WidenAcp(a_lpFileName);
			std::wstring rewritten, seasonDir;
			if (TryRewriteGrassPath(wide.c_str(), rewritten, seasonDir, false) && (RealFileExists(seasonDir.c_str()) || !g_cfg->fallbackToRoot)) {
				const std::string narrowR = NarrowUtf8(rewritten);
				return g_realFindFirstFileA(narrowR.c_str(), a_lpFindFileData);
			}
		}
		return g_realFindFirstFileA(a_lpFileName, a_lpFindFileData);
	}

	inline HANDLE WINAPI HookedFindFirstFileExW(
		LPCWSTR a_lpFileName, FINDEX_INFO_LEVELS a_fInfoLevelId, LPVOID a_lpFindFileData,
		FINDEX_SEARCH_OPS a_fSearchOp, LPVOID a_lpSearchFilter, DWORD a_dwAdditionalFlags)
	{
		std::wstring rewritten, seasonDir;
		if (TryRewriteGrassPath(a_lpFileName, rewritten, seasonDir, false) && (RealFileExists(seasonDir.c_str()) || !g_cfg->fallbackToRoot)) {
			if (g_cfg->logRewrites) {
				REX::INFO("SGC [FindFirstFileExW]: {} -> {}"sv, NarrowUtf8(a_lpFileName), NarrowUtf8(rewritten));
			}
			return g_realFindFirstFileExW(rewritten.c_str(), a_fInfoLevelId, a_lpFindFileData, a_fSearchOp, a_lpSearchFilter, a_dwAdditionalFlags);
		}
		return g_realFindFirstFileExW(a_lpFileName, a_fInfoLevelId, a_lpFindFileData, a_fSearchOp, a_lpSearchFilter, a_dwAdditionalFlags);
	}

	inline DWORD WINAPI HookedGetFileAttributesW(LPCWSTR a_lpFileName)
	{
		std::wstring rewritten, seasonDir;
		if (TryRewriteGrassPath(a_lpFileName, rewritten, seasonDir, true)) {
			const DWORD res = g_realGetFileAttributesW(rewritten.c_str());
			if (res != INVALID_FILE_ATTRIBUTES) {
				return res;
			}
			if (g_cfg->fallbackToRoot) {
				return g_realGetFileAttributesW(a_lpFileName);
			}
			return res;
		}
		return g_realGetFileAttributesW(a_lpFileName);
	}

	inline DWORD WINAPI HookedGetFileAttributesA(LPCSTR a_lpFileName)
	{
		if (FastContainsGrassA(a_lpFileName)) {
			const std::wstring wide = WidenAcp(a_lpFileName);
			std::wstring rewritten, seasonDir;
			if (TryRewriteGrassPath(wide.c_str(), rewritten, seasonDir, true)) {
				const DWORD res = (g_realGetFileAttributesW ? g_realGetFileAttributesW : &GetFileAttributesW)(rewritten.c_str());
				if (res != INVALID_FILE_ATTRIBUTES) {
					return res;
				}
				if (g_cfg->fallbackToRoot) {
					return g_realGetFileAttributesA(a_lpFileName);
				}
				return res;
			}
		}
		return g_realGetFileAttributesA(a_lpFileName);
	}

	inline BOOL WINAPI HookedGetFileAttributesExW(LPCWSTR a_lpFileName, GET_FILEEX_INFO_LEVELS a_fInfoLevelId, LPVOID a_lpFileInformation)
	{
		std::wstring rewritten, seasonDir;
		if (TryRewriteGrassPath(a_lpFileName, rewritten, seasonDir, true)) {
			if (g_realGetFileAttributesExW(rewritten.c_str(), a_fInfoLevelId, a_lpFileInformation)) {
				return TRUE;
			}
			if (g_cfg->fallbackToRoot) {
				return g_realGetFileAttributesExW(a_lpFileName, a_fInfoLevelId, a_lpFileInformation);
			}
			return FALSE;
		}
		return g_realGetFileAttributesExW(a_lpFileName, a_fInfoLevelId, a_lpFileInformation);
	}

	inline BOOL WINAPI HookedGetFileAttributesExA(LPCSTR a_lpFileName, GET_FILEEX_INFO_LEVELS a_fInfoLevelId, LPVOID a_lpFileInformation)
	{
		if (FastContainsGrassA(a_lpFileName)) {
			const std::wstring wide = WidenAcp(a_lpFileName);
			std::wstring rewritten, seasonDir;
			if (TryRewriteGrassPath(wide.c_str(), rewritten, seasonDir, true)) {
				if ((g_realGetFileAttributesExW ? g_realGetFileAttributesExW : &GetFileAttributesExW)(rewritten.c_str(), a_fInfoLevelId, a_lpFileInformation)) {
					return TRUE;
				}
				if (g_cfg->fallbackToRoot) {
					return g_realGetFileAttributesExA(a_lpFileName, a_fInfoLevelId, a_lpFileInformation);
				}
				return FALSE;
			}
		}
		return g_realGetFileAttributesExA(a_lpFileName, a_fInfoLevelId, a_lpFileInformation);
	}

	inline BOOL WINAPI HookedCreateDirectoryW(LPCWSTR a_lpPathName, LPSECURITY_ATTRIBUTES a_lpSecurityAttributes)
	{
		std::wstring rewritten, seasonDir;
		if (TryRewriteGrassPath(a_lpPathName, rewritten, seasonDir, true)) {
			g_realCreateDirectoryW(a_lpPathName, a_lpSecurityAttributes);
			return g_realCreateDirectoryW(rewritten.c_str(), a_lpSecurityAttributes);
		}
		return g_realCreateDirectoryW(a_lpPathName, a_lpSecurityAttributes);
	}

	inline BOOL WINAPI HookedCreateDirectoryA(LPCSTR a_lpPathName, LPSECURITY_ATTRIBUTES a_lpSecurityAttributes)
	{
		if (FastContainsGrassA(a_lpPathName)) {
			const std::wstring wide = WidenAcp(a_lpPathName);
			std::wstring rewritten, seasonDir;
			if (TryRewriteGrassPath(wide.c_str(), rewritten, seasonDir, true)) {
				g_realCreateDirectoryA(a_lpPathName, a_lpSecurityAttributes);
				return (g_realCreateDirectoryW ? g_realCreateDirectoryW : &CreateDirectoryW)(rewritten.c_str(), a_lpSecurityAttributes);
			}
		}
		return g_realCreateDirectoryA(a_lpPathName, a_lpSecurityAttributes);
	}

	inline BOOL WINAPI HookedDeleteFileW(LPCWSTR a_lpFileName)
	{
		std::wstring rewritten, seasonDir;
		if (TryRewriteGrassPath(a_lpFileName, rewritten, seasonDir, false)) {
			return g_realDeleteFileW(rewritten.c_str());
		}
		return g_realDeleteFileW(a_lpFileName);
	}

	inline BOOL WINAPI HookedDeleteFileA(LPCSTR a_lpFileName)
	{
		if (FastContainsGrassA(a_lpFileName)) {
			const std::wstring wide = WidenAcp(a_lpFileName);
			std::wstring rewritten, seasonDir;
			if (TryRewriteGrassPath(wide.c_str(), rewritten, seasonDir, false)) {
				return (g_realDeleteFileW ? g_realDeleteFileW : &DeleteFileW)(rewritten.c_str());
			}
		}
		return g_realDeleteFileA(a_lpFileName);
	}

	inline BOOL WINAPI HookedMoveFileExW(LPCWSTR a_lpExistingFileName, LPCWSTR a_lpNewFileName, DWORD a_dwFlags)
	{
		std::wstring srcR, srcDir, dstR, dstDir;
		const bool hasSrc = TryRewriteGrassPath(a_lpExistingFileName, srcR, srcDir, false);
		const bool hasDst = TryRewriteGrassPath(a_lpNewFileName, dstR, dstDir, false);
		if (hasDst) {
			EnsureDirExists(dstDir);
		}
		return g_realMoveFileExW(hasSrc ? srcR.c_str() : a_lpExistingFileName, hasDst ? dstR.c_str() : a_lpNewFileName, a_dwFlags);
	}

	inline BOOL WINAPI HookedCopyFileW(LPCWSTR a_lpExistingFileName, LPCWSTR a_lpNewFileName, BOOL a_bFailIfExists)
	{
		std::wstring srcR, srcDir, dstR, dstDir;
		const bool hasSrc = TryRewriteGrassPath(a_lpExistingFileName, srcR, srcDir, false);
		const bool hasDst = TryRewriteGrassPath(a_lpNewFileName, dstR, dstDir, false);
		if (hasDst) {
			EnsureDirExists(dstDir);
		}
		return g_realCopyFileW(hasSrc ? srcR.c_str() : a_lpExistingFileName, hasDst ? dstR.c_str() : a_lpNewFileName, a_bFailIfExists);
	}

	inline std::FILE* __cdecl HookedWfopen(const wchar_t* a_filename, const wchar_t* a_mode)
	{
		std::wstring rewritten, seasonDir;
		if (TryRewriteGrassPath(a_filename, rewritten, seasonDir, false)) {
			const bool isWrite = a_mode && (std::wcschr(a_mode, L'w') || std::wcschr(a_mode, L'a') || std::wcschr(a_mode, L'+'));
			if (isWrite) {
				EnsureDirExists(seasonDir);
				return g_realWfopen(rewritten.c_str(), a_mode);
			}
			if (g_cfg->fallbackToRoot && !RealFileExists(rewritten.c_str()) && RealFileExists(a_filename)) {
				if (g_cfg->logRewrites) {
					REX::INFO("SGC [_wfopen/R fallback]: {}"sv, NarrowUtf8(a_filename));
				}
				return g_realWfopen(a_filename, a_mode);
			}
			if (g_cfg->logRewrites) {
				REX::INFO("SGC [_wfopen/R]: {} -> {}"sv, NarrowUtf8(a_filename), NarrowUtf8(rewritten));
			}
			return g_realWfopen(rewritten.c_str(), a_mode);
		}
		if (g_cfg->logRewrites && FastContainsGrassW(a_filename)) {
			REX::INFO("SGC [_wfopen/MISS]: {}"sv, NarrowUtf8(a_filename));
		}
		return g_realWfopen(a_filename, a_mode);
	}

	inline std::FILE* __cdecl HookedFopen(const char* a_filename, const char* a_mode)
	{
		if (FastContainsGrassA(a_filename)) {
			const std::wstring wide = WidenAcp(a_filename);
			std::wstring rewritten, seasonDir;
			if (TryRewriteGrassPath(wide.c_str(), rewritten, seasonDir, false)) {
				const bool isWrite = a_mode && (std::strchr(a_mode, 'w') || std::strchr(a_mode, 'a') || std::strchr(a_mode, '+'));
				const std::string narrowR = NarrowUtf8(rewritten);
				if (isWrite) {
					EnsureDirExists(seasonDir);
					return g_realFopen(narrowR.c_str(), a_mode);
				}
				if (g_cfg->fallbackToRoot && !RealFileExists(rewritten.c_str()) && RealFileExists(wide.c_str())) {
					if (g_cfg->logRewrites) {
						REX::INFO("SGC [fopen/R fallback]: {}"sv, a_filename);
					}
					return g_realFopen(a_filename, a_mode);
				}
				if (g_cfg->logRewrites) {
					REX::INFO("SGC [fopen/R]: {} -> {}"sv, a_filename, narrowR);
				}
				return g_realFopen(narrowR.c_str(), a_mode);
			}
			if (g_cfg->logRewrites) {
				REX::INFO("SGC [fopen/MISS]: {}"sv, a_filename);
			}
		}
		return g_realFopen(a_filename, a_mode);
	}

	struct HookSpec
	{
		const char* name;
		void*       replacement;
		void**      outOriginal;
	};

	inline bool PatchSlot(void** a_slot, void* a_replacement, void** a_outOriginal) noexcept
	{
		DWORD oldProtect = 0;
		if (!VirtualProtect(a_slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
			return false;
		}
		if (a_outOriginal && !*a_outOriginal) {
			*a_outOriginal = *a_slot;
		}
		*a_slot = a_replacement;
		VirtualProtect(a_slot, sizeof(void*), oldProtect, &oldProtect);
		return true;
	}

	inline std::size_t PatchModuleIAT(HMODULE a_mod, const char* a_targetDll, const HookSpec* a_specs, std::size_t a_count) noexcept
	{
		if (!a_mod) {
			return 0;
		}
		const auto base = reinterpret_cast<std::uintptr_t>(a_mod);
		const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
		if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
			return 0;
		}
		const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
		if (nt->Signature != IMAGE_NT_SIGNATURE) {
			return 0;
		}
		const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
		if (!dir.VirtualAddress || !dir.Size) {
			return 0;
		}
		std::size_t patched = 0;
		const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
		for (; desc->Name; ++desc) {
			const char* dllName = reinterpret_cast<const char*>(base + desc->Name);
			if (!dllName || _stricmp(dllName, a_targetDll) != 0) {
				continue;
			}
			const auto* orig = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
			auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);
			for (; orig->u1.AddressOfData; ++orig, ++thunk) {
				if (IMAGE_SNAP_BY_ORDINAL(orig->u1.Ordinal)) {
					continue;
				}
				const auto* ibn = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + orig->u1.AddressOfData);
				const char* fn = reinterpret_cast<const char*>(ibn->Name);
				for (std::size_t i = 0; i < a_count; ++i) {
					if (std::strcmp(fn, a_specs[i].name) == 0) {
						if (PatchSlot(reinterpret_cast<void**>(&thunk->u1.Function), a_specs[i].replacement, a_specs[i].outOriginal)) {
							++patched;
						}
						break;
					}
				}
			}
		}
		return patched;
	}

	inline void Install(Config* a_cfg)
	{
		g_cfg = a_cfg;
		if (!g_cfg || !g_cfg->seasonsEnabled) {
			REX::INFO("SGC [Seasons]: disabled (flat Data\\Grass layout)"sv);
			return;
		}
		if (g_cfg->forceSeason >= 0 && g_cfg->forceSeason < 4) {
			g_activeSeason.store(g_cfg->forceSeason, std::memory_order_release);
		}
		if (g_exePatched.load(std::memory_order_acquire)) {
			return;
		}
		if (!g_realGetFileAttributesW) g_realGetFileAttributesW = &GetFileAttributesW;
		if (!g_realCreateDirectoryW) g_realCreateDirectoryW = &CreateDirectoryW;

		const std::array<HookSpec, 13> specs = { {
			{ "CreateFileW",          reinterpret_cast<void*>(&HookedCreateFileW),          reinterpret_cast<void**>(&g_realCreateFileW) },
			{ "CreateFileA",          reinterpret_cast<void*>(&HookedCreateFileA),          reinterpret_cast<void**>(&g_realCreateFileA) },
			{ "FindFirstFileW",       reinterpret_cast<void*>(&HookedFindFirstFileW),       reinterpret_cast<void**>(&g_realFindFirstFileW) },
			{ "FindFirstFileA",       reinterpret_cast<void*>(&HookedFindFirstFileA),       reinterpret_cast<void**>(&g_realFindFirstFileA) },
			{ "FindFirstFileExW",     reinterpret_cast<void*>(&HookedFindFirstFileExW),     reinterpret_cast<void**>(&g_realFindFirstFileExW) },
			{ "GetFileAttributesW",   reinterpret_cast<void*>(&HookedGetFileAttributesW),   reinterpret_cast<void**>(&g_realGetFileAttributesW) },
			{ "GetFileAttributesA",   reinterpret_cast<void*>(&HookedGetFileAttributesA),   reinterpret_cast<void**>(&g_realGetFileAttributesA) },
			{ "GetFileAttributesExW", reinterpret_cast<void*>(&HookedGetFileAttributesExW), reinterpret_cast<void**>(&g_realGetFileAttributesExW) },
			{ "GetFileAttributesExA", reinterpret_cast<void*>(&HookedGetFileAttributesExA), reinterpret_cast<void**>(&g_realGetFileAttributesExA) },
			{ "CreateDirectoryW",     reinterpret_cast<void*>(&HookedCreateDirectoryW),     reinterpret_cast<void**>(&g_realCreateDirectoryW) },
			{ "CreateDirectoryA",     reinterpret_cast<void*>(&HookedCreateDirectoryA),     reinterpret_cast<void**>(&g_realCreateDirectoryA) },
			{ "DeleteFileW",          reinterpret_cast<void*>(&HookedDeleteFileW),          reinterpret_cast<void**>(&g_realDeleteFileW) },
			{ "DeleteFileA",          reinterpret_cast<void*>(&HookedDeleteFileA),          reinterpret_cast<void**>(&g_realDeleteFileA) },
		} };

		const std::size_t n = PatchModuleIAT(GetModuleHandleW(nullptr), "KERNEL32.dll", specs.data(), specs.size());
		if (n > 0) {
			g_exePatched.store(true, std::memory_order_release);
			REX::INFO("SGC [Seasons]: patched {} KERNEL32.dll IAT slots in Fallout4.exe"sv, n);
		} else {
			REX::WARN("SGC [Seasons]: patched 0 KERNEL32.dll IAT slots in Fallout4.exe"sv);
		}

		// Optional interop: also route GrassCache-Breaker.dll when loaded for Strict Cache distant LOD
		if (HMODULE breaker = GetModuleHandleW(L"GrassCache-Breaker.dll")) {
			if (!g_breakerPatched.load(std::memory_order_acquire)) {
				const std::array<HookSpec, 12> bSpecs = { {
					{ "CreateFileW",          reinterpret_cast<void*>(&HookedCreateFileW),          reinterpret_cast<void**>(&g_realCreateFileW) },
					{ "CreateFileA",          reinterpret_cast<void*>(&HookedCreateFileA),          reinterpret_cast<void**>(&g_realCreateFileA) },
					{ "FindFirstFileW",       reinterpret_cast<void*>(&HookedFindFirstFileW),       reinterpret_cast<void**>(&g_realFindFirstFileW) },
					{ "FindFirstFileA",       reinterpret_cast<void*>(&HookedFindFirstFileA),       reinterpret_cast<void**>(&g_realFindFirstFileA) },
					{ "FindFirstFileExW",     reinterpret_cast<void*>(&HookedFindFirstFileExW),     reinterpret_cast<void**>(&g_realFindFirstFileExW) },
					{ "GetFileAttributesW",   reinterpret_cast<void*>(&HookedGetFileAttributesW),   reinterpret_cast<void**>(&g_realGetFileAttributesW) },
					{ "GetFileAttributesA",   reinterpret_cast<void*>(&HookedGetFileAttributesA),   reinterpret_cast<void**>(&g_realGetFileAttributesA) },
					{ "GetFileAttributesExW", reinterpret_cast<void*>(&HookedGetFileAttributesExW), reinterpret_cast<void**>(&g_realGetFileAttributesExW) },
					{ "CreateDirectoryW",     reinterpret_cast<void*>(&HookedCreateDirectoryW),     reinterpret_cast<void**>(&g_realCreateDirectoryW) },
					{ "DeleteFileW",          reinterpret_cast<void*>(&HookedDeleteFileW),          reinterpret_cast<void**>(&g_realDeleteFileW) },
					{ "MoveFileExW",          reinterpret_cast<void*>(&HookedMoveFileExW),          reinterpret_cast<void**>(&g_realMoveFileExW) },
					{ "CopyFileW",            reinterpret_cast<void*>(&HookedCopyFileW),            reinterpret_cast<void**>(&g_realCopyFileW) },
				} };
				const std::size_t bn = PatchModuleIAT(breaker, "KERNEL32.dll", bSpecs.data(), bSpecs.size());
				if (bn > 0) {
					g_breakerPatched.store(true, std::memory_order_release);
					REX::INFO("SGC [Seasons]: patched {} KERNEL32.dll IAT slots in GrassCache-Breaker.dll"sv, bn);
				}
			}
			if (!g_breakerCrtPatched.load(std::memory_order_acquire)) {
				const std::array<HookSpec, 2> crtSpecs = { {
					{ "_wfopen", reinterpret_cast<void*>(&HookedWfopen), reinterpret_cast<void**>(&g_realWfopen) },
					{ "fopen",   reinterpret_cast<void*>(&HookedFopen),  reinterpret_cast<void**>(&g_realFopen) },
				} };
				std::size_t cn = 0;
				cn += PatchModuleIAT(breaker, "msvcrt.dll", crtSpecs.data(), crtSpecs.size());
				cn += PatchModuleIAT(breaker, "ucrtbase.dll", crtSpecs.data(), crtSpecs.size());
				cn += PatchModuleIAT(breaker, "api-ms-win-crt-stdio-l1-1-0.dll", crtSpecs.data(), crtSpecs.size());
				if (cn > 0) {
					g_breakerCrtPatched.store(true, std::memory_order_release);
					REX::INFO("SGC [Seasons]: patched {} CRT stdio IAT slots in GrassCache-Breaker.dll"sv, cn);
				}
			}
		}
	}

	inline std::string GetActiveSeasonName()
	{
		if (!g_cfg || !g_cfg->seasonsEnabled) {
			return "Flat";
		}
		const int idx = g_activeSeason.load(std::memory_order_acquire);
		if (idx < 0 || idx >= 4) {
			return "Unknown";
		}
		return NarrowUtf8(g_cfg->seasonFolders[static_cast<std::size_t>(idx)]);
	}
}
