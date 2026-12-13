#include "Model.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>
#include <filesystem>

// math
#include "base/GraphicsTypes.h"
// Assimp
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
// manager
#include "base/PathManager.h"
#include "base/Logger.h"
#include "graphics/pipeline/DrawCallCounter.h"
#include "manager/graphics/TextureManager.h"

namespace KCE
{
// 行列の行数・列数
constexpr int kMatrixRows = 4;
constexpr int kMatrixColumns = 4;
// デフォルトの反射強度
constexpr float kDefaultShininess = 30.0f;
// デフォルトの反射率
constexpr float kDefaultReflectivity = 0.0f;

// 三角形の頂点数
constexpr int kTriangleVertices = 3;
// 座標の左手系変換係数
constexpr float kLeftHandConversion = -1.0f;
// 頂点座標のW成分
constexpr float kVertexW = 1.0f;
// デフォルトテクスチャパス
const std::string kDefaultTexturePath = "textures/white1x1.png";

namespace
{
/**
 * @brief 全メッシュの頂点を囲む境界箱を測る
 * @return 頂点が1つでもあれば真
 */
bool ComputeLocalBounds(const ModelData& modelData, AABB& outBounds)
{
	bool found = false;
	for (const MeshData& mesh : modelData.meshes)
	{
		for (const VertexData& vertex : mesh.vertices)
		{
			const Vector3 position{ vertex.position.x, vertex.position.y, vertex.position.z };
			if (!found)
			{
				outBounds = AABB(position, position);
				found = true;
				continue;
			}
			outBounds.min_ = Vector3{ (std::min)(outBounds.min_.x, position.x), (std::min)(outBounds.min_.y, position.y), (std::min)(outBounds.min_.z, position.z) };
			outBounds.max_ = Vector3{ (std::max)(outBounds.max_.x, position.x), (std::max)(outBounds.max_.y, position.y), (std::max)(outBounds.max_.z, position.z) };
		}
	}
	return found;
}
} // namespace

Model::Model(const Model& other)
{
	// ModelCommonは同じものを使う（通常共有でOK）
	modelCommon_ = other.modelCommon_;

	// modelData_は単純コピーでOK（頂点・マテリアル情報など）
	modelData_ = other.modelData_;
	localBounds_ = other.localBounds_;
	hasLocalBounds_ = other.hasLocalBounds_;

	// メッシュリソースとマテリアルリソースを再生成
	CreateMeshResources();
	CreateMaterialResources();
}

bool Model::Initialize(ModelCommon* modelCommon, const std::string& directoryPath, const std::string& filename, const std::string& modelType)
{
	ParsedModel parsed;
	if (!Parse(directoryPath, filename, modelType, parsed))
	{
		return false;
	}
	return Initialize(modelCommon, std::move(parsed));
}

bool Model::Parse(const std::string& directoryPath, const std::string& filename, const std::string& modelType, ParsedModel& outParsed)
{
	// サブディレクトリを含む場合はベースネームのみを使う
	std::string baseName = filename;
	size_t slashPos = filename.rfind('/');
	if (slashPos != std::string::npos)
	{
		baseName = filename.substr(slashPos + 1);
	}

	// モデルファイルのパスを構築: <filename>/<baseName><ext>
	std::string objFilePath = filename + "/" + baseName + modelType;

	// ファイルが存在しない場合の自動検索処理
	std::string resolvedDirectoryPath = directoryPath;
	if (!std::filesystem::exists(resolvedDirectoryPath + "/" + objFilePath))
	{
		std::filesystem::path appModels = PathManager::GetApplicationResourceRoot() / "models";
		std::vector<std::filesystem::path> searchPaths = {
			appModels,
			PathManager::GetApplicationResourceRoot(),
			directoryPath
		};

		for (const auto& path : searchPaths)
		{
			if (std::filesystem::exists(path / objFilePath))
			{
				resolvedDirectoryPath = path.string();
				break;
			}
		}
	}

	// モデルの読み込み
	outParsed.modelData = LoadModelFile(resolvedDirectoryPath, objFilePath);
	// 壊れたモデルからGPUリソースを作らず、マネージャーにも登録させない。
	if (outParsed.modelData.meshes.empty())
	{
		return false;
	}

	// モデルのベースパス
	std::string basePath = resolvedDirectoryPath + "/" + filename + "/";

	// テクスチャのフルパスだけ作っておく。読み込みはメインスレッドの Initialize でやる
	for (auto& material : outParsed.modelData.materials)
	{
		if (!material.textureFilePath.empty())
		{
			material.textureFilePath = basePath + material.textureFilePath;
		}
	}
	return true;
}

bool Model::Initialize(ModelCommon* modelCommon, ParsedModel&& parsed)
{
	modelCommon_ = modelCommon;
	modelData_ = std::move(parsed.modelData);
	// 視錐台カリング用に、読み込んだ時点で1回だけ測る
	hasLocalBounds_ = ComputeLocalBounds(modelData_, localBounds_);

	// 全マテリアルのテクスチャを読み込み
	for (auto& material : modelData_.materials)
	{
		if (!material.textureFilePath.empty())
		{
			// Parse でフルパスにしてある
			const std::string& fullTexturePath = material.textureFilePath;
			
			// テクスチャの読み込み
			TextureManager::GetInstance()->LoadTexture(fullTexturePath);
			material.textureIndex = TextureManager::GetInstance()->GetTextureIndexByFilePath(fullTexturePath);
		}
		else
		{
			// デフォルトテクスチャを使用
			TextureManager::GetInstance()->LoadTexture(kDefaultTexturePath);
			material.textureIndex = TextureManager::GetInstance()->GetTextureIndexByFilePath(kDefaultTexturePath);
		}
	}

	// マテリアルがない場合はデフォルトマテリアルを作成
	if (modelData_.materials.empty())
	{
		MaterialData defaultMaterial;
		defaultMaterial.name = "DefaultMaterial";
		TextureManager::GetInstance()->LoadTexture(kDefaultTexturePath);
		defaultMaterial.textureFilePath = kDefaultTexturePath;
		defaultMaterial.textureIndex = TextureManager::GetInstance()->GetTextureIndexByFilePath(kDefaultTexturePath);
		modelData_.materials.push_back(defaultMaterial);
	}

	// 描画設定の初期化
	InitializeRenderingSettings();
	return true;
}

void Model::Draw()
{
	auto* commandList = modelCommon_->GetDXCommon()->GetCommandList();

	// 全メッシュを描画
	for (auto& meshResource : meshResources_)
	{
		// 頂点バッファを設定
		commandList->IASetVertexBuffers(0, 1, &meshResource.vertexBufferView);

		// インデックスバッファを設定
		commandList->IASetIndexBuffer(&meshResource.indexBufferView);

		// マテリアルCBufferの場所を設定
		commandList->SetGraphicsRootConstantBufferView(0, meshResource.materialBuffer->GetGPUVirtualAddress());

		// テクスチャSRVをrootParameter[2]に設定
		commandList->SetGraphicsRootDescriptorTable(2, GetTextureHandle(meshResource));

		// インデックス付き描画コマンドを発行
		commandList->DrawIndexedInstanced(meshResource.indexCount, 1, 0, 0, 0);
		DrawCallCounter::Add();
	}
}

void Model::DrawShadow()
{
	auto* commandList = modelCommon_->GetDXCommon()->GetCommandList();

	// 全メッシュを描画（マテリアル、テクスチャは不要）
	for (auto& meshResource : meshResources_)
	{
		// 頂点バッファを設定
		commandList->IASetVertexBuffers(0, 1, &meshResource.vertexBufferView);

		// インデックスバッファを設定
		commandList->IASetIndexBuffer(&meshResource.indexBufferView);

		// インデックス付き描画コマンドを発行
		commandList->DrawIndexedInstanced(meshResource.indexCount, 1, 0, 0, 0);
		DrawCallCounter::Add();
	}
}

void Model::DrawGBuffer()
{
	auto* commandList = modelCommon_->GetDXCommon()->GetCommandList();

	// 全メッシュを描画
	for (auto& meshResource : meshResources_)
	{
		// 頂点バッファを設定
		commandList->IASetVertexBuffers(0, 1, &meshResource.vertexBufferView);

		// インデックスバッファを設定
		commandList->IASetIndexBuffer(&meshResource.indexBufferView);

		// マテリアルCBufferの場所を設定（ルートパラメータ2: Material）
		commandList->SetGraphicsRootConstantBufferView(2, meshResource.materialBuffer->GetGPUVirtualAddress());

		// テクスチャSRVをrootParameter[3]に設定
		commandList->SetGraphicsRootDescriptorTable(3, GetTextureHandle(meshResource));

		// インデックス付き描画コマンドを発行
		commandList->DrawIndexedInstanced(meshResource.indexCount, 1, 0, 0, 0);
		DrawCallCounter::Add();
	}
}

void Model::DrawOutline()
{
	auto* commandList = modelCommon_->GetDXCommon()->GetCommandList();

	for (auto& meshResource : meshResources_)
	{
		// スロット0: 位置とUV、スロット1: 押し出しに使う平均した法線
		const D3D12_VERTEX_BUFFER_VIEW views[] = { meshResource.vertexBufferView, meshResource.outlineVertexBufferView };
		commandList->IASetVertexBuffers(0, _countof(views), views);
		commandList->IASetIndexBuffer(&meshResource.indexBufferView);
		commandList->SetGraphicsRootConstantBufferView(2, meshResource.materialBuffer->GetGPUVirtualAddress());
		commandList->SetGraphicsRootDescriptorTable(3, GetTextureHandle(meshResource));
		commandList->DrawIndexedInstanced(meshResource.indexCount, 1, 0, 0, 0);
		DrawCallCounter::Add();
	}
}

bool Model::SetMeshTexture(size_t meshIndex, const std::string& texturePath)
{
	if (meshIndex >= meshResources_.size())
	{
		return false;
	}
	MeshResource& mesh = meshResources_[meshIndex];
	if (texturePath.empty())
	{
		// 本来の素材のテクスチャへ戻す
		mesh.textureIndex = modelData_.materials[mesh.materialIndex].textureIndex;
		return true;
	}
	uint32_t index = 0;
	if (!TextureManager::GetInstance()->TryGetTextureIndexByFilePath(texturePath, index))
	{
		return false;
	}
	// Try は参照に数えないので、ここで1回引く。Project ウィンドウで、使っている物として扱われる
	index = TextureManager::GetInstance()->GetTextureIndexByFilePath(texturePath);
	mesh.textureIndex = index;
	return true;
}

D3D12_GPU_DESCRIPTOR_HANDLE Model::GetTextureHandle(const MeshResource& meshResource) const
{
	if (overrideTexture_.ptr != 0)
	{
		return overrideTexture_;
	}
	return TextureManager::GetInstance()->GetSrvHandleGPU(meshResource.textureIndex);
}

MaterialData Model::LoadMaterialTemplateFile(const std::string& directoryPath, const std::string& filename)
{
	MaterialData materialData;
	std::string line;
	std::ifstream file(directoryPath + "/" + filename);
	if (!file.is_open())
	{
		Logger::Log("マテリアルファイルを開けませんでした: " + directoryPath + "/" + filename + "\n", Logger::LogLevel::Error);
		return materialData;
	}

	// ファイルを1行ずつ読み込み
	while (std::getline(file, line))
	{
		std::string identifier;
		std::istringstream s(line);
		s >> identifier;

		// テクスチャファイルパスを取得
		if (identifier == "map_Kd")
		{
			std::string textureFilename;
			s >> textureFilename;

			// フルパスを構築
			materialData.textureFilePath = directoryPath + "/" + textureFilename;
		}
	}

	return materialData;
}

ModelData Model::LoadModelFile(const std::string& directoryPath, const std::string& filename)
{
	ModelData modelData;
	Assimp::Importer importer;

	// モデルファイルを読み込み（ワインディングとUVを反転、三角形化）
	std::string filePath = directoryPath + "/" + filename;
	const aiScene* scene = importer.ReadFile(filePath.c_str(), 
		aiProcess_FlipWindingOrder | aiProcess_FlipUVs | aiProcess_Triangulate);
	
	// シーンの検証
	if (!scene || !scene->HasMeshes())
	{
		Logger::Log("モデルファイルを読み込めませんでした: " + filePath + " (" + importer.GetErrorString() + ")\n", Logger::LogLevel::Error);
		return modelData;
	}

	// マテリアルの解析（先に読み込む）
	for (uint32_t materialIndex = 0; materialIndex < scene->mNumMaterials; ++materialIndex)
	{
		aiMaterial* aiMat = scene->mMaterials[materialIndex];
		MaterialData material;

		// マテリアル名を取得
		aiString matName;
		if (aiMat->Get(AI_MATKEY_NAME, matName) == AI_SUCCESS)
		{
			material.name = matName.C_Str();
		}
		else
		{
			material.name = "Material_" + std::to_string(materialIndex);
		}

		// ディフューズテクスチャを取得
		if (aiMat->GetTextureCount(aiTextureType_DIFFUSE) > 0)
		{
			aiString textureFilePath;
			aiMat->GetTexture(aiTextureType_DIFFUSE, 0, &textureFilePath);
			material.textureFilePath = textureFilePath.C_Str();
		}

		modelData.materials.push_back(material);
	}

	// メッシュの解析
	for (uint32_t meshIndex = 0; meshIndex < scene->mNumMeshes; ++meshIndex)
	{
		aiMesh* mesh = scene->mMeshes[meshIndex];
		MeshData meshData;

		// マテリアルインデックスを設定
		meshData.materialIndex = mesh->mMaterialIndex;

		// 頂点データの読み込み（インデックスなしで直接格納）
		meshData.vertices.reserve(mesh->mNumVertices);
		for (uint32_t vertexIndex = 0; vertexIndex < mesh->mNumVertices; ++vertexIndex)
		{
			VertexData vertex;
			
			// 位置
			aiVector3D& position = mesh->mVertices[vertexIndex];
			vertex.position = { position.x * kLeftHandConversion, position.y, position.z, kVertexW };

			// 法線
			if (mesh->HasNormals())
			{
				aiVector3D& normal = mesh->mNormals[vertexIndex];
				vertex.normal = { normal.x * kLeftHandConversion, normal.y, normal.z };
			}
			else
			{
				vertex.normal = { 0.0f, 1.0f, 0.0f };
			}

			// テクスチャ座標
			if (mesh->HasTextureCoords(0))
			{
				aiVector3D& texcoord = mesh->mTextureCoords[0][vertexIndex];
				vertex.texcoord = { texcoord.x, texcoord.y };
			}
			else
			{
				vertex.texcoord = { 0.0f, 0.0f };
			}

			meshData.vertices.push_back(vertex);
		}

		// インデックスデータの読み込み
		for (uint32_t faceIndex = 0; faceIndex < mesh->mNumFaces; ++faceIndex)
		{
			aiFace& face = mesh->mFaces[faceIndex];
			// 三角形のみ対応（aiProcess_Triangulateで保証）
			if (face.mNumIndices != kTriangleVertices)
			{
				Logger::Log("三角形ではない面が含まれるためモデルを読み込めませんでした: " + filePath + "\n", Logger::LogLevel::Error);
				return {};
			}

			for (uint32_t i = 0; i < face.mNumIndices; ++i)
			{
				meshData.indices.push_back(face.mIndices[i]);
			}
		}

		modelData.meshes.push_back(meshData);
	}

	// ノードの解析
	modelData.rootNode = ReadNode(scene->mRootNode);

	return modelData;
}

namespace
{
// 位置を丸める間隔。これ以内のずれは「同じ位置」とみなす
constexpr float kSmoothPositionGrid = 1.0e-4f;
// 長さがこれ未満の法線は、向きが決められないので元の法線を使う
constexpr float kMinSmoothNormalLength = 1.0e-6f;

/**
 * @brief 同じ位置の頂点どうしで法線を平均した、頂点配列の複製を作る
 * @details アウトラインの殻を押し出す向きに使う。ハードエッジやUVの継ぎ目で頂点が割れていても、
 *          同じ向きに押し出されるので、殻に隙間ができない。読み込み時に1回だけ呼ぶ
 */
std::vector<VertexData> BuildSmoothedVertices(const std::vector<VertexData>& vertices)
{
	using Key = std::tuple<int64_t, int64_t, int64_t>;
	auto makeKey = [](const Vector4& p)
	{
		return Key{ std::llround(p.x / kSmoothPositionGrid), std::llround(p.y / kSmoothPositionGrid), std::llround(p.z / kSmoothPositionGrid) };
	};

	// 位置ごとに法線を足し合わせる
	std::map<Key, Vector3> sums;
	for (const VertexData& v : vertices)
	{
		Vector3& sum = sums[makeKey(v.position)];
		sum.x += v.normal.x;
		sum.y += v.normal.y;
		sum.z += v.normal.z;
	}

	std::vector<VertexData> result = vertices;
	for (VertexData& v : result)
	{
		const Vector3& sum = sums[makeKey(v.position)];
		const float length = std::sqrt(sum.x * sum.x + sum.y * sum.y + sum.z * sum.z);
		if (length >= kMinSmoothNormalLength)
		{
			v.normal = { sum.x / length, sum.y / length, sum.z / length };
		}
	}
	return result;
}
} // namespace

void Model::CreateMeshResources()
{
	meshResources_.resize(modelData_.meshes.size());

	for (size_t i = 0; i < modelData_.meshes.size(); ++i)
	{
		auto& mesh = modelData_.meshes[i];
		auto& resource = meshResources_[i];

		// 頂点バッファの作成
		size_t vertexSize = sizeof(VertexData) * mesh.vertices.size();
		resource.vertexBuffer = modelCommon_->GetDXCommon()->CreateBufferResource(vertexSize);

		// 頂点バッファビューの設定
		resource.vertexBufferView.BufferLocation = resource.vertexBuffer->GetGPUVirtualAddress();
		resource.vertexBufferView.SizeInBytes = static_cast<UINT>(vertexSize);
		resource.vertexBufferView.StrideInBytes = sizeof(VertexData);

		// 頂点データの書き込み
		VertexData* vertexData = nullptr;
		resource.vertexBuffer->Map(0, nullptr, reinterpret_cast<void**>(&vertexData));
		std::memcpy(vertexData, mesh.vertices.data(), vertexSize);

		// アウトライン用の頂点バッファ（法線を平均した複製）
		const std::vector<VertexData> smoothed = BuildSmoothedVertices(mesh.vertices);
		resource.outlineVertexBuffer = modelCommon_->GetDXCommon()->CreateBufferResource(vertexSize);
		resource.outlineVertexBufferView.BufferLocation = resource.outlineVertexBuffer->GetGPUVirtualAddress();
		resource.outlineVertexBufferView.SizeInBytes = static_cast<UINT>(vertexSize);
		resource.outlineVertexBufferView.StrideInBytes = sizeof(VertexData);
		VertexData* outlineVertexData = nullptr;
		resource.outlineVertexBuffer->Map(0, nullptr, reinterpret_cast<void**>(&outlineVertexData));
		std::memcpy(outlineVertexData, smoothed.data(), vertexSize);

		// インデックスバッファの作成
		size_t indexSize = sizeof(uint32_t) * mesh.indices.size();
		resource.indexBuffer = modelCommon_->GetDXCommon()->CreateBufferResource(indexSize);

		// インデックスバッファビューの設定
		resource.indexBufferView.BufferLocation = resource.indexBuffer->GetGPUVirtualAddress();
		resource.indexBufferView.SizeInBytes = static_cast<UINT>(indexSize);
		resource.indexBufferView.Format = DXGI_FORMAT_R32_UINT;

		// インデックスデータの書き込み
		uint32_t* indexData = nullptr;
		resource.indexBuffer->Map(0, nullptr, reinterpret_cast<void**>(&indexData));
		std::memcpy(indexData, mesh.indices.data(), indexSize);

		// インデックス数を保存
		resource.indexCount = static_cast<uint32_t>(mesh.indices.size());

		// マテリアルインデックスを保存
		resource.materialIndex = mesh.materialIndex;

		// テクスチャインデックスをマテリアルから取得
		if (mesh.materialIndex < modelData_.materials.size())
		{
			resource.textureIndex = modelData_.materials[mesh.materialIndex].textureIndex;
		}
	}
}

void Model::CreateMaterialResources()
{
	// 各メッシュにマテリアルバッファを作成
	for (size_t i = 0; i < meshResources_.size(); ++i)
	{
		auto& resource = meshResources_[i];

		// マテリアルバッファの作成
		resource.materialBuffer = modelCommon_->GetDXCommon()->CreateBufferResource(sizeof(Material));

		// マテリアルデータの書き込み
		resource.materialBuffer->Map(0, nullptr, reinterpret_cast<void**>(&resource.gpuMaterial));

		// マテリアルデータの初期値を設定
		resource.gpuMaterial->color = Vector4(1.0f, 1.0f, 1.0f, 1.0f);
		resource.gpuMaterial->enableLighting = true;
		resource.gpuMaterial->uvTransform = MakeIdentity4x4();
		resource.gpuMaterial->shininess = kDefaultShininess;
		resource.gpuMaterial->reflectivity = kDefaultReflectivity;
		// 既定は従来のライティング。既存のモデルの見た目を変えないため
		resource.gpuMaterial->toonAmount = 0.0f;
		resource.gpuMaterial->rimStrength = 0.0f;
		resource.gpuMaterial->outlineStrength = 0.0f;
	}
}

void Model::InitializeRenderingSettings()
{
	// メッシュリソースの生成
	CreateMeshResources();

	// マテリアルリソースの生成
	CreateMaterialResources();
}

Node Model::ReadNode(aiNode* node)
{
	Node result;

	// ノードのローカル行列を取得し、転置して行ベクトル形式に変換
	aiMatrix4x4 aiLocalMatrix = node->mTransformation;
	aiLocalMatrix.Transpose();

	// 行列の要素をコピー
	for (int32_t row = 0; row < kMatrixRows; ++row)
	{
		for (int32_t column = 0; column < kMatrixColumns; ++column)
		{
			result.localMatrix.m[row][column] = aiLocalMatrix[row][column];
		}
	}

	// ノード名を取得
	result.name = node->mName.C_Str();

	// 子ノードの数だけ確保して再帰的に読み取り
	result.children.resize(node->mNumChildren);
	for (uint32_t childIndex = 0; childIndex < node->mNumChildren; ++childIndex)
	{
		result.children[childIndex] = ReadNode(node->mChildren[childIndex]);
	}
	return result;
}

// アクセッサ実装

void Model::SetColor(const Vector4& color)
{
	for (auto& resource : meshResources_)
	{
		if (resource.gpuMaterial)
		{
			resource.gpuMaterial->color = color;
		}
	}
}

void Model::SetEnableLighting(bool enable)
{
	for (auto& resource : meshResources_)
	{
		if (resource.gpuMaterial)
		{
			resource.gpuMaterial->enableLighting = enable;
		}
	}
}

void Model::SetShininess(float shininess)
{
	for (auto& resource : meshResources_)
	{
		if (resource.gpuMaterial)
		{
			resource.gpuMaterial->shininess = shininess;
		}
	}
}

void Model::SetToonAmount(float amount)
{
	for (auto& resource : meshResources_)
	{
		if (resource.gpuMaterial)
		{
			resource.gpuMaterial->toonAmount = amount;
		}
	}
}

void Model::SetOutlineStrength(float strength)
{
	for (auto& resource : meshResources_)
	{
		if (resource.gpuMaterial)
		{
			resource.gpuMaterial->outlineStrength = strength;
		}
	}
}

void Model::SetRimStrength(float strength)
{
	for (auto& resource : meshResources_)
	{
		if (resource.gpuMaterial)
		{
			resource.gpuMaterial->rimStrength = strength;
		}
	}
}

Vector3 Model::GetUVTranslate() const
{
	if (meshResources_.empty() || !meshResources_[0].gpuMaterial)
	{
		return Vector3(0, 0, 0);
	}
	return MathUtils::GetTranslateFromMatrix(meshResources_[0].gpuMaterial->uvTransform);
}

Vector3 Model::GetUVScale() const
{
	if (meshResources_.empty() || !meshResources_[0].gpuMaterial)
	{
		return Vector3(1, 1, 1);
	}
	return MathUtils::GetScaleFromMatrix(meshResources_[0].gpuMaterial->uvTransform);
}

Vector3 Model::GetUVRotate() const
{
	if (meshResources_.empty() || !meshResources_[0].gpuMaterial)
	{
		return Vector3(0, 0, 0);
	}
	return MathUtils::GetRotateFromMatrix(meshResources_[0].gpuMaterial->uvTransform);
}

void Model::SetUVTranslate(const Vector3& translate)
{
	for (auto& resource : meshResources_)
	{
		if (resource.gpuMaterial)
		{
			Vector3 scale = MathUtils::GetScaleFromMatrix(resource.gpuMaterial->uvTransform);
			Vector3 rotate = MathUtils::GetRotateFromMatrix(resource.gpuMaterial->uvTransform);
			resource.gpuMaterial->uvTransform = MakeAffineMatrix(scale, rotate, translate);
		}
	}
}

void Model::SetUVScale(const Vector3& scale)
{
	for (auto& resource : meshResources_)
	{
		if (resource.gpuMaterial)
		{
			Vector3 rotate = MathUtils::GetRotateFromMatrix(resource.gpuMaterial->uvTransform);
			Vector3 translate = MathUtils::GetTranslateFromMatrix(resource.gpuMaterial->uvTransform);
			resource.gpuMaterial->uvTransform = MakeAffineMatrix(scale, rotate, translate);
		}
	}
}

void Model::SetUVRotate(const Vector3& rotate)
{
	for (auto& resource : meshResources_)
	{
		if (resource.gpuMaterial)
		{
			Vector3 scale = MathUtils::GetScaleFromMatrix(resource.gpuMaterial->uvTransform);
			Vector3 translate = MathUtils::GetTranslateFromMatrix(resource.gpuMaterial->uvTransform);
			resource.gpuMaterial->uvTransform = MakeAffineMatrix(scale, rotate, translate);
		}
	}
}
} // namespace KCE
