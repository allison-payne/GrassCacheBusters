#include "Config.h"
#include "DistantGrass.h"
#include "DistantRenderer.h"
#include "PrecacheEngine.h"
#include "SeasonRouter.h"
#include "WorkshopExclusion.h"

#include <mutex>

namespace
{
	SGC::Config    g_cfg;
	std::mutex     g_seasonMutex;
	RE::TESGlobal* g_seasonGlobal = nullptr;

	void RefreshSeasonGlobal(bool a_logAlways = false)
	{
		if (!g_cfg.seasonsEnabled) {
			SGC::SeasonRouter::g_activeSeason.store(-1, std::memory_order_release);
			return;
		}

		std::lock_guard lock(g_seasonMutex);
		if (!g_seasonGlobal) {
			if (auto* dh = RE::TESDataHandler::GetSingleton()) {
				g_seasonGlobal = dh->LookupForm<RE::TESGlobal>(g_cfg.seasonGlobalFormID, g_cfg.seasonPlugin);
				if (g_seasonGlobal) {
					REX::INFO("SGC [Seasons]: resolved {}|0x{:08X} (value={:.1f})"sv,
						g_cfg.seasonPlugin, g_cfg.seasonGlobalFormID, g_seasonGlobal->value);
				} else if (a_logAlways) {
					REX::WARN("SGC [Seasons]: could not resolve {}|0x{:08X}; passthrough enabled"sv,
						g_cfg.seasonPlugin, g_cfg.seasonGlobalFormID);
				}
			}
		}

		if (g_cfg.forceSeason >= 0 && g_cfg.forceSeason < 4) {
			if (g_seasonGlobal && static_cast<int>(g_seasonGlobal->value + 0.5f) != g_cfg.forceSeason) {
				REX::INFO("SGC [Seasons]: ForceSeason {}|0x{:08X} {:.1f} -> {:.1f}"sv,
					g_cfg.seasonPlugin, g_cfg.seasonGlobalFormID, g_seasonGlobal->value, static_cast<float>(g_cfg.forceSeason));
				g_seasonGlobal->value = static_cast<float>(g_cfg.forceSeason);
			}
			const int prev = SGC::SeasonRouter::g_activeSeason.exchange(g_cfg.forceSeason, std::memory_order_acq_rel);
			if (prev != g_cfg.forceSeason || a_logAlways) {
				SGC::DistantGrass::RingManager::GetSingleton().NotifySeasonChanged();
				REX::INFO("SGC [Seasons]: active season (FORCED) -> {} (index={}, prev={})"sv,
					SGC::SeasonRouter::GetActiveSeasonName(), g_cfg.forceSeason, prev);
			}
			return;
		}

		if (!g_seasonGlobal) {
			SGC::SeasonRouter::g_activeSeason.store(-1, std::memory_order_release);
			return;
		}

		const int raw = static_cast<int>(g_seasonGlobal->value + 0.5f);
		if (raw >= 0 && raw < 4) {
			const int prev = SGC::SeasonRouter::g_activeSeason.exchange(raw, std::memory_order_acq_rel);
			if (raw != prev || a_logAlways) {
				SGC::DistantGrass::RingManager::GetSingleton().NotifySeasonChanged();
				REX::INFO("SGC [Seasons]: active season -> {} (index={}, prev={})"sv,
					SGC::SeasonRouter::GetActiveSeasonName(), raw, prev);
			}
		}
	}

	void PollResolvedSeasonGlobal()
	{
		if (g_cfg.ReloadIfChanged()) {
			REX::INFO("SGC [Config]: hot-reloaded INI/MCM settings (render={}, workshop={}, margin={:.1f}, forceSeason={}, debugBands={})"sv,
				g_cfg.distantRenderEnabled, g_cfg.workshopExclusion, g_cfg.workshopClearMargin, g_cfg.forceSeason, g_cfg.distantDebugBands);
			RefreshSeasonGlobal(false);
		}
		if (!g_cfg.seasonsEnabled || !g_seasonGlobal) {
			return;
		}
		if (g_cfg.forceSeason >= 0 && g_cfg.forceSeason < 4) {
			return;
		}
		const int raw = static_cast<int>(g_seasonGlobal->value + 0.5f);
		if (raw >= 0 && raw < 4) {
			const int prev = SGC::SeasonRouter::g_activeSeason.exchange(raw, std::memory_order_acq_rel);
			if (raw != prev) {
				SGC::DistantGrass::RingManager::GetSingleton().NotifySeasonChanged();
				REX::INFO("SGC [Seasons]: active season -> {} (index={}, prev={})"sv,
					SGC::SeasonRouter::GetActiveSeasonName(), raw, prev);
			}
		}
	}

	void ApplyUnifiedGrassINIOverride()
	{
		const bool unified = g_cfg.distantEnabled && g_cfg.distantRenderEnabled &&
			g_cfg.distantNearFadeStart <= 0.0f && g_cfg.distantNearFadeEnd <= 0.0f;
		if (!unified) {
			return;
		}
		if (auto* ini = RE::INISettingCollection::GetSingleton()) {
			if (auto* s1 = ini->GetSetting("bAllowCreateGrass:Grass")) {
				s1->SetBinary(false);
			}
			if (auto* s2 = ini->GetSetting("bDrawShaderGrass:Grass")) {
				s2->SetBinary(false);
			}
			REX::INFO("SGC [Config]: unified mode active (NearFade=0) — disabled vanilla bAllowCreateGrass/bDrawShaderGrass in memory"sv);
		}
	}

	void MessageHandler(F4SE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg) {
			return;
		}
		switch (a_msg->type) {
		case F4SE::MessagingInterface::kGameDataReady:
			RefreshSeasonGlobal(true);
			ApplyUnifiedGrassINIOverride();
			SGC::Precache::OnGameDataReady(g_cfg);
			SGC::DistantGrass::RingManager::GetSingleton().Start(&g_cfg);
			SGC::DistantRenderer::Renderer::GetSingleton().Install(&g_cfg);
			SGC::WorkshopExclusion::Manager::GetSingleton().Install(&g_cfg);
			break;
		case F4SE::MessagingInterface::kPreLoadGame:
			RefreshSeasonGlobal(false);
			break;
		case F4SE::MessagingInterface::kPostLoadGame:
		case F4SE::MessagingInterface::kNewGame:
			g_cfg.Load();
			RefreshSeasonGlobal(true);
			break;
		default:
			break;
		}
	}
}

WIO_PLUGIN_VERSION("SeasonGrassCache", "Allison Payne", 0, 3, 0);

F4SE_PLUGIN_LOAD(const F4SE::LoadInterface* a_f4se)
{
	if (!WIO::Init(a_f4se, "SeasonGrassCache"sv)) {
		return false;
	}

	g_cfg.Load();
	REX::INFO("SeasonGrassCache v0.3.0 loaded (seasons={}, forceSeason={}, precache={}, distant={}[{}..{}], render={})"sv,
		g_cfg.seasonsEnabled, g_cfg.forceSeason, g_cfg.precacheEnabled, g_cfg.distantEnabled, g_cfg.distantInnerRadius, g_cfg.distantOuterRadius, g_cfg.distantRenderEnabled);

	SGC::SeasonRouter::g_seasonRefreshFn = []() {
		PollResolvedSeasonGlobal();
	};
	SGC::SeasonRouter::Install(&g_cfg);

	if (const auto messaging = F4SE::GetMessagingInterface()) {
		messaging->RegisterListener(MessageHandler);
	}

	return true;
}
