#pragma once

#include "Config.h"
#include "SeasonRouter.h"
#include "WorkshopExclusion.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace SGC::DistantGrass
{
	inline constexpr float kCellSize = 4096.0f;
	inline constexpr float kAnchorBlock = 12.0f * kCellSize;  // 49,152 units

	struct GidInstance
	{
		float wx = 0.0f;
		float wy = 0.0f;
		float wz = 0.0f;
		float scale = 1.0f;
		float bias = -0.1488f;
		float rot[9]{};
	};

	struct GidQuadrant
	{
		float                    center[3]{};
		float                    halfExtents[3]{};
		std::vector<GidInstance> instances;
	};

	struct GidEntry
	{
		std::string              nifPath;
		float                    radius = 100.0f;
		std::uint32_t            grassFormID = 0;
		std::uint8_t             flags[3]{};
		std::vector<GidQuadrant> quadrants;
	};

	struct GidCell
	{
		int                      x = 0;
		int                      y = 0;
		int                      seasonIdx = -1;
		std::string              world;
		std::vector<GidEntry>    entries;
		std::size_t              totalInstances = 0;
	};

	// Ready-to-submit GPU instanced transform + smoothstep fade alpha.
	struct DrawInstance
	{
		float mat3x4[12]{};
		float scale = 1.0f;
		float fade = 1.0f;
	};

	struct DrawBatch
	{
		std::string               nifPath;
		std::uint32_t             grassFormID = 0;
		std::vector<DrawInstance> instances;
	};

	inline float HalfToFloat(std::uint16_t h) noexcept
	{
		const std::uint32_t sign = (h & 0x8000u) << 16;
		std::uint32_t exp = (h >> 10) & 0x1Fu;
		std::uint32_t mant = h & 0x03FFu;
		std::uint32_t bits = 0;

		if (exp == 0) {
			if (mant == 0) {
				bits = sign;
			} else {
				exp = 127 - 15 + 1;
				while ((mant & 0x0400u) == 0) {
					mant <<= 1;
					--exp;
				}
				mant &= 0x03FFu;
				bits = sign | (exp << 23) | (mant << 13);
			}
		} else if (exp == 31) {
			bits = sign | 0x7F800000u | (mant << 13);
		} else {
			bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
		}

		float out = 0.0f;
		std::memcpy(&out, &bits, sizeof(out));
		return out;
	}

	inline float ComputeAnchor(float a_coord) noexcept
	{
		return std::trunc(a_coord / kAnchorBlock) * kAnchorBlock;
	}

	inline float ComputeFadeFactor(float a_dist, float a_fadeStart, float a_maxDist) noexcept
	{
		if (a_dist <= a_fadeStart) {
			return 1.0f;
		}
		if (a_dist >= a_maxDist || a_maxDist <= a_fadeStart) {
			return 0.0f;
		}
		const float t = (a_dist - a_fadeStart) / (a_maxDist - a_fadeStart);
		// Smoothstep for natural horizon dissolve
		return 1.0f - (t * t * (3.0f - 2.0f * t));
	}

	inline float ComputeNearFadeFactor(float a_dist, float a_nearStart, float a_nearEnd) noexcept
	{
		if (a_nearEnd <= a_nearStart) {
			return 1.0f;
		}
		if (a_dist <= a_nearStart) {
			return 0.0f;
		}
		if (a_dist >= a_nearEnd) {
			return 1.0f;
		}
		const float t = (a_dist - a_nearStart) / (a_nearEnd - a_nearStart);
		return t * t * (3.0f - 2.0f * t);
	}

	inline bool ReadBytes(const std::vector<std::uint8_t>& a_buf, std::size_t& a_pos, void* a_dst, std::size_t a_n) noexcept
	{
		if (a_pos + a_n > a_buf.size()) {
			return false;
		}
		std::memcpy(a_dst, a_buf.data() + a_pos, a_n);
		a_pos += a_n;
		return true;
	}

	inline bool ParseGidFile(const std::filesystem::path& a_path, GidCell& a_out)
	{
		std::ifstream in(a_path, std::ios::binary | std::ios::ate);
		if (!in.is_open()) {
			return false;
		}
		const auto endPos = in.tellg();
		if (endPos < 4) {
			return false;
		}
		std::vector<std::uint8_t> buf(static_cast<std::size_t>(endPos));
		in.seekg(0, std::ios::beg);
		if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
			return false;
		}

		std::size_t pos = 0;
		std::uint32_t numEntries = 0;
		if (!ReadBytes(buf, pos, &numEntries, 4) || numEntries > 256) {
			return false;
		}

		a_out.entries.clear();
		a_out.entries.reserve(numEntries);
		a_out.totalInstances = 0;

		for (std::uint32_t i = 0; i < numEntries; ++i) {
			std::uint32_t pathLen = 0;
			if (!ReadBytes(buf, pos, &pathLen, 4) || pathLen == 0 || pathLen > 1024 || pos + pathLen > buf.size()) {
				return false;
			}
			GidEntry entry;
			const char* rawStr = reinterpret_cast<const char*>(buf.data() + pos);
			entry.nifPath.assign(rawStr, strnlen(rawStr, pathLen));
			pos += pathLen;

			if (!ReadBytes(buf, pos, &entry.radius, 4) ||
				!ReadBytes(buf, pos, &entry.grassFormID, 4) ||
				!ReadBytes(buf, pos, entry.flags, 3)) {
				return false;
			}

			std::uint32_t numQuads = 0;
			if (!ReadBytes(buf, pos, &numQuads, 4) || numQuads > 64) {
				return false;
			}
			entry.quadrants.reserve(numQuads);

			for (std::uint32_t q = 0; q < numQuads; ++q) {
				GidQuadrant quad;
				std::uint32_t reserved = 0;
				std::uint32_t count = 0;
				std::uint32_t stride = 0;
				if (!ReadBytes(buf, pos, quad.center, sizeof(quad.center)) ||
					!ReadBytes(buf, pos, quad.halfExtents, sizeof(quad.halfExtents)) ||
					!ReadBytes(buf, pos, &reserved, 4) ||
					!ReadBytes(buf, pos, &count, 4) ||
					!ReadBytes(buf, pos, &stride, 4)) {
					return false;
				}
				const std::size_t payloadBytes = static_cast<std::size_t>(count) * static_cast<std::size_t>(stride) * 2;
				if (stride != 16 || pos + payloadBytes > buf.size()) {
					return false;
				}

				const float anchorX = ComputeAnchor(quad.center[0]);
				const float anchorY = ComputeAnchor(quad.center[1]);
				quad.instances.reserve(count);

				for (std::uint32_t k = 0; k < count; ++k) {
					std::uint16_t h[16]{};
					if (!ReadBytes(buf, pos, h, sizeof(h))) {
						return false;
					}
					GidInstance inst;
					inst.wx = HalfToFloat(h[0]) + anchorX;
					inst.wy = HalfToFloat(h[1]) + anchorY;
					inst.wz = HalfToFloat(h[2]);
					inst.scale = HalfToFloat(h[3]);
					inst.rot[0] = HalfToFloat(h[4]);
					inst.rot[1] = HalfToFloat(h[5]);
					inst.rot[2] = HalfToFloat(h[6]);
					inst.rot[7] = HalfToFloat(h[7]);
					inst.rot[3] = HalfToFloat(h[8]);
					inst.rot[4] = HalfToFloat(h[9]);
					inst.rot[5] = HalfToFloat(h[10]);
					inst.rot[8] = HalfToFloat(h[11]);
					inst.rot[6] = HalfToFloat(h[12]);
					inst.bias = HalfToFloat(h[13]);
					quad.instances.push_back(inst);
				}

				a_out.totalInstances += quad.instances.size();
				entry.quadrants.push_back(std::move(quad));
			}
			a_out.entries.push_back(std::move(entry));
		}
		return true;
	}

	inline std::string MakeCellKey(const std::string& a_world, int a_x, int a_y)
	{
		char buf[160]{};
		std::snprintf(buf, sizeof(buf), "%s:%d,%d", a_world.c_str(), a_x, a_y);
		return buf;
	}

	inline std::filesystem::path ResolveGidPath(const Config& a_cfg, int a_seasonIdx, const std::string& a_world, int a_x, int a_y)
	{
		char name[160]{};
		std::snprintf(name, sizeof(name), "%sx%04dy%04d.gid", a_world.c_str(), a_x, a_y);
		std::filesystem::path dir("Data/Grass");
		if (a_cfg.seasonsEnabled && a_seasonIdx >= 0 && a_seasonIdx < 4) {
			dir /= a_cfg.seasonFolders[static_cast<std::size_t>(a_seasonIdx)];
		}
		return dir / name;
	}

	class RingManager
	{
	public:
		static RingManager& GetSingleton()
		{
			static RingManager s;
			return s;
		}

		void Start(Config* a_cfg)
		{
			g_cfg_ = a_cfg;
			if (!g_cfg_ || !g_cfg_->distantEnabled || running_.exchange(true)) {
				return;
			}
			stop_.store(false, std::memory_order_release);
			REX::INFO("SGC [DistantGrass]: ring streamer starting (inner={}, outer={}, fadeStart={:.0f}, maxDist={:.0f}, maxCells={})"sv,
				g_cfg_->distantInnerRadius, g_cfg_->distantOuterRadius, g_cfg_->distantFadeStart, g_cfg_->distantMaxDist, g_cfg_->distantMaxActiveCells);
			std::thread([this]() { WorkerLoop(); }).detach();
		}

		void NotifySeasonChanged()
		{
			seasonDirty_.store(true, std::memory_order_release);
		}

		std::size_t GetActiveCellCount()
		{
			std::lock_guard lock(mutex_);
			return cells_.size();
		}

		std::size_t GetActiveInstanceCount()
		{
			std::lock_guard lock(mutex_);
			return totalInstances_;
		}

		std::size_t GetLastWorkshopCulled() const noexcept
		{
			return lastWorkshopCulled_.load(std::memory_order_relaxed);
		}

		// Builds a distance-culled, per-NIF batched snapshot ready for instanced rendering.
		// Smoothly crossfades in across [a_nearStart, a_nearEnd] and out across [a_fadeStart, a_maxDist].
		void BuildDrawSnapshot(
			const RE::NiPoint3&     a_eyePos,
			float                   a_fadeStart,
			float                   a_maxDist,
			std::vector<DrawBatch>& a_outBatches,
			float                   a_nearStart = 0.0f,
			float                   a_nearEnd = 0.0f)
		{
			a_outBatches.clear();
			const float maxDistSq = a_maxDist * a_maxDist;

			std::unordered_map<std::string, std::size_t> batchIdx;
			std::vector<WorkshopExclusion::ExclusionBox> workshopBoxes;
			WorkshopExclusion::Manager::GetSingleton().Snapshot(workshopBoxes);
			std::size_t wsCulled = 0;
			std::lock_guard lock(mutex_);

			for (const auto& [_key, gidCell] : cells_) {
				for (const auto& entry : gidCell.entries) {
					for (const auto& quad : entry.quadrants) {
						// Broad-phase quadrant AABB distance cull
						const float dx = std::max(0.0f, std::abs(a_eyePos.x - quad.center[0]) - quad.halfExtents[0]);
						const float dy = std::max(0.0f, std::abs(a_eyePos.y - quad.center[1]) - quad.halfExtents[1]);
						if ((dx * dx + dy * dy) > maxDistSq) {
							continue;
						}

						auto it = batchIdx.find(entry.nifPath);
						if (it == batchIdx.end()) {
							const std::size_t idx = a_outBatches.size();
							DrawBatch b;
							b.nifPath = entry.nifPath;
							b.grassFormID = entry.grassFormID;
							a_outBatches.push_back(std::move(b));
							it = batchIdx.emplace(entry.nifPath, idx).first;
						}
						auto& batch = a_outBatches[it->second];

						const float density = g_cfg_ ? std::clamp(g_cfg_->grassDensity, 0.05f, 1.0f) : 1.0f;
						for (const auto& inst : quad.instances) {
							if (density < 0.999f) {
								// Deterministic spatial hash so thinning never flickers or pops as the player moves.
								const std::uint32_t hx = static_cast<std::uint32_t>(static_cast<std::int32_t>(inst.wx * 0.5f));
								const std::uint32_t hy = static_cast<std::uint32_t>(static_cast<std::int32_t>(inst.wy * 0.5f));
								std::uint32_t h = hx * 0x9E3779B1u ^ hy * 0x85EBCA77u;
								h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
								if (static_cast<float>(h & 0xFFFFu) / 65535.0f > density) {
									continue;
								}
							}
							const float ix = inst.wx - a_eyePos.x;
							const float iy = inst.wy - a_eyePos.y;
							const float dSq = ix * ix + iy * iy;
							if (dSq > maxDistSq) {
								continue;
							}
							const float dist = std::sqrt(dSq);
							const float farFade = ComputeFadeFactor(dist, a_fadeStart, a_maxDist);
							const float nearFade = ComputeNearFadeFactor(dist, a_nearStart, a_nearEnd);
							const float fade = farFade * nearFade;
							if (fade <= 0.01f) {
								continue;
							}
							if (!workshopBoxes.empty()) {
								bool blocked = false;
								for (const auto& wb : workshopBoxes) {
									if (wb.Contains(inst.wx, inst.wy, inst.wz)) {
										blocked = true;
										break;
									}
								}
								if (blocked) {
									++wsCulled;
									continue;
								}
							}
							DrawInstance di;
							di.mat3x4[0] = inst.rot[0] * inst.scale;
							di.mat3x4[1] = inst.rot[1] * inst.scale;
							di.mat3x4[2] = inst.rot[2] * inst.scale;
							di.mat3x4[3] = inst.wx;
							di.mat3x4[4] = inst.rot[3] * inst.scale;
							di.mat3x4[5] = inst.rot[4] * inst.scale;
							di.mat3x4[6] = inst.rot[5] * inst.scale;
							di.mat3x4[7] = inst.wy;
							di.mat3x4[8] = inst.rot[6] * inst.scale;
							di.mat3x4[9] = inst.rot[7] * inst.scale;
							di.mat3x4[10] = inst.rot[8] * inst.scale;
							di.mat3x4[11] = inst.wz;
							di.scale = inst.scale;
							di.fade = fade;
							batch.instances.push_back(di);
						}
					}
				}
			}
			lastWorkshopCulled_.store(wsCulled, std::memory_order_relaxed);
		}

	private:
		void WorkerLoop()
		{
			std::uint32_t tick = 0;
			while (!stop_.load(std::memory_order_acquire)) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
				if (!g_cfg_) {
					continue;
				}
				if ((++tick % 5) == 0 && SeasonRouter::g_seasonRefreshFn) {
					SeasonRouter::g_seasonRefreshFn();
				}
				if (!g_cfg_->distantEnabled) {
					continue;
				}
				UpdateRing();
			}
		}

		void ClearAllLocked()
		{
			cells_.clear();
			missing_.clear();
			totalInstances_ = 0;
		}

		void UpdateRing()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}
			auto* cell = player->GetParentCell();
			if (!cell || cell->IsInterior()) {
				return;
			}
			auto* ws = cell->worldSpace;
			if (!ws) {
				return;
			}
			const char* wsEdid = ws->GetFormEditorID();
			if (!wsEdid || !*wsEdid) {
				return;
			}

			const auto pos = player->GetPosition();
			const int px = static_cast<int>(std::floor(pos.x / kCellSize));
			const int py = static_cast<int>(std::floor(pos.y / kCellSize));
			const int seasonIdx = SeasonRouter::g_activeSeason.load(std::memory_order_acquire);

			const bool seasonSwapped = seasonDirty_.exchange(false, std::memory_order_acq_rel);
			if (!seasonSwapped && px == lastX_ && py == lastY_ && lastWorld_ == wsEdid && seasonIdx == lastSeason_) {
				return;
			}

			const int inner = g_cfg_->distantInnerRadius;  // -1 = no cell cutout (use smooth near-fade instead)
			const int outer = std::max(std::max(0, inner) + 1, g_cfg_->distantOuterRadius);
			const std::string world(wsEdid);

			std::size_t loaded = 0;
			std::size_t evicted = 0;
			std::size_t activeCells = 0;
			std::size_t activeInst = 0;

			{
				std::lock_guard lock(mutex_);
				if (seasonSwapped || seasonIdx != lastSeason_ || world != lastWorld_) {
					if (!cells_.empty()) {
						REX::INFO("SGC [DistantGrass]: flushing {} cells (season {} -> {}, world '{}' -> '{}')"sv,
							cells_.size(), lastSeason_, seasonIdx, lastWorld_, world);
					}
					ClearAllLocked();
				}

				// Evict cells outside outer + 1
				for (auto it = cells_.begin(); it != cells_.end();) {
					const int dist = std::max(std::abs(it->second.x - px), std::abs(it->second.y - py));
					if (dist > outer + 1 || dist <= inner) {
						totalInstances_ -= it->second.totalInstances;
						it = cells_.erase(it);
						++evicted;
					} else {
						++it;
					}
				}

				// Stream new ring cells (inner < Chebyshev <= outer)
				for (int dy = -outer; dy <= outer; ++dy) {
					for (int dx = -outer; dx <= outer; ++dx) {
						const int cheb = std::max(std::abs(dx), std::abs(dy));
						if (cheb <= inner || cheb > outer) {
							continue;
						}
						if (cells_.size() >= g_cfg_->distantMaxActiveCells) {
							break;
						}
						const int cx = px + dx;
						const int cy = py + dy;
						const std::string key = MakeCellKey(world, cx, cy);
						if (cells_.contains(key) || missing_.contains(key)) {
							continue;
						}
						const auto gidPath = ResolveGidPath(*g_cfg_, seasonIdx, world, cx, cy);
						GidCell gidCell;
						gidCell.x = cx;
						gidCell.y = cy;
						gidCell.seasonIdx = seasonIdx;
						gidCell.world = world;
						if (std::filesystem::exists(gidPath) && ParseGidFile(gidPath, gidCell)) {
							totalInstances_ += gidCell.totalInstances;
							cells_.emplace(key, std::move(gidCell));
							++loaded;
						} else {
							missing_.insert(key);
						}
					}
				}

				activeCells = cells_.size();
				activeInst = totalInstances_;
			}

			lastX_ = px;
			lastY_ = py;
			lastWorld_ = world;
			lastSeason_ = seasonIdx;

			if (loaded > 0 || evicted > 0) {
				std::vector<DrawBatch> preview;
				BuildDrawSnapshot(pos, g_cfg_->distantFadeStart, g_cfg_->distantMaxDist, preview, g_cfg_->distantNearFadeStart, g_cfg_->distantNearFadeEnd);
				std::size_t visInst = 0;
				for (const auto& b : preview) {
					visInst += b.instances.size();
				}
				REX::INFO("SGC [DistantGrass]: {} ({},{}) [{}] | +{} -{} cells | active={} cells, {} inst | visible={} NIF batches, {} inst"sv,
					world, px, py, SeasonRouter::GetActiveSeasonName(), loaded, evicted, activeCells, activeInst, preview.size(), visInst);
			}
		}

		Config*                                  g_cfg_ = nullptr;
		std::atomic<bool>                        running_{ false };
		std::atomic<bool>                        stop_{ false };
		std::atomic<bool>                        seasonDirty_{ false };
		std::atomic<std::size_t>                 lastWorkshopCulled_{ 0 };
		std::mutex                               mutex_;
		std::unordered_map<std::string, GidCell> cells_;
		std::unordered_set<std::string>          missing_;
		std::size_t                              totalInstances_ = 0;
		int                                      lastX_ = -999999;
		int                                      lastY_ = -999999;
		int                                      lastSeason_ = -99;
		std::string                              lastWorld_;
	};
}
