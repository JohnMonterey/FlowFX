#include "FlowFX/FlowFXNoise.h"

#include <algorithm>
#include <cmath>

namespace FlowFX
{
	namespace {
		// Murmur-style integer finaliser. Deterministic across platforms so
		// replays stay in sync.
		inline uint32_t HashU32(uint32_t x) {
			x ^= x >> 16;
			x *= 0x7FEB352Du;
			x ^= x >> 15;
			x *= 0x846CA68Bu;
			x ^= x >> 16;
			return x;
		}

		inline uint32_t HashLattice(const glm::ivec3& cell, const uint32_t seed) {
			uint32_t h = seed;
			h = HashU32(h ^ static_cast<uint32_t>(cell.x) * 0x9E3779B9u);
			h = HashU32(h ^ static_cast<uint32_t>(cell.y) * 0x85EBCA6Bu);
			h = HashU32(h ^ static_cast<uint32_t>(cell.z) * 0xC2B2AE35u);
			return h;
		}

		// Random unit gradient per lattice cell; better distributed than
		// Perlin's 12 edge vectors.
		inline glm::vec3 LatticeGradient(const glm::ivec3& cell, const uint32_t seed) {
			const uint32_t h = HashLattice(cell, seed);
			const float x = static_cast<float>(h & 0xFFFFu) * (2.0f / 65535.0f) - 1.0f;
			const float y = static_cast<float>((h >> 8) & 0xFFFFu) * (2.0f / 65535.0f) - 1.0f;
			const float z = static_cast<float>((h >> 16) & 0xFFFFu) * (2.0f / 65535.0f) - 1.0f;
			const glm::vec3 g(x, y, z);
			const float lengthSquared = glm::dot(g, g);
			if (lengthSquared < 1e-8f) {
				return glm::vec3(0.0f, 1.0f, 0.0f);
			}
			return g * (1.0f / std::sqrt(lengthSquared));
		}
	}

	NoiseSample GradientNoise(const glm::vec3& p, const uint32_t seed) {
		const glm::vec3 floorP(std::floor(p.x), std::floor(p.y), std::floor(p.z));
		const glm::ivec3 cell(static_cast<int>(floorP.x), static_cast<int>(floorP.y), static_cast<int>(floorP.z));
		const glm::vec3 w = p - floorP;

		// Quintic fade and derivative. C2 continuity keeps curl noise free of
		// lattice creases.
		const glm::vec3 u = w * w * w * (w * (w * 6.0f - 15.0f) + 10.0f);
		const glm::vec3 du = 30.0f * w * w * (w * (w - 2.0f) + 1.0f);

		const glm::vec3 ga = LatticeGradient(cell + glm::ivec3(0, 0, 0), seed);
		const glm::vec3 gb = LatticeGradient(cell + glm::ivec3(1, 0, 0), seed);
		const glm::vec3 gc = LatticeGradient(cell + glm::ivec3(0, 1, 0), seed);
		const glm::vec3 gd = LatticeGradient(cell + glm::ivec3(1, 1, 0), seed);
		const glm::vec3 ge = LatticeGradient(cell + glm::ivec3(0, 0, 1), seed);
		const glm::vec3 gf = LatticeGradient(cell + glm::ivec3(1, 0, 1), seed);
		const glm::vec3 gg = LatticeGradient(cell + glm::ivec3(0, 1, 1), seed);
		const glm::vec3 gh = LatticeGradient(cell + glm::ivec3(1, 1, 1), seed);

		const float va = glm::dot(ga, w - glm::vec3(0.0f, 0.0f, 0.0f));
		const float vb = glm::dot(gb, w - glm::vec3(1.0f, 0.0f, 0.0f));
		const float vc = glm::dot(gc, w - glm::vec3(0.0f, 1.0f, 0.0f));
		const float vd = glm::dot(gd, w - glm::vec3(1.0f, 1.0f, 0.0f));
		const float ve = glm::dot(ge, w - glm::vec3(0.0f, 0.0f, 1.0f));
		const float vf = glm::dot(gf, w - glm::vec3(1.0f, 0.0f, 1.0f));
		const float vg = glm::dot(gg, w - glm::vec3(0.0f, 1.0f, 1.0f));
		const float vh = glm::dot(gh, w - glm::vec3(1.0f, 1.0f, 1.0f));

		// Trilinear blend in multilinear form so the coefficients can be reused
		// for the derivative.
		const float k0 = va;
		const float k1 = vb - va;
		const float k2 = vc - va;
		const float k3 = ve - va;
		const float k4 = va - vb - vc + vd;
		const float k5 = va - vc - ve + vg;
		const float k6 = va - vb - ve + vf;
		const float k7 = -va + vb + vc - vd + ve - vf - vg + vh;

		NoiseSample out{};
		out.value = k0 + k1 * u.x + k2 * u.y + k3 * u.z
			+ k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x
			+ k7 * u.x * u.y * u.z;

		// Interpolated corner gradients plus fade derivative times corner values.
		const glm::vec3 gk0 = ga;
		const glm::vec3 gk1 = gb - ga;
		const glm::vec3 gk2 = gc - ga;
		const glm::vec3 gk3 = ge - ga;
		const glm::vec3 gk4 = ga - gb - gc + gd;
		const glm::vec3 gk5 = ga - gc - ge + gg;
		const glm::vec3 gk6 = ga - gb - ge + gf;
		const glm::vec3 gk7 = -ga + gb + gc - gd + ge - gf - gg + gh;

		out.gradient = gk0 + gk1 * u.x + gk2 * u.y + gk3 * u.z
			+ gk4 * (u.x * u.y) + gk5 * (u.y * u.z) + gk6 * (u.z * u.x)
			+ gk7 * (u.x * u.y * u.z);

		out.gradient.x += du.x * (k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z);
		out.gradient.y += du.y * (k2 + k4 * u.x + k5 * u.z + k7 * u.z * u.x);
		out.gradient.z += du.z * (k3 + k5 * u.y + k6 * u.x + k7 * u.x * u.y);
		return out;
	}

	float FractalNoise(const glm::vec3& p, const uint32_t seed, const int octaves,
		const float lacunarity, const float gain) {
		float sum = 0.0f;
		float amplitude = 1.0f;
		float normalization = 0.0f;
		float frequency = 1.0f;
		const int count = std::clamp(octaves, 1, 8);
		for (int octave = 0; octave < count; ++octave) {
			sum += amplitude * GradientNoise(p * frequency, seed + static_cast<uint32_t>(octave) * 0x27D4EB2Du).value;
			normalization += amplitude;
			amplitude *= gain;
			frequency *= lacunarity;
		}
		return normalization > 0.0f ? sum / normalization : 0.0f;
	}

	float BillowNoise(const glm::vec3& p, const uint32_t seed, const int octaves,
		const float lacunarity, const float gain) {
		// Measured: GradientNoise RMS is 0.189; |GradientNoise| has mean 0.155
		// and std dev 0.110. Recentre and rescale to match FractalNoise.
		constexpr float kFoldedMean = 0.155f;
		constexpr float kRmsMatch = 0.189f / 0.110f;
		float sum = 0.0f;
		float amplitude = 1.0f;
		float normalization = 0.0f;
		float frequency = 1.0f;
		const int count = std::clamp(octaves, 1, 8);
		for (int octave = 0; octave < count; ++octave) {
			const float folded = std::abs(GradientNoise(p * frequency, seed + static_cast<uint32_t>(octave) * 0x27D4EB2Du).value);
			sum += amplitude * (folded - kFoldedMean) * kRmsMatch;
			normalization += amplitude;
			amplitude *= gain;
			frequency *= lacunarity;
		}
		return normalization > 0.0f ? sum / normalization : 0.0f;
	}

	glm::vec3 CurlNoiseVelocity(const glm::vec3& worldPosition, const float timeSeconds,
		const CurlNoiseParams& params, const NoiseBoundary& boundary, const float eddyCutoff) {
		const float integralScale = std::max(params.integralLengthScale, 1e-3f);
		const float velocityScale = params.velocityScale;
		if (velocityScale <= 0.0f) {
			return glm::vec3(0.0f);
		}

		// Ramp the potential to zero at the wall. curl(ramp * psi) =
		// ramp * curl(psi) + grad(ramp) x psi; the second term is what blocks
		// flow through the wall, so it must be kept.
		float ramp = 1.0f;
		glm::vec3 rampGradient(0.0f);
		if (boundary.enabled) {
			const float rampDistance = std::max(boundary.rampDistance, 1e-3f);
			const float distance = glm::dot(boundary.normal, worldPosition) - boundary.planeOffset;
			if (distance < rampDistance) {
				const float t = std::clamp(distance / rampDistance, 0.0f, 1.0f);
				// Quadratic ease-out rather than smoothstep: a non-zero slope at
				// the wall gives free-slip instead of no-slip.
				ramp = t * (2.0f - t);
				const float dRamp = 2.0f * (1.0f - t) / rampDistance;
				rampGradient = boundary.normal * dRamp;
			}
		}

		glm::vec3 velocity(0.0f);
		const int octaveCount = std::clamp(params.octaves, 1, 6);
		for (int octave = 0; octave < octaveCount; ++octave) {
			const float frequencyScale = std::pow(std::max(params.lacunarity, 1.01f), static_cast<float>(octave));
			const float eddySize = integralScale / frequencyScale;

			// Kolmogorov scaling: u ~ L^(1/3). Since v = curl(psi) ~ psi/L, the
			// potential scales as u*L.
			const float sizeRatio = eddySize / integralScale;
			const float octaveVelocity = velocityScale * std::cbrt(sizeRatio);
			float potentialAmplitude = octaveVelocity * eddySize;

			// Fade eddies smaller than the parcel; it averages over them.
			if (eddyCutoff > 0.0f) {
				const float ratio = eddySize / std::max(eddyCutoff, 1e-4f);
				potentialAmplitude *= std::clamp(ratio * ratio, 0.0f, 1.0f);
			}
			// Skip negligible octaves; each one costs three noise evaluations.
			if (potentialAmplitude <= 1e-3f * velocityScale * integralScale) {
				continue;
			}

			// Turnover time L/u ~ L^(2/3): small eddies evolve faster.
			const float turnoverRate = params.timeScale * octaveVelocity / std::max(eddySize, 1e-4f);
			const float phase = timeSeconds * turnoverRate;

			// Three independent potential components, offset and animated along
			// different axes so there is no preferred plane.
			const glm::vec3 base = worldPosition / eddySize;
			const uint32_t octaveSeed = params.seed + static_cast<uint32_t>(octave) * 0x68E31DA4u;
			const NoiseSample nx = GradientNoise(base + glm::vec3(phase * 0.41f, 0.0f, 0.0f) + glm::vec3(0.0f), octaveSeed);
			const NoiseSample ny = GradientNoise(base + glm::vec3(0.0f, phase * 0.37f, 0.0f) + glm::vec3(31.416f, 17.0f, 5.5f), octaveSeed ^ 0xB5297A4Du);
			const NoiseSample nz = GradientNoise(base + glm::vec3(0.0f, 0.0f, phase * 0.43f) + glm::vec3(-7.25f, 45.9f, 23.1f), octaveSeed ^ 0x1B56C4E9u);

			// Noise gradients are in eddy-scaled space; convert to world space.
			const float inverseEddySize = 1.0f / eddySize;
			const glm::vec3 psi(nx.value, ny.value, nz.value);
			const glm::vec3 gradPsiX = nx.gradient * inverseEddySize;
			const glm::vec3 gradPsiY = ny.gradient * inverseEddySize;
			const glm::vec3 gradPsiZ = nz.gradient * inverseEddySize;

			const glm::vec3 curl(
				gradPsiZ.y - gradPsiY.z,
				gradPsiX.z - gradPsiZ.x,
				gradPsiY.x - gradPsiX.y);

			velocity += potentialAmplitude * (ramp * curl + glm::cross(rampGradient, psi));
		}
		return velocity;
	}
}
