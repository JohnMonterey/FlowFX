#pragma once

#include "FlowFX/FlowFXSystem.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// Turns simulated parcels into lit, sorted billboards: light-space self-shadowing,
// similarity-theory multiple scattering and a Henyey-Greenstein phase function.
namespace FlowFX
{
	struct RenderCamera {
		glm::vec3 position = glm::vec3(0.0f);
		glm::vec3 forward = glm::vec3(0.0f, 0.0f, -1.0f);
		// World-space planes; a parcel is kept if its sphere is inside all six.
		glm::vec4 frustumPlanes[6]{};
		bool useFrustumCulling = false;
	};

	struct RenderLight {
		// Direction the light travels, normalized.
		glm::vec3 direction = glm::vec3(0.0f, -1.0f, 0.0f);
		glm::vec3 color = glm::vec3(1.0f);
		// Irradiance at the smoke. The phase function is normalized, so
		// albedo * phase * irradiance gives radiance.
		float intensity = 1.0f;
		bool directional = true;
		glm::vec3 position = glm::vec3(0.0f);  // point lights only
		float range = 20.0f;                   // point lights only
		// Usually only the key light needs this; each shadow pass costs the same.
		bool castsVolumetricShadow = true;
	};

	struct RenderViewSettings {
		// Light-space column buffer resolution for self-shadowing.
		uint32_t shadowResolution = 128u;
		// Multiple scattering via similarity theory. The medium is reduced to an
		// equivalent isotropic one, omega' = omega (1 - g) / (1 - omega g), and
		// with s = sqrt(1 - omega') the diffuse reflectance is (1 - s) / (1 + s)
		// and diffuse light falls off as exp(-s * tau). 0 = single scattering only.
		float multipleScatteringStrength = 1.0f;

		// Ambient (sky/bounce) radiance. Should come from the scene's sky.
		glm::vec3 ambientColor = glm::vec3(0.0f);
		// How much the key-light shadow occludes the ambient term.
		float ambientOcclusionStrength = 0.6f;

		// Volumetric AO from the solver's crowding field: parcels buried in a
		// bank see less sky. 0 disables.
		float crowdingOcclusionStrength = 0.85f;

		// Beer-powder term: darkens thin wisps on the lit side, since they have
		// too little material to scatter light back out. Direct light only.
		float powderStrength = 0.6f;
		// Scale on the black-body glow of incandescent soot.
		float incandescenceScale = 1.0f;
		// s. Temporal smoothing of self-shadowing to remove sparkle.
		float shadowSmoothingTime = 0.08f;
		float minimumOpacity = 0.003f;
		// Squash factor along up for grounded parcels.
		float groundedFlatten = 0.45f;
	};

	// Light-space depth map of the smoke for per-pixel shadow lookups. Making
	// the shadow a function of position rather than of the parcel hides the
	// seams between overlapping billboards.
	//
	// Each column along the light stores optical depth plus the mean and spread
	// of its depth; sampling treats the column as a uniform slab.
	class ShadowVolume {
	public:
		bool IsEmpty() const { return m_Resolution == 0u; }

		// Optical depth between the light and `worldPosition`.
		float SampleOpticalDepth(const glm::vec3& worldPosition) const;

		// Called by RenderView::Build.
		void Build(const class System& system, const glm::vec3& lightDirection, uint32_t resolution);

		const glm::vec3& Axis() const { return m_Axis; }
		uint32_t Resolution() const { return m_Resolution; }

	private:
		float SampleBilinear(const std::vector<float>& field, const glm::vec2& lightSpaceXY) const;

		glm::vec3 m_Axis = glm::vec3(0.0f, -1.0f, 0.0f);
		glm::vec3 m_Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
		glm::vec3 m_Bitangent = glm::vec3(0.0f, 0.0f, 1.0f);
		glm::vec2 m_Origin = glm::vec2(0.0f);
		float m_CellSize = 0.1f;
		uint32_t m_Resolution = 0u;
		// Extinction-weighted moments rather than min/max depth: empty cells
		// contribute zero, so bilinear filtering at the smoke edge stays smooth.
		std::vector<float> m_OpticalDepth;  // sum of extinction
		std::vector<float> m_DepthMoment1;  // sum of extinction * depth
		std::vector<float> m_DepthMoment2;  // sum of extinction * depth^2
	};

	// Camera-facing billboard, laid out for direct upload. Colors are
	// premultiplied; blend with (ONE, ONE_MINUS_SRC_ALPHA).
	struct BillboardInstance {
		glm::vec4 positionRadius = glm::vec4(0.0f);   // xyz world, w radius (m)
		// Unshadowed single-scatter radiance times opacity. The shader applies
		// the per-pixel shadow from the ShadowVolume.
		glm::vec4 scatter = glm::vec4(0.0f);          // rgb premultiplied, a opacity
		// Multiple-scatter + ambient + emissive radiance times opacity. The
		// shader multiplies rgb by exp(-w * shadowOpticalDepth) and AO, where
		// w is the material's diffusion coefficient s = sqrt(1 - omega').
		glm::vec4 ambient = glm::vec4(0.0f);
		// x: billboard roll (rad)
		// y: flatten factor, 1 = spherical, <1 = squashed onto the ground
		// z: 0..1 age fraction, for texture selection / erosion
		// w: soft-particle fade distance (m)
		glm::vec4 params = glm::vec4(0.0f);
	};

	struct RenderViewStats {
		size_t candidateCount = 0u;
		size_t visibleCount = 0u;
		size_t culledByFrustum = 0u;
		size_t culledByOpacity = 0u;
		float buildMilliseconds = 0.0f;
	};

	// Builds and owns the per-frame draw list. Keep it alive alongside the
	// System so buffers are reused.
	class RenderView {
	public:
		RenderViewSettings settings{};

		// Runs self-shadowing, lighting and the depth sort. `system` is non-const
		// because per-parcel transmittance is cached back into the pool.
		void Build(System& system, const RenderCamera& camera,
			const std::vector<RenderLight>& lights, float deltaTime);

		// Sorted back to front.
		const std::vector<BillboardInstance>& Billboards() const { return m_Billboards; }
		// Sample at the pixel's world position, not the parcel centre.
		const ShadowVolume& Shadows() const { return m_ShadowVolume; }
		const RenderViewStats& Stats() const { return m_Stats; }

		// World-space bounds of the visible smoke.
		glm::vec3 BoundsMin() const { return m_BoundsMin; }
		glm::vec3 BoundsMax() const { return m_BoundsMax; }

	private:
		void BuildShadows(System& system, const RenderLight& light, float deltaTime);
		void SortBackToFront(const glm::vec3& cameraPosition);

		std::vector<BillboardInstance> m_Billboards;
		// Radix sort scratch (two 16-bit passes).
		std::vector<uint32_t> m_SortKeys;
		std::vector<uint32_t> m_SortIndices;
		std::vector<uint32_t> m_SortKeysScratch;
		std::vector<uint32_t> m_SortIndicesScratch;
		std::vector<uint32_t> m_Histogram;
		std::vector<BillboardInstance> m_SortedBillboards;   // swapped with m_Billboards
		// Per-parcel self-shadowing.
		std::vector<float> m_ShadowColumns;
		std::vector<uint32_t> m_ShadowOrder;
		std::vector<float> m_ShadowDepths;
		ShadowVolume m_ShadowVolume;

		RenderViewStats m_Stats{};
		glm::vec3 m_BoundsMin = glm::vec3(0.0f);
		glm::vec3 m_BoundsMax = glm::vec3(0.0f);
	};

	// Henyey-Greenstein phase function, normalized over the sphere. `cosTheta`
	// is between the light travel direction and the view direction.
	inline float HenyeyGreenstein(const float cosTheta, const float g) {
		const float gg = glm::clamp(g, -0.95f, 0.95f);
		const float denominator = 1.0f + gg * gg - 2.0f * gg * cosTheta;
		return (1.0f - gg * gg) / (4.0f * glm::pi<float>() * std::max(denominator, 1e-4f) * std::sqrt(std::max(denominator, 1e-4f)));
	}
}
