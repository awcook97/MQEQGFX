#pragma once

#include <glm/vec3.hpp>

namespace eqlib { class CCamera; class CRender; }

namespace eqgfx::gpu {

bool BuildViewProj(float outViewProj[16], float outCamPos[3],
	float outCamRight[3], float outCamUp[3]);

/**
 * @brief Reads the current camera position in world x, y, z order.
 *
 * @param outPosition Receives the camera position
 *
 * @return bool True when a camera exists and its position is finite
 */
bool CameraPosition(glm::vec3& outPosition);

} // namespace eqgfx::gpu
