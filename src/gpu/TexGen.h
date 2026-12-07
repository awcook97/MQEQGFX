#pragma once

#include "FxMath.h"
#include "../model/dds.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace eqgfx::gpu {

/**
 * @brief Creates a blank RGBA8 image.
 *
 * @param width The width in pixels
 * @param height The height in pixels
 *
 * @return dds::Image An image with every pixel set to transparent black
 */
inline dds::Image MakeRgbaImage(uint32_t width, uint32_t height)
{
	dds::Image image;
	image.width = width;
	image.height = height;
	image.format = dds::Image::RGBA8;
	image.rowPitch = width * 4;
	image.pixels.assign(static_cast<size_t>(width) * height * 4, 0);
	return image;
}

/**
 * @brief Writes one pixel of an RGBA8 image.
 *
 * @param image The image to write into
 * @param x The pixel column
 * @param y The pixel row
 * @param color The red, green and blue channels in [0, 1]; values outside are clamped
 * @param alpha The alpha channel in [0, 1]; values outside are clamped
 */
inline void PutPixel(dds::Image& image, uint32_t x, uint32_t y, const glm::vec3& color, float alpha)
{
	uint8_t* pixel = image.pixels.data() + static_cast<size_t>(y) * image.rowPitch + static_cast<size_t>(x) * 4;
	pixel[0] = static_cast<uint8_t>(Clamp01(color.x) * 255.0f + 0.5f);
	pixel[1] = static_cast<uint8_t>(Clamp01(color.y) * 255.0f + 0.5f);
	pixel[2] = static_cast<uint8_t>(Clamp01(color.z) * 255.0f + 0.5f);
	pixel[3] = static_cast<uint8_t>(Clamp01(alpha) * 255.0f + 0.5f);
}

/**
 * @brief Random value at an integer point of a tiling noise lattice.
 *
 * @param x The lattice column; it is wrapped into [0, periodX)
 * @param y The lattice row; it is wrapped into [0, periodY)
 * @param periodX The number of columns before the lattice repeats
 * @param periodY The number of rows before the lattice repeats
 * @param seed The noise seed
 *
 * @return float A value in [0, 1)
 */
inline float LatticeValue(int x, int y, int periodX, int periodY, uint32_t seed)
{
	x = ((x % periodX) + periodX) % periodX;
	y = ((y % periodY) + periodY) % periodY;
	return HashToUnit(static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u ^ Hash(seed));
}

/**
 * @brief Tiling 2D value noise, smoothly interpolated between lattice points.
 *
 * @param x The horizontal position in lattice units
 * @param y The vertical position in lattice units
 * @param periodX The number of lattice columns before the noise repeats
 * @param periodY The number of lattice rows before the noise repeats
 * @param seed The noise seed
 *
 * @return float A value in [0, 1)
 */
inline float ValueNoise(float x, float y, int periodX, int periodY, uint32_t seed)
{
	const float floorX = std::floor(x);
	const float floorY = std::floor(y);
	const int cellX = static_cast<int>(floorX);
	const int cellY = static_cast<int>(floorY);
	float blendX = x - floorX;
	float blendY = y - floorY;
	blendX = blendX * blendX * (3.0f - 2.0f * blendX);
	blendY = blendY * blendY * (3.0f - 2.0f * blendY);
	const float topLeft = LatticeValue(cellX, cellY, periodX, periodY, seed);
	const float topRight = LatticeValue(cellX + 1, cellY, periodX, periodY, seed);
	const float bottomLeft = LatticeValue(cellX, cellY + 1, periodX, periodY, seed);
	const float bottomRight = LatticeValue(cellX + 1, cellY + 1, periodX, periodY, seed);
	const float top = topLeft + (topRight - topLeft) * blendX;
	const float bottom = bottomLeft + (bottomRight - bottomLeft) * blendX;
	return top + (bottom - top) * blendY;
}

/**
 * @brief Tiling fractal noise: octaves of value noise at doubling frequency and halving weight.
 *
 * @param u The horizontal texture coordinate in [0, 1]
 * @param v The vertical texture coordinate in [0, 1]
 * @param periodX The lattice columns of the first octave
 * @param periodY The lattice rows of the first octave
 * @param seed The noise seed; each octave offsets it
 * @param octaves The number of octaves to sum
 *
 * @return float The weighted average of the octaves, in [0, 1)
 */
inline float FractalNoise(float u, float v, int periodX, int periodY, uint32_t seed, int octaves)
{
	float sum = 0.0f;
	float weight = 0.5f;
	float totalWeight = 0.0f;
	for (int octave = 0; octave < octaves; ++octave)
	{
		const int octavePeriodX = periodX << octave;
		const int octavePeriodY = periodY << octave;
		sum += weight * ValueNoise(u * static_cast<float>(octavePeriodX), v * static_cast<float>(octavePeriodY),
			octavePeriodX, octavePeriodY, seed + static_cast<uint32_t>(octave) * 1013u);
		totalWeight += weight;
		weight *= 0.5f;
	}
	return totalWeight > 0.0f ? sum / totalWeight : 0.0f;
}

} // namespace eqgfx::gpu
