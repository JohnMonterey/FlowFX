#pragma once

#include "FlowFX/FlowFXConstants.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>

// Emitters. Emission is authored as a mass flow; parcelsPerSecond only controls
// how finely that mass is split, so changing it affects cost and graininess but
// not how the plume looks.
namespace FlowFX
{
	// PCG-style RNG (64-bit LCG with output permutation).
	class RandomStream {
	public:
		explicit RandomStream(const uint64_t seed = 0x853C49E6748FEA9Bull) : m_State(seed) {}

		uint32_t NextU32() {
			m_State = m_State * 6364136223846793005ull + 1442695040888963407ull;
			uint32_t xorshifted = static_cast<uint32_t>(((m_State >> 18u) ^ m_State) >> 27u);
			const uint32_t rot = static_cast<uint32_t>(m_State >> 59u);
			return (xorshifted >> rot) | (xorshifted << ((~rot + 1u) & 31u));
		}
		// [0, 1)
		float NextFloat() { return static_cast<float>(NextU32()) * 2.3283064365386963e-10f; }
		// [lo, hi)
		float Range(const float lo, const float hi) { return lo + (hi - lo) * NextFloat(); }
		// Approximate standard normal from the sum of three uniforms.
		float Normal() { return (NextFloat() + NextFloat() + NextFloat() - 1.5f) * 1.1547f; }
		glm::vec3 UnitVector() {
			const float z = Range(-1.0f, 1.0f);
			const float theta = Range(0.0f, 2.0f * glm::pi<float>());
			const float r = std::sqrt(std::max(1.0f - z * z, 0.0f));
			return glm::vec3(r * std::cos(theta), r * std::sin(theta), z);
		}

	private:
		uint64_t m_State;
	};

	enum class EmitterShape : uint8_t {
		// Disc of exitRadius normal to direction (tailpipe, nozzle).
		Disc = 0,
		Point,
		// Sphere of exitRadius, emitting radially.
		Sphere,
		// Emitter-space box of boxHalfExtent.
		Box,
		// Segment of lineLength along tangent.
		Line,
	};

	// Periodic modulation of the mass flow, e.g. engine exhaust pulses.
	struct EmissionPulse {
		// Hz. For a four-stroke: rpm / 60 * cylinders / 2.
		float frequency = 0.0f;
		// 0 = steady flow, 1 = flow fully stops between pulses.
		float depth = 0.0f;
		// 0 = sine, 1 = sharp spike.
		float sharpness = 0.5f;
		// Random variation of the instantaneous rate, 0..1.
		float turbulentJitter = 0.15f;
	};

	struct EmitterDesc {
		std::string name = "FlowFX Emitter";

		// Index into the system's material table.
		uint16_t materialIndex = 0u;
		bool enabled = true;

		// ---- Placement ----
		glm::vec3 position = glm::vec3(0.0f);
		// Emission axis, normalized.
		glm::vec3 direction = glm::vec3(0.0f, 1.0f, 0.0f);
		// Reference tangent for Line, Box and disc swirl.
		glm::vec3 tangent = glm::vec3(1.0f, 0.0f, 0.0f);
		// Velocity of the object the emitter is attached to, m/s.
		glm::vec3 emitterVelocity = glm::vec3(0.0f);
		// Fraction of emitterVelocity a new parcel inherits, 0..1.
		float velocityInheritance = 1.0f;

		EmitterShape shape = EmitterShape::Disc;
		float exitRadius = 0.03f;                    // m, 0.03 is a 60 mm tailpipe
		glm::vec3 boxHalfExtent = glm::vec3(0.1f);   // m, EmitterShape::Box
		float lineLength = 0.2f;                     // m, EmitterShape::Line

		// ---- Flow ----
		// Carrier gas mass flow, kg/s. A 2.0 l engine at 2000 rpm is roughly 0.02.
		float gasMassFlow = 0.02f;
		// kg of aerosol per kg of carrier gas. Clean diesel < 1e-5, smoking two-stroke > 1e-2.
		float aerosolLoading = 2e-4f;
		// kg of condensate per kg of carrier gas. Above ~0.05 the parcel is
		// denser than air and sinks.
		float condensateLoading = 0.0f;
		// kg of water vapour per kg of carrier gas. Invisible until it condenses,
		// which depends on the ambient dew point.
		float vapourLoading = 0.0f;
		float exitVelocity = 12.0f;                  // m/s
		// Half-angle of the emission cone, degrees.
		float coneAngleDegrees = 6.0f;
		// Rotation imparted at the exit, rad/s.
		float swirl = 0.0f;
		float exitTemperature = kSeaLevelTemperature; // K

		EmissionPulse pulse{};

		// ---- Discretisation ----
		// Quality setting only; see the note at the top of the file.
		float parcelsPerSecond = 120.0f;
		uint32_t maxParcels = 4000u;
		// Lifetime cap, s. Most parcels are culled by optical depth first.
		float maxLifetime = 14.0f;
		// Cull once centre optical depth drops below this.
		float cullOpticalDepth = 0.004f;

		// ---- Burst mode ----
		// Seconds to run after a trigger; 0 = continuous.
		float burstDuration = 0.0f;
		// gasMassFlow multiplier during a burst.
		float burstIntensity = 1.0f;

		// ---- Look ----
		// Billboard spin range, rad/s. Visual only.
		float rotationRate = 0.6f;
		float turbulenceScale = 1.0f;
		// Circulation of the vortex ring shed on each pulse, m^2/s. 0 disables.
		float vortexRingStrength = 0.0f;

		// Orthonormal basis from direction and tangent, with a fallback when they are parallel.
		void ResolveBasis(glm::vec3& outForward, glm::vec3& outRight, glm::vec3& outUp) const {
			outForward = glm::length(direction) > 1e-6f ? glm::normalize(direction) : glm::vec3(0.0f, 1.0f, 0.0f);
			glm::vec3 reference = tangent;
			if (glm::length(reference) < 1e-6f || std::abs(glm::dot(glm::normalize(reference), outForward)) > 0.999f) {
				reference = std::abs(outForward.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
			}
			outRight = glm::normalize(glm::cross(reference, outForward));
			outUp = glm::cross(outForward, outRight);
		}

		// Mass-flow multiplier from the pulse model at a given time.
		float PulseMultiplier(const float timeSeconds, RandomStream& rng) const {
			float multiplier = 1.0f;
			if (pulse.frequency > 0.0f && pulse.depth > 0.0f) {
				const float phase = timeSeconds * pulse.frequency * 2.0f * glm::pi<float>();
				// Raising a unipolar sine to a power sharpens it without a discontinuity.
				const float unipolar = 0.5f * (std::sin(phase) + 1.0f);
				const float exponent = 1.0f + 8.0f * std::clamp(pulse.sharpness, 0.0f, 1.0f);
				const float shaped = std::pow(unipolar, exponent);
				multiplier *= 1.0f - std::clamp(pulse.depth, 0.0f, 1.0f) * (1.0f - shaped);
			}
			if (pulse.turbulentJitter > 0.0f) {
				multiplier *= std::max(1.0f + pulse.turbulentJitter * rng.Normal(), 0.0f);
			}
			return multiplier;
		}
	};
}
