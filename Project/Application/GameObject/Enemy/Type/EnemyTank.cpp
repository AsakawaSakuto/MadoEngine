#include "EnemyTank.h"
#include "../EnemySettings.h"

namespace Enemy {

	void Tank::UpdateBehavior(float deltaTime) {
		MoveTowardPlayer(deltaTime);
	}

	Vector3 Tank::GetModelScale() const {
		const float scaleMultiplier = GetSettings().GetTypeSettings(Data::Type::Tank).scaleMultiplier;
		return { scaleMultiplier, scaleMultiplier, scaleMultiplier };
	}

	Vector3 Tank::GetModelOffset() const {
		const float radius = GetSettings().GetTypeSettings(Data::Type::Tank).movementColliderRadius;
		return { 0.0f, -radius, 0.0f };
	}

	Sphere Tank::CreateMovementCollider() const {
		Sphere sphere;
		sphere.radius = GetSettings().GetTypeSettings(Data::Type::Tank).movementColliderRadius;
		return sphere;
	}

	AABB Tank::CreateHitCollider() const {
		const TypeSettings& settings = GetSettings().GetTypeSettings(Data::Type::Tank);
		AABB aabb;
		aabb.min = settings.hitboxMin;
		aabb.max = settings.hitboxMax;
		return aabb;
	}
} // namespace Enemy
