#include "FlowFX/FlowFXModules.h"

#include <algorithm>
#include <cmath>

namespace FlowFX
{
	namespace {
		inline const EmitterDesc* FindEmitter(const SolverContext& ctx, const uint16_t index) {
			if (!ctx.emitters || index >= ctx.emitters->size()) {
				return nullptr;
			}
			return &(*ctx.emitters)[index];
		}
	}

	// ---- WindModule ----

	void WindModule::SampleFlow(const ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (!ctx.atmosphere) {
			return;
		}
		const Atmosphere& atmosphere = *ctx.atmosphere;

		// One gust sample for the whole system; gust fronts are coherent over tens of metres.
		float gustScale = 1.0f;
		glm::vec3 gustCross(0.0f);
		if (atmosphere.gustFraction > 0.0f && atmosphere.windSpeedAtReference > 0.0f) {
			const float period = std::max(atmosphere.gustPeriod, 0.05f);
			const float t = static_cast<float>(ctx.time) / period;
			const float longitudinal = FractalNoise(glm::vec3(t, 0.0f, 0.0f), 0x51ED2701u, 2);
			const float lateral = FractalNoise(glm::vec3(0.0f, t, 11.5f), 0x9C71A3F5u, 2);
			gustScale = 1.0f + atmosphere.gustFraction * longitudinal;
			// Gusts also swing direction, so plumes snake rather than just pulse.
			glm::vec3 tangent(0.0f);
			glm::vec3 bitangent(0.0f);
			GroundTangentBasis(atmosphere.up, tangent, bitangent);
			const glm::vec3 meanDirection = glm::length(atmosphere.windDirection) > 1e-6f
				? glm::normalize(atmosphere.windDirection)
				: tangent;
			const glm::vec3 cross = glm::cross(atmosphere.up, meanDirection);
			if (glm::length(cross) > 1e-6f) {
				gustCross = glm::normalize(cross) * (atmosphere.windSpeedAtReference * atmosphere.gustFraction * 0.5f * lateral);
			}
		}

		for (size_t i = begin; i < end; ++i) {
			scratch.ambientVelocity[i] += scratch.ambient[i].wind * gustScale + gustCross;
		}
	}

	// ---- TurbulenceModule ----

	void TurbulenceModule::SampleFlow(const ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (!ctx.atmosphere || params.velocityScale <= 0.0f) {
			return;
		}
		const Atmosphere& atmosphere = *ctx.atmosphere;

		NoiseBoundary boundary{};
		boundary.enabled = true;
		boundary.normal = glm::length(atmosphere.up) > 1e-6f ? glm::normalize(atmosphere.up) : glm::vec3(0.0f, 1.0f, 0.0f);
		boundary.planeOffset = atmosphere.groundHeight;
		// Ramp must be as deep as the largest eddy or billows get clipped at the ground.
		boundary.rampDistance = std::max(params.integralLengthScale, 1e-3f);

		for (size_t i = begin; i < end; ++i) {
			const float height = atmosphere.HeightAboveGround(parcels.position[i]);

			// Intensity decays with height toward a free-stream floor.
			float profile = 1.0f;
			if (shearLayerHeight > 0.0f) {
				const float decay = std::exp(-std::max(height, 0.0f) / shearLayerHeight);
				profile = std::clamp(freeStreamFraction, 0.0f, 1.0f)
					+ (1.0f - std::clamp(freeStreamFraction, 0.0f, 1.0f)) * decay;
			}

			float emitterScale = 1.0f;
			if (const EmitterDesc* emitter = FindEmitter(ctx, parcels.emitterIndex[i])) {
				emitterScale = std::max(emitter->turbulenceScale, 0.0f);
			}

			const float windContribution = windTurbulenceFraction * glm::length(scratch.ambient[i].wind);

			CurlNoiseParams local = params;
			local.velocityScale = (params.velocityScale * profile + windContribution) * emitterScale;
			if (local.velocityScale <= 1e-5f) {
				continue;
			}
			// Small per-parcel offset so parcels born together don't move as a rigid pair.
			const float jitter = static_cast<float>(parcels.seed[i] & 0xFFFFu) * (1.0f / 65535.0f);
			local.seed = params.seed;

			const float eddyCutoff = std::max(parcels.radius[i] * 2.0f, 0.0f);
			const glm::vec3 samplePosition = parcels.position[i] + boundary.normal * (jitter * 1e-3f);
			scratch.ambientVelocity[i] += CurlNoiseVelocity(samplePosition,
				static_cast<float>(ctx.time), local, boundary, eddyCutoff);
			scratch.turbulenceScale[i] += local.velocityScale;
		}
	}

	// ---- VortexRingModule ----

	void VortexRingModule::Emit(const VortexRing& ring) {
		if (m_Rings.size() >= maxRings) {
			// Drop the oldest ring; it is the weakest.
			m_Rings.erase(m_Rings.begin());
		}
		m_Rings.push_back(ring);
	}

	void VortexRingModule::AdvanceRings(const float deltaTime) {
		for (size_t i = m_Rings.size(); i-- > 0;) {
			VortexRing& ring = m_Rings[i];
			ring.age += deltaTime;
			if (ring.age >= ring.lifetime || ring.circulation <= 1e-4f) {
				m_Rings[i] = m_Rings.back();
				m_Rings.pop_back();
				continue;
			}

			// Core spreading: a^2 = a0^2 + 4*nu*t.
			ring.coreRadius = std::sqrt(std::max(ring.coreRadius * ring.coreRadius
				+ 4.0f * effectiveViscosity * deltaTime, 1e-8f));

			// Kelvin's thin-core ring speed: U = Gamma / (4 pi R) * (ln(8R/a) - 1/4).
			const float R = std::max(ring.radius, 1e-3f);
			const float a = std::clamp(ring.coreRadius, 1e-4f, R * 0.95f);
			const float logTerm = std::log(std::max(8.0f * R / a, 1.001f)) - 0.25f;
			const float selfVelocity = ring.circulation / (4.0f * glm::pi<float>() * R) * std::max(logTerm, 0.0f);

			const glm::vec3 axis = glm::length(ring.axis) > 1e-6f ? glm::normalize(ring.axis) : glm::vec3(0.0f, 1.0f, 0.0f);
			ring.position += axis * (selfVelocity * deltaTime);
			ring.radius += ring.radius * 0.12f * deltaTime;
			ring.circulation *= std::exp(-deltaTime / std::max(ring.lifetime, 1e-3f));
		}
	}

	void VortexRingModule::SampleFlow(const ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (m_Rings.empty()) {
			return;
		}
		const int segments = std::clamp(segmentCount, 3, 32);

		for (const VortexRing& ring : m_Rings) {
			const glm::vec3 axis = glm::length(ring.axis) > 1e-6f ? glm::normalize(ring.axis) : glm::vec3(0.0f, 1.0f, 0.0f);
			glm::vec3 tangent(0.0f);
			glm::vec3 bitangent(0.0f);
			GroundTangentBasis(axis, tangent, bitangent);

			const float coreSquared = std::max(ring.coreRadius * ring.coreRadius, 1e-8f);
			const float strength = ring.circulation / (4.0f * glm::pi<float>());
			// Field is negligible beyond a few ring diameters.
			const float influenceSquared = (ring.radius * 6.0f) * (ring.radius * 6.0f);

			for (size_t i = begin; i < end; ++i) {
				const glm::vec3 delta = parcels.position[i] - ring.position;
				if (glm::dot(delta, delta) > influenceSquared) {
					continue;
				}

				glm::vec3 induced(0.0f);
				glm::vec3 previous = ring.position + tangent * ring.radius;
				for (int s = 1; s <= segments; ++s) {
					const float angle = 2.0f * glm::pi<float>() * static_cast<float>(s) / static_cast<float>(segments);
					const glm::vec3 current = ring.position
						+ (tangent * std::cos(angle) + bitangent * std::sin(angle)) * ring.radius;

					// Biot-Savart per segment with a Rosenhead-Moore core cutoff to keep it finite.
					const glm::vec3 segment = current - previous;
					const glm::vec3 r1 = parcels.position[i] - previous;
					const glm::vec3 r2 = parcels.position[i] - current;
					const glm::vec3 crossProduct = glm::cross(r1, r2);
					const float crossLengthSquared = glm::dot(crossProduct, crossProduct);
					const float segmentLengthSquared = glm::dot(segment, segment);
					const float denominator = crossLengthSquared + coreSquared * segmentLengthSquared;
					if (denominator > 1e-12f) {
						const float lengthR1 = std::max(glm::length(r1), 1e-6f);
						const float lengthR2 = std::max(glm::length(r2), 1e-6f);
						const float scalar = glm::dot(segment, r1 / lengthR1 - r2 / lengthR2) / denominator;
						induced += crossProduct * scalar;
					}
					previous = current;
				}
				scratch.ambientVelocity[i] += induced * strength;
			}
		}
	}

	// ---- EffectorModule ----

	void EffectorModule::SampleFlow(const ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (effectors.empty()) {
			return;
		}
		for (const Effector& effector : effectors) {
			if (!effector.enabled || std::abs(effector.strength) <= 1e-6f) {
				continue;
			}
			const glm::vec3 direction = glm::length(effector.direction) > 1e-6f
				? glm::normalize(effector.direction)
				: glm::vec3(0.0f, 1.0f, 0.0f);

			switch (effector.type) {
			case Effector::Type::Point: {
				const float radiusSquared = std::max(effector.radius * effector.radius, 1e-6f);
				for (size_t i = begin; i < end; ++i) {
					const glm::vec3 delta = parcels.position[i] - effector.position;
					const float distanceSquared = glm::dot(delta, delta);
					if (distanceSquared > radiusSquared || distanceSquared < 1e-8f) {
						continue;
					}
					const float t = 1.0f - distanceSquared / radiusSquared;
					scratch.ambientVelocity[i] += glm::normalize(delta) * (effector.strength * t * t);
				}
				break;
			}
			case Effector::Type::Fan: {
				const float cosCone = std::cos(glm::radians(std::clamp(effector.coneAngleDegrees, 1.0f, 179.0f)));
				const float radiusSquared = std::max(effector.radius * effector.radius, 1e-6f);
				for (size_t i = begin; i < end; ++i) {
					const glm::vec3 delta = parcels.position[i] - effector.position;
					const float distanceSquared = glm::dot(delta, delta);
					if (distanceSquared > radiusSquared) {
						continue;
					}
					const float distance = std::sqrt(std::max(distanceSquared, 1e-12f));
					const float alignment = distance > 1e-5f ? glm::dot(delta / distance, direction) : 1.0f;
					if (alignment < cosCone) {
						continue;
					}
					const float radial = (alignment - cosCone) / std::max(1.0f - cosCone, 1e-4f);
					const float axial = 1.0f - distanceSquared / radiusSquared;
					scratch.ambientVelocity[i] += direction * (effector.strength * radial * axial * axial);
				}
				break;
			}
			case Effector::Type::Vortex: {
				const float radiusSquared = std::max(effector.radius * effector.radius, 1e-6f);
				for (size_t i = begin; i < end; ++i) {
					const glm::vec3 delta = parcels.position[i] - effector.position;
					// Distance from the axis, not the point.
					const glm::vec3 axial = direction * glm::dot(delta, direction);
					const glm::vec3 radial = delta - axial;
					const float radialLengthSquared = glm::dot(radial, radial);
					if (radialLengthSquared > radiusSquared || radialLengthSquared < 1e-8f) {
						continue;
					}
					// Rankine-style profile keeps the centre finite.
					const float t = 1.0f - radialLengthSquared / radiusSquared;
					scratch.ambientVelocity[i] += glm::normalize(glm::cross(direction, radial)) * (effector.strength * t);
				}
				break;
			}
			case Effector::Type::Wake: {
				glm::vec3 tangent(0.0f);
				glm::vec3 bitangent(0.0f);
				GroundTangentBasis(direction, tangent, bitangent);
				const glm::vec3 halfExtent = glm::max(effector.halfExtent, glm::vec3(1e-3f));
				for (size_t i = begin; i < end; ++i) {
					const glm::vec3 delta = parcels.position[i] - effector.position;
					const glm::vec3 local(glm::dot(delta, tangent), glm::dot(delta, bitangent), glm::dot(delta, direction));
					const glm::vec3 normalized = glm::abs(local) / halfExtent;
					const float outside = std::max(std::max(normalized.x, normalized.y), normalized.z);
					if (outside >= 1.0f) {
						continue;
					}
					// Drag air along with the body, strongest at the centre.
					const float falloff = 1.0f - outside;
					scratch.ambientVelocity[i] += effector.bodyVelocity * (effector.strength * falloff * falloff);
				}
				break;
			}
			}
		}
	}

	// ---- BuoyancyModule ----

	void BuoyancyModule::ApplyForces(const ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (!ctx.atmosphere || !ctx.settings) {
			return;
		}
		const glm::vec3 up = glm::length(ctx.atmosphere->up) > 1e-6f
			? glm::normalize(ctx.atmosphere->up)
			: glm::vec3(0.0f, 1.0f, 0.0f);
		const float addedMass = std::max(ctx.settings->addedMassCoefficient, 0.0f);

		for (size_t i = begin; i < end; ++i) {
			const float ambientDensity = scratch.ambient[i].density;
			const float parcelDensity = std::max(parcels.density[i], 1e-6f);
			// Added mass in the denominator limits acceleration to g/Ca for very light parcels.
			const float denominator = parcelDensity + addedMass * ambientDensity;
			scratch.acceleration[i] += up * (kGravity * (ambientDensity - parcelDensity) / std::max(denominator, 1e-6f));
		}
	}

	// ---- AerodynamicsModule ----

	void AerodynamicsModule::ApplyForces(const ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (!ctx.settings) {
			return;
		}
		const SolverSettings& settings = *ctx.settings;

		for (size_t i = begin; i < end; ++i) {
			const AmbientSample& ambient = scratch.ambient[i];
			const float parcelDensity = std::max(parcels.density[i], 1e-6f);
			const float totalMass = parcels.gasMass[i] + parcels.aerosolMass[i] + parcels.condensateMass[i];
			if (totalMass <= 0.0f) {
				continue;
			}
			const float volume = totalMass / parcelDensity;
			const float effectiveMass = totalMass + settings.addedMassCoefficient * ambient.density * volume;
			if (effectiveMass <= 1e-12f) {
				continue;
			}

			const glm::vec3 slip = scratch.ambientVelocity[i] - parcels.velocity[i];
			const float slipSpeed = glm::length(slip);

			// Entrained air arrives at u_air, so the parcel is pulled toward the ambient flow.
			// This is the main deceleration for a gas parcel.
			scratch.acceleration[i] += slip * (scratch.entrainmentRate[i] / effectiveMass);

			if (slipSpeed > 1e-5f && settings.formDragScale > 0.0f) {
				const float radius = std::max(parcels.radius[i], 1e-4f);
				const float reynolds = ambient.density * slipSpeed * 2.0f * radius
					/ std::max(ambient.dynamicViscosity, 1e-9f);
				const float dragCoefficient = SphereDragCoefficient(reynolds) * settings.formDragScale;
				const float frontalArea = glm::pi<float>() * radius * radius;
				const float dragAcceleration = 0.5f * ambient.density * dragCoefficient * frontalArea
					* slipSpeed / effectiveMass;
				scratch.acceleration[i] += slip * dragAcceleration;
			}
		}
	}

	// ---- CollisionModule ----

	void CollisionModule::EvolveState(ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (colliders.empty()) {
			return;
		}
		for (const Collider& collider : colliders) {
			if (!collider.enabled) {
				continue;
			}
			for (size_t i = begin; i < end; ++i) {
				// Collide the parcel's surface, not its centre.
				const float parcelRadius = std::max(parcels.radius[i], 1e-3f);
				glm::vec3 normal(0.0f);
				float penetration = 0.0f;

				switch (collider.type) {
				case Collider::Type::Sphere: {
					const glm::vec3 delta = parcels.position[i] - collider.position;
					const float distance = glm::length(delta);
					const float target = collider.extent.x + parcelRadius;
					if (distance < target) {
						normal = distance > 1e-5f ? delta / distance : glm::vec3(0.0f, 1.0f, 0.0f);
						penetration = target - distance;
					}
					break;
				}
				case Collider::Type::Capsule: {
					const glm::vec3 axis = glm::length(collider.axis) > 1e-6f
						? glm::normalize(collider.axis)
						: glm::vec3(0.0f, 1.0f, 0.0f);
					const float halfHeight = std::max(collider.extent.y, 0.0f);
					const glm::vec3 delta = parcels.position[i] - collider.position;
					const float along = std::clamp(glm::dot(delta, axis), -halfHeight, halfHeight);
					const glm::vec3 radial = delta - axis * along;
					const float distance = glm::length(radial);
					const float target = collider.extent.x + parcelRadius;
					if (distance < target) {
						normal = distance > 1e-5f ? radial / distance : glm::vec3(1.0f, 0.0f, 0.0f);
						penetration = target - distance;
					}
					break;
				}
				case Collider::Type::Box: {
					const glm::vec3 half = glm::max(collider.extent, glm::vec3(1e-4f));
					const glm::vec3 delta = parcels.position[i] - collider.position;
					const glm::vec3 overlap = half + glm::vec3(parcelRadius) - glm::abs(delta);
					if (overlap.x > 0.0f && overlap.y > 0.0f && overlap.z > 0.0f) {
						// Eject along the axis of least overlap.
						if (overlap.x <= overlap.y && overlap.x <= overlap.z) {
							normal = glm::vec3(delta.x >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f);
							penetration = overlap.x;
						}
						else if (overlap.y <= overlap.z) {
							normal = glm::vec3(0.0f, delta.y >= 0.0f ? 1.0f : -1.0f, 0.0f);
							penetration = overlap.y;
						}
						else {
							normal = glm::vec3(0.0f, 0.0f, delta.z >= 0.0f ? 1.0f : -1.0f);
							penetration = overlap.z;
						}
					}
					break;
				}
				}

				if (penetration <= 0.0f) {
					continue;
				}
				parcels.position[i] += normal * penetration;

				// Drop the inward normal velocity and keep most of the tangential part.
				const glm::vec3 relative = parcels.velocity[i] - collider.velocity;
				const float normalSpeed = glm::dot(relative, normal);
				if (normalSpeed < 0.0f) {
					const glm::vec3 tangential = relative - normal * normalSpeed;
					parcels.velocity[i] = collider.velocity + tangential * std::clamp(collider.slip, 0.0f, 1.0f);
				}
			}
		}
	}

	// ---- GroundModule ----

	void GroundModule::ModifyAmbient(const ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (!ctx.atmosphere || !ctx.groundLayer || ctx.groundLayer->IsEmpty()) {
			return;
		}
		const Atmosphere& atmosphere = *ctx.atmosphere;
		const GroundLayer& layer = *ctx.groundLayer;
		const glm::vec3 up = glm::length(atmosphere.up) > 1e-6f
			? glm::normalize(atmosphere.up)
			: glm::vec3(0.0f, 1.0f, 0.0f);
		glm::vec3 tangent(0.0f);
		glm::vec3 bitangent(0.0f);
		GroundTangentBasis(up, tangent, bitangent);

		for (size_t i = begin; i < end; ++i) {
			const glm::vec2 planar = ProjectToGround(parcels.position[i], tangent, bitangent);
			const float depth = layer.SampleDepth(planar);
			if (depth <= 0.0f) {
				continue;
			}
			// Blend by submerged fraction so buoyancy has no step at the pool surface.
			const float radius = std::max(parcels.radius[i], 1e-4f);
			const float height = glm::dot(parcels.position[i], up) - atmosphere.groundHeight;
			const float submerged = std::clamp((depth + radius - height) / (2.0f * radius), 0.0f, 1.0f);
			if (submerged <= 0.0f) {
				continue;
			}
			AmbientSample& ambient = scratch.ambient[i];
			const float layerDensity = layer.SampleLayerDensity(planar, ambient.density);
			ambient.density = glm::mix(ambient.density, layerDensity, submerged);
		}
	}

	void GroundModule::ApplyForces(const ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (!ctx.atmosphere || !ctx.groundLayer || ctx.groundLayer->IsEmpty()) {
			return;
		}
		const GroundLayer& layer = *ctx.groundLayer;
		const glm::vec3 up = glm::length(ctx.atmosphere->up) > 1e-6f
			? glm::normalize(ctx.atmosphere->up)
			: glm::vec3(0.0f, 1.0f, 0.0f);
		glm::vec3 tangent(0.0f);
		glm::vec3 bitangent(0.0f);
		GroundTangentBasis(up, tangent, bitangent);

		for (size_t i = begin; i < end; ++i) {
			// Act on the whole pool, not just grounded parcels, or the bank shears apart.
			if ((parcels.flags[i] & ParcelFlag_InGroundLayer) == 0u) {
				continue;
			}
			const glm::vec2 planar = ProjectToGround(parcels.position[i], tangent, bitangent);

			// Gravity current, dU/dt = -grad(g' h) (shallow-water momentum).
			const glm::vec2 slump = layer.SampleSlumpAcceleration(planar);
			scratch.acceleration[i] += tangent * slump.x + bitangent * slump.y;

			// Bottom friction.
			const glm::vec3 velocity = parcels.velocity[i];
			const glm::vec3 tangentialVelocity = velocity - up * glm::dot(velocity, up);
			scratch.acceleration[i] -= tangentialVelocity * std::max(layerSettings.bottomFriction, 0.0f);
		}
	}

	void GroundModule::EvolveState(ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (!ctx.atmosphere) {
			return;
		}
		const Atmosphere& atmosphere = *ctx.atmosphere;
		const glm::vec3 up = glm::length(atmosphere.up) > 1e-6f
			? glm::normalize(atmosphere.up)
			: glm::vec3(0.0f, 1.0f, 0.0f);
		glm::vec3 tangent(0.0f);
		glm::vec3 bitangent(0.0f);
		GroundTangentBasis(up, tangent, bitangent);
		const GroundLayer* layer = ctx.groundLayer;
		const float sinkFraction = std::clamp(contactSinkFraction, 0.0f, 0.95f);

		for (size_t i = begin; i < end; ++i) {
			const glm::vec2 planar = ProjectToGround(parcels.position[i], tangent, bitangent);
			const float radius = std::max(parcels.radius[i], 1e-4f);
			const float height = glm::dot(parcels.position[i], up) - atmosphere.groundHeight;

			// Pool membership is tested against the layer depth; floor contact against the fixed
			// ground plane. Deriving contact from the layer depth feeds back and makes the pool oscillate.
			const float layerDepth = (layer && !layer->IsEmpty()) ? layer->SampleDepth(planar) : 0.0f;
			if (layerDepth > 0.0f && height < layerDepth + radius) {
				parcels.flags[i] |= ParcelFlag_InGroundLayer;
			}
			else {
				parcels.flags[i] &= static_cast<uint8_t>(~ParcelFlag_InGroundLayer);
			}

			// Let part of the radius sink below the surface so resting parcels form a blanket.
			const float restHeight = radius * (1.0f - sinkFraction);
			const float contactTolerance = radius * 0.1f + 1e-3f;
			if (height > restHeight + contactTolerance) {
				parcels.flags[i] &= static_cast<uint8_t>(~ParcelFlag_Grounded);
				continue;
			}

			parcels.flags[i] |= ParcelFlag_Grounded;
			if (height < restHeight) {
				parcels.position[i] += up * (restHeight - height);
			}

			glm::vec3& velocity = parcels.velocity[i];
			const float normalSpeed = glm::dot(velocity, up);
			if (normalSpeed < 0.0f) {
				glm::vec3 tangentialVelocity = velocity - up * normalSpeed;
				// Impingement: turn part of the downward momentum into radial outflow.
				const float tangentialSpeed = glm::length(tangentialVelocity);
				glm::vec3 spreadDirection(0.0f);
				if (tangentialSpeed > 1e-4f) {
					spreadDirection = tangentialVelocity / tangentialSpeed;
				}
				else if (layer && !layer->IsEmpty()) {
					const glm::vec2 slump = layer->SampleSlumpAcceleration(planar);
					if (glm::length(slump) > 1e-5f) {
						const glm::vec2 normalized = glm::normalize(slump);
						spreadDirection = tangent * normalized.x + bitangent * normalized.y;
					}
				}
				velocity = tangentialVelocity + spreadDirection * (-normalSpeed * 0.6f);
			}

			// Front speed limit, Fr*sqrt(g'h).
			if (layer && !layer->IsEmpty()) {
				const float frontSpeed = layer->SampleFrontSpeed(planar);
				const glm::vec3 tangentialVelocity = velocity - up * glm::dot(velocity, up);
				const float tangentialSpeed = glm::length(tangentialVelocity);
				// Wind-blown fog may exceed the front speed.
				const float windSpeed = glm::length(scratch.ambientVelocity[i]);
				const float ceiling = std::max(frontSpeed, windSpeed);
				if (tangentialSpeed > ceiling && tangentialSpeed > 1e-5f && ceiling > 0.0f) {
					velocity = up * glm::dot(velocity, up) + tangentialVelocity * (ceiling / tangentialSpeed);
				}
			}

			// Wet deposition onto the surface.
			const SmokeMaterial& material = ctx.Material(parcels.materialIndex[i]);
			if (material.groundDepositionRate > 0.0f && ctx.deltaTime > 0.0f) {
				const float retained = std::exp(-material.groundDepositionRate * ctx.deltaTime);
				parcels.condensateMass[i] *= retained;
			}

			// Surface heat transfer. Evaporating fog sits at its wet-bulb temperature, a few K below
			// ambient; heat from the floor (Newton cooling, ~10 W/(m^2 K)) is what lets it lift off.
			if (surfaceHeatTransferCoefficient > 0.0f && ctx.deltaTime > 0.0f) {
				const AmbientSample& ambient = scratch.ambient[i];
				const float surfaceTemperature = ambient.temperature + atmosphere.groundTemperatureOffset;
				const ParcelThermo thermo = ComputeThermo(parcels.gasMass[i], parcels.gasConstant[i],
					parcels.gasSpecificHeat[i], parcels.aerosolMass[i], parcels.condensateMass[i],
					parcels.temperature[i], ambient.pressure, material);
				// Only the underside touches the floor.
				const float contactArea = glm::pi<float>() * thermo.radius * thermo.radius;
				const float conductance = surfaceHeatTransferCoefficient * contactArea;
				// Exponential relaxation so large steps can't overshoot.
				const float relax = 1.0f - std::exp(-conductance * ctx.deltaTime / thermo.heatCapacity);
				parcels.temperature[i] += (surfaceTemperature - parcels.temperature[i]) * relax;

				const ParcelThermo updated = ComputeThermo(parcels.gasMass[i], parcels.gasConstant[i],
					parcels.gasSpecificHeat[i], parcels.aerosolMass[i], parcels.condensateMass[i],
					parcels.temperature[i], ambient.pressure, material);
				parcels.radius[i] = updated.radius;
				parcels.density[i] = updated.density;
				if (updated.density < scratch.airDensity[i]) {
					parcels.flags[i] |= ParcelFlag_LiftedOff;
				}
			}
		}
	}

	// ---- ThermodynamicsModule ----

	void ThermodynamicsModule::EvolveState(ParcelPool& parcels, const size_t begin, const size_t end,
		const SolverContext& ctx, SolverScratch& scratch) const {
		if (!ctx.settings || ctx.deltaTime <= 0.0f) {
			return;
		}
		const SolverSettings& settings = *ctx.settings;
		const float dt = ctx.deltaTime;
		const glm::vec3 up = ctx.atmosphere && glm::length(ctx.atmosphere->up) > 1e-6f
			? glm::normalize(ctx.atmosphere->up)
			: glm::vec3(0.0f, 1.0f, 0.0f);

		for (size_t i = begin; i < end; ++i) {
			const AmbientSample& ambient = scratch.ambient[i];
			const SmokeMaterial& material = ctx.Material(parcels.materialIndex[i]);

			float gasMass = std::max(parcels.gasMass[i], 1e-12f);
			float vapourMass = std::clamp(parcels.vapourMass[i], 0.0f, gasMass);
			float condensateMass = std::max(parcels.condensateMass[i], 0.0f);
			const float aerosolMass = std::max(parcels.aerosolMass[i], 0.0f);
			float temperature = std::max(parcels.temperature[i], 50.0f);
			float gasConstant = parcels.gasConstant[i];
			float gasSpecificHeat = parcels.gasSpecificHeat[i];

			float heatCapacity = gasMass * gasSpecificHeat
				+ aerosolMass * material.aerosol.specificHeat
				+ condensateMass * material.condensate.specificHeat;
			heatCapacity = std::max(heatCapacity, 1e-12f);

			// ---- Entrainment ----
			// Mixing fraction f = dm/(m+dm) stays in [0,1) for any dt, so it can't overshoot.
			const float entrainedMass = std::max(scratch.entrainmentRate[i] * dt, 0.0f);
			if (entrainedMass > 0.0f) {
				const float humidity = std::clamp(ambient.humidityMassFraction, 0.0f, 0.5f);
				const float entrainedGasConstant = kAirGasConstant * (1.0f - humidity) + kWaterVapourGasConstant * humidity;
				const float entrainedSpecificHeat = kAirSpecificHeat * (1.0f - humidity) + kWaterVapourSpecificHeat * humidity;

				const float newGasMass = gasMass + entrainedMass;
				gasConstant = (gasConstant * gasMass + entrainedGasConstant * entrainedMass) / newGasMass;
				gasSpecificHeat = (gasSpecificHeat * gasMass + entrainedSpecificHeat * entrainedMass) / newGasMass;
				vapourMass += entrainedMass * humidity;
				gasMass = newGasMass;

				const float entrainedHeatCapacity = entrainedMass * entrainedSpecificHeat;
				const float mixingFraction = entrainedHeatCapacity / (heatCapacity + entrainedHeatCapacity);
				temperature += (ambient.temperature - temperature) * mixingFraction;
				heatCapacity += entrainedHeatCapacity;
			}

			// ---- Adiabatic expansion ----
			// Rising parcels cool at g/cp.
			if (settings.adiabaticExpansion) {
				const float verticalSpeed = glm::dot(parcels.velocity[i], up);
				temperature -= kGravity * verticalSpeed * dt * gasMass / heatCapacity;
			}

			// ---- Radiative cooling ----
			if (settings.radiativeCooling && material.emissivity > 0.0f && temperature > ambient.temperature + 1.0f) {
				const float radius = std::max(parcels.radius[i], 1e-4f);
				const float area = 4.0f * glm::pi<float>() * radius * radius;
				const float t4 = temperature * temperature * temperature * temperature;
				const float ta4 = ambient.temperature * ambient.temperature * ambient.temperature * ambient.temperature;
				const float power = material.emissivity * kStefanBoltzmann * area * (t4 - ta4);
				// T^4 is stiff; cap the drop at half the excess so it can't pass ambient.
				const float drop = std::min(power * dt / heatCapacity, (temperature - ambient.temperature) * 0.5f);
				temperature -= std::max(drop, 0.0f);
			}

			// ---- Phase change ----
			if (settings.phaseChange && material.condensate.IsVolatile()) {
				const float latentHeat = material.condensate.latentHeat;
				const float saturationPressure = SaturationVapourPressure(temperature);
				// Saturation vapour mass fraction.
				const float saturationFraction = std::clamp(
					saturationPressure * material.condensate.vapourMolarMass
					/ std::max(ambient.pressure * kAirMolarMass, 1.0f), 0.0f, 0.95f);
				const float currentFraction = vapourMass / gasMass;
				// > 0: excess vapour to condense. < 0: room to evaporate.
				const float excessVapour = (currentFraction - saturationFraction) * gasMass;

				// Saturation adjustment: solve for the state on the saturation curve after latent
				// heating, linearised with Clausius-Clapeyron (dY/dT = Y L / (Rv T^2)). An explicit
				// step overshoots because a hotter parcel can hold more vapour.
				const float saturationSlope = saturationFraction * latentHeat
					/ std::max(kWaterVapourGasConstant * temperature * temperature, 1e-6f);
				const float adjustment = 1.0f + latentHeat * gasMass * saturationSlope
					/ std::max(heatCapacity, 1e-12f);
				float condensed = excessVapour / std::max(adjustment, 1e-6f);

				if (condensed > 0.0f) {
					// Condensation is fast enough to be limited only by the adjustment above.
					condensed = std::min(condensed, vapourMass);
				}
				else if (condensed < 0.0f && condensateMass > 0.0f) {
					// Evaporation rate capped by the d-squared law:
					// t = rho_d d^2 / (8 D rho_a ln(1+B)).
					float wanted = std::min(-condensed, condensateMass);
					const float transferNumber = (saturationFraction - currentFraction)
						/ std::max(1.0f - saturationFraction, 1e-6f);
					const float diameter = std::max(material.condensate.particleDiameter, 1e-9f);
					const float evaporationTime = material.condensate.materialDensity * diameter * diameter
						/ std::max(8.0f * kVapourDiffusivity * ambient.density
							* std::log(1.0f + std::max(transferNumber, 1e-6f)), 1e-12f);
					const float fraction = 1.0f - std::exp(-dt / std::max(evaporationTime, 1e-6f));
					wanted = std::min(wanted, condensateMass * fraction);
					condensed = -wanted;
				}
				else {
					condensed = 0.0f;
				}

				if (condensed != 0.0f) {
					condensateMass = std::max(condensateMass + condensed, 0.0f);
					vapourMass = std::clamp(vapourMass - condensed, 0.0f, gasMass);
					// Latent heat: condensing warms, evaporating cools.
					temperature += latentHeat * condensed / heatCapacity;
				}
			}

			parcels.gasMass[i] = gasMass;
			parcels.vapourMass[i] = std::clamp(vapourMass, 0.0f, gasMass);
			parcels.condensateMass[i] = condensateMass;
			parcels.gasConstant[i] = gasConstant;
			parcels.gasSpecificHeat[i] = gasSpecificHeat;
			parcels.temperature[i] = std::clamp(temperature, 50.0f, 3000.0f);

			const ParcelThermo thermo = ComputeThermo(parcels.gasMass[i], parcels.gasConstant[i],
				parcels.gasSpecificHeat[i], aerosolMass, parcels.condensateMass[i],
				parcels.temperature[i], ambient.pressure, material);
			parcels.radius[i] = thermo.radius;
			parcels.density[i] = thermo.density;

			// Latch lift-off once lighter than the surrounding air.
			if (thermo.density < scratch.airDensity[i]) {
				parcels.flags[i] |= ParcelFlag_LiftedOff;
			}
		}
	}
}
