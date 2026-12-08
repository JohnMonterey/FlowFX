#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <cstdint>

// Procedural turbulence: divergence-free curl noise (Bridson et al. 2007) with
// octave amplitudes and rates from Kolmogorov scaling. A planar boundary is
// supported with free-slip, so flow slides along the ground but not through it.
namespace FlowFX
{
	// Noise value with its analytic gradient. Curl from analytic gradients costs
	// 3 evaluations instead of 18 with finite differences.
	struct NoiseSample {
		float value = 0.0f;
		glm::vec3 gradient = glm::vec3(0.0f);
	};

	// Perlin-style gradient noise with quintic fade and exact derivative.
	// Range is roughly [-1, 1].
	NoiseSample GradientNoise(const glm::vec3& p, uint32_t seed);

	// Cheap scalar fBm for emitter jitter.
	float FractalNoise(const glm::vec3& p, uint32_t seed, int octaves, float lacunarity = 2.0f,
		float gain = 0.5f);

	// Billow noise: fBm of |gradient noise|, giving rounded lobes with sharp
	// creases. Zero mean and same RMS as FractalNoise, so it can replace it
	// without retuning.
	float BillowNoise(const glm::vec3& p, uint32_t seed, int octaves, float lacunarity = 2.0f,
		float gain = 0.5f);

	// Ground plane the turbulence must not flow through. Other colliders are
	// handled per parcel by the collision module.
	struct NoiseBoundary {
		bool enabled = false;
		glm::vec3 normal = glm::vec3(0.0f, 1.0f, 0.0f);
		float planeOffset = 0.0f;   // plane is dot(normal, x) == planeOffset
		// m. Should be comparable to the largest eddy or billows get clipped.
		float rampDistance = 0.5f;
	};

	struct CurlNoiseParams {
		float velocityScale = 0.5f;         // m/s, RMS of the largest eddy
		float integralLengthScale = 0.6f;   // m, largest eddy size
		int octaves = 4;
		float lacunarity = 2.0f;
		// Multiplier on the Kolmogorov turnover rate. Lower holds structures
		// together longer.
		float timeScale = 1.0f;
		uint32_t seed = 0x9E3779B9u;
	};

	// Divergence-free turbulent velocity. `eddyCutoff` (m) fades out octaves
	// smaller than the sampling parcel, which would average out over it.
	glm::vec3 CurlNoiseVelocity(const glm::vec3& worldPosition, float timeSeconds,
		const CurlNoiseParams& params, const NoiseBoundary& boundary, float eddyCutoff = 0.0f);
}
