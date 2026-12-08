#pragma once

#include "FlowFX/FlowFXConstants.h"
#include "FlowFX/FlowFXEmitter.h"
#include "FlowFX/FlowFXGroundLayer.h"
#include "FlowFX/FlowFXMixingField.h"
#include "FlowFX/FlowFXMaterial.h"
#include "FlowFX/FlowFXParcels.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

// Solver settings, per-substep scratch and the module interface.
//
// Per-parcel momentum equation:
//   m_eff dv/dt = V (rho_a - rho_p) g - 0.5 rho_a Cd A |dv| dv
//               + mdot_e (u_air - v) + F_contact
//   m_eff = m + Ca rho_a V   (added mass caps buoyant acceleration at g/Ca)
//
// u_air is the sum of all SampleFlow contributions and feeds both drag and entrainment.
namespace FlowFX
{
	// Closure coefficients; defaults are literature values.
	struct SolverSettings {
		// Morton, Taylor & Turner 1956. ~0.08-0.13 for plumes, 0.065-0.08 for jets.
		float entrainmentCoefficient = 0.11f;
		// Entrainment driven by ambient turbulence, as a fraction of the turbulence
		// velocity. Lets a parcel at rest still dilute.
		float ambientEntrainmentCoefficient = 0.25f;
		// 0.5 is the potential-flow value for a sphere.
		float addedMassCoefficient = 0.5f;
		// Scale on rigid-sphere drag. Gas parcels deform, and entrainment already
		// provides most of the deceleration.
		float formDragScale = 0.35f;
		// Adiabatic cooling, g/cp = 9.8 K/km.
		bool adiabaticExpansion = true;
		bool radiativeCooling = true;
		// Droplet evaporation / self-saturation.
		bool phaseChange = true;

		// Max substep, s. Keeps results independent of frame rate.
		float maxSubstep = 1.0f / 60.0f;
		uint32_t maxSubsteps = 4u;
		// Parcels are integrated in parallel above this count.
		size_t parallelThreshold = 512u;
	};

	// Per-parcel scratch shared between stages of one substep. Reused across frames.
	struct SolverScratch {
		std::vector<AmbientSample> ambient;
		std::vector<glm::vec3> ambientVelocity;  // u_air
		std::vector<glm::vec3> acceleration;
		std::vector<float> entrainmentRate;      // kg/s
		std::vector<float> turbulenceScale;      // RMS turbulence velocity, m/s
		// Fraction of surface facing ambient air; see FlowFXMixingField.h.
		std::vector<float> exposure;
		// Air density before the ground layer swaps in the pool density.
		// Used by the lift-off latch so "lifted off" means lighter than air.
		std::vector<float> airDensity;

		void Resize(const size_t count) {
			ambient.resize(count);
			ambientVelocity.resize(count);
			acceleration.resize(count);
			entrainmentRate.resize(count);
			turbulenceScale.resize(count);
			exposure.resize(count);
			airDensity.resize(count);
		}
	};

	struct SolverContext {
		const Atmosphere* atmosphere = nullptr;
		const SolverSettings* settings = nullptr;
		const std::vector<SmokeMaterial>* materials = nullptr;
		const std::vector<EmitterDesc>* emitters = nullptr;
		const GroundLayer* groundLayer = nullptr;
		const MixingField* mixingField = nullptr;
		float deltaTime = 0.0f;   // substep length, s
		double time = 0.0;        // seconds since the system was created

		const SmokeMaterial& Material(const uint16_t index) const {
			static const SmokeMaterial fallback{};
			if (!materials || index >= materials->size()) {
				return fallback;
			}
			return (*materials)[index];
		}
	};

	// Pluggable solver stage. Hooks run on a [begin, end) range, possibly from
	// several worker threads, so they must be reentrant and stay in range.
	class ISolverModule {
	public:
		virtual ~ISolverModule() = default;

		virtual const char* Name() const = 0;
		bool IsEnabled() const { return m_Enabled; }
		void SetEnabled(const bool enabled) { m_Enabled = enabled; }

		// Runs first. Adjusts the ambient state a parcel is weighed against
		// (e.g. the ground layer substitutes the fog pool's density).
		virtual void ModifyAmbient(const ParcelPool& /*parcels*/, size_t /*begin*/, size_t /*end*/,
			const SolverContext& /*ctx*/, SolverScratch& /*scratch*/) const {}

		// Adds to scratch.ambientVelocity / scratch.turbulenceScale. The only hook
		// that writes those.
		virtual void SampleFlow(const ParcelPool& /*parcels*/, size_t /*begin*/, size_t /*end*/,
			const SolverContext& /*ctx*/, SolverScratch& /*scratch*/) const {}

		// Adds an acceleration. Ambient velocity and entrainment rate are known.
		virtual void ApplyForces(const ParcelPool& /*parcels*/, size_t /*begin*/, size_t /*end*/,
			const SolverContext& /*ctx*/, SolverScratch& /*scratch*/) const {}

		// Updates masses, temperature and flags after integration.
		virtual void EvolveState(ParcelPool& /*parcels*/, size_t /*begin*/, size_t /*end*/,
			const SolverContext& /*ctx*/, SolverScratch& /*scratch*/) const {}

	private:
		bool m_Enabled = true;
	};

	using SolverModulePtr = std::shared_ptr<ISolverModule>;

	// Entrainment rate, kg/s:
	//   mdot = rho_a * 4 pi r^2 * (alpha |v - u_air| + beta u_turb) * exposure
	// First term is Taylor's entrainment hypothesis, second is mixing by ambient turbulence.
	inline float ComputeEntrainmentRate(const float radius, const float relativeSpeed,
		const float turbulenceVelocity, const float ambientDensity, const SolverSettings& settings,
		const float exposure = 1.0f) {
		const float surfaceArea = 4.0f * glm::pi<float>() * radius * radius;
		const float entrainmentVelocity = settings.entrainmentCoefficient * relativeSpeed
			+ settings.ambientEntrainmentCoefficient * std::max(turbulenceVelocity, 0.0f);
		return std::max(ambientDensity, 0.0f) * surfaceArea * std::max(entrainmentVelocity, 0.0f)
			* std::clamp(exposure, 0.0f, 1.0f);
	}

	// Ground-plane tangent basis. Shared by the splat and query passes so they agree.
	inline void GroundTangentBasis(const glm::vec3& up, glm::vec3& outTangent, glm::vec3& outBitangent) {
		const glm::vec3 n = glm::length(up) > 1e-6f ? glm::normalize(up) : glm::vec3(0.0f, 1.0f, 0.0f);
		const glm::vec3 reference = std::abs(n.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
		outTangent = glm::normalize(glm::cross(reference, n));
		outBitangent = glm::cross(n, outTangent);
	}

	inline glm::vec2 ProjectToGround(const glm::vec3& worldPosition, const glm::vec3& tangent,
		const glm::vec3& bitangent) {
		return glm::vec2(glm::dot(worldPosition, tangent), glm::dot(worldPosition, bitangent));
	}

	// Schiller-Naumann below Re 1000, 0.44 above. Drag crisis not modelled.
	inline float SphereDragCoefficient(const float reynolds) {
		if (reynolds < 1e-3f) {
			return 24000.0f;
		}
		if (reynolds < 1000.0f) {
			return 24.0f / reynolds * (1.0f + 0.15f * std::pow(reynolds, 0.687f));
		}
		return 0.44f;
	}
}
