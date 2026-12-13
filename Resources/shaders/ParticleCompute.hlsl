/**
 * ParticleCompute.hlsl
 * GPUパーティクルシミュレーション用 Compute Shader
 * 
 * C++側のParticle構造体と完全に同じレイアウト (128 bytes, 16-byte aligned)
 */

// パーティクル構造体（C++Particle構造体と完全一致 - 128 bytes）
struct Particle
{
    // Transform (48 bytes)
    float3 position;    // 12 bytes
    float pad0;         // 4 bytes
    
    float3 velocity;    // 12 bytes
    float pad1;         // 4 bytes
    
    float3 scale;       // 12 bytes
    float pad2;         // 4 bytes
    
    // Rotation (16 bytes)
    float4 rotation;    // Quaternion XYZW
    
    // Appearance (16 bytes)
    float4 color;       // RGBA
    
    // Initial Color (16 bytes)
    float4 initialColor; // InitialColorModuleで設定された初期カラー
    
    // Lifetime (16 bytes)
    float age;          // 経過時間
    float lifetime;     // 寿命
    float ribbonWidth;  // リボン幅
    uint flags;         // ビットフラグ
    
    // IDs (16 bytes)
    uint id;            // パーティクルID
    uint ribbonId;      // リボングループID
    uint spriteIndex;   // テクスチャシートフレーム
    uint pad3;          // アライメント
};

// 定数バッファ（C++側のGPUParticleConstantsと一致）
cbuffer Constants : register(b0)
{
    float deltaTime;
    float totalTime;
    uint particleCount;
    uint maxParticles;
    float gpuRibbonWidth; uint gpuRibbonWidthFade; uint gpuRibbonAlphaFade; uint gpuRibbonGroupCount;
    float gpuSpawnRate; uint gpuBurstCount; float gpuBurstInterval; float gpuBurstDelay;
    int gpuBurstLoops; uint gpuEmitterIsEmitting; uint gpuEmitterReset; uint paddingEmitterState;
    uint hasGpuEventSource; uint gpuEventTrigger; float gpuEventProbability; uint gpuEventInheritVelocity;
    float gpuEventVelocityScale; uint gpuEventInheritColor; float gpuSpawnLifetime; uint paddingGpuEvent;
    
    float3 emitterPosition;
    uint isBillboard;
    
    float3 gravity;
    uint simulationSpace;

    float4x4 emitterWorld;

	// 旧モジュール用の定数はモジュールプログラムに置き換えたので消した
	uint hasTextureSheet;
	uint textureSheetColumns;
	uint textureSheetRows;
	uint textureSheetPlayMode;

    uint pureGpuEnabled;
    uint spawnCount;
    uint spawnSerialBase;
    uint spawnSeed;
    float3 initialVelocityMin; float initialLifetimeMin;
    float3 initialVelocityMax; float initialLifetimeMax;
    float3 initialScaleMin; float textureSheetFrameRate;
    float3 initialScaleMax; float paddingPure1;
    float4 initialColorMin;
    float4 initialColorMax;
    uint hasSpawnShape; uint spawnShapeType; uint spawnLocation; uint spawnEmitFromSurface;
    float spawnInnerRadius; float spawnOuterRadius; float spawnInitialSpeed; float spawnArcRadians;
    float3 spawnBoxSize; float spawnConeHeight;
    float3 spawnLineStart; float paddingShape0;
    float3 spawnLineEnd; float paddingShape1;
};

// パーティクルバッファ (UAV)
RWStructuredBuffer<Particle> particles : register(u0);
RWByteAddressBuffer spawnCounter : register(u1);
struct EmitterState
{
    float rateAccumulator; float burstElapsed; uint burstLoop; uint burstFired;
    uint spawnCount; uint regularSpawnCount; uint eventSpawnCount; uint spawnSerialBase;
    uint totalSpawned; uint rateSpawnCount; uint2 padding;
};
RWStructuredBuffer<EmitterState> emitterState : register(u2);
struct ParticleEvent
{
    float3 position; uint type;
    float3 velocity; uint particleId;
    float4 color;
};
RWStructuredBuffer<ParticleEvent> particleEvents : register(u3);
RWByteAddressBuffer eventCounter : register(u4);
StructuredBuffer<ParticleEvent> sourceEvents : register(t0);
ByteAddressBuffer sourceEventCounter : register(t1);
ByteAddressBuffer moduleProgram : register(t2);
StructuredBuffer<float4> moduleLut : register(t3);
RWStructuredBuffer<uint> eventMatches : register(u5);

// 深度衝突用。カメラ(b1)と、前フレームのシーン深度(t4)。DepthCollision が無いときは読まない
cbuffer DepthCollisionCamera : register(b1)
{
    row_major float4x4 gCameraView;
    row_major float4x4 gCameraProjection;
    float3 gCameraEye;
    float gCameraPadding;
};
Texture2D<float> gSceneDepth : register(t4);

// 深度値をビュー空間のZにする。射影行列そのものから逆算するので、通常Z・リバースZのどちらでも合う
float DepthToViewZ(float depth)
{
    return gCameraProjection[3][2] / (depth - gCameraProjection[2][2]);
}

// 画面のピクセルと深度から、ビュー空間の位置を作る
float3 DepthPixelToViewPosition(int2 pixel, uint2 size, float depth)
{
    float viewZ = DepthToViewZ(depth);
    float2 ndc = float2((pixel.x + 0.5f) / size.x * 2.0f - 1.0f, 1.0f - (pixel.y + 0.5f) / size.y * 2.0f);
    return float3(ndc.x * viewZ / gCameraProjection[0][0], ndc.y * viewZ / gCameraProjection[1][1], viewZ);
}

// 前フレームの深度に当たったら、位置を面の手前に戻して速度を反射させる
void ApplyDepthCollision(inout Particle p, float bounce, float friction, float thickness, bool killOnHit)
{
    // 面の手前に出す量（m）。めり込んで毎フレーム当たり続けるのを避ける
    static const float kSurfaceOffset = 0.01f;
    // 深度の「何も描いていない」判定（クリア値に近いものは背景として無視する）
    static const float kBackgroundDepth = 0.99999f;

    float4 viewPosition = mul(float4(p.position, 1.0f), gCameraView);
    if (viewPosition.z <= 0.01f) return;
    float4 clip = mul(viewPosition, gCameraProjection);
    if (clip.w <= 0.0001f) return;
    float2 ndc = clip.xy / clip.w;
    float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    if (any(uv < 0.0f) || any(uv >= 1.0f)) return;

    uint depthWidth, depthHeight;
    gSceneDepth.GetDimensions(depthWidth, depthHeight);
    uint2 size = uint2(depthWidth, depthHeight);
    int2 pixel = int2(uv * float2(size));
    float depth = gSceneDepth.Load(int3(pixel, 0));
    if (depth >= kBackgroundDepth || depth <= 0.0f) return;

    // 粒子が面より奥で、かつ厚み以内のときだけ当たり（遮蔽物の向こうの粒子は無視）
    float sceneZ = DepthToViewZ(depth);
    float penetration = viewPosition.z - sceneZ;
    if (penetration < 0.0f || penetration > thickness) return;

    // 面の法線は、隣のピクセルとの差から作る。段差の向こう側を拾わないよう、深度の差が小さい側を使う
    int2 maxPixel = int2(size) - 1;
    int2 pixelRight = min(pixel + int2(1, 0), maxPixel);
    int2 pixelLeft = max(pixel - int2(1, 0), 0);
    int2 pixelDown = min(pixel + int2(0, 1), maxPixel);
    int2 pixelUp = max(pixel - int2(0, 1), 0);
    float depthRight = gSceneDepth.Load(int3(pixelRight, 0));
    float depthLeft = gSceneDepth.Load(int3(pixelLeft, 0));
    float depthDown = gSceneDepth.Load(int3(pixelDown, 0));
    float depthUp = gSceneDepth.Load(int3(pixelUp, 0));
    float3 center = DepthPixelToViewPosition(pixel, size, depth);
    float3 right = DepthPixelToViewPosition(pixelRight, size, depthRight);
    float3 left = DepthPixelToViewPosition(pixelLeft, size, depthLeft);
    float3 down = DepthPixelToViewPosition(pixelDown, size, depthDown);
    float3 up = DepthPixelToViewPosition(pixelUp, size, depthUp);
    float3 tangentX = abs(right.z - center.z) < abs(center.z - left.z) ? right - center : center - left;
    float3 tangentY = abs(down.z - center.z) < abs(center.z - up.z) ? down - center : center - up;
    float3 normalView = cross(tangentY, tangentX);
    if (dot(normalView, normalView) < 1e-12f) return;
    normalView = normalize(normalView);
    // 法線はカメラ側（ビュー空間で手前＝-Z）を向ける
    if (normalView.z > 0.0f) normalView = -normalView;

    // 面へ向かっているときだけ反射する
    float3x3 viewRotation = (float3x3)gCameraView;
    float3 velocityView = mul(p.velocity, viewRotation);
    float normalSpeed = dot(velocityView, normalView);
    if (normalSpeed < 0.0f)
    {
        float3 normalPart = normalSpeed * normalView;
        float3 tangentPart = velocityView - normalPart;
        velocityView = tangentPart * (1.0f - friction) - normalPart * bounce;
        p.velocity = mul(velocityView, transpose(viewRotation));
    }

    // 位置は、視線に沿って面の手前へ戻す
    float surfaceZ = max(sceneZ - kSurfaceOffset, 0.001f);
    float3 correctedView = viewPosition.xyz * (surfaceZ / viewPosition.z);
    float3 translation = gCameraView[3].xyz;
    p.position = mul(correctedView - translation, transpose(viewRotation));

    if (killOnHit)
    {
        p.age = p.lifetime;
    }
}

float4 SampleModuleLut(uint offset, uint count, float ratio)
{
    if (count == 0u) return 0.0f;
    float coordinate = saturate(ratio) * float(count - 1u);
    uint lower = (uint)floor(coordinate);
    uint upper = min(lower + 1u, count - 1u);
    return lerp(moduleLut[offset + lower], moduleLut[offset + upper], coordinate - float(lower));
}

// address から「有無・開始位置・個数」が並ぶ。カーブが無ければ fallback をそのまま使う
float CurveRatio(uint address, float fallback, float ratio)
{
    if (moduleProgram.Load(address) == 0u) return fallback;
    return SampleModuleLut(moduleProgram.Load(address + 4u), moduleProgram.Load(address + 8u), ratio).x;
}

// フラグ定数
static const uint FLAG_ALIVE = 1 << 0;

bool IsFiniteParticle(Particle p)
{
    return all(isfinite(p.position)) && all(isfinite(p.velocity)) &&
        all(isfinite(p.scale)) && all(isfinite(p.rotation)) &&
        all(isfinite(p.color)) && all(isfinite(p.initialColor)) &&
        isfinite(p.age) && isfinite(p.lifetime) && isfinite(p.ribbonWidth);
}
static const uint FLAG_RIBBON_HEAD = 1 << 1;

// イージング関数
float ApplyEasing(uint type, float t)
{
    if (type == 0) return t; // Linear
    if (type == 1) return 1.0f - cos(t * 1.5707963f); // EaseInSine
    if (type == 2) return sin(t * 1.5707963f); // EaseOutSine
    if (type == 3) return -(cos(3.1415926f * t) - 1.0f) * 0.5f; // EaseInOutSine
    if (type == 4) return t * t; // EaseInQuad
    if (type == 5) return t * (2.0f - t); // EaseOutQuad
    if (type == 6) return t < 0.5f ? 2.0f * t * t : 1.0f - pow(-2.0f * t + 2.0f, 2.0f) * 0.5f; // EaseInOutQuad
    return t;
}

// 決定論的乱数 (C++と同じハッシュ関数)
float DeterministicRandom(uint id, uint subSeed)
{
    // オフセットを足さないと id=0 かつ subSeed=0 で必ず 0 になる
    uint x = id + subSeed * 0x9e3779b9u + 0x6a09e667u;
    x = ((x >> 16) ^ x) * 0x45d9f3bu;
    x = ((x >> 16) ^ x) * 0x45d9f3bu;
    x = (x >> 16) ^ x;
    return float(x) / 4294967295.0f;
}

/**
 * メインシミュレーションカーネル
 */
[numthreads(256, 1, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint index = dispatchThreadId.x;
    
    // 範囲外チェック
    if (index >= particleCount)
        return;
    
    Particle p = particles[index];

    // Retire existing particles before dead-slot allocation. This permits a
    // slot that expires in this dispatch to be reused immediately instead of
    // introducing a whole-frame gap at low frame rates.
    if ((p.flags & FLAG_ALIVE) != 0u)
    {
        p.age += deltaTime;
        if (p.age >= p.lifetime)
        {
            uint deathEventIndex;
            eventCounter.InterlockedAdd(0, 1, deathEventIndex);
            if (deathEventIndex < maxParticles)
            {
                ParticleEvent deathEvent;
                deathEvent.position = p.position;
                deathEvent.type = 1;
                deathEvent.velocity = p.velocity;
                deathEvent.particleId = p.id;
                deathEvent.color = p.color;
                particleEvents[deathEventIndex] = deathEvent;
            }
            p.flags &= ~FLAG_ALIVE;
            particles[index] = p;
        }
    }
    
    // Pure GPU mode claims dead slots atomically. No particle snapshot is
    // read back to the CPU and no particle payload is uploaded per frame.
    if ((p.flags & FLAG_ALIVE) == 0)
    {
        if (pureGpuEnabled == 0 || emitterState[0].spawnCount == 0)
            return;

        uint claim;
        spawnCounter.InterlockedAdd(0, 1, claim);
        if (claim >= emitterState[0].spawnCount)
            return;

        uint serial = emitterState[0].spawnSerialBase + claim;
        float rx = DeterministicRandom(serial, spawnSeed + 1);
        float ry = DeterministicRandom(serial, spawnSeed + 2);
        float rz = DeterministicRandom(serial, spawnSeed + 3);
        float rl = DeterministicRandom(serial, spawnSeed + 4);
        float rsx = DeterministicRandom(serial, spawnSeed + 5);
        float rsy = DeterministicRandom(serial, spawnSeed + 6);
        float rsz = DeterministicRandom(serial, spawnSeed + 7);

        p.position = emitterPosition;
        p.velocity = lerp(initialVelocityMin, initialVelocityMax, float3(rx, ry, rz));

        if (hasSpawnShape != 0)
        {
            float3 offset = 0.0f;
            float3 direction = float3(0, 1, 0);
            float a = DeterministicRandom(serial, spawnSeed + 12);
            float b = DeterministicRandom(serial, spawnSeed + 13);
            float c = DeterministicRandom(serial, spawnSeed + 14);
            if (spawnShapeType == 1) // Sphere
            {
                float theta = a * 6.283185307f;
                float cosPhi = b * 2.0f - 1.0f;
                float sinPhi = sqrt(saturate(1.0f - cosPhi * cosPhi));
                float radius = spawnLocation == 1 ? spawnOuterRadius : lerp(spawnInnerRadius, spawnOuterRadius, c);
                direction = float3(sinPhi * cos(theta), cosPhi, sinPhi * sin(theta));
                offset = direction * radius;
            }
            else if (spawnShapeType == 2) // Circle
            {
                float angle = a * spawnArcRadians;
                float radius = (spawnLocation == 1 || spawnLocation == 2) ? spawnOuterRadius : lerp(spawnInnerRadius, spawnOuterRadius, b);
                direction = float3(cos(angle), 0, sin(angle));
                offset = direction * radius;
            }
            else if (spawnShapeType == 3) // Box
            {
                float3 halfSize = spawnBoxSize * 0.5f;
                offset = (float3(a, b, c) * 2.0f - 1.0f) * halfSize;
                if (spawnLocation == 1 || spawnLocation == 2)
                {
                    uint axis = serial % 3;
                    float signValue = DeterministicRandom(serial, spawnSeed + 15) < 0.5f ? -1.0f : 1.0f;
                    direction = 0.0f;
                    if (axis == 0) { offset.x = halfSize.x * signValue; direction.x = signValue; if (spawnLocation == 2) offset.y = halfSize.y * (b < 0.5f ? -1.0f : 1.0f); }
                    else if (axis == 1) { offset.y = halfSize.y * signValue; direction.y = signValue; if (spawnLocation == 2) offset.z = halfSize.z * (b < 0.5f ? -1.0f : 1.0f); }
                    else { offset.z = halfSize.z * signValue; direction.z = signValue; if (spawnLocation == 2) offset.x = halfSize.x * (b < 0.5f ? -1.0f : 1.0f); }
                }
            }
            else if (spawnShapeType == 4) // Cone
            {
                float angle = a * spawnArcRadians;
                float heightT = b;
                float radius = spawnOuterRadius * (1.0f - heightT);
                offset = float3(cos(angle) * radius, heightT * spawnConeHeight, sin(angle) * radius);
                float3 coneDirection = float3(cos(angle) * spawnConeHeight, spawnOuterRadius, sin(angle) * spawnConeHeight);
                float coneLengthSq = dot(coneDirection, coneDirection);
                direction = coneLengthSq > 0.000001f ? coneDirection * rsqrt(coneLengthSq) : float3(0, 1, 0);
            }
            else if (spawnShapeType == 5) // Line
            {
                offset = lerp(spawnLineStart, spawnLineEnd, a);
                direction = normalize(spawnLineEnd - spawnLineStart + float3(0, 0.00001f, 0));
            }
            p.position += offset;
            if (spawnEmitFromSurface != 0 && spawnInitialSpeed > 0.0f)
                p.velocity = direction * spawnInitialSpeed;
        }
        p.scale = lerp(initialScaleMin, initialScaleMax, float3(rsx, rsy, rsz));
        p.rotation = float4(0, 0, 0, 1);
        p.color = lerp(initialColorMin, initialColorMax,
            float4(DeterministicRandom(serial, spawnSeed + 8), DeterministicRandom(serial, spawnSeed + 9), DeterministicRandom(serial, spawnSeed + 10), DeterministicRandom(serial, spawnSeed + 11)));
        p.initialColor = p.color;
        p.lifetime = max(lerp(initialLifetimeMin, initialLifetimeMax, rl), 0.001f);
        // SpawnRate represents births distributed across this frame. Giving
        // each regular claim a sub-frame age keeps rate*lifetime stable even
        // when a frame contains a large spawn batch.
        p.age = claim < emitterState[0].rateSpawnCount && emitterState[0].rateSpawnCount > 0u
            ? min(deltaTime, max(p.lifetime, 0.001f)) * ((float(claim) + 0.5f) / float(emitterState[0].rateSpawnCount))
            : 0.0f;
        p.ribbonWidth = 1.0f;
        p.flags = FLAG_ALIVE;
        p.id = serial;
        p.ribbonId = gpuRibbonGroupCount > 1u ? serial % gpuRibbonGroupCount : 0u;
        p.spriteIndex = 0;

        if (hasGpuEventSource != 0 && claim >= emitterState[0].regularSpawnCount)
        {
            // prepare が詰めたリストを引くだけ。ここで線形探索すると spawn 数×イベント数になる
            uint wanted = claim - emitterState[0].regularSpawnCount;
            if (wanted < emitterState[0].eventSpawnCount)
            {
                ParticleEvent sourceEvent = sourceEvents[eventMatches[wanted]];
                p.position = sourceEvent.position;
                if (gpuEventInheritVelocity != 0) p.velocity = sourceEvent.velocity * gpuEventVelocityScale;
                if (gpuEventInheritColor != 0) { p.color = sourceEvent.color; p.initialColor = sourceEvent.color; }
            }
        }

        uint eventIndex;
        eventCounter.InterlockedAdd(0, 1, eventIndex);
        if (eventIndex < maxParticles)
        {
            ParticleEvent spawnEvent;
            spawnEvent.position = p.position;
            spawnEvent.type = 0;
            spawnEvent.velocity = p.velocity;
            spawnEvent.particleId = p.id;
            spawnEvent.color = p.color;
            particleEvents[eventIndex] = spawnEvent;
        }
    }
    
    // 寿命切れは冒頭の retire で処理済み。ここでは生きてるものだけ来る

    float lifeRatio = saturate(p.age / p.lifetime);

    // Data-driven packed module program. Records are 64 bytes and may be
    // extended without changing the particle constant-buffer ABI.
    uint moduleCount = min(moduleProgram.Load(0), 255u);
    [loop]
    for (uint moduleIndex = 0; moduleIndex < moduleCount; ++moduleIndex)
    {
        uint baseAddress = 16u + moduleIndex * 64u;
        uint opcode = moduleProgram.Load(baseAddress);
        if (opcode == 1u) // Drag
        {
            float minimumDrag = asfloat(moduleProgram.Load(baseAddress + 4u));
            float maximumDrag = asfloat(moduleProgram.Load(baseAddress + 8u));
            float randomValue = DeterministicRandom(p.id, moduleIndex);
            p.velocity *= saturate(1.0f - lerp(minimumDrag, maximumDrag, randomValue) * deltaTime);
        }
        else if (opcode == 2u) // VelocityOverLifetime
        {
            float multiplier = lerp(asfloat(moduleProgram.Load(baseAddress + 4u)), asfloat(moduleProgram.Load(baseAddress + 8u)),
                CurveRatio(baseAddress + 12u, lifeRatio, lifeRatio));
            p.velocity *= 1.0f - (1.0f - multiplier) * deltaTime;
        }
        else if (opcode == 3u) // Noise
        {
            float strength = asfloat(moduleProgram.Load(baseAddress + 4u));
            float frequency = asfloat(moduleProgram.Load(baseAddress + 8u));
            float noiseTime = p.age * frequency;
            float particleOffset = float(p.id);
            p.velocity += float3(sin(noiseTime * 2.0f + particleOffset * 0.1f),
                sin(noiseTime * 2.3f + particleOffset * 0.2f),
                sin(noiseTime * 2.7f + particleOffset * 0.3f)) * strength * deltaTime;
        }
    }

    // 重力を適用
    p.velocity += gravity * deltaTime;

    // 位置を更新
    p.position += p.velocity * deltaTime;

    bool programHasColorFade = false;
    [loop]
    for (uint postModuleIndex = 0; postModuleIndex < moduleCount; ++postModuleIndex)
    {
        uint baseAddress = 16u + postModuleIndex * 64u;
        uint opcode = moduleProgram.Load(baseAddress);
        if (opcode == 4u) // ColorFade
        {
            programHasColorFade = true;
            uint useInitial = moduleProgram.Load(baseAddress + 4u);
            uint easing = moduleProgram.Load(baseAddress + 8u);
            float4 startColor = float4(asfloat(moduleProgram.Load(baseAddress + 12u)), asfloat(moduleProgram.Load(baseAddress + 16u)), asfloat(moduleProgram.Load(baseAddress + 20u)), asfloat(moduleProgram.Load(baseAddress + 24u)));
            float4 endColor = float4(asfloat(moduleProgram.Load(baseAddress + 28u)), asfloat(moduleProgram.Load(baseAddress + 32u)), asfloat(moduleProgram.Load(baseAddress + 36u)), asfloat(moduleProgram.Load(baseAddress + 40u)));
            uint hasGradient = moduleProgram.Load(baseAddress + 44u);
            p.color = hasGradient != 0u
                ? SampleModuleLut(moduleProgram.Load(baseAddress + 48u), moduleProgram.Load(baseAddress + 52u), lifeRatio)
                : lerp(useInitial != 0u ? p.initialColor : startColor, endColor, ApplyEasing(easing, lifeRatio));
        }
        else if (opcode == 5u) // ScaleOverLifetime
        {
            uint easing = moduleProgram.Load(baseAddress + 4u);
            float3 startScale = float3(asfloat(moduleProgram.Load(baseAddress + 8u)), asfloat(moduleProgram.Load(baseAddress + 12u)), asfloat(moduleProgram.Load(baseAddress + 16u)));
            float3 endScale = float3(asfloat(moduleProgram.Load(baseAddress + 20u)), asfloat(moduleProgram.Load(baseAddress + 24u)), asfloat(moduleProgram.Load(baseAddress + 28u)));
            float interpolation = moduleProgram.Load(baseAddress + 32u) != 0u
                ? SampleModuleLut(moduleProgram.Load(baseAddress + 36u), moduleProgram.Load(baseAddress + 40u), lifeRatio).x
                : ApplyEasing(easing, lifeRatio);
            p.scale = lerp(startScale, endScale, interpolation);
        }
        else if (opcode == 6u) // StretchByVelocity
        {
            float stretch = clamp(1.0f + length(p.velocity) * asfloat(moduleProgram.Load(baseAddress + 4u)),
                asfloat(moduleProgram.Load(baseAddress + 8u)), asfloat(moduleProgram.Load(baseAddress + 12u)));
            p.scale.y = stretch;
            if (moduleProgram.Load(baseAddress + 16u) != 0u) { float shrink = rsqrt(max(stretch, 0.0001f)); p.scale.x = shrink; p.scale.z = shrink; }
        }
        else if (opcode == 7u) // FaceVelocity
        {
            if (dot(p.velocity, p.velocity) > 0.0001f)
            {
                if (moduleProgram.Load(baseAddress + 4u) != 0u) p.rotation.z = atan2(p.velocity.y, p.velocity.x) - 1.57079633f;
                else { float3 direction = normalize(p.velocity); p.rotation.x = -atan2(direction.y, length(direction.xz)); p.rotation.y = atan2(direction.x, direction.z); p.rotation.z = 0.0f; }
            }
        }
        else if (opcode == 8u) // RotationOverLifetime
        {
            float speed = lerp(asfloat(moduleProgram.Load(baseAddress + 4u)), asfloat(moduleProgram.Load(baseAddress + 8u)), CurveRatio(baseAddress + 16u, ApplyEasing(moduleProgram.Load(baseAddress + 12u), lifeRatio), lifeRatio));
            p.rotation.z += speed * deltaTime * 0.01745329252f;
        }
        else if (opcode == 9u) // AlphaFade
        {
            float fadeT = lifeRatio;
            uint easeIn = moduleProgram.Load(baseAddress + 12u), easeOut = moduleProgram.Load(baseAddress + 16u);
            if (easeIn != 0u && easeOut != 0u) fadeT = fadeT * fadeT * (3.0f - 2.0f * fadeT);
            else if (easeIn != 0u) fadeT *= fadeT;
            else if (easeOut != 0u) fadeT = 1.0f - (1.0f - fadeT) * (1.0f - fadeT);
            p.color.a = lerp(asfloat(moduleProgram.Load(baseAddress + 4u)), asfloat(moduleProgram.Load(baseAddress + 8u)),
                CurveRatio(baseAddress + 20u, fadeT, lifeRatio));
        }
        else if (opcode == 11u) // DepthCollision
        {
            // 深度とカメラが結べているとき(+20)、ワールド空間のときだけ
            if (simulationSpace == 0u && moduleProgram.Load(baseAddress + 20u) != 0u)
            {
                ApplyDepthCollision(p,
                    asfloat(moduleProgram.Load(baseAddress + 4u)),
                    asfloat(moduleProgram.Load(baseAddress + 8u)),
                    asfloat(moduleProgram.Load(baseAddress + 12u)),
                    moduleProgram.Load(baseAddress + 16u) != 0u);
            }
        }
        else if (opcode == 10u) // Flicker
        {
            float flickerTime = p.age * asfloat(moduleProgram.Load(baseAddress + 4u));
            if (moduleProgram.Load(baseAddress + 16u) != 0u) flickerTime += float(p.id) * 0.1f;
            float value = moduleProgram.Load(baseAddress + 20u) != 0u
                ? (sin(flickerTime * 2.0f) + sin(flickerTime * 3.7f) + 2.0f) * 0.25f
                : (sin(flickerTime * 6.2831853f) + 1.0f) * 0.5f;
            p.color.a = lerp(asfloat(moduleProgram.Load(baseAddress + 8u)), asfloat(moduleProgram.Load(baseAddress + 12u)), value);
        }
    }
    
    // モジュールで色を触らないなら、寿命に応じてαを落とす
    if (!programHasColorFade)
    {
        p.color.a = saturate(1.0f - lifeRatio);
    }

    // Never allow NaN/Inf payloads to reach SV_Position. Undefined rasterizer
    // input can produce a transient full-screen triangle on some drivers.
    if (!IsFiniteParticle(p))
    {
        p = (Particle)0;
        p.lifetime = 1.0f;
    }

    // 結果を書き戻し
    particles[index] = p;
}
