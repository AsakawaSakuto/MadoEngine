#pragma once
#include <string>
#include <unordered_map>
#include <functional>
#include <variant>
#include <vector>
#include "CollisionFunction.h" 
#include "CollisionTag.h"
#include "Shape.h"
#include "StaticBVH.h"
#include "Math/Vector3.h"

/// @brief コライダーの管理と衝突判定を担当する
class ColliderManager {
public:
	/// @brief 衝突コールバックの型定義
	using CollisionCallback = std::function<void(CollisionTag otherTag, const std::string& otherName)>;

	/// @brief 衝突ペアごとの判定設定
	struct CollisionPairSetting {
		bool enableResolve = false; // 押し戻しを有効にするか
		bool enableCCD = false;     // 連続衝突判定を有効にするか
	};

	/// @brief コライダーの管理情報
	/// @brief Collider処理の軽量化確認に使う統計情報です。
	struct ProfileStats {
		double updateTimeMs = 0.0;
		uint32_t bvhQueryCount = 0;
		uint32_t nonBvhQueryCount = 0; // BVHを使用しない場合に必要となる総当たり比較回数
		uint32_t bvhCandidateCount = 0;
		uint32_t narrowPhaseCount = 0;
		uint32_t sphereSlopeNarrowPhaseCount = 0;
		uint32_t staticBVHColliderCount = 0;
		uint32_t staticBVHNodeCount = 0;
	};

	struct ColliderInfo {
		std::string actorName;           // 固有ID (例: "Enemy_0001")
		CollisionTag tag;                // グループ (例: CollisionTag::Enemy)
		ColliderShape* pShape = nullptr; // 形状データ (std::variant)
		Vector3* pPosition = nullptr;    // アクターの現在座標へのポインタ
		const bool* pIsActive = nullptr; // 有効状態への参照、未指定時は常時有効
		CollisionCallback onHit = nullptr;
		float weight = 0.0f;           // 押し戻されにくさ (0.0: 通常, 1.0: 完全固定)
		Vector3 previousPosition = { 0.0f, 0.0f, 0.0f }; // CCDで使う前回座標
		bool hasPreviousPosition = false;                // 前回座標が有効か

		/// @brief 参照先の有効状態からColliderの判定可否を取得
		/// @return 衝突判定の対象となる場合はtrue
		bool IsActive() const {
			if (pIsActive) {
				return *pIsActive;
			}
			return true;
		}
	};

	static ColliderManager& GetInstance() {
		static ColliderManager instance;
		return instance;
	}

	// --- 公開インターフェース ---

	/// @brief コライダーを登録
	/// @param name 識別名（例: "Enemy_0001"）
	/// @param tag グループ（例: CollisionTag::Enemy）
	/// @param pShape 形状データ（AABB, OBB, Sphere, OvalSphere, Plane, Segment, Lineのいずれか）
	/// @param pPos アクターの現在座標へのポインタ（Shape内のcenterを自動更新するために必要）
	/// @param callback 衝突時のコールバック関数（省略可）
	/// @param weight 押し戻されにくさ（0.0: 通常, 1.0: 完全固定、省略可）
	/// @param pIsActive 登録期間中に有効な状態参照、nullptrの場合は常時有効
	void RegisterCollider(const std::string& name, CollisionTag tag, ColliderShape* pShape, Vector3* pPos, float weight = 0.0f, CollisionCallback callback = nullptr, const bool* pIsActive = nullptr);

	/// @brief コライダーを削除する（デストラクタで必ず呼ぶ）
	void RemoveCollider(const std::string& name);

	/// @brief 再配置後の座標で連続衝突判定の開始座標を更新
	/// @param name 再配置したコライダーの識別名
	void ResetPreviousPosition(const std::string& name);

	/// @brief 登録されているすべてのコライダーを削除
	void RemoveColliderAll();

	/// @brief 衝突ルールを登録する（初期化時に呼ぶ、Enemy vs Enemy も可能）
	/// @param tagA グループA
	/// @param tagB グループB
	/// @param enableResolve 衝突解決（めり込み防止）を有効にするか（必要に応じてtrueにする、デフォルトはfalse）
	void RegisterCollisionPair(CollisionTag tagA, CollisionTag tagB, bool enableResolve = false);

	/// @brief 衝突ルールを詳細設定付きで登録
	/// @param tagA グループA
	/// @param tagB グループB
	/// @param setting 押し戻しやCCDの有効状態
	void RegisterCollisionPair(CollisionTag tagA, CollisionTag tagB, const CollisionPairSetting& setting);

	/// @brief 衝突ルールを押し戻しとCCD指定付きで登録
	/// @param tagA グループA
	/// @param tagB グループB
	/// @param enableResolve 押し戻しを有効にする場合はtrue
	/// @param enableCCD 連続衝突判定を有効にする場合はtrue
	void RegisterCollisionPair(CollisionTag tagA, CollisionTag tagB, bool enableResolve, bool enableCCD);

	/// @brief 特定の個体同士の衝突を判定
	/// @param nameA 個体Aの識別名
	/// @param nameB 個体Bの識別名
	bool IsHitName(const std::string& nameA, const std::string& nameB);

	/// @brief 特定の個体と指定したTagを持つ個体との衝突を判定
	/// @param name 個体の識別名
	/// @param targetTag 対象のタグ
	bool IsHitWithTag(const std::string& name, CollisionTag targetTag);

	/// @brief タグ同士の衝突判定
	/// @param tagA タグA
	/// @param tagB タグB
	bool IsHitTags(CollisionTag tagA, CollisionTag tagB);

	/// @brief 指定した個体が、対象タグのAABBの上面に乗っているかを判定
	/// @param name 個体の識別名
	/// @param targetTag 床として扱うタグ
	/// @return 床面に接触していればtrue
	bool IsGroundContact(const std::string& name, CollisionTag targetTag);

	/// @brief 指定したタグ同士で地面接触しているかを判定
	/// @param selfTag 接地を判定する側のタグ
	/// @param targetTag 地面として扱う側のタグ
	/// @return 接地していればtrue
	bool IsGroundContact(CollisionTag selfTag, CollisionTag targetTag);

	/// @brief 指定したColliderがSlope表面に接地しているかを判定
	/// @param name 対象のCollider名
	/// @param targetTag Slopeコライダーのタグ
	/// @return ColliderがSlope表面に接触している場合はtrue
	bool IsSlopeGroundContact(const std::string& name, CollisionTag targetTag);

	/// @brief 指定したタグ同士で坂地面に接触しているかを判定
	/// @param selfTag 接地を判定する側のタグ
	/// @param targetTag 坂地面として扱う側のタグ
	/// @return 坂地面に接地していればtrue
	bool IsSlopeGroundContact(CollisionTag selfTag, CollisionTag targetTag);

	/// @brief 指定座標の直下にある地表面のY座標を取得
	/// @param origin 地表面を探す基準座標
	/// @param targetTag 地面として扱う対象タグ
	/// @param outSurfaceY 見つかった地表面のY座標
	/// @param maxDistance 下方向に探索する最大距離
	/// @return 地表面が見つかった場合はtrue
	bool TryGetGroundSurfaceY(const Vector3& origin, CollisionTag targetTag, float& outSurfaceY, float maxDistance);

	/// @brief 指定座標の直下にある地表面のY座標と法線を取得
	/// @param origin 地表面を探す基準座標
	/// @param targetTag 地面として扱う対象タグ
	/// @param outSurfaceY 見つかった地表面のY座標
	/// @param outSurfaceNormal 見つかった地表面の法線
	/// @param maxDistance 下方向に探索する最大距離
	/// @return 地表面が見つかった場合はtrue
	bool TryGetGroundSurface(const Vector3& origin, CollisionTag targetTag, float& outSurfaceY, Vector3& outSurfaceNormal, float maxDistance);

	/// @brief Sphereコライダーが追従できるSlope上面の中心Y座標を取得
	/// @param name Sphereコライダーの識別名
	/// @param targetTag Slopeとして扱うタグ
	/// @param outCenterY Sphere中心に設定するY座標の出力先
	/// @param maxSnapDownDistance 下方向に追従できる最大距離
	/// @return 追従できるSlopeが見つかればtrue
	bool TryGetSlopeGroundCenterY(const std::string& name, CollisionTag targetTag, float& outCenterY, float maxSnapDownDistance = 1.0f);

	/// @brief 指定したタグ同士で追従できるSlope上面の中心Y座標を取得
	/// @param selfTag Sphereコライダーとして扱う側のタグ
	/// @param targetTag Slopeとして扱う側のタグ
	/// @param outCenterY Sphere中心に設定するY座標の出力先
	/// @param maxSnapDownDistance 下方向に追従できる最大距離
	/// @return 追従できるSlopeが見つかればtrue
	bool TryGetSlopeGroundCenterY(CollisionTag selfTag, CollisionTag targetTag, float& outCenterY, float maxSnapDownDistance = 1.0f);

	/// @brief Sphereコライダーが接地しているSlope上面の法線を取得
	/// @param name Sphereコライダーの識別名
	/// @param targetTag Slopeとして扱うタグ
	/// @param outNormal Slope上面の法線の出力先
	/// @return 接地しているSlopeが見つかればtrue
	bool TryGetSlopeGroundNormal(const std::string& name, CollisionTag targetTag, Vector3& outNormal);

	/// @brief 指定したタグ同士で接地しているSlope上面の法線を取得
	/// @param selfTag Sphereコライダーとして扱う側のタグ
	/// @param targetTag Slopeとして扱う側のタグ
	/// @param outNormal Slope上面の法線の出力先
	/// @return 接地しているSlopeが見つかればtrue
	bool TryGetSlopeGroundNormal(CollisionTag selfTag, CollisionTag targetTag, Vector3& outNormal);

	/// @brief 毎フレームの更新処理（裏で呼ぶ）
	void Update();

	/// @brief Collider処理の統計情報を取得
	/// @return 直近のCollider処理統計
	const ProfileStats& GetProfileStats() const;

#ifdef USE_IMGUI
	/// @brief Collider処理の統計情報をImGuiへ表示
	void DrawImGui();
#endif // USE_IMGUI

private:
	ColliderManager() = default;
	~ColliderManager() = default;

	struct CollisionRule {
		bool isRegistered = false;
		bool enableResolve = false;
		bool enableCCD = false;
	};

	// 管理データ
	std::unordered_map<std::string, ColliderInfo> colliders_;
	std::unordered_map<CollisionTag, std::vector<std::string>> colliderNamesByTag_;
	std::unordered_map<CollisionTag, std::unordered_map<CollisionTag, CollisionRule>> matrix_;
	StaticBVH staticTerrainBVH_;
	std::vector<StaticBVH::Entry> staticTerrainEntries_;
	std::vector<const std::string*> bvhQueryResults_;
	bool isStaticTerrainBVHDirty_ = true;
	ProfileStats profileStats_;

	// --- 内部処理 ---
	void SyncPositions();
	bool CheckVariantCollision(const ColliderShape& shapeA, const ColliderShape& shapeB);
	bool TryGetColliderBounds(const ColliderInfo& info, AABB& outBounds) const;
	bool IsStaticTerrainTag(CollisionTag tag) const;
	bool ShouldUseStaticTerrainBVH(CollisionTag tagA, CollisionTag tagB) const;
	void MarkStaticTerrainBVHDirtyIfNeeded(CollisionTag tag);
	void RebuildStaticTerrainBVHIfNeeded();

	/// @brief 静的地形BVHを検索し、BVH使用時と未使用時の検索統計を更新
	/// @param bounds 検索範囲
	/// @param targetTag 総当たり時の比較対象となる静的地形タグ
	/// @param outCandidates BVH検索で見つかった候補の出力先
	void QueryStaticTerrainBVH(const AABB& bounds, CollisionTag targetTag, std::vector<const std::string*>& outCandidates);
	/// @brief 衝突ペアの判定と解決
	/// @param a コライダーA
	/// @param b コライダーB
	/// @param rule 衝突ペアの設定
	/// @param isSweptHit 連続衝突が確定済みの場合はtrue
	void ProcessCollisionPair(ColliderInfo& a, ColliderInfo& b, const CollisionRule& rule, bool isSweptHit = false);

	void ProcessStaticTerrainPair(std::vector<ColliderInfo*>& dynamicList, CollisionTag staticTag, const CollisionRule& rule);

	/// @brief 検索範囲内で最初に接触する静的Slopeを取得
	/// @param sphereInfo 移動するSphereのコライダー情報
	/// @param hitTime 最初の衝突時刻の出力先
	/// @return 最初に接触するSlopeのコライダー情報、見つからない場合はnullptr
	ColliderInfo* FindEarliestSlopeHit(const ColliderInfo& sphereInfo, float& hitTime);

	/// @brief 指定したタグのコライダー名一覧を取得
	/// @param tag 検索対象の衝突タグ
	/// @return コライダー名一覧へのポインタを返します、存在しない場合はnullptr
	const std::vector<std::string>* FindColliderNames(CollisionTag tag) const;

	/// @brief タグ別索引へコライダー名を追加
	/// @param tag 追加先の衝突タグ
	/// @param name 追加するコライダー名
	void AddColliderNameToTag(CollisionTag tag, const std::string& name);

	/// @brief タグ別索引からコライダー名を削除
	/// @param tag 削除対象の衝突タグ
	/// @param name 削除するコライダー名
	void RemoveColliderNameFromTag(CollisionTag tag, const std::string& name);

	/// @brief 前回座標から現在座標への移動で連続衝突しているか判定
	/// @param a コライダーA
	/// @param b コライダーB
	/// @param hitTime 衝突時刻の出力先
	/// @return 連続衝突していればtrue
	bool CheckSweptCollision(ColliderInfo& a, ColliderInfo& b, float& hitTime);

	/// @brief CCDで求めた衝突時刻へコライダー位置を復元
	/// @param a コライダーA
	/// @param b コライダーB
	/// @param hitTime 衝突時刻
	void ApplySweptCollision(ColliderInfo& a, ColliderInfo& b, float hitTime);

	/// @brief 現在座標を次回CCD用の前回座標として保存
	void StorePreviousPositions();

	void ResolveOverlap(ColliderInfo& a, ColliderInfo& b);
};
