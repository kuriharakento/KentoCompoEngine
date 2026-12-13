#include "GameObjectManager.h"
#include "engine/gameobject/base/GameObject.h"
#include "engine/gameobject/component/base/ComponentFactory.h"
#include "jsonEditor/JsonEditableBase.h"
#include "jsonEditor/JsonSerialization.h"
#include "base/Logger.h"
#include "base/PathManager.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_set>
#include <nlohmann/json.hpp>
#include "manager/scene/CameraManager.h"
#include "manager/editor/GameObjectEditor.h"
#include "base/Camera.h"
#include "graphics/3d/IRenderable3d.h"
#include "math/AABB.h"
#include "graphics/3d/Object3dCommon.h"
#include "graphics/deferred/GBufferPipeline.h"
#include "graphics/shadow/ShadowMapPipeline.h"
#include "time/TimeManager.h"

namespace KCE
{
namespace
{
constexpr int kPrefabVersion = 1;
constexpr uint32_t kAabbCornerCount = 8;

/**
 * @brief ローカルの AABB が、行列で送ったクリップ空間で完全に外にあるか
 * @details 8つの角が全部、同じ面（左右上下・手前・奥）の外にあれば外とする。
 *          角がばらばらの面の外にあるだけなら中に入っているかもしれないので、外とは言わない（描きすぎる側に倒す）。
 *          行は行ベクトル（v * M）、深度は DirectX の 0〜w
 */
bool IsAabbOutsideClip(const AABB& bounds, const Matrix4x4& localToClip)
{
	// 面ごとに「全部の角がこの面の外か」を持つ。左・右・下・上・手前・奥
	bool outside[6] = { true, true, true, true, true, true };
	for (uint32_t i = 0; i < kAabbCornerCount; ++i)
	{
		const float x = (i & 1) ? bounds.max_.x : bounds.min_.x;
		const float y = (i & 2) ? bounds.max_.y : bounds.min_.y;
		const float z = (i & 4) ? bounds.max_.z : bounds.min_.z;
		const float cx = x * localToClip.m[0][0] + y * localToClip.m[1][0] + z * localToClip.m[2][0] + localToClip.m[3][0];
		const float cy = x * localToClip.m[0][1] + y * localToClip.m[1][1] + z * localToClip.m[2][1] + localToClip.m[3][1];
		const float cz = x * localToClip.m[0][2] + y * localToClip.m[1][2] + z * localToClip.m[2][2] + localToClip.m[3][2];
		const float cw = x * localToClip.m[0][3] + y * localToClip.m[1][3] + z * localToClip.m[2][3] + localToClip.m[3][3];
		outside[0] = outside[0] && cx < -cw;
		outside[1] = outside[1] && cx > cw;
		outside[2] = outside[2] && cy < -cw;
		outside[3] = outside[3] && cy > cw;
		outside[4] = outside[4] && cz < 0.0f;
		outside[5] = outside[5] && cz > cw;
	}
	return outside[0] || outside[1] || outside[2] || outside[3] || outside[4] || outside[5];
}

std::unique_ptr<GameObject> DeserializePrefabNode(
	const nlohmann::json& node, Object3dCommon* object3dCommon, LightManager* lightManager)
{
	if (!node.is_object() || node.value("version", 0) != kPrefabVersion ||
		!node.contains("name") || !node["name"].is_string() || node["name"].get_ref<const std::string&>().empty() ||
		!node.contains("tag") || !node["tag"].is_string() || node["tag"].get_ref<const std::string&>().empty() ||
		!node.contains("transform") || !node["transform"].is_object() ||
		!node.contains("components") || !node["components"].is_array() ||
		!node.contains("children") || !node["children"].is_array())
	{
		return nullptr;
	}

	auto object = std::make_unique<GameObject>(node["tag"].get<std::string>());
	object->SetName(node["name"].get<std::string>());
	object->Initialize(object3dCommon, lightManager);
	// 登録名（transform_）に頼らず、Transform として読む。形が違えば例外になり、LoadPrefab が受ける
	const Transform transform = node["transform"].get<Transform>();
	object->SetScale(transform.scale);
	object->SetRotation(transform.rotate);
	object->SetPosition(transform.translate);
	if (node.contains("visible") && node["visible"].is_boolean())
	{
		object->SetVisible(node["visible"].get<bool>());
	}
	if (node.contains("visibleFollowsParent") && node["visibleFollowsParent"].is_boolean())
	{
		object->SetVisibleFollowsParent(node["visibleFollowsParent"].get<bool>());
	}
	if (node.contains("persistent") && node["persistent"].is_boolean())
	{
		object->SetPersistent(node["persistent"].get<bool>());
	}
	if (node.contains("model"))
	{
		if (!node["model"].is_string() || node["model"].get_ref<const std::string&>().empty())
		{
			return nullptr;
		}
		object->SetModel(node["model"].get<std::string>());
		// 替えたテクスチャを戻す。読み込まれていないテクスチャは、本来のままにして、ログで知らせる
		if (node.contains("meshTextures") && node["meshTextures"].is_array())
		{
			const auto& textures = node["meshTextures"];
			for (size_t meshIndex = 0; meshIndex < textures.size(); ++meshIndex)
			{
				if (!textures[meshIndex].is_string() || textures[meshIndex].get_ref<const std::string&>().empty()) { continue; }
				if (!object->SetMeshTexture(meshIndex, textures[meshIndex].get<std::string>()))
				{
					Logger::Log("プレハブのテクスチャが読み込まれていません: " + textures[meshIndex].get<std::string>() + "\n", Logger::LogLevel::Warning);
				}
			}
		}
	}

	for (const auto& componentNode : node["components"])
	{
		if (!componentNode.is_object() || !componentNode.contains("type") || !componentNode["type"].is_string() ||
			!componentNode.contains("enabled") || !componentNode["enabled"].is_boolean() ||
			!componentNode.contains("fields") || !componentNode["fields"].is_object())
		{
			return nullptr;
		}
		const std::string typeName = componentNode["type"].get<std::string>();
		auto component = GameObjectComponent::ComponentFactory::GetInstance()->Create(typeName, object.get());
		if (!component)
		{
			Logger::Log("プレハブのコンポーネント種類を読み込めません: " + typeName + "\n", Logger::LogLevel::Error);
			return nullptr;
		}
		GameObjectComponent::Component* added = object->AddComponent(std::move(component), typeName);
		if (auto* editable = dynamic_cast<JsonEditableBase*>(added))
		{
			editable->Deserialize(componentNode["fields"]);
		}
		else if (!componentNode["fields"].empty())
		{
			Logger::Log("プレハブのfieldsを読めないコンポーネントです: " + typeName + "\n", Logger::LogLevel::Error);
			return nullptr;
		}
		added->SetEnabled(componentNode["enabled"].get<bool>());
	}

	// 本体の立方体。書かれていれば、その通りにする。
	// 書かれていない古いデータは、レンダラー（モデル・スプライト・ゲージ）を持つなら、レンダラーが描くので隠す
	if (node.contains("bodyVisible") && node["bodyVisible"].is_boolean())
	{
		object->SetBodyVisible(node["bodyVisible"].get<bool>());
	}
	else
	{
		for (const auto& componentNode : node["components"])
		{
			if (GameObjectComponent::ComponentFactory::GetInstance()->IsRenderer(componentNode["type"].get<std::string>()))
			{
				object->SetBodyVisible(false);
				break;
			}
		}
	}

	std::unordered_set<std::string> childNames;
	for (const auto& childNode : node["children"])
	{
		auto child = DeserializePrefabNode(childNode, object3dCommon, lightManager);
		if (!child || !childNames.insert(child->GetName()).second)
		{
			return nullptr;
		}
		const std::string childName = child->GetName();
		object->AddChild(childName, std::move(child));
	}
	return object;
}
}

std::unique_ptr<GameObjectManager> GameObjectManager::instance_ = nullptr;

GameObjectManager* GameObjectManager::GetInstance()
{
	if (!instance_)
	{
		instance_ = std::make_unique<GameObjectManager>();
	}
	return instance_.get();
}

bool GameObjectManager::HasInstance()
{
	return instance_ != nullptr;
}

void GameObjectManager::Initialize()
{
	gameObjects_.clear();
	updateObjects_.clear();
	registeredObjects_.clear();
	GameObject::PurgeRemovedComponents(true);
dynamicGameObjects_.clear();
	cachedObject3dCommon_ = nullptr;
	cachedLightManager_ = nullptr;
}

void GameObjectManager::Finalize()
{
	// 安全のためエディタ側ポインタを全クリア
	if (GameObjectEditor::HasInstance())
	{
		for (auto* obj : gameObjects_)
		{
			GameObjectEditor::GetInstance()->OnGameObjectRemoved(obj);
		}
	}
	gameObjects_.clear();
	updateObjects_.clear();
	registeredObjects_.clear();

	// 二重解放・再帰的呼び出し時のイテレータ破壊を防ぐため、一旦ローカル変数に移してからクリアする
	auto toDestroy = std::move(dynamicGameObjects_);
	toDestroy.clear();
	pendingDestroyObjects_.clear();

	cachedObject3dCommon_ = nullptr;
	cachedLightManager_ = nullptr;
	instance_.reset();
}

void GameObjectManager::Register(GameObject* gameObject)
{
	if (gameObject)
	{
		if (registeredObjects_.insert(gameObject).second)
		{
			gameObjects_.push_back(gameObject);
		}

		// システムポインタのキャッシュを試行
		if (!cachedObject3dCommon_ && gameObject->GetObject3dCommon())
		{
			cachedObject3dCommon_ = gameObject->GetObject3dCommon();
		}
		if (!cachedLightManager_ && gameObject->GetLightManager())
		{
			cachedLightManager_ = gameObject->GetLightManager();
		}
	}
}

void GameObjectManager::Unregister(GameObject* gameObject)
{
	if (gameObject)
	{
		// メモリ破棄前にエディタに通知して無効ポインタをクリア
		if (GameObjectEditor::HasInstance())
		{
			GameObjectEditor::GetInstance()->OnGameObjectRemoved(gameObject);
		}

		// 管理リストから削除。登録中かどうかは更新ループから O(1) で確認できる
		if (registeredObjects_.erase(gameObject) != 0)
		{
			gameObjects_.erase(std::remove(gameObjects_.begin(), gameObjects_.end(), gameObject), gameObjects_.end());
		}

		// 二重解放・再帰的デストラクトを防ぐため、リストから取り出す。壊すのは次のフレームの頭（FlushPendingDestroy）。
		// 今すぐ壊すと、このフレームで描いた分のコマンドリストが、解放された GPU リソースを指したまま閉じられてしまう
		for (auto it = dynamicGameObjects_.begin(); it != dynamicGameObjects_.end(); ++it)
		{
			if (it->get() == gameObject)
			{
				if (!it->get())
				{
					break;
				}
				pendingDestroyObjects_.push_back(std::move(*it));
				dynamicGameObjects_.erase(it);
				break;
			}
		}
	}
}

void GameObjectManager::RequestModelChange(GameObject* object, const std::string& modelName)
{
	if (!object || modelName.empty())
	{
		return;
	}
	pendingModelChanges_.push_back({ object->GetGuid(), modelName });
}

void GameObjectManager::ReleaseSceneObjects()
{
	// Unregister が dynamicGameObjects_ を書き換えるので、対象をいったん取り出す
	std::vector<GameObject*> targets;
	for (const auto& object : dynamicGameObjects_)
	{
		if (object && !object->IsPersistent())
		{
			targets.push_back(object.get());
		}
	}
	for (GameObject* object : targets)
	{
		Unregister(object);
	}
	// 呼び出し側が GPU の完了を待ったあとなので、その場で壊してよい
	FlushPendingDestroy();
}

void GameObjectManager::FlushPendingDestroy()
{
	// 前のフレームの GPU 完了を待ち終わったここで差し替える。古いモデルの GPU リソースを、描画の途中で壊さない
	auto modelChanges = std::move(pendingModelChanges_);
	pendingModelChanges_.clear();
	for (const PendingModelChange& change : modelChanges)
	{
		if (GameObject* object = FindByGuid(change.guid))
		{
			object->SetModel(change.modelName);
		}
	}

	// デストラクタから別の Unregister が呼ばれても壊れないよう、いったんローカルへ移してから壊す
	auto toDestroy = std::move(pendingDestroyObjects_);
	pendingDestroyObjects_.clear();
	toDestroy.clear();
}

void GameObjectManager::Update()
{
	// 外されたコンポーネントの破棄は数フレーム遅らせている。時間の過ぎた物を片付ける
	GameObject::PurgeRemovedComponents();

	// フレーム頭の対象だけを固定する。領域は使い回し、更新中の Register/Unregister では壊れない
	updateObjects_.clear();
	updateObjects_.insert(updateObjects_.end(), gameObjects_.begin(), gameObjects_.end());
	for (auto* obj : updateObjects_)
	{
		if (registeredObjects_.contains(obj) && obj->IsActive() && !obj->IsPendingDestroy())
		{
			obj->Update();
		}
	}
	for (auto* obj : updateObjects_)
	{
		if (registeredObjects_.contains(obj) && obj->IsActive() && !obj->IsPendingDestroy())
		{
			obj->LateUpdate();
		}
	}

	// 破棄保留中のオブジェクトを安全に解放
	ClearPendingDestroyObjects();
}

void GameObjectManager::PrepareInstancing(const std::vector<const GameObjectRenderer::Entry*>& visible, Camera* camera)
{
	if (cachedObject3dCommon_)
	{
		instancing_.Initialize(cachedObject3dCommon_->GetDXCommon(), cachedObject3dCommon_->GetSrvManager());
	}
	instancing_.Build(visible, camera);
	CountInstanced();
}

void GameObjectManager::PrepareShadowInstancing(const std::vector<const GameObjectRenderer::Entry*>& visible)
{
	if (cachedObject3dCommon_)
	{
		instancing_.Initialize(cachedObject3dCommon_->GetDXCommon(), cachedObject3dCommon_->GetSrvManager());
	}
	instancing_.BuildForShadow(visible);
	CountInstanced();
}

void GameObjectManager::CountInstanced()
{
	// 数はフレーム番号で締める（ビューごとに足していく）
	const uint64_t frame = TimeManager::GetInstance().GetFrameCount();
	if (frame != instancedCountedFrame_)
	{
		lastFrameInstancedCount_ = instancedCount_;
		lastFrameInstancedGroupCount_ = instancedGroupCount_;
		instancedCount_ = 0;
		instancedGroupCount_ = 0;
		instancedCountedFrame_ = frame;
	}
	instancedCount_ += instancing_.GetLastInstancedCount();
	instancedGroupCount_ += instancing_.GetLastGroupCount();
}

void GameObjectManager::UpdateRenderTransforms()
{
	// 行列の確定と、描く物の一覧づくりを1回で済ませる
	renderer_.Collect(gameObjects_);
}

bool GameObjectManager::IsRenderableVisible(const IRenderable3d* renderable)
{
	// GameObject を直接描く経路（GameObject::Draw3D など）用。GameObjectManager の描画は Renderer のリストを使う
	const Matrix4x4* viewProjection = shadowCullingViewProjection_ ? shadowCullingViewProjection_ : viewCullingViewProjection_;
	AABB bounds;
	if (!renderer_.IsCullingEnabled() || !renderable || !viewProjection || !renderable->TryGetLocalBounds(bounds))
	{
		renderer_.CountDrawn();
		return true;
	}
	if (IsAabbOutsideClip(bounds, renderable->GetWorldMatrix() * *viewProjection))
	{
		renderer_.CountCulled();
		return false;
	}
	renderer_.CountDrawn();
	return true;
}

void GameObjectManager::Draw3D(CameraManager* camera)
{
	renderer_.EnsureCollected(gameObjects_);
	Camera* viewCamera = camera ? camera->GetActiveCamera() : nullptr;
	const Matrix4x4* viewProjection = viewCamera ? &viewCamera->GetViewProjectionMatrix() : nullptr;
	const auto& visible = renderer_.GatherVisible(GameObjectRenderer::Pass::Forward, viewProjection, renderLayerMask_);
	// 同じモデル・同じ見た目の物はまとめて1回で描く。まとめられなかった分だけ1体ずつ描く
	PrepareInstancing(visible, viewCamera);
	instancing_.DrawForward(viewCamera, cachedLightManager_, instancing_.GetShadowMapManagerFromObjects());
	if (instancing_.GetLastGroupCount() > 0 && cachedObject3dCommon_)
	{
		// まとめて描く分でパイプラインを切り替えたので、1体ずつ描く分のために戻す
		cachedObject3dCommon_->CommonRenderingSetting();
	}
	for (const GameObjectRenderer::Entry* entry : instancing_.GetSingles())
	{
		entry->renderable->Draw();
	}

	// Behaviour の 3D 描画（エフェクト・デバッグ表示など）は、描画物の有無や描き方に関係なく、このビューのレイヤーに入る物全部で呼ぶ
	const auto drawBehaviours = [&](const auto& self, GameObject* obj) -> void
	{
		if (!obj->IsActive())
		{
			return;
		}
		// 親が隠れていても、親に従わない子は描くので、子はたどる（IsVisible が親をたどって決める）
		if (obj->IsVisible() && IsVisibleInLayerMask(obj->GetRenderLayer(), renderLayerMask_))
		{
			obj->DrawBehaviours3D(camera);
		}
		for (const auto& [name, child] : obj->GetChildren())
		{
			if (child)
			{
				self(self, child.get());
			}
		}
	};
	for (auto* obj : gameObjects_)
	{
		drawBehaviours(drawBehaviours, obj);
	}
}

void GameObjectManager::DrawTransparent(CameraManager* camera, const std::vector<Object3d*>& sceneObjects)
{
	if (!camera || !camera->GetActiveCamera())
	{
		return;
	}
	renderer_.EnsureCollected(gameObjects_);
	const Camera* viewCamera = camera->GetActiveCamera();
	const Vector3 cameraPosition = viewCamera->GetTranslate();
	const auto distanceSquared = [&cameraPosition](const Matrix4x4& world)
	{
		const Vector3 offset{ world.m[3][0] - cameraPosition.x, world.m[3][1] - cameraPosition.y, world.m[3][2] - cameraPosition.z };
		return offset.x * offset.x + offset.y * offset.y + offset.z * offset.z;
	};

	transparentEntries_.clear();
	// GameObject の半透明は、このビューで見えている物だけ
	for (const GameObjectRenderer::Entry* entry : renderer_.GatherVisible(GameObjectRenderer::Pass::Transparent, &viewCamera->GetViewProjectionMatrix(), renderLayerMask_))
	{
		transparentEntries_.push_back({ entry->renderable, distanceSquared(entry->renderable->GetWorldMatrix()) });
	}
	// シーンへ直接登録されたオブジェクトも同じキューでソートする（こちらは今まで通り省かない）
	for (auto* object : sceneObjects)
	{
		if (!object || object->GetRenderQueue() != RenderQueue::Transparent ||
			std::any_of(transparentEntries_.begin(), transparentEntries_.end(), [object](const TransparentEntry& entry) { return entry.object == object; }))
		{
			continue;
		}
		transparentEntries_.push_back({ object, distanceSquared(object->GetWorldMatrix()) });
	}
	std::stable_sort(transparentEntries_.begin(), transparentEntries_.end(), [](const TransparentEntry& a, const TransparentEntry& b)
	{
		return a.distanceSquared > b.distanceSquared;
	});
	for (const auto& entry : transparentEntries_)
	{
		entry.object->Draw();
	}

	// Behaviour の半透明の3D描画（深度を書かないゲージなど）。Skybox のあとなので、上書きされない
	const auto drawBehaviours = [&](const auto& self, GameObject* obj) -> void
	{
		if (!obj->IsActive())
		{
			return;
		}
		if (obj->IsVisible() && IsVisibleInLayerMask(obj->GetRenderLayer(), renderLayerMask_))
		{
			obj->DrawBehavioursTransparent3D(camera);
		}
		for (const auto& [name, child] : obj->GetChildren())
		{
			if (child)
			{
				self(self, child.get());
			}
		}
	};
	for (auto* obj : gameObjects_)
	{
		drawBehaviours(drawBehaviours, obj);
	}
}

void GameObjectManager::Draw2D()
{
	for (auto* obj : gameObjects_)
	{
		if (obj->IsActive())
		{
			obj->Draw2D();
		}
	}
}

void GameObjectManager::DrawSprites2D()
{
	spriteDrawList_.clear();
	// 非アクティブの物は子ごと省く。非表示の物は、その物だけ描かない。行列は、描く物がある物だけ確定させる
	const auto collect = [this](const auto& self, GameObject* object) -> void
	{
		if (!object->IsActive())
		{
			return;
		}
		const auto& renderers = object->GetSpriteRenderableComponents();
		// 隠れている物は描かないが、親に従わない子がいるかもしれないので、子はたどる
		if (!renderers.empty() && object->IsVisible())
		{
			object->EnsureRenderTransform();
			for (GameObjectComponent::ISpriteRenderableComponent* renderer : renderers)
			{
				spriteDrawList_.push_back({ renderer, renderer->GetSpriteOrder() });
			}
		}
		for (const auto& [name, child] : object->GetChildren())
		{
			if (child)
			{
				self(self, child.get());
			}
		}
	};
	for (GameObject* root : gameObjects_)
	{
		if (root)
		{
			collect(collect, root);
		}
	}
	if (spriteDrawList_.empty())
	{
		return;
	}
	std::stable_sort(spriteDrawList_.begin(), spriteDrawList_.end(), [](const SpriteDrawItem& a, const SpriteDrawItem& b) { return a.order < b.order; });
	for (const SpriteDrawItem& item : spriteDrawList_)
	{
		item.renderer->DrawSprite2D();
	}
}

void GameObjectManager::DrawShadow(Camera* camera)
{
	(void)camera;
	renderer_.EnsureCollected(gameObjects_);
	// ライトの行列は ShadowMapPass が設定する。無いとき（ポイントライト）は省かない
	const auto& visible = renderer_.GatherVisible(GameObjectRenderer::Pass::Shadow, shadowCullingViewProjection_, kRenderLayerAll);
	// 見える物はライトごとに違うので、ライトごとにまとめ直す
	PrepareShadowInstancing(visible);
	instancing_.DrawShadow(instancing_.GetShadowMapManagerFromObjects());
	if (instancing_.GetLastGroupCount() > 0 && shadowMapPipeline_)
	{
		// まとめて描く分でパイプラインを切り替えたので、1体ずつ描く分のために戻す
		shadowMapPipeline_->SetPipeline();
	}
	for (const GameObjectRenderer::Entry* entry : instancing_.GetSingles())
	{
		entry->renderable->DrawShadowOnly();
	}
}

void GameObjectManager::DrawGBuffer(CameraManager* camera)
{
	renderer_.EnsureCollected(gameObjects_);
	// カメラを渡されないときは判定しない
	Camera* viewCamera = camera ? camera->GetActiveCamera() : nullptr;
	const Matrix4x4* viewProjection = viewCamera ? &viewCamera->GetViewProjectionMatrix() : nullptr;
	const auto& visible = renderer_.GatherVisible(GameObjectRenderer::Pass::GBuffer, viewProjection, renderLayerMask_);
	PrepareInstancing(visible, viewCamera);
	// スキニングはコンピュートで頂点を変形する。Forward は描く直前に自分で回すが、G-Buffer は回さないので、
	// ここで先にまとめて回し、グラフィックスのパイプラインを G-Buffer 用に戻してから描く
	bool usedCompute = false;
	for (const GameObjectRenderer::Entry* entry : instancing_.GetSingles())
	{
		usedCompute = entry->renderable->PrepareGBufferDraw() || usedCompute;
	}
	if (usedCompute && gBufferPipeline_)
	{
		gBufferPipeline_->SetPipeline();
	}
	instancing_.DrawGBuffer(viewCamera);
	if (instancing_.GetLastGroupCount() > 0 && gBufferPipeline_)
	{
		// まとめて描く分でパイプラインを切り替えたので、1体ずつ描く分のために戻す
		gBufferPipeline_->SetPipeline();
	}
	for (const GameObjectRenderer::Entry* entry : instancing_.GetSingles())
	{
		entry->renderable->DrawGBuffer();
	}
}

void GameObjectManager::DrawOutline(CameraManager* camera)
{
	renderer_.EnsureCollected(gameObjects_);
	Camera* viewCamera = camera ? camera->GetActiveCamera() : nullptr;
	const Matrix4x4* viewProjection = viewCamera ? &viewCamera->GetViewProjectionMatrix() : nullptr;
	const auto& visible = renderer_.GatherVisible(GameObjectRenderer::Pass::GBuffer, viewProjection, renderLayerMask_);
	// スキニングは G-Buffer の描画で回してあり、頂点バッファにそのフレームの結果が残っている
	for (const GameObjectRenderer::Entry* entry : visible)
	{
		if (entry->renderable && entry->renderable->GetOutlineStrength() > 0.0f)
		{
			entry->renderable->DrawOutline();
		}
	}
}

GameObject* GameObjectManager::Find(const std::string& name) const
{
	for (auto* obj : gameObjects_)
	{
		if (obj->GetName() == name)
		{
			return obj;
		}
	}
	return nullptr;
}

GameObject* GameObjectManager::FindByGuid(const Guid& guid) const
{
	if (!guid.IsValid())
	{
		return nullptr;
	}

	for (auto* obj : gameObjects_)
	{
		if (!obj) continue;
		// 根だけでなく子孫も探す（ヒエラルキーで子を選べるように）
		if (GameObject* found = obj->FindInSubtree(guid))
		{
			return found;
		}
	}
	return nullptr;
}

GameObject* GameObjectManager::CreateChild(GameObject* parent, const std::string& baseName)
{
	if (!parent || !cachedObject3dCommon_ || !cachedLightManager_)
	{
		return nullptr;
	}
	// 子の名前は親の中で一意でなければならないので、空きが出るまで番号を振る
	std::string name = baseName;
	for (int suffix = 1; parent->GetChild(name); ++suffix)
	{
		name = baseName + "_" + std::to_string(suffix);
	}
	auto child = std::make_unique<GameObject>("GameObject");
	child->SetName(name);
	child->Initialize(cachedObject3dCommon_, cachedLightManager_);
	GameObject* ptr = child.get();
	parent->AddChild(name, std::move(child));
	return ptr;
}

void GameObjectManager::DestroyChild(GameObject* child)
{
	if (!child || !child->GetParent())
	{
		return;
	}
	if (GameObjectEditor::HasInstance())
	{
		GameObjectEditor::GetInstance()->OnGameObjectRemoved(child);
	}
	// 根と同じく、壊すのは次のフレームの頭（描画中のGPUリソースを守るため）
	if (auto released = child->GetParent()->ReleaseChild(child))
	{
		pendingDestroyObjects_.push_back(std::move(released));
	}
}

std::vector<GameObject*> GameObjectManager::FindAll(const std::string& name) const
{
	std::vector<GameObject*> result;
	for (auto* obj : gameObjects_)
	{
		if (obj->GetName() == name)
		{
			result.push_back(obj);
		}
	}
	return result;
}

GameObject* GameObjectManager::FindWithTag(const std::string& tag) const
{
	for (auto* obj : gameObjects_)
	{
		if (obj && obj->GetTag() == tag)
		{
			return obj;
		}
	}
	return nullptr;
}

GameObject* GameObjectManager::FindByRole(const std::string& role) const
{
	if (role.empty())
	{
		return nullptr;
	}
	// 「/」で区切る。先頭が根、あとは子の名前
	std::vector<std::string> parts;
	size_t start = 0;
	while (true)
	{
		const size_t slash = role.find('/', start);
		parts.push_back(role.substr(start, slash == std::string::npos ? std::string::npos : slash - start));
		if (slash == std::string::npos) { break; }
		start = slash + 1;
	}

	const std::string& head = parts.front();
	const std::string suffix = "_" + head;
	GameObject* current = nullptr;
	// 名前を先に（Level の要素は要素名でも）、なければタグ
	for (GameObject* object : gameObjects_)
	{
		if (!object) { continue; }
		const std::string& n = object->GetName();
		if (n == head ||
			(n.rfind("Level_", 0) == 0 && n.size() > suffix.size() && n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0))
		{
			current = object;
			break;
		}
	}
	if (!current)
	{
		current = FindWithTag(head);
	}
	for (size_t i = 1; current && i < parts.size(); ++i)
	{
		current = current->FindChild(parts[i]);
	}
	return current;
}

namespace
{
void AppendWithDescendants(GameObject* object, std::vector<GameObject*>& out)
{
	out.push_back(object);
	std::vector<GameObject*> children;
	for (const auto& [key, child] : object->GetChildren())
	{
		if (child) { children.push_back(child.get()); }
	}
	// 並びが毎回変わらないよう、名前順にする
	std::sort(children.begin(), children.end(), [](const GameObject* a, const GameObject* b) { return a->GetName() < b->GetName(); });
	for (GameObject* child : children)
	{
		AppendWithDescendants(child, out);
	}
}
} // namespace

std::vector<GameObject*> GameObjectManager::GetAllObjectsWithDescendants() const
{
	std::vector<GameObject*> result;
	for (GameObject* object : gameObjects_)
	{
		if (object) { AppendWithDescendants(object, result); }
	}
	return result;
}

std::vector<GameObject*> GameObjectManager::FindAllWithTag(const std::string& tag) const
{
	std::vector<GameObject*> result;
	for (auto* obj : gameObjects_)
	{
		if (obj && obj->GetTag() == tag)
		{
			result.push_back(obj);
		}
	}
	return result;
}

GameObject* GameObjectManager::CreateGameObject(const std::string& name, const std::string& tag)
{
	auto newObj = std::make_unique<GameObject>(tag);
	newObj->SetName(name);

	// キャッシュされているリソースがあれば初期化する
	if (cachedObject3dCommon_ && cachedLightManager_)
	{
		newObj->Initialize(cachedObject3dCommon_, cachedLightManager_);
	}

	GameObject* ptr = newObj.get();
	dynamicGameObjects_.push_back(std::move(newObj));
	Register(ptr);

	return ptr;
}

std::unique_ptr<GameObject> GameObjectManager::CreateFromPrefabJson(const nlohmann::json& json) const
{
	if (!cachedObject3dCommon_ || !cachedLightManager_)
	{
		Logger::Log("プレハブを作るための共有システムがありません。\n", Logger::LogLevel::Error);
		return nullptr;
	}
	try
	{
		auto object = DeserializePrefabNode(json, cachedObject3dCommon_, cachedLightManager_);
		if (!object)
		{
			Logger::Log("プレハブの形式が壊れています。\n", Logger::LogLevel::Error);
		}
		return object;
	}
	catch (const std::exception& error)
	{
		Logger::Log(std::string("プレハブを作れません: ") + error.what() + "\n", Logger::LogLevel::Error);
		return nullptr;
	}
}

std::unique_ptr<GameObject> GameObjectManager::LoadPrefab(const std::string& prefabPath) const
{
	if (prefabPath.empty() || !cachedObject3dCommon_ || !cachedLightManager_)
	{
		Logger::Log("プレハブを読み込むためのパスまたは共有システムがありません。\n", Logger::LogLevel::Error);
		return nullptr;
	}
	const std::filesystem::path fullPath = PathManager::GetApplicationResourceRoot() / "json" / "prefab" /
		std::filesystem::path(prefabPath).filename();
	std::ifstream input(fullPath);
	if (!input)
	{
		Logger::Log("プレハブを開けません: " + fullPath.string() + "\n", Logger::LogLevel::Error);
		return nullptr;
	}
	try
	{
		nlohmann::json json;
		input >> json;
		auto object = DeserializePrefabNode(json, cachedObject3dCommon_, cachedLightManager_);
		if (!object)
		{
			Logger::Log("プレハブの形式が壊れています: " + fullPath.string() + "\n", Logger::LogLevel::Error);
		}
		return object;
	}
	catch (const std::exception& error)
	{
		Logger::Log("プレハブを読み込めません: " + fullPath.string() + " (" + error.what() + ")\n", Logger::LogLevel::Error);
		return nullptr;
	}
}

GameObject* GameObjectManager::Adopt(std::unique_ptr<GameObject> object)
{
	if (!object)
	{
		return nullptr;
	}
	GameObject* result = object.get();
	dynamicGameObjects_.push_back(std::move(object));
	Register(result);
	return result;
}

GameObject* GameObjectManager::Instantiate(const std::string& prefabPath, const Transform& transform)
{
	auto object = LoadPrefab(prefabPath);
	if (!object)
	{
		return nullptr;
	}
	object->SetScale(transform.scale);
	object->SetRotation(transform.rotate);
	object->SetPosition(transform.translate);
	object->UpdateWorldMatrix();
	GameObject* result = object.get();
	dynamicGameObjects_.push_back(std::move(object));
	Register(result);
	return result;
}

void GameObjectManager::ClearPendingDestroyObjects()
{
	std::vector<GameObject*> toDestroy;
	for (auto* obj : gameObjects_)
	{
		if (obj && obj->IsPendingDestroy())
		{
			toDestroy.push_back(obj);
		}
	}

	for (auto* obj : toDestroy)
	{
		Unregister(obj);
	}
}
} // namespace KCE
