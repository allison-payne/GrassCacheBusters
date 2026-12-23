#pragma once

#include "Config.h"

#include <RE/Bethesda/BSTEvent.h>
#include <RE/Bethesda/TESBoundObjects.h>
#include <RE/Bethesda/TESObjectREFRs.h>
#include <RE/Bethesda/Workshop.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace SGC::WorkshopExclusion
{
	struct ExclusionBox
	{
		float cx = 0.0f;
		float cy = 0.0f;
		float minZ = 0.0f;
		float maxZ = 0.0f;
		float hx = 0.0f;
		float hy = 0.0f;
		float cosRZ = 1.0f;
		float sinRZ = 0.0f;

		[[nodiscard]] bool Contains(float a_wx, float a_wy, float a_wz, float a_zPad = 32.0f) const noexcept
		{
			if (a_wz < minZ - a_zPad || a_wz > maxZ + a_zPad) {
				return false;
			}
			const float dx = a_wx - cx;
			const float dy = a_wy - cy;
			const float lx = dx * cosRZ - dy * sinRZ;
			if (std::fabs(lx) > hx) {
				return false;
			}
			const float ly = dx * sinRZ + dy * cosRZ;
			return std::fabs(ly) <= hy;
		}
	};

	class Manager :
		public RE::BSTEventSink<RE::Workshop::ItemPlacedEvent>,
		public RE::BSTEventSink<RE::Workshop::ItemMovedEvent>,
		public RE::BSTEventSink<RE::Workshop::ItemDestroyedEvent>
	{
	public:
		static Manager& GetSingleton()
		{
			static Manager s;
			return s;
		}

		void Install(Config* a_cfg)
		{
			cfg_ = a_cfg;
			if (!cfg_ || !cfg_->workshopExclusion) {
				REX::INFO("SGC [Workshop]: runtime workshop exclusion disabled (WorkshopExclusion=0)"sv);
				return;
			}
			if (installed_.exchange(true, std::memory_order_acq_rel)) {
				return;
			}
			RE::Workshop::RegisterForItemPlaced(this);
			RE::Workshop::RegisterForItemMoved(this);
			RE::Workshop::RegisterForItemDestroyed(this);
			REX::INFO("SGC [Workshop]: subscribed to Workshop ItemPlaced/ItemMoved/ItemDestroyed events (margin={:.1f})"sv,
				cfg_->workshopClearMargin);
		}

		[[nodiscard]] bool HasActiveBoxes() const noexcept
		{
			return count_.load(std::memory_order_relaxed) > 0;
		}

		void Snapshot(std::vector<ExclusionBox>& a_out)
		{
			a_out.clear();
			if (!HasActiveBoxes()) {
				return;
			}
			std::lock_guard lock(mutex_);
			a_out.reserve(boxes_.size());
			for (const auto& [_fid, box] : boxes_) {
				a_out.push_back(box);
			}
		}

		void Clear()
		{
			std::lock_guard lock(mutex_);
			boxes_.clear();
			count_.store(0, std::memory_order_relaxed);
		}

	private:
		static bool BuildBoxFromRef(RE::TESObjectREFR* a_ref, float a_margin, ExclusionBox& a_out) noexcept
		{
			if (!a_ref || (a_ref->formFlags & 0x0820u) != 0) {
				return false;
			}
			auto* base = a_ref->GetObjectReference();
			if (!base) {
				return false;
			}
			const auto& bd = base->boundData;
			const float minX = static_cast<float>(bd.boundMin.x);
			const float minY = static_cast<float>(bd.boundMin.y);
			const float minZ = static_cast<float>(bd.boundMin.z);
			const float maxX = static_cast<float>(bd.boundMax.x);
			const float maxY = static_cast<float>(bd.boundMax.y);
			const float maxZ = static_cast<float>(bd.boundMax.z);

			const float sx = maxX - minX;
			const float sy = maxY - minY;
			if (sx < 16.0f && sy < 16.0f) {
				return false;
			}

			const float scale = 1.0f;
			const auto pos = a_ref->GetPosition();
			const float rz = a_ref->data.angle.z;
			const float cosP = std::cos(rz);
			const float sinP = std::sin(rz);
			const float lx0 = (minX + maxX) * 0.5f * scale;
			const float ly0 = (minY + maxY) * 0.5f * scale;

			a_out.cx = pos.x + lx0 * cosP - ly0 * sinP;
			a_out.cy = pos.y + lx0 * sinP + ly0 * cosP;
			a_out.minZ = pos.z + minZ * scale;
			a_out.maxZ = pos.z + maxZ * scale;
			a_out.hx = sx * 0.5f * scale + a_margin;
			a_out.hy = sy * 0.5f * scale + a_margin;
			a_out.cosRZ = std::cos(-rz);
			a_out.sinRZ = std::sin(-rz);
			return true;
		}

		void UpsertRef(RE::TESObjectREFR* a_ref, const char* a_reason)
		{
			if (!a_ref || !cfg_ || !cfg_->workshopExclusion) {
				return;
			}
			const auto fid = a_ref->GetFormID();
			ExclusionBox box{};
			if (!BuildBoxFromRef(a_ref, cfg_->workshopClearMargin, box)) {
				std::lock_guard lock(mutex_);
				if (boxes_.erase(fid) > 0) {
					count_.store(boxes_.size(), std::memory_order_relaxed);
				}
				return;
			}
			std::size_t total = 0;
			{
				std::lock_guard lock(mutex_);
				boxes_[fid] = box;
				total = boxes_.size();
				count_.store(total, std::memory_order_relaxed);
			}
			REX::INFO("SGC [Workshop]: {} ref=0x{:08X} at ({:.0f},{:.0f},{:.0f}) half=({:.0f},{:.0f}) | active={}"sv,
				a_reason, fid, box.cx, box.cy, box.minZ, box.hx, box.hy, total);
		}

		void RemoveRef(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return;
			}
			const auto fid = a_ref->GetFormID();
			std::size_t removed = 0;
			std::size_t total = 0;
			{
				std::lock_guard lock(mutex_);
				removed = boxes_.erase(fid);
				total = boxes_.size();
				count_.store(total, std::memory_order_relaxed);
			}
			if (removed > 0) {
				REX::INFO("SGC [Workshop]: removed ref=0x{:08X} | active={}"sv, fid, total);
			}
		}

		RE::BSEventNotifyControl ProcessEvent(
			const RE::Workshop::ItemPlacedEvent& a_event,
			RE::BSTEventSource<RE::Workshop::ItemPlacedEvent>*) override
		{
			UpsertRef(a_event.placedItem.get(), "placed");
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(
			const RE::Workshop::ItemMovedEvent& a_event,
			RE::BSTEventSource<RE::Workshop::ItemMovedEvent>*) override
		{
			UpsertRef(a_event.movedItem.get(), "moved");
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(
			const RE::Workshop::ItemDestroyedEvent& a_event,
			RE::BSTEventSource<RE::Workshop::ItemDestroyedEvent>*) override
		{
			RemoveRef(a_event.objectDestroyed.get());
			return RE::BSEventNotifyControl::kContinue;
		}

		Config*                                      cfg_ = nullptr;
		std::atomic<bool>                            installed_{ false };
		std::atomic<std::size_t>                     count_{ 0 };
		std::mutex                                   mutex_;
		std::unordered_map<std::uint32_t, ExclusionBox> boxes_;
	};
}
