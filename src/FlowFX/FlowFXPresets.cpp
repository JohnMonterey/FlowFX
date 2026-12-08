#include "FlowFX/FlowFXPresets.h"

#include <algorithm>

namespace FlowFX::Presets
{
	// ---- Materials ----

	SmokeMaterial Soot() {
		SmokeMaterial material{};
		material.name = "Combustion Soot";
		// Combustion products: a little heavier per mole than air.
		material.carrierGasConstant = 282.0f;
		material.carrierSpecificHeat = 1100.0f;

		material.aerosol.materialDensity = 1800.0f;
		material.aerosol.particleDiameter = 0.25e-6f;
		// 8.7 +/- 1.1 m^2/g at 633 nm (Mulholland & Croarkin).
		material.aerosol.massExtinction = 8700.0f;
		// Fresh soot is strongly absorbing, hence black.
		material.aerosol.singleScatteringAlbedo = 0.30f;
		material.aerosol.scatteringAsymmetry = 0.35f;
		material.aerosol.specificHeat = 840.0f;
		material.aerosol.extinctionTint = glm::vec3(1.0f, 0.98f, 0.95f);

		// Combustion water; condenses into a white plume in cold air.
		material.condensate.materialDensity = 1000.0f;
		material.condensate.particleDiameter = 1.5e-6f;
		material.condensate.massExtinction = MieExtinctionCoefficient(1000.0f, 1.5e-6f);
		material.condensate.singleScatteringAlbedo = 0.9999f;
		material.condensate.scatteringAsymmetry = 0.87f;
		material.condensate.specificHeat = 4180.0f;
		material.condensate.latentHeat = kWaterLatentHeatVaporization;
		material.condensate.vapourMolarMass = kWaterMolarMass;

		material.emissivity = 0.9f;
		material.incandescenceThreshold = 950.0f;
		material.groundDepositionRate = 0.04f;
		return material;
	}

	SmokeMaterial BurntEngineOil() {
		SmokeMaterial material{};
		material.name = "Burnt Engine Oil";
		material.carrierGasConstant = 284.0f;
		material.carrierSpecificHeat = 1090.0f;

		material.aerosol.materialDensity = 880.0f;
		// ~0.35 um droplets scatter blue preferentially: blue in reflection,
		// brownish in transmission.
		material.aerosol.particleDiameter = 0.35e-6f;
		material.aerosol.massExtinction = MieExtinctionCoefficient(880.0f, 0.35e-6f);
		material.aerosol.singleScatteringAlbedo = 0.93f;
		material.aerosol.scatteringAsymmetry = 0.60f;
		material.aerosol.specificHeat = 2000.0f;
		// Extra extinction at the blue end.
		material.aerosol.extinctionTint = glm::vec3(0.82f, 0.94f, 1.16f);

		material.condensate.materialDensity = 1000.0f;
		material.condensate.particleDiameter = 1.5e-6f;
		material.condensate.massExtinction = MieExtinctionCoefficient(1000.0f, 1.5e-6f);
		material.condensate.singleScatteringAlbedo = 0.9999f;
		material.condensate.scatteringAsymmetry = 0.87f;
		material.condensate.specificHeat = 4180.0f;
		material.condensate.latentHeat = kWaterLatentHeatVaporization;

		material.emissivity = 0.55f;
		material.incandescenceThreshold = 1100.0f;
		material.groundDepositionRate = 0.05f;
		return material;
	}

	SmokeMaterial CoolantFog() {
		SmokeMaterial material{};
		material.name = "Coolant Fog";
		material.carrierGasConstant = kAirGasConstant;
		material.carrierSpecificHeat = kAirSpecificHeat;

		// Effectively no dry aerosol; the fog is all droplets.
		material.aerosol.materialDensity = 1050.0f;
		material.aerosol.particleDiameter = 1.0e-6f;
		material.aerosol.massExtinction = MieExtinctionCoefficient(1050.0f, 1.0e-6f);
		material.aerosol.singleScatteringAlbedo = 0.97f;
		material.aerosol.scatteringAsymmetry = 0.78f;
		material.aerosol.specificHeat = 2500.0f;

		// 50/50 glycol/water, ~2 um droplets.
		material.condensate.materialDensity = 1050.0f;
		material.condensate.particleDiameter = 2.0e-6f;
		material.condensate.massExtinction = MieExtinctionCoefficient(1050.0f, 2.0e-6f);
		material.condensate.singleScatteringAlbedo = 0.9995f;
		material.condensate.scatteringAsymmetry = 0.85f;
		material.condensate.specificHeat = 3000.0f;
		// J/kg, below pure water's 2.26e6. Evaporation keeps the cloud colder
		// and denser than ambient.
		material.condensate.latentHeat = 1.15e6f;
		material.condensate.vapourMolarMass = kWaterMolarMass;

		material.emissivity = 0.0f;
		material.incandescenceThreshold = 5000.0f;
		material.groundDepositionRate = 0.018f;
		return material;
	}

	SmokeMaterial Steam() {
		SmokeMaterial material{};
		material.name = "Steam";
		material.carrierGasConstant = kAirGasConstant;
		material.carrierSpecificHeat = kAirSpecificHeat;

		material.aerosol.materialDensity = 1000.0f;
		material.aerosol.particleDiameter = 3.0e-6f;
		material.aerosol.massExtinction = MieExtinctionCoefficient(1000.0f, 3.0e-6f);
		material.aerosol.singleScatteringAlbedo = 0.999f;
		material.aerosol.scatteringAsymmetry = 0.88f;
		material.aerosol.specificHeat = 4180.0f;

		material.condensate.materialDensity = 1000.0f;
		material.condensate.particleDiameter = 3.0e-6f;
		material.condensate.massExtinction = MieExtinctionCoefficient(1000.0f, 3.0e-6f);
		material.condensate.singleScatteringAlbedo = 0.9999f;
		material.condensate.scatteringAsymmetry = 0.88f;
		material.condensate.specificHeat = 4180.0f;
		material.condensate.latentHeat = kWaterLatentHeatVaporization;

		material.emissivity = 0.0f;
		material.incandescenceThreshold = 5000.0f;
		material.groundDepositionRate = 0.03f;
		return material;
	}

	SmokeMaterial TyreRubber() {
		SmokeMaterial material{};
		material.name = "Tyre Rubber";
		material.carrierGasConstant = 286.0f;
		material.carrierSpecificHeat = 1050.0f;

		material.aerosol.materialDensity = 1150.0f;
		material.aerosol.particleDiameter = 0.4e-6f;
		material.aerosol.massExtinction = MieExtinctionCoefficient(1150.0f, 0.4e-6f);
		// Carbon black plus oil: between soot and oil smoke, grey-blue.
		material.aerosol.singleScatteringAlbedo = 0.62f;
		material.aerosol.scatteringAsymmetry = 0.50f;
		material.aerosol.specificHeat = 1600.0f;
		material.aerosol.extinctionTint = glm::vec3(0.92f, 0.96f, 1.06f);

		material.condensate.materialDensity = 1000.0f;
		material.condensate.particleDiameter = 2.0e-6f;
		material.condensate.massExtinction = MieExtinctionCoefficient(1000.0f, 2.0e-6f);
		material.condensate.singleScatteringAlbedo = 0.9999f;
		material.condensate.scatteringAsymmetry = 0.86f;
		material.condensate.specificHeat = 4180.0f;
		material.condensate.latentHeat = kWaterLatentHeatVaporization;

		material.emissivity = 0.7f;
		material.incandescenceThreshold = 1200.0f;
		material.groundDepositionRate = 0.06f;
		return material;
	}

	SmokeMaterial RoadDust() {
		SmokeMaterial material{};
		material.name = "Road Dust";
		material.carrierGasConstant = kAirGasConstant;
		material.carrierSpecificHeat = kAirSpecificHeat;

		material.aerosol.materialDensity = 2650.0f;   // quartz
		// Coarse enough to settle at mm/s, unlike sub-micron smoke.
		material.aerosol.particleDiameter = 12.0e-6f;
		material.aerosol.massExtinction = MieExtinctionCoefficient(2650.0f, 12.0e-6f);
		material.aerosol.singleScatteringAlbedo = 0.88f;
		material.aerosol.scatteringAsymmetry = 0.75f;
		material.aerosol.specificHeat = 830.0f;
		material.aerosol.extinctionTint = glm::vec3(1.0f, 0.90f, 0.74f);

		material.condensate.materialDensity = 1000.0f;
		material.condensate.particleDiameter = 2.0e-6f;
		material.condensate.massExtinction = MieExtinctionCoefficient(1000.0f, 2.0e-6f);
		material.condensate.singleScatteringAlbedo = 0.9999f;
		material.condensate.scatteringAsymmetry = 0.86f;
		material.condensate.specificHeat = 4180.0f;
		material.condensate.latentHeat = kWaterLatentHeatVaporization;

		material.emissivity = 0.0f;
		material.incandescenceThreshold = 5000.0f;
		material.groundDepositionRate = 0.25f;
		return material;
	}

	SmokeMaterial BrakeDust() {
		SmokeMaterial material{};
		material.name = "Brake Dust";
		material.carrierGasConstant = kAirGasConstant;
		material.carrierSpecificHeat = kAirSpecificHeat;

		material.aerosol.materialDensity = 4000.0f;   // iron-rich pad and disc debris
		material.aerosol.particleDiameter = 3.0e-6f;
		material.aerosol.massExtinction = MieExtinctionCoefficient(4000.0f, 3.0e-6f);
		material.aerosol.singleScatteringAlbedo = 0.45f;
		material.aerosol.scatteringAsymmetry = 0.70f;
		material.aerosol.specificHeat = 500.0f;
		material.aerosol.extinctionTint = glm::vec3(1.0f, 0.86f, 0.80f);

		material.condensate.materialDensity = 1000.0f;
		material.condensate.particleDiameter = 2.0e-6f;
		material.condensate.massExtinction = MieExtinctionCoefficient(1000.0f, 2.0e-6f);
		material.condensate.singleScatteringAlbedo = 0.9999f;
		material.condensate.scatteringAsymmetry = 0.86f;
		material.condensate.specificHeat = 4180.0f;
		material.condensate.latentHeat = kWaterLatentHeatVaporization;

		// Brake dust comes off glowing after a hard stop.
		material.emissivity = 0.85f;
		material.incandescenceThreshold = 900.0f;
		material.groundDepositionRate = 0.3f;
		return material;
	}

	// ---- Effects ----

	const char* EffectName(const Effect effect) {
		switch (effect) {
		case Effect::ExhaustOilSmoke: return "Exhaust Oil Smoke";
		case Effect::DieselStack:     return "Diesel Stack";
		case Effect::ColdStartVapour: return "Cold Start Vapour";
		case Effect::CoolantVent:     return "Coolant Vent";
		case Effect::ThickCoolantFog: return "Thick Coolant Fog";
		case Effect::HeavyFloorFog:   return "Heavy Floor Fog";
		case Effect::TyreSmoke:       return "Tyre Smoke";
		case Effect::WheelDust:       return "Wheel Dust";
		case Effect::BrakeSmoke:      return "Brake Smoke";
		default:                      return "Unknown";
		}
	}

	SmokeMaterial MaterialFor(const Effect effect) {
		switch (effect) {
		case Effect::ExhaustOilSmoke: return BurntEngineOil();
		case Effect::DieselStack:     return Soot();
		case Effect::ColdStartVapour: return Soot();
		case Effect::CoolantVent:     return Steam();
		case Effect::ThickCoolantFog: return CoolantFog();
		case Effect::HeavyFloorFog:   return CoolantFog();
		case Effect::TyreSmoke:       return TyreRubber();
		case Effect::WheelDust:       return RoadDust();
		case Effect::BrakeSmoke:      return BrakeDust();
		default:                      return SmokeMaterial{};
		}
	}

	EmitterDesc EmitterFor(const Effect effect) {
		EmitterDesc emitter{};
		emitter.name = EffectName(effect);
		emitter.direction = glm::vec3(0.0f, 1.0f, 0.0f);
		emitter.tangent = glm::vec3(1.0f, 0.0f, 0.0f);

		switch (effect) {
		case Effect::ExhaustOilSmoke:
			// 2-litre engine at fast idle, ~35 g/s of air.
			emitter.shape = EmitterShape::Disc;
			emitter.exitRadius = 0.032f;          // 64 mm tailpipe
			emitter.gasMassFlow = 0.035f;
			emitter.aerosolLoading = 1.5e-3f;     // kg oil per kg air, worn valve seals
			emitter.vapourLoading = 0.06f;        // combustion water
			emitter.exitVelocity = 16.0f;
			emitter.coneAngleDegrees = 9.0f;
			emitter.swirl = 1.5f;
			emitter.exitTemperature = 460.0f;
			emitter.pulse.frequency = 30.0f;      // four cylinders at ~900 rpm
			emitter.pulse.depth = 0.45f;
			emitter.pulse.sharpness = 0.6f;
			emitter.pulse.turbulentJitter = 0.20f;
			emitter.vortexRingStrength = 0.10f;
			emitter.parcelsPerSecond = 440.0f;
			emitter.maxParcels = 9000u;
			emitter.maxLifetime = 12.0f;
			emitter.turbulenceScale = 1.2f;
			emitter.rotationRate = 0.7f;
			break;

		case Effect::DieselStack:
			emitter.shape = EmitterShape::Disc;
			emitter.exitRadius = 0.06f;           // 120 mm stack
			emitter.gasMassFlow = 0.12f;
			// Full throttle, no particulate filter. A DPF-equipped engine is
			// about 100x lower.
			emitter.aerosolLoading = 4.0e-3f;
			emitter.vapourLoading = 0.07f;
			emitter.exitVelocity = 28.0f;
			emitter.coneAngleDegrees = 6.0f;
			emitter.exitTemperature = 620.0f;
			emitter.pulse.frequency = 35.0f;
			emitter.pulse.depth = 0.7f;
			emitter.pulse.sharpness = 0.8f;
			emitter.pulse.turbulentJitter = 0.25f;
			emitter.vortexRingStrength = 0.30f;
			emitter.parcelsPerSecond = 520.0f;
			emitter.maxParcels = 12000u;
			emitter.maxLifetime = 16.0f;
			emitter.turbulenceScale = 1.1f;
			break;

		case Effect::ColdStartVapour:
			// Mostly combustion water vapour; only visible below its dew point.
			emitter.shape = EmitterShape::Disc;
			emitter.exitRadius = 0.028f;
			emitter.gasMassFlow = 0.030f;
			emitter.aerosolLoading = 4.0e-5f;     // condensation nuclei
			emitter.vapourLoading = 0.12f;
			emitter.exitVelocity = 11.0f;
			emitter.coneAngleDegrees = 11.0f;
			emitter.exitTemperature = 340.0f;
			emitter.pulse.frequency = 24.0f;
			emitter.pulse.depth = 0.5f;
			emitter.parcelsPerSecond = 400.0f;
			emitter.maxParcels = 7000u;
			emitter.maxLifetime = 10.0f;
			emitter.turbulenceScale = 1.0f;
			break;

		case Effect::CoolantVent:
			// Coolant flashing off a hot manifold; condenses as it cools.
			emitter.shape = EmitterShape::Disc;
			emitter.exitRadius = 0.05f;
			emitter.gasMassFlow = 0.055f;
			emitter.condensateLoading = 0.10f;
			emitter.vapourLoading = 0.45f;
			emitter.exitVelocity = 8.0f;
			emitter.coneAngleDegrees = 35.0f;
			emitter.exitTemperature = 368.0f;
			emitter.pulse.frequency = 3.0f;
			emitter.pulse.depth = 0.35f;
			emitter.pulse.turbulentJitter = 0.3f;
			emitter.parcelsPerSecond = 480.0f;
			emitter.maxParcels = 12000u;
			emitter.maxLifetime = 20.0f;
			emitter.turbulenceScale = 1.3f;
			break;

		case Effect::ThickCoolantFog:
			// 350 g liquid per kg air, ~40% denser than ambient. Sinks and spreads
			// as a gravity current until entrainment dilutes and warms it.
			emitter.shape = EmitterShape::Disc;
			emitter.exitRadius = 0.08f;
			emitter.gasMassFlow = 0.09f;
			emitter.condensateLoading = 0.35f;
			emitter.vapourLoading = 0.02f;
			emitter.exitVelocity = 2.2f;
			emitter.coneAngleDegrees = 45.0f;
			emitter.exitTemperature = 284.0f;     // cooler than a 288 K ambient
			emitter.pulse.turbulentJitter = 0.18f;
			// High parcel count so the dense surface looks soft rather than lumpy.
			// Does not affect density or motion.
			emitter.parcelsPerSecond = 750.0f;
			emitter.maxParcels = 26000u;
			emitter.maxLifetime = 45.0f;
			emitter.cullOpticalDepth = 0.003f;
			// Keep turbulence low so the fog stays coherent.
			emitter.turbulenceScale = 0.55f;
			emitter.rotationRate = 0.25f;
			break;

		case Effect::HeavyFloorFog:
			// ~0.85 kg liquid per kg air, roughly double ambient density.
			emitter.shape = EmitterShape::Disc;
			emitter.exitRadius = 0.10f;
			emitter.gasMassFlow = 0.12f;
			emitter.condensateLoading = 0.85f;
			emitter.vapourLoading = 0.01f;
			emitter.exitVelocity = 1.2f;
			emitter.coneAngleDegrees = 60.0f;
			emitter.exitTemperature = 279.0f;
			emitter.parcelsPerSecond = 850.0f;
			emitter.maxParcels = 34000u;
			emitter.maxLifetime = 75.0f;
			emitter.cullOpticalDepth = 0.0025f;
			emitter.turbulenceScale = 0.35f;
			emitter.rotationRate = 0.15f;
			break;

		case Effect::TyreSmoke:
			// Line emitter along the contact patch gives a flat sheet.
			emitter.shape = EmitterShape::Line;
			emitter.lineLength = 0.22f;
			emitter.gasMassFlow = 0.06f;
			emitter.aerosolLoading = 3.0e-3f;
			emitter.exitVelocity = 6.0f;
			emitter.coneAngleDegrees = 55.0f;
			emitter.exitTemperature = 480.0f;
			emitter.pulse.turbulentJitter = 0.35f;
			emitter.parcelsPerSecond = 600.0f;
			emitter.maxParcels = 14000u;
			emitter.maxLifetime = 14.0f;
			emitter.turbulenceScale = 1.6f;
			emitter.rotationRate = 1.1f;
			break;

		case Effect::WheelDust:
			emitter.shape = EmitterShape::Disc;
			emitter.exitRadius = 0.15f;
			emitter.gasMassFlow = 0.04f;
			// Much higher than smoke on purpose: extinction per kg scales as
			// 1/diameter, so 12 um grit needs far more mass to be visible.
			emitter.aerosolLoading = 0.12f;
			emitter.exitVelocity = 3.0f;
			emitter.coneAngleDegrees = 60.0f;
			emitter.exitTemperature = kSeaLevelTemperature;
			emitter.pulse.turbulentJitter = 0.4f;
			emitter.parcelsPerSecond = 440.0f;
			emitter.maxParcels = 10000u;
			emitter.maxLifetime = 18.0f;
			emitter.turbulenceScale = 1.4f;
			break;

		case Effect::BrakeSmoke:
			emitter.shape = EmitterShape::Disc;
			emitter.exitRadius = 0.06f;
			emitter.gasMassFlow = 0.02f;
			// Coarse particles, as with road dust.
			emitter.aerosolLoading = 4.0e-2f;
			emitter.exitVelocity = 2.5f;
			emitter.coneAngleDegrees = 50.0f;
			emitter.exitTemperature = 920.0f;     // glowing off a hard stop
			emitter.parcelsPerSecond = 360.0f;
			emitter.maxParcels = 6000u;
			emitter.maxLifetime = 12.0f;
			emitter.turbulenceScale = 1.3f;
			break;

		default:
			break;
		}
		return emitter;
	}

	CurlNoiseParams TurbulenceFor(const Effect effect) {
		CurlNoiseParams params{};
		switch (effect) {
		case Effect::ExhaustOilSmoke:
		case Effect::ColdStartVapour:
			params.velocityScale = 0.42f;
			params.integralLengthScale = 0.45f;
			params.octaves = 4;
			params.timeScale = 1.0f;
			break;
		case Effect::DieselStack:
			params.velocityScale = 0.75f;
			params.integralLengthScale = 0.9f;
			params.octaves = 4;
			break;
		case Effect::CoolantVent:
			params.velocityScale = 0.55f;
			params.integralLengthScale = 0.7f;
			params.octaves = 4;
			break;
		case Effect::ThickCoolantFog:
			// Large, slow eddies.
			params.velocityScale = 0.22f;
			params.integralLengthScale = 1.4f;
			params.octaves = 3;
			params.timeScale = 0.6f;
			break;
		case Effect::HeavyFloorFog:
			params.velocityScale = 0.14f;
			params.integralLengthScale = 2.0f;
			params.octaves = 3;
			params.timeScale = 0.45f;
			break;
		case Effect::TyreSmoke:
			params.velocityScale = 0.9f;
			params.integralLengthScale = 0.5f;
			params.octaves = 5;
			params.timeScale = 1.3f;
			break;
		case Effect::WheelDust:
		case Effect::BrakeSmoke:
			params.velocityScale = 0.6f;
			params.integralLengthScale = 0.6f;
			params.octaves = 4;
			break;
		default:
			break;
		}
		return params;
	}

	EmitterHandle Install(System& system, const Effect effect, const glm::vec3& position,
		const glm::vec3& direction) {
		const uint16_t materialIndex = system.AddMaterial(MaterialFor(effect));
		EmitterDesc emitter = EmitterFor(effect);
		emitter.materialIndex = materialIndex;
		emitter.position = position;
		if (glm::length(direction) > 1e-6f) {
			emitter.direction = glm::normalize(direction);
		}
		return system.AddEmitter(emitter);
	}

	EmitterHandle InstallStandalone(System& system, const Effect effect, const glm::vec3& position,
		const glm::vec3& direction) {
		Atmosphere& atmosphere = system.GetAtmosphere();
		atmosphere.groundHeight = 0.0f;
		atmosphere.up = glm::vec3(0.0f, 1.0f, 0.0f);
		// Still, mildly stable morning so the preset's own behaviour dominates.
		atmosphere.seaLevelTemperature = kSeaLevelTemperature;
		atmosphere.lapseRate = kStandardLapseRate;
		// Damp air. Evaporating fog sits near the wet-bulb temperature (about
		// 4 K below air at 55% RH, under 2 K at 75%), which decides whether a
		// fog pool can warm enough to lift.
		atmosphere.relativeHumidity = 0.75f;
		atmosphere.windSpeedAtReference = 0.6f;
		atmosphere.windDirection = glm::vec3(1.0f, 0.0f, 0.0f);
		atmosphere.surfaceRoughness = 0.03f;
		// K above air; conservative for paved ground in daylight (tarmac runs
		// 15-25 K). Without a warm floor, evaporatively cooled fog never lifts.
		atmosphere.groundTemperatureOffset = 8.0f;

		system.Turbulence().params = TurbulenceFor(effect);
		system.Ground().layerSettings.enabled = true;

		// Cold start needs a freezing ambient, otherwise the plume is invisible.
		if (effect == Effect::ColdStartVapour) {
			atmosphere.seaLevelTemperature = CelsiusToKelvin(-3.0f);
			atmosphere.relativeHumidity = 0.85f;
		}
		return Install(system, effect, position, direction);
	}
}
