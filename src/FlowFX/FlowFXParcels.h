#pragma once

#include "FlowFX/FlowFXConstants.h"
#include "FlowFX/FlowFXMaterial.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// Parcel pool and the thermodynamics that derive size, density and opacity
// from each parcel's mass budget (gas, vapour, aerosol, condensate).
//
// Vapour is tracked so a fog parcel saturates its own gas phase: evaporation
// then stalls until dry air is entrained, so fog lifetime follows mixing rate.
namespace FlowFX
{
	// Derived per-parcel state; recomputed every substep.
	struct ParcelThermo {
		float volume = 0.0f;        // m^3
		float density = 0.0f;       // kg/m^3, bulk (gas + droplets + solids)
		float radius = 0.0f;        // m
		float totalMass = 0.0f;     // kg
		float heatCapacity = 0.0f;  // J/K, the whole parcel
	};

	// Volume is the sum of gas (ideal gas), aerosol and condensate volumes.
	inline ParcelThermo ComputeThermo(const float gasMass, const float gasConstant, const float gasSpecificHeat,
		const float aerosolMass, const float condensateMass, const float temperature,
		const float pressure, const SmokeMaterial& material) {
		ParcelThermo out{};
		const float t = std::max(temperature, 50.0f);
		const float gasDensity = IdealGasDensity(pressure, t, gasConstant);

		const float aerosolVolume = aerosolMass / std::max(material.aerosol.materialDensity, 1.0f);
		const float condensateVolume = condensateMass / std::max(material.condensate.materialDensity, 1.0f);
		out.volume = std::max(gasMass / std::max(gasDensity, 1e-6f) + aerosolVolume + condensateVolume, 1e-12f);

		out.totalMass = gasMass + aerosolMass + condensateMass;
		out.density = out.totalMass / out.volume;
		out.radius = std::cbrt(out.volume * 3.0f / (4.0f * glm::pi<float>()));
		out.heatCapacity = gasMass * gasSpecificHeat
			+ aerosolMass * material.aerosol.specificHeat
			+ condensateMass * material.condensate.specificHeat;
		out.heatCapacity = std::max(out.heatCapacity, 1e-9f);
		return out;
	}

	// Beer-Lambert optical depth through the parcel centre, per channel:
	//   tau = k * (m / V) * 2r = k * m * 3 / (4 * pi * r^2)
	inline glm::vec3 ComputeOpticalDepth(const float aerosolMass, const float condensateMass,
		const float radius, const SmokeMaterial& material) {
		const float r = std::max(radius, 1e-4f);
		const float inverseCrossSection = 3.0f / (4.0f * glm::pi<float>() * r * r);
		return (material.AerosolExtinction() * aerosolMass
			+ material.CondensateExtinction() * condensateMass) * inverseCrossSection;
	}

	enum ParcelFlags : uint8_t {
		ParcelFlag_None = 0u,
		// In contact with the ground or a collider. Set by the ground module.
		ParcelFlag_Grounded = 1u << 0,
		// Latched once density drops below ambient, so it doesn't flicker.
		ParcelFlag_LiftedOff = 1u << 1,
		// Emitted this frame.
		ParcelFlag_Fresh = 1u << 2,
		// Inside the dense ground layer (not necessarily touching the floor).
		// The gravity current acts on these.
		ParcelFlag_InGroundLayer = 1u << 3,
	};

	// Structure-of-arrays parcel pool. Removal is swap-with-last, so order is
	// not stable; the renderer depth-sorts each frame.
	struct ParcelPool {
		std::vector<glm::vec3> position;        // m, world space
		std::vector<glm::vec3> velocity;        // m/s, world space
		std::vector<float> gasMass;             // kg, total gas phase
		std::vector<float> vapourMass;          // kg, the part of gasMass that is vapour
		std::vector<float> gasConstant;         // J/(kg*K), mass-weighted mixture
		std::vector<float> gasSpecificHeat;     // J/(kg*K), mass-weighted mixture
		std::vector<float> aerosolMass;         // kg
		std::vector<float> condensateMass;      // kg
		std::vector<float> temperature;         // K
		std::vector<float> radius;              // m, cached from ComputeThermo
		std::vector<float> density;             // kg/m^3, cached from ComputeThermo
		std::vector<float> age;                 // s
		std::vector<float> lifetime;            // s
		std::vector<float> rotation;            // rad, billboard roll
		std::vector<float> rotationRate;        // rad/s
		// Transmittance toward the key light, smoothed across frames.
		std::vector<glm::vec3> lightTransmittance;
		std::vector<uint32_t> seed;             // deterministic per-parcel noise offset
		std::vector<uint16_t> materialIndex;
		std::vector<uint16_t> emitterIndex;
		std::vector<uint8_t> flags;

		size_t Size() const { return position.size(); }
		bool Empty() const { return position.empty(); }

		void Reserve(const size_t capacity) {
			position.reserve(capacity);
			velocity.reserve(capacity);
			gasMass.reserve(capacity);
			vapourMass.reserve(capacity);
			gasConstant.reserve(capacity);
			gasSpecificHeat.reserve(capacity);
			aerosolMass.reserve(capacity);
			condensateMass.reserve(capacity);
			temperature.reserve(capacity);
			radius.reserve(capacity);
			density.reserve(capacity);
			age.reserve(capacity);
			lifetime.reserve(capacity);
			rotation.reserve(capacity);
			rotationRate.reserve(capacity);
			lightTransmittance.reserve(capacity);
			seed.reserve(capacity);
			materialIndex.reserve(capacity);
			emitterIndex.reserve(capacity);
			flags.reserve(capacity);
		}

		void Clear() {
			position.clear();
			velocity.clear();
			gasMass.clear();
			vapourMass.clear();
			gasConstant.clear();
			gasSpecificHeat.clear();
			aerosolMass.clear();
			condensateMass.clear();
			temperature.clear();
			radius.clear();
			density.clear();
			age.clear();
			lifetime.clear();
			rotation.clear();
			rotationRate.clear();
			lightTransmittance.clear();
			seed.clear();
			materialIndex.clear();
			emitterIndex.clear();
			flags.clear();
		}

		// Appends a default parcel and returns its index.
		size_t Append() {
			position.emplace_back(0.0f);
			velocity.emplace_back(0.0f);
			gasMass.push_back(0.0f);
			vapourMass.push_back(0.0f);
			gasConstant.push_back(kAirGasConstant);
			gasSpecificHeat.push_back(kAirSpecificHeat);
			aerosolMass.push_back(0.0f);
			condensateMass.push_back(0.0f);
			temperature.push_back(kSeaLevelTemperature);
			radius.push_back(0.0f);
			density.push_back(kSeaLevelDensity);
			age.push_back(0.0f);
			lifetime.push_back(1.0f);
			rotation.push_back(0.0f);
			rotationRate.push_back(0.0f);
			lightTransmittance.emplace_back(1.0f);
			seed.push_back(0u);
			materialIndex.push_back(0u);
			emitterIndex.push_back(0u);
			flags.push_back(ParcelFlag_None);
			return position.size() - 1u;
		}

		// O(1); safe while iterating backwards.
		void KillSwap(const size_t index) {
			const size_t last = position.size() - 1u;
			if (index != last) {
				position[index] = position[last];
				velocity[index] = velocity[last];
				gasMass[index] = gasMass[last];
				vapourMass[index] = vapourMass[last];
				gasConstant[index] = gasConstant[last];
				gasSpecificHeat[index] = gasSpecificHeat[last];
				aerosolMass[index] = aerosolMass[last];
				condensateMass[index] = condensateMass[last];
				temperature[index] = temperature[last];
				radius[index] = radius[last];
				density[index] = density[last];
				age[index] = age[last];
				lifetime[index] = lifetime[last];
				rotation[index] = rotation[last];
				rotationRate[index] = rotationRate[last];
				lightTransmittance[index] = lightTransmittance[last];
				seed[index] = seed[last];
				materialIndex[index] = materialIndex[last];
				emitterIndex[index] = emitterIndex[last];
				flags[index] = flags[last];
			}
			position.pop_back();
			velocity.pop_back();
			gasMass.pop_back();
			vapourMass.pop_back();
			gasConstant.pop_back();
			gasSpecificHeat.pop_back();
			aerosolMass.pop_back();
			condensateMass.pop_back();
			temperature.pop_back();
			radius.pop_back();
			density.pop_back();
			age.pop_back();
			lifetime.pop_back();
			rotation.pop_back();
			rotationRate.pop_back();
			lightTransmittance.pop_back();
			seed.pop_back();
			materialIndex.pop_back();
			emitterIndex.pop_back();
			flags.pop_back();
		}
	};
}
