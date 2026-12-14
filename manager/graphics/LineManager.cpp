#include "LineManager.h"
#include "manager/editor/EditorWidgets.h"


// math
#include <numbers>
#include "math/VectorColorCodes.h"
#include "math/MathUtils.h"
// system
#include "manager/scene/CameraManager.h"
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "manager/editor/DebugUIManager.h"
#endif
#include "manager/editor/SettingsJson.h"
#include "manager/editor/SettingsStore.h"

namespace KCE
{
// 球描画のセグメント数（緯度方向）
constexpr int kSphereSegments = 8;
// 球描画のリング数（経度方向）
constexpr int kSphereRings = 8;
// キューブの頂点数
constexpr int kCubeVertices = 8;
// キューブの辺数
constexpr int kCubeEdges = 12;
// 矢印の矢じり部分のスケール（全体長に対する比率）
constexpr float kArrowHeadScale = 0.1f;
// 矢印の矢じり部分の角度
constexpr float kArrowWingAngle = 0.4f;
// 方向ベクトルの最小長さ（ゼロ除算防止）
constexpr float kMinDirectionLength = 0.0001f;

// シングルトンインスタンスの実体
std::unique_ptr<LineManager> LineManager::instance_ = nullptr;

LineManager* LineManager::GetInstance()
{
	// インスタンスが存在しない場合は生成
	if (instance_ == nullptr)
	{
		instance_ = std::make_unique<LineManager>();
	}
	return instance_.get();
}

void LineManager::Initialize(DirectXCommon* dxCommon, CameraManager* cameraManager)
{
	// 引数をメンバ変数に記録
	dxCommon_ = dxCommon;
	cameraManager_ = cameraManager;

	// LineCommonの初期化
	lineCommon_ = std::make_unique<LineCommon>();
	lineCommon_->Initialize(dxCommon_);

	// Lineの初期化
	line_ = std::make_unique<Line>();
	line_->Initialize(lineCommon_.get());

	// 設定ページと保存はグローバルの1つだけが持つ。プレビュー用などの別インスタンスはここまで
	if (this != instance_.get())
	{
		return;
	}

#ifdef USE_IMGUI
	DebugUIManager::GetInstance()->RegisterSettingsPage(this, "シーン", "グリッド", [this]()
	{
		ImGui::Checkbox(KCE::EditorWidgets::Property("地面のグリッドを出す"), &gridSettings_.enabled);
		ImGui::DragFloat(KCE::EditorWidgets::Property("大きさ"), &gridSettings_.size, 1.0f, 1.0f, 500.0f, "%.0f");
		ImGui::DragFloat(KCE::EditorWidgets::Property("間隔"), &gridSettings_.spacing, 0.1f, 0.1f, 50.0f, "%.1f");
		ImGui::ColorEdit4(KCE::EditorWidgets::Property("色"), &gridSettings_.color.x);
	});
#endif
	// 保存したグリッドの設定を戻す。ImGui の有無に関わらず登録する（Release でも読み込む）
	SettingsStore::GetInstance()->RegisterItem(this, "grid",
		[this]()
		{
			return nlohmann::json{ { "enabled", gridSettings_.enabled }, { "size", gridSettings_.size },
				{ "spacing", gridSettings_.spacing }, { "color", SettingsJson::ToJson(gridSettings_.color) } };
		},
		[this](const nlohmann::json& json)
		{
			SettingsJson::Read(json, "enabled", gridSettings_.enabled);
			SettingsJson::Read(json, "size", gridSettings_.size);
			SettingsJson::Read(json, "spacing", gridSettings_.spacing);
			SettingsJson::Read(json, "color", gridSettings_.color);
		});
}

void LineManager::Clear() {
	// 登録されたラインをクリア
    line_->Clear();
}

void LineManager::Finalize()
{
#ifdef USE_IMGUI
	if (DebugUIManager::HasInstance())
	{
		DebugUIManager::GetInstance()->Unregister(this);
	}
#endif
	// リソースを解放。グローバル以外は自分の持ち物だけ放す（持ち主が unique_ptr で消す）
	if (this != instance_.get())
	{
		line_.reset();
		lineCommon_.reset();
		return;
	}
	instance_.reset();
}

void LineManager::DrawConfiguredGrid()
{
	if (!gridSettings_.enabled || gridSettings_.size <= 0.0f || gridSettings_.spacing <= 0.0f)
	{
		return;
	}
	DrawGrid(gridSettings_.size, gridSettings_.spacing, gridSettings_.color);
}

void LineManager::RenderLines() {
	// 本編で描いた後は空になっている。行列のバッファは1本しかないので、
	// サブビュー（モニター・反射）で空のまま更新すると、GPU が本編を描く前に
	// そのビューのカメラで上書きされ、ラインが画面に貼り付いて見える
	if (line_->IsEmpty())
	{
		return;
	}
	// ビューごとに頂点と行列を別の場所へ書いて描く。置き場が足りなければ従来の1本のバッファで描く
	if (line_->DrawWithAllocator(cameraManager_->GetActiveCamera(), frameConstantAllocator_))
	{
		Clear();
		return;
	}
	// 頂点データ、行列データの更新
    line_->Update(cameraManager_->GetActiveCamera());
	// 描画
    line_->Draw();
	// 描画後にクリア
	Clear();
}

void LineManager::DrawCube(const Vector3& center, float size, const Vector4& color) {
	// サイズの半分を計算
    float halfSize = size / 2.0f;

    // キューブの8つの頂点を計算
    Vector3 vertices[kCubeVertices] = {
        {center.x - halfSize, center.y - halfSize, center.z - halfSize},
        {center.x + halfSize, center.y - halfSize, center.z - halfSize},
        {center.x + halfSize, center.y + halfSize, center.z - halfSize},
        {center.x - halfSize, center.y + halfSize, center.z - halfSize},
        {center.x - halfSize, center.y - halfSize, center.z + halfSize},
        {center.x + halfSize, center.y - halfSize, center.z + halfSize},
        {center.x + halfSize, center.y + halfSize, center.z + halfSize},
        {center.x - halfSize, center.y + halfSize, center.z + halfSize}
    };

    // キューブの12本の辺を追加（前面）
    line_->AddLine(vertices[0], vertices[1], color);
    line_->AddLine(vertices[1], vertices[2], color);
    line_->AddLine(vertices[2], vertices[3], color);
    line_->AddLine(vertices[3], vertices[0], color);

    // 背面
    line_->AddLine(vertices[4], vertices[5], color);
    line_->AddLine(vertices[5], vertices[6], color);
    line_->AddLine(vertices[6], vertices[7], color);
    line_->AddLine(vertices[7], vertices[4], color);

    // 接続辺
    line_->AddLine(vertices[0], vertices[4], color);
    line_->AddLine(vertices[1], vertices[5], color);
    line_->AddLine(vertices[2], vertices[6], color);
    line_->AddLine(vertices[3], vertices[7], color);
}

void LineManager::DrawSphere(const Vector3& center, float radius, const Vector4& color)
{
    // 緯度方向のラインを描画
    for (int i = 0; i <= kSphereRings; ++i) {
        float theta1 = i * std::numbers::pi_v<float> / kSphereRings;
        float theta2 = (i + 1) * std::numbers::pi_v<float> / kSphereRings;

        for (int j = 0; j <= kSphereSegments; ++j) {
            float phi = j * 2 * std::numbers::pi_v<float> / kSphereSegments;

            // 現在の緯度での点
            Vector3 p1 = {
                center.x + radius * sinf(theta1) * cosf(phi),
                center.y + radius * cosf(theta1),
                center.z + radius * sinf(theta1) * sinf(phi)
            };

            // 次の緯度での点
            Vector3 p2 = {
                center.x + radius * sinf(theta2) * cosf(phi),
                center.y + radius * cosf(theta2),
                center.z + radius * sinf(theta2) * sinf(phi)
            };

            line_->AddLine(p1, p2, color);
        }
    }

    // 経度方向のラインを描画
    for (int i = 0; i <= kSphereSegments; ++i) {
        float phi1 = i * 2 * std::numbers::pi_v<float> / kSphereSegments;
        float phi2 = (i + 1) * 2 * std::numbers::pi_v<float> / kSphereSegments;

        for (int j = 0; j <= kSphereRings; ++j) {
            float theta = j * std::numbers::pi_v<float> / kSphereRings;

            // 現在の経度での点
            Vector3 p1 = {
                center.x + radius * sinf(theta) * cosf(phi1),
                center.y + radius * cosf(theta),
                center.z + radius * sinf(theta) * sinf(phi1)
            };

            // 次の経度での点
            Vector3 p2 = {
                center.x + radius * sinf(theta) * cosf(phi2),
                center.y + radius * cosf(theta),
                center.z + radius * sinf(theta) * sinf(phi2)
            };

            line_->AddLine(p1, p2, color);
        }
    }
}

void LineManager::DrawGrid(float gridSize, float gridSpacing, const Vector4& color)
{
    // グリッドの範囲を計算
    float halfSize = gridSize / 2.0f;

    // X軸方向の線を描画
    for (float z = -halfSize; z <= halfSize; z += gridSpacing) {
        Vector3 start = { -halfSize, 0.0f, z };
        Vector3 end = { halfSize, 0.0f, z };
        DrawLine(start, end, color);
    }

    // Z軸方向の線を描画
    for (float x = -halfSize; x <= halfSize; x += gridSpacing) {
        Vector3 start = { x, 0.0f, -halfSize };
        Vector3 end = { x, 0.0f, halfSize };
        DrawLine(start, end, color);
    }
}

void LineManager::DrawArrow(const Vector3& start, const Vector3& direction, float length, const Vector4& color)
{
    // 方向ベクトルを正規化して長さを掛ける
    Vector3 dir = Vector3::Normalize(direction) * length;
    Vector3 end = start + dir;

    // メインの矢印線を描画
    DrawLine(start, end, color);

    // 矢じり用の垂直ベクトルを計算
    Vector3 up = { 0, 1, 0 };
    Vector3 right = Vector3::Cross(up, dir);
    // 向きが真上または真下の場合は別のベクトルを使用
    if (Vector3::Length(right) < kMinDirectionLength) {
        right = { 1, 0, 0 };
    }
    right = Vector3::Normalize(right);
    up = Vector3::Normalize(Vector3::Cross(dir, right));

    // 矢じりの長さの下限と上限。短い矢でも見えて、長い矢で大きくなりすぎないように挟む
    constexpr float kArrowHeadMinLength = 0.15f;
    constexpr float kArrowHeadMaxLength = 1.0f;

    // 矢じりの長さを計算。dir はもう長さを持っているので、向きだけにしてから掛ける
    float headLength = length * kArrowHeadScale;
    if (headLength < kArrowHeadMinLength)
    {
        headLength = kArrowHeadMinLength;
    }
    if (headLength > kArrowHeadMaxLength)
    {
        headLength = kArrowHeadMaxLength;
    }
    const Vector3 back = Vector3::Normalize(-dir);

    // 羽は上下左右の4本。1平面だけだと、横から見たときに1本の線にしか見えない
    const Vector3 wings[] = {
        Vector3::Rotate(back, up, kArrowWingAngle),
        Vector3::Rotate(back, up, -kArrowWingAngle),
        Vector3::Rotate(back, right, kArrowWingAngle),
        Vector3::Rotate(back, right, -kArrowWingAngle),
    };
    for (const Vector3& wing : wings)
    {
        DrawLine(end, end + wing * headLength, color);
    }
}

void LineManager::DrawAxis(const Vector3& position, float scale)
{
    // X軸（赤）
    DrawLine(position, position + Vector3{ scale, 0, 0 }, VectorColorCodes::Red);
    // Y軸（緑）
    DrawLine(position, position + Vector3{ 0, scale, 0 }, VectorColorCodes::Green);
    // Z軸（青）
    DrawLine(position, position + Vector3{ 0, 0, scale }, VectorColorCodes::Blue);
}

void LineManager::DrawAABB(const AABB& aabb, const Vector4& color)
{
    // AABBの8頂点を計算
    Vector3 v[kCubeVertices] = {
        {aabb.min_.x, aabb.min_.y, aabb.min_.z},
        {aabb.max_.x, aabb.min_.y, aabb.min_.z},
        {aabb.max_.x, aabb.max_.y, aabb.min_.z},
        {aabb.min_.x, aabb.max_.y, aabb.min_.z},
        {aabb.min_.x, aabb.min_.y, aabb.max_.z},
        {aabb.max_.x, aabb.min_.y, aabb.max_.z},
        {aabb.max_.x, aabb.max_.y, aabb.max_.z},
        {aabb.min_.x, aabb.max_.y, aabb.max_.z},
    };

    // 12本のエッジを線で描画（前面）
    DrawLine(v[0], v[1], color); DrawLine(v[1], v[2], color);
    DrawLine(v[2], v[3], color); DrawLine(v[3], v[0], color);

    // 背面
    DrawLine(v[4], v[5], color); DrawLine(v[5], v[6], color);
    DrawLine(v[6], v[7], color); DrawLine(v[7], v[4], color);

    // 接続辺
    DrawLine(v[0], v[4], color); DrawLine(v[1], v[5], color);
    DrawLine(v[2], v[6], color); DrawLine(v[3], v[7], color);
}

void LineManager::DrawOBB(const OBB& obb, const Vector4& color)
{
    Vector3 halfSize = obb.size;

    // ローカル座標での8頂点
    Vector3 localPoints[kCubeVertices] = {
        {-halfSize.x, -halfSize.y, -halfSize.z},
        {+halfSize.x, -halfSize.y, -halfSize.z},
        {+halfSize.x, +halfSize.y, -halfSize.z},
        {-halfSize.x, +halfSize.y, -halfSize.z},
        {-halfSize.x, -halfSize.y, +halfSize.z},
        {+halfSize.x, -halfSize.y, +halfSize.z},
        {+halfSize.x, +halfSize.y, +halfSize.z},
        {-halfSize.x, +halfSize.y, +halfSize.z},
    };

    // 回転と移動を適用してワールド座標に変換
    Vector3 worldPoints[kCubeVertices];
    for (int i = 0; i < kCubeVertices; ++i) {
        worldPoints[i] = MathUtils::Transform(localPoints[i], obb.rotate) + obb.center;
    }

    // 12本のエッジを描画（エッジのインデックス）
    int indices[kCubeEdges][2] = {
        {0,1},{1,2},{2,3},{3,0},
        {4,5},{5,6},{6,7},{7,4},
        {0,4},{1,5},{2,6},{3,7},
    };
    for (int i = 0; i < kCubeEdges; ++i) {
        DrawLine(worldPoints[indices[i][0]], worldPoints[indices[i][1]], color);
    }
}

void LineManager::DrawLine(const Vector3& start, const Vector3& end, const Vector4& color)
{
	// ラインを追加
	line_->AddLine(start, end, color);
}
} // namespace KCE
