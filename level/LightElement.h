#pragma once

#include <memory>
#include <string>

#include "level/ILevelElement.h"

namespace KCE
{
class LightManager;
class ShadowMapManager;

/**
 * @brief ステージに置くライト 1 本（ポイントかスポット）。LightManager のライトを所有する。
 *
 * JSON は "lights" 配列の 1 件:
 *   { "name": "key", "type": "spot", "position": [x,y,z], "color": [r,g,b,a], "intensity": 4.0,
 *     "range": 7.0, "decay": 2.0, "shadow": true,
 *     "direction": [x,y,z], "cosAngle": 0.5, "cosFalloffStart": 1.0 }   // direction 以降はスポットだけ
 *
 * - 値は LightManager のライトが持つ。保存のときはそこから読む（ギズモや Inspector で動かした結果が入る）
 * - Hierarchy / Inspector / ギズモは LightManager 側（SelectionKind::Light）が受け持つ。ここは一覧の1行だけ描く
 * - 平行光源は要素にしない（ステージに1つの設定のため）
 * - ParticleEmitter などが足す一時のライトは、この要素を通らないので保存されない
 */
class LightElement final : public ILevelElement
{
public:
	//! ライトの種類
	enum class Kind
	{
		Point,
		Spot,
	};

	~LightElement() override;

	/** @brief LevelManager に登録する、"lights" の種類 */
	static LevelElementType MakeType();
	/**
	 * @brief LightManager にライトを作って要素にする
	 * @return 作れなければ nullptr（名前の重複、最大数、LightManager が無いなど）
	 */
	static std::unique_ptr<LightElement> Create(const std::string& name, Kind kind, LightManager* lightManager, ShadowMapManager* shadowMapManager = nullptr);
	/**
	 * @brief LightManager に既にあるライトを、そのまま要素にする（Settings の「Level の要素として追加」用）
	 * @return その名前・種類のライトが無ければ nullptr
	 */
	static std::unique_ptr<LightElement> Adopt(const std::string& name, Kind kind, LightManager* lightManager, ShadowMapManager* shadowMapManager = nullptr);

	const char* GetTypeKey() const override { return "lights"; }
	nlohmann::ordered_json Serialize() const override;
	bool OnRename(const std::string& newName) override;

#ifdef USE_IMGUI
	void DrawHierarchyRow() override;
	// 詳細は LightManager 側の Inspector が描く
	void DrawInspector(const SelectionItem& selected) override { (void)selected; }
#endif

private:
	LightElement(std::string name, Kind kind, LightManager* lightManager, ShadowMapManager* shadowMapManager);

	Kind kind_ = Kind::Point;
	// Framework 所有。要素より長生きする
	LightManager* lightManager_ = nullptr;
	// Framework 所有。要素より長生きする。無ければ影のマップは外さない
	ShadowMapManager* shadowMapManager_ = nullptr;
};
} // namespace KCE
