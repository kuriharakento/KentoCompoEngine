#include <cstdio>
#include "manager/editor/EditorWidgets.h"
#include "GameObject.h"
#include <algorithm>
#include "base/PathManager.h"
#include "core/SchemaVersion.h"
#include "engine/gameobject/manager/GameObjectManager.h"

#include "engine/graphics/3d/Object3dCommon.h"
#include "manager/scene/LightManager.h"
#include "time/TimeManager.h"
// system
#include "base/Logger.h"
#ifdef USE_IMGUI
#include "imgui/imgui.h"
#include "manager/editor/DebugUIManager.h"
#endif

#include <fstream>
#include <filesystem>

namespace KCE
{
GameObject::~GameObject()
{
	isDestroying_ = true;
	if (GameObjectManager::HasInstance())
	{
		GameObjectManager::GetInstance()->Unregister(this);
	}
#ifdef USE_IMGUI
	if (DebugUIManager::HasInstance())
	{
		DebugUIManager::GetInstance()->Unregister(this);
	}
#endif
	DestroyAllComponents();
	isActive_ = false;
	renderable3d_.reset();
}

GameObject::GameObject(const std::string& tag)
{
	isActive_ = true;

	// タグの空文字列チェック
	assert(!tag.empty() && "ERROR: GameObject::GameObject() - Tag should not be empty. Ensure that you provide a valid tag.");
	tag_ = tag;

	// エディタ・シリアライズ用メンバ登録
	REGISTER_MEMBER(name_);
	REGISTER_MEMBER(tag_);
	REGISTER_MEMBER(transform_);
	REGISTER_MEMBER(visible_);
}

void GameObject::Initialize(Object3dCommon* object3dCommon, LightManager* lightManager, const Transform& initialTransform)
{
	// SetSkinnedModel用に参照を保持
	object3dCommon_ = object3dCommon;
	lightManager_ = lightManager;

	auto object3d = std::make_unique<Object3d>();
	object3d->Initialize(object3dCommon, object3dCommon->GetDefaultCamera());

	// デフォルトで立方体モデルを設定
	object3d->SetModel("cube");
	modelName_ = "cube";
	object3d->SetLightManager(lightManager);

	renderable3d_ = std::move(object3d);
	transform_ = initialTransform;
}

void GameObject::SetModel(const std::string& modelName)
{
	// Object3dの場合のみ有効
	if (auto* obj3d = GetObject3d())
	{
		obj3d->SetModel(modelName);
		modelName_ = modelName;
		// 新しいモデルは、本来のテクスチャから始まる
		meshTextures_.clear();
	}
}

bool GameObject::SetMeshTexture(size_t meshIndex, const std::string& texturePath)
{
	auto* obj3d = GetObject3d();
	Model* model = obj3d ? obj3d->GetModel() : nullptr;
	if (!model || !model->SetMeshTexture(meshIndex, texturePath))
	{
		return false;
	}
	if (meshTextures_.size() <= meshIndex)
	{
		meshTextures_.resize(meshIndex + 1);
	}
	meshTextures_[meshIndex] = texturePath;
	// 全部が本来のテクスチャなら、覚えをやめる（保存に余計な項目を書かない）
	if (std::all_of(meshTextures_.begin(), meshTextures_.end(), [](const std::string& path) { return path.empty(); }))
	{
		meshTextures_.clear();
	}
	return true;
}

void GameObject::SetSkinnedModel(const std::string& modelPath, const std::string& ext)
{
	if (!object3dCommon_)
	{
		return;
	}

	// 新しいSkinnedObject3dを生成
	auto skinned = std::make_unique<SkinnedObject3d>();
	skinned->Initialize(object3dCommon_, object3dCommon_->GetDefaultCamera());
	skinned->SetModel(modelPath, ext);
	if (lightManager_)
	{
		skinned->SetLightManager(lightManager_);
	}

	// renderable3d_を差し替え
	renderable3d_ = std::move(skinned);
	modelName_.clear();
}

Model* GameObject::GetModel() const
{
	if (auto* obj3d = GetObject3d())
	{
		return obj3d->GetModel();
	}
	return nullptr;
}

void GameObject::Update()
{
	// 更新中フラグを立てる（コンポーネントの追加・削除を保留するため）
	isUpdating_ = true;

	SyncComponentActivation();
	// 更新を止められていても、コライダーは今まで通り動かす
	const bool runComponents = IsUpdateEnabled();
	for (auto& component : components_)
	{
		if (component->activeInHierarchy_)
		{
			const bool isCollider = component->IsCollider();
			if (!component->started_ && (runComponents || isCollider))
			{
				component->Start();
				component->started_ = true;
			}
			if (runComponents && !isCollider)
			{
				component->Update();
			}
		}
	}

	// 3Dモデルの更新
	if (renderable3d_)
	{
		// アニメーションも自分の時計で進める（敵だけ止めたときにアニメも止まるように）
		float deltaTime = GetDeltaTime();
		Camera* camera = object3dCommon_ ? object3dCommon_->GetDefaultCamera() : nullptr;
		renderable3d_->Update(deltaTime, camera);
	}

	// ワールド行列の更新
	UpdateWorldMatrix();
	for (auto& component : components_)
	{
		if (component->activeInHierarchy_ && component->IsCollider())
		{
			component->Update();
		}
	}

	// 子オブジェクトの更新
	for (auto& [name, child] : children_)
	{
		if (child)
		{
			child->Update();
		}
	}

}

ClockId GameObject::GetClock() const
{
	// 自分に指定があって、その時計がまだあればそれ。無ければ親に聞く（子は親の時計で動く）
	if (clock_.IsSpecified() && TimeManager::GetInstance().IsValid(clock_))
	{
		return clock_;
	}
	return parent_ ? parent_->GetClock() : TimeManager::GetInstance().GameClock();
}

void GameObject::SetClock(std::string_view clockName)
{
	// 名前はここで1回だけ探して番号で覚える（毎フレーム名前で探さない）
	clock_ = TimeManager::GetInstance().FindClock(clockName);
	if (!clock_.IsSpecified())
	{
		Logger::Log("GameObject: 時計が見つからないので親の時計で動かします: " + std::string(clockName) + "（" + name_ + "）\n", Logger::LogLevel::Warning);
	}
}

float GameObject::GetDeltaTime() const
{
	return TimeManager::GetInstance().GetDeltaTime(GetClock());
}

void GameObject::SetUpdateEnabled(bool enabled)
{
	if (updateEnabled_ == enabled)
	{
		return;
	}
	updateEnabled_ = enabled;
	if (!enabled)
	{
		return;
	}
	// 親が止まったままなら、自分も子も動き出さないので通知しない
	if (!parent_ || parent_->IsUpdateEnabled())
	{
		NotifyUpdateResumed();
	}
}

void GameObject::NotifyUpdateResumed()
{
	// 止まっていた間の持ち越しを捨てさせる。子は自分で止めている場合だけ除く
	for (auto& component : components_)
	{
		component->OnUpdateResumed();
	}
	for (auto& [name, child] : children_)
	{
		if (child && child->updateEnabled_)
		{
			child->NotifyUpdateResumed();
		}
	}
}

void GameObject::LateUpdate()
{
	const bool runComponents = IsUpdateEnabled();
	for (auto& component : components_)
	{
		if (runComponents && component->activeInHierarchy_)
		{
			component->LateUpdate();
		}
	}
	for (auto& [name, child] : children_)
	{
		if (child && child->IsActive()) child->LateUpdate();
	}
	isUpdating_ = false;
	ProcessPendingChanges();
}

void GameObject::Draw3D(CameraManager* camera)
{
	if (!isActive_ || !renderable3d_) { return; }

	// 行列はフレームに1回だけ確定させる（ビューごとに計算し直さない）
	EnsureRenderTransform();

	// 子の再帰描画でも半透明を不透明パスへ混ぜない。
	// 見えなければ描く命令だけ飛ばす。行列は上で確定させてあるので、子の位置は親が見えなくても狂わない
	if (renderable3d_->GetRenderQueue() == RenderQueue::Opaque && GameObjectManager::GetInstance()->IsRenderableVisible(renderable3d_.get()))
	{
		renderable3d_->Draw();
	}

	// 子オブジェクトの描画
	for (auto& [name, child] : children_)
	{
		if (child)
		{
			child->Draw3D(camera);
		}
	}

	// アクションコンポーネントの描画（エフェクト、UI、デバッグ表示など）
	DrawBehaviours3D(camera);
}

void GameObject::DrawBehaviours3D(CameraManager* camera)
{
	if (!isActive_) { return; }
	for (auto& component : components_)
	{
		if (component->activeInHierarchy_)
		{
			if (auto* behaviour = dynamic_cast<GameObjectComponent::Behaviour*>(component.get()))
			{
				behaviour->Draw3D(camera);
			}
		}
	}
}

void GameObject::DrawBehavioursTransparent3D(CameraManager* camera)
{
	if (!isActive_) { return; }
	for (auto& component : components_)
	{
		if (component->activeInHierarchy_)
		{
			if (auto* behaviour = dynamic_cast<GameObjectComponent::Behaviour*>(component.get()))
			{
				behaviour->DrawTransparent3D(camera);
			}
		}
	}
}

void GameObject::Draw2D()
{
	if (!isActive_) { return; }

	// アクションコンポーネントの2D描画
	for (auto& component : components_)
	{
		if (component->activeInHierarchy_)
		{
			if (auto* behaviour = dynamic_cast<GameObjectComponent::Behaviour*>(component.get()))
			{
				behaviour->Draw2D();
			}
		}
	}
	// 子オブジェクトの2D描画
	for (auto& [name, child] : children_)
	{
		if (child)
		{
			child->Draw2D();
		}
	}
}

void GameObject::DrawShadow(Camera* camera)
{
	if (!isActive_ || !renderable3d_) { return; }

	bool castShadow = true;
	if (auto* obj3d = GetObject3d())
	{
		castShadow = obj3d->GetCastShadow();
	}

	// 影を落とす設定の場合のみ描画を行う
	if (castShadow)
	{
		// 影は Draw3D より先に描くが、行列は描画の前に確定させてあるので使うだけ
		(void)camera;
		EnsureRenderTransform();

		// renderable3dを通してシャドウマップへの深度書き込みを行う。ライトの範囲に入らなければ飛ばす
		if (GameObjectManager::GetInstance()->IsRenderableVisible(renderable3d_.get()))
		{
			renderable3d_->DrawShadowOnly();
		}
	}

	// 子オブジェクトのシャドウ描画
	for (auto& [name, child] : children_)
	{
		if (child)
		{
			child->DrawShadow(camera);
		}
	}
}

void GameObject::DrawGBuffer(CameraManager* camera)
{
	if (!isActive_ || !renderable3d_) { return; }

	// 行列はフレームに1回だけ確定させる（ビューごとに計算し直さない）
	EnsureRenderTransform();

	// renderable3dを通してG-Bufferへの描画を行う。見えなければ描く命令だけ飛ばす
	if (renderable3d_->GetRenderQueue() == RenderQueue::Opaque && GameObjectManager::GetInstance()->IsRenderableVisible(renderable3d_.get()))
	{
		renderable3d_->DrawGBuffer();
	}

	// 子オブジェクトのGBuffer描画
	for (auto& [name, child] : children_)
	{
		if (child)
		{
			child->DrawGBuffer(camera);
		}
	}
}

void GameObject::UpdateTransform(CameraManager* camera)
{
	ApplyTransformToObject3D(camera);
}

void GameObject::EnsureRenderTransform()
{
	const uint64_t frame = TimeManager::GetInstance().GetFrameCount();
	if (renderTransformFrame_ == frame) { return; }

	// 子は親の行列を掛けるので、親を先に確定させる
	if (parent_) { parent_->EnsureRenderTransform(); }
	renderTransformFrame_ = frame;

	// 描画物を持たない GameObject でも、子が使えるようにワールド行列は作っておく
	const Matrix4x4 localMatrix = MakeAffineMatrix(transform_.scale, transform_.rotate, transform_.translate);
	renderWorldMatrix_ = parent_ ? localMatrix * parent_->renderWorldMatrix_ : localMatrix;
	// ビューに依存する WVP は Object3d が描く直前に作るので、カメラは渡さない（既定のカメラで作られる分は使われない）
	ApplyTransformToObject3D(nullptr);
	// 子は今まで通り描画物のワールド行列（モデルのローカル行列を含む）に乗せる
	if (renderable3d_) { renderWorldMatrix_ = renderable3d_->GetWorldMatrix(); }

	for (GameObjectComponent::IRenderableComponent* renderer : renderableComponents_)
	{
		renderer->UpdateRenderTransform();
	}
}

void GameObject::UpdateWorldMatrix()
{
	if (!renderable3d_) return;

	renderable3d_->SetTranslate(transform_.translate);
	renderable3d_->SetRotate(transform_.rotate);
	renderable3d_->SetScale(transform_.scale);

	// 親がいる場合は親のワールド行列と合成
	if (parent_)
	{
		Matrix4x4 localMatrix = MakeAffineMatrix(transform_.scale, transform_.rotate, transform_.translate);

		if (parent_->GetRenderable3d())
		{
			Matrix4x4 parentWorld = parent_->GetRenderable3d()->GetWorldMatrix();
			Matrix4x4 worldMatrix = localMatrix * parentWorld;

			// 計算済みのワールド行列をrenderable3dに適用（WVPは更新しない）
			renderable3d_->UpdateMatrixWithWorld(worldMatrix, nullptr);
		}
		else
		{
			renderable3d_->UpdateWorldMatrix();
		}
	}
	else
	{
		// 親がいない場合はrenderable3d側でWorldのみ更新
		renderable3d_->UpdateWorldMatrix();
	}

	// 子オブジェクトにも変更を伝播（即時更新で当たり判定等に対応）
	for (auto& [name, child] : children_)
	{
		if (child)
		{
			child->UpdateWorldMatrix();
		}
	}
}

GameObjectComponent::Component* GameObject::AddComponent(std::unique_ptr<GameObjectComponent::Component> comp, const std::string& typeName)
{
	if (!comp)
	{
		return nullptr;
	}
	GameObjectComponent::Component* result = comp.get();
	if (isUpdating_)
	{
		pendingAdds_.emplace_back(typeName, std::move(comp));
	}
	else
	{
		AddComponentImmediate(std::move(comp), typeName);
	}
	return result;
}

void GameObject::RemoveComponent(const std::string& name)
{
	// Update実行中は保留リストに追加
	if (isUpdating_)
	{
		// 重複して積まないようにチェック
		if (std::find(pendingRemoves_.begin(), pendingRemoves_.end(), name) == pendingRemoves_.end())
		{
			pendingRemoves_.push_back(name);
		}
		return;
	}

	RemoveComponentImmediate(name);
}

void GameObject::AddChild(const std::string& name, std::unique_ptr<GameObject> child)
{
	// 同名の子オブジェクト存在チェック
	if (auto it = children_.find(name); it != children_.end())
	{
		KCE::Logger::Log("Warning: Child with name '" + name + "' already exists.");
		return;
	}

	if (child)
	{
		child->SetParent(this);
		children_[name] = std::move(child);
	}
	else
	{
		KCE::Logger::Log("Error: Attempted to add a null child GameObject.");
	}
}

std::unique_ptr<GameObject> GameObject::ReleaseChild(GameObject* child)
{
	for (auto it = children_.begin(); it != children_.end(); ++it)
	{
		if (it->second.get() == child)
		{
			std::unique_ptr<GameObject> released = std::move(it->second);
			children_.erase(it);
			released->SetParent(nullptr);
			return released;
		}
	}
	return nullptr;
}

GameObject* GameObject::FindInSubtree(const Guid& guid)
{
	if (guid_ == guid)
	{
		return this;
	}
	for (auto& [name, child] : children_)
	{
		if (child)
		{
			if (GameObject* found = child->FindInSubtree(guid))
			{
				return found;
			}
		}
	}
	return nullptr;
}

GameObject* GameObject::FindChild(const std::string& name) const
{
	// 表のキーは、子を足した時点の名前。エディタで改名すると、名前とキーがずれる。
	// 古いキーが別の子を指していても取り違えないよう、いまの名前を先に探す（NumberDisplay の桁などが、改名後も見つかるように）
	for (const auto& [key, child] : children_)
	{
		if (child && child->GetName() == name)
		{
			return child.get();
		}
	}
	auto it = children_.find(name);
	return it != children_.end() ? it->second.get() : nullptr;
}

GameObject* GameObject::GetChild(const std::string& name) const
{
	if (GameObject* child = FindChild(name))
	{
		return child;
	}
	KCE::Logger::Log("Warning: Child with name '" + name + "' not found.");
	return nullptr;
}

std::string GameObject::GetPath() const
{
	return parent_ ? parent_->GetPath() + "/" + name_ : name_;
}

void GameObject::ApplyTransformToObject3D(CameraManager* camera)
{
	if (!renderable3d_) { return; }

	renderable3d_->SetTranslate(transform_.translate);
	renderable3d_->SetRotate(transform_.rotate);
	renderable3d_->SetScale(transform_.scale);

	// 親子関係の処理
	if (parent_)
	{
		// 親がある場合：親のワールド行列と合成
		Matrix4x4 localMatrix = MakeAffineMatrix(
			transform_.scale,
			transform_.rotate,
			transform_.translate
		);

		// 親が描画物を持たないこともあるので、確定させたワールド行列を使う
		Matrix4x4 parentWorldMatrix = parent_->renderable3d_ ? parent_->renderable3d_->GetWorldMatrix() : parent_->renderWorldMatrix_;
		Matrix4x4 worldMatrix = localMatrix * parentWorldMatrix;

		renderable3d_->UpdateMatrixWithWorld(worldMatrix, camera ? camera->GetActiveCamera() : nullptr);
	}
	else
	{
		// 親がない場合：通常の更新処理
		renderable3d_->Update(0.0f, camera ? camera->GetActiveCamera() : nullptr);
	}
}

void GameObject::ShowImGuiHierarchy()
{
#ifdef USE_IMGUI
	// ユニークIDを設定（同名オブジェクトの区別のため）
	ImGui::PushID(this);

	if (ImGui::TreeNode(tag_.c_str()))
	{
		ImGui::Text("Position");
		ImGui::DragFloat3(KCE::EditorWidgets::Property("位置"), &transform_.translate.x, 0.1f);

		ImGui::Text("Rotation");
		ImGui::DragFloat3(KCE::EditorWidgets::Property("回転"), &transform_.rotate.x, 0.1f);

		ImGui::Text("Scale");
		ImGui::DragFloat3(KCE::EditorWidgets::Property("スケール"), &transform_.scale.x, 0.1f);

		// 子オブジェクトを再帰的に表示
		for (const auto& [name, child] : children_)
		{
			if (child)
			{
				child->ShowImGuiHierarchy();
			}
		}
		ImGui::TreePop();
	}

	ImGui::PopID();
#endif
}

GameObjectComponent::Component* GameObject::AddComponentImmediate(std::unique_ptr<GameObjectComponent::Component> comp, const std::string& typeName)
{
	if (!comp)
	{
		return nullptr;
	}
	GameObjectComponent::Component* result = comp.get();
	result->owner_ = this;
	result->Awake();
	result->awakeCalled_ = true;
	components_.push_back(std::move(comp));
	componentTypeNames_.push_back(typeName);
	if (auto* renderer = dynamic_cast<GameObjectComponent::IRenderableComponent*>(result))
	{
		// 型を見るのは追加のときだけ。毎フレームは一覧をそのまま回す
		renderableComponents_.push_back(renderer);
	}
	if (auto* spriteRenderer = dynamic_cast<GameObjectComponent::ISpriteRenderableComponent*>(result))
	{
		spriteRenderableComponents_.push_back(spriteRenderer);
	}
	SyncComponentActivation();
	return result;
}

namespace
{
	// 外したコンポーネントの預かり場所。数フレーム後に GameObject::PurgeRemovedComponents が壊す
	struct RemovedComponent
	{
		uint64_t frame;
		std::unique_ptr<KCE::GameObjectComponent::Component> component;
	};

	std::vector<RemovedComponent>& GetRemovedComponents()
	{
		static std::vector<RemovedComponent> removed;
		return removed;
	}
}

void GameObject::RemoveComponentImmediate(const std::string& name)
{
	auto nameIt = std::find(componentTypeNames_.begin(), componentTypeNames_.end(), name);
	if (nameIt == componentTypeNames_.end())
	{
		KCE::Logger::Log("Warning: Component not found: " + name);
		return;
	}

	const size_t index = static_cast<size_t>(std::distance(componentTypeNames_.begin(), nameIt));
	auto& component = components_[index];
	if (component->activeInHierarchy_)
	{
		component->OnDisable();
	}
	component->OnDestroy();
	component->destroyed_ = true;
	if (auto* renderer = dynamic_cast<GameObjectComponent::IRenderableComponent*>(component.get()))
	{
		std::erase(renderableComponents_, renderer);
	}
	if (auto* spriteRenderer = dynamic_cast<GameObjectComponent::ISpriteRenderableComponent*>(component.get()))
	{
		std::erase(spriteRenderableComponents_, spriteRenderer);
	}
	// すぐには壊さず預かる（描画を記録したフレームのうちに GPU の資源を壊さないため）
	GetRemovedComponents().push_back({ TimeManager::GetInstance().GetFrameCount(), std::move(components_[index]) });
	components_.erase(components_.begin() + index);
	componentTypeNames_.erase(nameIt);
}

bool GameObject::HasScreenSpaceSprite() const
{
	for (const GameObjectComponent::ISpriteRenderableComponent* sprite : spriteRenderableComponents_)
	{
		if (sprite->IsScreenSpace()) { return true; }
	}
	return false;
}

void GameObject::PurgeRemovedComponents(bool all)
{
	constexpr uint64_t kKeepFrames = 4;
	const uint64_t frame = TimeManager::GetInstance().GetFrameCount();
	std::erase_if(GetRemovedComponents(), [&](const RemovedComponent& removed)
	{
		return all || frame >= removed.frame + kKeepFrames;
	});
}

void GameObject::ProcessPendingChanges()
{
	// 削除処理を先に実行
	if (!pendingRemoves_.empty())
	{
		for (const auto& name : pendingRemoves_)
		{
			RemoveComponentImmediate(name);
		}
		pendingRemoves_.clear();
	}

	// 追加処理を実行
	if (!pendingAdds_.empty())
	{
		for (auto& [name, component] : pendingAdds_)
		{
			AddComponentImmediate(std::move(component), name);
		}
		pendingAdds_.clear();
	}
}

void GameObject::SetActive(bool isActive)
{
	if (isActive_ == isActive)
	{
		return;
	}
	isActive_ = isActive;
	SyncComponentActivation();
}

void GameObject::SyncComponentActivation()
{
	for (auto& component : components_)
	{
		const bool shouldBeActive = component->enabled_ && IsActive();
		if (shouldBeActive == component->activeInHierarchy_)
		{
			continue;
		}
		component->activeInHierarchy_ = shouldBeActive;
		if (shouldBeActive)
		{
			component->OnEnable();
		}
		else
		{
			component->OnDisable();
		}
	}
	for (auto& [name, child] : children_)
	{
		if (child) child->SyncComponentActivation();
	}
}

void GameObject::DestroyAllComponents()
{
	for (auto& component : components_)
	{
		if (component->activeInHierarchy_)
		{
			component->OnDisable();
		}
		if (!component->destroyed_)
		{
			component->OnDestroy();
			component->destroyed_ = true;
		}
	}
	components_.clear();
	componentTypeNames_.clear();
}

void GameObject::DispatchCollisionEnter(const GameObjectComponent::CollisionInfo& info)
{
	for (auto& component : components_)
	{
		if (component->activeInHierarchy_) component->OnCollisionEnter(info);
	}
}

void GameObject::DispatchCollisionStay(const GameObjectComponent::CollisionInfo& info)
{
	for (auto& component : components_)
	{
		if (component->activeInHierarchy_) component->OnCollisionStay(info);
	}
}

void GameObject::DispatchCollisionExit(const GameObjectComponent::CollisionInfo& info)
{
	for (auto& component : components_)
	{
		if (component->activeInHierarchy_) component->OnCollisionExit(info);
	}
}
void GameObject::DispatchObjectCollisionEnter(const GameObjectComponent::CollisionInfo& info)
{
	for (auto& component : components_) if (component->activeInHierarchy_) component->OnObjectCollisionEnter(info);
}
void GameObject::DispatchObjectCollisionStay(const GameObjectComponent::CollisionInfo& info)
{
	for (auto& component : components_) if (component->activeInHierarchy_) component->OnObjectCollisionStay(info);
}
void GameObject::DispatchObjectCollisionExit(const GameObjectComponent::CollisionInfo& info)
{
	for (auto& component : components_) if (component->activeInHierarchy_) component->OnObjectCollisionExit(info);
}

bool GameObject::SaveJson(const std::string& path) const
{
	std::string targetPath = path;
	if (targetPath.empty())
	{
		targetPath = name_ + ".json";
	}

	std::filesystem::path dirPath = PathManager::GetApplicationResourceRoot() / "json" / "gameobject";
	std::filesystem::create_directories(dirPath);
	std::filesystem::path fullPath = dirPath / targetPath;

	// 1. GameObject 自身のパラメータをシリアライズ
	nlohmann::json json = JsonEditableBase::Serialize();

	// 2. 各コンポーネントのJSONをシリアライズして追加
	nlohmann::json compJson = nlohmann::json::object();
	for (size_t index = 0; index < components_.size(); ++index)
	{
		const auto& compName = componentTypeNames_[index];
		const auto& comp = components_[index];
		auto* editableComp = dynamic_cast<JsonEditableBase*>(comp.get());
		if (editableComp)
		{
			compJson[compName] = editableComp->Serialize();
		}
	}

	json["components"] = compJson;

	// 3. スキーマバージョンと安定IDを付与する
	//    バージョンはフォーマット変更時に既存データを読み分けるために必須。
	json["version"] = kGameObjectSchemaVersion;
	json["guid"] = guid_.ToString();

	// 4. ファイルに出力
	std::ofstream ofs(fullPath);
	if (!ofs)
	{
		return false;
	}
	ofs << json.dump(4);
	return true;
}

nlohmann::json GameObject::SerializePrefab() const
{
	nlohmann::json prefab;
	prefab["version"] = 1;
	prefab["name"] = name_;
	prefab["tag"] = tag_;
	// 登録名（transform_）に頼らず、Transform をそのまま書く
	prefab["transform"] = nlohmann::json(transform_);
	// 見えるのが普通なので、隠すときだけ書く（書かれていない古いデータは、そのまま見える）
	if (!visible_)
	{
		prefab["visible"] = false;
	}
	// 親の表示に従うのが普通なので、従わないときだけ書く
	if (!visibleFollowsParent_)
	{
		prefab["visibleFollowsParent"] = false;
	}
	// シーン寿命が普通なので、常駐のときだけ書く
	if (persistent_)
	{
		prefab["persistent"] = true;
	}
	// 本体の立方体を隠しているとき（レンダラーが描く物）は、隠すと書く。書かないと、読み込んだときに立方体が現れる
	if (!bodyVisible_)
	{
		prefab["bodyVisible"] = false;
	}
	if (GetObject3d() && !modelName_.empty())
	{
		prefab["model"] = modelName_;
		// 替えたテクスチャがあれば、メッシュの順に書く（空は本来のまま）
		if (!meshTextures_.empty())
		{
			prefab["meshTextures"] = meshTextures_;
		}
	}

	prefab["components"] = nlohmann::json::array();
	for (size_t index = 0; index < components_.size(); ++index)
	{
		nlohmann::json component;
		component["type"] = componentTypeNames_[index];
		component["enabled"] = components_[index]->IsEnabled();
		component["fields"] = nlohmann::json::object();
		if (const auto* editable = dynamic_cast<const JsonEditableBase*>(components_[index].get()))
		{
			component["fields"] = editable->Serialize();
		}
		prefab["components"].push_back(std::move(component));
	}

	std::vector<std::string> childNames;
	childNames.reserve(children_.size());
	for (const auto& [name, child] : children_)
	{
		if (child) childNames.push_back(name);
	}
	std::sort(childNames.begin(), childNames.end());
	prefab["children"] = nlohmann::json::array();
	for (const auto& childName : childNames)
	{
		prefab["children"].push_back(children_.at(childName)->SerializePrefab());
	}
	return prefab;
}

bool GameObject::SavePrefab(const std::string& path) const
{
	if (path.empty())
	{
		Logger::Log("プレハブの保存先が空です。\n", Logger::LogLevel::Error);
		return false;
	}
	const std::filesystem::path directory = PathManager::GetApplicationResourceRoot() / "json" / "prefab";
	std::error_code error;
	std::filesystem::create_directories(directory, error);
	if (error)
	{
		Logger::Log("プレハブの保存先を作れません: " + directory.string() + "\n", Logger::LogLevel::Error);
		return false;
	}
	const std::filesystem::path fullPath = directory / std::filesystem::path(path).filename();
	std::ofstream output(fullPath);
	if (!output)
	{
		Logger::Log("プレハブを書き込めません: " + fullPath.string() + "\n", Logger::LogLevel::Error);
		return false;
	}
	output << SerializePrefab().dump(4);
	return output.good();
}

bool GameObject::LoadJson(const std::string& path)
{
	std::string targetPath = path;
	if (targetPath.empty())
	{
		targetPath = name_ + ".json";
	}

	std::filesystem::path fullPath = PathManager::GetApplicationResourceRoot() / "json" / "gameobject" / targetPath;
	if (!std::filesystem::exists(fullPath))
	{
		return false;
	}

	std::ifstream ifs(fullPath);
	if (!ifs)
	{
		return false;
	}
	nlohmann::json json;
	try
	{
		ifs >> json;
		ifs.close();
	}
	catch (...)
	{
		ifs.close();
		return false;
	}

	// 1. GameObject 自身のパラメータを復元
	JsonEditableBase::Deserialize(json);

	// 保存されていた安定IDを復元する。
	// guid を持たない旧データは、コンストラクタで採番済みのものをそのまま使う。
	if (json.contains("guid") && json["guid"].is_string())
	{
		Guid loadedGuid;
		if (Guid::TryParse(json["guid"].get<std::string>(), loadedGuid))
		{
			guid_ = loadedGuid;
		}
	}

	// 2. 各コンポーネントのパラメータを復元
	if (json.contains("components") && json["components"].is_object())
	{
		auto componentsNode = json["components"];
		for (auto it = componentsNode.begin(); it != componentsNode.end(); ++it)
		{
			std::string compName = it.key();
			auto nameIt = std::find(componentTypeNames_.begin(), componentTypeNames_.end(), compName);
			if (nameIt != componentTypeNames_.end())
			{
				const size_t index = static_cast<size_t>(std::distance(componentTypeNames_.begin(), nameIt));
				auto* editableComp = dynamic_cast<JsonEditableBase*>(components_[index].get());
				if (editableComp)
				{
					editableComp->Deserialize(it.value());
				}
			}
		}
	}

	return true;
}

void GameObject::DrawImGui()
{
#ifdef USE_IMGUI
	ImGui::PushID(this);

	// --- 名前・タグ・有効 ---
	char nameBuffer[128];
	std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", name_.c_str());
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (ImGui::InputTextWithHint("##Name", "名前", nameBuffer, sizeof(nameBuffer)))
	{
		name_ = nameBuffer;
	}
	ImGui::TextDisabled("タグ: %s", tag_.c_str());
	ImGui::SameLine();
	bool active = isActive_;
	if (ImGui::Checkbox("有効", &active))
	{
		SetActive(active);
	}
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("オフにすると、更新も描画も止まる");
	}
	ImGui::SameLine();
	ImGui::Checkbox("表示", &visible_);
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("オフにすると、描画だけ止まる（更新は続く）。影も落とさない");
	}
	ImGui::SameLine();
	ImGui::Checkbox("親に従う", &visibleFollowsParent_);
	ImGui::SameLine();
	ImGui::Checkbox("シーンをまたいで残す", &persistent_);
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("オフだと、シーンが切り替わるときに片付けられる。オンにすると次のシーンにも残る（親子の root に付ける）");
	}
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("オンだと、親の「表示」をオフにしたとき、この物も描かれない。\nオフにすると、親が隠れても、この物は自分の「表示」だけで決まる");
	}

	// --- Transform。軸ごとに色を付け、ラベルは左にそろえる ---
	ImGui::SeparatorText("Transform");
	const auto drawVector = [](const char* label, Vector3& value, float speed)
	{
		ImGui::PushID(label);
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);
		ImGui::SameLine(72.0f);
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::DragFloat3("##Value", &value.x, speed);
		ImGui::PopID();
	};
	// 位置は 0.01 刻み（Alt を押しながらで 0.001、Shift で 0.1）。UI の置き場所などの細かい調整のため
	// 画面（px）に置くスプライトやゲージは、細かいと動きが見えないので粗くする
	float positionSpeed = 0.01f;
	for (const GameObjectComponent::ISpriteRenderableComponent* sprite : spriteRenderableComponents_)
	{
		if (sprite->IsScreenSpace()) { positionSpeed = 1.0f; break; }
	}
	drawVector("位置", transform_.translate, positionSpeed);
	drawVector("回転", transform_.rotate, 0.01f);
	drawVector("拡大", transform_.scale, 0.01f);

	// --- 子 ---
	if (!children_.empty() && ImGui::TreeNode("子オブジェクト"))
	{
		for (const auto& [childName, child] : children_)
		{
			if (child)
			{
				child->ShowImGuiHierarchy();
			}
		}
		ImGui::TreePop();
	}
	ImGui::PopID();
#endif // USE_IMGUI
}
} // namespace KCE
