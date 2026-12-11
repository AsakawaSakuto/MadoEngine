#pragma once
#include "Resource/ModelSharedData.h"
#include "Resource/ModelMaterialBuffer.h"
#include "Render/Object/IRenderObject3d.h"
#include "Utility/Light/LightManager.h"
#include "SceneManager/SceneType.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class InstancedModel : public IRenderObject3d {
public:
	struct InstanceDesc {
		Transform3D transform;
		Vector4 color = { 1.0f, 1.0f, 1.0f, 1.0f };
		bool isVisible = true;
	};

	InstancedModel(std::string objectName);
	~InstancedModel() override;

	void Initialize(ID3D12Device* device, ID3D12GraphicsCommandList* commandList, const ModelSharedData& sharedData);

	/// @brief Instance描画用データを更新
	/// @param deltaTime 前フレームからの経過時間
	void Update(float deltaTime) override;

	/// @brief 指定Cameraを使用してインスタンスモデルを描画
	/// @param useCamera 読み取り専用の描画Camera
	void Draw(const Camera& useCamera) override;

	/// @brief シャドウマップへインスタンスモデルの深度を書き込み
	/// @param lightViewProjection ライト視点のビュー射影行列
	void DrawShadow(const Matrix4x4& lightViewProjection);

	/// @brief シャドウマップ生成用にインスタンシングモデルを描画
	/// @param lightViewProjection ライト視点のビュープロジェクション行列
	/// @param billboardCamera ビルボードの向きに使用するカメラ
	void DrawShadow(const Matrix4x4& lightViewProjection, const Camera& billboardCamera);

	/// @brief ビルボード行列を使用するかを設定
	/// @param enabled trueの場合はカメラ向きのビルボード行列を使用
	void SetUseBillboard(bool enabled) { usebillbord_ = enabled; }

	/// @brief ビルボード行列を使用するかを取得
	/// @return 使用する場合はtrue
	bool IsUseBillboard() const { return usebillbord_; }

	/// @brief 他の3DObjectへ影を書き込むかを設定
	/// @param enabled 影を書き込む場合はtrue
	void SetCastShadow(bool enabled) { castShadow_ = enabled; }

	/// @brief 他の3DObjectへ影を書き込むかを取得
	/// @return 影を書き込む場合はtrue
	bool CanCastShadow() const { return castShadow_; }

	/// @brief 他の3DObjectから影を書き込まれるかを設定
	/// @param enabled 影を書き込まれる場合はtrue
	void SetReceiveShadow(bool enabled) { receiveShadow_ = enabled; }

	/// @brief 他の3DObjectから影を書き込まれるかを取得
	/// @return 影を書き込まれる場合はtrue
	bool CanReceiveShadow() const { return receiveShadow_; }

	/// @brief 通常描画で参照するシャドウマップ情報を設定
	/// @param shadowMapSrv シャドウマップSRVのGPUディスクリプタハンドル
	/// @param lightViewProjection ライト視点のビュー射影行列
	/// @param width シャドウマップの幅
	/// @param height シャドウマップの高さ
	void SetShadowMap(
		D3D12_GPU_DESCRIPTOR_HANDLE shadowMapSrv,
		const Matrix4x4& lightViewProjection,
		uint32_t width,
		uint32_t height
	);

	/// @brief インスタンスを追加
	/// @param desc 追加するインスタンスの設定
	/// @return 追加したインスタンスのハンドル
	uint32_t AddInstance(const InstanceDesc& desc);

	/// @brief すべてのインスタンスを削除
	void ClearInstances();

	/// @brief インスタンスのTransformを設定
	/// @param handle 対象インスタンスのハンドル
	/// @param transform 設定するTransform
	void SetInstanceTransform(uint32_t handle, const Transform3D& transform);

	/// @brief インスタンスの色を設定
	/// @param handle 対象インスタンスのハンドル
	/// @param color 設定する色
	void SetInstanceColor(uint32_t handle, const Vector4& color);

	/// @brief インスタンスの表示状態を設定
	/// @param handle 対象インスタンスのハンドル
	/// @param isVisible 表示する場合はtrue
	void SetInstanceVisible(uint32_t handle, bool isVisible);

	/// @brief インスタンス数を取得
	/// @return 登録済みインスタンス数
	size_t GetInstanceCount() const { return instances_.size(); }

	/// @brief 透明描画パスが必要か判定
	/// @return Materialまたは表示中InstanceのAlphaが1未満の場合はtrue
	bool RequiresTransparentPass() const override;

	/// @brief 透明描画のソートに使用するカメラ距離の二乗を取得
	/// @param cameraPosition カメラのワールド座標
	/// @return 表示中Instanceのうち最も遠いカメラ距離の二乗
	float GetTransparentSortDistanceSq(const Vector3& cameraPosition) const override;

	void SetSceneType(SceneType sceneType);
	SceneType GetSceneType() const { return sceneType_; }
	void SetReceiveLightMask(LightLayerMask receiveLightMask);
	LightLayerMask GetReceiveLightMask() const { return receiveLightMask_; }
	const ModelSharedData* GetSharedData() const { return sharedData_; }

private:
	struct InstanceForGPU {
		Matrix4x4 WVP;
		Matrix4x4 World;
		Matrix4x4 WorldInverseTranspose;
		Vector4 color;
	};

	void InitializeInstanceResources();
	void EnsureInstanceResource(size_t requiredCount);
	void EnsureShadowInstanceResource(size_t requiredCount);
	/// @brief 現在のインスタンスTransformからワールド行列を作成
	/// @param transform ワールド行列へ変換するTransform
	/// @param billboardCamera ビルボードの向きに使用するカメラ、nullptrの場合は通常の回転を使用
	/// @return 作成したワールド行列
	Matrix4x4 MakeWorldMatrix(const Transform3D& transform, const Camera* billboardCamera) const;

	/// @brief シャドウマップ生成用の共通描画処理
	/// @param lightViewProjection ライト視点のビュープロジェクション行列
	/// @param billboardCamera ビルボードの向きに使用するカメラ、nullptrの場合は通常の回転を使用
	void DrawShadowInternal(const Matrix4x4& lightViewProjection, const Camera* billboardCamera);

	/// @brief 指定されたビュー射影行列でインスタンスGPUデータを更新
	/// @param viewProjectionMatrix 変換に使用するビュー射影行列
	/// @param outputData 書き込み先のGPUデータ
	/// @param billboardCamera ビルボードの向きに使用するカメラ、nullptrの場合は通常の回転を使用
	/// @return 描画対象のインスタンス数
	size_t BuildInstanceGpuData(const Matrix4x4& viewProjectionMatrix, InstanceForGPU* outputData, const Camera* billboardCamera = nullptr);
	void UpdateLightGpuData();
	void UpdateReceiveShadowGpuData();
	bool IsValidHandle(uint32_t handle) const;

	const ModelSharedData* sharedData_ = nullptr;
	std::unique_ptr<ModelSharedData> ownedSharedData_;
	std::vector<InstanceDesc> instances_;

	ModelMaterial materialData_{};
	ModelMaterialBuffer materialBuffer_;
	CameraForGPU* cameraData_ = nullptr;
	LightGpuData* lightGpuData_ = nullptr;
	ModelShadowGpuData* shadowGpuData_ = nullptr;
	InstanceForGPU* instanceGpuData_ = nullptr;
	InstanceForGPU* shadowInstanceGpuData_ = nullptr;

	Microsoft::WRL::ComPtr<ID3D12Resource> instanceResource_;
	Microsoft::WRL::ComPtr<ID3D12Resource> shadowInstanceResource_;
	Microsoft::WRL::ComPtr<ID3D12Resource> shadowGpuDataResource_;
	uint32_t instanceSrvIndex_ = UINT32_MAX;
	uint32_t shadowInstanceSrvIndex_ = UINT32_MAX;
	size_t instanceCapacity_ = 0;
	size_t shadowInstanceCapacity_ = 0;
	size_t drawInstanceCount_ = 0;
	size_t shadowDrawInstanceCount_ = 0;

	SceneType sceneType_ = SceneType::None;
	LightLayerMask receiveLightMask_ = ToLightLayerMask(LightLayer::World);
	D3D12_GPU_DESCRIPTOR_HANDLE shadowMapSrvHandle_{};
	Matrix4x4 shadowLightViewProjection_ = Matrix::MakeIdentity();
	uint32_t shadowMapWidth_ = 2048;
	uint32_t shadowMapHeight_ = 2048;
	bool enableLighting_ = true;
	bool useEnvironmentMap_ = false;
	bool usebillbord_ = false;
	bool castShadow_ = true;
	bool receiveShadow_ = true;
	uint32_t environmentMapIndex_ = 0;
	Transform2D uvTransform_;
};
