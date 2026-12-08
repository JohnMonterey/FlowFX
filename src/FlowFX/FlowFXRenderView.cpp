#include "FlowFX/FlowFXRenderView.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cmath>
#include <limits>

namespace FlowFX
{
	namespace {
		// Order-preserving float -> uint32 mapping for radix sorting.
		inline uint32_t FloatSortKey(const float value) {
			uint32_t bits = 0u;
			std::memcpy(&bits, &value, sizeof(bits));
			return (bits & 0x80000000u) ? ~bits : (bits | 0x80000000u);
		}

		// Rec.709 linear luminance.
		inline float Luminance(const glm::vec3& value) {
			return glm::dot(value, glm::vec3(0.2126f, 0.7152f, 0.0722f));
		}
	}

	// ---- ShadowVolume ----

	void ShadowVolume::Build(const System& system, const glm::vec3& lightDirection, const uint32_t resolution) {
		const ParcelPool& parcels = system.Parcels();
		const size_t count = parcels.Size();
		if (count == 0u) {
			m_Resolution = 0u;
			return;
		}

		m_Axis = glm::length(lightDirection) > 1e-6f
			? glm::normalize(lightDirection)
			: glm::vec3(0.0f, -1.0f, 0.0f);
		GroundTangentBasis(m_Axis, m_Tangent, m_Bitangent);

		glm::vec2 minBounds(std::numeric_limits<float>::max());
		glm::vec2 maxBounds(std::numeric_limits<float>::lowest());
		float maxRadius = 0.0f;
		for (size_t i = 0; i < count; ++i) {
			const glm::vec2 projected(glm::dot(parcels.position[i], m_Tangent),
				glm::dot(parcels.position[i], m_Bitangent));
			minBounds = glm::min(minBounds, projected);
			maxBounds = glm::max(maxBounds, projected);
			maxRadius = std::max(maxRadius, parcels.radius[i]);
		}
		minBounds -= glm::vec2(maxRadius);
		maxBounds += glm::vec2(maxRadius);

		m_Resolution = std::clamp(resolution, 8u, 1024u);
		const glm::vec2 extent = glm::max(maxBounds - minBounds, glm::vec2(1e-3f));
		m_CellSize = std::max(std::max(extent.x, extent.y) / static_cast<float>(m_Resolution), 1e-4f);
		m_Origin = minBounds;

		const size_t cells = static_cast<size_t>(m_Resolution) * m_Resolution;
		m_OpticalDepth.assign(cells, 0.0f);
		m_DepthMoment1.assign(cells, 0.0f);
		m_DepthMoment2.assign(cells, 0.0f);

		const float cellArea = m_CellSize * m_CellSize;
		for (size_t i = 0; i < count; ++i) {
			const SmokeMaterial& material = system.GetMaterial(parcels.materialIndex[i]);
			const glm::vec3 extinction = material.AerosolExtinction() * parcels.aerosolMass[i]
				+ material.CondensateExtinction() * parcels.condensateMass[i];
			const float extinctionLuminance = Luminance(extinction);
			if (extinctionLuminance <= 0.0f) {
				continue;
			}
			const float radius = std::max(parcels.radius[i], 1e-4f);
			const float depth = glm::dot(parcels.position[i], m_Axis);
			const glm::vec2 projected(glm::dot(parcels.position[i], m_Tangent),
				glm::dot(parcels.position[i], m_Bitangent));
			const glm::vec2 local = (projected - m_Origin) / m_CellSize;
			const int centreX = std::clamp(static_cast<int>(local.x), 0, static_cast<int>(m_Resolution) - 1);
			const int centreY = std::clamp(static_cast<int>(local.y), 0, static_cast<int>(m_Resolution) - 1);

			const float footprintRadius = radius / m_CellSize;
			const int span = std::clamp(static_cast<int>(std::ceil(footprintRadius)), 0, 8);
			const float clampedRadius = std::min(footprintRadius, static_cast<float>(span) + 0.5f);
			const float coveredCells = std::max(glm::pi<float>() * clampedRadius * clampedRadius, 1.0f);
			const float perCell = extinctionLuminance / (coveredCells * cellArea);
			const float footprintSquared = footprintRadius * footprintRadius + 1.0f;

			for (int dy = -span; dy <= span; ++dy) {
				const int cy = centreY + dy;
				if (cy < 0 || cy >= static_cast<int>(m_Resolution)) {
					continue;
				}
				const size_t row = static_cast<size_t>(cy) * m_Resolution;
				for (int dx = -span; dx <= span; ++dx) {
					if (static_cast<float>(dx * dx + dy * dy) > footprintSquared) {
						continue;
					}
					const int cx = centreX + dx;
					if (cx < 0 || cx >= static_cast<int>(m_Resolution)) {
						continue;
					}
					const size_t index = row + static_cast<size_t>(cx);
					m_OpticalDepth[index] += perCell;
					m_DepthMoment1[index] += perCell * depth;
					// Include the parcel's own depth variance (r^2/3 for a slab of
					// half-width r) so single-parcel columns get a sensible spread.
					m_DepthMoment2[index] += perCell * (depth * depth + radius * radius / 3.0f);
				}
			}
		}

	}

	float ShadowVolume::SampleBilinear(const std::vector<float>& field, const glm::vec2& lightSpaceXY) const {
		if (IsEmpty() || field.empty()) {
			return 0.0f;
		}
		const glm::vec2 local = (lightSpaceXY - m_Origin) / m_CellSize - glm::vec2(0.5f);
		const glm::vec2 base(std::floor(local.x), std::floor(local.y));
		const glm::vec2 frac = local - base;
		float total = 0.0f;
		for (int dy = 0; dy < 2; ++dy) {
			for (int dx = 0; dx < 2; ++dx) {
				const int cx = static_cast<int>(base.x) + dx;
				const int cy = static_cast<int>(base.y) + dy;
				if (cx < 0 || cy < 0 || cx >= static_cast<int>(m_Resolution) || cy >= static_cast<int>(m_Resolution)) {
					continue;
				}
				const float wx = dx ? frac.x : 1.0f - frac.x;
				const float wy = dy ? frac.y : 1.0f - frac.y;
				total += wx * wy * field[static_cast<size_t>(cy) * m_Resolution + static_cast<size_t>(cx)];
			}
		}
		return total;
	}

	float ShadowVolume::SampleOpticalDepth(const glm::vec3& worldPosition) const {
		if (IsEmpty()) {
			return 0.0f;
		}
		const glm::vec2 lightSpaceXY(glm::dot(worldPosition, m_Tangent), glm::dot(worldPosition, m_Bitangent));
		const float columnDepth = SampleBilinear(m_OpticalDepth, lightSpaceXY);
		if (columnDepth <= 1e-6f) {
			return 0.0f;
		}
		const float meanDepth = SampleBilinear(m_DepthMoment1, lightSpaceXY) / columnDepth;
		const float meanSquare = SampleBilinear(m_DepthMoment2, lightSpaceXY) / columnDepth;
		const float variance = std::max(meanSquare - meanDepth * meanDepth, 1e-8f);
		// Uniform slab of half-width h has variance h^2/3.
		const float halfThickness = std::max(std::sqrt(3.0f * variance), 1e-4f);

		// Fraction of the slab in front of the point. Crude but continuous,
		// which avoids hard edges in the per-pixel lookup.
		const float along = glm::clamp(
			(glm::dot(worldPosition, m_Axis) - (meanDepth - halfThickness)) / (2.0f * halfThickness),
			0.0f, 1.0f);
		return columnDepth * along;
	}

	// ---- Self-shadowing ----

	void RenderView::BuildShadows(System& system, const RenderLight& light, const float deltaTime) {
		ParcelPool& parcels = system.ParcelsForLighting();
		const size_t count = parcels.Size();
		if (count == 0u) {
			return;
		}

		// Light-space basis: w along the light, u/v across it.
		const glm::vec3 w = glm::length(light.direction) > 1e-6f
			? glm::normalize(light.direction)
			: glm::vec3(0.0f, -1.0f, 0.0f);
		glm::vec3 u(0.0f);
		glm::vec3 v(0.0f);
		GroundTangentBasis(w, u, v);

		// Fit the column buffer to the smoke, padded by the largest radius.
		glm::vec2 minBounds(std::numeric_limits<float>::max());
		glm::vec2 maxBounds(std::numeric_limits<float>::lowest());
		float maxRadius = 0.0f;
		for (size_t i = 0; i < count; ++i) {
			const glm::vec2 projected(glm::dot(parcels.position[i], u), glm::dot(parcels.position[i], v));
			minBounds = glm::min(minBounds, projected);
			maxBounds = glm::max(maxBounds, projected);
			maxRadius = std::max(maxRadius, parcels.radius[i]);
		}
		minBounds -= glm::vec2(maxRadius);
		maxBounds += glm::vec2(maxRadius);

		const uint32_t resolution = std::clamp(settings.shadowResolution, 8u, 1024u);
		const glm::vec2 extent = glm::max(maxBounds - minBounds, glm::vec2(1e-3f));
		const float cellSize = std::max(std::max(extent.x, extent.y) / static_cast<float>(resolution), 1e-4f);
		const float cellArea = cellSize * cellSize;

		m_ShadowColumns.assign(static_cast<size_t>(resolution) * resolution, 0.0f);

		// Walk parcels in order along the light, accumulating as we go, so each
		// parcel reads the optical depth of everything in front of it.
		m_ShadowDepths.resize(count);
		m_ShadowOrder.resize(count);
		for (size_t i = 0; i < count; ++i) {
			m_ShadowDepths[i] = glm::dot(parcels.position[i], w);
			m_ShadowOrder[i] = static_cast<uint32_t>(i);
		}
		std::sort(m_ShadowOrder.begin(), m_ShadowOrder.end(),
			[this](const uint32_t a, const uint32_t b) { return m_ShadowDepths[a] < m_ShadowDepths[b]; });

		const float smoothing = deltaTime > 0.0f && settings.shadowSmoothingTime > 0.0f
			? 1.0f - std::exp(-deltaTime / settings.shadowSmoothingTime)
			: 1.0f;

		for (const uint32_t index : m_ShadowOrder) {
			const SmokeMaterial& material = system.GetMaterial(parcels.materialIndex[index]);
			const float radius = std::max(parcels.radius[index], 1e-4f);
			const glm::vec2 projected(glm::dot(parcels.position[index], u), glm::dot(parcels.position[index], v));
			const glm::vec2 local = (projected - minBounds) / cellSize;

			const int centreX = std::clamp(static_cast<int>(local.x), 0, static_cast<int>(resolution) - 1);
			const int centreY = std::clamp(static_cast<int>(local.y), 0, static_cast<int>(resolution) - 1);
			const float occludingDepth = m_ShadowColumns[static_cast<size_t>(centreY) * resolution + centreX];

			const glm::vec3 extinction = material.AerosolExtinction() * parcels.aerosolMass[index]
				+ material.CondensateExtinction() * parcels.condensateMass[index];
			const glm::vec3 transmittance = glm::exp(-extinction * (occludingDepth / std::max(Luminance(extinction), 1e-6f)));
			// Temporal smoothing to remove sparkle.
			parcels.lightTransmittance[index] += (glm::clamp(transmittance, glm::vec3(0.0f), glm::vec3(1.0f))
				- parcels.lightTransmittance[index]) * smoothing;

			// Splat this parcel's extinction over its projected disc. Covered
			// cell count comes from pi*r^2 to avoid a second pass over the stencil.
			const float footprintRadius = radius / cellSize;
			const int span = std::clamp(static_cast<int>(std::ceil(footprintRadius)), 0, 8);
			const float extinctionLuminance = Luminance(extinction);
			const float clampedRadius = std::min(footprintRadius, static_cast<float>(span) + 0.5f);
			const float coveredCells = std::max(glm::pi<float>() * clampedRadius * clampedRadius, 1.0f);
			const float perCell = extinctionLuminance / (coveredCells * cellArea);
			const float footprintSquared = footprintRadius * footprintRadius + 1.0f;
			for (int dy = -span; dy <= span; ++dy) {
				const int cy = centreY + dy;
				if (cy < 0 || cy >= static_cast<int>(resolution)) {
					continue;
				}
				const size_t row = static_cast<size_t>(cy) * resolution;
				for (int dx = -span; dx <= span; ++dx) {
					if (static_cast<float>(dx * dx + dy * dy) > footprintSquared) {
						continue;
					}
					const int cx = centreX + dx;
					if (cx < 0 || cx >= static_cast<int>(resolution)) {
						continue;
					}
					m_ShadowColumns[row + cx] += perCell;
				}
			}
		}
	}

	// ---- Sorting ----

	void RenderView::SortBackToFront(const glm::vec3& cameraPosition) {
		const size_t count = m_Billboards.size();
		if (count < 2u) {
			return;
		}
		m_SortKeys.resize(count);
		m_SortIndices.resize(count);
		for (size_t i = 0; i < count; ++i) {
			const glm::vec3 delta = glm::vec3(m_Billboards[i].positionRadius) - cameraPosition;
			// Negated squared distance so ascending order is back to front.
			m_SortKeys[i] = FloatSortKey(-glm::dot(delta, delta));
			m_SortIndices[i] = static_cast<uint32_t>(i);
		}

		// Two-pass 16-bit LSD radix sort.
		m_SortKeysScratch.resize(count);
		m_SortIndicesScratch.resize(count);
		m_Histogram.resize(65536u);
		for (int pass = 0; pass < 2; ++pass) {
			std::fill(m_Histogram.begin(), m_Histogram.end(), 0u);
			const int shift = pass * 16;
			for (size_t i = 0; i < count; ++i) {
				++m_Histogram[(m_SortKeys[i] >> shift) & 0xFFFFu];
			}
			uint32_t sum = 0u;
			for (size_t bucket = 0; bucket < m_Histogram.size(); ++bucket) {
				const uint32_t bucketCount = m_Histogram[bucket];
				m_Histogram[bucket] = sum;
				sum += bucketCount;
			}
			for (size_t i = 0; i < count; ++i) {
				const uint32_t bucket = (m_SortKeys[i] >> shift) & 0xFFFFu;
				const uint32_t destination = m_Histogram[bucket]++;
				m_SortKeysScratch[destination] = m_SortKeys[i];
				m_SortIndicesScratch[destination] = m_SortIndices[i];
			}
			m_SortKeys.swap(m_SortKeysScratch);
			m_SortIndices.swap(m_SortIndicesScratch);
		}

		m_SortedBillboards.resize(count);
		for (size_t i = 0; i < count; ++i) {
			m_SortedBillboards[i] = m_Billboards[m_SortIndices[i]];
		}
		m_Billboards.swap(m_SortedBillboards);
	}

	// ---- Build ----

	void RenderView::Build(System& system, const RenderCamera& camera,
		const std::vector<RenderLight>& lights, const float deltaTime) {
		const auto startTime = std::chrono::steady_clock::now();
		m_Stats = RenderViewStats{};
		m_Billboards.clear();

		const size_t count = system.Parcels().Size();
		m_Stats.candidateCount = count;
		if (count == 0u) {
			m_BoundsMin = glm::vec3(0.0f);
			m_BoundsMax = glm::vec3(0.0f);
			return;
		}

		// Only the first shadow-casting light is used.
		for (const RenderLight& light : lights) {
			if (light.castsVolumetricShadow) {
				BuildShadows(system, light, deltaTime);
				// Per-pixel shadows. The per-parcel transmittance is still used
				// for ambient occlusion and as a fallback.
				m_ShadowVolume.Build(system, light.direction, settings.shadowResolution);
				break;
			}
		}

		const ParcelPool& parcels = system.Parcels();
		// Solver's crowding field, reused as volumetric AO.
		const MixingField& crowding = system.MixingFieldRef();
		const glm::vec3 up = glm::length(system.GetAtmosphere().up) > 1e-6f
			? glm::normalize(system.GetAtmosphere().up)
			: glm::vec3(0.0f, 1.0f, 0.0f);

		m_Billboards.reserve(count);
		m_BoundsMin = glm::vec3(std::numeric_limits<float>::max());
		m_BoundsMax = glm::vec3(std::numeric_limits<float>::lowest());

		for (size_t i = 0; i < count; ++i) {
			const glm::vec3 position = parcels.position[i];
			const float radius = std::max(parcels.radius[i], 1e-4f);

			if (camera.useFrustumCulling) {
				bool outside = false;
				for (const glm::vec4& plane : camera.frustumPlanes) {
					if (glm::dot(glm::vec3(plane), position) + plane.w < -radius) {
						outside = true;
						break;
					}
				}
				if (outside) {
					++m_Stats.culledByFrustum;
					continue;
				}
			}

			const SmokeMaterial& material = system.GetMaterial(parcels.materialIndex[i]);
			const glm::vec3 opticalDepth = ComputeOpticalDepth(parcels.aerosolMass[i],
				parcels.condensateMass[i], radius, material);
			const float alpha = 1.0f - std::exp(-Luminance(opticalDepth));
			if (alpha < settings.minimumOpacity) {
				++m_Stats.culledByOpacity;
				continue;
			}

			// Blend aerosol and condensate optics by extinction weight.
			const float aerosolWeight = parcels.aerosolMass[i] * material.aerosol.massExtinction;
			const float condensateWeight = parcels.condensateMass[i] * material.condensate.massExtinction;
			const float totalWeight = std::max(aerosolWeight + condensateWeight, 1e-12f);
			const float aerosolFraction = aerosolWeight / totalWeight;
			const float albedo = material.aerosol.singleScatteringAlbedo * aerosolFraction
				+ material.condensate.singleScatteringAlbedo * (1.0f - aerosolFraction);
			const float asymmetry = material.aerosol.scatteringAsymmetry * aerosolFraction
				+ material.condensate.scatteringAsymmetry * (1.0f - aerosolFraction);
			const glm::vec3 tint = glm::mix(material.condensate.extinctionTint,
				material.aerosol.extinctionTint, aerosolFraction);

			const glm::vec3 viewDirection = glm::normalize(position - camera.position);
			const glm::vec3 transmittance = parcels.lightTransmittance[i];

			// Beer-powder; saturates fast so only thin wisps darken.
			const float selfOpticalDepth = Luminance(opticalDepth);
			const float powder = 1.0f - std::exp(-selfOpticalDepth * 2.0f);
			const float powderTerm = glm::mix(1.0f, powder,
				glm::clamp(settings.powderStrength, 0.0f, 1.0f));

			// Similarity theory; see RenderViewSettings::multipleScatteringStrength.
			const float reducedAlbedo = glm::clamp(
				albedo * (1.0f - asymmetry) / std::max(1.0f - albedo * asymmetry, 1e-4f), 0.0f, 0.999999f);
			const float diffusion = std::sqrt(std::max(1.0f - reducedAlbedo, 1e-6f));
			const float diffuseReflectance = (1.0f - diffusion) / (1.0f + diffusion);

			glm::vec3 directRadiance(0.0f);
			glm::vec3 ambientRadiance(0.0f);
			for (const RenderLight& light : lights) {
				glm::vec3 lightDirection = light.direction;
				float attenuation = 1.0f;
				if (!light.directional) {
					const glm::vec3 toParcel = position - light.position;
					const float distance = glm::length(toParcel);
					if (distance > light.range) {
						continue;
					}
					lightDirection = distance > 1e-5f ? toParcel / distance : glm::vec3(0.0f, -1.0f, 0.0f);
					// Inverse square with a smooth range window.
					const float falloff = std::max(1.0f - std::pow(distance / light.range, 4.0f), 0.0f);
					attenuation = falloff * falloff / std::max(distance * distance, 0.01f);
				}
				const glm::vec3 incoming = light.color * (light.intensity * attenuation);
				if (Luminance(incoming) <= 1e-6f) {
					continue;
				}
				const float cosTheta = glm::dot(lightDirection, viewDirection);

				// Single scattering, unshadowed; the shader applies the per-pixel
				// shadow.
				directRadiance += incoming * (albedo * powderTerm * HenyeyGreenstein(cosTheta, asymmetry));

				// Multiple scattering: diffuse reflectance over the hemisphere.
				ambientRadiance += incoming * (diffuseReflectance
					* glm::clamp(settings.multipleScatteringStrength, 0.0f, 4.0f) / glm::pi<float>());
			}

			if (Luminance(settings.ambientColor) > 0.0f) {
				glm::vec3 occlusion = glm::mix(glm::vec3(1.0f), transmittance,
					std::clamp(settings.ambientOcclusionStrength, 0.0f, 1.0f));
				if (settings.crowdingOcclusionStrength > 0.0f && !crowding.IsEmpty()) {
					const float volumeFraction = crowding.SampleVolumeFraction(position);
					// Floored so the inside of a dense bank stays dim, not black.
					occlusion *= glm::mix(1.0f, std::max(1.0f - volumeFraction, 0.18f),
						glm::clamp(settings.crowdingOcclusionStrength, 0.0f, 1.0f));
				}
				ambientRadiance += settings.ambientColor * albedo * occlusion;
			}

			directRadiance *= tint;
			ambientRadiance *= tint;
			glm::vec3 emissiveRadiance(0.0f);

			// Incandescence: black body at the parcel temperature.
			const float temperature = parcels.temperature[i];
			if (settings.incandescenceScale > 0.0f && material.emissivity > 0.0f
				&& temperature > material.incandescenceThreshold) {
				const glm::vec3 emissionColor = BlackBodyLinearRGB(temperature);
				// Stefan-Boltzmann T^4, relative to the threshold so it ramps from zero.
				const float threshold = std::max(material.incandescenceThreshold, 1.0f);
				const float ratio = temperature / threshold;
				const float power = ratio * ratio * ratio * ratio - 1.0f;
				emissiveRadiance = emissionColor
					* (material.emissivity * std::max(power, 0.0f) * settings.incandescenceScale);
			}

			BillboardInstance instance{};
			instance.positionRadius = glm::vec4(position, radius);
			// Premultiplied alpha.
			instance.scatter = glm::vec4(directRadiance * alpha, alpha);
			// Emissive goes in the diffuse term so overlying smoke dims it.
			instance.ambient = glm::vec4((ambientRadiance + emissiveRadiance) * alpha, diffusion);

			const bool grounded = (parcels.flags[i] & ParcelFlag_Grounded) != 0u;
			const float lifeFraction = parcels.lifetime[i] > 0.0f
				? std::clamp(parcels.age[i] / parcels.lifetime[i], 0.0f, 1.0f)
				: 0.0f;
			instance.params = glm::vec4(
				parcels.rotation[i],
				grounded ? std::clamp(settings.groundedFlatten, 0.05f, 1.0f) : 1.0f,
				lifeFraction,
				// Soft-particle fade distance scales with parcel size.
				radius);
			m_Billboards.push_back(instance);

			m_BoundsMin = glm::min(m_BoundsMin, position - glm::vec3(radius));
			m_BoundsMax = glm::max(m_BoundsMax, position + glm::vec3(radius));
		}

		m_Stats.visibleCount = m_Billboards.size();
		if (m_Billboards.empty()) {
			m_BoundsMin = glm::vec3(0.0f);
			m_BoundsMax = glm::vec3(0.0f);
		}
		else {
			SortBackToFront(camera.position);
		}

		const auto endTime = std::chrono::steady_clock::now();
		m_Stats.buildMilliseconds = std::chrono::duration<float, std::milli>(endTime - startTime).count();
	}
}
