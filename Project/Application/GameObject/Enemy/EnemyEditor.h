#pragma once

#ifdef USE_IMGUI

#include "EnemyManager.h"
#include "EnemySettings.h"
#include "EnemySpawner.h"
#include <cstddef>
#include <cstdint>

namespace Enemy {

	/// @brief EnemyStatusとEnemySpawner設定を統合編集するクラス
	class Editor final {
	public:
		/// @brief 編集するEnemyとWaveの設定を指定して構築
		/// @param settings 編集対象のEnemyとWaveの設定
		explicit Editor(Settings& settings);

		/// @brief EnemyEditorを実行中Systemへ接続
		/// @param spawner 編集対象のEnemy Spawner
		/// @param manager 実行状態を表示するEnemy Manager
		void Initialize(Spawner* spawner, Manager* manager);

		/// @brief EnemyEditorのImGuiを描画
		void DrawImGui();

	private:
		/// @brief EnemyStatusタブを描画
		/// @return 設定が変更された場合はtrue
		bool DrawEnemyStatus();

		/// @brief EnemySpawnerタブを描画
		/// @return 設定が変更された場合はtrue
		bool DrawEnemySpawner();

		/// @brief 一つのWave設定を描画
		/// @param index Waveの位置
		/// @param wave 編集するWave設定
		/// @param outRemoveRequested 削除操作を受け付けた場合はtrue
		/// @return 設定が変更された場合はtrue
		bool DrawWave(std::size_t index, WaveSettings& wave, bool& outRemoveRequested);

		/// @brief 通常WaveとBonus Waveで共有する生成設定を描画
		/// @param waveSettings 編集するWave共通生成設定
		/// @return 設定が変更された場合はtrue
		bool DrawWaveSpawnSettings(WaveSpawnSettings& waveSettings);

		/// @brief Bonus Waveの生成設定と時間経過による生成数増加を描画
		/// @param waveSettings 編集するBonus Wave設定
		/// @return 設定が変更された場合はtrue
		bool DrawBonusWaveSpawnSettings(BonusWaveSettings& waveSettings);

		Settings& settings_;
		Spawner* spawner_ = nullptr;
		Manager* manager_ = nullptr;
		Data::Type selectedType_ = Data::Type::Normal;
		std::uint32_t immediateSpawnCount_ = 1;
	};

} // namespace Enemy

#endif // USE_IMGUI
