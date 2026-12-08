#include "FlowFX/FlowFXMixingField.h"

#include <algorithm>
#include <cmath>

namespace FlowFX
{
	void MixingField::Clear() {
		m_Resolution = glm::uvec3(0u);
		m_Field.clear();
	}

	void MixingField::Begin(const glm::vec3& minBounds, const glm::vec3& maxBounds, const float meanParcelRadius) {
		if (!m_Settings.enabled) {
			Clear();
			return;
		}
		// One cell of margin so edge parcels' splats aren't clipped.
		m_CellSize = std::max(meanParcelRadius * std::max(m_Settings.cellSizeInRadii, 0.25f), 1e-3f);
		const glm::vec3 lo = minBounds - glm::vec3(m_CellSize);
		const glm::vec3 hi = maxBounds + glm::vec3(m_CellSize);
		const glm::vec3 extent = glm::max(hi - lo, glm::vec3(m_CellSize));

		const uint32_t maxResolution = std::max(m_Settings.maxResolution, 4u);
		const float longestAxis = std::max(std::max(extent.x, extent.y), extent.z);
		if (longestAxis / m_CellSize > static_cast<float>(maxResolution)) {
			m_CellSize = longestAxis / static_cast<float>(maxResolution);
		}

		m_Origin = lo;
		m_Resolution = glm::uvec3(
			std::min(maxResolution, static_cast<uint32_t>(std::ceil(extent.x / m_CellSize)) + 1u),
			std::min(maxResolution, static_cast<uint32_t>(std::ceil(extent.y / m_CellSize)) + 1u),
			std::min(maxResolution, static_cast<uint32_t>(std::ceil(extent.z / m_CellSize)) + 1u));
		m_Field.assign(static_cast<size_t>(m_Resolution.x) * m_Resolution.y * m_Resolution.z, 0.0f);
	}

	void MixingField::Splat(const glm::vec3& worldPosition, const float volume) {
		if (IsEmpty() || volume <= 0.0f) {
			return;
		}
		const glm::vec3 local = (worldPosition - m_Origin) / m_CellSize - glm::vec3(0.5f);
		const glm::vec3 base(std::floor(local.x), std::floor(local.y), std::floor(local.z));
		const glm::vec3 frac = local - base;
		for (int dz = 0; dz < 2; ++dz) {
			for (int dy = 0; dy < 2; ++dy) {
				for (int dx = 0; dx < 2; ++dx) {
					const int cx = static_cast<int>(base.x) + dx;
					const int cy = static_cast<int>(base.y) + dy;
					const int cz = static_cast<int>(base.z) + dz;
					if (cx < 0 || cy < 0 || cz < 0
						|| cx >= static_cast<int>(m_Resolution.x)
						|| cy >= static_cast<int>(m_Resolution.y)
						|| cz >= static_cast<int>(m_Resolution.z)) {
						continue;
					}
					const float wx = dx ? frac.x : 1.0f - frac.x;
					const float wy = dy ? frac.y : 1.0f - frac.y;
					const float wz = dz ? frac.z : 1.0f - frac.z;
					const size_t index = (static_cast<size_t>(cz) * m_Resolution.y + static_cast<size_t>(cy))
						* m_Resolution.x + static_cast<size_t>(cx);
					m_Field[index] += volume * wx * wy * wz;
				}
			}
		}
	}

	void MixingField::End() {
		if (IsEmpty()) {
			return;
		}
		const float cellVolume = m_CellSize * m_CellSize * m_CellSize;
		for (float& cell : m_Field) {
			// Overlapping parcels can overfill a cell; cap at 1.
			cell = std::min(cell / cellVolume, 1.0f);
		}
	}

	float MixingField::SampleVolumeFraction(const glm::vec3& worldPosition) const {
		if (IsEmpty()) {
			return 0.0f;
		}
		const glm::vec3 local = (worldPosition - m_Origin) / m_CellSize - glm::vec3(0.5f);
		const glm::vec3 base(std::floor(local.x), std::floor(local.y), std::floor(local.z));
		const glm::vec3 frac = local - base;
		float total = 0.0f;
		for (int dz = 0; dz < 2; ++dz) {
			for (int dy = 0; dy < 2; ++dy) {
				for (int dx = 0; dx < 2; ++dx) {
					const int cx = static_cast<int>(base.x) + dx;
					const int cy = static_cast<int>(base.y) + dy;
					const int cz = static_cast<int>(base.z) + dz;
					if (cx < 0 || cy < 0 || cz < 0
						|| cx >= static_cast<int>(m_Resolution.x)
						|| cy >= static_cast<int>(m_Resolution.y)
						|| cz >= static_cast<int>(m_Resolution.z)) {
						continue;
					}
					const float wx = dx ? frac.x : 1.0f - frac.x;
					const float wy = dy ? frac.y : 1.0f - frac.y;
					const float wz = dz ? frac.z : 1.0f - frac.z;
					const size_t index = (static_cast<size_t>(cz) * m_Resolution.y + static_cast<size_t>(cy))
						* m_Resolution.x + static_cast<size_t>(cx);
					total += m_Field[index] * wx * wy * wz;
				}
			}
		}
		return std::clamp(total, 0.0f, 1.0f);
	}

	float MixingField::SampleExposure(const glm::vec3& worldPosition) const {
		if (IsEmpty() || !m_Settings.enabled) {
			return 1.0f;
		}
		const float volumeFraction = SampleVolumeFraction(worldPosition);
		const float exposure = std::pow(std::max(1.0f - volumeFraction, 0.0f),
			std::max(m_Settings.shieldingExponent, 0.0f));
		return std::clamp(exposure, std::clamp(m_Settings.minimumExposure, 1e-3f, 1.0f), 1.0f);
	}
}
