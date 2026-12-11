#pragma once
#include "BaseWeapon.h"
#include "WeaponInventoryEvent.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace Weapon {

	/// @brief 武器アイコンの攻撃アニメーションへ渡すイベント情報
	struct WeaponAttackEvent {
		std::size_t slotIndex = 0;
		Projectile::Type weaponType = Projectile::Type::None;
	};

	/// @brief 武器のインベントリを管理するクラス
	class Inventory {
	public:
		/// @brief Projectile管理先を指定してインベントリを構築
		/// @param projectileManager 装備中の武器が生成するProjectileの管理先
		explicit Inventory(Projectile::Manager& projectileManager);

		/// @brief 初期武器と空きスロットを設定してインベントリを初期化
		/// @param type 初期装備の武器種類、武器なしの場合はNone
		/// @param slotCount 武器スロット数
		void Initialize(Projectile::Type type, int slotCount);

		/// @brief 武器所有者の座標と姿勢を使用して装備中の射撃処理を更新
		/// @param deltaTime 前フレームからの経過時間
		/// @param ownerPosition 武器所有者の座標
		/// @param targetPositions 発射ごとに抽選する射撃対象の候補座標
		/// @param ownerUpDirection 武器所有者の正規化済み上方向
		/// @param temporaryDamageMultiplier 一時効果による攻撃力倍率、通常時は1.0
		void Update(float deltaTime, const Vector3& ownerPosition, std::span<const Vector3> targetPositions,
			const Vector3& ownerUpDirection = { 0.0f, 1.0f, 0.0f }, float temporaryDamageMultiplier = 1.0f);

		/// @brief Playerに近い順で抽選候補とするEnemy数の上限を取得
		/// @return 抽選候補数の上限
		int GetAttackTargetCandidateCount() const { return attackTargetCandidateCount_; }

		/// @brief 全武器へ適用する実行時補正を設定
		/// @param modifiers 全武器共通の補正値
		void SetRuntimeModifiers(const RuntimeModifiers& modifiers) { runtimeModifiers_ = modifiers; }

		/// @brief 装備中の常時展開型Projectileを武器所有者へ同期
		/// @param ownerPosition 武器所有者の座標
		/// @param temporaryDamageMultiplier 一時効果による攻撃力倍率、通常時は1.0
		void SynchronizePersistentProjectiles(const Vector3& ownerPosition, float temporaryDamageMultiplier = 1.0f);

		/// @brief 指定した種類の武器を一番左の空きスロットへ追加
		/// @param type 追加する武器の種類
		/// @return 武器を追加できた場合はtrue
		bool AddWeapon(Projectile::Type type);

		/// @brief 指定した種類の武器を所持しているか確認
		/// @param type 確認する武器種類
		/// @return 所持している場合はtrue
		bool HasWeapon(Projectile::Type type) const;

		/// @brief 武器スロットに空きがあるか確認
		/// @return 空きがある場合はtrue
		bool HasEmptySlot() const;

		/// @brief 現在装備している武器数を取得
		/// @return 現在装備している武器数
		std::size_t GetWeaponCount() const;

		/// @brief 装備中Weaponが倒したEnemyの累計数を取得
		/// @return 装備中Weaponが倒したEnemyの累計数
		std::uint64_t GetTotalKillCount() const;

		/// @brief 指定した種類の武器を取得
		/// @param type 取得する武器種類
		/// @return 所持している武器へのポインター、未所持の場合はnullptr
		BaseWeapon* GetWeapon(Projectile::Type type);

		/// @brief 指定した種類の武器を取得
		/// @param type 取得する武器種類
		/// @return 所持している武器へのconstポインター、未所持の場合はnullptr
		const BaseWeapon* GetWeapon(Projectile::Type type) const;

		/// @brief 指定したスロットに装備されている武器を取得
		/// @param slotIndex 取得する武器スロットの番号
		/// @return 装備中の武器へのconstポインター、空きスロットまたは範囲外の場合はnullptr
		const BaseWeapon* GetWeaponAtSlot(std::size_t slotIndex) const;

		/// @brief 武器構成の変更番号を取得
		/// @return 武器の追加または削除ごとに増える変更番号
		std::uint64_t GetRevision() const { return revision_; }

		/// @brief 未処理の武器攻撃イベントを取得してキューをクリア
		/// @return 発生順に格納された武器攻撃イベント
		std::vector<WeaponAttackEvent> ConsumeWeaponAttackEvents();

		/// @brief 未処理の武器装備変更を取得してキューをクリア
		/// @return 発生順に格納された装備変更通知
		std::vector<InventoryChangeEvent> ConsumeInventoryChangeEvents();

		/// @brief ダメージと撃破結果を発生元Weaponへ記録
		/// @param sourceWeaponId 発生元Weaponインスタンスの識別番号
		/// @param appliedDamage Enemyへ実際に適用されたダメージ量
		/// @param wasKilled このダメージでEnemyを倒した場合はtrue
		void RecordWeaponDamage(std::uint64_t sourceWeaponId, float appliedDamage, bool wasKilled);

		/// @brief 指定したスロットの武器を削除
		/// @param slotIndex 削除する武器スロットの番号
		void RemoveWeapon(int slotIndex);

		/// @brief 武器インベントリ編集用のImGuiを描画
		void DrawImGui();
	private:

		/// @brief 外部補正を保持したまま一時的な攻撃力倍率を合成
		/// @param temporaryDamageMultiplier 一時効果による攻撃力倍率
		/// @return 通常射撃と常時展開型Projectileへ渡す合成済み補正
		RuntimeModifiers ResolveRuntimeModifiers(float temporaryDamageMultiplier) const;

		int slotCount_ = 6; // 武器スロットの数
		int attackTargetCandidateCount_ = 2; // 近い順で抽選候補とするEnemy数の上限
		Projectile::Type selectedAddWeaponType_ = Projectile::Type::Pistol;
		Projectile::Manager& projectileManager_;
		std::vector<std::unique_ptr<BaseWeapon>> weapons_;
		std::vector<WeaponAttackEvent> weaponAttackEvents_;
		std::vector<InventoryChangeEvent> inventoryChangeEvents_;
		RuntimeModifiers runtimeModifiers_;
		std::uint64_t revision_ = 0;
	};
}
