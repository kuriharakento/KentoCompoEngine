#pragma once
/**
 * @file SpawnShapeModules.h
 * @brief スポーン形状モジュール
 * 
 * Point, Sphere, Circle, Box, Cone, Lineなど
 * 形状ベースのパーティクル発生位置制御。
 */
#include "effects/particle/module/IModule.h"
#include "effects/particle/module/ModulePriorities.h"
#include "effects/particle/ParticleEmitter.h"
#include "effects/particle/ParticleEasing.h"
#include "math/Vector3.h"
#include "math/MathUtils.h"
#include "graphics/3d/Model.h"
#include "base/PathManager.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace KCE
{
/**
 * @brief スポーン形状タイプ
 */
enum class SpawnShapeType
{
	Point,      // 点
	Sphere,     // 球体
	Circle,     // 円（XZ平面）
	Box,        // ボックス
	Cone,       // コーン
	Line,       // ライン
	Mesh        // モデルの表面（CPUシミュレーションだけ対応）
};

/**
 * @brief スポーン位置モード
 */
enum class SpawnLocation
{
	Volume,     // 内部全体（デフォルト）
	Surface,    // 表面のみ
	Edge        // エッジのみ（Box用）
};

/**
 * @brief スポーン形状モジュール
 * パーティクルのスポーン位置と初期速度を形状に基づいて設定
 */
class SpawnShapeModule : public IModule
{
public:
	SpawnShapeModule(SpawnShapeType type = SpawnShapeType::Point)
		: shapeType_(type) {}

	void Execute(ParticleContext& context) override
	{
		for (auto& particle : *context.particles)
		{
			if (particle.age == 0.0f && particle.IsAlive())
			{
				Vector3 offset = {};
				Vector3 direction = { 0, 1, 0 };

				switch (shapeType_)
				{
				case SpawnShapeType::Point:
					offset = {};
					break;

				case SpawnShapeType::Sphere:
				{
					// 球面上のランダムな点
					float theta = MathUtils::RandomFloat(0, 2.0f * std::numbers::pi_v<float>);
					float phi = MathUtils::RandomFloat(0, std::numbers::pi_v<float>);
					float r;
					if (spawnLocation_ == SpawnLocation::Surface)
					{
						r = outerRadius_; // 表面のみ
					}
					else
					{
						r = MathUtils::RandomFloat(innerRadius_, outerRadius_);
					}
					offset.x = r * std::sin(phi) * std::cos(theta);
					offset.y = r * std::cos(phi);
					offset.z = r * std::sin(phi) * std::sin(theta);
					if (emitFromSurface_ && offset.Length() > 0.001f)
					{
						direction = offset.Normalize();
					}
					break;
				}

				case SpawnShapeType::Circle:
				{
					// XZ平面上の円（円弧対応）
					float angle = MathUtils::RandomFloat(0, arcAngle_ * (std::numbers::pi_v<float> / 180.0f));
					float r;
					if (spawnLocation_ == SpawnLocation::Surface || spawnLocation_ == SpawnLocation::Edge)
					{
						r = outerRadius_; // 縁のみ
					}
					else
					{
						r = MathUtils::RandomFloat(innerRadius_, outerRadius_);
					}
					offset.x = r * std::cos(angle);
					offset.y = 0;
					offset.z = r * std::sin(angle);
					if (emitFromSurface_)
					{
						direction = Vector3(std::cos(angle), 0, std::sin(angle));
					}
					break;
				}

				case SpawnShapeType::Box:
				{
					// boxSize_はフルサイズとして扱う
					Vector3 half = { boxSize_.x * 0.5f, boxSize_.y * 0.5f, boxSize_.z * 0.5f };
					
					if (spawnLocation_ == SpawnLocation::Edge)
					{
						// エッジ上のみ（12本のエッジからランダムに選択）
						int edge = rand() % 12;
						float t = MathUtils::RandomFloat(0.0f, 1.0f);
						// エッジの長さはフルサイズ（half * 2）
						Vector3 fullSize = { half.x * 2.0f, half.y * 2.0f, half.z * 2.0f };
						
						switch (edge)
						{
						// 底面の4エッジ
						case 0: offset = { -half.x + t * fullSize.x, -half.y, -half.z }; break;
						case 1: offset = { half.x, -half.y, -half.z + t * fullSize.z }; break;
						case 2: offset = { half.x - t * fullSize.x, -half.y, half.z }; break;
						case 3: offset = { -half.x, -half.y, half.z - t * fullSize.z }; break;
						// 上面の4エッジ
						case 4: offset = { -half.x + t * fullSize.x, half.y, -half.z }; break;
						case 5: offset = { half.x, half.y, -half.z + t * fullSize.z }; break;
						case 6: offset = { half.x - t * fullSize.x, half.y, half.z }; break;
						case 7: offset = { -half.x, half.y, half.z - t * fullSize.z }; break;
						// 垂直の4エッジ
						case 8: offset = { -half.x, -half.y + t * fullSize.y, -half.z }; break;
						case 9: offset = { half.x, -half.y + t * fullSize.y, -half.z }; break;
						case 10: offset = { half.x, -half.y + t * fullSize.y, half.z }; break;
						case 11: offset = { -half.x, -half.y + t * fullSize.y, half.z }; break;
						}
					}
					else if (spawnLocation_ == SpawnLocation::Surface)
					{
						// 表面のみ（6面からランダムに選択）
						int face = rand() % 6;
						float u = MathUtils::RandomFloat(-1.0f, 1.0f);
						float v = MathUtils::RandomFloat(-1.0f, 1.0f);
						
						switch (face)
						{
						case 0: offset = { half.x, u * half.y, v * half.z }; direction = { 1, 0, 0 }; break;  // +X
						case 1: offset = { -half.x, u * half.y, v * half.z }; direction = { -1, 0, 0 }; break; // -X
						case 2: offset = { u * half.x, half.y, v * half.z }; direction = { 0, 1, 0 }; break;  // +Y
						case 3: offset = { u * half.x, -half.y, v * half.z }; direction = { 0, -1, 0 }; break; // -Y
						case 4: offset = { u * half.x, v * half.y, half.z }; direction = { 0, 0, 1 }; break;  // +Z
						case 5: offset = { u * half.x, v * half.y, -half.z }; direction = { 0, 0, -1 }; break; // -Z
						}
					}
					else
					{
						// Volume（内部全体）
						offset.x = MathUtils::RandomFloat(-half.x, half.x);
						offset.y = MathUtils::RandomFloat(-half.y, half.y);
						offset.z = MathUtils::RandomFloat(-half.z, half.z);
					}
					break;
				}

				case SpawnShapeType::Cone:
				{
					// コーン形状（円弧対応）
					float arcAngleRad = arcAngle_ * (std::numbers::pi_v<float> / 180.0f);
					float angle = DeterministicRandom(particle.id, 0) * arcAngleRad;
					float t = MathUtils::RandomFloat(0, 1.0f);
					float height = t * coneHeight_;
					float radiusAtHeight = outerRadius_ * (1.0f - t);
					offset.x = radiusAtHeight * std::cos(angle);
					offset.y = height;
					offset.z = radiusAtHeight * std::sin(angle);
					// コーンの表面方向
					float coneAngle = std::atan2(outerRadius_, coneHeight_);
					direction = Vector3(
						std::cos(angle) * std::sin(coneAngle),
						std::cos(coneAngle),
						std::sin(angle) * std::sin(coneAngle)
					);
					break;
				}

				case SpawnShapeType::Mesh:
				{
					// 三角形を面積比で選んで、その中の一様な点を取る（表面のみ）
					if (meshTriangles_.empty()) break;
					const float pick = MathUtils::RandomFloat(0.0f, meshCumulativeArea_.back());
					const auto found = std::lower_bound(meshCumulativeArea_.begin(), meshCumulativeArea_.end(), pick);
					const size_t triIndex = (std::min)(static_cast<size_t>(found - meshCumulativeArea_.begin()), meshTriangles_.size() - 1);
					const MeshSurfaceTriangle& tri = meshTriangles_[triIndex];

					// 一様な重心座標。u+v>1 は反対側の三角形に落ちるので折り返す
					float u = MathUtils::RandomFloat(0.0f, 1.0f);
					float v = MathUtils::RandomFloat(0.0f, 1.0f);
					if (u + v > 1.0f)
					{
						u = 1.0f - u;
						v = 1.0f - v;
					}
					const float w = 1.0f - u - v;
					offset.x = (tri.position[0].x * w + tri.position[1].x * u + tri.position[2].x * v) * meshScale_;
					offset.y = (tri.position[0].y * w + tri.position[1].y * u + tri.position[2].y * v) * meshScale_;
					offset.z = (tri.position[0].z * w + tri.position[1].z * u + tri.position[2].z * v) * meshScale_;

					Vector3 normal;
					normal.x = tri.normal[0].x * w + tri.normal[1].x * u + tri.normal[2].x * v;
					normal.y = tri.normal[0].y * w + tri.normal[1].y * u + tri.normal[2].y * v;
					normal.z = tri.normal[0].z * w + tri.normal[1].z * u + tri.normal[2].z * v;
					if (normal.Length() > 0.001f)
					{
						direction = normal.Normalize();
					}
					break;
				}

				case SpawnShapeType::Line:
				{
					// lineStart_からlineEnd_への線上のランダムな点をオフセットとして使用
					float t = MathUtils::RandomFloat(0, 1);
					offset.x = lineStart_.x + (lineEnd_.x - lineStart_.x) * t;
					offset.y = lineStart_.y + (lineEnd_.y - lineStart_.y) * t;
					offset.z = lineStart_.z + (lineEnd_.z - lineStart_.z) * t;
					break;
				}
				}

				particle.position = context.emitterPosition + offset;

				// 形状から外向きの速度を設定
				if (emitFromSurface_ && initialSpeed_ > 0)
				{
					particle.velocity.x = direction.x * initialSpeed_;
					particle.velocity.y = direction.y * initialSpeed_;
					particle.velocity.z = direction.z * initialSpeed_;
				}
			}
		}
	}

	ModulePhase GetPhase() const override { return ModulePhase::Spawn; }
	const char* GetName() const override { return "SpawnShape"; }
	int32_t GetPriority() const override { return 15; } // InitialPositionModule(10)より後に実行

	// Setters/Getters
	void SetShapeType(SpawnShapeType type) { shapeType_ = type; }
	SpawnShapeType GetShapeType() const { return shapeType_; }

	void SetRadius(float inner, float outer) { innerRadius_ = inner; outerRadius_ = outer; }
	void SetInnerRadius(float r) { innerRadius_ = r; }
	void SetOuterRadius(float r) { outerRadius_ = r; }
	float GetInnerRadius() const { return innerRadius_; }
	float GetOuterRadius() const { return outerRadius_; }

	void SetBoxSize(const Vector3& size) { boxSize_ = size; }
	Vector3 GetBoxSize() const { return boxSize_; }

	void SetConeHeight(float h) { coneHeight_ = h; }
	float GetConeHeight() const { return coneHeight_; }

	void SetLine(const Vector3& start, const Vector3& end) { lineStart_ = start; lineEnd_ = end; }
	Vector3 GetLineStart() const { return lineStart_; }
	Vector3 GetLineEnd() const { return lineEnd_; }

	void SetEmitFromSurface(bool emit) { emitFromSurface_ = emit; }
	bool GetEmitFromSurface() const { return emitFromSurface_; }

	void SetInitialSpeed(float speed) { initialSpeed_ = speed; }
	float GetInitialSpeed() const { return initialSpeed_; }

	void SetSpawnLocation(SpawnLocation loc) { spawnLocation_ = loc; }
	SpawnLocation GetSpawnLocation() const { return spawnLocation_; }

	void SetArcAngle(float angle) { arcAngle_ = angle; }
	float GetArcAngle() const { return arcAngle_; }

	/**
	 * @brief Mesh 形状に使うモデルを読み込む
	 * @param path モデルファイルのパス（例: ./Resources/models/xxx/xxx.obj）。空なら解除する
	 * @note 読み込みは同期で重い。エディタ操作かロード時だけ呼ぶこと（毎フレーム呼ばない）
	 */
	void SetMeshPath(const std::string& path)
	{
		meshPath_ = path;
		meshTriangles_.clear();
		meshCumulativeArea_.clear();
		if (path.empty()) return;

		// "./Resources/..." はアプリのリソースフォルダへ読み替える（テクスチャと同じ扱い）
		const std::filesystem::path resolved = PathManager::ResolveApplicationResource(path);
		const std::string directory = resolved.has_parent_path() ? resolved.parent_path().generic_string() : ".";
		const ModelData model = Model::LoadModelFile(directory, resolved.filename().string());

		float totalArea = 0.0f;
		for (const MeshData& mesh : model.meshes)
		{
			for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
			{
				MeshSurfaceTriangle tri;
				for (size_t corner = 0; corner < 3; ++corner)
				{
					const VertexData& vertex = mesh.vertices[mesh.indices[i + corner]];
					tri.position[corner] = { vertex.position.x, vertex.position.y, vertex.position.z };
					tri.normal[corner] = vertex.normal;
				}
				// 面積は外積の長さの半分
				const Vector3 e1 = { tri.position[1].x - tri.position[0].x, tri.position[1].y - tri.position[0].y, tri.position[1].z - tri.position[0].z };
				const Vector3 e2 = { tri.position[2].x - tri.position[0].x, tri.position[2].y - tri.position[0].y, tri.position[2].z - tri.position[0].z };
				const Vector3 cross = { e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x };
				const float area = cross.Length() * 0.5f;
				if (!(area > 0.0f)) continue; // 縮退した三角形は選ばない

				totalArea += area;
				meshTriangles_.push_back(tri);
				meshCumulativeArea_.push_back(totalArea);
			}
		}
	}
	const std::string& GetMeshPath() const { return meshPath_; }
	size_t GetMeshTriangleCount() const { return meshTriangles_.size(); }

	void SetMeshScale(float scale) { meshScale_ = scale; }
	float GetMeshScale() const { return meshScale_; }

private:
	/** @brief Mesh 形状用の三角形1枚分（頂点位置と法線） */
	struct MeshSurfaceTriangle
	{
		Vector3 position[3];
		Vector3 normal[3];
	};

	// Mesh 形状の元データ。読み込み時に作り、スポーン中は読むだけ（確保しない）
	std::string meshPath_;
	std::vector<MeshSurfaceTriangle> meshTriangles_;
	std::vector<float> meshCumulativeArea_; // 三角形の面積の累積。末尾が総面積
	float meshScale_ = 1.0f;

	SpawnShapeType shapeType_ = SpawnShapeType::Point;
	SpawnLocation spawnLocation_ = SpawnLocation::Volume;
	float innerRadius_ = 0.0f;
	float outerRadius_ = 1.0f;
	Vector3 boxSize_ = { 1, 1, 1 };
	float coneHeight_ = 2.0f;
	float arcAngle_ = 360.0f;
	Vector3 lineStart_ = {};
	Vector3 lineEnd_ = { 0, 1, 0 };
	bool emitFromSurface_ = false;
	float initialSpeed_ = 0.0f;
};

/**
 * @brief 初期回転モジュール
 * Z軸まわりの回転をクォータニオンで設定
 */
class InitialRotationModule : public IModule
{
public:
	InitialRotationModule(const Vector3& minAngle = {}, const Vector3& maxAngle = { 360.0f, 360.0f, 360.0f })
		: minAngle_(minAngle), maxAngle_(maxAngle) {}

	void Execute(ParticleContext& context) override
	{
		for (auto& particle : *context.particles)
		{
			if (particle.age == 0.0f && particle.IsAlive())
			{
				// XYZ各軸まわりのランダム回転（度からラジアンへ変換）
				Vector3 angleDeg = MathUtils::RandomVector3(minAngle_, maxAngle_);
				
				// オイラー角 (XYZ)
				particle.rotation.x = angleDeg.x * (std::numbers::pi_v<float> / 180.0f);
				particle.rotation.y = angleDeg.y * (std::numbers::pi_v<float> / 180.0f);
				particle.rotation.z = angleDeg.z * (std::numbers::pi_v<float> / 180.0f);
			}
		}
	}

	ModulePhase GetPhase() const override { return ModulePhase::Spawn; }
	const char* GetName() const override { return "InitialRotation"; }
	int32_t GetPriority() const override { return 35; }

	void SetRotationRange(const Vector3& min, const Vector3& max) { minAngle_ = min; maxAngle_ = max; }
	Vector3 GetMinAngle() const { return minAngle_; }
	Vector3 GetMaxAngle() const { return maxAngle_; }

private:
	Vector3 minAngle_ = {};
	Vector3 maxAngle_ = { 360.0f, 360.0f, 360.0f };
};
} // namespace KCE
