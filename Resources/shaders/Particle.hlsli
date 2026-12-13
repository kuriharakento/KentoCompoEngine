struct VertexShaderOutput
{
    float4 position : SV_POSITION;
    float2 texcoord : TEXCOORD0;
    float4 color : COLOR0;
    float2 dissolve : TEXCOORD1; // x: 正規化年齢, y: 粒子ごとの乱数
    nointerpolation float2 custom : TEXCOORD3; // 粒子ごとのカスタムデータ (x: ディゾルブ進行度に加算, y: UVスクロール速度に 1+y 倍)
    nointerpolation float4 sheet : TEXCOORD2; // テクスチャシート (offsetX, offsetY, scaleX, scaleY)。texcoord はセル内の 0..1
};

// パーティクルのインスタンスデータ（C++側 ParticleGPU と一致）
// カメラに依存する値は持たず、描画時のビュー定数で頂点シェーダーが合成する
struct ParticleForGPU
{
    float4x4 World;       // billboard != 0 のとき上3x3はビルボード前のローカル回転・スケール
    float4 color;
    float4 uvOffsetScale; // テクスチャシート用 (offsetX, offsetY, scaleX, scaleY)
    uint billboard;
    float age01;
    float seed;
    float customData0;
    float customData1;
};
