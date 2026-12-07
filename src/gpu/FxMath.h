#pragma once

#include <glm/vec3.hpp>
#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>
#include <glm/geometric.hpp>
#include <glm/common.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace eqgfx::gpu {

/**
 * @brief Clamps a value to the range [0, 1].
 *
 * @param value The value to clamp
 *
 * @return float The clamped value
 */
inline float Clamp01(float value)
{
	return std::clamp(value, 0.0f, 1.0f);
}

/**
 * @brief Hermite smoothstep over [0, 1].
 *
 * @param value The input; it is clamped to [0, 1] first
 *
 * @return float 0 at 0 and 1 at 1, with zero slope at both ends
 */
inline float SmoothStep01(float value)
{
	value = Clamp01(value);
	return value * value * (3.0f - 2.0f * value);
}

/**
 * @brief Hermite smoothstep between two edges.
 *
 * @param lowEdge The input at which the result starts rising from 0
 * @param highEdge The input at which the result reaches 1
 * @param value The input
 *
 * @return float The smoothed position of value between the edges, or a hard
 * step at highEdge when the edges are equal or reversed
 */
inline float SmoothStepRange(float lowEdge, float highEdge, float value)
{
	if (highEdge <= lowEdge)
		return value >= highEdge ? 1.0f : 0.0f;
	return SmoothStep01((value - lowEdge) / (highEdge - lowEdge));
}

/**
 * @brief Linear interpolation between two scalars.
 *
 * @param from The value at fraction 0
 * @param to The value at fraction 1
 * @param fraction The interpolation fraction; it is not clamped
 *
 * @return float The interpolated value
 */
inline float Lerp(float from, float to, float fraction)
{
	return from + (to - from) * fraction;
}

/**
 * @brief Linear interpolation between two vectors.
 *
 * @param from The vector at fraction 0
 * @param to The vector at fraction 1
 * @param fraction The interpolation fraction; it is not clamped
 *
 * @return glm::vec3 The interpolated vector
 */
inline glm::vec3 Lerp(const glm::vec3& from, const glm::vec3& to, float fraction)
{
	return from + (to - from) * fraction;
}

/**
 * @brief Normalizes a vector, or returns a fallback when it is too short to have a direction.
 *
 * @param vector The vector to normalize
 * @param fallback The result when the length is not greater than minLength, or is NaN
 * @param minLength The shortest length that is still normalized
 *
 * @return glm::vec3 The unit vector, or fallback
 */
inline glm::vec3 Normalize(const glm::vec3& vector, const glm::vec3& fallback, float minLength = 1e-6f)
{
	const float length = glm::length(vector);
	if (!(length > minLength))
		return fallback;
	return vector * (1.0f / length);
}

/**
 * @brief Finds a unit vector perpendicular to a direction.
 *
 * @param direction The direction; it need not be unit length
 *
 * @return glm::vec3 A unit vector perpendicular to direction, or +X when direction is degenerate
 */
inline glm::vec3 AnyPerpendicular(const glm::vec3& direction)
{
	const glm::vec3 reference = std::fabs(direction.z) < 0.9f ? glm::vec3{ 0.0f, 0.0f, 1.0f } : glm::vec3{ 1.0f, 0.0f, 0.0f };
	return Normalize(glm::cross(direction, reference), glm::vec3{ 1.0f, 0.0f, 0.0f });
}

/**
 * @brief Writes a vector into a three-float array.
 *
 * @param vector The vector to write
 * @param destination The array that receives x, y and z
 */
inline void CopyToArray(const glm::vec3& vector, float* destination)
{
	destination[0] = vector.x;
	destination[1] = vector.y;
	destination[2] = vector.z;
}

/**
 * @brief Advances a fractional accumulator by a rate and removes the whole ticks it reached.
 *
 * @param accumulator The running count; it keeps the fractional remainder
 * @param ratePerSecond The number of ticks one second produces
 * @param deltaSeconds The elapsed time
 *
 * @return float The number of whole ticks to run now
 */
inline float TakeWholeTicks(float& accumulator, float ratePerSecond, float deltaSeconds)
{
	accumulator += ratePerSecond * deltaSeconds;
	const float wholeTicks = std::floor(accumulator);
	accumulator -= wholeTicks;
	return wholeTicks;
}

/**
 * @brief Mixes the bits of a 32-bit value (lowbias32 integer hash).
 *
 * @param value The value to hash
 *
 * @return uint32_t The hashed value
 */
inline uint32_t Hash(uint32_t value)
{
	value ^= value >> 16;
	value *= 0x7feb352du;
	value ^= value >> 15;
	value *= 0x846ca68bu;
	value ^= value >> 16;
	return value;
}

/**
 * @brief Hashes a value to a float in [0, 1).
 *
 * @param value The value to hash
 *
 * @return float A deterministic value in [0, 1)
 */
inline float HashToUnit(uint32_t value)
{
	return static_cast<float>(Hash(value) & 0xFFFFFFu) / 16777216.0f;
}

/**
 * @brief Deterministic random value from a seed and three keys.
 *
 * The same inputs always give the same result.
 *
 * @param seed The stream seed
 * @param firstKey The first key, such as an element index
 * @param secondKey The second key, such as a sub-element index
 * @param thirdKey The third key, such as a property index
 *
 * @return float A value in [0, 1)
 */
inline float SeededRandom(uint32_t seed, uint32_t firstKey, uint32_t secondKey, uint32_t thirdKey)
{
	return HashToUnit(seed ^ Hash(firstKey * 0x9E3779B9u ^ Hash(secondKey * 0x85EBCA6Bu ^ Hash(thirdKey + 0x27D4EB2Fu))));
}

/**
 * @brief Xorshift32 pseudo-random generator that owns its state.
 *
 * A given seed always produces the same sequence.
 */
struct XorShiftRng
{
	uint32_t state = 1u;

	/**
	 * @brief Advances the generator.
	 *
	 * @return float The next value in [0, 1)
	 */
	float Next()
	{
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		return static_cast<float>(state & 0xFFFFFF) / 16777216.0f;
	}

	/**
	 * @brief Advances the generator and scales the result to a range.
	 *
	 * @param low The lower bound of the result
	 * @param high The upper bound of the result
	 *
	 * @return float A value in [low, high)
	 */
	float Range(float low, float high)
	{
		return low + (high - low) * Next();
	}
};

} // namespace eqgfx::gpu
