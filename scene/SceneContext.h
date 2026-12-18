#pragma once

namespace KCE
{
class Skybox;
class PostProcessManager;
class PostProcessPass;
class LineManager;
class LightManager;
class CameraManager;
class SpriteCommon;
class Object3dCommon;
class ShadowMapManager;
class ISubViewProvider;
class DepthOfFieldRenderer;
class VolumetricLightRenderer;
class PlanarReflection;
class Text3DRenderer;
class SpriteLayer;
class GlyphAtlas;
class TextSpritePipeline;
class DirectXCommon;
class SrvManager;

/**
 * @brief 各シーンで共有するコンテキスト情報。
 * 
 * すべてのメンバポインタは非所有参照（borrowed）。
 * 所有権は Framework 等の Engine 側にあり、SceneManager の生存期間中有効。
 */
struct SceneContext
{
    SpriteCommon* spriteCommon = nullptr;
    Object3dCommon* object3dCommon = nullptr;
	CameraManager* cameraManager = nullptr;
	LightManager* lightManager = nullptr;
	PostProcessManager* postProcessManager = nullptr;
	Skybox* skybox = nullptr;
	ShadowMapManager* shadowMapManager = nullptr;
	// サブビュー（モニター映像など）の作成元
	ISubViewProvider* subViewProvider = nullptr;
	// 画の質。シーンごとに入れたり切ったりする
	DepthOfFieldRenderer* depthOfField = nullptr;
	VolumetricLightRenderer* volumetricLight = nullptr;
	PlanarReflection* planarReflection = nullptr;
	// 3D 空間の文字の登録先
	Text3DRenderer* text3D = nullptr;
	DirectXCommon* dxCommon = nullptr;
	SrvManager* srvManager = nullptr;
	// 名前を付けて置く 2D スプライトの置き場（Level のスプライト要素とシーケンサのトラックが使う）
	SpriteLayer* sprites = nullptr;
	// UI の文字（UILabel）を描くのに使う。どちらも所有しない
	GlyphAtlas* glyphAtlas = nullptr;
	TextSpritePipeline* textSpritePipeline = nullptr;
};
} // namespace KCE
