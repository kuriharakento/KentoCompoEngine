#include "Animator.h"

#include <algorithm>
#include <cmath>

#include "math/MatrixFunc.h"
#include "time/TimeManager.h"

namespace KCE
{
namespace
{
/**
 * @brief クリップの時刻を進める。
 * @return まだ続くなら true。ループしないクリップが終わったら false
 */
bool AdvanceClipTime(const AnimationClip& clip, bool isLooping, float deltaTime, float& time)
{
	time += deltaTime;
	if (time < clip.duration)
	{
		return true;
	}
	// 長さ0のクリップで割ると壊れるので、その場に留める
	if (isLooping && clip.duration > 0.0f)
	{
		time = std::fmod(time, clip.duration);
		return true;
	}
	time = clip.duration;
	return isLooping;
}
} // namespace

void Animator::Initialize(const Skeleton* skeleton)
{
	skeleton_ = skeleton;

	if (skeleton_)
	{
		size_t boneCount = skeleton_->bones.size();
		localPose_.localBoneMatrices.resize(boneCount);
		localPose_.globalBoneMatrices.resize(boneCount);
		localPose_.finalBoneMatrices.resize(boneCount);
		localPose_.computedBones.resize(boneCount);
		// 切り替えの最中に確保が走らないよう、先に用意しておく
		localPose_.layerTransforms.reserve(boneCount);
		localPose_.blendedTransforms.reserve(boneCount);

		// 初期化：単位行列
		for (size_t i = 0; i < boneCount; ++i)
		{
			localPose_.localBoneMatrices[i] = MakeIdentity4x4();
			localPose_.globalBoneMatrices[i] = MakeIdentity4x4();
			localPose_.finalBoneMatrices[i] = MakeIdentity4x4();
		}
	}

	worldMatrix_ = MakeIdentity4x4();

	// モデルを差し替えたときに、古いスケルトン用のクリップを引きずらない
	currentClip_ = nullptr;
	currentTime_ = 0.0f;
	isPlaying_ = false;
	sharedPose_ = nullptr;
	ClearFade();
}

void Animator::Update(float deltaTime)
{
	// 短いクリップが先に終わっても、切り替えは最後まで進める
	if ((!isPlaying_ && !IsFading()) || !currentClip_ || !skeleton_)
	{
		return;
	}

	if (isPlaying_)
	{
		isPlaying_ = AdvanceClipTime(*currentClip_, isLooping_, deltaTime * playbackSpeed_, currentTime_);
	}
	UpdateFade(deltaTime);

	// 終了したポーズは次のフレーム以降も残すため、Animator 自身の領域へ計算する
	CalculateBoneTransforms(isPlaying_);
}

void Animator::Seek(float time)
{
	if (!currentClip_ || !skeleton_)
	{
		return;
	}
	ClearFade();
	currentTime_ = std::clamp(time, 0.0f, currentClip_->duration);
	// 共有ポーズは時刻を丸めるので、スクラブでは自分の領域へ正確に計算する
	CalculateBoneTransforms(false);
}

void Animator::PlayAnimation(const AnimationClip* clip, bool loop, float fadeSec)
{
	// 既に同じアニメーションを再生中の場合はリセットしない
	if (currentClip_ == clip && isPlaying_ && isLooping_ == loop)
	{
		return;
	}
	RestartAnimation(clip, loop, fadeSec);
}

void Animator::RestartAnimation(const AnimationClip* clip, bool loop, float fadeSec)
{
	if (clip && currentClip_ && fadeSec > 0.0f)
	{
		BeginFade(fadeSec);
	}
	else
	{
		ClearFade();
	}

	currentClip_ = clip;
	currentTime_ = 0.0f;
	isPlaying_ = true;
	isLooping_ = loop;

	if (currentClip_)
	{
		CalculateBoneTransforms(isPlaying_);
	}
}

void Animator::BeginFade(float fadeSec)
{
	// 切り替えの途中で割り込まれたら、今見えている重みをそのまま引き継ぐ。姿勢が飛ばない
	const float currentWeight = GetFadeRatio();
	for (uint32_t i = 0; i < fadingLayerCount_; ++i)
	{
		fadingLayers_[i].startWeight *= 1.0f - currentWeight;
	}

	// まだ見えていない動きは残さない。同じフレームに2回切り替えたときに起きる
	if (currentWeight > 0.0f)
	{
		uint32_t destination = fadingLayerCount_;
		if (fadingLayerCount_ < kMaxFadingLayers)
		{
			++fadingLayerCount_;
		}
		else
		{
			// 枠が足りなければ、一番薄いものを捨てる
			destination = 0;
			for (uint32_t i = 1; i < kMaxFadingLayers; ++i)
			{
				if (fadingLayers_[i].startWeight < fadingLayers_[destination].startWeight)
				{
					destination = i;
				}
			}
		}
		fadingLayers_[destination] = {
			currentClip_, currentTime_, isPlaying_ ? playbackSpeed_ : 0.0f, isLooping_, currentWeight
		};
	}

	// 捨てた分だけ合計が減るので、1に戻しておく
	float totalWeight = 0.0f;
	for (uint32_t i = 0; i < fadingLayerCount_; ++i)
	{
		totalWeight += fadingLayers_[i].startWeight;
	}
	if (totalWeight <= 0.0f)
	{
		ClearFade();
		return;
	}
	for (uint32_t i = 0; i < fadingLayerCount_; ++i)
	{
		fadingLayers_[i].startWeight /= totalWeight;
	}
	fadeDuration_ = fadeSec;
	fadeElapsed_ = 0.0f;
}

void Animator::UpdateFade(float deltaTime)
{
	if (!IsFading())
	{
		return;
	}
	fadeElapsed_ += deltaTime;
	if (fadeElapsed_ >= fadeDuration_)
	{
		ClearFade();
		return;
	}
	for (uint32_t i = 0; i < fadingLayerCount_; ++i)
	{
		FadingLayer& layer = fadingLayers_[i];
		AdvanceClipTime(*layer.clip, layer.isLooping, deltaTime * layer.playbackSpeed, layer.time);
	}
}

void Animator::ClearFade()
{
	fadingLayerCount_ = 0;
	fadeDuration_ = 0.0f;
	fadeElapsed_ = 0.0f;
}

float Animator::GetFadeRatio() const
{
	if (!IsFading())
	{
		return 1.0f;
	}
	return std::clamp(fadeElapsed_ / fadeDuration_, 0.0f, 1.0f);
}

void Animator::StopAnimation()
{
	ClearFade();
	isPlaying_ = false;
	currentTime_ = 0.0f;

	// 停止した瞬間に見た目もリセットする
	if (currentClip_ && skeleton_)
	{
		CalculateBoneTransforms(false);
	}
}

void Animator::SetPoseSharingEnabled(bool enabled)
{
	if (poseSharingEnabled_ == enabled)
	{
		return;
	}
	poseSharingEnabled_ = enabled;
	if (!enabled && sharedPose_)
	{
		localPose_ = *sharedPose_;
		sharedPose_ = nullptr;
	}
}

void Animator::SetPoseQuantizationInterval(float intervalSeconds)
{
	poseQuantizationInterval_ = (std::max)(0.0f, intervalSeconds);
}

const std::vector<Matrix4x4>& Animator::GetFinalBoneMatrices() const
{
	return GetActivePose().finalBoneMatrices;
}

Matrix4x4 Animator::GetBoneWorldMatrix(const std::string& boneName) const
{
	if (!skeleton_)
	{
		return MakeIdentity4x4();
	}

	int32_t boneIndex = skeleton_->GetBoneIndex(boneName);
	const std::vector<Matrix4x4>& globalBoneMatrices = GetActivePose().globalBoneMatrices;
	if (boneIndex < 0 || boneIndex >= static_cast<int32_t>(globalBoneMatrices.size()))
	{
		return MakeIdentity4x4();
	}

	return Multiply(globalBoneMatrices[boneIndex], worldMatrix_);
}

Matrix4x4 Animator::GetBoneWorldMatrix(uint32_t boneIndex) const
{
	const std::vector<Matrix4x4>& globalBoneMatrices = GetActivePose().globalBoneMatrices;
	if (boneIndex >= globalBoneMatrices.size())
	{
		return MakeIdentity4x4();
	}

	return Multiply(globalBoneMatrices[boneIndex], worldMatrix_);
}

void Animator::CalculateBoneTransforms(bool allowSharing)
{
	if (!skeleton_ || !currentClip_)
	{
		return;
	}

	AnimationPoseCache& cache = AnimationPoseCache::GetInstance();
	// 切り替え中のポーズはほぼ誰とも一致しない。キャッシュの枠を増やすだけなので共有しない
	if (poseSharingEnabled_ && allowSharing && !IsFading())
	{
		const AnimationPoseKey key = MakePoseKey(true);
		const uint64_t frame = TimeManager::GetInstance().GetFrameCount();
		sharedPose_ = &cache.FindOrCreate(key, frame);
		sharedPoseFrame_ = frame;
		return;
	}
	sharedPose_ = nullptr;
	cache.Evaluate(MakePoseKey(false), localPose_);
}

AnimationPoseKey Animator::MakePoseKey(bool quantizeTime) const
{
	float sampleTime = currentTime_;
	if (quantizeTime && poseQuantizationInterval_ > 0.0f)
	{
		sampleTime = std::round(sampleTime / poseQuantizationInterval_) * poseQuantizationInterval_;
	}
	AnimationPoseKey key;
	key.skeleton = skeleton_;
	const float currentWeight = GetFadeRatio();
	key.layerCount = 1 + fadingLayerCount_;
	key.layers[0] = { currentClip_, sampleTime, currentWeight };
	for (uint32_t i = 0; i < fadingLayerCount_; ++i)
	{
		const FadingLayer& layer = fadingLayers_[i];
		key.layers[i + 1] = { layer.clip, layer.time, layer.startWeight * (1.0f - currentWeight) };
	}
	return key;
}

const AnimationPose& Animator::GetActivePose() const
{
	if (!sharedPose_)
	{
		return localPose_;
	}
	// 更新されなかったフレームに描かれると、共有の枠は別のポーズに使い回されているかもしれない。
	// そのときは自分の領域へ計算し直して、以降はそれを使う
	if (sharedPoseFrame_ != TimeManager::GetInstance().GetFrameCount())
	{
		AnimationPoseCache::GetInstance().Evaluate(MakePoseKey(false), localPose_);
		sharedPose_ = nullptr;
		return localPose_;
	}
	return *sharedPose_;
}
} // namespace KCE
