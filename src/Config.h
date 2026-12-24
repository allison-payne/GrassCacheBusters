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
		int         distantPassBind = 0;    // 0=first RO rt0=10 after RW (#44), else Nth rt0=10 bind
		bool        workshopExclusion = true;
		float       workshopClearMargin = 12.0f;
		bool        reactiveBend = true;
		float       bendRadius = 132.0f;
		float       bendStrength = 62.0f;
		float       bendFlatten = 30.0f;
		float       windStrength = 3.0f;
		float       hdrBrightness = 1.0f;
		float       grassDensity = 1.0f;
		float       midFarBrightness = 1.15f;
		float       fogBlend = 0.82f;
		float       pipboyLight = 0.38f;

		static std::filesystem::path GetIniPath()
		{
			return std::filesystem::path("Data/F4SE/Plugins/SeasonGrassCache.ini");
		}

		static std::filesystem::path GetMcmSettingsPath()
		{
			return std::filesystem::path("Data/MCM/Settings/SeasonGrassCache.ini");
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

		std::filesystem::file_time_type lastIniWrite_{};
		std::filesystem::file_time_type lastMcmWrite_{};

		void ApplyRuntimeOverlay(const std::filesystem::path& a_file, bool a_mcmPrefixed = false)
		{
			std::error_code ec;
			if (!std::filesystem::exists(a_file, ec)) {
				return;
			}
			const std::wstring path = a_file.wstring();
			if (a_mcmPrefixed) {
				distantEnabled = ReadBool(L"DistantGrass", L"bEnabled", distantEnabled, path);
				distantRenderEnabled = ReadBool(L"DistantGrass", L"bRenderEnabled", distantRenderEnabled, path);
				distantNearFadeStart = static_cast<float>(ReadDouble(L"DistantGrass", L"iNearFadeStart", distantNearFadeStart, path));
				distantNearFadeEnd = static_cast<float>(ReadDouble(L"DistantGrass", L"iNearFadeEnd", distantNearFadeEnd, path));
				distantFadeStart = static_cast<float>(ReadDouble(L"DistantGrass", L"iFadeStart", distantFadeStart, path));
				distantMaxDist = static_cast<float>(ReadDouble(L"DistantGrass", L"iMaxDistance", distantMaxDist, path));
				distantMaxInstances = static_cast<std::size_t>(ReadUInt(L"DistantGrass", L"iMaxInstances", static_cast<std::uint32_t>(distantMaxInstances), path));
				distantDebugBands = ReadInt(L"DistantGrass", L"iDebugBands", distantDebugBands, path);
				distantPassBind = ReadInt(L"DistantGrass", L"iPassBind", distantPassBind, path);
				workshopExclusion = ReadBool(L"DistantGrass", L"bWorkshopExclusion", workshopExclusion, path);
				workshopClearMargin = static_cast<float>(ReadDouble(L"DistantGrass", L"fWorkshopClearMargin", workshopClearMargin, path));
				reactiveBend = ReadBool(L"DistantGrass", L"bReactiveBend", reactiveBend, path);
				bendRadius = static_cast<float>(ReadDouble(L"DistantGrass", L"fBendRadius", bendRadius, path));
				bendStrength = static_cast<float>(ReadDouble(L"DistantGrass", L"fBendStrength", bendStrength, path));
				bendFlatten = static_cast<float>(ReadDouble(L"DistantGrass", L"fBendFlatten", bendFlatten, path));
				windStrength = static_cast<float>(ReadDouble(L"DistantGrass", L"fWindStrength", windStrength, path));
				hdrBrightness = static_cast<float>(ReadDouble(L"DistantGrass", L"fHdrBrightness", hdrBrightness, path));
				grassDensity = static_cast<float>(ReadDouble(L"DistantGrass", L"fGrassDensity", grassDensity, path));
				midFarBrightness = static_cast<float>(ReadDouble(L"DistantGrass", L"fMidFarBrightness", midFarBrightness, path));
				fogBlend = static_cast<float>(ReadDouble(L"DistantGrass", L"fFogBlend", fogBlend, path));
				pipboyLight = static_cast<float>(ReadDouble(L"DistantGrass", L"fPipboyLight", pipboyLight, path));
				logRewrites = ReadBool(L"Seasons", L"bLogRewrites", logRewrites, path);
				const bool forceOn = ReadBool(L"Seasons", L"bForceSeasonEnabled", forceSeason >= 0, path);
				if (forceOn) {
					forceSeason = ReadInt(L"Seasons", L"iForceSeason", forceSeason >= 0 ? forceSeason : 3, path);
				} else {
					forceSeason = -1;
				}
				return;
			}
			distantEnabled = ReadBool(L"DistantGrass", L"Enabled", distantEnabled, path);
			distantRenderEnabled = ReadBool(L"DistantGrass", L"RenderEnabled", distantRenderEnabled, path);
			distantInnerRadius = ReadInt(L"DistantGrass", L"InnerRadius", distantInnerRadius, path);
			distantOuterRadius = ReadInt(L"DistantGrass", L"OuterRadius", distantOuterRadius, path);
			distantNearFadeStart = static_cast<float>(ReadDouble(L"DistantGrass", L"NearFadeStart", distantNearFadeStart, path));
			distantNearFadeEnd = static_cast<float>(ReadDouble(L"DistantGrass", L"NearFadeEnd", distantNearFadeEnd, path));
			distantFadeStart = static_cast<float>(ReadDouble(L"DistantGrass", L"FadeStart", distantFadeStart, path));
			distantMaxDist = static_cast<float>(ReadDouble(L"DistantGrass", L"MaxDistance", distantMaxDist, path));
			distantMaxActiveCells = static_cast<std::size_t>(ReadUInt(L"DistantGrass", L"MaxActiveCells", static_cast<std::uint32_t>(distantMaxActiveCells), path));
			distantMaxInstances = static_cast<std::size_t>(ReadUInt(L"DistantGrass", L"MaxInstances", static_cast<std::uint32_t>(distantMaxInstances), path));
			distantDepthTargetIdx = ReadInt(L"DistantGrass", L"DepthTargetIndex", distantDepthTargetIdx, path);
			distantDebugBands = ReadInt(L"DistantGrass", L"DebugBands", distantDebugBands, path);
			distantPassBind = ReadInt(L"DistantGrass", L"PassBind", distantPassBind, path);
			workshopExclusion = ReadBool(L"DistantGrass", L"WorkshopExclusion", workshopExclusion, path);
			workshopClearMargin = static_cast<float>(ReadDouble(L"DistantGrass", L"WorkshopClearMargin", workshopClearMargin, path));
			reactiveBend = ReadBool(L"DistantGrass", L"ReactiveBend", reactiveBend, path);
			bendRadius = static_cast<float>(ReadDouble(L"DistantGrass", L"BendRadius", bendRadius, path));
			bendStrength = static_cast<float>(ReadDouble(L"DistantGrass", L"BendStrength", bendStrength, path));
			bendFlatten = static_cast<float>(ReadDouble(L"DistantGrass", L"BendFlatten", bendFlatten, path));
			windStrength = static_cast<float>(ReadDouble(L"DistantGrass", L"WindStrength", windStrength, path));
			hdrBrightness = static_cast<float>(ReadDouble(L"DistantGrass", L"HdrBrightness", hdrBrightness, path));
			grassDensity = static_cast<float>(ReadDouble(L"DistantGrass", L"GrassDensity", grassDensity, path));
			midFarBrightness = static_cast<float>(ReadDouble(L"DistantGrass", L"MidFarBrightness", midFarBrightness, path));
			fogBlend = static_cast<float>(ReadDouble(L"DistantGrass", L"FogBlend", fogBlend, path));
			pipboyLight = static_cast<float>(ReadDouble(L"DistantGrass", L"PipboyLight", pipboyLight, path));
			logRewrites = ReadBool(L"Seasons", L"LogRewrites", logRewrites, path);
			const bool forceOn = ReadBool(L"Seasons", L"ForceSeasonEnabled", forceSeason >= 0, path);
			if (forceOn) {
				forceSeason = ReadInt(L"Seasons", L"ForceSeason", forceSeason >= 0 ? forceSeason : 3, path);
			} else {
				forceSeason = -1;
			}
		}

		// Returns true if either SeasonGrassCache.ini or MCM settings changed and was hot-reloaded.
		bool ReloadIfChanged()
		{
			std::error_code ec;
			bool changed = false;
			const auto iniPath = GetIniPath();
			const auto mcmPath = GetMcmSettingsPath();
			if (std::filesystem::exists(iniPath, ec)) {
				const auto t = std::filesystem::last_write_time(iniPath, ec);
				if (!ec && t != lastIniWrite_) {
					lastIniWrite_ = t;
					changed = true;
				}
			}
			if (std::filesystem::exists(mcmPath, ec)) {
				const auto t = std::filesystem::last_write_time(mcmPath, ec);
				if (!ec && t != lastMcmWrite_) {
					lastMcmWrite_ = t;
					changed = true;
				}
			}
			if (!changed) {
				return false;
			}
			ApplyRuntimeOverlay(iniPath, false);
			ApplyRuntimeOverlay(mcmPath, true);
			return true;
		}

		void Load()
		{
			std::error_code ec;
			const std::wstring path = GetIniPath().wstring();
			if (std::filesystem::exists(GetIniPath(), ec)) {
				lastIniWrite_ = std::filesystem::last_write_time(GetIniPath(), ec);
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

				ApplyRuntimeOverlay(GetIniPath(), false);
			}
			if (std::filesystem::exists(GetMcmSettingsPath(), ec)) {
				lastMcmWrite_ = std::filesystem::last_write_time(GetMcmSettingsPath(), ec);
				ApplyRuntimeOverlay(GetMcmSettingsPath(), true);
			}

			// NGIO-style marker file overrides Enabled=0 when launched from MO2 plugin
			if (std::filesystem::exists(GetRunMarkerPath())) {
				precacheEnabled = true;
			}
		}
	};
}
