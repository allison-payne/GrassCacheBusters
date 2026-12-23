#pragma once

#include "Config.h"
#include "SeasonRouter.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <Psapi.h>

namespace SGC::Precache
{
	struct WorldSpec
	{
		std::string editorId;
		int         minX = 0;
		int         maxX = 0;
		int         minY = 0;
		int         maxY = 0;
	};

	struct Stop
	{
		std::string world;
		int         x = 0;
		int         y = 0;
	};

	inline double GetPrivateMemoryGB()
	{
		PROCESS_MEMORY_COUNTERS_EX pmc{};
		if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
			return static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0 * 1024.0);
		}
		return 0.0;
	}

	inline void ApplyGrassINISettings(const Config& a_cfg)
	{
		if (!a_cfg.writeGrassINI || !a_cfg.precacheEnabled) {
			return;
		}
		if (auto* ini = RE::INISettingCollection::GetSingleton()) {
			auto setBool = [&](const char* a_name, bool a_val) {
				if (auto* s = ini->GetSetting(a_name)) {
					const bool prev = s->GetBinary();
					s->SetBinary(a_val);
					REX::INFO("SGC [INI]: {} {} -> {}"sv, a_name, prev ? 1 : 0, a_val ? 1 : 0);
				}
			};
			setBool("bGenerateGrassDataFiles:Grass", a_cfg.precacheEnabled);
			setBool("bAllowCreateGrass:Grass", true);
			setBool("bAllowLoadGrass:Grass", !a_cfg.precacheEnabled);
		}
	}

	inline std::filesystem::path GetProgressPath(const Config& a_cfg)
	{
		if (!a_cfg.progressPath.empty()) {
			return std::filesystem::path(a_cfg.progressPath);
		}
		return std::filesystem::path("S:/Documents/My Games/Fallout4/F4SE/SeasonGrassCache-Progress.json");
	}

	inline void WriteProgressJson(
		const Config&      a_cfg,
		const std::string& a_status,
		const std::string& a_world,
		int                a_x,
		int                a_y,
		std::size_t        a_done,
		std::size_t        a_total,
		std::size_t        a_cachedFiles)
	{
		const auto path = GetProgressPath(a_cfg);
		std::error_code ec;
		if (!path.parent_path().empty()) {
			std::filesystem::create_directories(path.parent_path(), ec);
		}
		const double memGB = GetPrivateMemoryGB();
		const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());

		std::ofstream out(path, std::ios::trunc);
		if (!out.is_open()) {
			return;
		}
		out << "{\n"
			<< "  \"status\": \"" << a_status << "\",\n"
			<< "  \"season\": \"" << SeasonRouter::GetActiveSeasonName() << "\",\n"
			<< "  \"seasonsEnabled\": " << (a_cfg.seasonsEnabled ? "true" : "false") << ",\n"
			<< "  \"worldspace\": \"" << a_world << "\",\n"
			<< "  \"x\": " << a_x << ",\n"
			<< "  \"y\": " << a_y << ",\n"
			<< "  \"done\": " << a_done << ",\n"
			<< "  \"total\": " << a_total << ",\n"
			<< "  \"cachedFiles\": " << a_cachedFiles << ",\n"
			<< "  \"memoryGB\": " << memGB << ",\n"
			<< "  \"updatedAt\": " << now << "\n"
			<< "}\n";
	}

	inline std::size_t CountGrassFiles(const Config& a_cfg)
	{
		std::filesystem::path dir("Data/Grass");
		if (a_cfg.seasonsEnabled) {
			const int idx = SeasonRouter::g_activeSeason.load(std::memory_order_acquire);
			if (idx >= 0 && idx < 4) {
				dir /= a_cfg.seasonFolders[static_cast<std::size_t>(idx)];
			}
		}
		std::error_code ec;
		if (!std::filesystem::exists(dir, ec)) {
			return 0;
		}
		std::size_t count = 0;
		for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
			if (entry.is_regular_file() && _stricmp(entry.path().extension().string().c_str(), ".gid") == 0) {
				++count;
			}
		}
		return count;
	}

	// Zero-dependency state heartbeat for the MO2 plugin UI.
	inline void OnGameDataReady(const Config& a_cfg)
	{
		ApplyGrassINISettings(a_cfg);

		const std::size_t cached = CountGrassFiles(a_cfg);
		if (!a_cfg.precacheEnabled) {
			WriteProgressJson(a_cfg, "idle", "", 0, 0, 0, 0, cached);
			REX::INFO("SGC [Precache]: idle mode (existing .gid count={})"sv, cached);
			return;
		}

		WriteProgressJson(a_cfg, "precache_ready", "", 0, 0, 0, 0, cached);
		REX::INFO("SGC [Precache]: active! season={}, step={}, dwellMs={}, maxMemGB={:.1f}, cached={}"sv,
			SeasonRouter::GetActiveSeasonName(), a_cfg.step, a_cfg.dwellMs, a_cfg.maxMemoryGB, cached);
	}
}
