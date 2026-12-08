// Physics tests for the FlowFX particle system: buoyancy, pooling and lift-off,
// parcel-count and frame-rate independence, curl noise, and the render view.
// Returns nonzero on failure.

#include "FlowFX/FlowFXPresets.h"
#include "FlowFX/FlowFXRenderView.h"
#include "FlowFX/FlowFXSystem.h"

#include <cstdio>
#include <cmath>
#include <vector>

namespace {
	int g_Failures = 0;

	void ExpectTrue(const bool condition, const char* label) {
		if (!condition) {
			std::printf("FAIL: %s\n", label);
			++g_Failures;
		}
	}

	void ExpectNear(const float actual, const float expected, const float tolerance, const char* label) {
		if (!(std::abs(actual - expected) <= tolerance)) {
			std::printf("FAIL: %s (expected %.6f +/- %.6f, got %.6f)\n", label, expected, tolerance, actual);
			++g_Failures;
		}
	}

	void ExpectGreater(const float actual, const float bound, const char* label) {
		if (!(actual > bound)) {
			std::printf("FAIL: %s (expected > %.6f, got %.6f)\n", label, bound, actual);
			++g_Failures;
		}
	}

	void ExpectLess(const float actual, const float bound, const char* label) {
		if (!(actual < bound)) {
			std::printf("FAIL: %s (expected < %.6f, got %.6f)\n", label, bound, actual);
			++g_Failures;
		}
	}

	using namespace FlowFX;

	// Mass-weighted (aerosol + condensate) mean parcel height.
	float MeanSmokeHeight(const System& system) {
		const ParcelPool& parcels = system.Parcels();
		float weightedSum = 0.0f;
		float weight = 0.0f;
		for (size_t i = 0; i < parcels.Size(); ++i) {
			const float mass = parcels.aerosolMass[i] + parcels.condensateMass[i];
			weightedSum += parcels.position[i].y * mass;
			weight += mass;
		}
		return weight > 0.0f ? weightedSum / weight : 0.0f;
	}

	float MeanHorizontalRadius(const System& system) {
		const ParcelPool& parcels = system.Parcels();
		float weightedSum = 0.0f;
		float weight = 0.0f;
		for (size_t i = 0; i < parcels.Size(); ++i) {
			const float mass = parcels.aerosolMass[i] + parcels.condensateMass[i];
			const float x = parcels.position[i].x;
			const float z = parcels.position[i].z;
			weightedSum += std::sqrt(x * x + z * z) * mass;
			weight += mass;
		}
		return weight > 0.0f ? weightedSum / weight : 0.0f;
	}

	float MeanDensity(const System& system) {
		const ParcelPool& parcels = system.Parcels();
		if (parcels.Empty()) {
			return 0.0f;
		}
		float total = 0.0f;
		for (size_t i = 0; i < parcels.Size(); ++i) {
			total += parcels.density[i];
		}
		return total / static_cast<float>(parcels.Size());
	}

	float TotalCondensate(const System& system) {
		const ParcelPool& parcels = system.Parcels();
		float total = 0.0f;
		for (size_t i = 0; i < parcels.Size(); ++i) {
			total += parcels.condensateMass[i];
		}
		return total;
	}

	// Total extinction cross section of the plume, m^2.
	float TotalExtinctionCrossSection(const System& system) {
		const ParcelPool& parcels = system.Parcels();
		float total = 0.0f;
		for (size_t i = 0; i < parcels.Size(); ++i) {
			const SmokeMaterial& material = system.GetMaterial(parcels.materialIndex[i]);
			total += material.aerosol.massExtinction * parcels.aerosolMass[i]
				+ material.condensate.massExtinction * parcels.condensateMass[i];
		}
		return total;
	}

	// Installs a preset at a low parcel rate with no wind. Parcel count only
	// affects quality (tested below), so this keeps tests cheap.
	EmitterHandle InstallCheap(System& system, const Presets::Effect effect, const glm::vec3& position,
		const glm::vec3& direction, const float parcelsPerSecond = 60.0f) {
		const EmitterHandle handle = Presets::InstallStandalone(system, effect, position, direction);
		system.GetEmitter(handle).parcelsPerSecond = parcelsPerSecond;
		system.GetAtmosphere().windSpeedAtReference = 0.0f;
		return handle;
	}

	void RunFor(System& system, const float seconds, const float step) {
		const int count = static_cast<int>(std::ceil(seconds / step));
		for (int i = 0; i < count; ++i) {
			system.Update(step);
		}
	}
}

int main() {
	// ------------------------------------------------------------------
	// Atmosphere
	// ------------------------------------------------------------------
	{
		Atmosphere atmosphere{};
		const AmbientSample sea = atmosphere.Sample(glm::vec3(0.0f));
		ExpectNear(sea.density, 1.225f, 0.015f, "ISA sea level density");
		ExpectNear(sea.pressure, 101325.0f, 10.0f, "ISA sea level pressure");
		ExpectNear(sea.temperature, 288.15f, 0.01f, "ISA sea level temperature");

		const AmbientSample high = atmosphere.Sample(glm::vec3(0.0f, 1000.0f, 0.0f));
		ExpectLess(high.pressure, sea.pressure, "pressure falls with height");
		ExpectLess(high.temperature, sea.temperature, "temperature falls with the lapse rate");
		ExpectNear(sea.temperature - high.temperature, 6.5f, 0.1f, "6.5 K per km lapse rate");

		// Log wind profile: zero below roughness length, reference speed at reference height.
		atmosphere.windSpeedAtReference = 5.0f;
		atmosphere.surfaceRoughness = 0.03f;
		atmosphere.windReferenceHeight = 10.0f;
		ExpectNear(glm::length(atmosphere.MeanWind(0.01f)), 0.0f, 1e-5f, "no wind below the roughness length");
		ExpectNear(glm::length(atmosphere.MeanWind(10.0f)), 5.0f, 1e-3f, "wind matches at the reference height");
		ExpectLess(glm::length(atmosphere.MeanWind(1.0f)), 5.0f, "wind is slower near the ground");
	}

	// ------------------------------------------------------------------
	// Parcel thermodynamics
	// ------------------------------------------------------------------
	{
		const SmokeMaterial soot = Presets::Soot();
		// 1 g of air at 600 K against 1 g at 288 K, same pressure.
		const ParcelThermo hot = ComputeThermo(1e-3f, kAirGasConstant, kAirSpecificHeat,
			0.0f, 0.0f, 600.0f, kSeaLevelPressure, soot);
		const ParcelThermo cold = ComputeThermo(1e-3f, kAirGasConstant, kAirSpecificHeat,
			0.0f, 0.0f, 288.15f, kSeaLevelPressure, soot);
		ExpectLess(hot.density, cold.density, "hot gas is less dense");
		ExpectGreater(hot.radius, cold.radius, "hot gas occupies more volume");
		ExpectNear(hot.density / cold.density, 288.15f / 600.0f, 0.01f, "density scales as 1/T");

		// Droplet loading makes the parcel denser than air.
		const SmokeMaterial coolant = Presets::CoolantFog();
		const ParcelThermo loaded = ComputeThermo(1e-3f, kAirGasConstant, kAirSpecificHeat,
			0.0f, 0.35e-3f, 284.0f, kSeaLevelPressure, coolant);
		ExpectGreater(loaded.density, 1.225f, "35% droplet loading is denser than air");
		ExpectNear(loaded.density, 1.2429f * 1.35f, 0.05f, "bulk density is ~rho_gas * (1 + loading)");
	}

	// ------------------------------------------------------------------
	// Optical depth falls as 1/r^2
	// ------------------------------------------------------------------
	{
		const SmokeMaterial soot = Presets::Soot();
		const glm::vec3 tauSmall = ComputeOpticalDepth(1e-6f, 0.0f, 0.10f, soot);
		const glm::vec3 tauLarge = ComputeOpticalDepth(1e-6f, 0.0f, 0.20f, soot);
		ExpectNear(tauSmall.r / tauLarge.r, 4.0f, 0.01f, "doubling the radius quarters the optical depth");
	}

	// ------------------------------------------------------------------
	// Settling: smoke does not settle, dust does
	// ------------------------------------------------------------------
	{
		AmbientSample ambient{};
		const float sootSettling = TerminalSettlingVelocity(Presets::Soot().aerosol, ambient);
		const float dustSettling = TerminalSettlingVelocity(Presets::RoadDust().aerosol, ambient);
		ExpectLess(sootSettling, 1e-4f, "0.25 um soot is effectively non-settling");
		ExpectGreater(dustSettling, 1e-3f, "12 um road dust settles measurably");
		ExpectLess(dustSettling, 1.0f, "road dust settles slowly, not ballistically");
	}

	// ------------------------------------------------------------------
	// Curl noise is divergence free and respects the ground
	// ------------------------------------------------------------------
	{
		CurlNoiseParams params{};
		params.velocityScale = 1.0f;
		params.integralLengthScale = 1.0f;
		params.octaves = 3;
		NoiseBoundary none{};

		// Central-difference divergence at scattered sample points.
		float worstDivergence = 0.0f;
		const float h = 1e-3f;
		for (int i = 0; i < 64; ++i) {
			const glm::vec3 p(static_cast<float>(i) * 0.37f, static_cast<float>(i) * 0.71f + 3.0f,
				static_cast<float>(i) * -0.53f);
			const float dx = (CurlNoiseVelocity(p + glm::vec3(h, 0, 0), 1.0f, params, none).x
				- CurlNoiseVelocity(p - glm::vec3(h, 0, 0), 1.0f, params, none).x) / (2.0f * h);
			const float dy = (CurlNoiseVelocity(p + glm::vec3(0, h, 0), 1.0f, params, none).y
				- CurlNoiseVelocity(p - glm::vec3(0, h, 0), 1.0f, params, none).y) / (2.0f * h);
			const float dz = (CurlNoiseVelocity(p + glm::vec3(0, 0, h), 1.0f, params, none).z
				- CurlNoiseVelocity(p - glm::vec3(0, 0, h), 1.0f, params, none).z) / (2.0f * h);
			worstDivergence = std::max(worstDivergence, std::abs(dx + dy + dz));
		}
		ExpectLess(worstDivergence, 0.05f, "curl noise is divergence free");

		// No flow through the ground plane.
		NoiseBoundary ground{};
		ground.enabled = true;
		ground.normal = glm::vec3(0.0f, 1.0f, 0.0f);
		ground.planeOffset = 0.0f;
		ground.rampDistance = 1.0f;
		float worstNormalFlow = 0.0f;
		for (int i = 0; i < 64; ++i) {
			const glm::vec3 p(static_cast<float>(i) * 0.41f, 0.0f, static_cast<float>(i) * -0.29f);
			worstNormalFlow = std::max(worstNormalFlow,
				std::abs(CurlNoiseVelocity(p, 2.0f, params, ground).y));
		}
		ExpectLess(worstNormalFlow, 1e-3f, "turbulence does not blow through the ground plane");

		// Tangential flow must survive the boundary condition.
		float tangentialEnergy = 0.0f;
		for (int i = 0; i < 64; ++i) {
			const glm::vec3 p(static_cast<float>(i) * 0.41f, 0.0f, static_cast<float>(i) * -0.29f);
			const glm::vec3 v = CurlNoiseVelocity(p, 2.0f, params, ground);
			tangentialEnergy += v.x * v.x + v.z * v.z;
		}
		ExpectGreater(tangentialEnergy, 1e-4f, "turbulence still slides along the ground");
	}

	// ------------------------------------------------------------------
	// Billow noise is a drop-in for fractal noise, with a creased shape
	// ------------------------------------------------------------------
	{
		// Should match FractalNoise's mean and RMS (preview settings were tuned
		// against it) but have positive skew from the folded creases.
		double billowSum = 0.0, billowSquares = 0.0, billowCubes = 0.0;
		double fractalSquares = 0.0;
		int count = 0;
		for (int i = 0; i < 40; ++i) {
			for (int j = 0; j < 40; ++j) {
				for (int k = 0; k < 40; ++k) {
					const glm::vec3 p(i * 0.173f, j * 0.211f + 3.0f, k * 0.197f - 7.0f);
					const double billow = BillowNoise(p, 0x5C0FFEE1u, 3);
					const double fractal = FractalNoise(p, 0x5C0FFEE1u, 3);
					billowSum += billow;
					billowSquares += billow * billow;
					billowCubes += billow * billow * billow;
					fractalSquares += fractal * fractal;
					++count;
				}
			}
		}
		const double billowMean = billowSum / count;
		const double billowVariance = billowSquares / count - billowMean * billowMean;
		const double billowRms = std::sqrt(billowSquares / count);
		const double fractalRms = std::sqrt(fractalSquares / count);
		const double billowSkew = (billowCubes / count - 3.0 * billowMean * billowVariance
			- billowMean * billowMean * billowMean) / std::pow(billowVariance, 1.5);
		ExpectNear(static_cast<float>(billowMean), 0.0f, 0.01f, "billow noise is zero mean");
		ExpectNear(static_cast<float>(billowRms / fractalRms), 1.0f, 0.1f,
			"billow noise has the RMS of fractal noise");
		ExpectGreater(static_cast<float>(billowSkew), 0.2f, "billow noise has rounded lobes and sharp creases");

		const glm::vec3 probe(1.37f, -2.11f, 0.59f);
		ExpectTrue(BillowNoise(probe, 7u, 4) == BillowNoise(probe, 7u, 4), "billow noise is deterministic");
	}

	// ------------------------------------------------------------------
	// Buoyant acceleration is bounded by added mass
	// ------------------------------------------------------------------
	{
		SolverSettings settings{};
		// Parcel 100x lighter than air; ~99 g without added mass.
		const float ambientDensity = 1.225f;
		const float parcelDensity = 0.01225f;
		const float acceleration = kGravity * (ambientDensity - parcelDensity)
			/ (parcelDensity + settings.addedMassCoefficient * ambientDensity);
		ExpectLess(acceleration, 2.0f * kGravity + 0.01f, "buoyant acceleration is bounded by g/Ca = 2g");
		ExpectGreater(acceleration, 1.8f * kGravity, "an almost weightless parcel approaches that bound");
	}

	// ------------------------------------------------------------------
	// Hot exhaust rises
	// ------------------------------------------------------------------
	{
		System system;
		Presets::InstallStandalone(system, Presets::Effect::DieselStack,
			glm::vec3(0.0f, 0.4f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		system.GetAtmosphere().windSpeedAtReference = 0.0f;
		RunFor(system, 4.0f, 1.0f / 60.0f);

		ExpectGreater(static_cast<float>(system.Parcels().Size()), 100.0f, "the stack produced parcels");
		ExpectGreater(MeanSmokeHeight(system), 1.5f, "hot exhaust climbs well above the stack");

		// Entrainment should cool and widen the plume together.
		const ParcelPool& parcels = system.Parcels();
		float youngTemperature = 0.0f;
		float oldTemperature = 0.0f;
		float youngRadius = 0.0f;
		float oldRadius = 0.0f;
		int youngCount = 0;
		int oldCount = 0;
		for (size_t i = 0; i < parcels.Size(); ++i) {
			if (parcels.age[i] < 0.15f) {
				youngTemperature += parcels.temperature[i];
				youngRadius += parcels.radius[i];
				++youngCount;
			}
			else if (parcels.age[i] > 1.5f) {
				oldTemperature += parcels.temperature[i];
				oldRadius += parcels.radius[i];
				++oldCount;
			}
		}
		ExpectTrue(youngCount > 0 && oldCount > 0, "both young and old parcels exist");
		if (youngCount > 0 && oldCount > 0) {
			youngTemperature /= static_cast<float>(youngCount);
			oldTemperature /= static_cast<float>(oldCount);
			youngRadius /= static_cast<float>(youngCount);
			oldRadius /= static_cast<float>(oldCount);
			ExpectLess(oldTemperature, youngTemperature, "the plume cools as it entrains");
			ExpectGreater(oldRadius, youngRadius, "the plume widens as it entrains");
			ExpectLess(oldTemperature, 400.0f, "a 620 K plume is well cooled after 1.5 s");
		}
	}

	// ------------------------------------------------------------------
	// Thick coolant fog sinks, pools, slumps, then lifts
	// ------------------------------------------------------------------
	{
		System system;
		const EmitterHandle handle = InstallCheap(system, Presets::Effect::ThickCoolantFog,
			glm::vec3(0.0f, 1.2f, 0.0f), glm::vec3(0.0f, -0.2f, 1.0f));

		// Phase 1: sinks from bulk density alone.
		RunFor(system, 2.5f, 1.0f / 30.0f);
		const float heightAfterSinking = MeanSmokeHeight(system);
		ExpectLess(heightAfterSinking, 1.2f, "thick coolant fog sinks below its emitter");

		// Phase 2: reaches the floor and pools.
		RunFor(system, 3.5f, 1.0f / 30.0f);
		const ParcelPool& parcels = system.Parcels();
		size_t groundedCount = 0u;
		for (size_t i = 0; i < parcels.Size(); ++i) {
			if ((parcels.flags[i] & ParcelFlag_Grounded) != 0u) {
				++groundedCount;
			}
		}
		ExpectGreater(static_cast<float>(groundedCount), 20.0f, "fog reaches and rests on the ground");
		ExpectGreater(system.Diagnostics().groundLayerVolume, 0.01f, "a measurable pool accumulates");
		const float spreadEarly = MeanHorizontalRadius(system);

		// Phase 3: slumps outward as a gravity current.
		RunFor(system, 4.0f, 1.0f / 30.0f);
		const float spreadLate = MeanHorizontalRadius(system);
		ExpectGreater(spreadLate, spreadEarly, "the pool spreads sideways as a gravity current");

		// Phase 4: with the source off, floor heating and entrainment bring the
		// density back toward ambient and the cloud lifts.
		system.GetEmitter(handle).enabled = false;
		RunFor(system, 8.0f, 1.0f / 30.0f);
		const float heightAtCutoff = MeanSmokeHeight(system);
		const float densityAtCutoff = MeanDensity(system);
		RunFor(system, 25.0f, 1.0f / 30.0f);
		if (system.Parcels().Size() > 0u) {
			ExpectGreater(MeanSmokeHeight(system), heightAtCutoff,
				"the pool lifts off once the floor has warmed it through");
			const float airDensity = system.GetAtmosphere().Sample(glm::vec3(0.0f, 0.3f, 0.0f)).density;
			const float densityLate = MeanDensity(system);
			ExpectLess(densityLate, densityAtCutoff, "the cloud gets lighter as it warms and dilutes");
			ExpectGreater(densityLate, airDensity * 0.9f, "but it stays a plausible density, not a vacuum");
		}
		else {
			std::printf("FAIL: the whole cloud was culled before it could lift\n");
			++g_Failures;
		}
	}

	// ------------------------------------------------------------------
	// A cold floor keeps the fog down
	// ------------------------------------------------------------------
	{
		auto heightAfter = [](const float groundOffset) {
			System system;
			const EmitterHandle handle = InstallCheap(system, Presets::Effect::ThickCoolantFog,
				glm::vec3(0.0f, 1.2f, 0.0f), glm::vec3(0.0f, -0.2f, 1.0f), 25.0f);
			system.GetAtmosphere().groundTemperatureOffset = groundOffset;
			RunFor(system, 10.0f, 1.0f / 30.0f);
			system.GetEmitter(handle).enabled = false;
			// Lift-off takes tens of seconds, so run a long tail.
			RunFor(system, 28.0f, 1.0f / 30.0f);
			return MeanSmokeHeight(system);
		};
		// At air temperature the floor can't overcome evaporative cooling.
		ExpectGreater(heightAfter(15.0f), heightAfter(0.0f),
			"a warm floor lifts the fog and a cold one does not");
	}

	// ------------------------------------------------------------------
	// Thicker fog stays down longer than thinner fog
	// ------------------------------------------------------------------
	{
		auto meanHeightAfter = [](const Presets::Effect effect, const float seconds) {
			System system;
			InstallCheap(system, effect, glm::vec3(0.0f, 0.9f, 0.0f), glm::vec3(0.0f, -0.3f, 1.0f));
			RunFor(system, seconds, 1.0f / 30.0f);
			return MeanSmokeHeight(system);
		};
		const float thick = meanHeightAfter(Presets::Effect::ThickCoolantFog, 8.0f);
		const float heavy = meanHeightAfter(Presets::Effect::HeavyFloorFog, 8.0f);
		ExpectLess(heavy, thick + 1e-4f, "the heavier fog sits lower than the merely thick one");
	}

	// ------------------------------------------------------------------
	// Parcel count affects quality, not the look
	// ------------------------------------------------------------------
	{
		auto measure = [](const float parcelsPerSecond) {
			System system;
			const EmitterHandle handle = Presets::InstallStandalone(system, Presets::Effect::DieselStack,
				glm::vec3(0.0f, 0.4f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			system.GetAtmosphere().windSpeedAtReference = 0.0f;
			system.GetEmitter(handle).parcelsPerSecond = parcelsPerSecond;
			system.GetEmitter(handle).maxParcels = 40000u;
			RunFor(system, 3.0f, 1.0f / 60.0f);
			return std::pair{TotalExtinctionCrossSection(system), MeanSmokeHeight(system)};
		};
		const auto coarse = measure(80.0f);
		const auto fine = measure(320.0f);

		// 4x parcels at a quarter the mass each: same total extinction.
		ExpectGreater(coarse.first, 0.0f, "the coarse plume has some extinction");
		const float crossSectionRatio = fine.first / std::max(coarse.first, 1e-9f);
		ExpectNear(crossSectionRatio, 1.0f, 0.25f, "total extinction is independent of parcel count");
		// Same dynamics too.
		ExpectNear(fine.second, coarse.second, std::max(coarse.second * 0.3f, 0.3f),
			"plume height is independent of parcel count");
	}

	// ------------------------------------------------------------------
	// Frame-rate independence
	// ------------------------------------------------------------------
	{
		auto heightAtRate = [](const float step) {
			System system;
			Presets::InstallStandalone(system, Presets::Effect::ExhaustOilSmoke,
				glm::vec3(0.0f, 0.3f, 0.0f), glm::vec3(0.0f, 0.4f, 1.0f));
			system.GetAtmosphere().windSpeedAtReference = 0.0f;
			RunFor(system, 3.0f, step);
			return MeanSmokeHeight(system);
		};
		const float at30 = heightAtRate(1.0f / 30.0f);
		const float at120 = heightAtRate(1.0f / 120.0f);
		ExpectNear(at120, at30, std::max(std::abs(at30) * 0.35f, 0.25f),
			"the same plume at 30 Hz and 120 Hz");
	}

	// ------------------------------------------------------------------
	// Cold start: the same exhaust is visible in winter and invisible in summer
	// ------------------------------------------------------------------
	{
		auto condensateAt = [](const float ambientCelsius) {
			System system;
			const EmitterHandle handle = Presets::InstallStandalone(system, Presets::Effect::ColdStartVapour,
				glm::vec3(0.0f, 0.3f, 0.0f), glm::vec3(0.0f, 0.3f, 1.0f));
			(void)handle;
			system.GetAtmosphere().seaLevelTemperature = CelsiusToKelvin(ambientCelsius);
			system.GetAtmosphere().relativeHumidity = 0.6f;
			system.GetAtmosphere().windSpeedAtReference = 0.0f;
			system.Reset();
			RunFor(system, 2.5f, 1.0f / 60.0f);
			return TotalCondensate(system);
		};
		const float winter = condensateAt(-5.0f);
		const float summer = condensateAt(30.0f);
		ExpectGreater(winter, 1e-7f, "exhaust water condenses into a visible plume at -5 C");
		ExpectGreater(winter, summer * 4.0f, "the same exhaust is far less visible at 30 C");
	}

	// ------------------------------------------------------------------
	// Crowding: a dense cloud protects its own interior from mixing
	// ------------------------------------------------------------------
	{
		MixingField field;
		MixingFieldSettings settings{};
		settings.cellSizeInRadii = 2.0f;
		field.Configure(settings);
		field.Begin(glm::vec3(-1.0f), glm::vec3(1.0f), 0.1f);
		for (int z = -4; z <= 4; ++z) {
			for (int y = -4; y <= 4; ++y) {
				for (int x = -4; x <= 4; ++x) {
					field.Splat(glm::vec3(x, y, z) * 0.2f, 0.008f);
				}
			}
		}
		field.End();
		const float interiorExposure = field.SampleExposure(glm::vec3(0.0f));
		const float outsideExposure = field.SampleExposure(glm::vec3(0.95f, 0.95f, 0.95f));
		ExpectLess(interiorExposure, outsideExposure,
			"the inside of a dense cloud is shielded from mixing");
		ExpectGreater(outsideExposure, 0.5f, "clear air is fully exposed");
	}

	// ------------------------------------------------------------------
	// Ground layer: a pile pushes itself outward
	// ------------------------------------------------------------------
	{
		GroundLayer layer;
		GroundLayerSettings settings{};
		settings.cellSize = 0.2f;
		settings.smoothingTime = 0.0f;
		layer.Configure(settings);
		layer.BeginAccumulate(glm::vec2(-2.0f), glm::vec2(2.0f));
		layer.Splat(glm::vec2(0.0f), 0.5f, 0.4f, 1.225f);
		layer.EndAccumulate(1.0f / 60.0f);

		ExpectGreater(layer.SampleDepth(glm::vec2(0.0f)), 0.0f, "the pile has depth");
		ExpectGreater(layer.SampleReducedGravity(glm::vec2(0.0f)), 0.0f, "the pile is denser than air");
		// Slump acceleration points away from the pile.
		const glm::vec2 probe(0.25f, 0.0f);
		const glm::vec2 slump = layer.SampleSlumpAcceleration(probe);
		ExpectGreater(slump.x, 0.0f, "the gravity current pushes outward from the pile");
		ExpectGreater(layer.SampleFrontSpeed(glm::vec2(0.0f)), 0.0f, "the front has a Froude-limited speed");
	}

	// ------------------------------------------------------------------
	// Render view: sorted back to front, premultiplied, and lit
	// ------------------------------------------------------------------
	{
		System system;
		Presets::InstallStandalone(system, Presets::Effect::CoolantVent,
			glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		RunFor(system, 2.0f, 1.0f / 60.0f);

		RenderCamera camera{};
		camera.position = glm::vec3(0.0f, 1.5f, -6.0f);
		camera.forward = glm::vec3(0.0f, 0.0f, 1.0f);

		std::vector<RenderLight> lights;
		RenderLight sun{};
		sun.direction = glm::normalize(glm::vec3(-0.4f, -1.0f, 0.3f));
		sun.color = glm::vec3(1.0f, 0.96f, 0.9f);
		sun.intensity = 3.0f;
		sun.castsVolumetricShadow = true;
		lights.push_back(sun);

		RenderView view;
		view.settings.ambientColor = glm::vec3(0.25f, 0.3f, 0.38f);
		view.Build(system, camera, lights, 1.0f / 60.0f);

		const std::vector<BillboardInstance>& billboards = view.Billboards();
		ExpectGreater(static_cast<float>(billboards.size()), 10.0f, "the render view produced billboards");

		// Camera distance must be non-increasing.
		bool sorted = true;
		float previousDistance = std::numeric_limits<float>::max();
		for (const BillboardInstance& billboard : billboards) {
			const glm::vec3 delta = glm::vec3(billboard.positionRadius) - camera.position;
			const float distance = glm::dot(delta, delta);
			if (distance > previousDistance + 1e-3f) {
				sorted = false;
				break;
			}
			previousDistance = distance;
		}
		ExpectTrue(sorted, "billboards are sorted back to front for alpha blending");

		bool wellFormed = true;
		float brightest = 0.0f;
		for (const BillboardInstance& billboard : billboards) {
			if (billboard.scatter.a < 0.0f || billboard.scatter.a > 1.0f
				|| billboard.ambient.w < 0.0f || billboard.ambient.w > 1.0f) {
				wellFormed = false;
				break;
			}
			brightest = std::max(brightest, billboard.scatter.r + billboard.ambient.r);
		}
		ExpectTrue(wellFormed, "billboard alpha and diffusion stay in [0,1]");
		ExpectGreater(brightest, 0.0f, "lit smoke has non-zero radiance");

		// Scattering fog gets a small diffusion coefficient, absorbing soot a large one.
		ExpectLess(billboards.front().ambient.w, 0.25f,
			"water/glycol fog has a small diffusion coefficient, so it glows through");
		{
			RenderView sootView;
			System sootSystem;
			Presets::InstallStandalone(sootSystem, Presets::Effect::DieselStack,
				glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			RunFor(sootSystem, 1.5f, 1.0f / 30.0f);
			sootView.Build(sootSystem, camera, lights, 1.0f);
			if (!sootView.Billboards().empty()) {
				ExpectGreater(sootView.Billboards().front().ambient.w, 0.5f,
					"soot has a large diffusion coefficient, so it goes black at the surface");
			}
		}

		ExpectTrue(!view.Shadows().IsEmpty(), "a per-pixel shadow volume was built");

		// Self-shadowing should give a spread of transmittances.
		const ParcelPool& parcels = system.Parcels();
		float minTransmittance = 1.0f;
		float maxTransmittance = 0.0f;
		for (size_t i = 0; i < parcels.Size(); ++i) {
			minTransmittance = std::min(minTransmittance, parcels.lightTransmittance[i].g);
			maxTransmittance = std::max(maxTransmittance, parcels.lightTransmittance[i].g);
		}
		ExpectGreater(maxTransmittance - minTransmittance, 0.02f,
			"self-shadowing gives lit and shadowed parcels different transmittance");
	}

	// ------------------------------------------------------------------
	// Housekeeping: emitters, bursts and budgets
	// ------------------------------------------------------------------
	{
		System system;
		system.SetParcelBudget(500u);
		const EmitterHandle handle = Presets::InstallStandalone(system, Presets::Effect::TyreSmoke,
			glm::vec3(0.0f, 0.05f, 0.0f), glm::vec3(0.0f, 0.5f, -1.0f));
		RunFor(system, 3.0f, 1.0f / 60.0f);
		ExpectTrue(system.Parcels().Size() <= 500u, "the global parcel budget is respected");

		system.RemoveEmitter(handle);
		ExpectTrue(!system.IsEmitterValid(handle), "a removed emitter is invalid");
		ExpectNear(static_cast<float>(system.Parcels().Size()), 0.0f, 0.5f,
			"removing an emitter drops its parcels");

		// Zero or negative timesteps should be no-ops.
		system.Update(0.0f);
		system.Update(-1.0f);
		ExpectTrue(true, "degenerate timesteps are survivable");
	}

	if (g_Failures == 0) {
		std::printf("FlowFX physics tests passed\n");
	}
	return g_Failures == 0 ? 0 : 1;
}
