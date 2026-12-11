#pragma once
#include "../IGameObject.h"
#include "EnemyStatusEffect.h"
#include "EnemyMovement.h"
#include "EnemyStatus.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Player {
	class Base;
}

namespace Enemy {
	class Settings;

	namespace StatusEffect {
		class VisualSettings;
	}

	/// @brief Enemy撃破時の報酬生成を依頼する通知
	using DeathRewardCallback = std::function<void(const Vector3&, Data::BonusType)>;

	/// @brief Enemyが死亡状態へ移行した理由
	enum class DeathReason {
		Defeated,
		OutsideMap,
		OutsidePlayerRange,
	};

	/// @brief Enemy生成時に使用する初期化情報
	struct SpawnDesc {
		Vector3 position = { 0.0f, 0.0f, 0.0f };
		Data::Status status;
		Data::Type type = Data::Type::Normal;
		Data::BonusType bonusType = Data::BonusType::None;
		SceneType sceneType = SceneType::None;
		float groundSurfaceY = 0.0f;
		bool emergeFromGround = false;
	};

	/// @brief Enemyへ適用したダメージの結果
	struct DamageResult {
		float appliedDamage = 0.0f;
		float resolvedDamage = 0.0f;
		bool wasApplied = false;
		bool isCritical = false;
		bool wasKilled = false;
		bool wasInstantKilled = false;
		int multiCriticalCount = 0; // 通常クリティカルを除く追加発動回数
	};

	/// @brief 状態異常によるダメージ結果
	struct StatusEffectDamageEvent {
		StatusEffect::Type type = StatusEffect::Type::Burn;
		std::uint64_t sourceWeaponId = 0;
		float appliedDamage = 0.0f;
		float resolvedDamage = 0.0f;
		bool wasKilled = false;
	};

	/// @brief Enemy単体の共通状態と振る舞いを管理する基底クラス
	class Base : public IGameObject {
	public:
		/// @brief Enemyの設定と撃破報酬の通知先を指定して構築
		/// @param settings EnemyとWaveの共通設定
		/// @param visualSettings 状態異常の表示設定
		/// @param requestDeathReward 撃破報酬の生成を依頼する通知先
		Base(const Settings& settings, const StatusEffect::VisualSettings& visualSettings,
			const DeathRewardCallback& requestDeathReward);

		/// @brief Enemy::Baseを破棄
		~Base() override;

		/// @brief Enemy::Baseを初期化
		/// @param enemyId Enemyの識別番号
		/// @param desc Enemyの生成情報
		void Initialize(std::uint32_t enemyId, const SpawnDesc& desc);

		/// @brief Enemy単体の状態と移動を更新
		/// @param deltaTime 前フレームからの経過時間
		void Update(float deltaTime) override;

		/// @brief 追跡対象のPlayerを設定
		/// @param player 追跡対象のPlayer
		void SetTargetPlayer(Player::Base* player) { targetPlayer_ = player; }

		/// @brief Enemyの移動制限を設定
		/// @param mapLimit Map外周と高さを表す移動制限
		void SetMapLimit(const MapLimit& mapLimit) { movement_.SetMapLimit(mapLimit); }

		/// @brief Collider更新後に地形との接触状態を解決
		void ResolveAfterCollision();

		/// @brief EnemyのColliderをDebugLineへ登録
		void DrawDebugLine() const;

		/// @brief Playerと接触しているか判定
		/// @return Playerと接触していればtrue
		bool IsHitPlayer() const;

		/// @brief Playerに追従するEnemy削除範囲内に存在するか判定
		/// @return Enemy削除範囲内に存在する場合はtrue
		bool IsInsidePlayerDeleteRange() const;

		/// @brief Playerとの接触ダメージを解決
		/// @param player 接触ダメージを受けるPlayer
		/// @return ダメージを適用した場合はtrue
		bool ResolvePlayerCollision(Player::Base& player);

		/// @brief Projectileからのダメージを適用
		/// @param projectileId Projectileの識別番号
		/// @param damage 適用するダメージ量
		/// @param instantKillChance ボス以外のEnemyに対する即死率（%）
		/// @param criticalChance 100%ごとに通常または多重1回を保証するクリティカル率（%）
		/// @param criticalDamage 多重補正前のクリティカルダメージ倍率
		/// @param knockbackDirection Enemyを押し出す方向
		/// @param knockbackPower Enemyへ適用するノックバック力
		/// @param instantKillRoll 発射時の即死抽選結果、当選時はtrue、命中時に抽選する場合は空
		/// @return 実際に適用されたダメージと撃破結果
		DamageResult TakeProjectileDamage(
			std::uint64_t projectileId,
			float damage,
			float instantKillChance,
			float criticalChance,
			float criticalDamage,
			const Vector3& knockbackDirection,
			float knockbackPower,
			std::optional<bool> instantKillRoll = std::nullopt);

		/// @brief Enemyへ状態異常を適用
		/// @param request 状態異常の適用内容
		/// @return 状態異常を適用できた場合はtrue
		bool ApplyStatusEffect(const StatusEffect::ApplyRequest& request);

		/// @brief 指定した状態異常の有効状態を取得
		/// @param type 確認対象の状態異常
		/// @return 状態異常が有効な場合はtrue
		bool HasStatusEffect(StatusEffect::Type type) const;

		/// @brief 指定した状態異常の残り時間を取得
		/// @param type 確認対象の状態異常
		/// @return 状態異常の残り時間、無効な種類の場合は0
		float GetStatusEffectRemainingTime(StatusEffect::Type type) const;

		/// @brief 未処理の状態異常ダメージ結果を取得してキューをクリア
		/// @return 発生順に格納された状態異常ダメージ結果
		std::vector<StatusEffectDamageEvent> ConsumeStatusEffectDamageEvents();

		/// @brief Enemyを理由に応じた死亡状態へ移行
		/// @param reason Enemyが死亡状態へ移行した理由
		void Kill(DeathReason reason = DeathReason::Defeated);

		/// @brief Enemyの有効状態を取得
		/// @return 有効であればtrue
		bool IsActive() const { return isActive_; }

		/// @brief Enemyが地中からの出現中か判定
		/// @return 地中からの出現中であればtrue
		bool IsEmerging() const { return isEmerging_; }

		/// @brief Enemyの識別番号を取得
		/// @return Enemyの識別番号
		std::uint32_t GetEnemyId() const { return enemyId_; }

		/// @brief Enemyの種類を取得
		/// @return Enemyの種類
		Data::Type GetType() const { return type_; }

		/// @brief Enemyのボーナス種類を取得
		/// @return Enemyのボーナス種類
		Data::BonusType GetBonusType() const { return bonusType_; }

		/// @brief Enemyの現在座標を取得
		/// @return Enemyの現在座標
		Vector3 GetPosition() const { return transform_.translate; }

		/// @brief 現在座標へ同期した被弾判定のAABBを取得
		/// @return ワールド座標の被弾判定
		AABB GetHitAABB() const {
			AABB bounds = std::get<AABB>(hitAABB_);
			bounds.center = transform_.translate;
			return bounds;
		}

		/// @brief 状態異常アイコンを配置する頭上座標を取得
		/// @return 被弾判定上端を基準とした頭上座標
		Vector3 GetStatusEffectAnchorPosition() const;

		/// @brief Enemyの当たり判定用Collider名を取得
		/// @return Enemyの当たり判定用Collider名
		const std::string& GetHitColliderName() const { return hitColliderName_; }

		/// @brief Enemyの現在HPを取得
		/// @return Enemyの現在HP
		float GetCurrentHealth() const { return status_.currentHealth; }

		/// @brief Playerへ与えるダメージ量を取得
		/// @return Playerへ与えるダメージ量
		float GetPower() const { return status_.power; }

	protected:
		/// @brief Enemyの共通設定を取得
		/// @return EnemyとWaveの共通設定
		const Settings& GetSettings() const { return settings_; }

		/// @brief Enemy種類固有の初期状態を設定
		virtual void OnInitialized() {}

		/// @brief Enemy種類固有の行動を更新
		/// @param deltaTime 前フレームからの経過時間
		virtual void UpdateBehavior(float deltaTime) = 0;

		/// @brief Modelの表示倍率を取得
		/// @return Modelの表示倍率
		virtual Vector3 GetModelScale() const = 0;

		/// @brief Transform原点からModel原点への補正量を取得
		/// @return Model原点の補正量
		virtual Vector3 GetModelOffset() const = 0;

		/// @brief 移動解決用Sphereを作成
		/// @return 移動解決用Sphere
		virtual Sphere CreateMovementCollider() const = 0;

		/// @brief 被弾判定用AABBを作成
		/// @return 被弾判定用AABB
		virtual AABB CreateHitCollider() const = 0;

		/// @brief Playerへ接触ダメージを再適用できるまでの時間を取得
		/// @return 接触ダメージの待機時間
		virtual float GetPlayerDamageInterval() const { return 0.5f; }

		/// @brief 指定座標へ向かう移動と重力を更新
		/// @param deltaTime 前フレームからの経過時間
		/// @param targetPosition 移動目標のワールド座標
		/// @param speedMultiplier 基礎移動速度へ適用する倍率
		/// @return EnemyがMap内に存在していればtrue
		bool MoveTowardPosition(float deltaTime, const Vector3& targetPosition, float speedMultiplier = 1.0f);

		/// @brief Playerへ向かう移動と重力を更新
		/// @param deltaTime 前フレームからの経過時間
		/// @param speedMultiplier 基礎移動速度へ適用する倍率
		/// @return EnemyがMap内に存在していればtrue
		bool MoveTowardPlayer(float deltaTime, float speedMultiplier = 1.0f);

		/// @brief 追跡対象Playerの座標を取得
		/// @return Playerの座標、未設定の場合はEnemyの現在座標
		Vector3 GetTargetPlayerPosition() const;

	private:
		const Settings& settings_;
		const StatusEffect::VisualSettings& visualSettings_;
		DeathRewardCallback requestDeathReward_;

		/// @brief 検証済みのダメージをEnemyのHPへ適用
		/// @param resolvedDamage 補正計算後のダメージ量
		/// @param isCritical クリティカルダメージの場合はtrue
		/// @return 実際に適用されたダメージと死亡状態
		DamageResult ApplyDamage(float resolvedDamage, bool isCritical);

		/// @brief 状態異常の時間経過と継続ダメージを更新
		/// @param deltaTime 前フレームからの経過時間
		void UpdateStatusEffects(float deltaTime);

		/// @brief Projectileごとの再ダメージ待機時間を更新
		/// @param deltaTime 前フレームからの経過時間
		void UpdateProjectileDamageCooldowns(float deltaTime);

		/// @brief 被ダメージ時の点滅を開始
		void StartDamageFlash();

		/// @brief 死亡時のEffect Sequenceを現在座標に一度再生
		void PlayDeathEffect() const;

		/// @brief 種類別表示色、状態異常色、被ダメージFlashを敵Modelへ反映
		/// @param deltaTime 前フレームからの経過時間
		void UpdateAppearance(float deltaTime);

		/// @brief 地中から地表面までの出現移動を更新
		/// @param deltaTime 前フレームからの経過時間
		void UpdateEmergence(float deltaTime);

		/// @brief 移動用と被弾用のColliderを登録
		void RegisterColliders();

		/// @brief Enemy本体とElite Markerへ現在のTransformを反映
		void ApplyModelTransform();

		/// @brief Elite属性を示す頭上PlaneModelを生成
		void CreateEliteMarkerModel();

		/// @brief Colliderと全Modelを破棄
		void Release();

		/// @brief Collider登録名を作成
		/// @param prefix 登録名の先頭文字列
		/// @return Collider登録名
		std::string CreateColliderName(const std::string& prefix) const;

		/// @brief Model登録名を作成
		/// @return Model登録名
		std::string CreateModelName() const;

		std::uint32_t enemyId_ = 0;
		Data::Status status_;
		Data::Type type_ = Data::Type::Normal;
		Data::BonusType bonusType_ = Data::BonusType::None;
		SceneType sceneType_ = SceneType::None;
		Movement movement_;
		StatusEffect::Controller statusEffectController_;
		ColliderShape hitAABB_;
		Player::Base* targetPlayer_ = nullptr;
		std::string movementColliderName_;
		std::string hitColliderName_;
		std::string modelName_;
		MadoEngine::ModelHandle eliteMarkerModel_{};
		float projectileDamageInterval_ = 0.5f; // Projectileからのダメージを受ける間隔（秒）
		std::unordered_map<std::uint64_t, float> projectileDamageCooldowns_;
		std::vector<StatusEffectDamageEvent> statusEffectDamageEvents_;
		float playerDamageCooldown_ = 0.0f;
		float damageFlashRemainingTime_ = 0.0f;
		float emergenceTargetY_ = 0.0f;
		float bodyScaleMultiplier_ = 1.0f;
		float knockbackResistance_ = 0.0f;
		bool isActive_ = true;
		bool isEmerging_ = false;
		bool areCollidersRegistered_ = false;
		bool isReleased_ = false;
	};
} // namespace Enemy
