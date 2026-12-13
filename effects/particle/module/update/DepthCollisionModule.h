#pragma once
/**
 * @file DepthCollisionModule.h
 * @brief シーン深度に当たって跳ね返るモジュール（GPUシミュレーション用）
 */
#include "effects/particle/module/IModule.h"
#include "effects/particle/module/ModulePriorities.h"
#include "effects/particle/ParticleEmitter.h"

namespace KCE
{
/**
 * @brief 前フレームのシーン深度に当たって跳ね返る
 *
 * - GPUシミュレーション専用。CPUシミュレーションでは何もしない
 * - 深度は1フレーム前のもの。画面に映っていない面や、画面外の粒子には当たらない
 * - ワールド空間のシミュレーションだけ対応（ローカル空間では無効）
 */
class DepthCollisionModule : public IModule
{
public:
	/** @brief CPU 経路では何もしない（GPU 側が GPUSimulator::UpdateModuleProgram 経由で処理する） */
	void Execute(ParticleContext& context) override { (void)context; }

	ModulePhase GetPhase() const override { return ModulePhase::Update; }
	const char* GetName() const override { return "DepthCollision"; }
	int32_t GetPriority() const override { return ParticleModulePriority::kCollision; }

	void SetBounce(float bounce) { bounce_ = bounce; }
	float GetBounce() const { return bounce_; }
	void SetFriction(float friction) { friction_ = friction; }
	float GetFriction() const { return friction_; }
	void SetThickness(float thickness) { thickness_ = thickness; }
	float GetThickness() const { return thickness_; }
	void SetKillOnCollision(bool kill) { killOnCollision_ = kill; }
	bool GetKillOnCollision() const { return killOnCollision_; }

private:
	float bounce_ = 0.5f;      // 反発係数（0..1）
	float friction_ = 0.0f;    // 面に沿った速度を落とす割合（0..1）
	float thickness_ = 0.3f;   // 面の裏側を「当たり」とみなす深さ(m)。これより奥の粒子は遮蔽物の向こうとして無視する
	bool killOnCollision_ = false;
};
} // namespace KCE
