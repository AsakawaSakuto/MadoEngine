#pragma once
#include "../IProjectile.h"
#include "Math/ClampRange.h"
#include <string>

namespace Projectile {
	class Manager;

	/// @brief 上向きの放物線を描いて目標地点へ飛ぶProjectile
	class Bomb : public IProjectile {
	public:
		/// @brief 派生Projectileの管理先を指定してBombを構築
		/// @param projectileManager 派生Projectileの管理先
		explicit Bomb(Manager& projectileManager);

		/// @brief Bombのデストラクタ
		~Bomb() override;

		/// @brief Bombを初期化
		/// @param context 初期化に使用する情報
		void Initialize(InitializeDesc context) override;

		/// @brief Bombを更新
		/// @param deltaTime 前フレームからの経過時間
		void Update(float deltaTime) override;

		/// @brief 消滅確定時に現在座標へ爆発を生成
		void OnDestroy() override;

	private:
		Manager& projectileManager_;

		static constexpr float kArcHeightDistanceRate = 0.25f;
		static constexpr Math::ClampRange kArcHeightRange{ 2.0f, 8.0f };
		static constexpr float kArrivalHoldDuration = 0.1f;
		static constexpr float kRotationSpeed = 3.14f;

		MadoEngine::ModelHandle model_{};
		std::string objectName_;
		Vector3 startPosition_ = {};
		float flightDuration_ = 0.0f;
		float flightElapsedTime_ = 0.0f;
		float arcHeight_ = kArcHeightRange.min;
		float arrivalElapsedTime_ = 0.0f;
		float explosionDamage_ = 0.0f;
		float explosionInstantKillChance_ = 0.0f;
		bool hasArrived_ = false;
	};
}
