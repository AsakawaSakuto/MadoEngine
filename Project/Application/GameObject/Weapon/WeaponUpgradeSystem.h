#pragma once
#include "WeaponInventory.h"
#include "Utility/Random.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Player {

	class Base;
}

namespace Weapon {

	/// @brief 武器アップグレード選択肢の種類
	enum class UpgradeChoiceType {
		NewWeapon,
		OwnedWeaponUpgrade,
	};

	/// @brief UIへ渡す武器アップグレード選択肢
	struct UpgradeChoice {
		UpgradeChoiceType choiceType = UpgradeChoiceType::NewWeapon;
		Projectile::Type weaponType = Projectile::Type::None;
		int currentWeaponLevel = 0;
		std::optional<UpgradeStatType> statType;
		std::optional<Rarity> rarity;
		float currentValue = 0.0f;
		float upgradedValue = 0.0f;
		float calculatedAmount = 0.0f;
		std::uint64_t generation = 0;
		std::string weaponDisplayName;
		std::string weaponDescription;
		std::string choiceTypeDisplayName;
		std::string statDisplayName;
		std::string rarityDisplayName;
		RarityColor rarityDisplayColor = { 1.0f, 1.0f, 1.0f, 1.0f };
	};

	/// @brief Playerレベルに応じた武器アップグレード進行を管理
	class UpgradeSystem {
	public:
		/// @brief アップグレードシステムを初期化
		/// @param currentPlayerLevel 初期化時点のPlayerレベル
		/// @param randomSeed 武器アップグレード抽選用の乱数シード
		void Initialize(int currentPlayerLevel, std::uint32_t randomSeed);

		/// @brief Playerレベル差分を検知して選択肢を生成
		/// @param currentPlayerLevel 現在のPlayerレベル
		/// @param inventory 現在の武器インベントリ
		void UpdatePlayerLevel(int currentPlayerLevel, const Inventory& inventory);

		/// @brief 外部イベントによる武器アップグレードを追加
		/// @param inventory 現在の武器インベントリ
		void RequestUpgrade(const Inventory& inventory);

		/// @brief 武器アップグレード中か確認
		/// @return 未処理アップグレードがある場合はtrue
		bool IsUpgrading() const { return pendingUpgradeCount_ > 0; }

		/// @brief 未処理アップグレード回数を取得
		/// @return 未処理アップグレード回数
		int GetPendingUpgradeCount() const { return pendingUpgradeCount_; }

		/// @brief 現在の武器アップグレード選択肢を取得
		/// @return 現在の選択肢へのconst参照
		const std::vector<UpgradeChoice>& GetChoices() const { return choices_; }

		/// @brief 次回のリロールに必要な所持金を取得
		/// @return 次回のリロール料金
		int GetRerollCost() const { return rerollCost_; }

		/// @brief 現在の武器アップグレード選択肢を再抽選
		/// @param inventory 候補生成に使用する武器インベントリ
		/// @param player リロール料金を支払うPlayer
		/// @return 再抽選と支払いに成功した場合はtrue
		bool RerollChoices(const Inventory& inventory, Player::Base& player);

		/// @brief デバッグ用に料金なしで現在の武器アップグレード選択肢を再抽選
		/// @param inventory 候補生成に使用する武器インベントリ
		/// @return 再抽選に成功した場合はtrue
		bool RerollChoicesForDebug(const Inventory& inventory);

		/// @brief 支払いまで成功したリロールの料金通知を取得
		/// @return 発生順に格納された実際の支払額
		std::vector<int> ConsumeRerollPayments();

		/// @brief 指定した武器アップグレード選択肢を適用
		/// @param choiceIndex 適用する選択肢の番号
		/// @param generation UIが取得した選択肢の世代番号
		/// @param inventory 適用先の武器インベントリ
		/// @return 選択肢の適用に成功した場合はtrue
		bool SelectChoice(std::size_t choiceIndex, std::uint64_t generation, Inventory& inventory);

	private:
		/// @brief 現在の装備状態から最大三つの選択肢を生成
		/// @param inventory 候補生成に使用する武器インベントリ
		/// @return 候補生成に成功した場合はtrue
		bool GenerateChoices(const Inventory& inventory);

		/// @brief 武器レベル帯のウェイトに従って強化レアリティを抽選
		/// @param weaponLevel 候補生成時点の武器レベル
		/// @return 抽選した武器強化レアリティ
		Rarity DrawRarity(int weaponLevel);

		static constexpr int kInitialRerollCost = 10;
		static constexpr int kRerollCostIncrement = 10;

		int previousPlayerLevel_ = 0;
		int pendingUpgradeCount_ = 0;
		int rerollCost_ = kInitialRerollCost;
		std::vector<int> rerollPayments_;
		std::vector<UpgradeChoice> choices_;
		Random random_;
		std::uint64_t nextGeneration_ = 1;
		std::uint64_t choiceInventoryRevision_ = 0;
		std::uint64_t lastGenerationAttemptRevision_ = 0;
		bool hasGenerationAttempted_ = false;
		bool generationFailureLogged_ = false;
	};
}
