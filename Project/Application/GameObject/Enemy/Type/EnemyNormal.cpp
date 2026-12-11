#include "EnemyNormal.h"
#include "../EnemySettings.h"

namespace Enemy {

	void Normal::UpdateBehavior(float deltaTime) {
		MoveTowardPlayer(deltaTime);
	}

	Vector3 Normal::GetModelScale() const {
		const float scaleMultiplier = GetSettings().GetTypeSettings(Data::Type::Normal).scaleMultiplier;
		return { scaleMultiplier, scaleMultiplier, scaleMultiplier };
	}

	Vector3 Normal::GetModelOffset() const {
		const float radius = GetSettings().GetTypeSettings(Data::Type::Normal).movementColliderRadius;
		return { 0.0f, -radius, 0.0f };
	}

	Sphere Normal::CreateMovementCollider() const {
		Sphere sphere;
		sphere.radius = GetSettings().GetTypeSettings(Data::Type::Normal).movementColliderRadius;
		return sphere;
	}

	AABB Normal::CreateHitCollider() const {
		const TypeSettings& settings = GetSettings().GetTypeSettings(Data::Type::Normal);
		AABB aabb;
		aabb.min = settings.hitboxMin;
		aabb.max = settings.hitboxMax;
		return aabb;
	}
} // namespace Enemy
