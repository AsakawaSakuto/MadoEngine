#include "WeaponInventory.h"
#include "Utility/Logger/Logger.h"
#ifdef USE_IMGUI
#include "ImGuiHeaders.h"
#endif // USE_IMGUI
#include <algorithm>
#include <cstddef>
#include <cmath>
#include <string>

namespace Weapon {
	
	Inventory::Inventory(Projectile::Manager& projectileManager) : projectileManager_(projectileManager) {}

	void Inventory::Initialize(Projectile::Type type, int slotCount) {
		slotCount_ = slotCount;
		weapons_.clear();
		weapons_.resize(slotCount_);
		weaponAttackEvents_.clear();
		inventoryChangeEvents_.clear();
		runtimeModifiers_ = {};
		revision_ = 0;

		// 武器なし開始では空きスロットだけを用意し、無効な武器追加とエラーログを回避
		if (type == Projectile::Type::None) {
			return;
		}

		if (!AddWeapon(type)) {
			Logger::Output("[Application] 初期武器の追加に失敗しました。", Logger::Level::Error);
		}
	}

	void Inventory::Update(float deltaTime, const Vector3& ownerPosition, std::span<const Vector3> targetPositions,
		const Vector3& ownerUpDirection, float temporaryDamageMultiplier) {
		const RuntimeModifiers modifiers = ResolveRuntimeModifiers(temporaryDamageMultiplier);

		// 各武器の射撃結果をUIと演出向けの一時イベント列へ集約
		for (std::size_t slotIndex = 0; slotIndex < weapons_.size(); ++slotIndex) {
			std::unique_ptr<BaseWeapon>& weapon = weapons_[slotIndex];
			if (!weapon) {
				continue;
			}

			weapon->Update(deltaTime, ownerPosition, targetPositions, modifiers, ownerUpDirection);
			if (weapon->WasFiredThisFrame()) {
				weaponAttackEvents_.push_back({
					slotIndex,
					weapon->GetProjectileType(),
				});
			}
		}
	}

	void Inventory::SynchronizePersistentProjectiles(const Vector3& ownerPosition, float temporaryDamageMultiplier) {
		const RuntimeModifiers modifiers = ResolveRuntimeModifiers(temporaryDamageMultiplier);

		// 通常射撃のTarget有無と分離して常時展開型をPlayerへ追従
		for (const std::unique_ptr<BaseWeapon>& weapon : weapons_) {
			if (weapon) {
				weapon->SynchronizePersistentProjectile(ownerPosition, modifiers);
			}
		}
	}

	RuntimeModifiers Inventory::ResolveRuntimeModifiers(float temporaryDamageMultiplier) const {
		RuntimeModifiers modifiers = runtimeModifiers_;

		// 保存済みのレリック補正を書き換えず、呼び出し時点の一時倍率だけを上乗せ
		if (std::isfinite(temporaryDamageMultiplier) && temporaryDamageMultiplier >= 0.0f) {
			modifiers.damageMultiplier *= temporaryDamageMultiplier;
		}
		return modifiers;
	}

	bool Inventory::AddWeapon(Projectile::Type type) {
		if (!Projectile::IsPlayableWeaponType(type)) {
			Logger::Output("[Application] 無効な武器種類は追加できません。", Logger::Level::Warning);
			return false;
		}

		if (HasWeapon(type)) {
			Logger::Output("[Application] 同じ種類の武器は重複して装備できません: " + ProjectileTypeToString(type), Logger::Level::Warning);
			return false;
		}

		if (!HasEmptySlot()) {
			Logger::Output("[Application] 武器スロットに空きがないため武器を追加できません。", Logger::Level::Warning);
			return false;
		}

		if (weapons_.size() < static_cast<std::size_t>(slotCount_)) {
			weapons_.resize(slotCount_);
		}

		// スロット順を維持するため先頭の空き領域へ追加
		for (std::size_t slotIndex = 0; slotIndex < weapons_.size(); ++slotIndex) {
			if (!weapons_[slotIndex] || weapons_[slotIndex]->GetProjectileType() == Projectile::Type::None) {
				auto weapon = std::make_unique<BaseWeapon>(projectileManager_);
				if (!weapon->Initialize(type, static_cast<int>(slotIndex))) {
					Logger::Output("[Application] 武器の初期化に失敗したため追加を中止しました: " + ProjectileTypeToString(type), Logger::Level::Error);
					return false;
				}

				weapons_[slotIndex] = std::move(weapon);
				inventoryChangeEvents_.push_back({
					InventoryChangeType::Acquired,
					weapons_[slotIndex]->GetWeaponId(),
					slotIndex,
					Projectile::ProjectileTypeToDisplayName(type),
					weapons_[slotIndex]->GetUpgradeLevel(),
					type,
				});

				// 強化候補など装備状態に依存する外部キャッシュを無効化
				++revision_;
				return true;
			}
		}

		return false;
	}

	bool Inventory::HasWeapon(Projectile::Type type) const {
		return GetWeapon(type) != nullptr;
	}

	bool Inventory::HasEmptySlot() const {
		if (weapons_.size() < static_cast<std::size_t>(slotCount_)) {
			return true;
		}

		for (const auto& weapon : weapons_) {
			if (!weapon || weapon->GetProjectileType() == Projectile::Type::None) {
				return true;
			}
		}

		return false;
	}

	std::size_t Inventory::GetWeaponCount() const {
		std::size_t weaponCount = 0;
		for (const auto& weapon : weapons_) {
			if (weapon && weapon->GetProjectileType() != Projectile::Type::None) {
				++weaponCount;
			}
		}

		return weaponCount;
	}

	std::uint64_t Inventory::GetTotalKillCount() const {
		std::uint64_t totalKillCount = 0;
		for (const std::unique_ptr<BaseWeapon>& weapon : weapons_) {
			if (weapon) {
				totalKillCount += static_cast<std::uint64_t>(weapon->GetKillCount());
			}
		}

		return totalKillCount;
	}

	BaseWeapon* Inventory::GetWeapon(Projectile::Type type) {
		return const_cast<BaseWeapon*>(static_cast<const Inventory*>(this)->GetWeapon(type));
	}

	const BaseWeapon* Inventory::GetWeapon(Projectile::Type type) const {
		if (type == Projectile::Type::None) {
			return nullptr;
		}

		for (const auto& weapon : weapons_) {
			if (weapon && weapon->GetProjectileType() == type) {
				return weapon.get();
			}
		}

		return nullptr;
	}

	const BaseWeapon* Inventory::GetWeaponAtSlot(std::size_t slotIndex) const {
		if (slotIndex >= weapons_.size()) {
			return nullptr;
		}

		return weapons_[slotIndex].get();
	}

	std::vector<WeaponAttackEvent> Inventory::ConsumeWeaponAttackEvents() {

		// 返却と同時に内部キューを空にして同一イベントの再処理を防止
		std::vector<WeaponAttackEvent> events;
		events.swap(weaponAttackEvents_);
		return events;
	}

	std::vector<InventoryChangeEvent> Inventory::ConsumeInventoryChangeEvents() {
		std::vector<InventoryChangeEvent> events;

		// 削除済み武器の通知も所有権を移動してScene側へ一度だけ配送
		events.swap(inventoryChangeEvents_);
		return events;
	}

	void Inventory::RecordWeaponDamage(
		std::uint64_t sourceWeaponId,
		float appliedDamage,
		bool wasKilled) {
		if (sourceWeaponId == 0) {
			return;
		}

		// 削除済みWeaponの遅延命中を別の装備へ加算しないようインスタンスIDで照合
		for (std::size_t slotIndex = 0; slotIndex < weapons_.size(); ++slotIndex) {
			BaseWeapon* weapon = weapons_[slotIndex].get();
			if (!weapon || weapon->GetWeaponId() != sourceWeaponId) {
				continue;
			}

			weapon->RecordDamage(appliedDamage, wasKilled);
			if (weapon->GetProjectileType() == Projectile::Type::Eye &&
				std::isfinite(appliedDamage) && appliedDamage > 0.0f) {

				// Eyeは生成時ではなく実ダメージが発生した瞬間を攻撃演出として通知
				weaponAttackEvents_.push_back({
					slotIndex,
					weapon->GetProjectileType(),
				});
			}
			return;
		}
	}

	void Inventory::RemoveWeapon(int slotIndex) {
		if (slotIndex < 0) {
			return;
		}

		const std::size_t weaponIndex = static_cast<std::size_t>(slotIndex);
		if (weaponIndex >= weapons_.size()) {
			return;
		}

		if (weapons_[weaponIndex]) {

			// 武器本体の破棄前に最終Levelを含む履歴を退避
			inventoryChangeEvents_.push_back({
				InventoryChangeType::Removed,
				weapons_[weaponIndex]->GetWeaponId(),
				weaponIndex,
				Projectile::ProjectileTypeToDisplayName(weapons_[weaponIndex]->GetProjectileType()),
				weapons_[weaponIndex]->GetUpgradeLevel(),
				weapons_[weaponIndex]->GetProjectileType(),
			});
			weapons_[weaponIndex].reset();

			// 装備削除を強化候補の世代管理へ通知
			++revision_;
		}
	}

	void Inventory::DrawImGui() {

#ifdef USE_IMGUI

		if (weapons_.size() < static_cast<std::size_t>(slotCount_)) {
			weapons_.resize(slotCount_);
		}

		const int weaponCount = static_cast<int>(GetWeaponCount());

		ImGui::Begin("武器インベントリ");

		ImGui::Text("武器スロット: %d / %d", weaponCount, slotCount_);

		// 未装備かつ追加可能な武器だけをDebug操作の追加対象として有効化
		const std::string selectedWeaponName = ProjectileTypeToString(selectedAddWeaponType_);
		if (ImGui::BeginCombo("追加する武器", selectedWeaponName.c_str())) {
			for (const Projectile::Type weaponType : Projectile::kPlayableWeaponTypes) {
				const bool isSelected = selectedAddWeaponType_ == weaponType;
				const std::string weaponName = ProjectileTypeToString(weaponType);
				if (ImGui::Selectable(weaponName.c_str(), isSelected)) {
					selectedAddWeaponType_ = weaponType;
				}
				if (isSelected) {
					ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}

		const bool canAddWeapon = HasEmptySlot() && !HasWeapon(selectedAddWeaponType_);
		if (!canAddWeapon) {
			ImGui::BeginDisabled();
		}
		if (ImGui::Button("武器を追加") && !AddWeapon(selectedAddWeaponType_)) {
			Logger::Output("[Debug] ImGuiからの武器追加は拒否されました。", Logger::Level::Debug);
		}
		if (!canAddWeapon) {
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::TextDisabled([&]() {
				if (HasWeapon(selectedAddWeaponType_)) {
					return ("装備済みです");
				} else {
					return ("空きスロットがありません");
				}
			}());
		}

		ImGui::Separator();

		for (int slotIndex = 0; slotIndex < slotCount_; ++slotIndex) {
			ImGui::PushID(slotIndex);

			const BaseWeapon* weapon = nullptr;
			if (static_cast<std::size_t>(slotIndex) < weapons_.size()) {
				weapon = weapons_[slotIndex].get();
			}

			if (weapon && weapon->GetProjectileType() != Projectile::Type::None) {
				const std::string weaponName = ProjectileTypeToString(weapon->GetProjectileType());
				ImGui::Text("スロット %d: %s  Lv %d  Kill %d  Damage %.1f",
					slotIndex + 1,
					weaponName.c_str(),
					weapon->GetUpgradeLevel(),
					weapon->GetKillCount(),
					weapon->GetDamageCount());
				ImGui::SameLine();
				if (ImGui::SmallButton("削除")) {
					RemoveWeapon(slotIndex);
				}
			} else {
				ImGui::Text("スロット %d: 空き", slotIndex + 1);
			}

			ImGui::PopID();
		}

		ImGui::End();

#endif // USE_IMGUI
	}
}
