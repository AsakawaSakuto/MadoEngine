#include "SpriteSheetAnimator.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace MadoEngine {

	/// @brief 現在の再生状態に応じた操作の共通インターフェース
	class SpriteSheetAnimator::PlaybackState {
	public:
		/// @brief 再生状態の破棄
		virtual ~PlaybackState() = default;

		/// @brief 再生開始または再開の要求を処理
		/// @param animator 操作対象のアニメーター
		virtual void Play([[maybe_unused]] SpriteSheetAnimator& animator) const {}

		/// @brief 一時停止の要求を処理
		/// @param animator 操作対象のアニメーター
		virtual void Pause([[maybe_unused]] SpriteSheetAnimator& animator) const {}

		/// @brief 経過時間に応じて表示コマを更新
		/// @param animator 更新対象のアニメーター
		/// @param deltaTime 前フレームからの経過時間（秒）
		/// @return 表示コマが変化した場合はtrue
		virtual bool Update([[maybe_unused]] SpriteSheetAnimator& animator, [[maybe_unused]] float deltaTime) const {
			return false;
		}
	};

	/// @brief 先頭コマで停止して再生開始を待機
	class SpriteSheetAnimator::StoppedState final : public PlaybackState {
	public:
		/// @brief 停止中の先頭コマから再生開始
		/// @param animator 操作対象のアニメーター
		void Play(SpriteSheetAnimator& animator) const override;
	};

	/// @brief 表示コマとコマ内の経過時間を保持して再開を待機
	class SpriteSheetAnimator::PausedState final : public PlaybackState {
	public:
		/// @brief 一時停止時の再生時刻から再開
		/// @param animator 操作対象のアニメーター
		void Play(SpriteSheetAnimator& animator) const override;
	};

	/// @brief 非ループ再生の最終コマを保持して再生要求を待機
	class SpriteSheetAnimator::FinishedState final : public PlaybackState {
	public:
		/// @brief 終了済みのシートを先頭コマから再生開始
		/// @param animator 操作対象のアニメーター
		void Play(SpriteSheetAnimator& animator) const override;
	};

	/// @brief コマ送りと再生終了の判定を担当
	class SpriteSheetAnimator::PlayingState final : public PlaybackState {
	public:
		/// @brief 現在の表示コマと再生時刻を保持して一時停止
		/// @param animator 操作対象のアニメーター
		void Pause(SpriteSheetAnimator& animator) const override {
			animator.state_ = &pausedState_;
		}

		/// @brief 経過時間に応じたコマ送りと再生終了の判定
		/// @param animator 更新対象のアニメーター
		/// @param deltaTime 前フレームからの経過時間（秒）
		/// @return 表示コマが変化した場合はtrue
		bool Update(SpriteSheetAnimator& animator, float deltaTime) const override {

			// 不正な経過時間で再生時刻を進めず、UV計算への非有限値の伝播を防止
			if (!std::isfinite(deltaTime) || deltaTime <= 0.0f) {
				return false;
			}
			const std::uint32_t previousFrame = animator.currentFrame_;
			const double frameDuration = static_cast<double>(animator.settings_.frameDuration);
			const double duration = frameDuration * animator.frameCount_;
			animator.elapsedTime_ += static_cast<double>(deltaTime);

			// 超過時間を周回へ引き継ぎ、非ループ再生では最終コマを維持したまま終了
			if (animator.elapsedTime_ >= duration) {
				if (animator.settings_.loop) {
					animator.elapsedTime_ = std::fmod(animator.elapsedTime_, duration);
				} else {
					animator.elapsedTime_ = duration;
					animator.currentFrame_ = animator.frameCount_ - 1;
					animator.state_ = &finishedState_;
					return animator.currentFrame_ != previousFrame;
				}
			}

			// 浮動小数点の境界誤差でも行数を超えるUVを作らないよう最終コマまでに制限
			const double frame = std::floor(animator.elapsedTime_ / frameDuration);
			animator.currentFrame_ = static_cast<std::uint32_t>(
				(std::min)(frame, static_cast<double>(animator.frameCount_ - 1)));
			return animator.currentFrame_ != previousFrame;
		}
	};

	void SpriteSheetAnimator::StoppedState::Play(SpriteSheetAnimator& animator) const {
		animator.state_ = &playingState_;
	}

	void SpriteSheetAnimator::PausedState::Play(SpriteSheetAnimator& animator) const {
		animator.state_ = &playingState_;
	}

	void SpriteSheetAnimator::FinishedState::Play(SpriteSheetAnimator& animator) const {
		animator.Rewind();
		animator.state_ = &playingState_;
	}

	// 再生時刻は個体ごとに保持し、状態オブジェクトの確保や破棄を伴わない切り替え
	constinit const SpriteSheetAnimator::StoppedState SpriteSheetAnimator::stoppedState_{};
	constinit const SpriteSheetAnimator::PlayingState SpriteSheetAnimator::playingState_{};
	constinit const SpriteSheetAnimator::PausedState SpriteSheetAnimator::pausedState_{};
	constinit const SpriteSheetAnimator::FinishedState SpriteSheetAnimator::finishedState_{};

	SpriteSheetAnimator::SpriteSheetAnimator() noexcept
		: state_(&stoppedState_) {
	}

	bool SpriteSheetAnimator::SetAnimation(const SpriteSheetAnimationSettings& settings) {
		const std::uint64_t frameCount = static_cast<std::uint64_t>(settings.columns) * settings.rows;

		// 不正な設定では再生中の状態を変更せず、コマ数の乗算と時間除算の安全性を確保
		if (settings.columns == 0 || settings.rows == 0 ||
			frameCount > (std::numeric_limits<std::uint32_t>::max)() ||
			!std::isfinite(settings.frameDuration) || settings.frameDuration <= 0.0f) {
			return false;
		}
		settings_ = settings;
		frameCount_ = static_cast<std::uint32_t>(frameCount);
		isConfigured_ = true;
		Stop();
		return true;
	}

	void SpriteSheetAnimator::Clear() {

		// 設定解除後はシートの一部分ではなく元のTexture全体を参照
		Stop();
		settings_ = {};
		frameCount_ = 1;
		isConfigured_ = false;
	}

	bool SpriteSheetAnimator::Play(bool restart) {
		if (!isConfigured_) {
			return false;
		}

		// 先頭からの再生を明示した場合は停止状態へ戻してから再生開始に委譲
		if (restart) {
			Stop();
		}
		state_->Play(*this);
		return true;
	}

	void SpriteSheetAnimator::Pause() {
		state_->Pause(*this);
	}

	void SpriteSheetAnimator::Stop() {

		// Poolの再利用や再生し直しで同じ初期表示を保証するため先頭コマへ復元
		Rewind();
		state_ = &stoppedState_;
	}

	bool SpriteSheetAnimator::Update(float deltaTime) {
		return state_->Update(*this, deltaTime);
	}

	bool SpriteSheetAnimator::IsPlaying() const {
		return state_ == &playingState_;
	}

	bool SpriteSheetAnimator::IsPaused() const {
		return state_ == &pausedState_;
	}

	bool SpriteSheetAnimator::IsFinished() const {
		return state_ == &finishedState_;
	}

	void SpriteSheetAnimator::Rewind() {
		elapsedTime_ = 0.0;
		currentFrame_ = 0;
	}

	Transform2D SpriteSheetAnimator::GetUVTransform() const {
		Transform2D transform{};
		if (!isConfigured_) {
			return transform;
		}

		// 左上から横方向へ進み、行末で次の行の先頭へ移動する並びでUV範囲を算出
		transform.scale = {
			1.0f / static_cast<float>(settings_.columns),
			1.0f / static_cast<float>(settings_.rows),
		};
		transform.translate = {
			static_cast<float>(currentFrame_ % settings_.columns) * transform.scale.x,
			static_cast<float>(currentFrame_ / settings_.columns) * transform.scale.y,
		};
		return transform;
	}

}
