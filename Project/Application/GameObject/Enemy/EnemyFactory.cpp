#include "EnemyFactory.h"
#include "Type/EnemyBoss.h"
#include "Type/EnemyNormal.h"
#include "Type/EnemyOverTime.h"
#include "Type/EnemyRunner.h"
#include "Type/EnemyTank.h"

namespace Enemy {

	std::unique_ptr<Base> Factory::Create(Data::Type type, const Settings& settings,
		const StatusEffect::VisualSettings& visualSettings, const DeathRewardCallback& requestDeathReward) {

		// 派生クラスの選択をFactoryへ集約して呼び出し元から具象型への依存を分離
		switch (type) {
		case Data::Type::Normal:
			return std::make_unique<Normal>(settings, visualSettings, requestDeathReward);
		case Data::Type::Runner:
			return std::make_unique<Runner>(settings, visualSettings, requestDeathReward);
		case Data::Type::Tank:
			return std::make_unique<Tank>(settings, visualSettings, requestDeathReward);
		case Data::Type::Boss:
			return std::make_unique<Boss>(settings, visualSettings, requestDeathReward);
		case Data::Type::OverTime:
			return std::make_unique<OverTime>(settings, visualSettings, requestDeathReward);
		}

		return nullptr;
	}

} // namespace Enemy
