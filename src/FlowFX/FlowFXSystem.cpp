#include "FlowFX/FlowFXSystem.h"


#include <algorithm>
#include <chrono>
#include <functional>
#include <limits>
#include <thread>
#include <vector>
#include <cmath>

namespace FlowFX
{
	System::System() {
		m_Materials.push_back(SmokeMaterial{});

		// Default module stack, in pipeline order.
		m_Wind = std::make_shared<WindModule>();
		m_Turbulence = std::make_shared<TurbulenceModule>();
		m_VortexRings = std::make_shared<VortexRingModule>();
		m_Effectors = std::make_shared<EffectorModule>();
		m_Buoyancy = std::make_shared<BuoyancyModule>();
		m_Aerodynamics = std::make_shared<AerodynamicsModule>();
		m_Collision = std::make_shared<CollisionModule>();
		m_Ground = std::make_shared<GroundModule>();
		m_Thermodynamics = std::make_shared<ThermodynamicsModule>();

		m_Modules = {
			m_Wind, m_Turbulence, m_VortexRings, m_Effectors,
			m_Buoyancy, m_Aerodynamics,
			m_Thermodynamics, m_Collision, m_Ground,
		};

		m_GroundLayer.Configure(m_Ground->layerSettings);
		m_Parcels.Reserve(4096u);
	}

	// ---- Materials and emitters ----

	uint16_t System::AddMaterial(const SmokeMaterial& material) {
		m_Materials.push_back(material);
		return static_cast<uint16_t>(m_Materials.size() - 1u);
	}

	SmokeMaterial& System::GetMaterial(const uint16_t index) {
		return m_Materials[std::min<size_t>(index, m_Materials.size() - 1u)];
	}

	const SmokeMaterial& System::GetMaterial(const uint16_t index) const {
		return m_Materials[std::min<size_t>(index, m_Materials.size() - 1u)];
	}

	EmitterHandle System::AddEmitter(const EmitterDesc& desc) {
		for (size_t i = 0; i < m_Emitters.size(); ++i) {
			if (!m_EmitterAlive[i]) {
				m_Emitters[i] = desc;
				m_EmitterAlive[i] = 1u;
				m_EmissionCarry[i] = 0.0f;
				m_BurstRemaining[i] = desc.burstDuration > 0.0f ? desc.burstDuration : -1.0f;
				m_LastRingTime[i] = m_Time;
				return static_cast<EmitterHandle>(i);
			}
		}
		if (m_Emitters.size() >= kInvalidEmitter) {
			return kInvalidEmitter;
		}
		m_Emitters.push_back(desc);
		m_EmitterAlive.push_back(1u);
		m_EmissionCarry.push_back(0.0f);
		m_BurstRemaining.push_back(desc.burstDuration > 0.0f ? desc.burstDuration : -1.0f);
		m_LastRingTime.push_back(m_Time);
		return static_cast<EmitterHandle>(m_Emitters.size() - 1u);
	}

	void System::RemoveEmitter(const EmitterHandle handle) {
		if (!IsEmitterValid(handle)) {
			return;
		}
		m_EmitterAlive[handle] = 0u;
		m_Emitters[handle].enabled = false;
		// Kill its parcels; the slot may be reused by another emitter.
		for (size_t i = m_Parcels.Size(); i-- > 0;) {
			if (m_Parcels.emitterIndex[i] == handle) {
				m_Parcels.KillSwap(i);
			}
		}
	}

	bool System::IsEmitterValid(const EmitterHandle handle) const {
		return handle < m_EmitterAlive.size() && m_EmitterAlive[handle] != 0u;
	}

	EmitterDesc& System::GetEmitter(const EmitterHandle handle) {
		return m_Emitters[handle];
	}

	const EmitterDesc& System::GetEmitter(const EmitterHandle handle) const {
		return m_Emitters[handle];
	}

	void System::TriggerBurst(const EmitterHandle handle) {
		if (!IsEmitterValid(handle)) {
			return;
		}
		m_BurstRemaining[handle] = std::max(m_Emitters[handle].burstDuration, 0.0f);
	}

	// ---- Modules ----

	void System::AddModule(const SolverModulePtr& module) {
		if (module) {
			m_Modules.push_back(module);
		}
	}

	bool System::RemoveModule(const std::string& name) {
		const auto it = std::find_if(m_Modules.begin(), m_Modules.end(),
			[&name](const SolverModulePtr& module) { return module && name == module->Name(); });
		if (it == m_Modules.end()) {
			return false;
		}
		m_Modules.erase(it);
		return true;
	}

	ISolverModule* System::FindModule(const std::string& name) {
		for (const SolverModulePtr& module : m_Modules) {
			if (module && name == module->Name()) {
				return module.get();
			}
		}
		return nullptr;
	}

	// ---- Emission ----

	void System::EmitFromEmitter(const EmitterHandle handle, const float deltaTime, const size_t budgetRemaining,
		const size_t liveCount) {
		EmitterDesc& emitter = m_Emitters[handle];
		if (!emitter.enabled || emitter.parcelsPerSecond <= 0.0f || deltaTime <= 0.0f) {
			return;
		}

		// Burst gating.
		float burstScale = 1.0f;
		if (emitter.burstDuration > 0.0f) {
			float& remaining = m_BurstRemaining[handle];
			if (remaining <= 0.0f) {
				return;
			}
			remaining = std::max(remaining - deltaTime, 0.0f);
			// Front-loaded, decaying burst.
			const float progress = 1.0f - remaining / emitter.burstDuration;
			burstScale = emitter.burstIntensity * std::exp(-3.0f * progress);
		}

		m_EmissionCarry[handle] += emitter.parcelsPerSecond * deltaTime;
		int spawnCount = static_cast<int>(m_EmissionCarry[handle]);
		if (spawnCount <= 0) {
			return;
		}
		m_EmissionCarry[handle] -= static_cast<float>(spawnCount);

		const size_t emitterHeadroom = emitter.maxParcels > liveCount ? emitter.maxParcels - liveCount : 0u;
		spawnCount = static_cast<int>(std::min<size_t>(static_cast<size_t>(spawnCount),
			std::min(emitterHeadroom, budgetRemaining)));
		if (spawnCount <= 0) {
			return;
		}

		glm::vec3 forward(0.0f);
		glm::vec3 right(0.0f);
		glm::vec3 up(0.0f);
		emitter.ResolveBasis(forward, right, up);

		// Mass per parcel = flow / parcel rate, so parcel rate doesn't change density.
		const float baseGasMass = emitter.gasMassFlow * burstScale / emitter.parcelsPerSecond;

		const float coneRadians = glm::radians(std::clamp(emitter.coneAngleDegrees, 0.0f, 90.0f));
		const float ambientPressure = m_Atmosphere.Sample(emitter.position).pressure;
		const SmokeMaterial& material = GetMaterial(emitter.materialIndex);

		for (int s = 0; s < spawnCount; ++s) {
			// Spread births across the frame so moving emitters don't leave clumps.
			const float subFrame = (static_cast<float>(s) + m_Random.NextFloat()) / static_cast<float>(spawnCount);
			const float backDate = deltaTime * (1.0f - subFrame);
			const float pulse = emitter.PulseMultiplier(static_cast<float>(m_Time) - backDate, m_Random);
			if (pulse <= 1e-4f) {
				continue;
			}

			const size_t index = m_Parcels.Append();

			// Position on the emission surface
			glm::vec3 localOffset(0.0f);
			switch (emitter.shape) {
			case EmitterShape::Point:
				break;
			case EmitterShape::Disc: {
				// sqrt for uniform area distribution.
				const float radius = emitter.exitRadius * std::sqrt(m_Random.NextFloat());
				const float angle = m_Random.Range(0.0f, 2.0f * glm::pi<float>());
				localOffset = right * (radius * std::cos(angle)) + up * (radius * std::sin(angle));
				break;
			}
			case EmitterShape::Sphere:
				localOffset = m_Random.UnitVector() * (emitter.exitRadius * std::cbrt(m_Random.NextFloat()));
				break;
			case EmitterShape::Box:
				localOffset = right * m_Random.Range(-emitter.boxHalfExtent.x, emitter.boxHalfExtent.x)
					+ up * m_Random.Range(-emitter.boxHalfExtent.y, emitter.boxHalfExtent.y)
					+ forward * m_Random.Range(-emitter.boxHalfExtent.z, emitter.boxHalfExtent.z);
				break;
			case EmitterShape::Line:
				localOffset = right * m_Random.Range(-emitter.lineLength * 0.5f, emitter.lineLength * 0.5f);
				break;
			}

			// Emission velocity
			glm::vec3 exitDirection = forward;
			if (emitter.shape == EmitterShape::Sphere) {
				exitDirection = glm::length(localOffset) > 1e-6f ? glm::normalize(localOffset) : forward;
			}
			else if (coneRadians > 0.0f) {
				// Uniform over the spherical cap, not the angle.
				const float cosMin = std::cos(coneRadians);
				const float cosTheta = m_Random.Range(cosMin, 1.0f);
				const float sinTheta = std::sqrt(std::max(1.0f - cosTheta * cosTheta, 0.0f));
				const float phi = m_Random.Range(0.0f, 2.0f * glm::pi<float>());
				exitDirection = glm::normalize(forward * cosTheta
					+ right * (sinTheta * std::cos(phi))
					+ up * (sinTheta * std::sin(phi)));
			}

			glm::vec3 velocity = exitDirection * (emitter.exitVelocity * pulse);
			if (emitter.swirl != 0.0f && glm::length(localOffset) > 1e-6f) {
				velocity += glm::cross(forward, localOffset) * emitter.swirl;
			}
			velocity += emitter.emitterVelocity * std::clamp(emitter.velocityInheritance, 0.0f, 1.0f);

			// Mass budget
			const float carrierMass = baseGasMass * pulse;
			const float vapour = carrierMass * std::max(emitter.vapourLoading, 0.0f);
			const float gasMass = carrierMass + vapour;
			const float dryFraction = gasMass > 0.0f ? carrierMass / gasMass : 1.0f;
			const float vapourFraction = 1.0f - dryFraction;

			m_Parcels.position[index] = emitter.position + localOffset
				// Back-date to the emitter's position at birth time.
				- emitter.emitterVelocity * backDate + velocity * backDate;
			m_Parcels.velocity[index] = velocity;
			m_Parcels.gasMass[index] = gasMass;
			m_Parcels.vapourMass[index] = vapour;
			// Ideal-gas mixture: R and c_p are mass-weighted means.
			m_Parcels.gasConstant[index] = material.carrierGasConstant * dryFraction
				+ kWaterVapourGasConstant * vapourFraction;
			m_Parcels.gasSpecificHeat[index] = material.carrierSpecificHeat * dryFraction
				+ kWaterVapourSpecificHeat * vapourFraction;
			m_Parcels.aerosolMass[index] = carrierMass * std::max(emitter.aerosolLoading, 0.0f);
			m_Parcels.condensateMass[index] = carrierMass * std::max(emitter.condensateLoading, 0.0f);
			m_Parcels.temperature[index] = std::max(emitter.exitTemperature, 50.0f);
			m_Parcels.age[index] = backDate;
			m_Parcels.lifetime[index] = emitter.maxLifetime;
			m_Parcels.rotation[index] = m_Random.Range(0.0f, 2.0f * glm::pi<float>());
			m_Parcels.rotationRate[index] = emitter.rotationRate * m_Random.Range(-1.0f, 1.0f);
			m_Parcels.lightTransmittance[index] = glm::vec3(1.0f);
			m_Parcels.seed[index] = m_Random.NextU32();
			m_Parcels.materialIndex[index] = emitter.materialIndex;
			m_Parcels.emitterIndex[index] = handle;
			m_Parcels.flags[index] = ParcelFlag_Fresh;

			const ParcelThermo thermo = ComputeThermo(m_Parcels.gasMass[index], m_Parcels.gasConstant[index],
				m_Parcels.gasSpecificHeat[index], m_Parcels.aerosolMass[index], m_Parcels.condensateMass[index],
				m_Parcels.temperature[index], ambientPressure, material);
			m_Parcels.radius[index] = thermo.radius;
			m_Parcels.density[index] = thermo.density;

			++m_Diagnostics.emittedThisFrame;
		}

		// Vortex ring shedding
		if (emitter.vortexRingStrength > 0.0f && emitter.pulse.frequency > 0.0f) {
			const double ringPeriod = 1.0 / static_cast<double>(emitter.pulse.frequency);
			if (m_Time - m_LastRingTime[handle] >= ringPeriod) {
				m_LastRingTime[handle] = m_Time;
				VortexRing ring{};
				ring.position = emitter.position + forward * (emitter.exitRadius * 0.5f);
				ring.axis = forward;
				ring.radius = std::max(emitter.exitRadius, 0.01f);
				ring.circulation = emitter.vortexRingStrength * burstScale;
				ring.coreRadius = ring.radius * 0.25f;
				ring.lifetime = std::min(emitter.maxLifetime, 3.0f);
				m_VortexRings->Emit(ring);
			}
		}
	}

	void System::EmitParcels(const float deltaTime) {
		// Count live parcels per emitter in one pass to avoid O(emitters * parcels).
		m_EmitterLiveCounts.assign(m_Emitters.size(), 0u);
		for (size_t i = 0; i < m_Parcels.Size(); ++i) {
			const uint16_t owner = m_Parcels.emitterIndex[i];
			if (owner < m_EmitterLiveCounts.size()) {
				++m_EmitterLiveCounts[owner];
			}
		}

		for (EmitterHandle handle = 0; handle < static_cast<EmitterHandle>(m_Emitters.size()); ++handle) {
			if (!m_EmitterAlive[handle]) {
				continue;
			}
			const size_t budgetRemaining = m_ParcelBudget > m_Parcels.Size()
				? m_ParcelBudget - m_Parcels.Size()
				: 0u;
			if (budgetRemaining == 0u) {
				break;
			}
			EmitFromEmitter(handle, deltaTime, budgetRemaining, m_EmitterLiveCounts[handle]);
		}
	}

	// ---- Simulation ----

	void System::ForEachRange(const size_t count, const std::function<void(size_t, size_t)>& fn) const {
		if (count == 0u) {
			return;
		}
		const size_t workers = std::max<size_t>(std::thread::hardware_concurrency(), 1u);
		if (count < m_Settings.parallelThreshold || workers == 1u) {
			fn(0u, count);
			return;
		}
		// One chunk per thread; modules only touch their own range, so no locking.
		const size_t chunk = std::max<size_t>((count + workers - 1u) / workers, 256u);
		std::vector<std::thread> threads;
		for (size_t begin = chunk; begin < count; begin += chunk) {
			threads.emplace_back([&fn, begin, chunk, count] {
				fn(begin, std::min(begin + chunk, count));
			});
		}
		fn(0u, std::min(chunk, count));
		for (std::thread& thread : threads) {
			thread.join();
		}
	}

	void System::BuildGroundLayer(const float deltaTime) {
		if (!m_Ground->IsEnabled() || !m_Ground->layerSettings.enabled) {
			m_GroundLayer.Clear();
			return;
		}
		m_GroundLayer.Configure(m_Ground->layerSettings);

		glm::vec3 tangent(0.0f);
		glm::vec3 bitangent(0.0f);
		GroundTangentBasis(m_Atmosphere.up, tangent, bitangent);
		const glm::vec3 up = glm::length(m_Atmosphere.up) > 1e-6f
			? glm::normalize(m_Atmosphere.up)
			: glm::vec3(0.0f, 1.0f, 0.0f);

		// Select parcels before BeginAccumulate re-fits the grid. Membership uses
		// last frame's smoothed depth, not the contact flag, which would oscillate.
		m_GroundLayerCandidates.clear();
		glm::vec2 minBounds(std::numeric_limits<float>::max());
		glm::vec2 maxBounds(std::numeric_limits<float>::lowest());
		for (size_t i = 0; i < m_Parcels.Size(); ++i) {
			const glm::vec2 planar = ProjectToGround(m_Parcels.position[i], tangent, bitangent);
			const float radius = m_Parcels.radius[i];
			const float height = glm::dot(m_Parcels.position[i], up) - m_Atmosphere.groundHeight;
			const float previousDepth = m_GroundLayer.IsEmpty() ? 0.0f : m_GroundLayer.SampleDepth(planar);
			// Near the floor or inside the existing pool.
			if (height > std::max(previousDepth, 0.0f) + radius * 2.0f) {
				continue;
			}
			// Only parcels denser than ambient.
			const AmbientSample ambient = m_Atmosphere.Sample(m_Parcels.position[i]);
			if (m_Parcels.density[i] <= ambient.density) {
				continue;
			}
			m_GroundLayerCandidates.push_back({i, ambient.density});
			minBounds = glm::min(minBounds, planar - glm::vec2(radius));
			maxBounds = glm::max(maxBounds, planar + glm::vec2(radius));
		}

		if (m_GroundLayerCandidates.empty()) {
			m_GroundLayer.Clear();
			return;
		}

		m_GroundLayer.BeginAccumulate(minBounds, maxBounds);
		for (const GroundLayerCandidate& candidate : m_GroundLayerCandidates) {
			const size_t i = candidate.index;
			const glm::vec2 planar = ProjectToGround(m_Parcels.position[i], tangent, bitangent);
			const float density = m_Parcels.density[i];
			const float totalMass = m_Parcels.gasMass[i] + m_Parcels.aerosolMass[i] + m_Parcels.condensateMass[i];
			const float volume = totalMass / std::max(density, 1e-6f);
			m_GroundLayer.Splat(planar, volume, density - candidate.ambientDensity, candidate.ambientDensity);
		}
		m_GroundLayer.EndAccumulate(deltaTime);
	}

	void System::BuildMixingField() {
		const size_t count = m_Parcels.Size();
		if (count == 0u || !m_MixingSettings.enabled) {
			m_MixingField.Clear();
			return;
		}
		m_MixingField.Configure(m_MixingSettings);

		glm::vec3 minBounds(std::numeric_limits<float>::max());
		glm::vec3 maxBounds(std::numeric_limits<float>::lowest());
		float radiusSum = 0.0f;
		for (size_t i = 0; i < count; ++i) {
			const float radius = m_Parcels.radius[i];
			minBounds = glm::min(minBounds, m_Parcels.position[i] - glm::vec3(radius));
			maxBounds = glm::max(maxBounds, m_Parcels.position[i] + glm::vec3(radius));
			radiusSum += radius;
		}
		m_MixingField.Begin(minBounds, maxBounds, radiusSum / static_cast<float>(count));

		for (size_t i = 0; i < count; ++i) {
			const float totalMass = m_Parcels.gasMass[i] + m_Parcels.aerosolMass[i] + m_Parcels.condensateMass[i];
			m_MixingField.Splat(m_Parcels.position[i], totalMass / std::max(m_Parcels.density[i], 1e-6f));
		}
		m_MixingField.End();
	}

	void System::Substep(const float deltaTime) {
		const size_t count = m_Parcels.Size();
		if (count == 0u) {
			return;
		}
		m_Scratch.Resize(count);

		SolverContext ctx{};
		ctx.atmosphere = &m_Atmosphere;
		ctx.settings = &m_Settings;
		ctx.materials = &m_Materials;
		ctx.emitters = &m_Emitters;
		ctx.groundLayer = &m_GroundLayer;
		ctx.mixingField = &m_MixingField;
		ctx.deltaTime = deltaTime;
		ctx.time = m_Time;

		// 1. Sample ambient and reset accumulators.
		ForEachRange(count, [&](const size_t begin, const size_t end) {
			for (size_t i = begin; i < end; ++i) {
				m_Scratch.ambient[i] = m_Atmosphere.Sample(m_Parcels.position[i]);
				m_Scratch.ambientVelocity[i] = glm::vec3(0.0f);
				m_Scratch.acceleration[i] = glm::vec3(0.0f);
				m_Scratch.turbulenceScale[i] = 0.0f;
				m_Scratch.exposure[i] = m_MixingField.SampleExposure(m_Parcels.position[i]);
				m_Scratch.airDensity[i] = m_Scratch.ambient[i].density;
			}
		});

		// 2. Ambient modifiers (e.g. ground layer for submerged parcels).
		for (const SolverModulePtr& module : m_Modules) {
			if (module && module->IsEnabled()) {
				ForEachRange(count, [&](const size_t begin, const size_t end) {
					module->ModifyAmbient(m_Parcels, begin, end, ctx, m_Scratch);
				});
			}
		}

		// 3. Flow modules build u_air.
		for (const SolverModulePtr& module : m_Modules) {
			if (module && module->IsEnabled()) {
				ForEachRange(count, [&](const size_t begin, const size_t end) {
					module->SampleFlow(m_Parcels, begin, end, ctx, m_Scratch);
				});
			}
		}

		// 4. Entrainment rate, computed once here so momentum and mass/heat
		//    exchange use the same value.
		ForEachRange(count, [&](const size_t begin, const size_t end) {
			for (size_t i = begin; i < end; ++i) {
				const glm::vec3 slip = m_Scratch.ambientVelocity[i] - m_Parcels.velocity[i];
				m_Scratch.entrainmentRate[i] = ComputeEntrainmentRate(m_Parcels.radius[i], glm::length(slip),
					m_Scratch.turbulenceScale[i], m_Scratch.ambient[i].density, m_Settings,
					m_Scratch.exposure[i]);
			}
		});

		// 5. Force modules.
		for (const SolverModulePtr& module : m_Modules) {
			if (module && module->IsEnabled()) {
				ForEachRange(count, [&](const size_t begin, const size_t end) {
					module->ApplyForces(m_Parcels, begin, end, ctx, m_Scratch);
				});
			}
		}

		// 6. Semi-implicit Euler; explicit Euler is unstable for the
		//    buoyancy-entrainment oscillation.
		ForEachRange(count, [&](const size_t begin, const size_t end) {
			for (size_t i = begin; i < end; ++i) {
				m_Parcels.velocity[i] += m_Scratch.acceleration[i] * deltaTime;
				m_Parcels.position[i] += m_Parcels.velocity[i] * deltaTime;
				m_Parcels.rotation[i] += m_Parcels.rotationRate[i] * deltaTime;
				m_Parcels.age[i] += deltaTime;
				m_Parcels.flags[i] &= static_cast<uint8_t>(~ParcelFlag_Fresh);
			}
		});

		// 7. State modules: masses, temperature, contacts.
		for (const SolverModulePtr& module : m_Modules) {
			if (module && module->IsEnabled()) {
				ForEachRange(count, [&](const size_t begin, const size_t end) {
					module->EvolveState(m_Parcels, begin, end, ctx, m_Scratch);
				});
			}
		}

		m_VortexRings->AdvanceRings(deltaTime);
	}

	bool System::WillCondense(const size_t index, const SmokeMaterial& material) const {
		// Keeps vapour-rich parcels alive before they condense and become visible.
		if (!material.condensate.IsVolatile() || m_Parcels.gasMass[index] <= 0.0f) {
			return false;
		}
		const AmbientSample ambient = m_Atmosphere.Sample(m_Parcels.position[index]);
		const float saturationFraction = SaturationVapourPressure(ambient.temperature)
			* material.condensate.vapourMolarMass / std::max(ambient.pressure * kAirMolarMass, 1.0f);
		return m_Parcels.vapourMass[index] / m_Parcels.gasMass[index] > saturationFraction;
	}

	void System::CullParcels() {
		const size_t before = m_Parcels.Size();
		for (size_t i = m_Parcels.Size(); i-- > 0;) {
			const EmitterHandle handle = static_cast<EmitterHandle>(m_Parcels.emitterIndex[i]);
			const float cullThreshold = handle < m_Emitters.size()
				? m_Emitters[handle].cullOpticalDepth
				: 0.004f;

			if (m_Parcels.age[i] >= m_Parcels.lifetime[i]) {
				m_Parcels.KillSwap(i);
				continue;
			}
			// Cull once the parcel has thinned below a visible optical depth.
			const SmokeMaterial& material = GetMaterial(m_Parcels.materialIndex[i]);
			const glm::vec3 opticalDepth = ComputeOpticalDepth(m_Parcels.aerosolMass[i],
				m_Parcels.condensateMass[i], m_Parcels.radius[i], material);
			if (std::max(std::max(opticalDepth.x, opticalDepth.y), opticalDepth.z) < cullThreshold
				&& !WillCondense(i, material)) {
				m_Parcels.KillSwap(i);
				continue;
			}
			// Drop non-finite parcels.
			if (!std::isfinite(m_Parcels.position[i].x) || !std::isfinite(m_Parcels.position[i].y)
				|| !std::isfinite(m_Parcels.position[i].z) || !std::isfinite(m_Parcels.radius[i])) {
				m_Parcels.KillSwap(i);
			}
		}
		m_Diagnostics.culledThisFrame = before - m_Parcels.Size();
	}

	void System::UpdateDiagnostics() {
		m_Diagnostics.parcelCount = m_Parcels.Size();
		m_Diagnostics.groundLayerVolume = m_GroundLayer.TotalVolume();
		float aerosol = 0.0f;
		float condensate = 0.0f;
		for (size_t i = 0; i < m_Parcels.Size(); ++i) {
			aerosol += m_Parcels.aerosolMass[i];
			condensate += m_Parcels.condensateMass[i];
		}
		m_Diagnostics.airborneAerosolMass = aerosol;
		m_Diagnostics.airborneCondensateMass = condensate;
	}

	void System::Update(const float deltaTime) {
		const auto startTime = std::chrono::steady_clock::now();
		m_Diagnostics.emittedThisFrame = 0u;
		m_Diagnostics.culledThisFrame = 0u;

		if (!(deltaTime > 0.0f) || !std::isfinite(deltaTime)) {
			UpdateDiagnostics();
			return;
		}

		// Substep at most maxSubstep so results don't depend on frame rate. The
		// substep count is capped, so a long hitch slows the effect down instead.
		const float maxSubstep = std::max(m_Settings.maxSubstep, 1e-4f);
		const uint32_t substeps = std::clamp(
			static_cast<uint32_t>(std::ceil(deltaTime / maxSubstep)), 1u, std::max(m_Settings.maxSubsteps, 1u));
		const float substepTime = deltaTime / static_cast<float>(substeps);
		m_Diagnostics.substeps = substeps;

		// Slow-varying fields, rebuilt once per frame rather than per substep.
		BuildGroundLayer(deltaTime);
		BuildMixingField();

		for (uint32_t step = 0; step < substeps; ++step) {
			EmitParcels(substepTime);
			Substep(substepTime);
			m_Time += static_cast<double>(substepTime);
		}
		CullParcels();
		UpdateDiagnostics();

		const auto endTime = std::chrono::steady_clock::now();
		m_Diagnostics.simulationMilliseconds =
			std::chrono::duration<float, std::milli>(endTime - startTime).count();
	}

	void System::Reset() {
		m_Parcels.Clear();
		m_GroundLayer.Clear();
		m_MixingField.Clear();
		m_VortexRings->ClearRings();
		std::fill(m_EmissionCarry.begin(), m_EmissionCarry.end(), 0.0f);
		m_Diagnostics = SystemDiagnostics{};
	}

	void System::Prewarm(const float seconds) {
		if (seconds <= 0.0f) {
			return;
		}
		const float step = std::max(m_Settings.maxSubstep, 1e-3f);
		const int steps = static_cast<int>(std::ceil(seconds / step));
		for (int i = 0; i < steps; ++i) {
			Update(step);
		}
	}
}
