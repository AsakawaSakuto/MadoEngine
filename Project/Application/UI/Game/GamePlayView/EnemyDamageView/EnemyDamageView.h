#pragma once
#include "Render/Object/ObjectHandle.h"
#include "Math/LerpEndpoints.h"
#include "Math/Vector2.h"
#include "Math/Vector3.h"
#include "Math/Vector4.h"
#include <array>
#include <cstddef>
#include <cstdint>

class Camera;

namespace Combat {
	struct DamageEvent;
}

namespace MadoEngine {
	class Text;
}

namespace Enemy::StatusEffect {
	class VisualSettings;
}

namespace UI::Game {
	/// @brief Enemyへのダメージ内容をワールド座標へ追従表示するビュー
	class EnemyDamageView {
	public:
		/// @brief 状態異常の表示設定を指定してダメージビューを構築
		/// @param visualSettings Enemyの外観と共通の状態異常表示設定
		explicit EnemyDamageView(Enemy::StatusEffect::VisualSettings& visualSettings);

		/// @brief ダメージ表示用オブジェクトプールを初期化
		void Initialize();

		/// @brief ダメージ内容の表示を開始
		/// @param event 表示するEnemyダメージイベント
		void Spawn(const Combat::DamageEvent& event);

		/// @brief 表示中のダメージ内容を更新
		/// @param deltaTime 前フレームからの経過時間
		/// @param camera ワールド座標の投影に使用するカメラ
		void Update(float deltaTime, const Camera& camera);

		/// @brief ダメージ内容の表示可否を設定
		/// @param isVisible 表示する場合はtrue
		void SetVisible(bool isVisible);

		/// @brief ダメージ表示用オブジェクトプールを終了
		void Finalize();

		/// @brief ダメージ表示設定をImGuiへ描画
		void DrawImGui();

	private:
		/// @brief ダメージ文字の表示種別
		enum class DamageTextType {
			Normal,
			Critical,
			MultiCritical,
			RepeatedMultiCritical,
			Burn,
			Poison,
		};

		struct DamageViewSlot {
			MadoEngine::TextHandle text{};
			MadoEngine::SpriteHandle jokerSprite{};
			Vector3 worldPosition = { 0.0f, 0.0f, 0.0f };
			float horizontalOffset = 0.0f;
			float verticalOffset = 0.0f;
			float elapsedTime = 0.0f;
			DamageTextType type = DamageTextType::Normal;
			bool showsJoker = false;
			bool isActive = false;
		};

		static constexpr std::size_t kPoolSize = 96;

		/// @brief 表示に使用できるスロットを取得
		/// @return 使用可能なスロット、生成済み表示オブジェクトがない場合はnullptr
		DamageViewSlot* AcquireSlot();

		/// @brief Enemyダメージイベントを文字表示種別へ変換
		/// @param event 変換するEnemyダメージイベント
		/// @return ダメージ文字の表示種別
		DamageTextType ResolveDamageTextType(const Combat::DamageEvent& event) const;

		/// @brief 表示種別に対応するダメージ文字サイズを取得
		/// @param type ダメージ文字の表示種別
		/// @return 表示に使用するフォントサイズ
		float GetDamageTextFontSize(DamageTextType type) const;

		/// @brief 表示種別に対応するダメージ文字色を取得
		/// @param type ダメージ文字の表示種別
		/// @return 表示に使用する文字色
		const Vector4& GetDamageTextColor(DamageTextType type) const;

		/// @brief ワールド座標を基準画面上の座標へ変換
		/// @param worldPosition 変換するワールド座標
		/// @param camera 投影に使用するカメラ
		/// @param outScreenPosition 変換後の画面座標
		/// @return 画面内へ投影できた場合はtrue
		bool WorldToScreen(
			const Vector3& worldPosition,
			const Camera& camera,
			Vector2& outScreenPosition) const;

		Enemy::StatusEffect::VisualSettings& visualSettings_;
		std::array<DamageViewSlot, kPoolSize> slots_;
		std::size_t nextSlotIndex_ = 0;
		std::uint64_t spawnSequence_ = 0;
		bool isVisible_ = true;
		float displayLifeTime_ = 0.5f;            // ダメージ表示の寿命（秒）
		float shrinkDuration_ = 0.1f;             // 表示寿命後の縮小時間（秒）
		float scaleSettleProgress_ = 1.0f;        // ダメージ表示のスケールが落ち着くタイミング
		float initialScaleAddition_ = 1.0f;       // ダメージ表示の初期スケール増加量
		float riseDistance_ = 64.0f;              // ダメージ表示の上昇距離（ピクセル）
		Math::LerpEndpoints enemyHeadOffset_{ 1.0f, 2.0f };    // Enemy座標から頭上へのオフセット範囲
		Math::LerpEndpoints horizontalOffset_{ -24.0f, 24.0f }; // ダメージ表示の左右オフセット範囲
		float normalFontSize_ = 24.0f;            // 通常ダメージ表示のフォントサイズ
		float criticalFontSize_ = 30.0f;          // クリティカルダメージ表示のフォントサイズ
		float jokerPixelSize_ = 64.0f;            // Joker表示の最大辺サイズ
		Vector4 damageTextColor_ = { 1.0f, 1.0f, 1.0f, 1.0f }; // ダメージ表示の文字色
		Vector4 criticalDamageTextColor_ = { 1.0f, 1.0f, 0.0f, 1.0f }; // クリティカルダメージ表示の文字色
		Vector4 firstMultiCriticalDamageTextColor_ = { 1.0f, 0.5f, 0.0f, 1.0f }; // 多重クリティカル1回の文字色
		Vector4 repeatedMultiCriticalDamageTextColor_ = { 1.0f, 0.0f, 0.0f, 1.0f }; // 多重クリティカル2回以上の文字色
	};

} // namespace UI::Game
