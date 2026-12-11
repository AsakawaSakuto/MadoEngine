#include "Model.h"
#include "ModelManager.h"
#include "Resource/SharedSkinningAnimation.h"
#include "Core/View/SRVManager.h"
#include "Render/Shadow/ShadowMap.h"
#include "Shader/RootSignatureManager.h"
#include "../Animation/AnimationFunction.h"
#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <utility>

namespace {

	constexpr UINT kModelRootMaterial = 0;
	constexpr UINT kModelRootTransform = 1;
	constexpr UINT kModelRootTexture = 2;
	constexpr UINT kModelRootCamera = 3;
	constexpr UINT kModelRootEnvironment = 4;
	constexpr UINT kModelRootLight = 5;
	constexpr UINT kModelRootShadow = 6;
	constexpr UINT kModelRootShadowMap = 7;
	constexpr UINT kSkinningRootPalette = 4;
	constexpr UINT kSkinningRootEnvironment = 5;
	constexpr UINT kSkinningRootLight = 6;
	constexpr UINT kSkinningRootShadow = 7;
	constexpr UINT kSkinningRootShadowMap = 8;
	constexpr float kShadowCompareBias = 0.00005f;

	/// @brief Json配列からVector3を読み込み
	/// @param json 読み込むJson
	/// @param fallback 読み込みに失敗した場合の値
	/// @return 読み込んだVector3
	Vector3 ReadVector3(const nlohmann::json& json, const Vector3& fallback) {
		if (!json.is_array() || json.size() < 3) {
			return fallback;
		}

		return {
			json.at(0).get<float>(),
			json.at(1).get<float>(),
			json.at(2).get<float>(),
		};
	}

	/// @brief Json配列からVector4を読み込み
	/// @param json 読み込むJson
	/// @param fallback 読み込みに失敗した場合の値
	/// @return 読み込んだVector4
	Vector4 ReadVector4(const nlohmann::json& json, const Vector4& fallback) {
		if (!json.is_array() || json.size() < 4) {
			return fallback;
		}

		return {
			json.at(0).get<float>(),
			json.at(1).get<float>(),
			json.at(2).get<float>(),
			json.at(3).get<float>(),
		};
	}

	/// @brief 平行光源の方向を正規化
	/// @param direction 正規化する方向
	/// @return 正規化済み方向、0ベクトルの場合は下向き
	Vector3 NormalizeLightDirection(const Vector3& direction) {
		Vector3 normalized = direction.Normalized();
		if (normalized.LengthSq() == 0.0f) {
			normalized = { 0.0f, -1.0f, 0.0f };
		}
		return normalized;
	}

	/// @brief レイとAABBの交差距離を計算
	/// @param rayOrigin レイの始点
	/// @param rayDirection 正規化済みのレイ方向
	/// @param boxMin AABBの最小座標
	/// @param boxMax AABBの最大座標
	/// @param maxDistance 判定する最大距離
	/// @param outDistance ヒットした距離の出力先
	/// @return レイがAABBにヒットした場合はtrue
	bool IntersectRayAABB(
		const Vector3& rayOrigin,
		const Vector3& rayDirection,
		const Vector3& boxMin,
		const Vector3& boxMax,
		float maxDistance,
		float& outDistance) {
		float tMin = 0.0f;
		float tMax = maxDistance;

		for (int axis = 0; axis < 3; ++axis) {
			const float origin = rayOrigin[axis];
			const float direction = rayDirection[axis];
			const float minValue = boxMin[axis];
			const float maxValue = boxMax[axis];

			if (std::abs(direction) < 0.0001f) {
				if (origin < minValue || origin > maxValue) {
					return false;
				}
				continue;
			}

			float t1 = (minValue - origin) / direction;
			float t2 = (maxValue - origin) / direction;
			if (t1 > t2) {
				std::swap(t1, t2);
			}

			tMin = (std::max)(tMin, t1);
			tMax = (std::min)(tMax, t2);
			if (tMin > tMax) {
				return false;
			}
		}

		outDistance = tMin;
		return true;
	}

	/// @brief スキニングモデル用のシャドウマップ生成PSO設定を作成
	/// @return スキニングモデル用のシャドウマップ生成PSO設定
	MadoEngine::Render::PSODesc CreateSkinningShadowPSODesc() {
		MadoEngine::Render::PSODesc desc = MadoEngine::Render::ShadowMap::CreatePSODesc();
		desc.inputLayout = MadoEngine::Render::InputLayoutType::SkinningModel;
		desc.vsKey = "Object3d/Shadow/SkinningShadowMap.VS";
		desc.rootSigKey = "SkinningModel.RootSig";
		return desc;
	}


} // namespace

Model::Model(std::string objectName) {
	objectName_ = objectName;
	color_ = { 1.0f, 1.0f, 1.0f, 1.0f };
	isVisible_ = true;
}

Model::~Model() {
	if (skinClusterIndex_ != UINT32_MAX) {
		MadoEngine::Core::SRVManager::GetInstance().Free(skinClusterIndex_);
		skinClusterIndex_ = UINT32_MAX;
	}
}

void Model::Initialize(ID3D12Device* device, ID3D12GraphicsCommandList* commandList, const ModelSharedData& sharedData) {
	Initialize(device, commandList, sharedData, nullptr, 0);
}

void Model::Initialize(ID3D12Device* device, ID3D12GraphicsCommandList* commandList, const ModelSharedData& sharedData,
	MadoEngine::SharedSkinningAnimation* sharedSkinningAnimation, std::uint32_t sharedSkinningPhaseGroup) {
	assert(device);
	assert(commandList);

	device_ = device;
	commandList_ = commandList;
	sharedData_ = &sharedData;
	sharedSkinningAnimation_ = sharedSkinningAnimation;
	sharedSkinningPhaseGroup_ = sharedSkinningPhaseGroup;

	InitializeInstanceResources();
}

Vector3 Model::GetVertexPosition(uint32_t vertexIndex) const {
	if (!sharedData_ || vertexIndex >= sharedData_->modelData.vertices.size()) {
		return {};
	}

	const Vector4& position = sharedData_->modelData.vertices[vertexIndex].position;
	return { position.x, position.y, position.z };
}

size_t Model::GetVertexCount() const {
	if (!sharedData_) {
		return 0;
	}

	return sharedData_->modelData.vertices.size();
}

bool Model::TryGetVertexWorldPosition(uint32_t vertexIndex, Vector3& outPosition) const {
	if (!sharedData_ || vertexIndex >= sharedData_->modelData.vertices.size()) {
		return false;
	}

	Vector3 localPosition = GetVertexPosition(vertexIndex);
	const SkinCluster& skinCluster = GetSkinCluster();
	if (type_ == ModelType::Skinning && vertexIndex < skinCluster.mappedInfluence.size()) {

		// JointごとのSkeleton空間変換をWeight合成して現在Poseの頂点位置を復元
		const VertexInfluence& influence = skinCluster.mappedInfluence[vertexIndex];
		Vector3 skinnedPosition{};
		for (uint32_t influenceIndex = 0; influenceIndex < kNumMaxInfluence; ++influenceIndex) {
			const float weight = influence.weights[influenceIndex];
			const int32_t jointIndex = influence.jointIndices[influenceIndex];
			if (weight <= 0.0f ||
				jointIndex < 0 ||
				static_cast<size_t>(jointIndex) >= skinCluster.mappedPalette.size()) {
				continue;
			}

			skinnedPosition +=
				Matrix::Transform(
					localPosition,
					skinCluster.mappedPalette[static_cast<size_t>(jointIndex)].skeletonSpaceMatrix
				) * weight;
		}

		localPosition = skinnedPosition;
	}

	const Camera* billboardCamera = [&]() -> const Camera* {
		if (usebillbord_) {
			return (&camera_);
		} else {
			return (nullptr);
		}
	}();
	Matrix4x4 worldMatrix = MakeWorldMatrix(billboardCamera);
	if (type_ == ModelType::Animated) {

		// Animation Root NodeのLocal変換をModel World変換より先に適用
		worldMatrix = Matrix::Multiply(animationRootLocalMatrix_, worldMatrix);
	}

	outPosition = Matrix::Transform(localPosition, worldMatrix);
	return true;
}

void Model::FromJson(const nlohmann::json& json) {
	SetPosition(ReadVector3(json.value("position", nlohmann::json::array()), GetPosition()));
	SetScale(ReadVector3(json.value("scale", nlohmann::json::array()), GetScale()));
	SetRotation(ReadVector3(json.value("rotation", nlohmann::json::array()), GetRotation()));
	SetColor(ReadVector4(json.value("color", nlohmann::json::array()), GetColor()));
	SetSceneType(SceneTypeFromString(json.value("scene", SceneTypeToString(sceneType_))));
	SetRenderLayer(MadoEngine::Render::RenderLayerFromString(
		json.value("layer", MadoEngine::Render::RenderLayerToString(GetRenderLayer()))));
	SetVisible(json.value("visible", IsVisible()));
	SetUseBillboard(json.value("billboard", IsUseBillboard()));
	SetBillboardYAxisOnly(json.value("billboardYAxisOnly", IsBillboardYAxisOnly()));
	SetCameraTranslateOffset(ReadVector3(
		json.value("cameraTranslateOffset", nlohmann::json::array()),
		GetCameraTranslateOffset()
	));
	SetCastShadow(json.value("castShadow", CanCastShadow()));
	SetReceiveShadow(json.value("receiveShadow", CanReceiveShadow()));
	SetFrustumCullingEnabled(json.value("frustumCulling", IsFrustumCullingEnabled()));
	SetLightingEnabled(json.value("lighting", IsLightingEnabled()));
	SetReceiveLightMask(json.value("receiveLightMask", GetReceiveLightMask()));

	ResetTexture();
	const std::string textureName = json.value("texture", "");
	if (!textureName.empty()) {
		SetTexture(textureName);
	}
}

nlohmann::json Model::ToJson() const {
	nlohmann::json json = {
		{ "type", "Model3D" },
		{ "name", objectName_ },
		{ "position", { transform_.translate.x, transform_.translate.y, transform_.translate.z } },
		{ "scale", { transform_.scale.x, transform_.scale.y, transform_.scale.z } },
		{ "rotation", { transform_.rotate.x, transform_.rotate.y, transform_.rotate.z } },
		{ "color", { color_.x, color_.y, color_.z, color_.w } },
		{ "scene", SceneTypeToString(sceneType_) },
		{ "layer", MadoEngine::Render::RenderLayerToString(GetRenderLayer()) },
		{ "visible", IsVisible() },
		{ "billboard", IsUseBillboard() },
		{ "billboardYAxisOnly", IsBillboardYAxisOnly() },
		{ "cameraTranslateOffset", {
			cameraTranslateOffset_.x,
			cameraTranslateOffset_.y,
			cameraTranslateOffset_.z
		} },
		{ "castShadow", CanCastShadow() },
		{ "receiveShadow", CanReceiveShadow() },
		{ "frustumCulling", IsFrustumCullingEnabled() },
		{ "lighting", IsLightingEnabled() },
		{ "receiveLightMask", GetReceiveLightMask() },
	};

	if (HasTextureOverride()) {
		json["texture"] = textureOverrideName_;
	}

	return json;
}

bool Model::SetTexture(const std::string& textureName) {
	if (!IRenderObject3d::SetTexture(textureName)) {
		return false;
	}

	textureOverrideName_ = textureName;
	return true;
}

bool Model::ResetTexture() {
	if (!sharedData_ || sharedData_->textureNames.empty() || sharedData_->textureIndices.empty()) {
		return false;
	}

	textureNames_ = sharedData_->textureNames;
	textureIndices_ = sharedData_->textureIndices;
	textureName_ = textureNames_.front();
	textureIndex_ = textureIndices_.front();
	textureOverrideName_.clear();
	return true;
}

bool Model::SetSpriteSheetAnimation(const MadoEngine::SpriteSheetAnimationSettings& settings) {
	if (!spriteSheetAnimator_.SetAnimation(settings)) {
		return false;
	}

	// 設定直後から先頭コマを参照し、再生開始までシート全体が表示される状態を回避
	UpdateSpriteSheetUVMatrix();
	return true;
}

bool Model::PlaySpriteSheetAnimation(bool restart) {
	if (!spriteSheetAnimator_.Play(restart)) {
		return false;
	}

	// 再生し直した先頭コマを次回の時間更新より先にUVへ反映
	UpdateSpriteSheetUVMatrix();
	return true;
}

void Model::StopSpriteSheetAnimation() {
	spriteSheetAnimator_.Stop();
	UpdateSpriteSheetUVMatrix();
}

void Model::ClearSpriteSheetAnimation() {
	spriteSheetAnimator_.Clear();
	UpdateSpriteSheetUVMatrix();
}

void Model::UpdateSpriteSheetUVMatrix() {
	const Transform2D frameUV = spriteSheetAnimator_.GetUVTransform();
	spriteSheetUVMatrix_ = Matrix::MakeIdentity();
	spriteSheetUVMatrix_.m[0][0] = frameUV.scale.x;
	spriteSheetUVMatrix_.m[1][1] = frameUV.scale.y;
	spriteSheetUVMatrix_.m[3][0] = frameUV.translate.x;
	spriteSheetUVMatrix_.m[3][1] = frameUV.translate.y;
}

void Model::SetLightingEnabled(bool enabled) {
	enableLighting_ = enabled;

	// Draw直前の設定変更も全Materialへ反映するためCPU側の共通設定を更新
	if (enabled) {
		materialData_.enableLighting = 1;
	} else {
		materialData_.enableLighting = 0;
	}
}

void Model::SetColorOverride(const std::optional<Vector3>& color) {
	materialData_.useColorOverride = color.has_value();
	if (color.has_value()) {
		materialData_.colorOverride = *color;
	}
}

void Model::SetDirectionalLight(const DirectionalLight& light) {
	directionalLight_ = light;
	directionalLight_.direction = NormalizeLightDirection(light.direction);
}

void Model::SetDirectionalLightEnabled(bool enabled) {
	if (enabled) {
		directionalLight_.useLight = 1u;
	} else {
		directionalLight_.useLight = 0u;
	}
}

void Model::SetDirectionalLightDirection(const Vector3& direction) {
	directionalLight_.direction = NormalizeLightDirection(direction);
}

void Model::SetDirectionalLightColor(const Vector4& color) {
	directionalLight_.color = color;
}

void Model::SetDirectionalLightIntensity(float intensity) {
	directionalLight_.intensity = (std::max)(0.0f, intensity);
}

void Model::SetUseHalfLambert(bool enabled) {
	if (enabled) {
		directionalLight_.useHalfLambert = 1u;
	} else {
		directionalLight_.useHalfLambert = 0u;
	}
}

void Model::SetSceneType(SceneType sceneType) {
	if (sceneType_ != sceneType) {
		RebindSharedSkinningAnimation(sceneType, GetRenderLayer());
		sceneType_ = sceneType;
	}
	UpdateLightGpuData();
}

void Model::SetRenderLayer(MadoEngine::Render::RenderLayer layer) {
	if (GetRenderLayer() == layer) {
		return;
	}
	RebindSharedSkinningAnimation(sceneType_, layer);
	IRenderObject3d::SetRenderLayer(layer);
}

void Model::RebindSharedSkinningAnimation(SceneType sceneType, MadoEngine::Render::RenderLayer layer) {
	if (sharedSkinningAnimation_) {

		// 移動元のSceneが破棄されても参照を維持できるよう変更先のパレットへ接続
		sharedSkinningAnimation_ = MadoEngine::ModelManager::GetInstance().GetOrCreateSharedSkinningAnimation(
			sceneType, layer, *sharedData_, sharedSkinningPhaseGroup_);
	}
}

void Model::SetReceiveLightMask(LightLayerMask receiveLightMask) {
	receiveLightMask_ = receiveLightMask;
	UpdateLightGpuData();
}

void Model::SetShadowMap(
	D3D12_GPU_DESCRIPTOR_HANDLE shadowMapSrv,
	const Matrix4x4& lightViewProjection,
	uint32_t width,
	uint32_t height) {
	shadowMapSrvHandle_ = shadowMapSrv;
	shadowLightViewProjection_ = lightViewProjection;
	shadowMapWidth_ = width;
	shadowMapHeight_ = height;
	UpdateReceiveShadowGpuData();
}

void Model::InitializeInstanceResources() {
	assert(sharedData_);

	type_ = sharedData_->type;
	psoDesc_ = sharedData_->psoDesc;
	if (type_ == ModelType::Animated) {
		animationRootLocalMatrix_ = sharedData_->modelData.rootNode.localMatrix;
	}
	textureNames_ = sharedData_->textureNames;
	textureIndices_ = sharedData_->textureIndices;
	if (!textureNames_.empty() && !textureIndices_.empty()) {
		textureName_ = textureNames_[0];
		textureIndex_ = textureIndices_[0];
	}

	// 共有再生の個体は位相グループの骨格とPaletteを参照し、個別再生のときだけ骨格を確保
	if (!sharedSkinningAnimation_ && (type_ == ModelType::Skinning || type_ == ModelType::Animated)) {
		skeletonData_ = CreateSkeleton(sharedData_->modelData.rootNode);
		if (type_ == ModelType::Skinning) {
			skinClusterIndex_ = MadoEngine::Core::SRVManager::GetInstance().Allocate();
			skinClusterData_ = CreateSkinCluster(device_, skeletonData_, sharedData_->modelData, skinClusterIndex_);
		}
	}
	if (!sharedSkinningAnimation_) {
		animator_.Initialize(&sharedData_->animationSet, skeletonData_);
	}

	// 最初のUpdateより先に描画される場合に備えてSkinning Paletteを更新対象に登録
	isAnimationPoseDirty_ = type_ == ModelType::Skinning && !skeletonData_.joints.empty();

	materialBuffer_.Initialize(device_.Get(), sharedData_->modelData.materialColors);
	materialData_.color = color_;
	if (enableLighting_) {
		materialData_.enableLighting = 1;
	} else {
		materialData_.enableLighting = 0;
	}
	materialData_.uvTransformMatrix = Matrix::MakeIdentity();
	if (useEnvironmentMap_) {
		materialData_.useEnvironmentMap = 1;
	} else {
		materialData_.useEnvironmentMap = 0;
	}

	transformationData_ = CreateMappedBuffer<ModelTransformationMatrix>(device_.Get(), transformationResource_);
	transformationData_->WVP = Matrix::MakeIdentity();
	transformationData_->World = Matrix::MakeIdentity();
	transformationData_->WorldInverseTranspose = Matrix::MakeIdentity();

	shadowTransformationData_ = CreateMappedBuffer<ModelTransformationMatrix>(device_.Get(), shadowTransformationResource_);
	shadowTransformationData_->WVP = Matrix::MakeIdentity();
	shadowTransformationData_->World = Matrix::MakeIdentity();
	shadowTransformationData_->WorldInverseTranspose = Matrix::MakeIdentity();

	shadowGpuData_ = CreateMappedBuffer<ModelShadowGpuData>(device_.Get(), shadowGpuDataResource_);
	UpdateReceiveShadowGpuData();

	cameraData_ = CreateMappedBuffer<CameraForGPU>(device_.Get(), cameraResource_);

	directionalLight_.direction = NormalizeLightDirection(directionalLight_.direction);

	lightGpuData_ = CreateMappedBuffer<LightGpuData>(device_.Get(), lightGpuDataResource_);
	UpdateLightGpuData();
}

Matrix4x4 Model::MakeWorldMatrix(const Camera* billboardCamera) const {
	if (!usebillbord_ || !billboardCamera) {
		return Matrix::MakeAffine(transform_.scale, transform_.rotate, transform_.translate);
	}

	Matrix4x4 scaleMatrix = Matrix::MakeScale(transform_.scale);
	Matrix4x4 rotateMatrix = Matrix::MakeAffine({ 1.0f, 1.0f, 1.0f }, transform_.rotate, { 0.0f, 0.0f, 0.0f });
	Matrix4x4 cameraTranslateMatrix = Matrix::MakeTranslate(cameraTranslateOffset_);
	Matrix4x4 billboardMatrix;
	if (billboardYAxisOnly_) {

		// Cameraの俯仰角とRollを除外し、YawだけでワールドY軸に直立した向きを維持
		billboardMatrix = Matrix::MakeRotateY(billboardCamera->GetRotation().y);
	} else {

		// 全軸ビルボードではCameraの回転全体を使い、平行移動成分だけを除去
		billboardMatrix = Matrix::Inverse(billboardCamera->GetViewMatrix());
		billboardMatrix.m[3][0] = 0.0f;
		billboardMatrix.m[3][1] = 0.0f;
		billboardMatrix.m[3][2] = 0.0f;
		billboardMatrix.m[3][3] = 1.0f;
	}

	Matrix4x4 translateMatrix = Matrix::MakeTranslate(transform_.translate);

	// Model回転後のOffsetをBillboard回転してCamera基底のWorld移動へ変換
	return Matrix::Multiply(
		Matrix::Multiply(
			Matrix::Multiply(
				Matrix::Multiply(scaleMatrix, rotateMatrix),
				cameraTranslateMatrix
			),
			billboardMatrix
		),
		translateMatrix
	);
}

void Model::UpdateLightGpuData() {
	if (!lightGpuData_) {
		return;
	}

	*lightGpuData_ = LightManager::GetInstance().GetCachedGpuData(sceneType_, receiveLightMask_);
}

void Model::Update(float deltaTime) {
	Update(deltaTime, deltaTime);
}

void Model::Update(float deltaTime, float spriteSheetDeltaTime) {
	Update(deltaTime, spriteSheetDeltaTime, animationFrameIndex_ + 1, false);
}

void Model::Update(float deltaTime, float spriteSheetDeltaTime, std::uint64_t frameIndex, bool isSkeletalAnimationPaused) {
	if (!sharedData_ || !transformationData_ || !cameraData_) {
		return;
	}

	animationFrameIndex_ = frameIndex;

	// 描画対象を選ばない専用Animatorでコマを進め、変更があった時だけシート用行列を更新
	if (spriteSheetAnimator_.Update(spriteSheetDeltaTime)) {
		UpdateSpriteSheetUVMatrix();
	}

	if (type_ != ModelType::Static && !skeletonData_.joints.empty()) {

		if (!isSkeletalAnimationPaused) {

			// 再生中は描画範囲外でも時刻を進め、画面復帰時の歩行位相を維持
			animator_.AdvanceTime(deltaTime);
			isAnimationPoseDirty_ = true;
		}

		// 停止中も初期姿勢などの保留中の更新を一度だけ反映
		if (type_ != ModelType::Skinning || !deferSkinningUntilDraw_) {
			UpdateAnimationPose();
		}
	}

	cameraData_->worldPosition = camera_.GetPosition();
	UpdateTransformGpuData(camera_);

	Matrix4x4 scale = Matrix::MakeIdentity();
	scale.m[0][0] = uvTransform_.scale.x;
	scale.m[1][1] = uvTransform_.scale.y;

	Matrix4x4 rot = Matrix::MakeIdentity();
	rot.m[0][0] = std::cos(uvTransform_.rotate);
	rot.m[0][1] = -std::sin(uvTransform_.rotate);
	rot.m[1][0] = std::sin(uvTransform_.rotate);
	rot.m[1][1] = std::cos(uvTransform_.rotate);

	Matrix4x4 trans = Matrix::MakeIdentity();
	trans.m[3][0] = uvTransform_.translate.x;
	trans.m[3][1] = uvTransform_.translate.y;

	// UV変換をScale、Rotation、Translation順で合成してMaterialの共通設定へ反映
	materialData_.color = color_;
	if (enableLighting_) {
		materialData_.enableLighting = 1;
	} else {
		materialData_.enableLighting = 0;
	}
	materialData_.uvTransformMatrix = scale * rot * trans;
	if (spriteSheetAnimator_.IsConfigured()) {

		// 手動UVの回転と拡縮を各コマ内へ適用し、シート解除後も元のUV設定を維持
		materialData_.uvTransformMatrix = Matrix::Multiply(materialData_.uvTransformMatrix, spriteSheetUVMatrix_);
	}
	if (useEnvironmentMap_) {
		materialData_.useEnvironmentMap = 1;
	} else {
		materialData_.useEnvironmentMap = 0;
	}
}

void Model::UpdateAnimationPose() {
	if (!isAnimationPoseDirty_) {
		return;
	}

	// 同一Frameの通常描画と影描画で再利用できるよう現在のPoseを一度だけ反映
	animator_.ApplyCurrentPose(skeletonData_);
	UpdateAnimation(skeletonData_);
	if (type_ == ModelType::Skinning) {
		UpdateCluster(skinClusterData_, skeletonData_);
	} else if (type_ == ModelType::Animated &&
		skeletonData_.root >= 0 &&
		static_cast<std::size_t>(skeletonData_.root) < skeletonData_.joints.size()) {

		// Node Animation ModelはRoot JointのLocal行列をObject Transformより先に適用
		animationRootLocalMatrix_ = skeletonData_.joints[static_cast<std::size_t>(skeletonData_.root)].localMatrix;
	}
	isAnimationPoseDirty_ = false;
}

void Model::SetDeferSkinningUntilDraw(bool enabled, std::uint32_t frameInterval, std::uint32_t frameOffset) {
	deferSkinningUntilDraw_ = enabled;
	skinningUpdateInterval_ = (std::max)(frameInterval, 1u);
	skinningUpdateOffset_ = frameOffset % skinningUpdateInterval_;
	lastSkinningDrawFrame_.reset();
}

void Model::UpdateAnimationPoseForDraw() {
	if (!deferSkinningUntilDraw_ || skinningUpdateInterval_ == 1) {
		UpdateAnimationPose();
		return;
	}

	// 初回と画面復帰時は更新順を待たず、現在時刻のPoseで表示
	const bool isResumingDraw = !lastSkinningDrawFrame_ || animationFrameIndex_ - *lastSkinningDrawFrame_ > 1;
	lastSkinningDrawFrame_ = animationFrameIndex_;
	if (isResumingDraw || animationFrameIndex_ % skinningUpdateInterval_ == skinningUpdateOffset_) {
		UpdateAnimationPose();
	}
}

bool Model::PlayAnimation(std::string_view clipName, float blendDuration, bool restart) {
	if (sharedSkinningAnimation_) {

		// 個体からの再開やClip変更で同じ位相の他の個体へ影響しないよう共有中は継続のみ許可
		return !restart && clipName == sharedSkinningAnimation_->GetClipName();
	}

	if (deferSkinningUntilDraw_ && isAnimationPoseDirty_ &&
		(restart || clipName != animator_.GetCurrentClipName()) && HasAnimationClip(clipName)) {

		// 画面外でClipが切り替わる場合も現在時刻のPoseを遷移開始姿勢として使用
		animator_.ApplyCurrentPose(skeletonData_);
	}
	return animator_.Play(clipName, blendDuration, restart);
}

bool Model::HasAnimationClip(std::string_view clipName) const {
	if (sharedSkinningAnimation_) {
		return clipName == sharedSkinningAnimation_->GetClipName();
	}
	return sharedData_ && sharedData_->animationSet.FindClip(clipName) != nullptr;
}

std::string_view Model::GetCurrentAnimationName() const {
	if (sharedSkinningAnimation_) {
		return sharedSkinningAnimation_->GetClipName();
	}
	return animator_.GetCurrentClipName();
}

const SkinCluster& Model::GetSkinCluster() const {
	if (sharedSkinningAnimation_) {
		return sharedSkinningAnimation_->GetSkinCluster(sharedSkinningPhaseGroup_);
	}
	return skinClusterData_;
}

void Model::UpdateTransformGpuData(const Camera& camera) {
	if (!transformationData_) {
		return;
	}

	worldMatrix_ = MakeWorldMatrix(&camera);
	Matrix4x4 worldViewProjectionMatrix = Matrix::Multiply(worldMatrix_, camera.GetViewProjectionMatrix());
	Matrix4x4 worldInverseTransposeMatrix = Matrix::Transpose(Matrix::Inverse(worldMatrix_));

	// Node Animation型だけRoot Local行列をWorld変換の前段へ追加
	switch (type_) {
	case ModelType::Animated:
		transformationData_->WVP = Matrix::Multiply(animationRootLocalMatrix_, worldViewProjectionMatrix);
		transformationData_->World = Matrix::Multiply(animationRootLocalMatrix_, worldMatrix_);
		break;
	case ModelType::Skinning:
	case ModelType::Static:
	default:
		transformationData_->WVP = worldViewProjectionMatrix;
		transformationData_->World = worldMatrix_;
		break;
	}

	transformationData_->WorldInverseTranspose = worldInverseTransposeMatrix;
}

void Model::UpdateShadowTransformGpuData(const Matrix4x4& lightViewProjection, const Camera* billboardCamera) {
	if (!shadowTransformationData_) {
		return;
	}

	worldMatrix_ = MakeWorldMatrix(billboardCamera);
	Matrix4x4 worldViewProjectionMatrix = Matrix::Multiply(worldMatrix_, lightViewProjection);

	switch (type_) {
	case ModelType::Animated:
		shadowTransformationData_->WVP = Matrix::Multiply(animationRootLocalMatrix_, worldViewProjectionMatrix);
		shadowTransformationData_->World = Matrix::Multiply(animationRootLocalMatrix_, worldMatrix_);
		break;
	case ModelType::Skinning:
	case ModelType::Static:
	default:
		shadowTransformationData_->WVP = worldViewProjectionMatrix;
		shadowTransformationData_->World = worldMatrix_;
		break;
	}

	shadowTransformationData_->WorldInverseTranspose = Matrix::MakeIdentity();
}

void Model::UpdateReceiveShadowGpuData() {
	if (!shadowGpuData_) {
		return;
	}

	shadowGpuData_->lightViewProjection = shadowLightViewProjection_;
	shadowGpuData_->shadowMapInfo = {
		static_cast<float>(shadowMapWidth_),
		static_cast<float>(shadowMapHeight_),
		kShadowCompareBias,
		0.0f
	};
	if ((receiveShadow_ && shadowMapSrvHandle_.ptr != 0)) {
		shadowGpuData_->useShadow = 1u;
	} else {
		shadowGpuData_->useShadow = 0u;
	}
}

bool Model::CalculateWorldAABB(Vector3& outMin, Vector3& outMax, const Camera* billboardCamera) const {
	if (!sharedData_ || !sharedData_->modelData.bounds.isValid) {
		return false;
	}

	const ModelBounds& bounds = sharedData_->modelData.bounds;
	Matrix4x4 cullingMatrix = MakeWorldMatrix(billboardCamera);

	// Animated ModelのRoot Node変換も描画時と同じ順序で包含範囲へ反映
	if (type_ == ModelType::Animated) {
		cullingMatrix = Matrix::Multiply(animationRootLocalMatrix_, cullingMatrix);
	}

	const Vector3 corners[8] = {
		{ bounds.min.x, bounds.min.y, bounds.min.z },
		{ bounds.max.x, bounds.min.y, bounds.min.z },
		{ bounds.min.x, bounds.max.y, bounds.min.z },
		{ bounds.max.x, bounds.max.y, bounds.min.z },
		{ bounds.min.x, bounds.min.y, bounds.max.z },
		{ bounds.max.x, bounds.min.y, bounds.max.z },
		{ bounds.min.x, bounds.max.y, bounds.max.z },
		{ bounds.max.x, bounds.max.y, bounds.max.z }
	};

	outMin = { FLT_MAX, FLT_MAX, FLT_MAX };
	outMax = { -FLT_MAX, -FLT_MAX, -FLT_MAX };

	// Local AABBの8頂点を変換して回転後も包含するWorld AABBを再構築
	for (const Vector3& corner : corners) {
		const Vector3 world = Matrix::Transform(corner, cullingMatrix);
		outMin.x = (std::min)(outMin.x, world.x);
		outMin.y = (std::min)(outMin.y, world.y);
		outMin.z = (std::min)(outMin.z, world.z);
		outMax.x = (std::max)(outMax.x, world.x);
		outMax.y = (std::max)(outMax.y, world.y);
		outMax.z = (std::max)(outMax.z, world.z);
	}

	return true;
}

bool Model::IsInsideCameraFrustum(const Camera& camera) const {
	if (!enableFrustumCulling_) {
		return true;
	}

	Vector3 worldMin;
	Vector3 worldMax;
	if (!CalculateWorldAABB(worldMin, worldMax, &camera)) {
		return true;
	}

	return camera.GetFrustum().IntersectsAABB(worldMin, worldMax);
}

bool Model::Raycast(const Vector3& rayOrigin, const Vector3& rayDirection, float maxDistance, float& outDistance) const {
	if (!sharedData_ || !isVisible_) {
		return false;
	}

	Vector3 worldMin;
	Vector3 worldMax;
	const Camera* billboardCamera = [&]() -> const Camera* {
		if (usebillbord_) {
			return (&camera_);
		} else {
			return (nullptr);
		}
	}();
	if (!CalculateWorldAABB(worldMin, worldMax, billboardCamera)) {
		return false;
	}

	return IntersectRayAABB(rayOrigin, rayDirection, worldMin, worldMax, maxDistance, outDistance);
}


void Model::Draw(const Camera& useCamera) {
	if (!sharedData_ || !isVisible_) {
		return;
	}

	camera_ = useCamera;
	if (cameraData_) {
		cameraData_->worldPosition = camera_.GetPosition();
	}

	if (!IsInsideCameraFrustum(useCamera)) {
		return;
	}

	// 個別再生は従来の更新間隔を適用し、共有再生は描画に使う位相だけを評価
	if (!sharedSkinningAnimation_) {
		UpdateAnimationPoseForDraw();
	}
	const SkinCluster& skinCluster = GetSkinCluster();

	// Frustum内のModelだけGPU Constant BufferとPipelineを更新
	UpdateTransformGpuData(useCamera);

	assert(psoRegistry_);
	MadoEngine::Render::PSODesc drawPsoDesc = psoDesc_;
	if (RequiresTransparentPass()) {

		// 背景完成後のAlpha Blendで後続透明Modelを遮らないよう深度書き込みを停止
		drawPsoDesc.depthMode = MadoEngine::Render::DepthMode::ReadOnly;
	}
	commandList_->SetGraphicsRootSignature(
		MadoEngine::RootSignatureManager::GetInstance().Get(drawPsoDesc.rootSigKey));
	commandList_->SetPipelineState(psoRegistry_->Get(drawPsoDesc));

	if (type_ == ModelType::Skinning) {

		// Skinning PipelineではMesh属性とJoint Influenceを別Vertex SlotへBind
		D3D12_VERTEX_BUFFER_VIEW vbvs[] = {
			sharedData_->vertexBufferView,
			skinCluster.influenceBufferView
		};
		commandList_->IASetVertexBuffers(0, _countof(vbvs), vbvs);
	} else {
		commandList_->IASetVertexBuffers(0, 1, &sharedData_->vertexBufferView);
	}

	commandList_->IASetIndexBuffer(&sharedData_->indexBufferView);
	commandList_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

	// Model色とAsset色を合成した全MaterialをDraw前に一度だけ書き込み
	materialBuffer_.Update(materialData_);
	commandList_->SetGraphicsRootConstantBufferView(kModelRootMaterial, materialBuffer_.GetGPUVirtualAddress());
	commandList_->SetGraphicsRootConstantBufferView(kModelRootTransform, transformationResource_->GetGPUVirtualAddress());
	commandList_->SetGraphicsRootDescriptorTable(kModelRootTexture, MadoEngine::TextureManager::GetInstance().GetSrvHandleGPU(textureIndex_));
	commandList_->SetGraphicsRootConstantBufferView(kModelRootCamera, cameraResource_->GetGPUVirtualAddress());

	const UINT environmentRootIndex = [&]() {
		if ((type_ == ModelType::Skinning)) {
			return (kSkinningRootEnvironment);
		} else {
			return (kModelRootEnvironment);
		}
	}();
	const UINT lightGpuDataRootIndex = [&]() {
		if ((type_ == ModelType::Skinning)) {
			return (kSkinningRootLight);
		} else {
			return (kModelRootLight);
		}
	}();
	UpdateLightGpuData();
	commandList_->SetGraphicsRootConstantBufferView(lightGpuDataRootIndex, lightGpuDataResource_->GetGPUVirtualAddress());

	if (type_ == ModelType::Skinning) {
		commandList_->SetGraphicsRootDescriptorTable(kSkinningRootPalette, skinCluster.paletteSrvHandle.second);
	}

	if (useEnvironmentMap_) {
		commandList_->SetGraphicsRootDescriptorTable(environmentRootIndex, MadoEngine::TextureManager::GetInstance().GetSrvHandleGPU(environmentMapIndex_));
	} else {
		commandList_->SetGraphicsRootDescriptorTable(environmentRootIndex, MadoEngine::TextureManager::GetInstance().GetSrvHandleGPU(textureIndex_));
	}

	UpdateReceiveShadowGpuData();
	const D3D12_GPU_DESCRIPTOR_HANDLE fallbackSrv = MadoEngine::TextureManager::GetInstance().GetSrvHandleGPU(textureIndex_);

	// Shadow未設定時もRoot Descriptorを有効に保つためModel TextureをFallbackに使用
	const D3D12_GPU_DESCRIPTOR_HANDLE shadowSrv = [&]() {
		if (shadowMapSrvHandle_.ptr != 0) {
			return (shadowMapSrvHandle_);
		} else {
			return (fallbackSrv);
		}
	}();
	if (type_ == ModelType::Skinning) {
		commandList_->SetGraphicsRootConstantBufferView(kSkinningRootShadow, shadowGpuDataResource_->GetGPUVirtualAddress());
		commandList_->SetGraphicsRootDescriptorTable(kSkinningRootShadowMap, shadowSrv);
	} else {
		commandList_->SetGraphicsRootConstantBufferView(kModelRootShadow, shadowGpuDataResource_->GetGPUVirtualAddress());
		commandList_->SetGraphicsRootDescriptorTable(kModelRootShadowMap, shadowSrv);
	}

	if (!sharedData_->modelData.subMeshes.empty()) {

		// Material境界ごとに色の定数BufferとTextureを切り替えて対応Index範囲を描画
		for (const auto& subMesh : sharedData_->modelData.subMeshes) {
			uint32_t texIndex = textureIndex_;
			if (subMesh.materialIndex < textureIndices_.size()) {
				texIndex = textureIndices_[subMesh.materialIndex];
			}

			commandList_->SetGraphicsRootConstantBufferView(kModelRootMaterial, materialBuffer_.GetGPUVirtualAddress(subMesh.materialIndex));
			commandList_->SetGraphicsRootDescriptorTable(kModelRootTexture, MadoEngine::TextureManager::GetInstance().GetSrvHandleGPU(texIndex));
			commandList_->DrawIndexedInstanced(subMesh.indexCount, 1, subMesh.indexStart, 0, 0);
		}
	} else {
		commandList_->DrawIndexedInstanced(static_cast<UINT>(sharedData_->modelData.indices.size()), 1, 0, 0, 0);
	}
}

void Model::DrawShadow(const Matrix4x4& lightViewProjection) {
	const Camera* billboardCamera = [&]() -> const Camera* {
		if (usebillbord_) {
			return (&camera_);
		} else {
			return (nullptr);
		}
	}();
	DrawShadowInternal(lightViewProjection, billboardCamera);
}

void Model::DrawShadow(const Matrix4x4& lightViewProjection, const Camera& billboardCamera) {
	camera_ = billboardCamera;
	DrawShadowInternal(lightViewProjection, &billboardCamera);
}

void Model::DrawShadowInternal(const Matrix4x4& lightViewProjection, const Camera* billboardCamera) {
	if (!sharedData_ || !isVisible_ || !castShadow_) {
		return;
	}

	// 画面外の影にも姿勢を反映し、共有再生では通常描画と同じPaletteを使用
	if (!sharedSkinningAnimation_) {
		UpdateAnimationPose();
	}
	const SkinCluster& skinCluster = GetSkinCluster();

	assert(psoRegistry_);
	UpdateShadowTransformGpuData(lightViewProjection, billboardCamera);

	// SkinningのPalette Bind有無に合わせてDepth専用Pipelineを選択
	const MadoEngine::Render::PSODesc shadowPsoDesc = [&]() {
		if (type_ == ModelType::Skinning) {
			return (CreateSkinningShadowPSODesc());
		} else {
			return (MadoEngine::Render::ShadowMap::CreatePSODesc());
		}
	}();
	commandList_->SetGraphicsRootSignature(
		MadoEngine::RootSignatureManager::GetInstance().Get(shadowPsoDesc.rootSigKey));
	commandList_->SetPipelineState(psoRegistry_->Get(shadowPsoDesc));

	if (type_ == ModelType::Skinning) {
		D3D12_VERTEX_BUFFER_VIEW vbvs[] = {
			sharedData_->vertexBufferView,
			skinCluster.influenceBufferView
		};
		commandList_->IASetVertexBuffers(0, _countof(vbvs), vbvs);
	} else {
		commandList_->IASetVertexBuffers(0, 1, &sharedData_->vertexBufferView);
	}

	commandList_->IASetIndexBuffer(&sharedData_->indexBufferView);
	commandList_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	if (type_ == ModelType::Skinning) {
		commandList_->SetGraphicsRootConstantBufferView(kModelRootTransform, shadowTransformationResource_->GetGPUVirtualAddress());
		commandList_->SetGraphicsRootDescriptorTable(kSkinningRootPalette, skinCluster.paletteSrvHandle.second);
	} else {
		commandList_->SetGraphicsRootConstantBufferView(0, shadowTransformationResource_->GetGPUVirtualAddress());
	}

	if (!sharedData_->modelData.subMeshes.empty()) {
		for (const auto& subMesh : sharedData_->modelData.subMeshes) {
			commandList_->DrawIndexedInstanced(subMesh.indexCount, 1, subMesh.indexStart, 0, 0);
		}
	} else {
		commandList_->DrawIndexedInstanced(static_cast<UINT>(sharedData_->modelData.indices.size()), 1, 0, 0, 0);
	}
}
