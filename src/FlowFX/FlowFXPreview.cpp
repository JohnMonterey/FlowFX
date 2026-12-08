#include "FlowFX/FlowFXPreview.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

namespace FlowFX
{
	namespace {
		inline float LinearToSRGB(const float value) {
			const float v = glm::clamp(value, 0.0f, 1.0f);
			return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
		}

		// ACES filmic fit (Narkowicz). Backlit fog easily goes several stops
		// over, and this keeps it from clipping to flat white.
		inline glm::vec3 TonemapACES(const glm::vec3& color) {
			const glm::vec3 x = glm::max(color, glm::vec3(0.0f));
			return glm::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f),
				glm::vec3(0.0f), glm::vec3(1.0f));
		}
	}

	RenderCamera PreviewCamera::ToRenderCamera() const {
		RenderCamera out{};
		out.position = position;
		out.forward = glm::length(target - position) > 1e-6f
			? glm::normalize(target - position)
			: glm::vec3(0.0f, 0.0f, 1.0f);

		const float aspect = static_cast<float>(std::max(width, 1u)) / static_cast<float>(std::max(height, 1u));
		const glm::mat4 viewMatrix = glm::lookAt(position, position + out.forward, up);
		const glm::mat4 projection = glm::perspective(glm::radians(fovYDegrees), aspect, 0.05f, 1000.0f);
		const glm::mat4 viewProjection = projection * viewMatrix;

		// Gribb-Hartmann frustum planes from the view-projection rows.
		const glm::mat4 m = glm::transpose(viewProjection);
		const glm::vec4 rows[4] = {m[0], m[1], m[2], m[3]};
		glm::vec4 planes[6] = {
			rows[3] + rows[0],  // left
			rows[3] - rows[0],  // right
			rows[3] + rows[1],  // bottom
			rows[3] - rows[1],  // top
			rows[3] + rows[2],  // near
			rows[3] - rows[2],  // far
		};
		for (int i = 0; i < 6; ++i) {
			const float length = glm::length(glm::vec3(planes[i]));
			out.frustumPlanes[i] = length > 1e-6f ? planes[i] / length : planes[i];
		}
		out.useFrustumCulling = true;
		return out;
	}

	PreviewImage RenderPreview(const RenderView& view, const PreviewCamera& camera,
		const std::vector<RenderLight>& lights, const PreviewSettings& settings,
		const MixingField* occlusion) {
		PreviewImage image{};
		image.width = std::max(camera.width, 1u);
		image.height = std::max(camera.height, 1u);
		image.pixels.assign(static_cast<size_t>(image.width) * image.height, glm::vec3(0.0f));

		const glm::vec3 forward = glm::length(camera.target - camera.position) > 1e-6f
			? glm::normalize(camera.target - camera.position)
			: glm::vec3(0.0f, 0.0f, 1.0f);
		const glm::vec3 right = glm::normalize(glm::cross(forward, camera.up));
		const glm::vec3 up = glm::cross(right, forward);

		const float aspect = static_cast<float>(image.width) / static_cast<float>(image.height);
		const float tanHalfFov = std::tan(glm::radians(camera.fovYDegrees) * 0.5f);

		// Sun comes from the first directional light so sky and smoke agree.
		glm::vec3 sunDirection(0.0f, -1.0f, 0.0f);
		glm::vec3 sunColor(1.0f);
		for (const RenderLight& light : lights) {
			if (light.directional) {
				sunDirection = glm::normalize(light.direction);
				sunColor = light.color * light.intensity;
				break;
			}
		}
		const glm::vec3 toSun = -sunDirection;

		// ---- Background and ground ------------------------------------
		std::vector<float> sceneDepth(image.pixels.size(), settings.farDistance);
		for (uint32_t y = 0; y < image.height; ++y) {
			for (uint32_t x = 0; x < image.width; ++x) {
				const float ndcX = (2.0f * (static_cast<float>(x) + 0.5f) / static_cast<float>(image.width) - 1.0f) * aspect * tanHalfFov;
				const float ndcY = (1.0f - 2.0f * (static_cast<float>(y) + 0.5f) / static_cast<float>(image.height)) * tanHalfFov;
				const glm::vec3 rayDirection = glm::normalize(forward + right * ndcX + up * ndcY);
				const size_t index = static_cast<size_t>(y) * image.width + x;

				const float upComponent = glm::dot(rayDirection, camera.up);
				glm::vec3 color = glm::mix(settings.horizonColor, settings.zenithColor,
					glm::clamp(upComponent * 1.4f, 0.0f, 1.0f));
				// Soft sun disc.
				const float sunDot = glm::dot(rayDirection, toSun);
				if (sunDot > 0.995f) {
					color += sunColor * ((sunDot - 0.995f) / 0.005f) * 4.0f;
				}

				if (settings.drawGround && upComponent < -1e-4f) {
					const float distance = -(glm::dot(camera.position, camera.up)) / upComponent;
					if (distance > 0.0f && distance < settings.farDistance) {
						const glm::vec3 hit = camera.position + rayDirection * distance;
						const float checker = settings.checkerSize > 0.0f
							? static_cast<float>((static_cast<int>(std::floor(hit.x / settings.checkerSize))
								+ static_cast<int>(std::floor(hit.z / settings.checkerSize))) & 1)
							: 0.0f;
						const glm::vec3 albedo = glm::mix(settings.groundAlbedo, settings.groundAlbedoAlt, checker);
						const float lambert = std::max(glm::dot(camera.up, toSun), 0.0f);
						// Lambertian: radiance = albedo/pi * irradiance. The 1/pi keeps
						// the floor on the same scale as the smoke's normalised phase function.
						const glm::vec3 skyRadiance = glm::mix(settings.horizonColor, settings.zenithColor, 0.5f);
						color = albedo * (sunColor * (lambert / glm::pi<float>()) + skyRadiance);
						// Fade to horizon colour with distance.
						color = glm::mix(color, settings.horizonColor,
							glm::clamp(distance / settings.farDistance, 0.0f, 1.0f));
						sceneDepth[index] = distance;
					}
				}
				image.pixels[index] = color;
			}
		}

		// ---- Billboards, back to front ---------------------------------
		// Already sorted by the RenderView; premultiplied over:
		//     dst = src.rgb + dst * (1 - src.a)
		// Each band of rows draws every billboard, clipped to its rows, so bands
		// can run on separate threads and still composite in the same order.
		auto drawBand = [&](const int rowBegin, const int rowEnd) {
			for (const BillboardInstance& billboard : view.Billboards()) {
				const glm::vec3 center = glm::vec3(billboard.positionRadius);
				const float radius = billboard.positionRadius.w;
				const glm::vec3 toCenter = center - camera.position;
				const float viewDepth = glm::dot(toCenter, forward);
				// Skip parcels behind or too close to the camera.
				if (viewDepth <= radius * 0.5f + 0.05f) {
					continue;
				}

				// Treat the projected sphere as a circle; the error is sub-pixel at these sizes.
				const float halfHeightAtDepth = tanHalfFov * viewDepth;
				const float pixelsPerMetre = static_cast<float>(image.height) * 0.5f / halfHeightAtDepth;
				const float screenRadius = radius * pixelsPerMetre;
				if (screenRadius < 0.35f) {
					continue;
				}

				const float centerX = (glm::dot(toCenter, right) / (halfHeightAtDepth * aspect) * 0.5f + 0.5f)
					* static_cast<float>(image.width);
				const float centerY = (0.5f - glm::dot(toCenter, up) / halfHeightAtDepth * 0.5f)
					* static_cast<float>(image.height);

				// Grounded parcels are squashed along world up, projected to screen space.
				const float flatten = glm::clamp(billboard.params.y, 0.05f, 1.0f);
				const glm::vec3 worldUp = camera.up;
				const glm::vec2 screenUp = glm::vec2(glm::dot(worldUp, right), -glm::dot(worldUp, up));
				const float screenUpLength = glm::length(screenUp);
				const glm::vec2 squashAxis = screenUpLength > 1e-4f ? screenUp / screenUpLength : glm::vec2(0.0f, -1.0f);

				const float centerAlpha = glm::clamp(billboard.scatter.a, 0.0f, 0.9999f);
				if (centerAlpha <= 0.0f) {
					continue;
				}
				// Back out centre optical depth so the profile is applied linearly.
				const float centerOpticalDepth = -std::log(1.0f - centerAlpha);
				// Un-premultiply; shadowing and occlusion are applied per pixel below.
				const glm::vec3 directRadiance = glm::vec3(billboard.scatter) / std::max(centerAlpha, 1e-6f);
				const glm::vec3 ambientRadiance = glm::vec3(billboard.ambient) / std::max(centerAlpha, 1e-6f);
				const float diffusion = billboard.ambient.w;

				// Erosion can push the edge past the rim, so widen the footprint to match.
				const float footprint = screenRadius * (1.0f + std::max(settings.silhouetteErosion, 0.0f));
				const int minX = std::max(static_cast<int>(std::floor(centerX - footprint)), 0);
				const int maxX = std::min(static_cast<int>(std::ceil(centerX + footprint)), static_cast<int>(image.width) - 1);
				const int minY = std::max(static_cast<int>(std::floor(centerY - footprint)), rowBegin);
				const int maxY = std::min(static_cast<int>(std::ceil(centerY + footprint)), rowEnd - 1);

				for (int y = minY; y <= maxY; ++y) {
					for (int x = minX; x <= maxX; ++x) {
						glm::vec2 offset(static_cast<float>(x) + 0.5f - centerX, static_cast<float>(y) + 0.5f - centerY);
						if (flatten < 1.0f) {
							const float along = glm::dot(offset, squashAxis);
							offset += squashAxis * (along * (1.0f / flatten - 1.0f));
						}
						float u = glm::length(offset) / screenRadius;
						if (u >= 1.0f + settings.silhouetteErosion) {
							continue;
						}

						// World position for this pixel: billboard plane offset pushed
						// toward the parcel's mid-depth. Used for noise and lighting.
						const glm::vec2 planeOffset = glm::vec2(
							static_cast<float>(x) + 0.5f - centerX,
							static_cast<float>(y) + 0.5f - centerY) / pixelsPerMetre;
						const glm::vec3 worldSample = center
							+ right * planeOffset.x - up * planeOffset.y
							- forward * (radius * 0.5f * SphericalChordProfile(u));

						// Positive detail means more smoke: wider silhouette, higher density.
						float detailNoise = 0.0f;
						if (settings.densityDetailStrength > 0.0f || settings.silhouetteErosion > 0.0f) {
							const float featureSize = std::max(settings.densityFeatureSize * radius * 2.0f, 1e-3f);
							const glm::vec3 noisePosition = worldSample / featureSize
								+ glm::vec3(settings.densityDetailTime * 0.15f);
							const int octaves = std::max(settings.densityDetailOctaves, 1);
							detailNoise = settings.billowDensityDetail
								? BillowNoise(noisePosition, 0x5C0FFEE1u, octaves)
								: FractalNoise(noisePosition, 0x5C0FFEE1u, octaves);
						}

						if (settings.silhouetteErosion > 0.0f) {
							u *= 1.0f - settings.silhouetteErosion * detailNoise * 1.5f;
						}
						if (u >= 1.0f) {
							continue;
						}

						const float chord = SphericalChordProfile(u);
						float opticalDepth = centerOpticalDepth * chord;

						if (settings.densityDetailStrength > 0.0f) {
							opticalDepth *= glm::clamp(1.0f + settings.densityDetailStrength * detailNoise * 1.6f, 0.0f, 2.5f);
						}

						// Soft particles: fade out near solid geometry.
						const size_t index = static_cast<size_t>(y) * image.width + x;
						const float fadeRange = std::max(radius * settings.softFadeScale, 1e-4f);
						const float depthDelta = sceneDepth[index] - viewDepth;
						if (depthDelta < fadeRange) {
							if (depthDelta <= 0.0f) {
								continue;
							}
							opticalDepth *= glm::clamp(depthDelta / fadeRange, 0.0f, 1.0f);
						}

						const float alpha = 1.0f - std::exp(-opticalDepth);
						if (alpha <= 1e-4f) {
							continue;
						}

						// Per-pixel lighting from world position, so overlapping parcels
						// agree. Two texture fetches on the GPU.
						float shadowOpticalDepth = 0.0f;
						if (!view.Shadows().IsEmpty()) {
							shadowOpticalDepth = view.Shadows().SampleOpticalDepth(worldSample);
						}
						// Diffuse light decays at `diffusion` times the extinction rate
						// (about 0.06 for white fog), which keeps fog interiors from going black.
						const float directShadow = std::exp(-shadowOpticalDepth);
						const float diffuseShadow = std::exp(-shadowOpticalDepth * diffusion);
						// Optional crowding-field AO, floored at 0.55 since the field is coarse.
						float ambientOcclusion = 1.0f;
						if (occlusion && !occlusion->IsEmpty() && settings.crowdingOcclusion > 0.0f) {
							const float volumeFraction = occlusion->SampleVolumeFraction(worldSample);
							ambientOcclusion = glm::mix(1.0f, std::max(1.0f - volumeFraction, 0.55f),
								glm::clamp(settings.crowdingOcclusion, 0.0f, 1.0f));
						}
						const glm::vec3 radiance = directRadiance * directShadow
							+ ambientRadiance * (diffuseShadow * ambientOcclusion);

						image.pixels[index] = radiance * alpha + image.pixels[index] * (1.0f - alpha);
					}
				}
			}
		};

		// Smoke usually covers only part of the frame, so hand out thin bands
		// as threads free up rather than one large band per thread.
		const int height = static_cast<int>(image.height);
		const int bandHeight = 8;
		std::atomic<int> nextBand{0};
		auto worker = [&] {
			for (int rowBegin = nextBand.fetch_add(bandHeight); rowBegin < height;
				rowBegin = nextBand.fetch_add(bandHeight)) {
				drawBand(rowBegin, std::min(rowBegin + bandHeight, height));
			}
		};
		const unsigned threadCount = std::max(std::thread::hardware_concurrency(), 1u);
		std::vector<std::thread> threads;
		for (unsigned i = 1; i < threadCount; ++i) {
			threads.emplace_back(worker);
		}
		worker();
		for (std::thread& thread : threads) {
			thread.join();
		}

		return image;
	}

	std::vector<uint8_t> EncodeSRGB(const PreviewImage& image, const float exposure) {
		std::vector<uint8_t> bytes(image.pixels.size() * 3u, 0u);
		for (size_t i = 0; i < image.pixels.size(); ++i) {
			const glm::vec3 mapped = TonemapACES(image.pixels[i] * std::max(exposure, 0.0f));
			bytes[i * 3u + 0u] = static_cast<uint8_t>(glm::clamp(LinearToSRGB(mapped.r) * 255.0f + 0.5f, 0.0f, 255.0f));
			bytes[i * 3u + 1u] = static_cast<uint8_t>(glm::clamp(LinearToSRGB(mapped.g) * 255.0f + 0.5f, 0.0f, 255.0f));
			bytes[i * 3u + 2u] = static_cast<uint8_t>(glm::clamp(LinearToSRGB(mapped.b) * 255.0f + 0.5f, 0.0f, 255.0f));
		}
		return bytes;
	}
}
