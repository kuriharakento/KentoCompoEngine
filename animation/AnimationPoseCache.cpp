#include "animation/AnimationPoseCache.h"

#include <algorithm>
#include <cmath>

#include "math/MatrixFunc.h"
#include "math/Quaternion.h"

namespace KCE
{
namespace
{
template <typename T>
uint32_t FindKeyIndex(const std::vector<AnimationKey<T>>& keys, float time)
{
	for (uint32_t i = 0; i + 1 < keys.size(); ++i)
	{
		if (time < keys[i + 1].time)
		{
			return i;
		}
	}
	return static_cast<uint32_t>(keys.size() - 2);
}

/** @brief キーの間の割合。範囲の外では端のキーで止めて、姿勢が行き過ぎるのを防ぐ */
float CalculateKeyFactor(float startTime, float endTime, float time)
{
	const float duration = endTime - startTime;
	if (duration <= 0.0f)
	{
		return 1.0f;
	}
	return std::clamp((time - startTime) / duration, 0.0f, 1.0f);
}

Vector3 LerpVector(const Vector3& start, const Vector3& end, float factor)
{
	return {
		start.x + factor * (end.x - start.x),
		start.y + factor * (end.y - start.y),
		start.z + factor * (end.z - start.z),
	};
}

Vector3 InterpolateVector(const std::vector<AnimationKey<Vector3>>& keys, float time)
{
	if (keys.size() == 1)
	{
		return keys[0].value;
	}
	const uint32_t index = FindKeyIndex(keys, time);
	const uint32_t nextIndex = index + 1;
	if (nextIndex >= keys.size())
	{
		return keys.back().value;
	}
	const float factor = CalculateKeyFactor(keys[index].time, keys[nextIndex].time, time);
	return LerpVector(keys[index].value, keys[nextIndex].value, factor);
}

Quaternion InterpolateRotation(const std::vector<AnimationKey<Quaternion>>& keys, float time)
{
	if (keys.size() == 1)
	{
		return keys[0].value;
	}
	const uint32_t index = FindKeyIndex(keys, time);
	const uint32_t nextIndex = index + 1;
	if (nextIndex >= keys.size())
	{
		return keys.back().value;
	}
	const float factor = CalculateKeyFactor(keys[index].time, keys[nextIndex].time, time);
	return Quaternion::Slerp(keys[index].value, keys[nextIndex].value, factor);
}

AnimationBoneTransform SampleChannel(const AnimationChannel& channel, float time)
{
	AnimationBoneTransform transform;
	if (!channel.positionKeys.empty())
	{
		transform.position = InterpolateVector(channel.positionKeys, time);
	}
	if (!channel.rotationKeys.empty())
	{
		transform.rotation = InterpolateRotation(channel.rotationKeys, time);
	}
	if (!channel.scaleKeys.empty())
	{
		transform.scale = InterpolateVector(channel.scaleKeys, time);
	}
	return transform;
}

Matrix4x4 ToLocalMatrix(const AnimationBoneTransform& transform)
{
	return Multiply(
		Multiply(MakeScaleMatrix(transform.scale), transform.rotation.ToMatrix()),
		MakeTranslateMatrix(transform.position));
}

/** @brief 骨の初期姿勢の行列を分解する。せん断と負の拡縮は無い前提 */
AnimationBoneTransform DecomposeLocalMatrix(const Matrix4x4& matrix)
{
	AnimationBoneTransform transform;
	transform.position = { matrix.m[3][0], matrix.m[3][1], matrix.m[3][2] };

	Matrix4x4 rotation = MakeIdentity4x4();
	float scales[3] = { 1.0f, 1.0f, 1.0f };
	for (int row = 0; row < 3; ++row)
	{
		scales[row] = std::sqrt(
			matrix.m[row][0] * matrix.m[row][0] +
			matrix.m[row][1] * matrix.m[row][1] +
			matrix.m[row][2] * matrix.m[row][2]);
		if (scales[row] <= 0.0f)
		{
			continue;
		}
		for (int column = 0; column < 3; ++column)
		{
			rotation.m[row][column] = matrix.m[row][column] / scales[row];
		}
	}
	transform.scale = { scales[0], scales[1], scales[2] };
	transform.rotation = Quaternion::FromMatrix(rotation);
	return transform;
}

bool IsValidBoneIndex(int32_t boneIndex, size_t boneCount)
{
	return boneIndex >= 0 && boneIndex < static_cast<int32_t>(boneCount);
}

/** @brief レイヤー1枚分のローカル行列を求める。混ぜないときはこっちだけで済ませる */
void EvaluateSingleLayer(const Skeleton& skeleton, const AnimationPoseLayer& layer, AnimationPose& destination)
{
	const size_t boneCount = skeleton.bones.size();
	for (size_t i = 0; i < boneCount; ++i)
	{
		destination.localBoneMatrices[i] = skeleton.bones[i].defaultLocalTransform;
	}
	for (const AnimationChannel& channel : layer.clip->channels)
	{
		if (IsValidBoneIndex(channel.boneIndex, boneCount))
		{
			destination.localBoneMatrices[channel.boneIndex] = ToLocalMatrix(SampleChannel(channel, layer.sampleTime));
		}
	}
}

/** @brief 複数のレイヤーを重みの比で混ぜて、ローカル行列を求める */
void EvaluateBlendedLayers(const Skeleton& skeleton, const AnimationPoseKey& key, AnimationPose& destination)
{
	const size_t boneCount = skeleton.bones.size();
	destination.layerTransforms.resize(boneCount);
	destination.blendedTransforms.resize(boneCount);

	float totalWeight = 0.0f;
	for (uint32_t layerIndex = 0; layerIndex < key.layerCount; ++layerIndex)
	{
		const AnimationPoseLayer& layer = key.layers[layerIndex];
		if (!layer.clip || layer.weight <= 0.0f)
		{
			continue;
		}

		// クリップに無い骨は初期姿勢として混ぜる
		for (size_t i = 0; i < boneCount; ++i)
		{
			destination.layerTransforms[i] = DecomposeLocalMatrix(skeleton.bones[i].defaultLocalTransform);
		}
		for (const AnimationChannel& channel : layer.clip->channels)
		{
			if (IsValidBoneIndex(channel.boneIndex, boneCount))
			{
				destination.layerTransforms[channel.boneIndex] = SampleChannel(channel, layer.sampleTime);
			}
		}

		// 1枚目はそのまま入れる。作業領域には前のフレームの値が残っている
		if (totalWeight <= 0.0f)
		{
			totalWeight = layer.weight;
			destination.blendedTransforms = destination.layerTransforms;
			continue;
		}

		// ここまでの合計に対する比で寄せていくと、最後に重みどおりの平均になる
		totalWeight += layer.weight;
		const float factor = layer.weight / totalWeight;
		for (size_t i = 0; i < boneCount; ++i)
		{
			AnimationBoneTransform& blended = destination.blendedTransforms[i];
			const AnimationBoneTransform& added = destination.layerTransforms[i];
			blended.position = LerpVector(blended.position, added.position, factor);
			blended.rotation = Quaternion::Slerp(blended.rotation, added.rotation, factor);
			blended.scale = LerpVector(blended.scale, added.scale, factor);
		}
	}

	if (totalWeight <= 0.0f)
	{
		EvaluateSingleLayer(skeleton, key.layers[0], destination);
		return;
	}
	for (size_t i = 0; i < boneCount; ++i)
	{
		destination.localBoneMatrices[i] = ToLocalMatrix(destination.blendedTransforms[i]);
	}
}
} // namespace

AnimationPoseCache& AnimationPoseCache::GetInstance()
{
	static AnimationPoseCache instance;
	return instance;
}

const AnimationPose& AnimationPoseCache::FindOrCreate(const AnimationPoseKey& key, uint64_t frameNumber)
{
	BeginFrame(frameNumber);
	Slot* freeSlot = nullptr;
	for (const std::unique_ptr<Slot>& slot : slots_)
	{
		if (slot->lastUsedFrame == currentFrame_)
		{
			if (KeysEqual(slot->key, key))
			{
				return slot->pose;
			}
		}
		else if (!freeSlot)
		{
			freeSlot = slot.get();
		}
	}

	if (!freeSlot)
	{
		slots_.push_back(std::make_unique<Slot>());
		freeSlot = slots_.back().get();
	}
	freeSlot->key = key;
	freeSlot->lastUsedFrame = currentFrame_;
	Evaluate(key, freeSlot->pose);
	++calculationCount_;
	++activePoseCount_;
	return freeSlot->pose;
}

void AnimationPoseCache::Evaluate(const AnimationPoseKey& key, AnimationPose& destination) const
{
	if (!key.skeleton || key.layerCount == 0 || !key.layers[0].clip)
	{
		return;
	}

	const Skeleton& skeleton = *key.skeleton;
	const size_t boneCount = skeleton.bones.size();
	destination.localBoneMatrices.resize(boneCount);
	destination.globalBoneMatrices.resize(boneCount);
	destination.finalBoneMatrices.resize(boneCount);
	destination.computedBones.resize(boneCount);
	std::fill(destination.computedBones.begin(), destination.computedBones.end(), uint8_t{ 0 });

	if (key.layerCount == 1)
	{
		EvaluateSingleLayer(skeleton, key.layers[0], destination);
	}
	else
	{
		EvaluateBlendedLayers(skeleton, key, destination);
	}

	auto computeGlobalTransform = [&](auto&& self, size_t boneIndex) -> void
	{
		if (destination.computedBones[boneIndex] != 0)
		{
			return;
		}
		const BoneInfo& bone = skeleton.bones[boneIndex];
		if (bone.parentIndex >= 0 && bone.parentIndex < static_cast<int32_t>(boneCount))
		{
			self(self, static_cast<size_t>(bone.parentIndex));
			destination.globalBoneMatrices[boneIndex] = Multiply(
				destination.localBoneMatrices[boneIndex], destination.globalBoneMatrices[bone.parentIndex]);
		}
		else
		{
			destination.globalBoneMatrices[boneIndex] = Multiply(
				destination.localBoneMatrices[boneIndex], skeleton.armatureTransform);
		}
		destination.computedBones[boneIndex] = 1;
	};

	for (size_t i = 0; i < boneCount; ++i)
	{
		computeGlobalTransform(computeGlobalTransform, i);
		destination.finalBoneMatrices[i] = Multiply(skeleton.bones[i].offsetMatrix, destination.globalBoneMatrices[i]);
	}
}

bool AnimationPoseCache::KeysEqual(const AnimationPoseKey& lhs, const AnimationPoseKey& rhs)
{
	if (lhs.skeleton != rhs.skeleton || lhs.layerCount != rhs.layerCount)
	{
		return false;
	}
	for (uint32_t i = 0; i < lhs.layerCount; ++i)
	{
		if (lhs.layers[i].clip != rhs.layers[i].clip ||
			lhs.layers[i].sampleTime != rhs.layers[i].sampleTime ||
			lhs.layers[i].weight != rhs.layers[i].weight)
		{
			return false;
		}
	}
	return true;
}

void AnimationPoseCache::BeginFrame(uint64_t frameNumber)
{
	if (hasCurrentFrame_ && currentFrame_ == frameNumber)
	{
		return;
	}
	currentFrame_ = frameNumber;
	hasCurrentFrame_ = true;
	calculationCount_ = 0;
	activePoseCount_ = 0;
}
} // namespace KCE
