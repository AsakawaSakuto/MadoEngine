#pragma once
#include "EnemyBase.h"
#include <memory>

namespace Enemy {

	/// @brief Enemy種類に対応する具象クラスを生成するFactory
	class Factory final {
	public:
		/// @brief FactoryのInstance化を禁止
		Factory() = delete;

		/// @brief Enemy種類に対応する具象クラスを生成
		/// @param type 生成するEnemyの種類
		/// @param settings EnemyとWaveの共通設定
		/// @param visualSettings 状態異常の表示設定
		/// @param requestDeathReward 撃破報酬の生成を依頼する通知先
		/// @return 生成したEnemy、未対応種類の場合はnullptr
		static std::unique_ptr<Base> Create(Data::Type type, const Settings& settings,
			const StatusEffect::VisualSettings& visualSettings, const DeathRewardCallback& requestDeathReward);
	};

} // namespace Enemy
