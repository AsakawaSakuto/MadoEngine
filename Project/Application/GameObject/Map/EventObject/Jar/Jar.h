#pragma once
#include "../MapEventObjectBase.h"
#include "JarType.h"

class Jar : public MapEventObjectBase {
public:
	struct InitializeDesc {
		Vector3 position = { 0.0f, 0.0f, 0.0f };
		Vector3 rotation = { 0.0f, 0.0f, 0.0f };
		JarType type = JarType::Money;
		JarSize size = JarSize::Small;
		std::string modelName = "Jar";
		std::string colliderName = "JarAABB";
	};

	~Jar();

	/// @brief 設定付きでJarを初期化
	/// @param desc 初期化に使用する設定
	void Initialize(const InitializeDesc& desc);

	/// @brief 指定座標に配置するJarのColliderを作成
	/// @param position 配置予定のワールド座標
	/// @return ワールド座標反映済みCollider
	static AABB CreatePlacementCollider(const Vector3& position);

	/// @brief Jarを更新
	/// @param deltaTime 前フレームからの経過時間
	void Update(float deltaTime) override;

	/// @brief Jarを取得した時の処理を実行
	/// @param player 取得するPlayer
	/// @return JarをMapから削除するためtrue
	bool Interact(Player::Base& player) override;

	/// @brief Jarの種別に対応する操作案内文を取得
	/// @return 操作案内に表示するUTF-8文字列
	std::string_view GetInteractionText() const override;

	/// @brief JarのEventObject名を取得
	/// @return JarのEventObject名
	std::string_view GetEventObjectName() const override { return "Jar"; }

	/// @brief 取得時に特殊Dropを抽選する要求を取得
	/// @return Jarの位置を含む抽選要求
	MapEventRequest GetInteractionRequest() const override;

	/// @brief 成功したJar取得の種別を取得
	/// @return 経験値またはお金のJar取得通知
	MapInteractionEvent GetInteractionEvent() const override;

private:
	JarType type_ = JarType::Money;
	JarSize size_ = JarSize::Small;
	std::string modelName_ = "Jar";
};
