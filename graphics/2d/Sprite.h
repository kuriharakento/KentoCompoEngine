#pragma once
#include <cstdint>
#include <d3d12.h>
#include <string>
#include <wrl.h>

#include "base/GraphicsTypes.h"

namespace KCE
{
// ポインタが必要なので前方宣言
class SpriteCommon;
class FrameConstantAllocator;

/**
 * @brief 9 スライスの枠の太さ（ピクセル）
 * @details 画像の外側から、この太さぶんを「枠」として扱う。四隅は伸ばさず、辺は一方向だけ、中央は両方向に伸ばす。
 *          太さは、画像の上でも画面の上でも同じピクセル数になる（拡大縮小しない）
 */
struct SpriteBorder
{
	float left = 0.0f;
	float top = 0.0f;
	float right = 0.0f;
	float bottom = 0.0f;

	/** @return どれか1辺でも太さがあれば真 */
	bool IsActive() const { return left > 0.0f || top > 0.0f || right > 0.0f || bottom > 0.0f; }
};

/**
 * @brief スプライトクラス
 * @details 2Dテクスチャを画面に描画するためのクラス。
 *          頂点バッファ、インデックスバッファ、マテリアルなどを管理する。
 */
class Sprite
{
public:
	static constexpr float kCoordinateWidth = 1920.0f;
	static constexpr float kCoordinateHeight = 1080.0f;

public: // メンバ関数

	/**
	 * @brief 初期化
	 * @param spriteCommon スプライト共通部へのポインタ
	 * @param textureFilePath テクスチャのファイルパス
	 */
	void Initialize(SpriteCommon* spriteCommon,const std::string& textureFilePath);

	/**
	 * @brief 更新処理
	 * @details 頂点データと変換行列を更新する
	 */
	void Update();

	/**
	 * @brief 更新処理（ワールド空間用）
	 * @details 頂点データは Update と同じに作り、変換行列だけ、渡されたワールド行列とビュー×プロジェクションで作る。
	 *          3D のゲージで使う。頂点は「サイズ(px)の四角」ではなく 0〜1 の単位四角（アンカー引き済み）なので、
	 *          大きさ・向き・位置はワールド行列に入れる。Y が下向きなので、上を向けるなら Y を反転して渡す
	 * @param world スプライトのワールド行列（行ベクトル）
	 * @param viewProjection カメラのビュー×プロジェクション
	 */
	void UpdateWithMatrix(const Matrix4x4& world, const Matrix4x4& viewProjection);

	/**
	 * @brief 描画
	 * @details コマンドリストに描画コマンドを発行する。表示が空（扇が 0）なら何もしない
	 */
	void Draw();

	/**
	 * @brief ワールド空間用の描画。変換行列を、描くたびに別の領域へ置く
	 * @details 同じスプライトを、1フレームの中で複数のビュー（Scene・カメラプレビューなど）から描くと、
	 *          Sprite 自身の定数バッファを共有していては、最後に書いた行列がすべての描画に使われてしまう。
	 *          これは行列を毎回フレームの定数領域へ置くので、ビューごとに正しい位置へ描かれる
	 * @param world スプライトのワールド行列（行ベクトル）
	 * @param viewProjection いま描くビューのビュー×プロジェクション
	 * @param allocator 1フレームの定数領域
	 */
	void DrawWithMatrix(const Matrix4x4& world, const Matrix4x4& viewProjection, FrameConstantAllocator* allocator);

public: // アクセッサ
	/*---------------[ ゲッター ]---------------*/
	
	/**
	 * @brief 座標の取得
	 * @return 現在の座標
	 */
	const KCE::Vector2& GetPosition() const { return position_; }

	/**
	 * @brief 回転の取得
	 * @return 現在の回転角度（ラジアン）
	 */
	float GetRotation() const { return rotation_; }

	/**
	 * @brief 色の取得
	 * @return 現在の色（RGBA）
	 */
	const Vector4& GetColor() const { return materialData_->color; }

	/**
	 * @brief サイズの取得
	 * @return 現在のサイズ（幅、高さ）
	 */
	const KCE::Vector2& GetSize() const { return size_; }

	/**
	 * @brief アンカーポイントの取得
	 * @return 現在のアンカーポイント（0.0-1.0）
	 */
	const KCE::Vector2& GetAnchorPoint() const { return anchorPoint_; }

	/**
	 * @brief 左右フリップの取得
	 * @return 左右反転フラグ
	 */
	const bool GetFlipX() const { return isFlipX_; }

	/**
	 * @brief 上下フリップの取得
	 * @return 上下反転フラグ
	 */
	const bool GetFlipY() const { return isFlipY_; }

	/**
	 * @brief テクスチャ左上座標の取得
	 * @return テクスチャ内の切り出し開始位置
	 */
	const KCE::Vector2& GetTextureLeftTop() const { return textureLeftTop_; }

	/**
	 * @brief テクスチャ切り出しサイズの取得
	 * @return テクスチャの切り出しサイズ
	 */
	const KCE::Vector2& GetTextureSize() const { return textureSize_; }

	/*---------------[ セッター ]---------------*/

	/**
	 * @brief テクスチャの差し替え
	 * @param filePath 新しいテクスチャのファイルパス
	 */
	void SetTexture(const std::string& filePath);

	/**
	 * @brief ファイルではなく、すでに作ってある SRV をテクスチャにする（RenderTexture の絵を貼る用）
	 * @details 大きさと切り出しは、渡した画像の大きさに合わせる。SRV の持ち主（RenderTexture）は、このスプライトより長生きさせること
	 * @param srvIndex SrvManager の番号（RenderTexture::GetSRVIndex）
	 * @param dimension 画像の大きさ（ピクセル）
	 */
	void SetTextureFromSrvIndex(uint32_t srvIndex, const KCE::Vector2& dimension);

	/**
	 * @brief 座標の設定
	 * @param position 新しい座標
	 */
	void SetPosition(const KCE::Vector2& position) { position_ = position; }

	/**
	 * @brief 回転の設定
	 * @param rotation 新しい回転角度（ラジアン）
	 */
	void SetRotation(float rotation) { rotation_ = rotation; }

	/**
	 * @brief 色の設定
	 * @param color 新しい色（RGBA）
	 */
	void SetColor(const Vector4& color) { materialData_->color = color; }

	/**
	 * @brief サイズの設定
	 * @param size 新しいサイズ（幅、高さ）
	 */
	void SetSize(const KCE::Vector2& size) { size_ = size; }

	/**
	 * @brief アンカーポイントの設定
	 * @param anchorPoint 新しいアンカーポイント（0.0-1.0）
	 */
	void SetAnchorPoint(const KCE::Vector2& anchorPoint) { anchorPoint_ = anchorPoint; }

	/**
	 * @brief 左右フリップの設定
	 * @param isFlipX 左右反転フラグ
	 */
	void SetFlipX(bool isFlipX) { isFlipX_ = isFlipX; }

	/**
	 * @brief 上下フリップの設定
	 * @param isFlipY 上下反転フラグ
	 */
	void SetFlipY(bool isFlipY) { isFlipY_ = isFlipY; }

	/**
	 * @brief テクスチャ左上座標の設定
	 * @param textureLeftTop テクスチャ内の切り出し開始位置
	 */
	void SetTextureLeftTop(const KCE::Vector2& textureLeftTop) { textureLeftTop_ = textureLeftTop; }

	/**
	 * @brief テクスチャ切り出しサイズの設定
	 * @param textureSize テクスチャの切り出しサイズ
	 */
	void SetTextureSize(const KCE::Vector2& textureSize) { textureSize_ = textureSize; }

	/**
	 * @brief 9 スライスの枠の設定
	 * @details 太さが 1 辺でもあれば、画像を 9 枚に分けて描く。大きさ（SetSize）を変えても、四隅の見た目は変わらない。
	 *          ラジアルワイプ中は、ワイプが優先される（枠は使われない）。
	 *          大きさや切り出しより枠が太いときは、左右（上下）の比を保って縮める
	 * @param border 枠の太さ（ピクセル）。すべて 0 なら普通の四角に戻る
	 */
	void SetBorder(const SpriteBorder& border) { border_ = border; }
	/** @brief 9 スライスの枠の太さ */
	const SpriteBorder& GetBorder() const { return border_; }
	/**
	 * @brief 9 スライスの中央を描くか
	 * @details 偽にすると、枠だけを描いて中央は抜く（枠線だけのパネル用）
	 */
	void SetFillCenter(bool fill) { fillCenter_ = fill; }
	bool GetFillCenter() const { return fillCenter_; }

	/**
	 * @brief ラジアルワイプ（扇形に切り抜いて表示）の設定
	 * @details 画像の中心から、開始角度の向きを起点に、割合ぶんだけ扇形に表示する。
	 *          角度は真上が 0 で、時計回りに増える。1 なら全部、0 なら何も描かない
	 * @param fill 表示する割合（0〜1）
	 * @param startAngle 開始角度（ラジアン）
	 * @param clockwise 時計回りに埋めるか
	 */
	void SetRadialFill(float fill, float startAngle = 0.0f, bool clockwise = true);
	/** @brief ラジアルワイプの割合 */
	float GetRadialFill() const { return fillAmount_; }

private: // メンバ関数
	/**
	 * @brief 頂点データ作成
	 * @details 頂点バッファ、インデックスバッファ、マテリアルリソースを生成する
	 */
	void CreateVertexData();

	/**
	 * @brief 頂点データの更新
	 * @details アンカーポイント、フリップ、テクスチャ座標を反映する
	 */
	void UpdateVertexData();

	/**
	 * @brief 9 スライスの頂点データの更新
	 * @details 0〜1 の単位四角の上で、枠の太さを大きさで割った位置に 4x4 の頂点を並べる。
	 *          大きさはワールド行列の拡大で掛かるので、枠の太さは画面上でピクセルのまま変わらない
	 */
	void UpdateSlicedVertexData();

	/**
	 * @brief ラジアルワイプの頂点データの更新
	 * @details 画像の中心を起点にした扇形（三角形の扇）を作る。割合が 0 なら描かない
	 */
	void UpdateRadialVertexData();

	/**
	 * @brief 行列の更新
	 * @details ワールド行列とビュープロジェクション行列を計算する
	 */
	void UpdateMatrix();

	/**
	 * @brief テクスチャサイズをイメージに合わせる
	 * @details テクスチャのメタデータからサイズを取得して設定する
	 */
	void AdjustTextureSize();

private: // 描画用変数
	// スプライト共通部へのポインタ
	SpriteCommon* spriteCommon_ = nullptr;

	// マテリアル用バッファリソース
	Microsoft::WRL::ComPtr<ID3D12Resource> materialResource_;
	// 頂点用バッファリソース
	Microsoft::WRL::ComPtr<ID3D12Resource> vertexResource_;
	// インデックス用バッファリソース
	Microsoft::WRL::ComPtr<ID3D12Resource> indexResource_;
	// 座標変換行列用バッファリソース
	Microsoft::WRL::ComPtr<ID3D12Resource> wvpResource_;

	// マテリアルデータへのポインタ
	Material* materialData_ = nullptr;
	// 頂点データへのポインタ
	VertexData* vertexData_ = nullptr;
	// インデックスデータへのポインタ
	uint32_t* indexData_ = nullptr;
	// 変換行列データへのポインタ
	TransformationMatrix* transformationMatrixData_ = nullptr;

	// 頂点バッファビュー
	D3D12_VERTEX_BUFFER_VIEW vertexBufferView_;
	// インデックスバッファビュー
	D3D12_INDEX_BUFFER_VIEW indexBufferView_;

private: // メンバ変数
	// テクスチャ番号
	uint32_t textureIndex_ = 0;
	// テクスチャ全体の大きさ（ピクセル）。UV の計算で毎フレーム使うので、差し替えたときに覚えておく
	KCE::Vector2 textureDimension_ = { 1.0f, 1.0f };

	// 座標
	KCE::Vector2 position_ = { 0.0f,0.0f };

	// 回転
	float rotation_ = 0.0f;

	// サイズ
	KCE::Vector2 size_ = { 0.0f,0.0f };

	// アンカーポイント
	KCE::Vector2 anchorPoint_ = { 0.0f,0.0f };

	// 左右フリップ
	bool isFlipX_ = false;

	// 上下フリップ
	bool isFlipY_ = false;

	// テクスチャ左上座標
	KCE::Vector2 textureLeftTop_ = { 0.0f,0.0f };

	// テクスチャ切り出しサイズ
	KCE::Vector2 textureSize_ = { 0.0f,0.0f };

	// 9 スライスの枠。すべて 0 なら使わない
	SpriteBorder border_;
	// 9 スライスの中央を描くか
	bool fillCenter_ = true;

	// ラジアルワイプ。1 なら通常の四角
	float fillAmount_ = 1.0f;
	float fillStartAngle_ = 0.0f;
	bool fillClockwise_ = true;
	// 今のインデックス数（四角なら 6、扇なら三角形の数 × 3、0 なら描かない）
	uint32_t drawIndexCount_ = 6;
};
} // namespace KCE
