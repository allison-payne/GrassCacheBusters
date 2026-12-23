#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

namespace SGC
{
	// Exit code signaling the MO2 plugin wrapper to cleanly relaunch FO4 (memory recycle).
	inline constexpr UINT kRecycleExitCode = 0x42;

	struct Config
	{
		// [Seasons]
		bool                        seasonsEnabled = true;
		bool                        fallbackToRoot = true;
		bool                        logRewrites = false;
		int                         forceSeason = -1;  // -1 = follow global, 0..3 = force
		std::string                 seasonPlugin = "Seasons.esm";
		std::uint32_t               seasonGlobalFormID = 0x002B1E3D;
		std::array<std::wstring, 4> seasonFolders = {
			L"Winter",
			L"Spring",
			L"Summer",
			L"Autumn",
		};

		// [Precache]
		bool          precacheEnabled = false;
		bool          writeGrassINI = true;
		std::string   manifestPath;
		std::string   statePath;
		std::string   progressPath;
		std::string   worldspacesCsv = "Commonwealth,NukaWorld,DLC03FarHarbor,DiamondCity";
		int           step = 5;
		std::uint32_t dwellMs = 6000;
		double        maxMemoryGB = 18.0;
		std::uint32_t maxStopsPerSession = 40;

		// [DistantGrass]
		bool        distantEnabled = true;
		bool        distantRenderEnabled = false;  // v2.0 standalone D3D11 pass (opt-in while testing)
		int         distantInnerRadius = -1;       // -1 = load full 0..outer grid and crossfade by distance (no cell-edge holes!)
		int         distantOuterRadius = 4;
		float       distantNearFadeStart = 3500.0f;
		float       distantNearFadeEnd = 6500.0f;
		float       distantFadeStart = 12000.0f;
		float       distantMaxDist = 18432.0f;
		std::size_t distantMaxActiveCells = 81;
		std::size_t distantMaxInstances = 250000;
		int         distantDepthTargetIdx = 0;
		int         distantDebugBands = 0;  // 0=off, 1=RGB distance bands, 2=DST depth heatmap
		bool        workshopExclusion = true;
		float       workshopClearMargin = 12.0f;

		static std::filesystem::path GetIniPath()
		{
			return std::filesystem::path("Data/F4SE/Plugins/SeasonGrassCache.ini");
		}

		static std::filesystem::path GetRunMarkerPath()
		{
			return std::filesystem::path("Data/F4SE/Plugins/SeasonGrassCache.run");
		}

		static std::string ReadString(const wchar_t* a_section, const wchar_t* a_key, const wchar_t* a_default, const std::wstring& a_path)
		{
			wchar_t buf[1024]{};
			const DWORD n = GetPrivateProfileStringW(a_section, a_key, a_default, buf, static_cast<DWORD>(std::size(buf)), a_path.c_str());
			if (n == 0) {
				return {};
			}
			const int bytes = WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(n), nullptr, 0, nullptr, nullptr);
			if (bytes <= 0) {
				return {};
			}
			std::string out(static_cast<std::size_t>(bytes), '\0');
			WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(n), out.data(), bytes, nullptr, nullptr);
			return out;
		}

		static std::wstring ReadWString(const wchar_t* a_section, const wchar_t* a_key, const wchar_t* a_default, const std::wstring& a_path)
		{
			wchar_t buf[256]{};
			const DWORD n = GetPrivateProfileStringW(a_section, a_key, a_default, buf, static_cast<DWORD>(std::size(buf)), a_path.c_str());
			return std::wstring(buf, n);
		}

		static bool ReadBool(const wchar_t* a_section, const wchar_t* a_key, bool a_default, const std::wstring& a_path)
		{
			const auto s = ReadString(a_section, a_key, a_default ? L"1" : L"0", a_path);
			if (s.empty()) {
				return a_default;
			}
			if (s == "1" || _stricmp(s.c_str(), "true") == 0 || _stricmp(s.c_str(), "yes") == 0 || _stricmp(s.c_str(), "on") == 0) {
				return true;
			}
			if (s == "0" || _stricmp(s.c_str(), "false") == 0 || _stricmp(s.c_str(), "no") == 0 || _stricmp(s.c_str(), "off") == 0) {
				return false;
			}
			return a_default;
		}

		static int ReadInt(const wchar_t* a_section, const wchar_t* a_key, int a_default, const std::wstring& a_path)
		{
			const auto s = ReadString(a_section, a_key, L"", a_path);
			if (s.empty()) {
				return a_default;
			}
			try {
				return std::stoi(s, nullptr, 0);
			} catch (...) {
				return a_default;
			}
		}

		static double ReadDouble(const wchar_t* a_section, const wchar_t* a_key, double a_default, const std::wstring& a_path)
		{
			const auto s = ReadString(a_section, a_key, L"", a_path);
			if (s.empty()) {
				return a_default;
			}
			try {
				return std::stod(s);
			} catch (...) {
				return a_default;
			}
		}

		static std::uint32_t ReadUInt(const wchar_t* a_section, const wchar_t* a_key, std::uint32_t a_default, const std::wstring& a_path)
		{
			const auto s = ReadString(a_section, a_key, L"", a_path);
			if (s.empty()) {
				return a_default;
			}
			try {
				return static_cast<std::uint32_t>(std::stoul(s, nullptr, 0));
			} catch (...) {
				return a_default;
			}
		}

		void Load()
		{
			const std::wstring path = GetIniPath().wstring();
			if (std::filesystem::exists(GetIniPath())) {
				seasonsEnabled = ReadBool(L"Seasons", L"Enabled", true, path);
				fallbackToRoot = ReadBool(L"Seasons", L"FallbackToRoot", true, path);
				logRewrites = ReadBool(L"Seasons", L"LogRewrites", false, path);
				forceSeason = ReadInt(L"Seasons", L"ForceSeason", -1, path);
				seasonPlugin = ReadString(L"Seasons", L"Plugin", L"Seasons.esm", path);
				seasonGlobalFormID = ReadUInt(L"Seasons", L"GlobalFormID", 0x002B1E3D, path);
				seasonFolders[0] = ReadWString(L"Seasons", L"Season0", L"Winter", path);
				seasonFolders[1] = ReadWString(L"Seasons", L"Season1", L"Spring", path);
				seasonFolders[2] = ReadWString(L"Seasons", L"Season2", L"Summer", path);
				seasonFolders[3] = ReadWString(L"Seasons", L"Season3", L"Autumn", path);

				precacheEnabled = ReadBool(L"Precache", L"Enabled", false, path);
				writeGrassINI = ReadBool(L"Precache", L"WriteGrassINI", true, path);
				manifestPath = ReadString(L"Precache", L"ManifestPath", L"", path);
				statePath = ReadString(L"Precache", L"StatePath", L"", path);
				progressPath = ReadString(L"Precache", L"ProgressPath", L"", path);
				worldspacesCsv = ReadString(L"Precache", L"Worldspaces", L"Commonwealth,NukaWorld,DLC03FarHarbor,DiamondCity", path);
				step = ReadInt(L"Precache", L"Step", 5, path);
				if (step < 1) {
					step = 1;
				}
				dwellMs = ReadUInt(L"Precache", L"DwellMs", 6000, path);
				maxMemoryGB = ReadDouble(L"Precache", L"MaxMemoryGB", 18.0, path);
				maxStopsPerSession = ReadUInt(L"Precache", L"MaxStopsPerSession", 40, path);

				distantEnabled = ReadBool(L"DistantGrass", L"Enabled", true, path);
				distantRenderEnabled = ReadBool(L"DistantGrass", L"RenderEnabled", false, path);
				distantInnerRadius = ReadInt(L"DistantGrass", L"InnerRadius", -1, path);
				distantOuterRadius = ReadInt(L"DistantGrass", L"OuterRadius", 4, path);
				distantNearFadeStart = static_cast<float>(ReadDouble(L"DistantGrass", L"NearFadeStart", 3500.0, path));
				distantNearFadeEnd = static_cast<float>(ReadDouble(L"DistantGrass", L"NearFadeEnd", 6500.0, path));
				distantFadeStart = static_cast<float>(ReadDouble(L"DistantGrass", L"FadeStart", 12000.0, path));
				distantMaxDist = static_cast<float>(ReadDouble(L"DistantGrass", L"MaxDistance", 18432.0, path));
				distantMaxActiveCells = static_cast<std::size_t>(ReadUInt(L"DistantGrass", L"MaxActiveCells", 81, path));
				distantMaxInstances = static_cast<std::size_t>(ReadUInt(L"DistantGrass", L"MaxInstances", 250000, path));
				distantDepthTargetIdx = ReadInt(L"DistantGrass", L"DepthTargetIndex", 0, path);
				distantDebugBands = ReadInt(L"DistantGrass", L"DebugBands", 0, path);
				workshopExclusion = ReadBool(L"DistantGrass", L"WorkshopExclusion", true, path);
				workshopClearMargin = static_cast<float>(ReadDouble(L"DistantGrass", L"WorkshopClearMargin", 12.0, path));
			}

			// NGIO-style marker file overrides Enabled=0 when launched from MO2 plugin
			if (std::filesystem::exists(GetRunMarkerPath())) {
				precacheEnabled = true;
			}
		}
	};
}
