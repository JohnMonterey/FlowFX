#pragma once

#include "FlowFX/FlowFXConstants.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// Dense-gas ground layer: a 2D shallow-water depth field for smoke resting on the
// ground. The layer accelerates as dU/dt = -grad(g' * h), with reduced gravity
// g' = g * (rho_layer - rho_air) / rho_air, and front speed capped at
// Fr * sqrt(g' * h) (Benjamin 1968).
namespace FlowFX
{
	struct GroundLayerSettings {
		bool enabled = true;
		// Depth field cell size, m.
		float cellSize = 0.25f;
		// Max grid cells per axis. If the grounded parcels outgrow it, the cell size grows instead.
		uint32_t maxResolution = 192u;
		// Front Froude number. 1.19 is Benjamin's energy-conserving value.
		float frontFroudeNumber = 1.19f;
		// Temporal smoothing time for the depth field, s. Stops flicker from the splats.
		float smoothingTime = 0.12f;
		// Horizontal velocity damping for parcels in contact, 1/s.
		float bottomFriction = 1.6f;
		// Depth below which a cell counts as empty, m.
		float minimumDepth = 0.002f;
	};

	// Rebuilt each frame from parcels in ground contact and queried by the ground force module.
	class GroundLayer {
	public:
		void Configure(const GroundLayerSettings& settings) { m_Settings = settings; }
		const GroundLayerSettings& Settings() const { return m_Settings; }

		void Clear();

		// Starts an accumulation pass over the given bounds in the ground plane's
		// tangent axes. Must be called before Splat().
		void BeginAccumulate(const glm::vec2& minBounds, const glm::vec2& maxBounds);

		// volume in m^3. excessDensity is parcel density minus ambient and may be
		// negative once a parcel has become buoyant.
		void Splat(const glm::vec2& planarPosition, float volume, float excessDensity, float ambientDensity);

		// Converts splatted volume to depth, computes the head g'*h and blends with the previous frame.
		void EndAccumulate(float deltaTime);

		// Layer depth, m. Zero outside the field.
		float SampleDepth(const glm::vec2& planarPosition) const;

		// Reduced gravity g', m/s^2.
		float SampleReducedGravity(const glm::vec2& planarPosition) const;

		// -grad(g'*h) in the ground plane's tangent basis.
		glm::vec2 SampleSlumpAcceleration(const glm::vec2& planarPosition) const;

		// Fr*sqrt(g'*h), m/s.
		float SampleFrontSpeed(const glm::vec2& planarPosition) const;

		// Layer bulk density, kg/m^3: rho_layer = rho_a (1 + g'/g).
		// Parcels inside the pool are weighed against this rather than the air,
		// so new fog floats on an existing pool and the layer deepens.
		float SampleLayerDensity(const glm::vec2& planarPosition, float ambientDensity) const;

		bool IsEmpty() const { return m_Width == 0u || m_Height == 0u; }
		uint32_t Width() const { return m_Width; }
		uint32_t Height() const { return m_Height; }
		float CellSize() const { return m_CellSize; }
		glm::vec2 Origin() const { return m_Origin; }
		// Total volume in the layer, m^3.
		float TotalVolume() const;

	private:
		size_t CellIndex(const glm::ivec2& cell) const {
			return static_cast<size_t>(cell.y) * static_cast<size_t>(m_Width) + static_cast<size_t>(cell.x);
		}
		bool InBounds(const glm::ivec2& cell) const {
			return cell.x >= 0 && cell.y >= 0
				&& cell.x < static_cast<int>(m_Width) && cell.y < static_cast<int>(m_Height);
		}
		float SampleBilinear(const std::vector<float>& field, const glm::vec2& planarPosition) const;

		GroundLayerSettings m_Settings{};
		uint32_t m_Width = 0u;
		uint32_t m_Height = 0u;
		float m_CellSize = 0.25f;
		glm::vec2 m_Origin = glm::vec2(0.0f);

		// Per-frame accumulation buffers.
		std::vector<float> m_AccumVolume;       // m^3 per cell
		std::vector<float> m_AccumExcessMass;   // kg per cell, volume-weighted
		std::vector<float> m_AccumAmbientMass;  // kg per cell, volume-weighted

		// Smoothed fields.
		std::vector<float> m_Depth;             // m
		std::vector<float> m_ReducedGravity;    // m/s^2
		std::vector<float> m_Head;              // g' * h, m^2/s^2

		// Previous frame's field with its own grid. The grid re-fits every frame,
		// so smoothing resamples this at the new cell centres.
		struct PreviousField {
			uint32_t width = 0u;
			uint32_t height = 0u;
			float cellSize = 0.25f;
			glm::vec2 origin = glm::vec2(0.0f);
			std::vector<float> depth;
			std::vector<float> reducedGravity;

			float Sample(const std::vector<float>& field, const glm::vec2& planarPosition) const;
		};
		PreviousField m_Previous{};
	};
}
