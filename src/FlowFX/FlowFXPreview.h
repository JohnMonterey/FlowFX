#pragma once

#include "FlowFX/FlowFXMixingField.h"
#include "FlowFX/FlowFXNoise.h"
#include "FlowFX/FlowFXRenderView.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// Offline CPU compositor for a RenderView: sky, ground plane and billboards.
// Used for look development and regression images, and as the reference for
// the billboard profile and compositing the GPU pass should match.
namespace FlowFX
{
	struct PreviewCamera {
		glm::vec3 position = glm::vec3(0.0f, 1.6f, -6.0f);
		glm::vec3 target = glm::vec3(0.0f, 1.0f, 0.0f);
		glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f);
		float fovYDegrees = 45.0f;
		uint32_t width = 960u;
		uint32_t height = 540u;

		// Includes frustum planes.
		RenderCamera ToRenderCamera() const;
	};

	struct PreviewSettings {
		// Sky radiance, on the same scale as RenderLight::intensity. A clear sky
		// gives about a tenth of the sun's irradiance, so against a sun of 3.0 these
		// sit near 0.1. Too much ambient flattens the shading in the smoke.
		glm::vec3 zenithColor = glm::vec3(0.055f, 0.090f, 0.165f);
		glm::vec3 horizonColor = glm::vec3(0.155f, 0.175f, 0.200f);
		glm::vec3 groundAlbedo = glm::vec3(0.19f, 0.185f, 0.18f);
		// Floor checker colour; set equal to groundAlbedo to disable.
		glm::vec3 groundAlbedoAlt = glm::vec3(0.24f, 0.235f, 0.23f);
		float checkerSize = 1.0f;     // m
		bool drawGround = true;
		float exposure = 1.0f;  // linear, applied before tone mapping
		// Soft particle fade distance near geometry, as a multiple of parcel radius.
		float softFadeScale = 1.0f;
		// Extra ambient darkening from the solver's crowding field. Off by default:
		// the field is coarse and its cell boundaries show as creases in the smoke.
		float crowdingOcclusion = 0.0f;
		float farDistance = 400.0f;

		// Density noise strength. Sampled in world space rather than per billboard
		// so overlapping parcels agree on where the wisps and holes are and read
		// as one volume. A GPU version should sample a tiling 3D noise texture.
		float densityDetailStrength = 0.85f;
		// How far noise pushes the silhouette in and out, as a fraction of radius.
		// Dense parcels stay near-opaque however much their density is modulated,
		// so the edge is the only place detail can show.
		float silhouetteErosion = 0.45f;
		// Largest feature size, m, scaled by parcel size.
		float densityFeatureSize = 0.55f;
		int densityDetailOctaves = 3;
		// Billow noise gives creased, lobed edges; plain fractal noise reads as cotton wool.
		bool billowDensityDetail = true;
		// Scrolls the noise so detail isn't pinned to world space as smoke moves.
		float densityDetailTime = 0.0f;
	};

	// Linear RGB, row major, top row first.
	struct PreviewImage {
		uint32_t width = 0u;
		uint32_t height = 0u;
		std::vector<glm::vec3> pixels;
	};

	// Draws sky, ground, then billboards back to front. `lights` should match
	// the list the RenderView was built with. `occlusion` is the solver's
	// crowding field for optional ambient occlusion; may be nullptr.
	PreviewImage RenderPreview(const RenderView& view, const PreviewCamera& camera,
		const std::vector<RenderLight>& lights, const PreviewSettings& settings,
		const MixingField* occlusion = nullptr);

	// Tone maps and encodes to 8-bit sRGB, three bytes per pixel.
	std::vector<uint8_t> EncodeSRGB(const PreviewImage& image, float exposure = 1.0f);

	// Optical depth through a uniform sphere at normalised impact parameter u,
	// relative to the depth through the centre. A chord at offset u has length
	// 2r*sqrt(1-u^2); unlike a Gaussian this leaves no haze outside the rim.
	inline float SphericalChordProfile(const float u) {
		const float clamped = glm::clamp(u, 0.0f, 1.0f);
		return std::sqrt(std::max(1.0f - clamped * clamped, 0.0f));
	}
}
