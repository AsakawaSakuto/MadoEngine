#pragma once
#include "Entity/Explosion.h"
#include "Entity/Pistol.h"
#include "Entity/Bow.h"
#include "Entity/Bomb.h"
#include "Entity/Trump.h"
#include "Entity/Eye.h"
#include "Entity/Axe.h"
#include "Entity/FireBall.h"
#include "Entity/ToxicBoots.h"
#include "Entity/Thunder.h"
#include "Entity/Hammer.h"
#include "Entity/SnowCrystal.h"
#include "Entity/Sword.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Projectile {
	/// @brief Projectileとの衝突判定に使用するEnemy情報
	struct EnemyTargetInfo {
		std::uint32_t enemyId = 0;
		std::string colliderName;
		Vector3 position = { 0.0f, 0.0f, 0.0f };
	};

	/// @brief Enemyとの衝突時に渡すProjectileの攻撃情報
	struct HitInfo {
		std::uint32_t enemyId = 0;
		std::uint64_t projectileId = 0;
		std::uint64_t sourceWeaponId = 0;
		float damage = 0.0f;
		float instantKillChance = 0.0f;
		float criticalChance = 0.0f;
		float criticalDamage = 1.0f;
		float knockbackPower = 0.0f;
		Weapon::StatusEffectStatus statusEffects;
		Vector3 knockbackDirection = { 0.0f, 0.0f, 0.0f };
		std::optional<bool> instantKillRoll;
	};

	class Manager {
	public:
		/// @brief Scene専用のProjectile管理クラスを構築
		Manager() = default;

		// 管理中の派生Projectileが保持する参照を保護するため移動と複製を禁止
		Manager(const Manager&) = delete;
		Manager& operator=(const Manager&) = delete;
		Manager(Manager&&) = delete;
		Manager& operator=(Manager&&) = delete;

		/// @brief すべてのProjectileを更新
		/// @param deltaTime 前フレームからの経過時間
		/// @param ownerPosition 武器所有者の現在座標
		void Update(float deltaTime, const Vector3& ownerPosition);

		/// @brief 衝突解決後の武器所有者の座標と姿勢を追従型Projectileへ同期
		/// @param ownerPosition 武器所有者の現在座標
		/// @param ownerUpDirection 武器所有者の正規化済み上方向
		void SynchronizeOwnerPose(const Vector3& ownerPosition, const Vector3& ownerUpDirection);

		/// @brief Projectileを追加
		/// @param type 追加するProjectileの種類
		/// @param context Projectileの初期化情報
		void AddProjectile(Projectile::Type type, InitializeDesc context);

		/// @brief 発射元Weaponの常時展開型Projectileを生成または同期
		/// @param type 同期するProjectileの種類
		/// @param context Projectileの最新情報
		/// @return 新しくProjectileを生成した場合はtrue
		bool SynchronizePersistentProjectile(Projectile::Type type, InitializeDesc context);

		/// @brief 指定Weaponから生成されたProjectileの破棄を予約
		/// @param sourceWeaponId 発射元Weaponインスタンスの識別番号
		void RemoveProjectilesBySourceWeaponId(std::uint64_t sourceWeaponId);

		/// @brief 管理中と生成待ちのProjectileをすべて破棄
		void Clear();

		/// @brief Enemyに接触しているProjectileの攻撃情報を収集して衝突時の挙動を更新
		/// @param enemyTargets 衝突対象となるEnemy情報
		/// @param outHitInfos 新しく接触したProjectileの攻撃情報
		void CollectHitsAgainst(
			const std::vector<EnemyTargetInfo>& enemyTargets,
			std::vector<HitInfo>& outHitInfos);

	private:
		struct ProjectileAddRequest {
			Projectile::Type type = Projectile::Type::None;
			InitializeDesc context;
		};

		/// @brief Projectileを即時追加
		/// @param type 追加するProjectileの種類
		/// @param context Projectileの初期化情報
		void AddProjectileImmediate(Projectile::Type type, InitializeDesc context);

		/// @brief 保留中のProjectile追加要求を処理
		void FlushPendingProjectiles();

		/// @brief Projectile破棄位置へ削除Effectを再生
		/// @param projectile 破棄するProjectile
		void PlayProjectileDeleteEffect(const IProjectile& projectile) const;

		std::vector<std::unique_ptr<IProjectile>> projectiles_;
		std::vector<ProjectileAddRequest> pendingProjectileAddRequests_;
		std::uint64_t nextProjectileId_ = 1;
		bool isTraversingProjectiles_ = false;
	};
}
