#include "EnemyOverTime.h"
#include "../EnemySettings.h"

namespace Enemy {

	void OverTime::UpdateBehavior(float deltaTime) {
		MoveTowardPlayer(deltaTime);
	}

	Vector3 OverTime::GetModelScale() const {
		const float scaleMultiplier = GetSettings().GetTypeSettings(Data::Type::OverTime).scaleMultiplier;
		return { scaleMultiplier, scaleMultiplier, scaleMultiplier };
	}

	Vector3 OverTime::GetModelOffset() const {
		const float radius = GetSettings().GetTypeSettings(Data::Type::OverTime).movementColliderRadius;
		return { 0.0f, -radius, 0.0f };
	}

	Sphere OverTime::CreateMovementCollider() const {
		Sphere sphere;
		sphere.radius = GetSettings().GetTypeSettings(Data::Type::OverTime).movementColliderRadius;
		return sphere;
	}

	AABB OverTime::CreateHitCollider() const {
		const TypeSettings& settings = GetSettings().GetTypeSettings(Data::Type::OverTime);
		AABB aabb;
		aabb.min = settings.hitboxMin;
		aabb.max = settings.hitboxMax;
		return aabb;
	}
} // namespace Enemy
