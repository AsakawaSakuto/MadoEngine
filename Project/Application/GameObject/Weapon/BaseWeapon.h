#pragma once
#include "UtilityHeaders.h"
#include "Projectile/ProjectileStatus.h"
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Projectile {
	class Manager;
}

namespace Weapon {
	
	class BaseWeapon {
	public:
		/// @brief Projectile管理先を指定して武器を構築
		/// @param projectileManager 武器が生成するProjectileの管理先
		explicit BaseWeapon(Projectile::Manager& projectileManager);

		/// @brief 武器のデストラクタ
		~BaseWeapon();

		/// @brief 武器を初期化
		/// @param type 初期化する武器種類
		/// @param slotIndex 武器を格納するスロット番号
		/// @return 初期化に成功した場合はtrue
		bool Initialize(Projectile::Type type, int slotIndex);

		/// @brief 武器の射撃処理を更新
		/// @param deltaTime 前フレームからの経過時間
		/// @param ownerPosition 武器所有者の座標
		/// @param targetPositions 射撃対象の候補座標、空の場合は射撃更新を停止
		/// @param modifiers 射撃へ適用する実行時補正
		/// @param ownerUpDirection 武器所有者の正規化済み上方向
		void Update(
			float deltaTime,
			const Vector3& ownerPosition,
			std::span<const Vector3> targetPositions,
			const RuntimeModifiers& modifiers,
			const Vector3& ownerUpDirection = { 0.0f, 1.0f, 0.0f });

		/// @brief 常時展開型Projectileを武器所有者の最新状態へ同期
		/// @param ownerPosition 武器所有者の座標
		/// @return 新しくProjectileを生成した場合はtrue
		bool SynchronizePersistentProjectile(
			const Vector3& ownerPosition,
			const RuntimeModifiers& modifiers);

		/// @brief 直前の更新でProjectileを射出したか確認
		/// @return Projectileを射出した場合はtrue
		bool WasFiredThisFrame() const { return wasFiredThisFrame_; }

		/// @brief 連射終了後のクールダウン進捗を取得
		/// @return クールダウン開始を0.0f、終了を1.0fとした進捗、連射中は1.0f
		float GetShotCooldownProgress() const {
			if (cooldownTimer_.IsActive()) {
				return cooldownTimer_.GetProgress();
			} else {
				return 1.0f;
			}
		}

		Projectile::Type GetProjectileType() const { return type_; }

		/// @brief Weaponインスタンスの識別番号を取得
		/// @return Weaponインスタンスの識別番号
		std::uint64_t GetWeaponId() const { return weaponId_; }

		int GetUpgradeLevel() const { return upgradeLevel_; }

		int GetKillCount() const { return killCount_; }

		/// @brief Weaponが与えた累計ダメージ量を取得
		/// @return Enemyへ実際に適用した累計ダメージ量
		float GetDamageCount() const { return damageCount_; }

		/// @brief Enemyへ適用したダメージと撃破結果を戦績へ加算
		/// @param appliedDamage Enemyへ実際に適用されたダメージ量
		/// @param wasKilled このダメージでEnemyを倒した場合はtrue
		void RecordDamage(float appliedDamage, bool wasKilled);

		/// @brief 現在の武器ステータスを取得
		/// @return 現在の武器ステータスへのconst参照
		const UpgradeStatus& GetUpgradeStatus() const { return status_; }

		/// @brief 現在の状態異常強化設定を取得
		/// @return 現在の状態異常強化設定へのconst参照
		const StatusEffectUpgradeStatus& GetStatusEffectUpgradeStatus() const { return statusEffectUpgrades_; }

		/// @brief 指定した強化ステータスの設定を取得
		/// @param statType 取得する強化ステータス
		/// @return 設定が存在する場合はconstポインターを、存在しない場合はnullptr
		const UpgradeValue* GetUpgradeValue(UpgradeStatType statType) const;

		/// @brief 抽選可能な強化ステータス一覧を取得
		/// @return 有効かつ有限な強化ステータス一覧
		std::vector<UpgradeStatType> GetSelectableUpgradeStatTypes() const;

		/// @brief 指定した強化ステータスの変化量を計算
		/// @param statType 強化対象ステータス
		/// @param rarity 強化レアリティ
		/// @param outAmount 計算した変化量の出力先
		/// @return 計算に成功した場合はtrue
		bool CalculateUpgradeAmount(UpgradeStatType statType, Rarity rarity, float& outAmount) const;

		/// @brief 制限値を反映した強化後のステータスと変化量を計算
		/// @param statType 強化対象ステータス
		/// @param rarity 強化レアリティ
		/// @param outAmount 計算した変化量の出力先
		/// @param outUpgradedValue 強化後のステータス値の出力先
		/// @return 適用可能な強化を計算できた場合はtrue
		bool CalculateUpgrade(UpgradeStatType statType, Rarity rarity, float& outAmount, float& outUpgradedValue) const;

		/// @brief 指定した強化を武器へ適用
		/// @param statType 強化対象ステータス
		/// @param rarity 強化レアリティ
		/// @param expectedAmount 選択肢へ表示した適用予定の変化量
		/// @param outAppliedAmount 実際に適用した変化量の出力先
		/// @return 強化の適用に成功した場合はtrue
		bool ApplyUpgrade(UpgradeStatType statType, Rarity rarity, float expectedAmount, float& outAppliedAmount);

	private:
		/// @brief 射撃間隔とクールダウンに応じてProjectileを射出
		/// @param deltaTime 前フレームからの経過時間
		/// @param ownerPosition 武器所有者の座標
		/// @param targetPositions 発射ごとに等確率で抽選する候補座標
		/// @param modifiers 射撃へ適用する実行時補正
		/// @param ownerUpDirection 武器所有者の正規化済み上方向
		void CreateProjectile(
			float deltaTime,
			const Vector3& ownerPosition,
			std::span<const Vector3> targetPositions,
			const RuntimeModifiers& modifiers,
			const Vector3& ownerUpDirection);

		/// @brief 現在の武器状態からProjectile初期化情報を生成
		/// @param ownerPosition 武器所有者の座標
		/// @param targetPosition 射撃対象の座標
		/// @param modifiers 射撃へ適用する実行時補正
		/// @param ownerUpDirection 武器所有者の正規化済み上方向
		/// @return Projectileの初期化情報
		Projectile::InitializeDesc CreateProjectileInitializeDesc(
			const Vector3& ownerPosition,
			const Vector3& targetPosition,
			const RuntimeModifiers& modifiers,
			const Vector3& ownerUpDirection = { 0.0f, 1.0f, 0.0f }) const;
		
		// 武器のステータス
		UpgradeStatus status_;
		StatusEffectUpgradeStatus statusEffectUpgrades_;
		
		Projectile::Manager& projectileManager_;

		// 武器の種類
		Projectile::Type type_ = Projectile::Type::None;
		std::uint64_t weaponId_ = 0;

		int killCount_ = 0;        // 武器の総キル数
		float damageCount_ = 0.0f; // 武器の総ダメージ量

		int shotNowCount_ = 0;  // 武器の現在射撃数
		int upgradeLevel_ = 1;    // 武器のアップグレードレベル
		int slotIndex_ = -1;      // 武器のスロットインデックス
		int projectileCount_ = 0; // 武器の発射数
		bool wasFiredThisFrame_ = false;

		GameTimer intervalTimer_;
		GameTimer cooldownTimer_;

		std::string weaponName_;
	};
}
