#pragma once

#include "FlowFX/FlowFXNoise.h"
#include "FlowFX/FlowFXSolver.h"

#include <glm/glm.hpp>

#include <vector>

// Built-in solver modules. Those marked core implement the momentum and mass
// budget; the rest are optional.
namespace FlowFX
{
	// ---- Flow modules (write u_air) ----

	// Core. Boundary-layer wind profile plus gusts. Gusts are time-only noise
	// (coherent over tens of metres), so they cost two samples per system.
	class WindModule final : public ISolverModule {
	public:
		const char* Name() const override { return "Wind"; }
		void SampleFlow(const ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;
	};

	// Curl-noise turbulence with a Kolmogorov cascade. Intensity falls off with
	// height, and eddies smaller than the parcel radius are cut off.
	// Also sets the turbulence scale used for ambient entrainment.
	class TurbulenceModule final : public ISolverModule {
	public:
		const char* Name() const override { return "Turbulence"; }

		CurlNoiseParams params{};
		// m. Intensity falls off above this height; zero makes it homogeneous.
		float shearLayerHeight = 6.0f;
		// Minimum intensity far above the ground.
		float freeStreamFraction = 0.35f;
		// Fraction of wind speed added to the turbulence scale. RMS fluctuation
		// in a neutral boundary layer is roughly 10% of the mean.
		float windTurbulenceFraction = 0.12f;

		void SampleFlow(const ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;
	};

	// Vortex ring, e.g. from an exhaust puff. Self-advects and spreads its core
	// by turbulent diffusion.
	struct VortexRing {
		glm::vec3 position = glm::vec3(0.0f);
		glm::vec3 axis = glm::vec3(0.0f, 1.0f, 0.0f);
		float radius = 0.08f;        // m
		float circulation = 0.35f;   // m^2/s
		float coreRadius = 0.02f;    // m
		float age = 0.0f;            // s
		float lifetime = 2.0f;       // s
	};

	class VortexRingModule final : public ISolverModule {
	public:
		const char* Name() const override { return "Vortex Rings"; }

		// Turbulent kinematic viscosity for core spreading, m^2/s (molecular air is 1.5e-5).
		float effectiveViscosity = 1.5e-3f;
		// Segments per ring for Biot-Savart.
		int segmentCount = 8;
		size_t maxRings = 64u;

		void SampleFlow(const ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;

		// Called once per substep.
		void AdvanceRings(float deltaTime);
		void Emit(const VortexRing& ring);
		void ClearRings() { m_Rings.clear(); }
		const std::vector<VortexRing>& Rings() const { return m_Rings; }

	private:
		std::vector<VortexRing> m_Rings;
	};

	// Artist-placed flow effectors. Expressed as velocities rather than forces
	// so they go through entrainment and drag.
	struct Effector {
		enum class Type : uint8_t {
			// Radial push, or pull with negative strength.
			Point = 0,
			// Jet within a cone.
			Fan,
			// Swirl about an axis.
			Vortex,
			// Moving box that drags the air inside it.
			Wake,
		};

		Type type = Type::Point;
		bool enabled = true;
		glm::vec3 position = glm::vec3(0.0f);
		glm::vec3 direction = glm::vec3(0.0f, 1.0f, 0.0f);
		float strength = 1.0f;                       // m/s, negative pulls
		float radius = 2.0f;                         // m, influence falls to zero here
		float coneAngleDegrees = 30.0f;              // Fan half-angle
		glm::vec3 halfExtent = glm::vec3(1.0f);      // m, Wake only
		glm::vec3 bodyVelocity = glm::vec3(0.0f);    // m/s, Wake only
	};

	class EffectorModule final : public ISolverModule {
	public:
		const char* Name() const override { return "Effectors"; }

		std::vector<Effector> effectors;

		void SampleFlow(const ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;
	};

	// ---- Force modules (write accelerations) ----

	// Core. Buoyancy with added mass: a = g (rho_a - rho_p) / (rho_p + Ca rho_a)
	class BuoyancyModule final : public ISolverModule {
	public:
		const char* Name() const override { return "Buoyancy"; }
		void ApplyForces(const ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;
	};

	// Core. Entrainment momentum exchange plus form drag.
	class AerodynamicsModule final : public ISolverModule {
	public:
		const char* Name() const override { return "Aerodynamics"; }
		void ApplyForces(const ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;
	};

	// Analytic colliders, independent of the physics scene.
	struct Collider {
		enum class Type : uint8_t { Sphere = 0, Box, Capsule };
		Type type = Type::Sphere;
		bool enabled = true;
		glm::vec3 position = glm::vec3(0.0f);
		// Box: half extents. Sphere: x = radius. Capsule: x = radius, y = half height along axis.
		glm::vec3 extent = glm::vec3(0.5f);
		glm::vec3 axis = glm::vec3(0.0f, 1.0f, 0.0f);
		glm::vec3 velocity = glm::vec3(0.0f);   // m/s
		// Fraction of tangential velocity kept on contact.
		float slip = 0.85f;
	};

	class CollisionModule final : public ISolverModule {
	public:
		const char* Name() const override { return "Collision"; }

		std::vector<Collider> colliders;

		void EvolveState(ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;
	};

	// Core. Ground contact, gravity current, bottom friction and wet deposition.
	class GroundModule final : public ISolverModule {
	public:
		const char* Name() const override { return "Ground"; }

		GroundLayerSettings layerSettings{};
		// Fraction of a grounded parcel's radius allowed below the contact height,
		// so resting parcels read as squashed.
		float contactSinkFraction = 0.55f;
		// Ground-to-parcel heat transfer, W/(m^2*K); natural convection is 5-15,
		// zero disables. Lets evaporating fog warm back up and lift off.
		float surfaceHeatTransferCoefficient = 10.0f;

		void ModifyAmbient(const ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;
		void ApplyForces(const ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;
		void EvolveState(ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;
	};

	// ---- State modules (write masses and temperature) ----

	// Core. Entrainment mixing, adiabatic expansion, radiative cooling and phase change.
	class ThermodynamicsModule final : public ISolverModule {
	public:
		const char* Name() const override { return "Thermodynamics"; }
		void EvolveState(ParcelPool& parcels, size_t begin, size_t end,
			const SolverContext& ctx, SolverScratch& scratch) const override;
	};
}
