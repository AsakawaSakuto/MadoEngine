#include "ColliderManager.h"
#include "Utility/Logger/Logger.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cfloat>
#include <cmath>
#include <type_traits>

#ifdef USE_IMGUI
#include "ImGuiHeaders.h"
#endif // USE_IMGUI

/// @brief Collider情報から現在座標を反映したShapeを取得
/// @param info 同期元Collider情報
/// @return 現在座標を反映したShape
static ColliderShape GetSyncedShape(const ColliderManager::ColliderInfo& info) {
    if (!info.pShape) return {};

    // 判定中に登録元Shapeを変更しないCopy上でPositionだけを同期
    ColliderShape syncedShape = *(info.pShape);
    if (info.pPosition) {
        std::visit([&info](auto& s) {
            if constexpr (requires { s.center; }) {
                s.center = *(info.pPosition);
            }
            }, syncedShape);
    }
    return syncedShape;
}

/// @brief 指定したShapeのcenterを座標に同期
/// @param shape 同期する形状
/// @param position 反映する座標
static void SyncShapeCenter(ColliderShape& shape, const Vector3& position) {
    std::visit([&position](auto& shapeActual) {
        if constexpr (requires { shapeActual.center; }) {
            shapeActual.center = position;
        }
        }, shape);
}

/// @brief コライダーの座標をShapeへ反映
/// @param info 同期するコライダー情報
static void SyncColliderShapePosition(ColliderManager::ColliderInfo& info) {
    if (!info.pPosition || !info.pShape) {
        return;
    }

    SyncShapeCenter(*(info.pShape), *(info.pPosition));
}

/// @brief 2点間を線形補間
/// @param start 開始座標
/// @param end 終了座標
/// @param t 補間率
/// @return 補間された座標
static Vector3 LerpVector3(const Vector3& start, const Vector3& end, float t) {
    return start + (end - start) * t;
}

/// @brief 点がAABB内にあるか判定
/// @param point 判定する点
/// @param min AABBの最小座標
/// @param max AABBの最大座標
/// @return 点がAABB内にあればtrue
static bool IsPointInsideAABB(const Vector3& point, const Vector3& min, const Vector3& max) {
    return point.x >= min.x && point.x <= max.x &&
        point.y >= min.y && point.y <= max.y &&
        point.z >= min.z && point.z <= max.z;
}

/// @brief SphereがAABBの上面上を移動しているか判定
/// @param relativeStart AABB基準の開始座標
/// @param relativeEnd AABB基準の終了座標
/// @param aabb 対象AABB
/// @param radius Sphere半径
/// @return 上面移動として扱える場合はtrue
static bool IsSphereMovingOnAABBTop(const Vector3& relativeStart, const Vector3& relativeEnd, const AABB& aabb, float radius) {
    static constexpr float kTopTolerance = 0.08f;
    float topCenterY = aabb.max.y + radius;
    return relativeStart.y >= topCenterY - kTopTolerance &&
        relativeEnd.y >= topCenterY - kTopTolerance;
}

/// @brief SphereがAABB上面に乗っている状態か判定
/// @param center Sphere中心
/// @param radius Sphere半径
/// @param aabbMin AABB最小座標
/// @param aabbMax AABB最大座標
/// @return 上面接触として扱える場合はtrue
static bool IsSphereOnAABBTop(const Vector3& center, float radius, const Vector3& aabbMin, const Vector3& aabbMax) {
    static constexpr float kTopTolerance = 0.08f;
    float closestX = std::clamp(center.x, aabbMin.x, aabbMax.x);
    float closestZ = std::clamp(center.z, aabbMin.z, aabbMax.z);
    float dx = center.x - closestX;
    float dz = center.z - closestZ;
    float bottomY = center.y - radius;

    return center.y >= aabbMax.y &&
        bottomY >= aabbMax.y - kTopTolerance &&
        bottomY <= aabbMax.y + kTopTolerance &&
        dx * dx + dz * dz <= radius * radius;
}

/// @brief AABB側面の接触を歩行用の継ぎ目として無視できるか判定
/// @param center Sphere中心
/// @param radius Sphere半径
/// @param aabbMax AABB最大座標
/// @return 側面押し戻しを無視できる場合はtrue
static bool CanIgnoreAABBSideSeam(const Vector3& center, float radius, const Vector3& aabbMax) {
    static constexpr float kSeamTolerance = 0.12f;
    float bottomY = center.y - radius;
    return bottomY >= aabbMax.y - kSeamTolerance;
}

/// @brief AABB内部に入ったSphereを最も近い面から押し出し
/// @param center Sphere中心
/// @param radius Sphere半径
/// @param aabbMin AABB最小座標
/// @param aabbMax AABB最大座標
/// @param outPushDir 押し戻し方向の出力先
/// @param outPenetration 押し戻し量の出力先
static void CalcSphereInsideAABBPush(const Vector3& center, float radius, const Vector3& aabbMin, const Vector3& aabbMax, Vector3& outPushDir, float& outPenetration) {
    static constexpr float kSkinWidth = 0.001f;

    // AABB内部から最短距離で抜けられる面を押し出し方向として選択
    float nearest = center.x - aabbMin.x;
    outPushDir = { -1.0f, 0.0f, 0.0f };

    float distance = aabbMax.x - center.x;
    if (distance < nearest) {
        nearest = distance;
        outPushDir = { 1.0f, 0.0f, 0.0f };
    }

    distance = center.y - aabbMin.y;
    if (distance < nearest) {
        nearest = distance;
        outPushDir = { 0.0f, -1.0f, 0.0f };
    }

    distance = aabbMax.y - center.y;
    if (distance < nearest) {
        nearest = distance;
        outPushDir = { 0.0f, 1.0f, 0.0f };
    }

    distance = center.z - aabbMin.z;
    if (distance < nearest) {
        nearest = distance;
        outPushDir = { 0.0f, 0.0f, -1.0f };
    }

    distance = aabbMax.z - center.z;
    if (distance < nearest) {
        nearest = distance;
        outPushDir = { 0.0f, 0.0f, 1.0f };
    }

    outPenetration = nearest + radius + kSkinWidth;
}

struct SweptAABBHit {
    bool isHit = false;
    float entryTime = 1.0f;
    float exitTime = 1.0f;
};

/// @brief 移動する点とAABBの連続衝突判定
/// @param start 点の開始座標
/// @param end 点の終了座標
/// @param min AABBの最小座標
/// @param max AABBの最大座標
/// @return 衝突時刻を含む判定結果
static SweptAABBHit SweepPointAABB(const Vector3& start, const Vector3& end, const Vector3& min, const Vector3& max) {
    SweptAABBHit result;
    if (IsPointInsideAABB(start, min, max)) {
        return result;
    }

    Vector3 move = end - start;
    float entryTime = 0.0f;
    float exitTime = 1.0f;
    static constexpr float kEpsilon = 0.0001f;

    // 各軸の進入・退出時刻が重なる区間から最初の衝突時刻を算出
    for (int axis = 0; axis < 3; ++axis) {
        float origin = start[axis];
        float direction = move[axis];
        float axisMin = min[axis];
        float axisMax = max[axis];

        if (std::abs(direction) < kEpsilon) {
            if (origin < axisMin || origin > axisMax) {
                return result;
            }
            continue;
        }

        float t1 = (axisMin - origin) / direction;
        float t2 = (axisMax - origin) / direction;
        if (t1 > t2) {
            std::swap(t1, t2);
        }

        entryTime = std::max(entryTime, t1);
        exitTime = std::min(exitTime, t2);
        if (entryTime > exitTime) {
            return result;
        }
    }

    if (entryTime < 0.0f || entryTime > 1.0f) {
        return result;
    }

    result.isHit = true;
    result.entryTime = std::clamp(entryTime, 0.0f, 1.0f);
    result.exitTime = std::clamp(exitTime, 0.0f, 1.0f);
    return result;
}

/// @brief SphereとAABBの連続衝突判定
/// @param sphereInfo Sphereのコライダー情報
/// @param aabbInfo AABBのコライダー情報
/// @param hitTime 衝突時刻の出力先
/// @return 連続衝突していればtrue
static bool CheckSweptSphereAABB(ColliderManager::ColliderInfo& sphereInfo, ColliderManager::ColliderInfo& aabbInfo, float& hitTime) {
    if (!sphereInfo.hasPreviousPosition || !aabbInfo.hasPreviousPosition ||
        !sphereInfo.pPosition || !aabbInfo.pPosition ||
        !sphereInfo.pShape || !aabbInfo.pShape) {
        return false;
    }

    const Sphere& sphere = std::get<Sphere>(*(sphereInfo.pShape));
    const AABB& aabb = std::get<AABB>(*(aabbInfo.pShape));
    Vector3 radius = { sphere.radius, sphere.radius, sphere.radius };

    Vector3 relativeStart = sphereInfo.previousPosition - aabbInfo.previousPosition;
    Vector3 relativeEnd = *(sphereInfo.pPosition) - *(aabbInfo.pPosition);

    // 歩行中の上面接触を壁への連続衝突として扱わないため除外
    if (IsSphereMovingOnAABBTop(relativeStart, relativeEnd, aabb, sphere.radius)) {
        return false;
    }

    // Sphere半径分AABBを拡張して相対移動する点として連続判定
    SweptAABBHit hit = SweepPointAABB(relativeStart, relativeEnd, aabb.min - radius, aabb.max + radius);
    if (!hit.isHit) {
        return false;
    }

    hitTime = hit.entryTime;
    return true;
}

/// @brief Sphere中心からSlope上面までの法線方向距離を計算
/// @param center Sphere中心座標
/// @param slope 対象Slope
/// @param samplePoint 高さを取得するXZ座標
/// @return Slope上面の法線方向距離
static float CalcSphereSlopeTopSignedDistance(const Vector3& center, const Slope& slope, const Vector3& samplePoint) {
    Vector3 normal = Collision::Detail::GetSlopeTopNormal(slope);
    float surfaceY = Collision::Detail::GetSlopeSurfaceY(slope, samplePoint);
    Vector3 planePoint = { samplePoint.x, surfaceY, samplePoint.z };
    return Math::Dot(center - planePoint, normal);
}

/// @brief SphereがSlope上面に接地しているかを法線方向距離で判定
/// @param sphere 対象Sphere
/// @param slope 対象Slope
/// @param center Sphere中心座標
/// @param xzMargin XZ範囲に追加する余白
/// @param belowTolerance Slope上面より下側に許容する距離
/// @param aboveTolerance Slope上面より上側に許容する距離
/// @return Slope上面に接地していればtrue
static bool IsSphereTouchingSlopeTop(const Sphere& sphere, const Slope& slope, const Vector3& center, float xzMargin, float belowTolerance = 0.08f, float aboveTolerance = 0.08f) {
    if (!Collision::Detail::IsInsideSlopeXZ(slope, center, xzMargin)) {
        return false;
    }

    float signedDistance = CalcSphereSlopeTopSignedDistance(center, slope, center);
    return signedDistance >= -belowTolerance && signedDistance <= sphere.radius + aboveTolerance;
}

/// @brief Slope上面にSphereを接地させる中心Y座標を取得
/// @param sphere 対象Sphere
/// @param slope 対象Slope
/// @param samplePoint 高さを取得するXZ座標
/// @return Sphere中心のY座標
static float CalcSlopeTopSupportCenterY(const Sphere& sphere, const Slope& slope, const Vector3& samplePoint) {
    Vector3 normal = Collision::Detail::GetSlopeTopNormal(slope);
    float normalY = std::max(normal.y, 0.0001f);
    float surfaceY = Collision::Detail::GetSlopeSurfaceY(slope, samplePoint);
    return surfaceY + sphere.radius / normalY;
}

/// @brief Slope上面の法線方向にSphereを押し出すベクトルを取得
/// @param center Sphere中心座標
/// @param radius Sphere半径
/// @param slope 対象Slope
/// @param outPushVec 押し出しベクトル
/// @return 押し出し可能であればtrue
static bool TryGetSlopeTopPushVector(const Vector3& center, float radius, const Slope& slope, Vector3& outPushVec) {
    static constexpr float kSkinWidth = 0.001f;
    Vector3 worldMin = slope.GetMinWorld();
    Vector3 worldMax = slope.GetMaxWorld();

    // Slope境界付近でも上面法線との距離を測れるようXZ座標を範囲内へ制限
    Vector3 samplePoint = {
        std::clamp(center.x, worldMin.x, worldMax.x),
        center.y,
        std::clamp(center.z, worldMin.z, worldMax.z)
    };

    if (!Collision::Detail::IsInsideSlopeXZ(slope, center, radius * 0.25f)) {
        return false;
    }

    Vector3 normal = Collision::Detail::GetSlopeTopNormal(slope);
    float signedDistance = CalcSphereSlopeTopSignedDistance(center, slope, samplePoint);
    if (signedDistance < -radius || signedDistance > radius) {
        return false;
    }

    float penetration = radius - signedDistance + kSkinWidth;
    if (penetration <= 0.0f) {
        return false;
    }

    outPushVec = normal * penetration;
    return true;
}

/// @brief Slope側面の接触を歩行用の継ぎ目として無視できるか判定
/// @param center Sphere中心
/// @param radius Sphere半径
/// @param slope 対象Slope
/// @param samplePoint 高さを取得する座標
/// @return 側面押し戻しを無視できる場合はtrue
static bool CanIgnoreSlopeSideSeam(const Vector3& center, float radius, const Slope& slope, const Vector3& samplePoint) {
    static constexpr float kSeamTolerance = 0.12f;
    Sphere sphere;
    sphere.radius = radius;
    float supportCenterY = CalcSlopeTopSupportCenterY(sphere, slope, samplePoint);
    return center.y >= supportCenterY - kSeamTolerance;
}

/// @brief 線形の符号付き距離が非負となる範囲へ探索区間を制限
/// @param distance 区間基準点での符号付き距離
/// @param speed 時刻あたりの距離変化
/// @param first 区間開始時刻の入出力先
/// @param last 区間終了時刻の入出力先
/// @return 区間が残る場合はtrue
static bool ClipNonNegativeDistance(float distance, float speed, float& first, float& last) {
    if (speed > 0.0f) {
        first = std::max(first, -distance / speed);
    } else if (speed < 0.0f) {
        last = std::min(last, -distance / speed);
    } else if (distance < 0.0f) {
        return false;
    }

    return first <= last;
}

/// @brief SphereがSlopeの側面へ進入する時刻を取得
/// @param sphereInfo Sphereのコライダー情報
/// @param slopeInfo Slopeのコライダー情報
/// @param hitTime 衝突時刻の出力先
/// @return 側面に進入する場合はtrue
static bool CheckSweptSphereSlope(const ColliderManager::ColliderInfo& sphereInfo, const ColliderManager::ColliderInfo& slopeInfo, float& hitTime) {
    if (!sphereInfo.hasPreviousPosition || !slopeInfo.hasPreviousPosition ||
        !sphereInfo.pPosition || !slopeInfo.pPosition ||
        !sphereInfo.pShape || !slopeInfo.pShape) {
        return false;
    }

    Sphere sphere = std::get<Sphere>(*(sphereInfo.pShape));
    Slope slope = std::get<Slope>(*(slopeInfo.pShape));

    // Slopeの移動を相対座標に含め、上面から側面へ抜ける移動は既存の接地処理へ委譲
    slope.center = {};
    const Vector3 start = sphereInfo.previousPosition - slopeInfo.previousPosition;
    const Vector3 end = *(sphereInfo.pPosition) - *(slopeInfo.pPosition);
    const Vector3 move = end - start;
    if (Collision::Detail::IsInsideSlopeXZ(slope, start)) {
        return false;
    }

    sphere.center = end;
    const Vector3 min = slope.GetMinWorld();
    const Vector3 max = slope.GetMaxWorld();
    const double radiusSq = static_cast<double>(sphere.radius) * sphere.radius;
    const auto closestXZ = [&min, &max](const Vector3& point) -> Vector3 {
        return { std::clamp(point.x, min.x, max.x), 0.0f, std::clamp(point.z, min.z, max.z) };
    };

    // XZ境界で区切ると最近接点の移動が区間内で線形になり、面と角を同じ二次式で判定可能
    std::array<float, 6> times = { 0.0f, 1.0f };
    size_t timeCount = 2;
    for (const size_t axis : { 0u, 2u }) {
        if (move[axis] == 0.0f) continue;
        for (const float boundary : { min[axis], max[axis] }) {
            const float time = (boundary - start[axis]) / move[axis];
            if (time > 0.0f && time < 1.0f) times[timeCount++] = time;
        }
    }
    std::sort(times.begin(), times.begin() + timeCount);

    for (size_t i = 1; i < timeCount; ++i) {
        const float segmentStart = times[i - 1];
        const float duration = times[i] - segmentStart;
        if (duration <= 0.0f) continue;
        const Vector3 from = LerpVector3(start, end, segmentStart);
        const Vector3 to = LerpVector3(start, end, times[i]);
        const Vector3 closestFrom = closestXZ(from);
        const Vector3 closestTo = closestXZ(to);
        const Vector3 offset = { from.x - closestFrom.x, 0.0f, from.z - closestFrom.z };
        const Vector3 offsetDelta = { to.x - closestTo.x - offset.x, 0.0f, to.z - closestTo.z - offset.z };
        const double deltaX = offsetDelta.x;
        const double deltaZ = offsetDelta.z;
        const double a = deltaX * deltaX + deltaZ * deltaZ;
        const double b = offset.x * deltaX + offset.z * deltaZ;
        if (a <= 0.0 || b >= 0.0) continue;

        // 区間の最近接点を基準に半径との交差を求め、端点間の短い接触も検出
        const double closestTime = -b / a;
        const double cross = offset.x * deltaZ - offset.z * deltaX;
        const double contactRangeSq = (radiusSq - cross * cross / a) / a;
        if (contactRangeSq <= 0.0) continue;
        float first = std::max(0.0f, static_cast<float>(closestTime - std::sqrt(contactRangeSq)));
        float last = std::min(1.0f, static_cast<float>(closestTime));
        if (first > last) continue;

        // 球中心が垂直側面の高さにある間だけを対象にし、上面とその縁への着地は既存処理へ委譲
        const float sideTopFrom = Collision::Detail::GetSlopeSurfaceY(slope, closestFrom);
        const float sideTopTo = Collision::Detail::GetSlopeSurfaceY(slope, closestTo);
        const float moveY = to.y - from.y;
        if (!ClipNonNegativeDistance(from.y - min.y, moveY, first, last) ||
            !ClipNonNegativeDistance(sideTopFrom - from.y, sideTopTo - sideTopFrom - moveY, first, last)) {
            continue;
        }

        const Vector3 contact = LerpVector3(closestFrom, closestTo, first);
        const Vector3 center = LerpVector3(from, to, first);
        if (CanIgnoreSlopeSideSeam(center, sphere.radius, slope, contact)) continue;

        // 同じ側の外で重なって止まる通常移動は、壁に沿う移動量を保てる既存の押し出しへ委譲
        Vector3 outward = offset + offsetDelta * first;
        if (outward.LengthSq() == 0.0f) outward = -offsetDelta;
        if (!Collision::Detail::IsInsideSlopeXZ(slope, end) &&
            Math::Dot(end - contact, outward) > 0.0f && Collision::IsHit(sphere, slope)) {
            return false;
        }

        hitTime = segmentStart + duration * first;
        return true;
    }

    return false;
}

/// @brief SphereとSlopeの重なりを解消
/// @param sphereInfo Sphereコライダー情報
/// @param slopeInfo Slopeコライダー情報
/// @param factorSphere Sphereへ適用する移動比率
/// @param factorSlope Slopeへ適用する移動比率
static void ResolveSphereSlope(ColliderManager::ColliderInfo& sphereInfo, ColliderManager::ColliderInfo& slopeInfo, float factorSphere, float factorSlope) {
    auto& sphere = std::get<Sphere>(*(sphereInfo.pShape));
    auto& slope = std::get<Slope>(*(slopeInfo.pShape));

    Vector3 worldMin = slope.GetMinWorld();
    Vector3 worldMax = slope.GetMaxWorld();
    Vector3 center = *(sphereInfo.pPosition);
    float radius = sphere.radius;
    static constexpr float kSkinWidth = 0.001f;

    // Sphere半径を含むSlope外接範囲外では押し戻し不要
    if (center.x < worldMin.x - radius || center.x > worldMax.x + radius ||
        center.y < worldMin.y - radius || center.y > worldMax.y + radius ||
        center.z < worldMin.z - radius || center.z > worldMax.z + radius) {
        return;
    }

    bool insideXZ = Collision::Detail::IsInsideSlopeXZ(slope, center);

    // 上面との重なりを側面より優先して法線方向へ解消
    Vector3 topPushVec = { 0.0f, 0.0f, 0.0f };
    if (center.y + radius >= worldMin.y && TryGetSlopeTopPushVector(center, radius, slope, topPushVec)) {
        *(sphereInfo.pPosition) = *(sphereInfo.pPosition) + topPushVec * factorSphere;
        *(slopeInfo.pPosition) = *(slopeInfo.pPosition) - topPushVec * factorSlope;
        return;
    }

    float closestX = std::clamp(center.x, worldMin.x, worldMax.x);
    float closestZ = std::clamp(center.z, worldMin.z, worldMax.z);
    Vector3 closestXZ = { closestX, center.y, closestZ };
    float sideTopY = Collision::Detail::GetSlopeSurfaceY(slope, closestXZ);
    Vector3 closestPoint = {
        closestX,
        std::clamp(center.y, worldMin.y, sideTopY),
        closestZ
    };

    if (!insideXZ && CanIgnoreSlopeSideSeam(center, radius, slope, closestXZ)) {
        return;
    }

    Vector3 diff = center - closestPoint;
    float distanceSq = diff.LengthSq();
    if (distanceSq > radius * radius) {
        return;
    }

    Vector3 pushDir = { 0.0f, 0.0f, 0.0f };
    float penetration = 0.0f;

    // XZ内部では最短の側面、外部では最近接点から水平方向へ押し出し
    if (insideXZ) {
        float distMinX = center.x - worldMin.x;
        float distMaxX = worldMax.x - center.x;
        float distMinZ = center.z - worldMin.z;
        float distMaxZ = worldMax.z - center.z;
        float nearest = distMinX;
        pushDir = { -1.0f, 0.0f, 0.0f };

        if (distMaxX < nearest) {
            nearest = distMaxX;
            pushDir = { 1.0f, 0.0f, 0.0f };
        }
        if (distMinZ < nearest) {
            nearest = distMinZ;
            pushDir = { 0.0f, 0.0f, -1.0f };
        }
        if (distMaxZ < nearest) {
            nearest = distMaxZ;
            pushDir = { 0.0f, 0.0f, 1.0f };
        }

        penetration = nearest + radius + kSkinWidth;
    } else if (distanceSq > 0.0001f) {
        float distance = std::sqrt(distanceSq);
        penetration = radius - distance + kSkinWidth;
        Vector3 horizontalDiff = { diff.x, 0.0f, diff.z };
        float horizontalLength = horizontalDiff.Length();
        if (horizontalLength > 0.0001f) {
            pushDir = horizontalDiff / horizontalLength;
        }
    }

    if (penetration > 0.0f && pushDir.LengthSq() > 0.0001f) {
        Vector3 pushVec = pushDir * penetration;
        *(sphereInfo.pPosition) = *(sphereInfo.pPosition) + pushVec * factorSphere;
        *(slopeInfo.pPosition) = *(slopeInfo.pPosition) - pushVec * factorSlope;
    }
}

const std::vector<std::string>* ColliderManager::FindColliderNames(CollisionTag tag) const {
    auto it = colliderNamesByTag_.find(tag);
    if (it == colliderNamesByTag_.end()) {
        return nullptr;
    }

    return &it->second;
}

/// @brief 最小最大座標から検索用AABBを作成
/// @param min 最小座標
/// @param max 最大座標
/// @return 作成したAABB
static AABB MakeWorldBounds(const Vector3& min, const Vector3& max) {
    AABB bounds;
    bounds.center = { 0.0f, 0.0f, 0.0f };
    bounds.min = min;
    bounds.max = max;
    return bounds;
}

/// @brief AABBの交差判定
/// @param a AABB
/// @param b AABB
/// @return 交差していればtrue
static bool IsBoundsIntersect(const AABB& a, const AABB& b) {
    const Vector3 aMin = a.GetMinWorld();
    const Vector3 aMax = a.GetMaxWorld();
    const Vector3 bMin = b.GetMinWorld();
    const Vector3 bMax = b.GetMaxWorld();

    return aMin.x <= bMax.x && aMax.x >= bMin.x &&
        aMin.y <= bMax.y && aMax.y >= bMin.y &&
        aMin.z <= bMax.z && aMax.z >= bMin.z;
}

/// @brief OBBの外接AABBを作成
/// @param obb 対象OBB
/// @return 外接AABB
static AABB MakeOBBBounds(const OBB& obb) {
    Vector3 min = { FLT_MAX, FLT_MAX, FLT_MAX };
    Vector3 max = { -FLT_MAX, -FLT_MAX, -FLT_MAX };

    // 回転後の8頂点を包含するワールド空間AABBを構築
    for (int x = 0; x < 2; ++x) {
        for (int y = 0; y < 2; ++y) {
            for (int z = 0; z < 2; ++z) {
                const Vector3 local = {
                    [&]() {
                        if (x == 0) {
                            return (obb.min.x);
                        } else {
                            return (obb.max.x);
                        }
                    }(),
                    [&]() {
                        if (y == 0) {
                            return (obb.min.y);
                        } else {
                            return (obb.max.y);
                        }
                    }(),
                    [&]() {
                        if (z == 0) {
                            return (obb.min.z);
                        } else {
                            return (obb.max.z);
                        }
                    }()
                };
                const Vector3 world = {
                    obb.center.x + obb.orientation[0].x * local.x + obb.orientation[1].x * local.y + obb.orientation[2].x * local.z,
                    obb.center.y + obb.orientation[0].y * local.x + obb.orientation[1].y * local.y + obb.orientation[2].y * local.z,
                    obb.center.z + obb.orientation[0].z * local.x + obb.orientation[1].z * local.y + obb.orientation[2].z * local.z
                };
                min.x = std::min(min.x, world.x);
                min.y = std::min(min.y, world.y);
                min.z = std::min(min.z, world.z);
                max.x = std::max(max.x, world.x);
                max.y = std::max(max.y, world.y);
                max.z = std::max(max.z, world.z);
            }
        }
    }

    return MakeWorldBounds(min, max);
}

void ColliderManager::AddColliderNameToTag(CollisionTag tag, const std::string& name) {
    auto& names = colliderNamesByTag_[tag];
    if (std::find(names.begin(), names.end(), name) != names.end()) {
        return;
    }

    names.push_back(name);
}

void ColliderManager::RemoveColliderNameFromTag(CollisionTag tag, const std::string& name) {
    auto it = colliderNamesByTag_.find(tag);
    if (it == colliderNamesByTag_.end()) {
        return;
    }

    auto& names = it->second;
    names.erase(std::remove(names.begin(), names.end(), name), names.end());

    // 空の索引を残さずタグ未登録状態をFind結果へ反映
    if (names.empty()) {
        colliderNamesByTag_.erase(it);
    }
}

void ColliderManager::RegisterCollider(const std::string& name, CollisionTag tag, ColliderShape* pShape, Vector3* pPos, float weight, CollisionCallback callback, const bool* pIsActive) {
    auto existing = colliders_.find(name);

    // 同名更新時に旧タグ側の逆引きだけが残る状態を防止
    if (existing != colliders_.end()) {
        RemoveColliderNameFromTag(existing->second.tag, name);
    }

    ColliderInfo info;
    info.actorName = name;
    info.tag = tag;
    info.pShape = pShape;
    info.pPosition = pPos;
    info.pIsActive = pIsActive;
    info.onHit = callback;
    info.weight = weight;
    if (pPos) {
        info.previousPosition = *pPos;
        info.hasPreviousPosition = true;
    }

    colliders_[name] = info;
    AddColliderNameToTag(tag, name);
    MarkStaticTerrainBVHDirtyIfNeeded(tag);
#ifdef _DEBUG
    Logger::Output("コライダー登録 : " + name + " (タグ : " + CollisionTagToString(tag) + ")", Logger::Level::Application);
#endif
}

void ColliderManager::RemoveCollider(const std::string& name) {
    auto it = colliders_.find(name);
    if (it != colliders_.end()) {
        const CollisionTag removedTag = it->second.tag;
        RemoveColliderNameFromTag(it->second.tag, name);
        colliders_.erase(it);
        MarkStaticTerrainBVHDirtyIfNeeded(removedTag);
        Logger::Output("コライダー削除 : " + name, Logger::Level::Application);
    } else {
        Logger::Output("コライダー削除失敗 : " + name + " が見つかりません", Logger::Level::Warning);
    }
}

void ColliderManager::ResetPreviousPosition(const std::string& name) {
    const auto it = colliders_.find(name);
    if (it == colliders_.end() || !it->second.pPosition) {
        return;
    }

    // 再配置直後の通常移動から連続衝突判定を再開できるよう開始座標を確定
    it->second.previousPosition = *(it->second.pPosition);
    it->second.hasPreviousPosition = true;
}

void ColliderManager::RemoveColliderAll() {
    colliders_.clear();
    colliderNamesByTag_.clear();
    staticTerrainBVH_.Clear();
    staticTerrainEntries_.clear();
    bvhQueryResults_.clear();
    isStaticTerrainBVHDirty_ = true;
    Logger::Output("すべてのコライダーを削除しました", Logger::Level::Application);
}

void ColliderManager::RegisterCollisionPair(CollisionTag tagA, CollisionTag tagB, bool enableResolve) {
    RegisterCollisionPair(tagA, tagB, CollisionPairSetting{ enableResolve, false });
}

void ColliderManager::RegisterCollisionPair(CollisionTag tagA, CollisionTag tagB, const CollisionPairSetting& setting) {
    matrix_[tagA][tagB] = { true, setting.enableResolve, setting.enableCCD };
    matrix_[tagB][tagA] = { true, setting.enableResolve, setting.enableCCD };
    Logger::Output(
        "衝突ペア登録 : " + CollisionTagToString(tagA) + " <-> " + CollisionTagToString(tagB) +
        " (押し出し : " + ([&]() {
            if (setting.enableResolve) {
                return ("有効");
            } else {
                return ("無効");
            }
        }()) +
        ", CCD : " + ([&]() {
            if (setting.enableCCD) {
                return ("有効");
            } else {
                return ("無効");
            }
        }()) + ")",
        Logger::Level::Application
    );
}

void ColliderManager::RegisterCollisionPair(CollisionTag tagA, CollisionTag tagB, bool enableResolve, bool enableCCD) {
    RegisterCollisionPair(tagA, tagB, CollisionPairSetting{ enableResolve, enableCCD });
}

void ColliderManager::SyncPositions() {
    for (auto& [name, info] : colliders_) {

        // 未使用Pool枠は形状同期から除外し、再有効化まで前回座標を無効化
        if (!info.IsActive()) {
            info.hasPreviousPosition = false;
            continue;
        }
        SyncColliderShapePosition(info);
    }
}

bool ColliderManager::CheckVariantCollision(const ColliderShape& shapeA, const ColliderShape& shapeB) {
    ++profileStats_.narrowPhaseCount;
    const bool isSphereSlope =
        (std::holds_alternative<Sphere>(shapeA) && std::holds_alternative<Slope>(shapeB)) ||
        (std::holds_alternative<Slope>(shapeA) && std::holds_alternative<Sphere>(shapeB));
    if (isSphereSlope) {
        ++profileStats_.sphereSlopeNarrowPhaseCount;
    }

    // Shapeの並び順に依存しないよう利用可能なIsHit Overloadを双方向に解決
    return std::visit([](auto&& typeA, auto&& typeB) -> bool {
        if constexpr (requires { Collision::IsHit(typeA, typeB); }) return Collision::IsHit(typeA, typeB);
        else if constexpr (requires { Collision::IsHit(typeB, typeA); }) return Collision::IsHit(typeB, typeA);
        else return false;
        }, shapeA, shapeB);
}

bool ColliderManager::TryGetColliderBounds(const ColliderInfo& info, AABB& outBounds) const {
    if (!info.pShape) {
        return false;
    }

    ColliderShape syncedShape = GetSyncedShape(info);

    // BVHへ登録できるよう各Shapeを包含するワールド空間AABBへ統一
    return std::visit([&outBounds](auto&& shape) -> bool {
        using ShapeType = std::decay_t<decltype(shape)>;
        if constexpr (std::is_same_v<ShapeType, AABB>) {
            outBounds = MakeWorldBounds(shape.GetMinWorld(), shape.GetMaxWorld());
            return true;
        } else if constexpr (std::is_same_v<ShapeType, Sphere>) {
            const Vector3 radius = { shape.radius, shape.radius, shape.radius };
            outBounds = MakeWorldBounds(shape.center - radius, shape.center + radius);
            return true;
        } else if constexpr (std::is_same_v<ShapeType, Slope>) {
            outBounds = MakeWorldBounds(shape.GetMinWorld(), shape.GetMaxWorld());
            return true;
        } else if constexpr (std::is_same_v<ShapeType, OBB>) {
            outBounds = MakeOBBBounds(shape);
            return true;
        } else if constexpr (std::is_same_v<ShapeType, OvalSphere>) {
            const Vector3 radius = {
                std::abs(shape.radius.x),
                std::abs(shape.radius.y),
                std::abs(shape.radius.z)
            };
            outBounds = MakeWorldBounds(shape.center - radius, shape.center + radius);
            return true;
        } else if constexpr (std::is_same_v<ShapeType, Circle>) {
            const Vector3 radius = { shape.radius, shape.radius, shape.radius };
            outBounds = MakeWorldBounds(shape.center - radius, shape.center + radius);
            return true;
        } else if constexpr (std::is_same_v<ShapeType, Segment>) {
            const Vector3 end = shape.origin + shape.diff;
            outBounds = MakeWorldBounds(
                {
                    std::min(shape.origin.x, end.x),
                    std::min(shape.origin.y, end.y),
                    std::min(shape.origin.z, end.z)
                },
                {
                    std::max(shape.origin.x, end.x),
                    std::max(shape.origin.y, end.y),
                    std::max(shape.origin.z, end.z)
                }
            );
            return true;
        } else if constexpr (std::is_same_v<ShapeType, Line>) {
            outBounds = MakeWorldBounds(
                {
                    std::min(shape.start.x, shape.end.x),
                    std::min(shape.start.y, shape.end.y),
                    std::min(shape.start.z, shape.end.z)
                },
                {
                    std::max(shape.start.x, shape.end.x),
                    std::max(shape.start.y, shape.end.y),
                    std::max(shape.start.z, shape.end.z)
                }
            );
            return true;
        } else {
            return false;
        }
    }, syncedShape);
}

bool ColliderManager::IsStaticTerrainTag(CollisionTag tag) const {
    return tag == CollisionTag::MapBlock || tag == CollisionTag::MapSlope;
}

bool ColliderManager::ShouldUseStaticTerrainBVH(CollisionTag tagA, CollisionTag tagB) const {
    return IsStaticTerrainTag(tagA) != IsStaticTerrainTag(tagB);
}

void ColliderManager::MarkStaticTerrainBVHDirtyIfNeeded(CollisionTag tag) {
    if (IsStaticTerrainTag(tag)) {
        isStaticTerrainBVHDirty_ = true;
    }
}

void ColliderManager::RebuildStaticTerrainBVHIfNeeded() {
    if (!isStaticTerrainBVHDirty_) {
        return;
    }

    staticTerrainEntries_.clear();
    staticTerrainEntries_.reserve(colliders_.size());

    // 頻繁に動かない地形だけをBVHへ集約して動的Colliderの探索量を削減
    for (const auto& [name, info] : colliders_) {
        if (!IsStaticTerrainTag(info.tag)) {
            continue;
        }

        AABB bounds;
        if (!TryGetColliderBounds(info, bounds)) {
            continue;
        }

        StaticBVH::Entry entry;
        entry.colliderName = name;
        entry.bounds = bounds;
        staticTerrainEntries_.push_back(entry);
    }

    staticTerrainBVH_.Build(staticTerrainEntries_);
    profileStats_.staticBVHColliderCount = static_cast<uint32_t>(staticTerrainBVH_.GetEntryCount());
    profileStats_.staticBVHNodeCount = static_cast<uint32_t>(staticTerrainBVH_.GetNodeCount());
    isStaticTerrainBVHDirty_ = false;
}

void ColliderManager::QueryStaticTerrainBVH(const AABB& bounds, CollisionTag targetTag, std::vector<const std::string*>& outCandidates) {
    RebuildStaticTerrainBVHIfNeeded();
    staticTerrainBVH_.Query(bounds, outCandidates);
    ++profileStats_.bvhQueryCount;
    const std::vector<std::string>* targetNames = FindColliderNames(targetTag);
    if (targetNames) {
        profileStats_.nonBvhQueryCount += static_cast<uint32_t>(targetNames->size());
    }
    profileStats_.bvhCandidateCount += static_cast<uint32_t>(outCandidates.size());
}

bool ColliderManager::CheckSweptCollision(ColliderInfo& a, ColliderInfo& b, float& hitTime) {
    if (!a.pShape || !b.pShape || !a.pPosition || !b.pPosition) {
        return false;
    }

    bool isASphere = std::holds_alternative<Sphere>(*(a.pShape));
    bool isBSphere = std::holds_alternative<Sphere>(*(b.pShape));
    bool isAAABB = std::holds_alternative<AABB>(*(a.pShape));
    bool isBAABB = std::holds_alternative<AABB>(*(b.pShape));
    bool isASlope = std::holds_alternative<Slope>(*(a.pShape));
    bool isBSlope = std::holds_alternative<Slope>(*(b.pShape));

    // 実装済みのShape組み合わせだけを連続判定へ振り分け
    if ((isASphere && isBAABB) || (isAAABB && isBSphere)) {
        ColliderInfo& sphereInfo = [&]() -> ColliderInfo& {
            if (isASphere) {
                return (a);
            } else {
                return (b);
            }
        }();
        ColliderInfo& aabbInfo = [&]() -> ColliderInfo& {
            if (isASphere) {
                return (b);
            } else {
                return (a);
            }
        }();
        return CheckSweptSphereAABB(sphereInfo, aabbInfo, hitTime);
    }

    if ((isASphere && isBSlope) || (isASlope && isBSphere)) {
        ColliderInfo& sphereInfo = [&]() -> ColliderInfo& {
            if (isASphere) {
                return (a);
            } else {
                return (b);
            }
        }();
        ColliderInfo& slopeInfo = [&]() -> ColliderInfo& {
            if (isASphere) {
                return (b);
            } else {
                return (a);
            }
        }();
        return CheckSweptSphereSlope(sphereInfo, slopeInfo, hitTime);
    }

    return false;
}

void ColliderManager::ApplySweptCollision(ColliderInfo& a, ColliderInfo& b, float hitTime) {
    if (!a.pPosition || !b.pPosition || !a.hasPreviousPosition || !b.hasPreviousPosition) {
        return;
    }

    Vector3 moveA = *(a.pPosition) - a.previousPosition;
    Vector3 moveB = *(b.pPosition) - b.previousPosition;
    float relativeLength = (moveA - moveB).Length();
    float backstepTime = [&]() {
        if (relativeLength > 0.0001f) {
            return (0.001f / relativeLength);
        } else {
            return (0.0f);
        }
    }();
    float resolveTime = std::clamp(hitTime - backstepTime, 0.0f, 1.0f);

    *(a.pPosition) = LerpVector3(a.previousPosition, *(a.pPosition), resolveTime);
    *(b.pPosition) = LerpVector3(b.previousPosition, *(b.pPosition), resolveTime);
    SyncColliderShapePosition(a);
    SyncColliderShapePosition(b);
}

void ColliderManager::StorePreviousPositions() {

    // 未使用枠の座標をCCDの移動開始点として持ち越さないため有効枠だけを保存
    for (auto& [name, info] : colliders_) {
        if (!info.IsActive() || !info.pPosition) {
            info.hasPreviousPosition = false;
            continue;
        }

        info.previousPosition = *(info.pPosition);
        info.hasPreviousPosition = true;
    }
}

void ColliderManager::ResolveOverlap(ColliderInfo& a, ColliderInfo& b) {
    if (!a.pShape || !b.pShape || !a.pPosition || !b.pPosition) return;

    // WeightからMobilityを算出して相互の押し戻し比率を決定
    float mobilityA = 1.0f - std::clamp(a.weight, 0.0f, 1.0f);
    float mobilityB = 1.0f - std::clamp(b.weight, 0.0f, 1.0f);
    float totalMobility = mobilityA + mobilityB;

    // 双方 weight=1.0（完全固定）の場合は何もしない
    if (totalMobility <= 0.0f) return;

    float factorA = mobilityA / totalMobility;
    float factorB = mobilityB / totalMobility;

    // Sphere同士を可動性の比率に応じて衝突軸方向へ分離
    if (std::holds_alternative<Sphere>(*(a.pShape)) && std::holds_alternative<Sphere>(*(b.pShape))) {
        auto& sphereA = std::get<Sphere>(*(a.pShape));
        auto& sphereB = std::get<Sphere>(*(b.pShape));

        Vector3 diff = *(a.pPosition) - *(b.pPosition);
        float distanceSq = diff.x * diff.x + diff.y * diff.y + diff.z * diff.z;
        float radiusSum = sphereA.radius + sphereB.radius;

        if (distanceSq < radiusSum * radiusSum && distanceSq > 0.0001f) {
            float distance = std::sqrt(distanceSq);
            float penetration = radiusSum - distance;

            Vector3 pushDir = { diff.x / distance, diff.y / distance, diff.z / distance };

            // weight に応じた比率で押し戻す
            *(a.pPosition) = *(a.pPosition) + pushDir * (penetration * factorA);
            *(b.pPosition) = *(b.pPosition) - pushDir * (penetration * factorB);
        }
        return;
    }

    // AABB同士を貫通量が最小の軸だけで分離
    if (std::holds_alternative<AABB>(*(a.pShape)) && std::holds_alternative<AABB>(*(b.pShape))) {
        auto& aabbA = std::get<AABB>(*(a.pShape));
        auto& aabbB = std::get<AABB>(*(b.pShape));

        Vector3 aMin = aabbA.GetMinWorld();
        Vector3 aMax = aabbA.GetMaxWorld();
        Vector3 bMin = aabbB.GetMinWorld();
        Vector3 bMax = aabbB.GetMaxWorld();

        // 各軸のめり込み量を計算
        float overlapX = std::min(aMax.x, bMax.x) - std::max(aMin.x, bMin.x);
        float overlapY = std::min(aMax.y, bMax.y) - std::max(aMin.y, bMin.y);
        float overlapZ = std::min(aMax.z, bMax.z) - std::max(aMin.z, bMin.z);

        // すべての軸でめり込んでいる場合のみ押し戻す（CheckCollisionを通っているので基本true）
        if (overlapX > 0 && overlapY > 0 && overlapZ > 0) {

            // 境界ぴったりスナップによる再めり込みを防ぐための微小オフセット
            static constexpr float kSkinWidth = 0.001f;

            // 一番めり込みが浅い軸（最小移動ベクトル）を特定して押し戻す
            Vector3 pushVec = { 0,0,0 };
            if (overlapX < overlapY && overlapX < overlapZ) {
                if ((a.pPosition->x < b.pPosition->x)) {
                    pushVec.x = -(overlapX + kSkinWidth);
                } else {
                    pushVec.x = (overlapX + kSkinWidth);
                }
            } else if (overlapY < overlapX && overlapY < overlapZ) {
                if ((a.pPosition->y < b.pPosition->y)) {
                    pushVec.y = -(overlapY + kSkinWidth);
                } else {
                    pushVec.y = (overlapY + kSkinWidth);
                }
            } else {
                if ((a.pPosition->z < b.pPosition->z)) {
                    pushVec.z = -(overlapZ + kSkinWidth);
                } else {
                    pushVec.z = (overlapZ + kSkinWidth);
                }
            }

            *(a.pPosition) = *(a.pPosition) + pushVec * factorA;
            *(b.pPosition) = *(b.pPosition) - pushVec * factorB;
        }
        return;
    }

    // SphereとAABBの最近接点から押し戻し方向を決定
    bool isASphere = std::holds_alternative<Sphere>(*(a.pShape));
    bool isBAABB = std::holds_alternative<AABB>(*(b.pShape));
    bool isAAABB = std::holds_alternative<AABB>(*(a.pShape));
    bool isBSphere = std::holds_alternative<Sphere>(*(b.pShape));

    if ((isASphere && isBAABB) || (isAAABB && isBSphere)) {
        ColliderInfo& sphereInfo = [&]() -> ColliderInfo& {
            if (isASphere) {
                return (a);
            } else {
                return (b);
            }
        }();
        ColliderInfo& aabbInfo = [&]() -> ColliderInfo& {
            if (isASphere) {
                return (b);
            } else {
                return (a);
            }
        }();

        auto& sphere = std::get<Sphere>(*(sphereInfo.pShape));
        auto& aabb = std::get<AABB>(*(aabbInfo.pShape));

        Vector3 aabbMin = aabb.GetMinWorld();
        Vector3 aabbMax = aabb.GetMaxWorld();
        Vector3 center = *(sphereInfo.pPosition);
        static constexpr float kSkinWidth = 0.001f;

        if (IsSphereOnAABBTop(center, sphere.radius, aabbMin, aabbMax)) {
            float pushY = aabbMax.y + sphere.radius + kSkinWidth - center.y;
            if (pushY > 0.0f) {
                float factorSphere = [&]() {
                    if (isASphere) {
                        return (factorA);
                    } else {
                        return (factorB);
                    }
                }();
                float factorAabb = [&]() {
                    if (isASphere) {
                        return (factorB);
                    } else {
                        return (factorA);
                    }
                }();
                Vector3 pushVec = { 0.0f, pushY, 0.0f };
                *(sphereInfo.pPosition) = *(sphereInfo.pPosition) + pushVec * factorSphere;
                *(aabbInfo.pPosition) = *(aabbInfo.pPosition) - pushVec * factorAabb;
            }
            return;
        }

        // AABB上の、Sphereの中心に一番近い点（ClosestPoint）を求める
        Vector3 closestPoint = {
            std::clamp(center.x, aabbMin.x, aabbMax.x),
            std::clamp(center.y, aabbMin.y, aabbMax.y),
            std::clamp(center.z, aabbMin.z, aabbMax.z)
        };

        Vector3 diff = center - closestPoint;
        float distSq = diff.x * diff.x + diff.y * diff.y + diff.z * diff.z;

        // 中心がAABBの中に入り込んでしまっている（激しいめり込み）場合の特殊処理
        if (distSq <= 0.0001f) {
            Vector3 pushDir = { 0.0f, 0.0f, 0.0f };
            float penetration = 0.0f;
            CalcSphereInsideAABBPush(center, sphere.radius, aabbMin, aabbMax, pushDir, penetration);

            float factorSphere = [&]() {
                if (isASphere) {
                    return (factorA);
                } else {
                    return (factorB);
                }
            }();
            float factorAabb = [&]() {
                if (isASphere) {
                    return (factorB);
                } else {
                    return (factorA);
                }
            }();
            *(sphereInfo.pPosition) = *(sphereInfo.pPosition) + pushDir * (penetration * factorSphere);
            *(aabbInfo.pPosition) = *(aabbInfo.pPosition) - pushDir * (penetration * factorAabb);
            return;
        }

        if (distSq < sphere.radius * sphere.radius) {
            float distance = std::sqrt(distSq);
            float penetration = sphere.radius - distance + kSkinWidth;
            Vector3 pushDir = { diff.x / distance, diff.y / distance, diff.z / distance };

            if (std::abs(pushDir.y) < 0.25f && CanIgnoreAABBSideSeam(center, sphere.radius, aabbMax)) {
                return;
            }

            // weight に応じた比率で押し戻す（sphereInfo/aabbInfo が a/b のどちらかに対応）
            float factorSphere = [&]() {
                if (isASphere) {
                    return (factorA);
                } else {
                    return (factorB);
                }
            }();
            float factorAabb   = [&]() {
                if (isASphere) {
                    return (factorB);
                } else {
                    return (factorA);
                }
            }();
            *(sphereInfo.pPosition) = *(sphereInfo.pPosition) + pushDir * (penetration * factorSphere);
            *(aabbInfo.pPosition)   = *(aabbInfo.pPosition)   - pushDir * (penetration * factorAabb);
        }
        return;
    }

    // Slopeを静止地形としてSphere側だけを上面方向へ押し戻し
    bool isASlope = std::holds_alternative<Slope>(*(a.pShape));
    bool isBSlope = std::holds_alternative<Slope>(*(b.pShape));

    if ((isASphere && isBSlope) || (isASlope && isBSphere)) {
        ColliderInfo& sphereInfo = [&]() -> ColliderInfo& {
            if (isASphere) {
                return (a);
            } else {
                return (b);
            }
        }();
        ColliderInfo& slopeInfo = [&]() -> ColliderInfo& {
            if (isASphere) {
                return (b);
            } else {
                return (a);
            }
        }();
        float factorSphere = [&]() {
            if (isASphere) {
                return (factorA);
            } else {
                return (factorB);
            }
        }();
        float factorSlope = [&]() {
            if (isASphere) {
                return (factorB);
            } else {
                return (factorA);
            }
        }();
        ResolveSphereSlope(sphereInfo, slopeInfo, factorSphere, factorSlope);
        return;
    }

    bool isBPlane = std::holds_alternative<Plane>(*(b.pShape));
    bool isAPlane = std::holds_alternative<Plane>(*(a.pShape));

    if ((isASphere && isBPlane) || (isAPlane && isBSphere)) {
        ColliderInfo& sphereInfo = [&]() -> ColliderInfo& {
            if (isASphere) {
                return (a);
            } else {
                return (b);
            }
        }();
        ColliderInfo& planeInfo = [&]() -> ColliderInfo& {
            if (isASphere) {
                return (b);
            } else {
                return (a);
            }
        }();

        auto& sphere = std::get<Sphere>(*(sphereInfo.pShape));
        auto& plane = std::get<Plane>(*(planeInfo.pShape));

        // 平面の法線を正規化
        Vector3 normal = { plane.normal.x, plane.normal.y, plane.normal.z }; // 正規化済みと仮定

        // 平面から球の中心までの距離
        Vector3 toSphere = *(sphereInfo.pPosition) - plane.center;
        float distToPlane = toSphere.x * normal.x + toSphere.y * normal.y + toSphere.z * normal.z;

        // 球の半径より近ければめり込んでいる
        if (std::abs(distToPlane) < sphere.radius) {
            float penetration = sphere.radius - std::abs(distToPlane);
            float sign = [&]() {
                if ((distToPlane < 0.0f)) {
                    return (-1.0f);
                } else {
                    return (1.0f);
                }
            }();

            // weight に応じた比率で押し戻す
            float factorSphere = [&]() {
                if (isASphere) {
                    return (factorA);
                } else {
                    return (factorB);
                }
            }();
            float factorPlane  = [&]() {
                if (isASphere) {
                    return (factorB);
                } else {
                    return (factorA);
                }
            }();
            *(sphereInfo.pPosition) = *(sphereInfo.pPosition) + normal * (penetration * sign * factorSphere);
            *(planeInfo.pPosition)  = *(planeInfo.pPosition)  - normal * (penetration * sign * factorPlane);
        }
        return;
    }
}

bool ColliderManager::IsGroundContact(const std::string& name, CollisionTag targetTag) {
    auto it = colliders_.find(name);
    if (it == colliders_.end() || !it->second.IsActive()) return false;

    const ColliderInfo& playerInfo = it->second;
    if (!playerInfo.pShape || !playerInfo.pPosition) return false;

    const auto* targetNames = FindColliderNames(targetTag);
    if (!targetNames) return false;

    // AABB底面と地面上面の許容差から接地を判定
    if (std::holds_alternative<AABB>(*(playerInfo.pShape))) {
        auto& playerAABB = std::get<AABB>(*(playerInfo.pShape));
        Vector3 aMin = playerAABB.GetMinWorld();
        Vector3 aMax = playerAABB.GetMaxWorld();

        for (const auto& otherName : *targetNames) {
            if (otherName == name) continue;
            auto otherIt = colliders_.find(otherName);
            if (otherIt == colliders_.end() || !otherIt->second.IsActive()) continue;

            const ColliderInfo& otherInfo = otherIt->second;
            if (!otherInfo.pShape || !otherInfo.pPosition) continue;
            if (!std::holds_alternative<AABB>(*(otherInfo.pShape))) continue;

            auto& boxAABB = std::get<AABB>(*(otherInfo.pShape));
            Vector3 bMin = boxAABB.GetMinWorld();
            Vector3 bMax = boxAABB.GetMaxWorld();

            float overlapX = std::min(aMax.x, bMax.x) - std::max(aMin.x, bMin.x);
            float overlapY = std::min(aMax.y, bMax.y) - std::max(aMin.y, bMin.y);
            float overlapZ = std::min(aMax.z, bMax.z) - std::max(aMin.z, bMin.z);

            if (overlapX <= 0.0f || overlapY <= 0.0f || overlapZ <= 0.0f) continue;

            if (overlapY <= overlapX && overlapY <= overlapZ) {
                if (playerInfo.pPosition->y >= otherInfo.pPosition->y) {
                    return true;
                }
            }
        }
    }

    // Sphere下端と地面上面の許容差から接地を判定
    else if (std::holds_alternative<Sphere>(*(playerInfo.pShape))) {
        auto& sphere = std::get<Sphere>(*(playerInfo.pShape));
        auto checkSlopeGround = [&playerInfo, &sphere](const Slope& slope) -> bool {
            return IsSphereTouchingSlopeTop(sphere, slope, *(playerInfo.pPosition), sphere.radius * 0.25f, 0.05f, 0.08f);
        };

        if (IsStaticTerrainTag(targetTag)) {
            AABB queryBounds;
            if (TryGetColliderBounds(playerInfo, queryBounds)) {

                // Sphere下端がAABB上面よりわずかに高い状態も接地候補へ包含
                queryBounds.min.y -= 0.08f;
                QueryStaticTerrainBVH(queryBounds, targetTag, bvhQueryResults_);
                for (const std::string* candidateName : bvhQueryResults_) {
                    if (!candidateName || *candidateName == name) continue;
                    auto otherIt = colliders_.find(*candidateName);
                    if (otherIt == colliders_.end() || !otherIt->second.IsActive()) continue;

                    const ColliderInfo& otherInfo = otherIt->second;
                    if (otherInfo.tag != targetTag) continue;
                    if (!otherInfo.pShape || !otherInfo.pPosition) continue;

                    if (std::holds_alternative<Slope>(*(otherInfo.pShape))) {
                        ++profileStats_.narrowPhaseCount;
                        ++profileStats_.sphereSlopeNarrowPhaseCount;
                        if (checkSlopeGround(std::get<Slope>(*(otherInfo.pShape)))) {
                            return true;
                        }
                        continue;
                    }
                    if (!std::holds_alternative<AABB>(*(otherInfo.pShape))) continue;

                    auto& boxAABB = std::get<AABB>(*(otherInfo.pShape));
                    Vector3 bMin = boxAABB.GetMinWorld();
                    Vector3 bMax = boxAABB.GetMaxWorld();

                    ++profileStats_.narrowPhaseCount;
                    float closestX = std::clamp(playerInfo.pPosition->x, bMin.x, bMax.x);
                    float closestZ = std::clamp(playerInfo.pPosition->z, bMin.z, bMax.z);

                    float dx = playerInfo.pPosition->x - closestX;
                    float dz = playerInfo.pPosition->z - closestZ;
                    float distSqXZ = dx * dx + dz * dz;

                    if (distSqXZ <= sphere.radius * sphere.radius) {
                        if (playerInfo.pPosition->y >= bMax.y - 0.05f) {
                            float bottomY = playerInfo.pPosition->y - sphere.radius;
                            if (bottomY <= bMax.y + 0.05f) {
                                return true;
                            }
                        }
                    }
                }

                return false;
            }
        }

        for (const auto& otherName : *targetNames) {
            if (otherName == name) continue;
            auto otherIt = colliders_.find(otherName);
            if (otherIt == colliders_.end() || !otherIt->second.IsActive()) continue;

            const ColliderInfo& otherInfo = otherIt->second;
            if (!otherInfo.pShape || !otherInfo.pPosition) continue;

            // 対象がAABB(MapBlock等)の場合のみ判定
            if (std::holds_alternative<Slope>(*(otherInfo.pShape))) {
                if (checkSlopeGround(std::get<Slope>(*(otherInfo.pShape)))) {
                    return true;
                }
                continue;
            }
            if (!std::holds_alternative<AABB>(*(otherInfo.pShape))) continue;

            auto& boxAABB = std::get<AABB>(*(otherInfo.pShape));
            Vector3 bMin = boxAABB.GetMinWorld();
            Vector3 bMax = boxAABB.GetMaxWorld();

            // Sphereの中心から、AABB上面へのXZ平面上での最短距離を求める
            float closestX = std::clamp(playerInfo.pPosition->x, bMin.x, bMax.x);
            float closestZ = std::clamp(playerInfo.pPosition->z, bMin.z, bMax.z);

            float dx = playerInfo.pPosition->x - closestX;
            float dz = playerInfo.pPosition->z - closestZ;
            float distSqXZ = dx * dx + dz * dz;

            // XZ平面上でAABBに乗っている（はみ出しの半径内含む）か
            if (distSqXZ <= sphere.radius * sphere.radius) {

                // 壁張り付きを防止するため、球の中心がAABBの上面(あるいは極めてその近く)より上にあること
                if (playerInfo.pPosition->y >= bMax.y - 0.05f) {

                    // 球の最下端座標を計算
                    float bottomY = playerInfo.pPosition->y - sphere.radius;

                    // Sphere最下端がAABB上面付近へ接触または侵入した状態を接地として採用
                    // （押し出し誤差等を吸収するために +0.05f の猶予を持たせる）
                    if (bottomY <= bMax.y + 0.05f) {
                        return true;
                    }
                }
            }
        }
    }

    return false;
}

bool ColliderManager::IsGroundContact(CollisionTag selfTag, CollisionTag targetTag) {
    const auto* selfNames = FindColliderNames(selfTag);
    if (!selfNames) {
        return false;
    }

    for (const auto& name : *selfNames) {
        if (IsGroundContact(name, targetTag)) {
            return true;
        }
    }

    return false;
}

bool ColliderManager::IsSlopeGroundContact(const std::string& name, CollisionTag targetTag) {
    auto it = colliders_.find(name);
    if (it == colliders_.end() || !it->second.IsActive()) return false;

    const ColliderInfo& playerInfo = it->second;
    if (!playerInfo.pShape || !playerInfo.pPosition) return false;
    if (!std::holds_alternative<Sphere>(*(playerInfo.pShape))) return false;

    const auto* targetNames = FindColliderNames(targetTag);
    if (!targetNames) return false;

    const auto& sphere = std::get<Sphere>(*(playerInfo.pShape));

    if (IsStaticTerrainTag(targetTag)) {
        AABB queryBounds;
        if (TryGetColliderBounds(playerInfo, queryBounds)) {

            // Slope境界の下降側上面を候補へ残す接地許容距離分の下方拡張
            queryBounds.min.y -= 0.08f;
            QueryStaticTerrainBVH(queryBounds, targetTag, bvhQueryResults_);
            for (const std::string* candidateName : bvhQueryResults_) {
                if (!candidateName || *candidateName == name) continue;
                auto otherIt = colliders_.find(*candidateName);
                if (otherIt == colliders_.end() || !otherIt->second.IsActive()) continue;

                const ColliderInfo& otherInfo = otherIt->second;
                if (otherInfo.tag != targetTag) continue;
                if (!otherInfo.pShape || !otherInfo.pPosition) continue;
                if (!std::holds_alternative<Slope>(*(otherInfo.pShape))) continue;

                const auto& slope = std::get<Slope>(*(otherInfo.pShape));
                ++profileStats_.narrowPhaseCount;
                ++profileStats_.sphereSlopeNarrowPhaseCount;
                if (IsSphereTouchingSlopeTop(sphere, slope, *(playerInfo.pPosition), sphere.radius * 0.25f, 0.05f, 0.08f)) {
                    return true;
                }
            }

            return false;
        }
    }

    for (const auto& otherName : *targetNames) {
        if (otherName == name) continue;
        auto otherIt = colliders_.find(otherName);
        if (otherIt == colliders_.end() || !otherIt->second.IsActive()) continue;

        const ColliderInfo& otherInfo = otherIt->second;
        if (!otherInfo.pShape || !otherInfo.pPosition) continue;
        if (!std::holds_alternative<Slope>(*(otherInfo.pShape))) continue;

        const auto& slope = std::get<Slope>(*(otherInfo.pShape));
        if (IsSphereTouchingSlopeTop(sphere, slope, *(playerInfo.pPosition), sphere.radius * 0.25f, 0.05f, 0.08f)) {
            return true;
        }
    }

    return false;
}

bool ColliderManager::IsSlopeGroundContact(CollisionTag selfTag, CollisionTag targetTag) {
    const auto* selfNames = FindColliderNames(selfTag);
    if (!selfNames) {
        return false;
    }

    for (const auto& name : *selfNames) {
        if (IsSlopeGroundContact(name, targetTag)) {
            return true;
        }
    }

    return false;
}

bool ColliderManager::TryGetGroundSurfaceY(const Vector3& origin, CollisionTag targetTag, float& outSurfaceY, float maxDistance) {
    Vector3 surfaceNormal = { 0.0f, 1.0f, 0.0f };
    return TryGetGroundSurface(origin, targetTag, outSurfaceY, surfaceNormal, maxDistance);
}

bool ColliderManager::TryGetGroundSurface(const Vector3& origin, CollisionTag targetTag, float& outSurfaceY, Vector3& outSurfaceNormal, float maxDistance) {
    if (maxDistance < 0.0f) {
        return false;
    }

    const auto* targetNames = FindColliderNames(targetTag);
    if (!targetNames) {
        return false;
    }

    bool foundSurface = false;
    float bestSurfaceY = -FLT_MAX;
    Vector3 bestSurfaceNormal = { 0.0f, 1.0f, 0.0f };

    // 複数の地面候補から基準座標の直下にある最も高い表面を選択
    const auto evaluateCollider = [&](const ColliderInfo& colliderInfo) {
        if (!colliderInfo.IsActive() || !colliderInfo.pShape || !colliderInfo.pPosition) {
            return;
        }

        float surfaceY = 0.0f;
        Vector3 surfaceNormal = { 0.0f, 1.0f, 0.0f };
        if (std::holds_alternative<AABB>(*(colliderInfo.pShape))) {
            AABB ground = std::get<AABB>(*(colliderInfo.pShape));
            ground.center = *(colliderInfo.pPosition);
            const Vector3 worldMin = ground.GetMinWorld();
            const Vector3 worldMax = ground.GetMaxWorld();
            if (origin.x < worldMin.x || origin.x > worldMax.x ||
                origin.z < worldMin.z || origin.z > worldMax.z) {
                return;
            }

            surfaceY = worldMax.y;
        } else if (std::holds_alternative<Slope>(*(colliderInfo.pShape))) {
            Slope slope = std::get<Slope>(*(colliderInfo.pShape));
            slope.center = *(colliderInfo.pPosition);
            if (!Collision::Detail::IsInsideSlopeXZ(slope, origin)) {
                return;
            }

            surfaceY = Collision::Detail::GetSlopeSurfaceY(slope, origin);
            surfaceNormal = Collision::Detail::GetSlopeTopNormal(slope);
        } else {
            return;
        }

        const float distance = origin.y - surfaceY;
        if (distance < 0.0f || distance > maxDistance) {
            return;
        }

        if (!foundSurface || surfaceY > bestSurfaceY) {
            foundSurface = true;
            bestSurfaceY = surfaceY;
            bestSurfaceNormal = surfaceNormal;
        }
    };

    if (IsStaticTerrainTag(targetTag)) {
        RebuildStaticTerrainBVHIfNeeded();

        constexpr float kGroundQueryHalfWidth = 0.001f;
        AABB queryBounds;
        queryBounds.center = origin;
        queryBounds.min = { -kGroundQueryHalfWidth, -maxDistance, -kGroundQueryHalfWidth };
        queryBounds.max = { kGroundQueryHalfWidth, 0.0f, kGroundQueryHalfWidth };
        QueryStaticTerrainBVH(queryBounds, targetTag, bvhQueryResults_);

        for (const std::string* candidateName : bvhQueryResults_) {
            if (!candidateName) {
                continue;
            }

            auto colliderIt = colliders_.find(*candidateName);
            if (colliderIt == colliders_.end() || colliderIt->second.tag != targetTag) {
                continue;
            }

            evaluateCollider(colliderIt->second);
        }
    } else {
        for (const auto& targetName : *targetNames) {
            auto colliderIt = colliders_.find(targetName);
            if (colliderIt == colliders_.end()) {
                continue;
            }

            evaluateCollider(colliderIt->second);
        }
    }

    if (!foundSurface) {
        return false;
    }

    outSurfaceY = bestSurfaceY;
    outSurfaceNormal = bestSurfaceNormal;
    return true;
}

bool ColliderManager::TryGetSlopeGroundCenterY(const std::string& name, CollisionTag targetTag, float& outCenterY, float maxSnapDownDistance) {
    auto it = colliders_.find(name);
    if (it == colliders_.end() || !it->second.IsActive()) return false;

    const ColliderInfo& playerInfo = it->second;
    if (!playerInfo.pShape || !playerInfo.pPosition) return false;
    if (!std::holds_alternative<Sphere>(*(playerInfo.pShape))) return false;

    const auto* targetNames = FindColliderNames(targetTag);
    if (!targetNames) return false;

    const auto& sphere = std::get<Sphere>(*(playerInfo.pShape));
    const Vector3& center = *(playerInfo.pPosition);
    bool foundSlope = false;
    float bestCenterY = 0.0f;
    float bestSurfaceY = -FLT_MAX;

    if (IsStaticTerrainTag(targetTag)) {
        AABB queryBounds;
        if (TryGetColliderBounds(playerInfo, queryBounds)) {

            // 下降先Slopeを追従候補へ含める許容Snap距離分の下方拡張
            queryBounds.min.y -= std::max(maxSnapDownDistance, 0.0f);
            QueryStaticTerrainBVH(queryBounds, targetTag, bvhQueryResults_);
            for (const std::string* candidateName : bvhQueryResults_) {
                if (!candidateName || *candidateName == name) continue;
                auto otherIt = colliders_.find(*candidateName);
                if (otherIt == colliders_.end() || !otherIt->second.IsActive()) continue;

                const ColliderInfo& otherInfo = otherIt->second;
                if (otherInfo.tag != targetTag) continue;
                if (!otherInfo.pShape || !otherInfo.pPosition) continue;
                if (!std::holds_alternative<Slope>(*(otherInfo.pShape))) continue;

                Slope slope = std::get<Slope>(*(otherInfo.pShape));
                slope.center = *(otherInfo.pPosition);
                ++profileStats_.narrowPhaseCount;
                ++profileStats_.sphereSlopeNarrowPhaseCount;
                if (!Collision::Detail::IsInsideSlopeXZ(slope, center)) {
                    continue;
                }

                float surfaceY = Collision::Detail::GetSlopeSurfaceY(slope, center);
                float targetCenterY = CalcSlopeTopSupportCenterY(sphere, slope, center);
                float snapDownDistance = center.y - targetCenterY;
                if (snapDownDistance < 0.0f || snapDownDistance > maxSnapDownDistance) {
                    continue;
                }

                if (!foundSlope || surfaceY > bestSurfaceY) {
                    foundSlope = true;
                    bestSurfaceY = surfaceY;
                    bestCenterY = targetCenterY;
                }
            }

            if (!foundSlope) {
                return false;
            }

            outCenterY = bestCenterY;
            return true;
        }
    }

    for (const auto& otherName : *targetNames) {
        if (otherName == name) continue;
        auto otherIt = colliders_.find(otherName);
        if (otherIt == colliders_.end() || !otherIt->second.IsActive()) continue;

        const ColliderInfo& otherInfo = otherIt->second;
        if (!otherInfo.pShape || !otherInfo.pPosition) continue;
        if (!std::holds_alternative<Slope>(*(otherInfo.pShape))) continue;

        Slope slope = std::get<Slope>(*(otherInfo.pShape));
        slope.center = *(otherInfo.pPosition);
        if (!Collision::Detail::IsInsideSlopeXZ(slope, center)) {
            continue;
        }

        float surfaceY = Collision::Detail::GetSlopeSurfaceY(slope, center);
        float targetCenterY = CalcSlopeTopSupportCenterY(sphere, slope, center);
        float snapDownDistance = center.y - targetCenterY;
        if (snapDownDistance < 0.0f || snapDownDistance > maxSnapDownDistance) {
            continue;
        }

        if (!foundSlope || surfaceY > bestSurfaceY) {
            foundSlope = true;
            bestSurfaceY = surfaceY;
            bestCenterY = targetCenterY;
        }
    }

    if (!foundSlope) {
        return false;
    }

    outCenterY = bestCenterY;
    return true;
}

bool ColliderManager::TryGetSlopeGroundCenterY(CollisionTag selfTag, CollisionTag targetTag, float& outCenterY, float maxSnapDownDistance) {
    const auto* selfNames = FindColliderNames(selfTag);
    if (!selfNames) {
        return false;
    }

    for (const auto& name : *selfNames) {
        if (TryGetSlopeGroundCenterY(name, targetTag, outCenterY, maxSnapDownDistance)) {
            return true;
        }
    }

    return false;
}

bool ColliderManager::TryGetSlopeGroundNormal(const std::string& name, CollisionTag targetTag, Vector3& outNormal) {
    auto it = colliders_.find(name);
    if (it == colliders_.end() || !it->second.IsActive()) return false;

    const ColliderInfo& playerInfo = it->second;
    if (!playerInfo.pShape || !playerInfo.pPosition) return false;
    if (!std::holds_alternative<Sphere>(*(playerInfo.pShape))) return false;

    const auto* targetNames = FindColliderNames(targetTag);
    if (!targetNames) return false;

    const auto& sphere = std::get<Sphere>(*(playerInfo.pShape));
    const Vector3& center = *(playerInfo.pPosition);
    bool foundSlope = false;
    float bestSurfaceY = -FLT_MAX;
    Vector3 bestNormal = { 0.0f, 1.0f, 0.0f };

    if (IsStaticTerrainTag(targetTag)) {
        AABB queryBounds;
        if (TryGetColliderBounds(playerInfo, queryBounds)) {

            // 接地判定と同じSlopeを法線取得候補へ包含
            queryBounds.min.y -= 0.08f;
            QueryStaticTerrainBVH(queryBounds, targetTag, bvhQueryResults_);
            for (const std::string* candidateName : bvhQueryResults_) {
                if (!candidateName || *candidateName == name) continue;
                auto otherIt = colliders_.find(*candidateName);
                if (otherIt == colliders_.end() || !otherIt->second.IsActive()) continue;

                const ColliderInfo& otherInfo = otherIt->second;
                if (otherInfo.tag != targetTag) continue;
                if (!otherInfo.pShape || !otherInfo.pPosition) continue;
                if (!std::holds_alternative<Slope>(*(otherInfo.pShape))) continue;

                Slope slope = std::get<Slope>(*(otherInfo.pShape));
                slope.center = *(otherInfo.pPosition);
                ++profileStats_.narrowPhaseCount;
                ++profileStats_.sphereSlopeNarrowPhaseCount;
                if (!IsSphereTouchingSlopeTop(sphere, slope, center, sphere.radius * 0.25f, 0.05f, 0.08f)) {
                    continue;
                }

                float surfaceY = Collision::Detail::GetSlopeSurfaceY(slope, center);
                if (!foundSlope || surfaceY > bestSurfaceY) {
                    foundSlope = true;
                    bestSurfaceY = surfaceY;
                    bestNormal = Collision::Detail::GetSlopeTopNormal(slope);
                }
            }

            if (!foundSlope) {
                return false;
            }

            outNormal = bestNormal;
            return true;
        }
    }

    for (const auto& otherName : *targetNames) {
        if (otherName == name) continue;
        auto otherIt = colliders_.find(otherName);
        if (otherIt == colliders_.end() || !otherIt->second.IsActive()) continue;

        const ColliderInfo& otherInfo = otherIt->second;
        if (!otherInfo.pShape || !otherInfo.pPosition) continue;
        if (!std::holds_alternative<Slope>(*(otherInfo.pShape))) continue;

        Slope slope = std::get<Slope>(*(otherInfo.pShape));
        slope.center = *(otherInfo.pPosition);
        if (!IsSphereTouchingSlopeTop(sphere, slope, center, sphere.radius * 0.25f, 0.05f, 0.08f)) {
            continue;
        }

        float surfaceY = Collision::Detail::GetSlopeSurfaceY(slope, center);
        if (!foundSlope || surfaceY > bestSurfaceY) {
            foundSlope = true;
            bestSurfaceY = surfaceY;
            bestNormal = Collision::Detail::GetSlopeTopNormal(slope);
        }
    }

    if (!foundSlope) {
        return false;
    }

    outNormal = bestNormal;
    return true;
}

bool ColliderManager::TryGetSlopeGroundNormal(CollisionTag selfTag, CollisionTag targetTag, Vector3& outNormal) {
    const auto* selfNames = FindColliderNames(selfTag);
    if (!selfNames) {
        return false;
    }

    for (const auto& name : *selfNames) {
        if (TryGetSlopeGroundNormal(name, targetTag, outNormal)) {
            return true;
        }
    }

    return false;
}

bool ColliderManager::IsHitName(const std::string& nameA, const std::string& nameB) {
    const auto itA = colliders_.find(nameA);
    const auto itB = colliders_.find(nameB);

    // 明示的な名前指定でも未使用Pool枠への衝突を抑制
    if (itA == colliders_.end() || itB == colliders_.end() ||
        !itA->second.IsActive() || !itB->second.IsActive()) {
        return false;
    }
    auto shapeA = GetSyncedShape(itA->second);
    auto shapeB = GetSyncedShape(itB->second);
    return CheckVariantCollision(shapeA, shapeB);
}

bool ColliderManager::IsHitWithTag(const std::string& name, CollisionTag targetTag) {
    const auto it = colliders_.find(name);

    // 回収済みObjectを登録したまま保持しても、直接問い合わせの結果を無効化
    if (it == colliders_.end() || !it->second.IsActive()) {
        return false;
    }
    const auto* targetNames = FindColliderNames(targetTag);
    if (!targetNames) {
        return false;
    }

    auto shapeA = GetSyncedShape(it->second);
    for (const auto& otherName : *targetNames) {
        if (otherName == name) continue;
        auto itB = colliders_.find(otherName);
        if (itB == colliders_.end() || !itB->second.IsActive()) continue;

        const auto& infoB = itB->second;
        auto shapeB = GetSyncedShape(infoB);
        if (CheckVariantCollision(shapeA, shapeB)) {
            return true;
        }
    }
    return false;
}

bool ColliderManager::IsHitTags(CollisionTag tagA, CollisionTag tagB) {
    const auto* namesA = FindColliderNames(tagA);
    const auto* namesB = FindColliderNames(tagB);
    if (!namesA || !namesB) {
        return false;
    }

    if (tagA == tagB) {

        // 同一Collection内の自己衝突と対称な重複Pairを除外
        for (size_t i = 0; i < namesA->size(); ++i) {
            auto itA = colliders_.find((*namesA)[i]);
            if (itA == colliders_.end() || !itA->second.IsActive()) continue;
            auto shapeA = GetSyncedShape(itA->second);

            for (size_t j = i + 1; j < namesA->size(); ++j) {
                auto itB = colliders_.find((*namesA)[j]);
                if (itB == colliders_.end() || !itB->second.IsActive()) continue;
                auto shapeB = GetSyncedShape(itB->second);

                if (CheckVariantCollision(shapeA, shapeB)) {
                    return true;
                }
            }
        }
        return false;
    }

    for (const auto& nameA : *namesA) {
        auto itA = colliders_.find(nameA);
        if (itA == colliders_.end() || !itA->second.IsActive()) continue;
        const auto& infoA = itA->second;
        auto shapeA = GetSyncedShape(infoA);

        for (const auto& nameB : *namesB) {
            auto itB = colliders_.find(nameB);
            if (itB == colliders_.end() || !itB->second.IsActive()) continue;
            const auto& infoB = itB->second;
            auto shapeB = GetSyncedShape(infoB);

            if (CheckVariantCollision(shapeA, shapeB)) {
                return true;
            }
        }
    }
    return false;
}

void ColliderManager::ProcessCollisionPair(ColliderInfo& a, ColliderInfo& b, const CollisionRule& rule, bool isSweptHit) {
    if (!a.IsActive() || !b.IsActive() || !a.pShape || !b.pShape) {
        return;
    }

    bool isHit = CheckVariantCollision(*(a.pShape), *(b.pShape));
    float hitTime = 1.0f;
    if (!isHit && !isSweptHit && rule.enableCCD) {

        // Frame終端で離れていても高速移動中の交差を取りこぼさないSweep判定
        isSweptHit = CheckSweptCollision(a, b, hitTime);
        if (isSweptHit && rule.enableResolve) {
            ApplySweptCollision(a, b, hitTime);
        }
    }

    if (!isHit && !isSweptHit) {
        return;
    }

    // 衝突成立を双方へ通知し、物理解決が有効なPairだけ重なりを解消
    if (a.onHit) a.onHit(b.tag, b.actorName);
    if (b.onHit) b.onHit(a.tag, a.actorName);
    if (rule.enableResolve) {
        ResolveOverlap(a, b);
        SyncColliderShapePosition(a);
        SyncColliderShapePosition(b);
    }
}

ColliderManager::ColliderInfo* ColliderManager::FindEarliestSlopeHit(const ColliderInfo& sphereInfo, float& hitTime) {
    ColliderInfo* earliestSlope = nullptr;
    hitTime = 1.0f;

    // BVHの走査順で遠い側面に先に反応しないよう、全候補で進入時刻を比較
    for (const std::string* candidateName : bvhQueryResults_) {
        const auto it = colliders_.find(*candidateName);
        if (it == colliders_.end()) continue;

        ColliderInfo& slopeInfo = it->second;
        if (!slopeInfo.IsActive() || slopeInfo.tag != CollisionTag::MapSlope || !slopeInfo.pShape ||
            !std::holds_alternative<Slope>(*(slopeInfo.pShape))) {
            continue;
        }

        float candidateTime;
        if (CheckSweptSphereSlope(sphereInfo, slopeInfo, candidateTime) &&
            (!earliestSlope || candidateTime < hitTime)) {
            earliestSlope = &slopeInfo;
            hitTime = candidateTime;
        }
    }

    return earliestSlope;
}

void ColliderManager::ProcessStaticTerrainPair(std::vector<ColliderInfo*>& dynamicList, CollisionTag staticTag, const CollisionRule& rule) {
    for (ColliderInfo* dynamicInfo : dynamicList) {
        if (!dynamicInfo || !dynamicInfo->pShape) {
            continue;
        }

        AABB queryBounds;
        if (!TryGetColliderBounds(*dynamicInfo, queryBounds)) {
            continue;
        }

        // 終点がSlopeの向こう側にある場合も、球の移動経路全体をBVHの検索範囲へ包含
        const bool useSlopeSweep = staticTag == CollisionTag::MapSlope && rule.enableCCD &&
            dynamicInfo->hasPreviousPosition && dynamicInfo->pPosition &&
            std::holds_alternative<Sphere>(*(dynamicInfo->pShape));
        if (useSlopeSweep) {
            const Vector3 back = dynamicInfo->previousPosition - *(dynamicInfo->pPosition);
            for (size_t axis = 0; axis < 3; ++axis) {
                queryBounds.min[axis] += std::min(0.0f, back[axis]);
                queryBounds.max[axis] += std::max(0.0f, back[axis]);
            }
        }

        QueryStaticTerrainBVH(queryBounds, staticTag, bvhQueryResults_);
        ColliderInfo* sweptSlope = nullptr;
        CollisionRule pairRule = rule;
        if (useSlopeSweep) {
            float hitTime;
            sweptSlope = FindEarliestSlopeHit(*dynamicInfo, hitTime);
            pairRule.enableCCD = false;
            if (sweptSlope && rule.enableResolve) {

                // 側面で水平移動だけを止め、壁際でもそのフレームのジャンプや落下を継続
                const Vector3 end = *(dynamicInfo->pPosition);
                const Vector3 move = end - dynamicInfo->previousPosition;
                const float horizontalLength = std::hypot(move.x, move.z);
                static constexpr float kSkinWidth = 0.001f;
                if (horizontalLength > 0.0f) {
                    const float safeTime = std::max(0.0f, hitTime - kSkinWidth / horizontalLength);
                    Vector3 resolved = LerpVector3(dynamicInfo->previousPosition, end, safeTime);
                    resolved.y = end.y;
                    *(dynamicInfo->pPosition) = resolved;
                    SyncColliderShapePosition(*dynamicInfo);
                }
            }
        }

        for (const std::string* candidateName : bvhQueryResults_) {
            if (!candidateName || *candidateName == dynamicInfo->actorName) {
                continue;
            }

            auto candidateIt = colliders_.find(*candidateName);
            if (candidateIt == colliders_.end()) {
                continue;
            }

            ColliderInfo& staticInfo = candidateIt->second;
            if (staticInfo.tag != staticTag) {
                continue;
            }

            ProcessCollisionPair(*dynamicInfo, staticInfo, pairRule, &staticInfo == sweptSlope);
        }
    }
}

void ColliderManager::Update() {
    {
        const auto updateStartTime = std::chrono::high_resolution_clock::now();
        const uint32_t previousStaticColliderCount = profileStats_.staticBVHColliderCount;
        const uint32_t previousStaticNodeCount = profileStats_.staticBVHNodeCount;

        // 再構築時だけ更新されるBVH規模を保持したままFrame統計を初期化
        profileStats_ = {};
        profileStats_.staticBVHColliderCount = previousStaticColliderCount;
        profileStats_.staticBVHNodeCount = previousStaticNodeCount;

        SyncPositions();
        RebuildStaticTerrainBVHIfNeeded();

        std::unordered_map<CollisionTag, std::vector<ColliderInfo*>> groups;

        // 非アクティブ枠をGroupへ追加せず、Pool容量による衝突Pair数の増加を抑制
        for (auto& [name, info] : colliders_) {
            if (!info.IsActive()) {
                continue;
            }
            groups[info.tag].push_back(&info);
        }

        for (auto& [tagA, pairsMap] : matrix_) {
            for (auto& [tagB, rule] : pairsMap) {
                if (!rule.isRegistered) {
                    continue;
                }
                if (static_cast<int>(tagA) > static_cast<int>(tagB)) {

                    // 対称登録されたCollision Matrixの同一Pairを一度だけ処理
                    continue;
                }

                auto itA = groups.find(tagA);
                auto itB = groups.find(tagB);
                if (itA == groups.end() || itB == groups.end()) {
                    continue;
                }

                auto& listA = itA->second;
                auto& listB = itB->second;

                if (tagA == tagB) {
                    for (size_t i = 0; i < listA.size(); ++i) {
                        for (size_t j = i + 1; j < listA.size(); ++j) {
                            ProcessCollisionPair(*listA[i], *listA[j], rule);
                        }
                    }
                    continue;
                }

                if (ShouldUseStaticTerrainBVH(tagA, tagB)) {

                    // 静的地形を含むPairだけBVH経路へ分岐し動的Pairは総当たりを維持
                    if (IsStaticTerrainTag(tagA)) {
                        ProcessStaticTerrainPair(listB, tagA, rule);
                    } else {
                        ProcessStaticTerrainPair(listA, tagB, rule);
                    }
                    continue;
                }

                for (ColliderInfo* pA : listA) {
                    for (ColliderInfo* pB : listB) {
                        ProcessCollisionPair(*pA, *pB, rule);
                    }
                }
            }
        }

        // 次FrameのCCD開始位置として全Colliderの解決後座標を保存
        StorePreviousPositions();
        const auto updateEndTime = std::chrono::high_resolution_clock::now();
        profileStats_.updateTimeMs = std::chrono::duration<double, std::milli>(updateEndTime - updateStartTime).count();
    }

#if 0

    // タグ別にコライダーをグループ化
    std::unordered_map<CollisionTag, std::vector<ColliderInfo*>> groups;
    for (auto& [name, info] : colliders_) {
        groups[info.tag].push_back(&info);
    }

    // 登録されたペアのみをチェック（O(N²)全探索を回避）
    for (auto& [tagA, pairsMap] : matrix_) {
        for (auto& [tagB, rule] : pairsMap) {
            if (!rule.isRegistered) continue;

            // 重複チェックを避けるため tagA <= tagB のみ処理
            if (static_cast<int>(tagA) > static_cast<int>(tagB)) continue;

            auto itA = groups.find(tagA);
            auto itB = groups.find(tagB);
            if (itA == groups.end() || itB == groups.end()) continue;

            auto& listA = itA->second;
            auto& listB = itB->second;

            if (tagA == tagB) {

                // 同タグ間（例: Enemy vs Enemy）
                for (size_t i = 0; i < listA.size(); ++i) {
                    for (size_t j = i + 1; j < listA.size(); ++j) {
                        ProcessCollisionPair(*listA[i], *listA[j], rule);
                    }
                }
            } else {

                // 異タグ間（例: PlayerAABB vs MapBlock）
                for (auto* pA : listA) {
                    for (auto* pB : listB) {
                        ColliderInfo& a = *pA;
                        ColliderInfo& b = *pB;
                        if (!a.pShape || !b.pShape) continue;
                        bool isHit = CheckVariantCollision(*(a.pShape), *(b.pShape));
                        bool isSweptHit = false;
                        float hitTime = 1.0f;
                        if (!isHit && rule.enableCCD) {
                            isSweptHit = CheckSweptCollision(a, b, hitTime);
                            if (isSweptHit && rule.enableResolve) {
                                ApplySweptCollision(a, b, hitTime);
                            }
                        }

                        if (isHit || isSweptHit) {
                            if (a.onHit) a.onHit(b.tag, b.actorName);
                            if (b.onHit) b.onHit(a.tag, a.actorName);
                            if (rule.enableResolve) {
                                ResolveOverlap(a, b);
                                SyncColliderShapePosition(a);
                                SyncColliderShapePosition(b);
                            }
                        }
                    }
                }
            }
        }
    }

    StorePreviousPositions();
#endif
}

const ColliderManager::ProfileStats& ColliderManager::GetProfileStats() const {
    return profileStats_;
}

#ifdef USE_IMGUI
void ColliderManager::DrawImGui() {
    ImGui::Begin("Collider");
    ImGui::Text("Update Time : %.3f ms", profileStats_.updateTimeMs);
    ImGui::Text("Static BVH Colliders : %u", profileStats_.staticBVHColliderCount);
    ImGui::Text("Static BVH Nodes : %u", profileStats_.staticBVHNodeCount);
    ImGui::Separator();
    ImGui::Text("BVH Query Count : %u", profileStats_.bvhQueryCount);
    ImGui::Text("Non-BVH Query Count : %u", profileStats_.nonBvhQueryCount);
    ImGui::Text("BVH Candidate Count : %u", profileStats_.bvhCandidateCount);
    ImGui::Text("Narrow Phase Count : %u", profileStats_.narrowPhaseCount);
    ImGui::Text("Sphere vs Slope Count : %u", profileStats_.sphereSlopeNarrowPhaseCount);
    ImGui::End();
}
#endif // USE_IMGUI
