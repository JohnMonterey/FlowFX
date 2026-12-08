// Renders a FlowFX preset to a PNG on the CPU. Needs no GPU or display.
//
//   flowfx-preview --effect thick-coolant-fog --time 12 --out fog.png
//   flowfx-preview --effect diesel-stack --backlit --wind 3 --out stack.png
//   flowfx-preview --contact-sheet --out sheet_
//
// Run it with --help for the full option list.

#include "FlowFX/FlowFXPreview.h"
#include "FlowFX/FlowFXPresets.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace FlowFX;

namespace {
	struct Options {
		std::string effect = "thick-coolant-fog";
		std::string outPath = "flowfx.png";
		float simulationSeconds = 8.0f;
		float shutoffSeconds = 0.0f;     // emitter is disabled this long before the shot
		float windSpeed = 0.0f;
		float groundOffset = 8.0f;
		float relativeHumidity = 0.75f;
		float ambientCelsius = 15.0f;
		// Below 1.0 so a sunlit fog surface, close to sun radiance, doesn't clip.
		float exposure = 0.45f;
		float parcelsPerSecond = 0.0f;   // 0 = preset default
		uint32_t width = 1280u;
		uint32_t height = 720u;
		bool backlit = false;
		bool contactSheet = false;
		bool plainNoise = false;         // gradient-noise detail instead of billow
		// Density detail overrides; negative = PreviewSettings default.
		float featureSize = -1.0f;
		float erosion = -1.0f;
		float detailStrength = -1.0f;
		float octaves = -1.0f;
		float cameraDistance = 0.0f;     // 0 = auto
	};

	struct EffectEntry {
		const char* name;
		Presets::Effect effect;
		float defaultSeconds;
		float defaultShutoff;
		float cameraDistance;
		float cameraHeight;
		glm::vec3 emitterPosition;
		glm::vec3 emitterDirection;
	};

	// Per-preset run time, shutoff, camera and emitter placement.
	const EffectEntry kEffects[] = {
		{"exhaust-oil-smoke", Presets::Effect::ExhaustOilSmoke, 6.0f, 0.0f, 6.0f, 1.4f,
			glm::vec3(0.0f, 0.35f, 0.0f), glm::vec3(0.0f, 0.25f, 1.0f)},
		{"diesel-stack", Presets::Effect::DieselStack, 7.0f, 0.0f, 12.0f, 4.0f,
			glm::vec3(0.0f, 1.2f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)},
		{"cold-start-vapour", Presets::Effect::ColdStartVapour, 6.0f, 0.0f, 6.0f, 1.2f,
			glm::vec3(0.0f, 0.35f, 0.0f), glm::vec3(0.0f, 0.2f, 1.0f)},
		{"coolant-vent", Presets::Effect::CoolantVent, 6.0f, 0.0f, 8.0f, 2.2f,
			glm::vec3(0.0f, 0.7f, 0.0f), glm::vec3(0.0f, 1.0f, 0.2f)},
		{"thick-coolant-fog", Presets::Effect::ThickCoolantFog, 12.0f, 3.0f, 9.0f, 1.5f,
			glm::vec3(0.0f, 1.1f, 0.0f), glm::vec3(0.0f, -0.25f, 1.0f)},
		{"heavy-floor-fog", Presets::Effect::HeavyFloorFog, 14.0f, 4.0f, 10.0f, 1.3f,
			glm::vec3(0.0f, 0.9f, 0.0f), glm::vec3(0.0f, -0.3f, 1.0f)},
		{"tyre-smoke", Presets::Effect::TyreSmoke, 5.0f, 0.0f, 6.0f, 1.3f,
			glm::vec3(0.0f, 0.05f, 0.0f), glm::vec3(0.0f, 0.45f, -1.0f)},
		{"wheel-dust", Presets::Effect::WheelDust, 6.0f, 0.0f, 7.0f, 1.6f,
			glm::vec3(0.0f, 0.1f, 0.0f), glm::vec3(0.0f, 0.5f, -1.0f)},
		{"brake-smoke", Presets::Effect::BrakeSmoke, 5.0f, 0.0f, 5.0f, 1.0f,
			glm::vec3(0.0f, 0.3f, 0.0f), glm::vec3(0.0f, 0.6f, -0.4f)},
	};

	const EffectEntry* FindEffect(const std::string& name) {
		for (const EffectEntry& entry : kEffects) {
			if (name == entry.name) {
				return &entry;
			}
		}
		return nullptr;
	}

	void PrintUsage() {
		std::printf("flowfx-preview -- render a FlowFX preset to a PNG, no GPU required.\n\n");
		std::printf("  --effect <name>       effect to render (default thick-coolant-fog)\n");
		std::printf("  --out <path>          output PNG, or filename prefix with --contact-sheet\n");
		std::printf("  --time <seconds>      simulated time before the shot\n");
		std::printf("  --shutoff <seconds>   disable the emitter this long before the shot\n");
		std::printf("  --wind <m/s>          wind speed at 10 m\n");
		std::printf("  --ground <K>          ground surface temperature above air (default 8)\n");
		std::printf("  --humidity <0..1>     ambient relative humidity (default 0.75)\n");
		std::printf("  --temp <celsius>      ambient air temperature (default 15)\n");
		std::printf("  --parcels <per sec>   override the preset's parcel rate (quality only)\n");
		std::printf("  --exposure <scale>    exposure multiplier\n");
		std::printf("  --size <w> <h>        output resolution (default 1280 720)\n");
		std::printf("  --distance <m>        camera distance override\n");
		std::printf("  --backlit             put the sun behind the smoke\n");
		std::printf("  --contact-sheet       render every effect, one PNG each\n");
		std::printf("  --plain-noise         rolling gradient-noise detail instead of billows\n");
		std::printf("  --feature-size <x>    largest detail feature, fraction of parcel diameter\n");
		std::printf("  --erosion <x>         silhouette erosion, fraction of parcel radius\n");
		std::printf("  --detail <x>          interior density detail strength\n");
		std::printf("  --octaves <n>         detail noise octaves\n");
		std::printf("\neffects:");
		for (const EffectEntry& entry : kEffects) {
			std::printf(" %s", entry.name);
		}
		std::printf("\n");
	}

	int RenderOne(const EffectEntry& entry, const Options& options, const std::string& outPath) {
		System system;
		const EmitterHandle handle = Presets::InstallStandalone(system, entry.effect,
			entry.emitterPosition, entry.emitterDirection);

		Atmosphere& atmosphere = system.GetAtmosphere();
		atmosphere.windSpeedAtReference = options.windSpeed;
		atmosphere.groundTemperatureOffset = options.groundOffset;
		atmosphere.relativeHumidity = options.relativeHumidity;
		// Cold start keeps the freezing ambient InstallStandalone set.
		if (entry.effect != Presets::Effect::ColdStartVapour) {
			atmosphere.seaLevelTemperature = CelsiusToKelvin(options.ambientCelsius);
		}
		if (options.parcelsPerSecond > 0.0f) {
			system.GetEmitter(handle).parcelsPerSecond = options.parcelsPerSecond;
		}

		const float totalTime = options.simulationSeconds > 0.0f ? options.simulationSeconds : entry.defaultSeconds;
		const float shutoff = options.shutoffSeconds > 0.0f ? options.shutoffSeconds : entry.defaultShutoff;
		const float emitTime = std::max(totalTime - shutoff, 0.0f);

		const float step = 1.0f / 60.0f;
		const int emitSteps = static_cast<int>(emitTime / step);
		const int tailSteps = static_cast<int>(shutoff / step);
		for (int i = 0; i < emitSteps; ++i) {
			system.Update(step);
		}
		if (tailSteps > 0) {
			system.GetEmitter(handle).enabled = false;
			for (int i = 0; i < tailSteps; ++i) {
				system.Update(step);
			}
		}

		// Auto-frame on the mass-weighted centroid at two sigma. The bounding
		// box would include long, thin tails and push the camera too far back.
		glm::vec3 centroid(0.0f);
		glm::vec3 variance(0.0f);
		float meanRadius = 0.0f;
		{
			const ParcelPool& parcels = system.Parcels();
			float weight = 0.0f;
			for (size_t i = 0; i < parcels.Size(); ++i) {
				const float mass = parcels.aerosolMass[i] + parcels.condensateMass[i];
				if (mass <= 0.0f) {
					continue;
				}
				centroid += parcels.position[i] * mass;
				meanRadius += parcels.radius[i] * mass;
				weight += mass;
			}
			if (weight > 0.0f) {
				centroid /= weight;
				meanRadius /= weight;
				for (size_t i = 0; i < parcels.Size(); ++i) {
					const float mass = parcels.aerosolMass[i] + parcels.condensateMass[i];
					if (mass <= 0.0f) {
						continue;
					}
					const glm::vec3 delta = parcels.position[i] - centroid;
					variance += delta * delta * mass;
				}
				variance /= weight;
			}
			else {
				centroid = entry.emitterPosition;
				variance = glm::vec3(1.0f);
				meanRadius = 0.5f;
			}
		}
		const glm::vec3 sigma = glm::sqrt(glm::max(variance, glm::vec3(0.0f)));
		const glm::vec3 halfExtent = glm::max(sigma * 2.0f + glm::vec3(meanRadius), glm::vec3(0.4f));
		const glm::vec3 center = centroid;

		PreviewCamera camera{};
		camera.width = options.width;
		camera.height = options.height;
		camera.fovYDegrees = 42.0f;

		const float aspect = static_cast<float>(camera.width) / static_cast<float>(std::max(camera.height, 1u));
		const float tanHalfV = std::tan(glm::radians(camera.fovYDegrees) * 0.5f);
		const float tanHalfH = tanHalfV * aspect;
		// Fit whichever of the vertical or horizontal FOV is tighter.
		const float fitDistance = std::max(std::max(
			halfExtent.y / tanHalfV,
			std::max(halfExtent.x, halfExtent.z) / tanHalfH) * 1.35f, 3.0f);
		const float distance = options.cameraDistance > 0.0f ? options.cameraDistance : fitDistance;

		// Keep the eye near head height instead of level with the centroid,
		// so tall plumes aren't viewed from above.
		const float eyeHeight = glm::clamp(center.y * 0.55f + 0.9f, 1.0f, 6.0f);
		const glm::vec3 groundDirection = glm::normalize(glm::vec3(0.5f, 0.0f, -1.0f));
		camera.position = glm::vec3(center.x, 0.0f, center.z) + groundDirection * distance
			+ glm::vec3(0.0f, eyeHeight, 0.0f);
		camera.target = center;

		std::vector<RenderLight> lights;
		RenderLight sun{};
		// Backlit shows forward scattering: fog glows at the rim, soot doesn't.
		const glm::vec3 viewDirection = glm::normalize(camera.target - camera.position);
		sun.direction = options.backlit
			? glm::normalize(viewDirection + glm::vec3(0.0f, -0.45f, 0.0f))
			// Low raking sun, about 25 degrees up; overhead light looks flat.
			: glm::normalize(glm::vec3(-0.78f, -0.42f, 0.30f));
		sun.color = glm::vec3(1.0f, 0.95f, 0.87f);
		sun.intensity = 3.0f;
		sun.castsVolumetricShadow = true;
		lights.push_back(sun);

		RenderView view;
		// The preview handles occlusion per pixel, so disable the per-parcel term.
		view.settings.crowdingOcclusionStrength = 0.0f;
		// Matches the preview sky, on the same scale as the sun intensity.
		view.settings.ambientColor = glm::vec3(0.090f, 0.110f, 0.150f);
		// Long dt so the temporally smoothed self-shadowing fully converges
		// in a single build.
		view.Build(system, camera.ToRenderCamera(), lights, 1.0f);

		PreviewSettings preview{};
		preview.exposure = options.exposure;
		// Large, low-contrast checker for scale.
		preview.checkerSize = 2.0f;
		preview.groundAlbedo = glm::vec3(0.17f, 0.168f, 0.165f);
		preview.groundAlbedoAlt = glm::vec3(0.205f, 0.202f, 0.198f);
		preview.billowDensityDetail = !options.plainNoise;
		if (options.featureSize >= 0.0f) { preview.densityFeatureSize = options.featureSize; }
		if (options.erosion >= 0.0f) { preview.silhouetteErosion = options.erosion; }
		if (options.detailStrength >= 0.0f) { preview.densityDetailStrength = options.detailStrength; }
		if (options.octaves >= 1.0f) { preview.densityDetailOctaves = static_cast<int>(options.octaves); }
		const PreviewImage image = RenderPreview(view, camera, lights, preview, &system.MixingFieldRef());
		const std::vector<uint8_t> bytes = EncodeSRGB(image, options.exposure);

		if (!stbi_write_png(outPath.c_str(), static_cast<int>(image.width), static_cast<int>(image.height),
			3, bytes.data(), static_cast<int>(image.width) * 3)) {
			std::printf("FlowFX preview: failed to write %s\n", outPath.c_str());
			return 1;
		}

		const SystemDiagnostics& diagnostics = system.Diagnostics();
		std::printf("%-20s %5zu parcels, %5zu billboards, sim %.2f ms, view %.2f ms -> %s\n",
			entry.name, diagnostics.parcelCount, view.Stats().visibleCount,
			diagnostics.simulationMilliseconds, view.Stats().buildMilliseconds, outPath.c_str());
		return 0;
	}
}

int main(int argc, char** argv) {
	Options options{};
	options.simulationSeconds = 0.0f;

	for (int i = 1; i < argc; ++i) {
		const std::string argument = argv[i];
		auto next = [&](float& target) {
			if (i + 1 < argc) {
				target = std::stof(argv[++i]);
			}
		};
		if (argument == "--help" || argument == "-h") {
			PrintUsage();
			return 0;
		}
		else if (argument == "--effect" && i + 1 < argc) { options.effect = argv[++i]; }
		else if (argument == "--out" && i + 1 < argc) { options.outPath = argv[++i]; }
		else if (argument == "--time") { next(options.simulationSeconds); }
		else if (argument == "--shutoff") { next(options.shutoffSeconds); }
		else if (argument == "--wind") { next(options.windSpeed); }
		else if (argument == "--ground") { next(options.groundOffset); }
		else if (argument == "--humidity") { next(options.relativeHumidity); }
		else if (argument == "--temp") { next(options.ambientCelsius); }
		else if (argument == "--parcels") { next(options.parcelsPerSecond); }
		else if (argument == "--exposure") { next(options.exposure); }
		else if (argument == "--distance") { next(options.cameraDistance); }
		else if (argument == "--backlit") { options.backlit = true; }
		else if (argument == "--contact-sheet") { options.contactSheet = true; }
		else if (argument == "--plain-noise") { options.plainNoise = true; }
		else if (argument == "--feature-size") { next(options.featureSize); }
		else if (argument == "--erosion") { next(options.erosion); }
		else if (argument == "--detail") { next(options.detailStrength); }
		else if (argument == "--octaves") { next(options.octaves); }
		else if (argument == "--size" && i + 2 < argc) {
			options.width = static_cast<uint32_t>(std::stoul(argv[++i]));
			options.height = static_cast<uint32_t>(std::stoul(argv[++i]));
		}
		else {
			std::printf("FlowFX preview: unknown option '%s'\n\n", argument.c_str());
			PrintUsage();
			return 1;
		}
	}

	int result = 0;
	if (options.contactSheet) {
		for (const EffectEntry& entry : kEffects) {
			result |= RenderOne(entry, options, options.outPath + entry.name + ".png");
		}
	}
	else {
		const EffectEntry* entry = FindEffect(options.effect);
		if (!entry) {
			std::printf("FlowFX preview: unknown effect '%s'\n\n", options.effect.c_str());
			PrintUsage();
			return 1;
		}
		result = RenderOne(*entry, options, options.outPath);
	}
	return result;
}
