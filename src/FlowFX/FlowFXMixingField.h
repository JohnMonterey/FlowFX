#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// Coarse grid of smoke volume fraction (phi). Entrainment is scaled by (1 - phi)
// so parcels inside a dense cloud don't mix with their own neighbours; without
// this, total parcel surface grows as N^(1/3) and dense smoke dissolves too fast.
namespace FlowFX
{
	struct MixingFieldSettings {
		bool enabled = true;
		// Cell size in mean parcel radii. Too large washes phi out; too small and
		// a lone parcel reads as phi = 1.
		float cellSizeInRadii = 2.0f;
		// Per-axis cap. Rebuilt every substep, so cost is roughly resolution^3.
		uint32_t maxResolution = 48u;
		// Exponent on (1 - phi). Values above 1 make dense smoke linger longer.
		float shieldingExponent = 1.0f;
		// Floor on exposure. Must stay above zero or shielded parcels never dilute.
		float minimumExposure = 0.08f;
	};

	class MixingField {
	public:
		void Configure(const MixingFieldSettings& settings) { m_Settings = settings; }
		const MixingFieldSettings& Settings() const { return m_Settings; }

		void Clear();
		// Sizes and zeroes the grid for the given bounds.
		void Begin(const glm::vec3& minBounds, const glm::vec3& maxBounds, float meanParcelRadius);
		// Trilinear splat of one parcel's volume.
		void Splat(const glm::vec3& worldPosition, float volume);
		void End();

		// Smoke volume fraction at a point, 0..1.
		float SampleVolumeFraction(const glm::vec3& worldPosition) const;
		// (1 - phi)^exponent, clamped to minimumExposure. Multiplies entrainment.
		float SampleExposure(const glm::vec3& worldPosition) const;

		bool IsEmpty() const { return m_Resolution.x == 0u; }
		glm::uvec3 Resolution() const { return m_Resolution; }
		float CellSize() const { return m_CellSize; }

	private:
		MixingFieldSettings m_Settings{};
		glm::uvec3 m_Resolution = glm::uvec3(0u);
		glm::vec3 m_Origin = glm::vec3(0.0f);
		float m_CellSize = 0.1f;
		std::vector<float> m_Field;
	};
}
