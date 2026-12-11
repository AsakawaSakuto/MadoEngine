#include "Player.h"
#include "Math/Function/MatrixFunction.h"
#include "Render/Object/3d/Particle/MyParticle3d.h"
#include "Utility/Logger/Logger.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace Player {

	namespace {
		const constexpr float kMovementSphereRadius = 0.5f; // 移動解決用のSphereCollider半径
		constexpr const char* kDefenseModelName = "PlayerDefense";
		constexpr const char* kSpeedUpperParticleName = "SpeedUpper";
		constexpr const char* kAttackUpperParticleName = "AttackUpper";
		constexpr float kDefenseModelRotationSpeed = std::numbers::pi_v<float>; // 防御ModelのY軸回転速度（ラジアン毎秒）
		constexpr float kDefenseModelShrinkStartProgress = 0.9f; // 防御Modelの縮小を開始する効果進行率
		constexpr float kDefenseModelRotationEpsilon = 1e-5f;
	}

	Base::~Base() {

		// Scene遷移やPlayer破棄後にLoop再生の粒子を残さないため即時解放
		MyParticle3d::Stop(speedUpperParticle_, MadoEngine::Particle::StopMode::Immediate);
		MyParticle3d::Stop(attackUpperParticle_, MadoEngine::Particle::StopMode::Immediate);
	}

	void Base::Initialize(MadoEngine::ParameterStore& parameterStore, const Vector3& spawnGroundPosition, SceneType sceneType) {

		// 再初期化時に前回の一時効果演出を持ち越さないよう既存の再生を破棄
		MyParticle3d::Stop(speedUpperParticle_, MadoEngine::Particle::StopMode::Immediate);
		speedUpperParticle_ = {};
		MyParticle3d::Stop(attackUpperParticle_, MadoEngine::Particle::StopMode::Immediate);
		attackUpperParticle_ = {};
		sceneType_ = sceneType;
		resourceGainEvents_.clear();
		pendingDamageAmount_ = 0.0f;
		statusMultiplier_ = {};
		temporaryEffects_.Clear();
		isDebugInvincible_ = false;
		isDead_ = false;
		isDeathAnimationPlaying_ = false;
		damageFlashRemainingTime_ = 0.0f;
		baseMaxHealth_ = status_.maxHealth;
		defenseModel_ = {};
		defenseModelSpinAngle_ = 0.0f;

		const Sphere movementCollider = CreateSpawnMovementCollider(spawnGroundPosition);
		transform_.translate = movementCollider.center;
		transform_.SetAllScale(1.5f);
		colliderShape_ = movementCollider;
		UpdateDefenseModel(0.0f);

		AABB aabb;
		aabb.min = { -0.5f, 0.0f, -0.5f };
		aabb.max = { 0.5f, 2.0f, 0.5f };
		hitBoxAABB_ = aabb;
		MyCollider::RegisterCollider("PlayerHitBox", 
			CollisionTag::PlayerHitBox, &hitBoxAABB_, 
			&transform_.translate, 0.0f);

		Sphere s2;
		s2.radius = 3.25f;
		expGetSphere_ = s2;

		Sphere s3;
		s3.radius = 37.5f;
		attackRangeSphere_ = s3;

		Sphere s4;
		s4.radius = 75.0f;
		enemyDeleteRangeSphere_ = s4;

		// 移動解決、被弾、経験値回収、攻撃索引を独立させるため用途別Colliderを登録
		MyCollider::RegisterCollider("PlayerMovementSphere", CollisionTag::PlayerMovementSphere, &colliderShape_, &transform_.translate, 0.0f);
		MyCollider::RegisterCollider("PlayerExpGetSphere", CollisionTag::PlayerDropObjectGetSphere, &expGetSphere_, &transform_.translate, 0.0f);
		MyCollider::RegisterCollider("PlayerAttackRangeSphere", CollisionTag::PlayerAttackRangeSphere, &attackRangeSphere_, &transform_.translate, 0.0f);
		MyCollider::RegisterCollider("PlayerEnemyDeleteRangeSphere", CollisionTag::EnemyDeleteRangeSphere, &enemyDeleteRangeSphere_, &transform_.translate, 0.0f);

		model_ = MyModel::Create("Player", "Assets/Model/Skinning/Player/PlayerWalk.gltf", sceneType_);
		if (Model* model = MyModel::TryGet(model_)) {
			model->SetRenderLayer(MadoEngine::Render::RenderLayer::Player);
			model->SetTexture("PlayerModelTexture");
			model->SetColor(Color::Red);
			model->SetPosition(transform_.translate + Vector3{ 0.0f, -kMovementSphereRadius, 0.0f });
			model->SetScale(transform_.scale);
			animationController_.Initialize(*model);
		}

		landingMarkerTransform_.scale = { 0.5f, 0.1f, 0.5f };

		movement_.RegisterDebugParameters(parameterStore);
		movement_.Initialize();
		RefreshMovementSpeedMultiplier();

		// Loop再生を維持したまま空中時だけ描画する着地点Markerの初期化
		MadoEngine::EffectSequence::EffectSequencePlayDesc landingMarkerDesc;
		landingMarkerDesc.sceneType = sceneType_;
		landingMarkerDesc.loopOverride = true;
		landingMarker_.Play("LandingMarker", landingMarkerDesc);
		landingMarker_.SetVisible(false);
	}

	void Base::SetRuntimeModifiers(const RuntimeModifiers& modifiers) {
		const float nextMaxHealth = baseMaxHealth_ + modifiers.maxHealthFlat;

		// 更新前の最大HPとの差分だけを回復し、同じ補正の再適用による重複回復を防止
		const float maxHealthIncrease = std::max(0.0f, nextMaxHealth - status_.maxHealth);
		status_.maxHealth = nextMaxHealth;
		status_.currentHealth = std::clamp(status_.currentHealth, 0.0f, nextMaxHealth);
		RecoverHealth(maxHealthIncrease);

		// 外部補正の倍率を反映
		statusMultiplier_.money                   = modifiers.moneyGainMultiplier;
		statusMultiplier_.exp                     = modifiers.expGainMultiplier;
		statusMultiplier_.movementSpeed           = modifiers.movementSpeedMultiplier;
		statusMultiplier_.healthRegenerationSpeed = modifiers.healthRegenerationSpeedMultiplier;

		// 軽減率の過剰設定による負の被ダメージと、不正な倍率によるHPの破損を防止
		statusMultiplier_.incomingDamage = 1.0f;
		if (std::isfinite(modifiers.incomingDamageMultiplier)) {
			statusMultiplier_.incomingDamage = std::max(0.0f, modifiers.incomingDamageMultiplier);
		}

		// Movementへ移動速度とジャンプ上限の外部補正を集約して反映
		RefreshMovementSpeedMultiplier();
		movement_.SetAdditionalJumpCount(modifiers.additionalJumpCount);

		// 効果変更前の進捗率を保ちつつ実行中のリジェネ周期を新しい速度へ同期
		if (regenerationTimer_.IsActive()) {
			const float interval = GetHealthRegenerationInterval();
			regenerationTimer_.Start(interval, true);
			regenerationTimer_.Update(interval * regenerationTimer_.GetProgress());
		}
	}

	void Base::ApplyTemporaryEffect(TemporaryEffectType type) {
		if (isDead_) {
			return;
		}

		// 取得時点で速度倍率も再計算し、外部補正の再適用を待たずに一時効果を反映
		temporaryEffects_.Apply(type);
		RefreshMovementSpeedMultiplier();
		UpdateDefenseModel(0.0f);

		// 再取得時は既存のLoop再生を維持し、効果時間の更新による粒子の重複発生を防止
		if (type == TemporaryEffectType::SpeedBoost && !speedUpperParticle_.HasValue()) {
			MadoEngine::Particle::PlayDesc particleDesc;
			particleDesc.transform.translate = transform_.translate;
			particleDesc.sceneType = sceneType_;
			particleDesc.loopOverride = true;
			speedUpperParticle_ = MyParticle3d::Play(kSpeedUpperParticleName, particleDesc);
		}
		if (type == TemporaryEffectType::AttackBoost && !attackUpperParticle_.HasValue()) {
			MadoEngine::Particle::PlayDesc particleDesc;
			particleDesc.transform.translate = transform_.translate;
			particleDesc.sceneType = sceneType_;
			particleDesc.loopOverride = true;
			attackUpperParticle_ = MyParticle3d::Play(kAttackUpperParticleName, particleDesc);
		}
	}

	void Base::RefreshMovementSpeedMultiplier() {
		movement_.SetMoveSpeedMultiplier(
			statusMultiplier_.movementSpeed * temporaryEffects_.GetMovementSpeedMultiplier());
	}

	void Base::UpdateTemporaryEffectParticle(TemporaryEffectType type, MadoEngine::Particle::EffectHandle& particle) {
		if (!particle.HasValue()) {
			return;
		}

		// 効果終了と死亡時は新規発生だけを止め、既存の粒子は各寿命に従って消去
		if (isDead_ || !temporaryEffects_.IsActive(type)) {
			MyParticle3d::Stop(particle, MadoEngine::Particle::StopMode::Finish);
			particle = {};
			return;
		}

		// Playerの回転と拡縮は適用せず、発生位置だけを現在座標へ同期
		Transform3D particleTransform;
		particleTransform.translate = transform_.translate;
		MyParticle3d::SetTransform(particle, particleTransform);
	}

	void Base::UpdateDefenseModel(float deltaTime) {
		Model* defenseModel = MyModel::TryGet(defenseModel_);
		if (!defenseModel) {

			// Editorでの削除やAsset差し替えに追従し、参照と基準の姿勢を再取得
			defenseModel_ = MyModel::Find(kDefenseModelName);
			defenseModel = MyModel::TryGet(defenseModel_);
			if (defenseModel) {
				defenseModelBaseRotation_ = defenseModel->GetRotation();
				defenseModelLastRotation_ = defenseModelBaseRotation_;
			}
		}
		if (!defenseModel) {
			return;
		}

		// 前回適用値との差分からEditorによる姿勢の変更だけを基準へ反映
		const Vector3 currentRotation = defenseModel->GetRotation();
		if (currentRotation != defenseModelLastRotation_) {
			defenseModelBaseRotation_ = currentRotation;
		}

		// 保存済みScaleに依存せず取得時は1から開始し、効果進行率0.9以降だけ0へ縮小
		const float scale = 1.0f - temporaryEffects_.GetProgressAfter(
			TemporaryEffectType::Invincibility, kDefenseModelShrinkStartProgress);
		defenseModel->SetScale({ scale, scale, scale });

		// Editor側の初期表示設定にかかわらず無敵効果の継続中だけ表示
		const bool isVisible = !isDead_ && temporaryEffects_.IsInvincible();
		defenseModel->SetVisible(isVisible);
		if (!isVisible) {
			return;
		}

		// 自転角度を最終的なModel回転と分離し、親の傾きが毎Frame加算される状態を防止
		defenseModel->SetPosition(transform_.translate);
		if (std::isfinite(deltaTime) && deltaTime > 0.0f) {
			defenseModelSpinAngle_ = std::fmod(
				defenseModelSpinAngle_ + kDefenseModelRotationSpeed * deltaTime, 2.0f * std::numbers::pi_v<float>);
		}

		// 衝突解決後のPlayer描画姿勢を使用し、Pause中も傾きと自転位相を維持
		Vector3 playerRotation = transform_.rotate;
		if (const Model* playerModel = MyModel::TryGet(model_)) {
			playerRotation = playerModel->GetRotation();
		}
		defenseModelLastRotation_ = CreateDefenseModelRotation(playerRotation);
		defenseModel->SetRotation(defenseModelLastRotation_);
	}

	Vector3 Base::CreateDefenseModelRotation(const Vector3& playerRotation) const {

		// 描画と同じMakeAffineのXYZ順序で、初期姿勢、自転、Player姿勢の順にローカル軸から合成
		const Matrix4x4 rotation =
			Matrix::MakeAffine({ 1.0f, 1.0f, 1.0f }, defenseModelBaseRotation_, {}) *
			Matrix::MakeRotateY(defenseModelSpinAngle_) *
			Matrix::MakeAffine({ 1.0f, 1.0f, 1.0f }, playerRotation, {});
		Vector3 euler = {};
		const float sinY = std::clamp(-rotation.m[0][2], -1.0f, 1.0f);
		euler.y = std::asin(sinY);
		if (std::abs(std::cos(euler.y)) > kDefenseModelRotationEpsilon) {
			euler.x = std::atan2(rotation.m[1][2], rotation.m[2][2]);
			euler.z = std::atan2(rotation.m[0][1], rotation.m[0][0]);
			return euler;
		}

		// ジンバルロック付近では不定なZ回転をゼロへ固定し、等価な姿勢を維持
		euler.x = std::atan2(rotation.m[1][0] * sinY, rotation.m[1][1]);
		euler.z = 0.0f;
		return euler;
	}

	Sphere Base::CreateSpawnMovementCollider(const Vector3& spawnGroundPosition) {
		Sphere collider;
		collider.center = spawnGroundPosition;

		// 球Colliderの下端を地表へ一致させて埋まりと初期落下を防止
		collider.center.y += kMovementSphereRadius;
		collider.radius = kMovementSphereRadius;
		return collider;
	}

	void Base::TeleportToGroundPosition(const Vector3& groundPosition) {
		const Sphere movementCollider = CreateSpawnMovementCollider(groundPosition);
		transform_.translate = movementCollider.center;
		colliderShape_ = movementCollider;

		// マップ再生成前の座標から新しい地形を横断する連続衝突の防止
		MyCollider::ResetPreviousPosition("PlayerMovementSphere");
		lastMoveInput_ = {};
		lastDeltaTime_ = 0.0f;
		movement_.Initialize();
		landingMarker_.SetVisible(false);

		// 次回のGame更新を待たず再生成直後の描画位置を新しい地表へ同期
		if (Model* model = MyModel::TryGet(model_)) {
			model->SetPosition(transform_.translate + Vector3{ 0.0f, -kMovementSphereRadius, 0.0f });
		}
		UpdateShadowTransform();
		UpdateDefenseModel(0.0f);
		UpdateTemporaryEffectParticle(TemporaryEffectType::SpeedBoost, speedUpperParticle_);
		UpdateTemporaryEffectParticle(TemporaryEffectType::AttackBoost, attackUpperParticle_);
	}

	void Base::AddMoney(int amount) {

		// 不正な加算によって所持金が減少しないよう0以下を無視
		if (amount <= 0) {
			return;
		}

		const float appliedAmount = static_cast<float>(amount) * statusMultiplier_.money;
		if (!std::isfinite(appliedAmount) || appliedAmount <= 0.0f) {
			return;
		}

		status_.currentMoney += appliedAmount;
		resourceGainEvents_.push_back({
			ResourceGainType::Money,
			appliedAmount,
		});
	}

	bool Base::TrySpendMoney(int amount) {

		// 不正な消費量または残高不足時は状態を変更せず失敗を通知
		if (!CanAfford(amount)) {
			return false;
		}

		status_.currentMoney -= static_cast<float>(amount);
		return true;
	}

	bool Base::CanAfford(int amount) const {
		if (amount < 0) {
			return false;
		}

		return status_.currentMoney >= static_cast<float>(amount);
	}

	void Base::AddExp(int amount) {

		// 不正な加算によって経験値が減少しないよう0以下を無視
		if (amount <= 0) {
			return;
		}

		const float appliedAmount = static_cast<float>(amount) * statusMultiplier_.exp;
		if (!std::isfinite(appliedAmount) || appliedAmount <= 0.0f) {
			return;
		}

		status_.currentExp += appliedAmount;
		resourceGainEvents_.push_back({
			ResourceGainType::Exp,
			appliedAmount,
		});
		ProcessLevelUp();
	}

	void Base::AddKarma(int amount) {

		// 不正な加算によって取得数が減少しないよう0以下を無視
		if (amount <= 0) {
			return;
		}

		status_.karmaCount += amount;
	}

	void Base::ProcessLevelUp() {
		if (status_.expToNextLevel <= 0.0f) {
			Logger::Output("[Engine] Playerの必要経験値が不正なため、レベルアップ処理をスキップしました。", Logger::Level::Warning);
			return;
		}

		// 一度に大量の経験値を得た場合も取りこぼさないよう連続してレベルアップ
		while (status_.currentExp >= status_.expToNextLevel) {
			status_.currentExp -= status_.expToNextLevel;
			status_.level++;
			status_.expToNextLevel += 25.0f;
			Logger::Output("[Engine] Playerのレベルが" + std::to_string(status_.level) + "に上がりました。", Logger::Level::Application);
		}
	}

	void Base::TakeDamage(float damage) {
		if (!std::isfinite(damage) || damage <= 0.0f || isDead_) {
			return;
		}

		// 無敵中はHPだけでなく被弾通知、点滅、リジェネ待機時間の更新も抑止
		if (isDebugInvincible_ || temporaryEffects_.IsInvincible()) {
			return;
		}

		// 軽減後の値をHP減算と被弾通知へ共通適用し、完全軽減時はリジェネ待機も維持
		const float resolvedDamage = damage * statusMultiplier_.incomingDamage;
		if (resolvedDamage <= 0.0f) {
			return;
		}

		const float previousHealth = status_.currentHealth;
		status_.currentHealth = std::max(0.0f, status_.currentHealth - resolvedDamage);

		// HPが実際に減った時だけ外部へ通知し、連続被弾では最新の被弾時点から表示時間を再計測
		if (status_.currentHealth < previousHealth) {
			damageFlashRemainingTime_ = damageFlashDuration_;
			pendingDamageAmount_ += previousHealth - status_.currentHealth;
		}
		if (status_.currentHealth <= 0.0f) {
			regenerationTimer_.Stop();
			BeginDeath();
			return;
		}

		// 被弾時点を起点に回復待機時間を再計測
		regenerationTimer_.Start(GetHealthRegenerationInterval(), true);
	}

	float Base::ConsumeDamageAmount() {
		const float damageAmount = pendingDamageAmount_;
		pendingDamageAmount_ = 0.0f;
		return damageAmount;
	}

	void Base::BeginDeath() {
		if (isDead_) {
			return;
		}

		isDead_ = true;
		temporaryEffects_.Clear();
		RefreshMovementSpeedMultiplier();
		UpdateDefenseModel(0.0f);
		UpdateTemporaryEffectParticle(TemporaryEffectType::SpeedBoost, speedUpperParticle_);
		UpdateTemporaryEffectParticle(TemporaryEffectType::AttackBoost, attackUpperParticle_);
		lastMoveInput_ = {};
		landingMarker_.SetVisible(false);

		// 通常移動Animationの停止状態を引き継がず非Loopの死亡Animationを先頭から再生
		Model* model = MyModel::TryGet(model_);
		if (model) {
			model->SetAnimationPlaybackSpeed(1.0f);
		}
		isDeathAnimationPlaying_ = model && model->PlayAnimation("Die", 0.1f, true);
		if (!isDeathAnimationPlaying_) {
			Logger::Output("[Application] Player用AnimationClipが見つかりません: Die", Logger::Level::Warning);
		}
	}

	bool Base::IsDeathAnimationFinished() const {
		if (!isDead_) {
			return false;
		}

		const Model* model = MyModel::TryGet(model_);

		// Clip欠損やModel破棄時にGameOver進行が永久停止しないよう終了扱いへ退避
		return !isDeathAnimationPlaying_ || !model || model->IsAnimationFinished();
	}

	void Base::ApplyKnockback(const Vector3& direction, float power) {
		if (isDead_) {
			return;
		}

		movement_.ApplyKnockback(direction, power);
	}

	float Base::RecoverHealth(float amount) {

		// 死亡状態からの復活や非有限値によるステータス破損を回避
		if (!std::isfinite(amount) || amount <= 0.0f ||
			status_.currentHealth <= 0.0f || status_.maxHealth <= 0.0f) {
			return 0.0f;
		}

		const float previousHealth = status_.currentHealth;
		status_.currentHealth = std::min(
			status_.maxHealth,
			status_.currentHealth + amount
		);
		const float recoveredAmount = status_.currentHealth - previousHealth;
		if (recoveredAmount <= 0.0f) {
			return 0.0f;
		}

		// 最大HPによる切り捨て後の実回復量だけを獲得通知へ記録
		resourceGainEvents_.push_back({
			ResourceGainType::Health,
			recoveredAmount,
		});
		return recoveredAmount;
	}

	std::vector<ResourceGainEvent> Base::ConsumeResourceGainEvents() {
		std::vector<ResourceGainEvent> events;

		// 未処理Eventの所有権を定数時間で呼び出し側へ移動
		events.swap(resourceGainEvents_);
		return events;
	}

	void Base::UpdateHealthRegeneration(float deltaTime) {

		// 死亡中または最大HPが不正な状態では回復周期を停止
		if (status_.currentHealth <= 0.0f || status_.maxHealth <= 0.0f) {
			regenerationTimer_.Stop();
			return;
		}

		// 最大HPを超える値を残さず回復済みならTimerを停止
		if (status_.currentHealth >= status_.maxHealth) {
			status_.currentHealth = status_.maxHealth;
			regenerationTimer_.Stop();
			return;
		}

		// Timer停止中にHPが減った場合も自動で回復周期を再開
		if (!regenerationTimer_.IsActive()) {
			regenerationTimer_.Start(GetHealthRegenerationInterval(), true);
		}

		regenerationTimer_.Update(deltaTime);

		// 毎フレームではなく設定した回復間隔を迎えたフレームだけHPを加算
		if (!regenerationTimer_.WasLoopedThisFrame()) {
			return;
		}

		RecoverHealth(healthRegenerationAmount_);

		if (status_.currentHealth >= status_.maxHealth) {
			regenerationTimer_.Stop();
		}
	}

	float Base::GetHealthRegenerationInterval() const {
		return healthRegenerationInterval_ /
			std::max(statusMultiplier_.healthRegenerationSpeed, 0.01f);
	}

	void Base::Update(float deltaTime) {

		// SceneManagerが前フレーム末尾に解決した座標を、今回の移動情報で上書きする前に確定
		movement_.CaptureCollisionResult(transform_.translate);

		lastDeltaTime_ = std::max(0.0f, deltaTime);

		// 入力移動と被弾判定より先に期限切れを反映し、効果終了後の倍率の残留を防止
		temporaryEffects_.Update(lastDeltaTime_);
		RefreshMovementSpeedMultiplier();
		UpdateHealthRegeneration(lastDeltaTime_);
		if (isDead_) {

			// 死亡後は入力を読まず空入力で重力と接地だけを継続
			lastMoveInput_ = {};
		} else {
			controller_.Update();
			lastMoveInput_ = controller_.GetMoveInput();
		}

		// Colliderへ最新座標を渡すため全Colliderの更新前に入力移動と重力落下を反映
		movement_.Update(lastDeltaTime_, transform_, camera_, lastMoveInput_);

		transform_.translate.x = std::clamp(transform_.translate.x, mapLimit_.min.x, mapLimit_.max.x);
		transform_.translate.y = std::clamp(transform_.translate.y, mapLimit_.min.y, mapLimit_.max.y);
		transform_.translate.z = std::clamp(transform_.translate.z, mapLimit_.min.z, mapLimit_.max.z);

		if (!isDead_ && MyInput::GetKeyboard()->IsTrigger(DIK_F3)) {
			transform_.translate.y = 100.0f;
		}

		if (!isDead_ && MyInput::GetKeyboard()->IsTrigger(DIK_F4)) {
			AddExp(static_cast<int>(status_.expToNextLevel));
		}

		// 一時効果の有効期限と独立して、押下の立ち上がりで無敵状態を切り替え
		if (!isDead_ && MyInput::GetKeyboard()->IsTrigger(DIK_F6)) {
			isDebugInvincible_ = !isDebugInvincible_;
		}
	}

	void Base::UpdateAppearance(float deltaTime) {
		Vector4 color = Color::White;
		if (damageFlashRemainingTime_ > 0.0f) {

			// 長い被弾Frameでも赤色を一度表示し、次のFrameで通常色への復帰を判定
			color = Color::Red;
			if (std::isfinite(deltaTime) && deltaTime > 0.0f) {
				damageFlashRemainingTime_ = std::max(0.0f, damageFlashRemainingTime_ - deltaTime);
			}
		}

		if (Model* model = MyModel::TryGet(model_)) {
			model->SetColor(color);
		}

		// Pause中のEditor再読み込みでも表示と座標を同期し、回転はゲーム進行側だけで更新
		UpdateDefenseModel(0.0f);
	}

	void Base::ResolveAfterCollision() {

		// Collider解決後の接地結果を移動状態とModel姿勢へ反映
		const bool isGroundContact = MyCollider::IsGroundContact(CollisionTag::PlayerMovementSphere, CollisionTag::MapBlock);
		const bool isSlopeGroundContact = MyCollider::IsSlopeGroundContact(CollisionTag::PlayerMovementSphere, CollisionTag::MapSlope);
		movement_.SetGroundContact(isGroundContact, isSlopeGroundContact, lastMoveInput_);
		movement_.UpdateWallClimb(lastDeltaTime_, lastMoveInput_, transform_);

		// 瞬間的な移動状態の成立時だけ足元のEffect Sequenceを一度再生
		if (!isDead_ && movement_.WasJumpStartedThisFrame()) {
			PlayMovementEffect("PlayerJump");
		} else if (!isDead_ && movement_.WasLandedThisFrame()) {
			PlayMovementEffect("PlayerLanding");
		}

		Model* model = MyModel::TryGet(model_);
		movement_.UpdateModelTransform(lastDeltaTime_, transform_, model, isSlopeGroundContact, std::numbers::pi_v<float>);

		if (model) {
			model->SetPosition(transform_.translate + Vector3{ 0.0f, -kMovementSphereRadius, 0.0f });
			model->SetScale(transform_.scale);

			if (!isDead_) {
				const Vector3 slideVelocity = movement_.GetSlideVelocity();
				const bool isCrouchingMoving =
					slideVelocity.x * slideVelocity.x + slideVelocity.z * slideVelocity.z > 1e-6f;
				animationController_.Update(
					movement_.GetCurrentMotion(),
					isCrouchingMoving,
					movement_.IsGrounded(),
					movement_.WasJumpStartedThisFrame(),
					*model
				);
			}
		}

		UpdateShadowTransform();
		UpdateDefenseModel(lastDeltaTime_);
		UpdateTemporaryEffectParticle(TemporaryEffectType::SpeedBoost, speedUpperParticle_);
		UpdateTemporaryEffectParticle(TemporaryEffectType::AttackBoost, attackUpperParticle_);

		// 描画結果とColliderのずれを検証できるよう判定形状を可視化
		Vector4 color = { 0.0f, 0.0f, 0.0f, 1.0f };
		MyDebugLine::AddShape(std::get<AABB>(hitBoxAABB_), color);
		MyDebugLine::AddShape(std::get<Sphere>(colliderShape_), color);
		MyDebugLine::AddShape(std::get<Sphere>(expGetSphere_), Vector4{ 0.0f,0.0f,1.0f,1.0f });
		MyDebugLine::AddShape(std::get<Sphere>(attackRangeSphere_), Vector4{ 1.0f,0.0f,0.0f,1.0f });
		MyDebugLine::AddShape(std::get<Sphere>(enemyDeleteRangeSphere_), Vector4{ 0.0f,1.0f,0.0f,1.0f });
	}

	void Base::UpdateShadowTransform() {
		
		const float maxGroundDistance = mapLimit_.max.y - mapLimit_.min.y;
		float groundY = 0.0f;
		float surfaceY = 0.0f;
		bool foundGround = false;

		if (MyCollider::TryGetGroundSurfaceY(transform_.translate, CollisionTag::MapBlock, surfaceY, maxGroundDistance)) {
			groundY = surfaceY;
			foundGround = true;
		}

		// MapBlockとSlopeが重なる場所ではPlayerに最も近い上側の地表を採用
		if (MyCollider::TryGetGroundSurfaceY(transform_.translate, CollisionTag::MapSlope, surfaceY, maxGroundDistance) &&
			(!foundGround || surfaceY > groundY)) {
			groundY = surfaceY;
			foundGround = true;
		}

		landingMarker_.SetVisible(foundGround && !movement_.IsGrounded());
		if (!foundGround) {
			return;
		}

		landingMarkerTransform_.translate = {
			transform_.translate.x,
			groundY,
			transform_.translate.z
		};
		
		// ShadowModelの拡縮に影響されないよう着地点Markerには地表座標だけを同期
		Transform3D landingMarkerTransform;
		landingMarkerTransform.translate = landingMarkerTransform_.translate;
		landingMarker_.SetTransform(landingMarkerTransform);
	}

	void Base::PlayMovementEffect(const std::string& assetName) const {
		MadoEngine::EffectSequence::EffectSequencePlayDesc desc;
		desc.rootTransform.translate = transform_.translate + Vector3{ 0.0f, -kMovementSphereRadius, 0.0f };
		desc.sceneType = sceneType_;
		desc.loopOverride = false;
		MadoEngine::EffectSequence::EffectSequenceSystem::GetInstance().Play(assetName, desc);
	}

	Vector3 Base::GetModelPosition() const {
		if (Model* model = MyModel::TryGet(model_)) {
			return model->GetPosition();
		}

		// Modelが利用できない間もゲーム座標から同じ基準位置を返却
		return transform_.translate + Vector3{ 0.0f, -kMovementSphereRadius, 0.0f };
	}

	void Base::DrawImGui() {

#ifdef USE_IMGUI

		ImGui::Begin("プレイヤー");
		const Vector3 slideVelocity = movement_.GetSlideVelocity();
		const Vector3 jumpMoveVelocity = movement_.GetJumpMoveVelocity();
		const Vector3 knockbackVelocity = movement_.GetKnockbackVelocity();
		const float velocityY = movement_.GetVelocityY();
		const float horizontalVelocityX = slideVelocity.x + jumpMoveVelocity.x + knockbackVelocity.x;
		const float horizontalVelocityZ = slideVelocity.z + jumpMoveVelocity.z + knockbackVelocity.z;
		const float horizontalSpeed = std::sqrt(horizontalVelocityX * horizontalVelocityX + horizontalVelocityZ * horizontalVelocityZ);
		const float jumpMoveBoostSpeed = std::sqrt(jumpMoveVelocity.x * jumpMoveVelocity.x + jumpMoveVelocity.z * jumpMoveVelocity.z);
		const float knockbackSpeed = std::sqrt(knockbackVelocity.x * knockbackVelocity.x + knockbackVelocity.z * knockbackVelocity.z);
		const float currentSpeed = std::sqrt(horizontalSpeed * horizontalSpeed + velocityY * velocityY);
		MovementParams& movementParams = movement_.GetParams();
		ImGui::Text("現在の動作: %s", ToMotionText(movement_.GetCurrentMotion()));
		ImGui::Text("速度: %.2f", currentSpeed);
		ImGui::Text("水平速度: %.2f", horizontalSpeed);
		ImGui::Text("Y速度: %.2f", velocityY);
		ImGui::Text("ジャンプ横初速: %.2f", jumpMoveBoostSpeed);
		ImGui::Text("ノックバック速度: %.2f", knockbackSpeed);
		ImGui::Text("壁上り: %s", [&]() {
			if (movement_.IsWallClimbing()) {
				return ("有効");
			} else {
				return ("無効");
			}
		}());
		ImGui::Text(
			"壁上り時間: %.2f / %.2f",
			movement_.GetWallClimbElapsedTime(),
			movementParams.wallClimbMaxDuration_
		);
		ImGui::Separator();
		ImGui::TextDisabled("移動設定はDebug ParametersのPlayerから編集できます");
		ImGui::End();

		ImGui::Begin("プレイヤーステータス");

		ImGui::Text("Health : %d / %d", status_.currentHealth, status_.maxHealth);
		ImGui::Text("Shield : %d / %d", status_.currentShield, status_.maxShield);
		ImGui::Separator();
		ImGui::Text("Lv : %d", status_.level);
		ImGui::Text("CurrentExp : %d", status_.currentExp);
		ImGui::Text("NextLvExp  : %d", status_.expToNextLevel);
		ImGui::Separator();
		ImGui::Text("Money : %d", status_.currentMoney);
		ImGui::Text("Karma : %d", status_.karmaCount);

		ImGui::End();

#endif // USE_IMGUI
	}

}
