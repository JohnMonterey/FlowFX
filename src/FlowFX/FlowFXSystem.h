#pragma once

#include "FlowFX/FlowFXModules.h"
#include "FlowFX/FlowFXSolver.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

// Owns parcels, emitters, materials, the ground layer and modules, and runs the
// substepped pipeline: emit, sample ambient, flow, entrain, force, integrate, evolve.
// Flow, force and evolve are module-driven.
namespace FlowFX
{
	// Stable until RemoveEmitter(); slots are then recycled.
	using EmitterHandle = uint16_t;
	inline constexpr EmitterHandle kInvalidEmitter = 0xFFFFu;

	struct SystemDiagnostics {
		size_t parcelCount = 0u;
		size_t emittedThisFrame = 0u;
		size_t culledThisFrame = 0u;
		uint32_t substeps = 0u;
		float groundLayerVolume = 0.0f;   // m^3 resting on the floor
		float simulationMilliseconds = 0.0f;
		// Airborne mass, kg. In steady state ~ mass flow x mean residence time.
		float airborneAerosolMass = 0.0f;
		float airborneCondensateMass = 0.0f;
	};

	class System {
	public:
		System();

		// ---- Materials ----
		uint16_t AddMaterial(const SmokeMaterial& material);
		SmokeMaterial& GetMaterial(uint16_t index);
		const SmokeMaterial& GetMaterial(uint16_t index) const;
		size_t MaterialCount() const { return m_Materials.size(); }

		// ---- Emitters ----
		EmitterHandle AddEmitter(const EmitterDesc& desc);
		void RemoveEmitter(EmitterHandle handle);
		bool IsEmitterValid(EmitterHandle handle) const;
		EmitterDesc& GetEmitter(EmitterHandle handle);
		const EmitterDesc& GetEmitter(EmitterHandle handle) const;
		// Starts a burst on an emitter configured with burstDuration > 0.
		void TriggerBurst(EmitterHandle handle);
		size_t EmitterCapacity() const { return m_Emitters.size(); }

		// ---- Configuration ----
		Atmosphere& GetAtmosphere() { return m_Atmosphere; }
		const Atmosphere& GetAtmosphere() const { return m_Atmosphere; }
		SolverSettings& GetSettings() { return m_Settings; }
		const SolverSettings& GetSettings() const { return m_Settings; }

		// ---- Modules ----
		void AddModule(const SolverModulePtr& module);
		bool RemoveModule(const std::string& name);
		ISolverModule* FindModule(const std::string& name);
		const std::vector<SolverModulePtr>& Modules() const { return m_Modules; }

		// Typed access to the built-in modules.
		TurbulenceModule& Turbulence() { return *m_Turbulence; }
		VortexRingModule& VortexRings() { return *m_VortexRings; }
		EffectorModule& Effectors() { return *m_Effectors; }
		CollisionModule& Collision() { return *m_Collision; }
		GroundModule& Ground() { return *m_Ground; }

		// ---- Simulation ----
		void Update(float deltaTime);
		// Drops all parcels and the ground layer; keeps emitters and configuration.
		void Reset();
		// Simulates ahead so a scene starts with an established plume.
		void Prewarm(float seconds);

		const ParcelPool& Parcels() const { return m_Parcels; }
		// Only for the lighting pass, which caches per-parcel transmittance in the pool.
		ParcelPool& ParcelsForLighting() { return m_Parcels; }
		const GroundLayer& GroundLayerField() const { return m_GroundLayer; }
		const MixingField& MixingFieldRef() const { return m_MixingField; }
		MixingFieldSettings& MixingSettings() { return m_MixingSettings; }
		const SystemDiagnostics& Diagnostics() const { return m_Diagnostics; }
		double Time() const { return m_Time; }

		// Parcel budget across all emitters; emission is throttled proportionally when full.
		void SetParcelBudget(const size_t budget) { m_ParcelBudget = budget; }
		size_t ParcelBudget() const { return m_ParcelBudget; }

	private:
		void EmitParcels(float deltaTime);
		void EmitFromEmitter(EmitterHandle handle, float deltaTime, size_t budgetRemaining, size_t liveCount);
		void Substep(float deltaTime);
		void BuildGroundLayer(float deltaTime);
		void BuildMixingField();
		void CullParcels();
		// True if the parcel holds more vapour than the ambient air can, i.e. it will condense.
		bool WillCondense(size_t index, const SmokeMaterial& material) const;
		void UpdateDiagnostics();
		void ForEachRange(size_t count, const std::function<void(size_t, size_t)>& fn) const;

		ParcelPool m_Parcels;
		SolverScratch m_Scratch;
		GroundLayer m_GroundLayer;
		MixingField m_MixingField;
		MixingFieldSettings m_MixingSettings{};
		// Ground layer parcels this frame with cached ambient density, so the
		// splat pass doesn't call Atmosphere::Sample() again.
		struct GroundLayerCandidate {
			size_t index = 0u;
			float ambientDensity = 0.0f;
		};
		std::vector<GroundLayerCandidate> m_GroundLayerCandidates;
		std::vector<size_t> m_EmitterLiveCounts;
		Atmosphere m_Atmosphere{};
		SolverSettings m_Settings{};

		std::vector<SmokeMaterial> m_Materials;
		std::vector<EmitterDesc> m_Emitters;
		std::vector<uint8_t> m_EmitterAlive;
		// Fractional parcels carried between frames so low rates don't round to zero.
		std::vector<float> m_EmissionCarry;
		// Seconds remaining on a triggered burst; negative means not bursting.
		std::vector<float> m_BurstRemaining;
		// Time of the last shed vortex ring, per emitter.
		std::vector<double> m_LastRingTime;

		std::vector<SolverModulePtr> m_Modules;
		std::shared_ptr<WindModule> m_Wind;
		std::shared_ptr<TurbulenceModule> m_Turbulence;
		std::shared_ptr<VortexRingModule> m_VortexRings;
		std::shared_ptr<EffectorModule> m_Effectors;
		std::shared_ptr<BuoyancyModule> m_Buoyancy;
		std::shared_ptr<AerodynamicsModule> m_Aerodynamics;
		std::shared_ptr<CollisionModule> m_Collision;
		std::shared_ptr<GroundModule> m_Ground;
		std::shared_ptr<ThermodynamicsModule> m_Thermodynamics;

		RandomStream m_Random{0x5DEECE66Dull};
		double m_Time = 0.0;
		size_t m_ParcelBudget = 60000u;
		SystemDiagnostics m_Diagnostics{};
	};
}
