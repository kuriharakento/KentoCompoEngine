#include "LightManager.h"
#include "manager/editor/EditorWidgets.h"
#include "level/LevelManager.h"

#include <algorithm>
#include <numbers>
#include <cmath>
#include "DirectXTex/d3dx12.h"
// system
#include "base/Logger.h"
// camera
#include "base/Camera.h"
#include "graphics/shadow/ShadowMap.h"
// math
#include "math/Easing.h"
#include "math/MatrixFunc.h"
// editor
#include "editor/SceneViewContext.h"
#include "editor/SceneGizmo.h"
#include "editor/command/CommandHistory.h"
#include "editor/command/ICommand.h"
#include "externals/imgui/imgui.h"
#include "time/TimeManager.h"
// debug
#include "manager/graphics/LineManager.h"
#include "manager/editor/DebugUIManager.h"

namespace KCE
{
namespace
{
constexpr float kDebugMarkRadius = 0.2f;
constexpr float kMinDebugBrightness = 0.35f;
constexpr float kDirectionEpsilon = 0.001f;
constexpr float kDirectionParallelThreshold = 0.999f;
constexpr float kUnselectedDirectionLength = 1.0f;
constexpr float kSelectedDirectionLength = 5.0f;
constexpr float kDirectionalCameraDistance = 5.0f;
constexpr float kDirectionalCameraHeight = 1.5f;
constexpr int kRangeCircleSegments = 24;
constexpr int kSpotConeEdgeInterval = 6;

struct LightGizmoState
{
	Vector3 position{};
	Vector3 direction{ 0.0f, 0.0f, 1.0f };
};

Quaternion MakeLightRotation(const Vector3& direction)
{
	const Vector3 forward = Vector3::Normalize(direction);
	if (forward.IsZero(kDirectionEpsilon)) return Quaternion::Identity();
	const Vector3 worldUp = std::abs(forward.y) > kDirectionParallelThreshold
		? Vector3{ 0.0f, 0.0f, 1.0f }
		: Vector3{ 0.0f, 1.0f, 0.0f };
	const Vector3 right = Vector3::Normalize(Vector3::Cross(worldUp, forward));
	const Vector3 up = Vector3::Cross(forward, right);
	Matrix4x4 basis = MakeIdentity4x4();
	basis.m[0][0] = right.x; basis.m[0][1] = right.y; basis.m[0][2] = right.z;
	basis.m[1][0] = up.x; basis.m[1][1] = up.y; basis.m[1][2] = up.z;
	basis.m[2][0] = forward.x; basis.m[2][1] = forward.y; basis.m[2][2] = forward.z;
	return Quaternion::FromMatrix(basis);
}

Vector3 GetGizmoForward(const Quaternion& rotation)
{
	const Matrix4x4 basis = rotation.ToMatrix();
	return Vector3::Normalize({ basis.m[2][0], basis.m[2][1], basis.m[2][2] });
}

bool GetDirectionalDisplayPosition(Vector3& position)
{
	Camera* camera = SceneViewContext::HasInstance() ? SceneViewContext::GetInstance()->GetCamera() : nullptr;
	if (!camera) return false;
	const Matrix4x4& cameraWorld = camera->GetWorldMatrix();
	const Vector3 cameraPosition = { cameraWorld.m[3][0], cameraWorld.m[3][1], cameraWorld.m[3][2] };
	const Vector3 cameraForward = { cameraWorld.m[2][0], cameraWorld.m[2][1], cameraWorld.m[2][2] };
	const Vector3 cameraUp = { cameraWorld.m[1][0], cameraWorld.m[1][1], cameraWorld.m[1][2] };
	position = cameraPosition + cameraForward * kDirectionalCameraDistance + cameraUp * kDirectionalCameraHeight;
	return true;
}

class LightGizmoCommand final : public ICommand
{
public:
	LightGizmoCommand(LightManager* manager, SelectionLightType type, std::string name,
		const LightGizmoState& before, const LightGizmoState& after, uint32_t dragId)
		: manager_(manager), type_(type), name_(std::move(name)), before_(before), after_(after), dragId_(dragId) {}

	void Execute() override { Apply(after_); }
	void Undo() override { Apply(before_); }
	std::string GetName() const override { return "Move Light"; }
	bool MergeWith(const ICommand* next) override
	{
		const auto* other = dynamic_cast<const LightGizmoCommand*>(next);
		if (!other || other->manager_ != manager_ || other->type_ != type_ || other->name_ != name_ || other->dragId_ != dragId_)
		{
			return false;
		}
		after_ = other->after_;
		return true;
	}

private:
	void Apply(const LightGizmoState& state) const
	{
		if (!manager_) return;
		switch (type_)
		{
		case SelectionLightType::Directional:
		{
			DirectionalLight light = manager_->GetDirectionalLight();
			light.direction = state.direction;
			manager_->SetDirectionalLight(light);
			break;
		}
		case SelectionLightType::Point:
			manager_->SetPointLightPosition(name_, state.position);
			break;
		case SelectionLightType::Spot:
			manager_->SetSpotLightPosition(name_, state.position);
			manager_->SetSpotLightDirection(name_, state.direction);
			break;
		default:
			break;
		}
	}

	// Framework が所有し、CommandHistory より長く生きる
	LightManager* manager_ = nullptr;
	SelectionLightType type_ = SelectionLightType::None;
	std::string name_;
	LightGizmoState before_{};
	LightGizmoState after_{};
	uint32_t dragId_ = 0;
};

Vector4 MakeVisibleDebugColor(const Vector4& source)
{
	const float brightest = (std::max)({ source.x, source.y, source.z });
	if (brightest <= kDirectionEpsilon)
	{
		return { kMinDebugBrightness, kMinDebugBrightness, kMinDebugBrightness, 1.0f };
	}
	const float scale = (std::max)(1.0f, kMinDebugBrightness / brightest);
	return {
		(std::min)(source.x * scale, 1.0f),
		(std::min)(source.y * scale, 1.0f),
		(std::min)(source.z * scale, 1.0f),
		1.0f
	};
}

bool IsLightSelected(const SelectionItem& selected, SelectionLightType type, const std::string& name)
{
	return selected.kind == SelectionKind::Light && selected.lightType == type && selected.name == name;
}

void DrawCircle(LineManager* lineManager, const Vector3& center, const Vector3& axisA, const Vector3& axisB,
	float radius, const Vector4& color)
{
	for (int i = 0; i < kRangeCircleSegments; ++i)
	{
		const float angle1 = static_cast<float>(i) / kRangeCircleSegments * 2.0f * std::numbers::pi_v<float>;
		const float angle2 = static_cast<float>(i + 1) / kRangeCircleSegments * 2.0f * std::numbers::pi_v<float>;
		const Vector3 point1 = center + (axisA * std::cos(angle1) + axisB * std::sin(angle1)) * radius;
		const Vector3 point2 = center + (axisA * std::cos(angle2) + axisB * std::sin(angle2)) * radius;
		lineManager->DrawLine(point1, point2, color);
	}
}

void DrawRangeSphere(LineManager* lineManager, const Vector3& center, float radius, const Vector4& color)
{
	DrawCircle(lineManager, center, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, radius, color);
	DrawCircle(lineManager, center, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, radius, color);
	DrawCircle(lineManager, center, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, radius, color);
}
} // namespace

LightManager::LightManager()
{
	// ライトの数を初期化
	lightCount_.pointLightCount = 0;
	lightCount_.spotLightCount = 0;
}

LightManager::~LightManager()
{
#ifdef USE_IMGUI
	if (DebugUIManager::HasInstance())
	{
		DebugUIManager::GetInstance()->Unregister(this);
	}
	if (SceneGizmo::HasInstance())
	{
		SceneGizmo::GetInstance()->Unregister(this);
	}
#endif
	// 定数バッファのアンマップ
	if (lightCountResource_)
	{
		lightCountResource_->Unmap(0, nullptr);
	}
	if (pointLightResource_)
	{
		pointLightResource_->Unmap(0, nullptr);
	}
	if (spotLightResource_)
	{
		spotLightResource_->Unmap(0, nullptr);
	}
}

void LightManager::Initialize(DirectXCommon* dxCommon)
{
	// 引数をメンバ変数に記録
	dxCommon_ = dxCommon;

	// 定数バッファの作成
	CreateConstantBuffer();

	// ディレクショナルライト用バッファの作成
	CreateDirectionalLightBuffer();

	// デフォルトのイージング関数を設定
	pEasingFunc_ = EaseInSine<float>;

#ifdef USE_IMGUI
	// 一覧は Hierarchy、1つずつの詳細は Inspector、全体の操作は Settings に分けて出す
	DebugUIManager::GetInstance()->RegisterSettingsPage(this, "シーン", "ライト", [this]() { this->DrawImGui(); });
	DebugUIManager::GetInstance()->RegisterHierarchySection(this, "ライト", [this]() { this->DrawHierarchyImGui(); });
	DebugUIManager::GetInstance()->RegisterInspector(this, SelectionKind::Light, [this](const SelectionItem& item) { this->DrawInspectorImGui(item); });

	GizmoTarget lightTarget;
	lightTarget.getPose = [this](const SelectionItem& item, Matrix4x4& world, uint32_t& operations)
	{
		Vector3 position{};
		Vector3 direction{ 0.0f, 0.0f, 1.0f };
		switch (item.lightType)
		{
		case SelectionLightType::Directional:
			if (!GetDirectionalDisplayPosition(position)) return false;
			direction = directionalLight_.direction;
			operations = kGizmoRotate;
			break;
		case SelectionLightType::Point:
		{
			const auto found = pointLights_.find(item.name);
			if (found == pointLights_.end()) return false;
			position = found->second.gpuData.position;
			operations = kGizmoTranslate;
			break;
		}
		case SelectionLightType::Spot:
		{
			const auto found = spotLights_.find(item.name);
			if (found == spotLights_.end()) return false;
			position = found->second.gpuData.position;
			direction = found->second.gpuData.direction;
			operations = kGizmoTranslate | kGizmoRotate;
			break;
		}
		default:
			return false;
		}
		world = Multiply(MakeLightRotation(direction).ToMatrix(), MakeTranslateMatrix(position));
		return true;
	};
	lightTarget.apply = [this](const SelectionItem& item, const GizmoResult& after, uint32_t dragId)
	{
		LightGizmoState before;
		LightGizmoState moved;
		moved.position = after.translate;
		moved.direction = GetGizmoForward(after.rotate);
		switch (item.lightType)
		{
		case SelectionLightType::Directional:
			before.direction = directionalLight_.direction;
			break;
		case SelectionLightType::Point:
		{
			const auto found = pointLights_.find(item.name);
			if (found == pointLights_.end()) return;
			before.position = found->second.gpuData.position;
			break;
		}
		case SelectionLightType::Spot:
		{
			const auto found = spotLights_.find(item.name);
			if (found == spotLights_.end()) return;
			before.position = found->second.gpuData.position;
			before.direction = found->second.gpuData.direction;
			break;
		}
		default:
			return;
		}
		CommandHistory::GetInstance()->Execute(std::make_unique<LightGizmoCommand>(
			this, item.lightType, item.name, before, moved, dragId));
	};
	SceneGizmo::GetInstance()->RegisterTarget(this, SelectionKind::Light, std::move(lightTarget));
#endif
}

void LightManager::Update()
{
	// フレーム間の経過時間を取得。時計を指定していなければ Game
	float deltaTime = TimeManager::GetInstance().GetDeltaTime(clock_);

	/*--------------[ ポイントライトの更新 ]-----------------*/
	for (auto& [name, light] : pointLights_) {
		// グラデーションが有効な場合のみ処理
		if (light.isGradientActive) {
			// 経過時間を更新
			light.elapsedTime += deltaTime;
			if (light.elapsedTime > light.duration) {
				light.elapsedTime = 0.0f;
				light.isReversing = !light.isReversing;  // 補間の方向を反転
			}
			// 補間係数の計算
			float t = light.elapsedTime / light.duration;
			t = light.easingFunction(t);  // イージング関数を適用
			// 色の補間
			if (light.isReversing) {
				light.gpuData.color = Vector4::Lerp(light.endColor, light.startColor, t);
			} else {
				light.gpuData.color = Vector4::Lerp(light.startColor, light.endColor, t);
			}
		}
		// シャドウが有効なら行列を更新
		if (light.shadowEnabled) {
			UpdatePointLightShadowMatrix(name, 0.1f, light.gpuData.radius);
		}
	}

	/*--------------[ スポットライトの更新 ]-----------------*/
	for (auto& [name, light] : spotLights_) {
		// グラデーションが有効な場合のみ処理
		if (light.isGradientActive) {
			// 経過時間を更新
			light.elapsedTime += deltaTime;
			if (light.elapsedTime > light.duration) {
				light.elapsedTime = 0.0f;
				light.isReversing = !light.isReversing;  // 補間の方向を反転
			}
			// 補間係数の計算
			float t = light.elapsedTime / light.duration;
			t = light.easingFunction(t);  // イージング関数を適用
			// 色の補間
			if (light.isReversing) {
				light.gpuData.color = Vector4::Lerp(light.endColor, light.startColor, t);
			} else {
				light.gpuData.color = Vector4::Lerp(light.startColor, light.endColor, t);
			}
		}
		// シャドウが有効なら行列を更新
		if (light.shadowEnabled) {
			// 深度バッファの精度を確保するため、Near/Far比を制限（最大500:1）
			float farPlane = light.gpuData.distance;
			float nearPlane = (std::max)(farPlane / 500.0f, 0.5f);
			UpdateSpotLightShadowMatrix(name, nearPlane, farPlane);
		}
	}

	/*--------------[ GPUに送るデータを更新 ]-----------------*/

	// ポイントライトデータの転送
	uint32_t pointLightIndex = 0;
	for (const auto& [name, light] : pointLights_) {
		pointLightData_[pointLightIndex++] = light.gpuData;
	}

	// スポットライトデータの転送
	uint32_t spotLightIndex = 0;
	for (const auto& [name, light] : spotLights_) {
		spotLightData_[spotLightIndex++] = light.gpuData;
	}

	// ライトの数を更新
	lightCount_.pointLightCount = pointLightIndex;
	lightCount_.spotLightCount = spotLightIndex;

	// 定数バッファにライトの数を更新
	lightCountData_->pointLightCount = lightCount_.pointLightCount;
	lightCountData_->spotLightCount = lightCount_.spotLightCount;

	// ディレクショナルライトのデータを更新（ImGuiからのリアルタイム編集を反映）
	if (directionalLightData_) {
		*directionalLightData_ = directionalLight_;
	}

}

void LightManager::Draw()
{
	// ポイントライトのシェーダーリソースビューを設定
	dxCommon_->GetCommandList()->SetGraphicsRootShaderResourceView(5, pointLightResource_->GetGPUVirtualAddress());
	// スポットライトのシェーダーリソースビューを設定
	dxCommon_->GetCommandList()->SetGraphicsRootShaderResourceView(6, spotLightResource_->GetGPUVirtualAddress());
	// ライトの数の定数バッファビューを設定
	dxCommon_->GetCommandList()->SetGraphicsRootConstantBufferView(7, lightCountResource_->GetGPUVirtualAddress());
}

void LightManager::DrawDebugLines()
{
	auto* lineManager = LineManager::GetInstance();
	if (!lineManager) return;
	const SelectionItem& selected = SelectionContext::GetInstance()->GetPrimary();
	static const std::string kDirectionalLightName;

	// ディレクショナルライトの可視化
	const bool directionalSelected = IsLightSelected(selected, SelectionLightType::Directional, kDirectionalLightName);
	// 位置を持たないのでカメラの前について回る。常に出すと画面に居座るので、選んでいるときだけ出す
	if (showDirectionalLightDebug_ && directionalSelected
		&& SceneViewContext::HasInstance() && SceneViewContext::GetInstance()->GetCamera())
	{
		Vector3 origin{};
		GetDirectionalDisplayPosition(origin);
		const Vector3 direction = Vector3::Normalize(directionalLight_.direction);
		const Vector4 color = MakeVisibleDebugColor(directionalLight_.color);
		lineManager->DrawArrow(origin, direction, kSelectedDirectionLength, color);
	}

	// ポイントライトの可視化
	if (showPointLightDebug_)
	{
		for (const auto& [name, light] : pointLights_)
		{
			const bool isSelected = IsLightSelected(selected, SelectionLightType::Point, name);
			if (showSelectedLightOnly_ && !isSelected) continue;
			const Vector3& position = light.gpuData.position;
			const Vector4 color = MakeVisibleDebugColor(light.gpuData.color);
			lineManager->DrawSphere(position, kDebugMarkRadius, color);
			if (isSelected) DrawRangeSphere(lineManager, position, light.gpuData.radius, color);
		}
	}

	// スポットライトの可視化
	if (showSpotLightDebug_)
	{
		for (const auto& [name, light] : spotLights_)
		{
			const bool isSelected = IsLightSelected(selected, SelectionLightType::Spot, name);
			if (showSelectedLightOnly_ && !isSelected) continue;
			const Vector3& position = light.gpuData.position;
			const Vector3 direction = Vector3::Normalize(light.gpuData.direction);
			const Vector4 color = MakeVisibleDebugColor(light.gpuData.color);
			lineManager->DrawSphere(position, kDebugMarkRadius, color);
			lineManager->DrawArrow(position, direction,
				isSelected ? light.gpuData.distance : kUnselectedDirectionLength, color);
			if (!isSelected) continue;

			const float coneAngle = std::acos((std::clamp)(light.gpuData.cosAngle, -1.0f, 1.0f));
			const float coneRadius = light.gpuData.distance * std::tan(coneAngle);
			const Vector3 coneEnd = position + direction * light.gpuData.distance;
			Vector3 right = Vector3::Cross(direction, { 0.0f, 1.0f, 0.0f });
			if (right.Length() < kDirectionEpsilon) right = Vector3::Cross(direction, { 1.0f, 0.0f, 0.0f });
			right = Vector3::Normalize(right);
			const Vector3 up = Vector3::Cross(right, direction);
			DrawCircle(lineManager, coneEnd, right, up, coneRadius, color);
			for (int i = 0; i < kRangeCircleSegments; i += kSpotConeEdgeInterval)
			{
				const float angle = static_cast<float>(i) / kRangeCircleSegments * 2.0f * std::numbers::pi_v<float>;
				const Vector3 edge = coneEnd + (right * std::cos(angle) + up * std::sin(angle)) * coneRadius;
				lineManager->DrawLine(position, edge, color);
			}
		}
	}
}

void LightManager::AddPointLight(const std::string& name)
{
	// 最大個数に達している場合は追加しない
	if (pointLights_.size() >= LightMaxCount::kMaxPointLightCount)
	{
		Logger::Log("ポイントライトの最大数に達しているため追加できません\n");
		return;
	}

	// ポイントライトを作成と初期化
	GPUPointLight pointLight;
	pointLight.color = { 1.0f,1.0f,1.0f,1.0f };
	pointLight.position = { 0.0f,2.0f,0.0f };
	pointLight.intensity = 1.0f;
	pointLight.radius = 3.0f;
	pointLight.decay = 1.0f;
	pointLights_.emplace(name, pointLight);

	// 名前を保存
	pointLightNames_.push_back(name);
	// ライトの数をインクリメント
	++lightCount_.pointLightCount;
}

void LightManager::AddSpotLight(const std::string& name)
{
	// 最大個数に達している場合は追加しない
	if (spotLights_.size() >= LightMaxCount::kMaxSpotLightCount)
	{
		Logger::Log("スポットライトの最大数に達しているため追加できません\n");
		return;
	}

	// スポットライトを作成と初期化
    CPUSpotLight spotLight;
    spotLight.gpuData.color = { 1.0f, 1.0f, 1.0f, 1.0f };
    spotLight.gpuData.position = { 0.0f, 1.0f, 0.0f };
    spotLight.gpuData.distance = 7.0f;
    spotLight.gpuData.intensity = 4.0f;
    spotLight.gpuData.direction = Vector3::Normalize({ 0.0f, -1.0f, 1.0f });
    spotLight.gpuData.cosAngle = std::cos(std::numbers::pi_v<float> / 3.0f);
    spotLight.gpuData.decay = 2.0f;
    spotLight.gpuData.cosFalloffStart = 1.0f;
    spotLight.gpuData.shadowEnabled = 1;  // シャドウ有効
    spotLight.gpuData.padding = { 0.0f, 0.0f, 0.0f, 0.0f };
    spotLight.gpuData.shadowViewProj = MakeIdentity4x4();
	spotLight.isGradientActive = false;
	spotLight.shadowEnabled = true;

	// リストに追加
	spotLights_.emplace(name, spotLight);
	// 名前を保存
	spotLightNames_.push_back(name);
	// ライトの数をインクリメント
	++lightCount_.spotLightCount;
}

void LightManager::RemovePointLight(const std::string& name)
{
	// 数は Update で map から数え直すので、ここでは map と名前の一覧だけ外す
	if (pointLights_.erase(name) == 0)
	{
		return;
	}
	std::erase(pointLightNames_, name);
	pointLightVPIndices_.erase(name);
	levelManagedPointLights_.erase(name);
}

void LightManager::RemoveSpotLight(const std::string& name)
{
	if (spotLights_.erase(name) == 0)
	{
		return;
	}
	std::erase(spotLightNames_, name);
	spotLightVPIndices_.erase(name);
	levelManagedSpotLights_.erase(name);
}

namespace
{
// 影行列バッファの番号のうち、使われていない一番小さい番号を返す。全部埋まっていれば maxCount
uint32_t FindFreeShadowIndex(const std::unordered_map<std::string, uint32_t>& used, uint32_t maxCount)
{
	for (uint32_t i = 0; i < maxCount; ++i)
	{
		bool taken = false;
		for (const auto& [name, index] : used)
		{
			if (index == i)
			{
				taken = true;
				break;
			}
		}
		if (!taken)
		{
			return i;
		}
	}
	return maxCount;
}
} // namespace

void LightManager::SetLevelManaged(const std::string& name, bool isSpot, bool managed)
{
	auto& set = isSpot ? levelManagedSpotLights_ : levelManagedPointLights_;
	if (managed) { set.insert(name); }
	else { set.erase(name); }
}

bool LightManager::IsLevelManaged(const std::string& name, bool isSpot) const
{
	return (isSpot ? levelManagedSpotLights_ : levelManagedPointLights_).contains(name);
}

bool LightManager::RenamePointLight(const std::string& oldName, const std::string& newName)
{
	if (newName.empty() || pointLights_.contains(newName))
	{
		return false;
	}
	auto node = pointLights_.extract(oldName);
	if (node.empty())
	{
		return false;
	}
	node.key() = newName;
	pointLights_.insert(std::move(node));
	std::replace(pointLightNames_.begin(), pointLightNames_.end(), oldName, newName);
	// 影行列の番号は名前で引くので、古い名前の分は空ける（次の更新で割り当て直す）
	pointLightVPIndices_.erase(oldName);
	if (levelManagedPointLights_.erase(oldName) > 0) { levelManagedPointLights_.insert(newName); }
	return true;
}

bool LightManager::RenameSpotLight(const std::string& oldName, const std::string& newName)
{
	if (newName.empty() || spotLights_.contains(newName))
	{
		return false;
	}
	auto node = spotLights_.extract(oldName);
	if (node.empty())
	{
		return false;
	}
	node.key() = newName;
	spotLights_.insert(std::move(node));
	std::replace(spotLightNames_.begin(), spotLightNames_.end(), oldName, newName);
	spotLightVPIndices_.erase(oldName);
	if (levelManagedSpotLights_.erase(oldName) > 0) { levelManagedSpotLights_.insert(newName); }
	return true;
}

void LightManager::Clear()
{
	// 全てのライトをクリア
	pointLights_.clear();
	spotLights_.clear();
	pointLightNames_.clear();
	spotLightNames_.clear();
	lightCount_.pointLightCount = 0;
	lightCount_.spotLightCount = 0;
	pointLightVPIndices_.clear();
	spotLightVPIndices_.clear();
	levelManagedPointLights_.clear();
	levelManagedSpotLights_.clear();
}

void LightManager::StartGradient(const std::string& name, const Vector4& startColor, const Vector4& endColor, float duration, std::function<float(float)> easingFunction)
{
	// ポイントライトを検索
	if (pointLights_.find(name) != pointLights_.end()) {
		auto& light = pointLights_.at(name);
		light.startColor = startColor;
		light.endColor = endColor;
		light.duration = duration;
		light.elapsedTime = 0.0f;
		light.isReversing = false;
		light.isGradientActive = true;
		light.easingFunction = easingFunction;
	// スポットライトを検索
	} else if (spotLights_.find(name) != spotLights_.end()) {
		auto& light = spotLights_.at(name);
		light.startColor = startColor;
		light.endColor = endColor;
		light.duration = duration;
		light.elapsedTime = 0.0f;
		light.isReversing = false;
		light.isGradientActive = true;
		light.easingFunction = easingFunction;
	} else {
		// ライトが見つからない場合はログを出力
		Logger::Log("ライトが見つかりません: " + name);
	}
}

void LightManager::CreateConstantBuffer()
{
	/*--------------[ ライトの数リソースを作成 ]-----------------*/

	lightCountResource_ = dxCommon_->CreateBufferResource(sizeof(LightCount));

	/*--------------[ ライトの数リソースにデータを書き込むためのアドレスを取得 ]-----------------*/

	lightCountResource_->Map(
		0,
		nullptr,
		reinterpret_cast<void**>(&lightCountData_)
	);

	// デフォルト値を設定
	lightCountData_->pointLightCount = 0;
	lightCountData_->spotLightCount = 0;

	/*--------------[ ポイントライトリソースを作成 ]-----------------*/

	pointLightResource_ = dxCommon_->CreateBufferResource(sizeof(GPUPointLight) * LightMaxCount::kMaxPointLightCount);

	/*--------------[ ポイントライトリソースにデータを書き込むためのアドレスを取得 ]-----------------*/

	pointLightResource_->Map(
		0,
		nullptr,
		reinterpret_cast<void**>(&pointLightData_)
	);

	// デフォルト値を設定
	pointLightData_->color = { 1.0f,1.0f,1.0f,1.0f };
	pointLightData_->position = { 0.0f,0.0f,0.0f };
	pointLightData_->intensity = 1.0f;
	pointLightData_->radius = 3.0f;

	/*--------------[ スポットライトリソースを作成 ]-----------------*/

	spotLightResource_ = dxCommon_->CreateBufferResource(sizeof(GPUSpotLight) * LightMaxCount::kMaxSpotLightCount);

	/*--------------[ スポットライトリソースにデータを書き込むためのアドレスを取得 ]-----------------*/

	spotLightResource_->Map(
		0,
		nullptr,
		reinterpret_cast<void**>(&spotLightData_)
	);

	// デフォルト値を設定
	spotLightData_->color = { 1.0f,1.0f,1.0f,1.0f };
	spotLightData_->position = { 0.0f,0.0f,0.0f };
	spotLightData_->intensity = 1.0f;
	spotLightData_->distance = 3.0f;
	spotLightData_->decay = 1.0f;
	spotLightData_->direction = { 0.0f,-1.0f,0.0f };
	spotLightData_->cosAngle = 0.0f;
	spotLightData_->cosFalloffStart = 0.0f;

	/*--------------[ スポットライト用シャドウ行列バッファを作成 ]-----------------*/
	for (uint32_t i = 0; i < kMaxSpotLightShadows; ++i) {
		spotLightVPResources_[i] = dxCommon_->CreateBufferResource(256); // 256バイトアライメント
		spotLightVPResources_[i]->Map(0, nullptr, reinterpret_cast<void**>(&spotLightVPData_[i]));
		*spotLightVPData_[i] = MakeIdentity4x4();
	}

	/*--------------[ ポイントライト用シャドウ行列バッファを作成 ]-----------------*/
	for (uint32_t i = 0; i < kMaxPointLightShadows; ++i) {
		for (uint32_t face = 0; face < 6; ++face) {
			pointLightVPResources_[i][face] = dxCommon_->CreateBufferResource(256); // 256バイトアライメント
			pointLightVPResources_[i][face]->Map(0, nullptr, reinterpret_cast<void**>(&pointLightVPData_[i][face]));
			*pointLightVPData_[i][face] = MakeIdentity4x4();
		}
	}
}

void LightManager::DrawImGui()
{
#ifdef USE_IMGUI
	using KCE::EditorWidgets::BeginSection;
	using KCE::EditorWidgets::EndSection;
	using KCE::EditorWidgets::Property;

	// 全消しの確認ポップアップ用。どれを消すかを覚えておく
	enum class ClearTarget { None, Point, Spot, All };
	static ClearTarget pendingClear = ClearTarget::None;
	constexpr const char* kClearPopupId = "ライトを消す##LightClear";

	// Level の要素になっていないライトだけを消す
	const auto clearUnmanaged = [this](bool isSpot)
	{
		auto& names = isSpot ? spotLightNames_ : pointLightNames_;
		const std::vector<std::string> targets = names;
		for (const auto& name : targets)
		{
			if (IsLevelManaged(name, isSpot)) { continue; }
			if (isSpot) { RemoveSpotLight(name); }
			else { RemovePointLight(name); }
		}
		(isSpot ? lightCount_.spotLightCount : lightCount_.pointLightCount) = static_cast<uint32_t>(names.size());
	};

	/*--------------[ デバッグ表示 ]-----------------*/
	if (BeginSection("デバッグ表示"))
	{
		ImGui::Checkbox(Property("ディレクショナルライト"), &showDirectionalLightDebug_);
		ImGui::Checkbox(Property("ポイントライト"), &showPointLightDebug_);
		ImGui::Checkbox(Property("スポットライト"), &showSpotLightDebug_);
		ImGui::Checkbox(Property("選んでいるライトだけ"), &showSelectedLightOnly_);
		EndSection();
	}

	/*--------------[ ライト一覧 ]-----------------*/
	if (BeginSection("ライト一覧"))
	{
		ImGui::Text("ポイントライト : %d 本 / スポットライト : %d 本", lightCount_.pointLightCount, lightCount_.spotLightCount);

		if (ImGui::Button("ポイントライトを追加"))
		{
			AddPointLight("PointLight" + std::to_string(pointLights_.size()));
		}
		ImGui::SameLine();
		if (ImGui::Button("スポットライトを追加"))
		{
			AddSpotLight("SpotLight" + std::to_string(spotLights_.size()));
		}

		// 消すボタンは押し間違いで全部飛ぶので、確認を挟む
		if (ImGui::Button("ポイントを全部消す"))
		{
			pendingClear = ClearTarget::Point;
			ImGui::OpenPopup(kClearPopupId);
		}
		ImGui::SameLine();
		if (ImGui::Button("スポットを全部消す"))
		{
			pendingClear = ClearTarget::Spot;
			ImGui::OpenPopup(kClearPopupId);
		}
		ImGui::SameLine();
		if (ImGui::Button("すべて消す"))
		{
			pendingClear = ClearTarget::All;
			ImGui::OpenPopup(kClearPopupId);
		}

		if (ImGui::BeginPopupModal(kClearPopupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			const char* targetName = pendingClear == ClearTarget::Point ? "ポイントライト"
				: pendingClear == ClearTarget::Spot ? "スポットライト" : "ポイントとスポットのライト";
			ImGui::Text("%sを全部消します。元に戻せません。", targetName);
			ImGui::TextDisabled("Level の要素になっているライトは消さない");
			if (ImGui::Button("消す"))
			{
				// Level の要素になっているライトは巻き込まない（要素が空洞になるため）
				if (pendingClear == ClearTarget::Point || pendingClear == ClearTarget::All)
				{
					clearUnmanaged(false);
				}
				if (pendingClear == ClearTarget::Spot || pendingClear == ClearTarget::All)
				{
					clearUnmanaged(true);
				}
				pendingClear = ClearTarget::None;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("やめる"))
			{
				pendingClear = ClearTarget::None;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		// 1つずつの設定は Hierarchy で選んで Inspector で直す
		ImGui::TextDisabled("1本ずつの設定は Hierarchy で選んで Inspector で直す");
		EndSection();
	}

	/*--------------[ 平行光源 ]-----------------*/
	if (BeginSection("平行光源"))
	{
		SelectionItem directionalItem;
		directionalItem.kind = SelectionKind::Light;
		directionalItem.lightType = SelectionLightType::Directional;
		DrawInspectorImGui(directionalItem);
		EndSection();
	}

	/*--------------[ ライトの編集 ]-----------------*/
	if (BeginSection("ライトの編集"))
	{
		// ここで選んだ1本を直す。Hierarchy の選択とは独立
		static SelectionLightType editType = SelectionLightType::Point;
		static std::string editName;

		// 消えた・名前が変わったライトを選んだままにしない
		if (!editName.empty())
		{
			const auto& names = (editType == SelectionLightType::Spot) ? spotLightNames_ : pointLightNames_;
			if (std::find(names.begin(), names.end(), editName) == names.end())
			{
				editName.clear();
			}
		}

		const auto drawPicker = [this](SelectionLightType type, const std::vector<std::string>& names, const char* label)
		{
			ImGui::PushID(label);
			ImGui::TextDisabled("%s", label);
			for (const auto& name : names)
			{
				ImGui::PushID(name.c_str());
				const bool selected = (editType == type && editName == name);
				const std::string rowLabel = IsLevelManaged(name, type == SelectionLightType::Spot) ? name + "  [Level]" : name;
				if (ImGui::Selectable(rowLabel.c_str(), selected))
				{
					editType = type;
					editName = name;
				}
				ImGui::PopID();
			}
			ImGui::PopID();
		};

		ImGui::BeginChild("LightPicker", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 6.0f), true);
		drawPicker(SelectionLightType::Point, pointLightNames_, "ポイントライト");
		drawPicker(SelectionLightType::Spot, spotLightNames_, "スポットライト");
		ImGui::EndChild();

		if (!editName.empty())
		{
			SelectionItem item;
			item.kind = SelectionKind::Light;
			item.lightType = editType;
			item.name = editName;
			DrawInspectorImGui(item);
		}
		else
		{
			ImGui::TextDisabled("上の一覧からライトを選ぶ");
		}

		// 選んだライトを、Level ウィンドウで開いているステージの要素にして、保存・読み込みできるようにする
		static std::string adoptMessage;
		const bool hasStage = KCE::LevelManager::HasInstance() && !KCE::LevelManager::GetInstance()->GetSelectedStageName().empty();
		const bool alreadyManaged = !editName.empty() && IsLevelManaged(editName, editType == SelectionLightType::Spot);
		ImGui::BeginDisabled(editName.empty() || !hasStage || alreadyManaged);
		if (ImGui::Button("Level の要素として追加"))
		{
			const bool added = KCE::LevelManager::GetInstance()->AdoptLightAsElement(editName, editType == SelectionLightType::Spot);
			adoptMessage = added ? "追加した: " + editName : "追加できなかった（同じ名前の要素がある、など）";
		}
		ImGui::EndDisabled();
		if (!hasStage)
		{
			ImGui::TextDisabled("Level ウィンドウでステージを開くと押せる");
		}
		else if (!adoptMessage.empty())
		{
			ImGui::TextDisabled("%s", adoptMessage.c_str());
		}
		EndSection();
	}

	/*--------------[ グラデーション ]-----------------*/
	if (BeginSection("グラデーション"))
	{
		// イージングの表。上の並びが選択肢の並びになる
		struct EasingEntry
		{
			const char* name;
			float (*func)(float);
		};
		static const EasingEntry kEasings[] = {
			{ "EaseInSine", EaseInSine<float> },
			{ "EaseOutSine", EaseOutSine<float> },
			{ "EaseInOutSine", EaseInOutSine<float> },
			{ "EaseInQuint", EaseInQuint<float> },
			{ "EaseOutQuint", EaseOutQuint<float> },
			{ "EaseInOutQuint", EaseInOutQuint<float> },
			{ "EaseInCirc", EaseInCirc<float> },
			{ "EaseOutCirc", EaseOutCirc<float> },
			{ "EaseInOutCirc", EaseInOutCirc<float> },
			{ "EaseInElastic", EaseInElastic<float> },
			{ "EaseOutElastic", EaseOutElastic<float> },
			{ "EaseInOutElastic", EaseInOutElastic<float> },
			{ "EaseInExpo", EaseInExpo<float> },
			{ "EaseOutQuad", EaseOutQuad<float> },
			{ "EaseInOutQuart", EaseInOutQuart<float> },
			{ "EaseInBack", EaseInBack<float> },
			{ "EaseOutBack", EaseOutBack<float> },
			{ "EaseInOutBack", EaseInOutBack<float> },
			{ "EaseInBounce", EaseInBounce<float> },
			{ "EaseOutBounce", EaseOutBounce<float> },
			{ "EaseInOutBounce", EaseInOutBounce<float> },
		};
		constexpr int kEasingCount = static_cast<int>(sizeof(kEasings) / sizeof(kEasings[0]));

		// 今の関数から選択番号を引く（static にしないので、他から変えられても表示がずれない）
		int easingIndex = 0;
		for (int i = 0; i < kEasingCount; ++i)
		{
			if (kEasings[i].func == pEasingFunc_)
			{
				easingIndex = i;
				break;
			}
		}

		static int gradientTarget = 0; // 0: ポイント / 1: スポット
		ImGui::Combo(Property("対象"), &gradientTarget, "ポイントライト\0スポットライト\0");
		ImGui::DragFloat(Property("時間 (秒)"), &duration_, 0.1f, 0.0f, 10.0f);
		if (ImGui::BeginCombo(Property("イージング関数"), kEasings[easingIndex].name))
		{
			for (int i = 0; i < kEasingCount; ++i)
			{
				if (ImGui::Selectable(kEasings[i].name, i == easingIndex))
				{
					pEasingFunc_ = kEasings[i].func;
				}
			}
			ImGui::EndCombo();
		}

		const bool isPoint = (gradientTarget == 0);
		Vector4& startColor = isPoint ? startPointLightColor_ : startSpotLightColor_;
		Vector4& endColor = isPoint ? endPointLightColor_ : endSpotLightColor_;
		ImGui::ColorEdit4(Property("開始色"), &startColor.x);
		ImGui::ColorEdit4(Property("終了色"), &endColor.x);

		// 対象の全ライトに適用する
		if (ImGui::Button("グラデーション開始"))
		{
			const auto& names = isPoint ? pointLightNames_ : spotLightNames_;
			for (const auto& name : names)
			{
				StartGradient(name, startColor, endColor, duration_, pEasingFunc_);
			}
		}
		EndSection();
	}
#endif
}

void LightManager::DrawHierarchyImGui()
{
#ifdef USE_IMGUI
	// 選ばれているかは今の選択と直接比べる（毎フレーム選択を作らない）
	const SelectionItem& primary = SelectionContext::GetInstance()->GetPrimary();
	const auto drawEntry = [&primary](SelectionLightType type, const std::string& name, const char* label)
	{
		const bool isSelected = primary.kind == SelectionKind::Light && primary.lightType == type && primary.name == name;
		if (ImGui::Selectable(label, isSelected))
		{
			SelectionItem item;
			item.kind = SelectionKind::Light;
			item.lightType = type;
			item.name = name;
			SelectionContext::GetInstance()->Select(item);
		}
	};

	// 平行光源はシーンに1つなので名前を持たない
	static const std::string kDirectionalLightName;
	drawEntry(SelectionLightType::Directional, kDirectionalLightName, "Directional Light");
	// ポイントとスポットで同じ名前を付けられるので、種類ごとに ID を分けてから名前で分ける
	ImGui::PushID("Point");
	for (const auto& name : pointLightNames_)
	{
		// Level の要素になっているライトは、Level 側の行だけに出す
		if (levelManagedPointLights_.contains(name)) { continue; }
		ImGui::PushID(name.c_str());
		drawEntry(SelectionLightType::Point, name, name.c_str());
		ImGui::PopID();
	}
	ImGui::PopID();
	ImGui::PushID("Spot");
	for (const auto& name : spotLightNames_)
	{
		if (levelManagedSpotLights_.contains(name)) { continue; }
		ImGui::PushID(name.c_str());
		drawEntry(SelectionLightType::Spot, name, name.c_str());
		ImGui::PopID();
	}
	ImGui::PopID();
#endif
}

#ifdef USE_IMGUI
namespace
{
// cos で持っている角度を、度で見せて直す。範囲は 0〜180 度
void DragCosAngleAsDegrees(const char* label, float& cosValue)
{
	constexpr float kRadToDeg = 57.2957795f; // 180 / pi
	constexpr float kMinDegrees = 0.0f;
	constexpr float kMaxDegrees = 180.0f;
	constexpr float kDragSpeed = 0.5f;
	const float clamped = (std::min)(1.0f, (std::max)(-1.0f, cosValue));
	float degrees = std::acos(clamped) * kRadToDeg;
	if (ImGui::DragFloat(KCE::EditorWidgets::Property(label), &degrees, kDragSpeed, kMinDegrees, kMaxDegrees, "%.1f"))
	{
		cosValue = std::cos(degrees / kRadToDeg);
	}
}
} // namespace
#endif

void LightManager::DrawInspectorImGui(const SelectionItem& item)
{
#ifdef USE_IMGUI
	switch (item.lightType)
	{
	case SelectionLightType::Directional:
		ImGui::SeparatorText("平行光源");
		ImGui::ColorEdit4(KCE::EditorWidgets::Property("色"), &directionalLight_.color.x);
		ImGui::DragFloat3(KCE::EditorWidgets::Property("向き"), &directionalLight_.direction.x, 0.05f, -1.0f, 1.0f);
		if (ImGui::IsItemDeactivatedAfterEdit()) {
			directionalLight_.direction = Vector3::Normalize(directionalLight_.direction);
		}
		ImGui::DragFloat(KCE::EditorWidgets::Property("強さ"), &directionalLight_.intensity, 0.05f, 0.0f, 10.0f);
		ImGui::ColorEdit4(KCE::EditorWidgets::Property("環境光の色"), &directionalLight_.ambient.x);
		// 影が原因か切り分けるときに切る
		ImGui::Checkbox(KCE::EditorWidgets::Property("影を出す"), &directionalShadowEnabled_);
		break;

	case SelectionLightType::Point:
	{
		// 選んだ後で消されていることがあるので、at ではなく find で引く
		const auto it = pointLights_.find(item.name);
		if (it == pointLights_.end())
		{
			ImGui::TextDisabled("このライトは見つかりません（消えたかもしれません）");
			break;
		}
		GPUPointLight& light = it->second.gpuData;
		ImGui::SeparatorText(item.name.c_str());
		ImGui::ColorEdit4(KCE::EditorWidgets::Property("色"), &light.color.x);
		ImGui::DragFloat3(KCE::EditorWidgets::Property("位置"), &light.position.x, 0.1f);
		ImGui::DragFloat(KCE::EditorWidgets::Property("強さ"), &light.intensity, 0.1f, 0.0f,100.0f);
		ImGui::DragFloat(KCE::EditorWidgets::Property("半径"), &light.radius, 0.1f, 0.0f,1000.0f);
		ImGui::DragFloat(KCE::EditorWidgets::Property("減衰"), &light.decay, 0.1f, 0.0f,10.0f);
		ImGui::Checkbox(KCE::EditorWidgets::Property("影を出す"), &it->second.shadowEnabled);
		break;
	}

	case SelectionLightType::Spot:
	{
		const auto it = spotLights_.find(item.name);
		if (it == spotLights_.end())
		{
			ImGui::TextDisabled("このライトは見つかりません（消えたかもしれません）");
			break;
		}
		GPUSpotLight& light = it->second.gpuData;
		ImGui::SeparatorText(item.name.c_str());
		ImGui::ColorEdit4(KCE::EditorWidgets::Property("色"), &light.color.x);
		ImGui::DragFloat3(KCE::EditorWidgets::Property("位置"), &light.position.x, 0.1f);
		ImGui::DragFloat3(KCE::EditorWidgets::Property("向き"), &light.direction.x, 0.01f, -1.0f, 1.0f);
		ImGui::DragFloat(KCE::EditorWidgets::Property("強さ"), &light.intensity, 0.1f, 0.0f,100.0f);
		ImGui::DragFloat(KCE::EditorWidgets::Property("距離"), &light.distance, 0.1f, 0.0f,1000.0f);
		DragCosAngleAsDegrees("角度 (度)", light.cosAngle);
		ImGui::DragFloat(KCE::EditorWidgets::Property("減衰"), &light.decay, 0.1f, 0.0f,10.0f);
		DragCosAngleAsDegrees("減衰の開始角 (度)", light.cosFalloffStart);
		ImGui::Checkbox(KCE::EditorWidgets::Property("影を出す"), &it->second.shadowEnabled);
		break;
	}

	default:
		break;
	}
#else
	(void)item;
#endif
}

#pragma region Accessor

// ポイントライトのセッター
void LightManager::SetPointLightColor(const std::string& name, const Vector4& color)
{
	if (pointLights_.find(name) != pointLights_.end()) {
		pointLights_.at(name).gpuData.color = color;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
	}
}

void LightManager::SetPointLightPosition(const std::string& name, const Vector3& position)
{
	if (pointLights_.find(name) != pointLights_.end()) {
		pointLights_.at(name).gpuData.position = position;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
	}
}

void LightManager::SetPointLightIntensity(const std::string& name, float intensity)
{
	if (pointLights_.find(name) != pointLights_.end()) {
		pointLights_.at(name).gpuData.intensity = intensity;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
	}
}

void LightManager::SetPointLightRadius(const std::string& name, float radius)
{
	if (pointLights_.find(name) != pointLights_.end()) {
		pointLights_.at(name).gpuData.radius = radius;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
	}
}

void LightManager::SetPointLightDecay(const std::string& name, float decay)
{
	if (pointLights_.find(name) != pointLights_.end()) {
		pointLights_.at(name).gpuData.decay = decay;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
	}
}

// スポットライトのセッター
void LightManager::SetSpotLightColor(const std::string& name, const Vector4& color)
{
	if (spotLights_.find(name) != spotLights_.end()) {
		spotLights_.at(name).gpuData.color = color;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
	}
}

void LightManager::SetSpotLightPosition(const std::string& name, const Vector3& position)
{
	if (spotLights_.find(name) != spotLights_.end()) {
		spotLights_.at(name).gpuData.position = position;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
	}
}

void LightManager::SetSpotLightIntensity(const std::string& name, float intensity)
{
	if (spotLights_.find(name) != spotLights_.end()) {
		spotLights_.at(name).gpuData.intensity = intensity;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
	}
}

void LightManager::SetSpotLightDirection(const std::string& name, const Vector3& direction)
{
	if (spotLights_.find(name) != spotLights_.end()) {
		spotLights_.at(name).gpuData.direction = direction;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
	}
}

void LightManager::SetSpotLightDistance(const std::string& name, float distance)
{
	if (spotLights_.find(name) != spotLights_.end()) {
		spotLights_.at(name).gpuData.distance = distance;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
	}
}

void LightManager::SetSpotLightDecay(const std::string& name, float decay)
{
	if (spotLights_.find(name) != spotLights_.end()) {
		spotLights_.at(name).gpuData.decay = decay;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
	}
}

void LightManager::SetSpotLightCosAngle(const std::string& name, float cosAngle)
{
	if (spotLights_.find(name) != spotLights_.end()) {
		spotLights_.at(name).gpuData.cosAngle = cosAngle;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
	}
}

void LightManager::SetSpotLightCosFalloffStart(const std::string& name, float cosFalloffStart)
{
	if (spotLights_.find(name) != spotLights_.end()) {
		spotLights_.at(name).gpuData.cosFalloffStart = cosFalloffStart;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
	}
}

// ライト数のゲッター
uint32_t LightManager::GetPointLightCount() const
{
	return lightCount_.pointLightCount;
}

uint32_t LightManager::GetSpotLightCount() const
{
	return lightCount_.spotLightCount;
}

// ライトのゲッター
const GPUPointLight& LightManager::GetPointLight(const std::string& name) const
{
	if (pointLights_.find(name) != pointLights_.end()) {
		return pointLights_.at(name).gpuData;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
		return pointLights_.begin()->second.gpuData;
	}
}

const GPUSpotLight& LightManager::GetSpotLight(const std::string& name) const
{
	if (spotLights_.find(name) != spotLights_.end()) {
		return spotLights_.at(name).gpuData;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
		return spotLights_.begin()->second.gpuData;
	}
}

// ポイントライトのプロパティゲッター
const Vector4& LightManager::GetPointLightColor(const std::string& name) const
{
	if (pointLights_.find(name) != pointLights_.end()) {
		return pointLights_.at(name).gpuData.color;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
		return pointLights_.begin()->second.gpuData.color;
	}
}

const Vector3& LightManager::GetPointLightPosition(const std::string& name) const
{
	if (pointLights_.find(name) != pointLights_.end()) {
		return pointLights_.at(name).gpuData.position;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
		return pointLights_.begin()->second.gpuData.position;
	}
}

float LightManager::GetPointLightIntensity(const std::string& name) const
{
	if (pointLights_.find(name) != pointLights_.end()) {
		return pointLights_.at(name).gpuData.intensity;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
		return pointLights_.begin()->second.gpuData.intensity;
	}
}

float LightManager::GetPointLightRadius(const std::string& name) const
{
	if (pointLights_.find(name) != pointLights_.end()) {
		return pointLights_.at(name).gpuData.radius;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
		return pointLights_.begin()->second.gpuData.radius;
	}
}

float LightManager::GetPointLightDecay(const std::string& name) const
{
	if (pointLights_.find(name) != pointLights_.end()) {
		return pointLights_.at(name).gpuData.decay;
	} else {
		Logger::Log("ポイントライトが見つかりません: " + name);
		return pointLights_.begin()->second.gpuData.decay;
	}
}

// スポットライトのプロパティゲッター
const Vector4& LightManager::GetSpotLightColor(const std::string& name) const
{
	if (spotLights_.find(name) != spotLights_.end()) {
		return spotLights_.at(name).gpuData.color;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
		return spotLights_.begin()->second.gpuData.color;
	}
}

const Vector3& LightManager::GetSpotLightPosition(const std::string& name) const
{
	if (spotLights_.find(name) != spotLights_.end()) {
		return spotLights_.at(name).gpuData.position;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
		return spotLights_.begin()->second.gpuData.position;
	}
}

float LightManager::GetSpotLightIntensity(const std::string& name) const
{
	if (spotLights_.find(name) != spotLights_.end()) {
		return spotLights_.at(name).gpuData.intensity;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
		return spotLights_.begin()->second.gpuData.intensity;
	}
}

const Vector3& LightManager::GetSpotLightDirection(const std::string& name) const
{
	if (spotLights_.find(name) != spotLights_.end()) {
		return spotLights_.at(name).gpuData.direction;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
		return spotLights_.begin()->second.gpuData.direction;
	}
}

float LightManager::GetSpotLightDistance(const std::string& name) const
{
	if (spotLights_.find(name) != spotLights_.end()) {
		return spotLights_.at(name).gpuData.distance;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
		return spotLights_.begin()->second.gpuData.distance;
	}
}

float LightManager::GetSpotLightDecay(const std::string& name) const
{
	if (spotLights_.find(name) != spotLights_.end()) {
		return spotLights_.at(name).gpuData.decay;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
		return spotLights_.begin()->second.gpuData.decay;
	}
}

float LightManager::GetSpotLightCosAngle(const std::string& name) const
{
	if (spotLights_.find(name) != spotLights_.end()) {
		return spotLights_.at(name).gpuData.cosAngle;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
		return spotLights_.begin()->second.gpuData.cosAngle;
	}
}

float LightManager::GetSpotLightCosFalloffStart(const std::string& name) const
{
	if (spotLights_.find(name) != spotLights_.end()) {
		return spotLights_.at(name).gpuData.cosFalloffStart;
	} else {
		Logger::Log("スポットライトが見つかりません: " + name);
		return spotLights_.begin()->second.gpuData.cosFalloffStart;
	}
}

#pragma endregion

#pragma region DirectionalLight

void LightManager::SetDirectionalLight(const DirectionalLight& light) {
	directionalLight_ = light;
	// GPUへのデータも更新
	if (directionalLightData_) {
		*directionalLightData_ = light;
	}
}

void LightManager::UpdateDirectionalLightShadowMatrix(const Vector3& targetCenter, float shadowMapSize, float nearPlane, float farPlane) {
	// ライトの疑似位置を計算（ターゲットからライトの反対方向に離れた位置）
	Vector3 lightDir = Vector3::Normalize(directionalLight_.direction);
	float lightDistance = farPlane * 0.5f;
	Vector3 lightPos = targetCenter - lightDir * lightDistance;

	// ビュー行列の計算
	// アップベクトルをライト方向に応じて調整（ロバスト計算）
	Vector3 right = Vector3::Cross(lightDir, Vector3{ 0.0f, 1.0f, 0.0f });
	if (right.Length() < 0.001f) {
		right = Vector3::Cross(lightDir, Vector3{ 1.0f, 0.0f, 0.0f });
	}
	right = Vector3::Normalize(right);
	Vector3 upVector = Vector3::Cross(right, lightDir);
	directionalLightView_ = MakeLookAtMatrix(lightPos, targetCenter, upVector);

	// 正射影行列の計算
	directionalLightProjection_ = MakeOrthographicProjectionMatrix(shadowMapSize, shadowMapSize, nearPlane, farPlane);

	// ビュー・プロジェクション行列の合成
	directionalLightViewProjection_ = directionalLightView_ * directionalLightProjection_;

	// GPUデータを更新（シャドウ有効）
	if (shadowData_) {
		shadowData_->lightViewProjection = directionalLightViewProjection_;
		shadowData_->enableShadow = 1;
	}
}

D3D12_GPU_VIRTUAL_ADDRESS LightManager::GetDirectionalLightGPUAddress() const {
	if (directionalLightResource_) {
		return directionalLightResource_->GetGPUVirtualAddress();
	}
	return 0;
}

D3D12_GPU_VIRTUAL_ADDRESS LightManager::GetShadowMatrixGPUAddress() const {
	if (shadowMatrixResource_) {
		return shadowMatrixResource_->GetGPUVirtualAddress();
	}
	return 0;
}

void LightManager::UpdateCascadeShadowMatrices(Camera* camera, float nearPlane, float farPlane) {
	if (!camera) return;

	// シャドウマップ解像度（テクセルスナップ計算用）
	const float shadowMapSize = static_cast<float>(ShadowMapConfig::kCascadeResolution);
	
	// カスケード分割距離を計算（対数/線形ハイブリッド - PSSM方式）
	const float lambda = 0.5f; // Splitを調整（0.75 -> 0.5）して近距離のカバー率を上げる
	constexpr uint32_t cascadeCount = 4;
	
	for (uint32_t i = 0; i < cascadeCount; ++i) {
		float p = static_cast<float>(i + 1) / static_cast<float>(cascadeCount);
		float logSplit = nearPlane * std::pow(farPlane / nearPlane, p);
		float linearSplit = nearPlane + (farPlane - nearPlane) * p;
		cascadeSplits_[i] = lambda * logSplit + (1.0f - lambda) * linearSplit;
	}

	Vector3 lightDir = Vector3::Normalize(directionalLight_.direction);
	
	// アップベクトルをライト方向に応じて調整
	// ロバストなアップベクトル計算: ライト方向と平行でない任意のベクトルを選び、直交基底を作る
	Vector3 right = Vector3::Cross(lightDir, Vector3{ 0.0f, 1.0f, 0.0f });
	// もし平行で外積がゼロに近い場合、別の軸を選ぶ
	if (right.Length() < 0.001f) {
		right = Vector3::Cross(lightDir, Vector3{ 1.0f, 0.0f, 0.0f });
	}
	right = Vector3::Normalize(right);
	Vector3 upVector = Vector3::Cross(right, lightDir);
	
	// カメラのビュー行列と逆行列を取得
	Matrix4x4 cameraView = camera->GetViewMatrix();
	Matrix4x4 cameraViewInverse = Inverse(cameraView);
	
	// カメラのプロジェクション情報（動的に取得）
	float fov = camera->GetFovY();
	float aspect = camera->GetAspectRatio();
	
	float prevSplit = nearPlane;
	
	for (uint32_t cascade = 0; cascade < cascadeCount; ++cascade) {
		float splitNear = prevSplit;
		float splitFar = cascadeSplits_[cascade];
		prevSplit = splitFar;
		
		// 視錐台のコーナーを計算（ビュー空間）
		float tanHalfFov = std::tan(fov * 0.5f);
		float nearHeight = splitNear * tanHalfFov;
		float nearWidth = nearHeight * aspect;
		float farHeight = splitFar * tanHalfFov;
		float farWidth = farHeight * aspect;
		
		Vector3 frustumCorners[8] = {
			// Near plane corners
			{ -nearWidth, -nearHeight, splitNear },
			{  nearWidth, -nearHeight, splitNear },
			{  nearWidth,  nearHeight, splitNear },
			{ -nearWidth,  nearHeight, splitNear },
			// Far plane corners
			{ -farWidth, -farHeight, splitFar },
			{  farWidth, -farHeight, splitFar },
			{  farWidth,  farHeight, splitFar },
			{ -farWidth,  farHeight, splitFar }
		};
		
		// ワールド空間に変換
		Vector3 frustumCenter = { 0.0f, 0.0f, 0.0f };
		for (int i = 0; i < 8; ++i) {
			Vector3 p = frustumCorners[i];
			float x = p.x * cameraViewInverse.m[0][0] + p.y * cameraViewInverse.m[1][0] + p.z * cameraViewInverse.m[2][0] + cameraViewInverse.m[3][0];
			float y = p.x * cameraViewInverse.m[0][1] + p.y * cameraViewInverse.m[1][1] + p.z * cameraViewInverse.m[2][1] + cameraViewInverse.m[3][1];
			float z = p.x * cameraViewInverse.m[0][2] + p.y * cameraViewInverse.m[1][2] + p.z * cameraViewInverse.m[2][2] + cameraViewInverse.m[3][2];
			frustumCorners[i] = { x, y, z };
			frustumCenter = frustumCenter + frustumCorners[i];
		}
		frustumCenter = frustumCenter * (1.0f / 8.0f);
		
		// バウンディングスフィアの半径を計算
		float radius = 0.0f;
		for (int i = 0; i < 8; ++i) {
			Vector3 diff = frustumCorners[i] - frustumCenter;
			float distance = diff.Length();
			radius = (std::max)(radius, distance);
		}
		
		// 【商用エンジン品質】テクセルサイズにスナップして安定化
		float texelSize = (radius * 2.0f) / shadowMapSize;
		radius = std::ceil(radius / texelSize) * texelSize;
		
		// ライト位置をシーン後方に配置（十分な深度範囲を確保）
		// 近距離カスケード（radiusが小さい）でも、遠くのオブジェクトからの影（Caster）が切れないように
		// 最低でも一定の距離（例：200.0f）を確保する
		float lightDistance = (std::max)(radius * 4.0f, 200.0f);
		Vector3 lightPos = frustumCenter - lightDir * lightDistance;
		
		// 【商用エンジン品質】ライト位置をテクセルにスナップ（シマー防止）
		// ライトビュー行列を一時的に作成してスナップ計算
		Matrix4x4 tempLightView = MakeLookAtMatrix(lightPos, frustumCenter, upVector);
		
		// ライト空間でのセンター位置
		float centerX = frustumCenter.x * tempLightView.m[0][0] + frustumCenter.y * tempLightView.m[1][0] + frustumCenter.z * tempLightView.m[2][0] + tempLightView.m[3][0];
		float centerY = frustumCenter.x * tempLightView.m[0][1] + frustumCenter.y * tempLightView.m[1][1] + frustumCenter.z * tempLightView.m[2][1] + tempLightView.m[3][1];
		
		// テクセル単位にスナップ
		float snappedX = std::floor(centerX / texelSize) * texelSize;
		float snappedY = std::floor(centerY / texelSize) * texelSize;
		
		// スナップ後のオフセットを適用
		float offsetX = snappedX - centerX;
		float offsetY = snappedY - centerY;
		
		// スナップされた位置でライトビュー行列を再計算
		Matrix4x4 lightView = tempLightView;
		lightView.m[3][0] += offsetX;
		lightView.m[3][1] += offsetY;
		
		// 正射影行列を計算（安定したサイズ）
		float orthoSize = radius * 2.0f;
		Matrix4x4 lightProj = MakeOrthographicProjectionMatrix(orthoSize, orthoSize, 0.1f, lightDistance * 2.0f);
		
		cascadeViewProjections_[cascade] = lightView * lightProj;
	}
	
	// GPUデータを更新
	if (!cascadeShadowResource_) {
		// 初回のみリソース作成
		cascadeShadowResource_ = dxCommon_->CreateBufferResource(sizeof(CascadeShadowDataForGPU));
		cascadeShadowResource_->Map(0, nullptr, reinterpret_cast<void**>(&cascadeShadowData_));
		
		// 各カスケード用の個別リソースも作成（256バイトアライメント用）
		for (uint32_t i = 0; i < cascadeCount; ++i) {
			cascadeLightVPResources_[i] = dxCommon_->CreateBufferResource(sizeof(Matrix4x4));
			cascadeLightVPResources_[i]->Map(0, nullptr, reinterpret_cast<void**>(&cascadeLightVPData_[i]));
		}
	}
	
	if (cascadeShadowData_) {
		for (uint32_t i = 0; i < cascadeCount; ++i) {
			cascadeShadowData_->lightViewProjections[i] = cascadeViewProjections_[i];
			cascadeShadowData_->cascadeSplits[i] = cascadeSplits_[i];
			
			// 個別バッファにもコピー
			if (cascadeLightVPData_[i]) {
				*cascadeLightVPData_[i] = cascadeViewProjections_[i];
			}
		}
		cascadeShadowData_->enableShadow = directionalShadowEnabled_ ? 1 : 0;
	}
}


const Matrix4x4& LightManager::GetCascadeViewProjection(uint32_t cascadeIndex) const {
	if (cascadeIndex >= 4) {
		static Matrix4x4 identity = MakeIdentity4x4();
		return identity;
	}
	return cascadeViewProjections_[cascadeIndex];
}

D3D12_GPU_VIRTUAL_ADDRESS LightManager::GetCascadeShadowDataGPUAddress() const {
	if (cascadeShadowResource_) {
		return cascadeShadowResource_->GetGPUVirtualAddress();
	}
	return 0;
}

D3D12_GPU_VIRTUAL_ADDRESS LightManager::GetCascadeLightViewProjectionGPUAddress(uint32_t cascadeIndex) const {
	if (cascadeIndex < 4 && cascadeLightVPResources_[cascadeIndex]) {
		// 個別リソースのアドレスを返す（256バイトアライメント済み）
		return cascadeLightVPResources_[cascadeIndex]->GetGPUVirtualAddress();
	}
	return 0;
}

void LightManager::CreateDirectionalLightBuffer() {
	/*--------------[ ディレクショナルライトリソースを作成 ]-----------------*/
	directionalLightResource_ = dxCommon_->CreateBufferResource(sizeof(DirectionalLight));

	/*--------------[ データを書き込むためのアドレスを取得 ]-----------------*/
	directionalLightResource_->Map(0, nullptr, reinterpret_cast<void**>(&directionalLightData_));

	// デフォルト値を設定
	directionalLightData_->color = { 1.0f, 1.0f, 1.0f, 1.0f };
	directionalLightData_->direction = Vector3::Normalize({ 0.0f, -1.0f, 1.0f });
	directionalLightData_->intensity = 1.0f;
	directionalLightData_->ambient = { 1.0f, 1.0f, 1.0f, 1.0f };

	// CPU側のデータも同期
	directionalLight_ = *directionalLightData_;

	/*--------------[ シャドウ行列リソースを作成 ]-----------------*/
	shadowMatrixResource_ = dxCommon_->CreateBufferResource(sizeof(ShadowDataForGPU));

	/*--------------[ データを書き込むためのアドレスを取得 ]-----------------*/
	shadowMatrixResource_->Map(0, nullptr, reinterpret_cast<void**>(&shadowData_));

	// 初期化（シャドウ無効）
	shadowData_->lightViewProjection = MakeIdentity4x4();
	shadowData_->enableShadow = 0;
	shadowData_->padding[0] = 0.0f;
	shadowData_->padding[1] = 0.0f;
	shadowData_->padding[2] = 0.0f;
}

#pragma endregion

#pragma region SpotLight Shadow

void LightManager::UpdateSpotLightShadowMatrix(const std::string& name, float nearPlane, float farPlane) {
	auto it = spotLights_.find(name);
	if (it == spotLights_.end()) {
		Logger::Log("スポットライトが見つかりません: " + name);
		return;
	}

	auto& light = it->second;
	const auto& gpuData = light.gpuData;

	// ライトの位置とターゲット
	Vector3 lightPos = gpuData.position;
	Vector3 lightDir = Vector3::Normalize(gpuData.direction);
	Vector3 target = lightPos + lightDir;

	// ロバストなアップベクトル計算: ライト方向と平行でないベクトルを選び、直交基底を作る
	Vector3 right = Vector3::Cross(lightDir, Vector3{ 0.0f, 1.0f, 0.0f });
	// もし平行で外積がゼロに近い場合（真下/真上を向いている時）、別の軸を選ぶ
	if (right.Length() < 0.001f) {
		right = Vector3::Cross(lightDir, Vector3{ 1.0f, 0.0f, 0.0f });
	}
	right = Vector3::Normalize(right);
	Vector3 upVector = Vector3::Cross(right, lightDir);

	// ビュー行列の計算
	light.viewMatrix = MakeLookAtMatrix(lightPos, target, upVector);

	// スポットライトの角度からFOVを計算（cosAngleから角度を逆算して2倍）
	float halfAngle = std::acos(gpuData.cosAngle);
	float fov = halfAngle * 2.0f;

	// プロジェクション行列（透視投影）
	light.projectionMatrix = MakePerspectiveFovMatrix(fov, 1.0f, nearPlane, farPlane);

	// ビュープロジェクション行列
	light.viewProjectionMatrix = light.viewMatrix * light.projectionMatrix;
	light.shadowEnabled = true;

	// GPUデータにもシャドウ情報をコピー
	light.gpuData.shadowViewProj = light.viewProjectionMatrix;
	light.gpuData.shadowEnabled = 1;

	// GPUバッファにコピー
	auto indexIt = spotLightVPIndices_.find(name);
	if (indexIt == spotLightVPIndices_.end()) {
		// 新しいインデックスを割り当て
		uint32_t newIndex = FindFreeShadowIndex(spotLightVPIndices_, kMaxSpotLightShadows);
		if (newIndex < kMaxSpotLightShadows) {
			spotLightVPIndices_[name] = newIndex;
			if (spotLightVPData_[newIndex]) {
				*spotLightVPData_[newIndex] = light.viewProjectionMatrix;
			}
		}
	} else {
		uint32_t index = indexIt->second;
		if (index < kMaxSpotLightShadows && spotLightVPData_[index]) {
			*spotLightVPData_[index] = light.viewProjectionMatrix;
		}
	}
}

const Matrix4x4& LightManager::GetSpotLightShadowMatrix(const std::string& name) const {
	static Matrix4x4 identity = MakeIdentity4x4();
	auto it = spotLights_.find(name);
	if (it == spotLights_.end()) {
		Logger::Log("スポットライトが見つかりません: " + name);
		return identity;
	}
	return it->second.viewProjectionMatrix;
}

void LightManager::SetSpotLightShadowEnabled(const std::string& name, bool enabled) {
	auto it = spotLights_.find(name);
	if (it != spotLights_.end()) {
		it->second.shadowEnabled = enabled;
	}
}

bool LightManager::IsSpotLightShadowEnabled(const std::string& name) const {
	auto it = spotLights_.find(name);
	if (it != spotLights_.end()) {
		return it->second.shadowEnabled;
	}
	return false;
}

#pragma endregion

#pragma region PointLight Shadow

void LightManager::UpdatePointLightShadowMatrix(const std::string& name, float nearPlane, float farPlane) {
	auto it = pointLights_.find(name);
	if (it == pointLights_.end()) {
		Logger::Log("ポイントライトが見つかりません: " + name);
		return;
	}

	auto& light = it->second;
	const Vector3& pos = light.gpuData.position;

	// キューブマップ用の6方向のビュー行列
	// +X, -X, +Y, -Y, +Z, -Z
	Vector3 targets[6] = {
		pos + Vector3{ 1.0f, 0.0f, 0.0f },   // +X
		pos + Vector3{ -1.0f, 0.0f, 0.0f },  // -X
		pos + Vector3{ 0.0f, 1.0f, 0.0f },   // +Y
		pos + Vector3{ 0.0f, -1.0f, 0.0f },  // -Y
		pos + Vector3{ 0.0f, 0.0f, 1.0f },   // +Z
		pos + Vector3{ 0.0f, 0.0f, -1.0f }   // -Z
	};

	Vector3 ups[6] = {
		Vector3{ 0.0f, 1.0f, 0.0f },   // +X
		Vector3{ 0.0f, 1.0f, 0.0f },   // -X
		Vector3{ 0.0f, 0.0f, -1.0f },  // +Y
		Vector3{ 0.0f, 0.0f, 1.0f },   // -Y
		Vector3{ 0.0f, 1.0f, 0.0f },   // +Z
		Vector3{ 0.0f, 1.0f, 0.0f }    // -Z
	};

	// 90度FOVのプロジェクション行列（キューブマップ用）
	constexpr float cubeFov = 3.14159265f / 2.0f; // 90度
	light.projectionMatrix = MakePerspectiveFovMatrix(cubeFov, 1.0f, nearPlane, farPlane);

	// 各面のビュー・プロジェクション行列を計算
	for (int i = 0; i < 6; ++i) {
		light.viewMatrices[i] = MakeLookAtMatrix(pos, targets[i], ups[i]);
		light.viewProjectionMatrices[i] = light.viewMatrices[i] * light.projectionMatrix;
	}

	light.shadowEnabled = true;

	// GPUバッファにコピー
	auto indexIt = pointLightVPIndices_.find(name);
	if (indexIt == pointLightVPIndices_.end()) {
		// 新しいインデックスを割り当て
		uint32_t newIndex = FindFreeShadowIndex(pointLightVPIndices_, kMaxPointLightShadows);
		if (newIndex < kMaxPointLightShadows) {
			pointLightVPIndices_[name] = newIndex;
			for (uint32_t face = 0; face < 6; ++face) {
				if (pointLightVPData_[newIndex][face]) {
					*pointLightVPData_[newIndex][face] = light.viewProjectionMatrices[face];
				}
			}
		}
	} else {
		uint32_t index = indexIt->second;
		if (index < kMaxPointLightShadows) {
			for (uint32_t face = 0; face < 6; ++face) {
				if (pointLightVPData_[index][face]) {
					*pointLightVPData_[index][face] = light.viewProjectionMatrices[face];
				}
			}
		}
	}
}

const Matrix4x4& LightManager::GetPointLightShadowMatrix(const std::string& name, uint32_t faceIndex) const {
	static Matrix4x4 identity = MakeIdentity4x4();
	if (faceIndex >= 6) {
		return identity;
	}
	auto it = pointLights_.find(name);
	if (it == pointLights_.end()) {
		Logger::Log("ポイントライトが見つかりません: " + name);
		return identity;
	}
	return it->second.viewProjectionMatrices[faceIndex];
}

void LightManager::SetPointLightShadowEnabled(const std::string& name, bool enabled) {
	auto it = pointLights_.find(name);
	if (it != pointLights_.end()) {
		it->second.shadowEnabled = enabled;
	}
}

bool LightManager::IsPointLightShadowEnabled(const std::string& name) const {
	auto it = pointLights_.find(name);
	if (it != pointLights_.end()) {
		return it->second.shadowEnabled;
	}
	return false;
}

D3D12_GPU_VIRTUAL_ADDRESS LightManager::GetSpotLightShadowMatrixGPUAddress(const std::string& name) const {
	auto indexIt = spotLightVPIndices_.find(name);
	if (indexIt == spotLightVPIndices_.end()) {
		return 0;
	}
	uint32_t index = indexIt->second;
	if (index >= kMaxSpotLightShadows || !spotLightVPResources_[index]) {
		return 0;
	}
	return spotLightVPResources_[index]->GetGPUVirtualAddress();
}

D3D12_GPU_VIRTUAL_ADDRESS LightManager::GetPointLightShadowMatrixGPUAddress(const std::string& name, uint32_t faceIndex) const {
	if (faceIndex >= 6) {
		return 0;
	}
	auto indexIt = pointLightVPIndices_.find(name);
	if (indexIt == pointLightVPIndices_.end()) {
		return 0;
	}
	uint32_t index = indexIt->second;
	if (index >= kMaxPointLightShadows || !pointLightVPResources_[index][faceIndex]) {
		return 0;
	}
	return pointLightVPResources_[index][faceIndex]->GetGPUVirtualAddress();
}

#pragma endregion
} // namespace KCE
