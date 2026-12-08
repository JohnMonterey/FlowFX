#pragma once

#include "FlowFX/FlowFXConstants.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <string>

// Smoke materials: physical and optical properties of the particulate phases
// (non-volatile aerosol and volatile condensate) a parcel carries.
namespace FlowFX
{
	struct ParticulatePhase {
		// Density of the condensed material itself, not the smoke, kg/m^3.
		// Soot ~1800, lube oil ~880, glycol/water fog ~1040, mineral dust ~2650.
		float materialDensity = 1800.0f;

		// Count-median particle diameter, m.
		float particleDiameter = 0.5e-6f;

		// Mass extinction at visible wavelengths, m^2/kg. Soot is ~8700 at 633 nm
		// (Mulholland & Croarkin); for droplets use MieExtinctionCoefficient().
		float massExtinction = 8700.0f;

		// 0 = pure absorber, 1 = pure scatterer.
		float singleScatteringAlbedo = 0.30f;

		// Henyey-Greenstein g, -1..1. Positive is forward scattering.
		float scatteringAsymmetry = 0.35f;

		// Tint applied to extinction (neutral soot is white).
		glm::vec3 extinctionTint = glm::vec3(1.0f);

		// Latent heat of vaporization, J/kg. Zero means non-volatile.
		float latentHeat = 0.0f;

		// J/(kg*K). Water 4180, glycol 2500, soot 840, mineral dust 830.
		float specificHeat = 840.0f;

		// kg/mol, only used when latentHeat > 0.
		float vapourMolarMass = kWaterMolarMass;

		bool IsVolatile() const { return latentHeat > 0.0f; }
	};

	// Extinction per kg of liquid split into spheres of diameter d:
	// 3 * Q_ext / (2 * rho * d). Q_ext tends to 2 for large droplets and peaks
	// near 4 around the wavelength.
	inline float MieExtinctionCoefficient(const float materialDensity, const float particleDiameter,
		const float wavelength = 550e-9f) {
		const float d = std::max(particleDiameter, 1e-9f);
		const float rho = std::max(materialDensity, 1.0f);
		// Size parameter x = pi*d/lambda; Q_ext is a smooth fit to the first
		// resonance, not a series evaluation.
		const float x = glm::pi<float>() * d / std::max(wavelength, 1e-9f);
		const float qExt = x < 1.0f
			? 2.0f * x * x / (1.0f + x * x)             // Rayleigh-ish roll-off
			: 2.0f + 2.0f * std::exp(-0.4f * (x - 1.0f)); // first resonance -> 2
		return 3.0f * qExt / (2.0f * rho * d);
	}

	// Cunningham slip correction for particles near the mean free path of air (68 nm).
	inline float CunninghamSlipCorrection(const float particleDiameter, const float meanFreePath = 68e-9f) {
		const float knudsen = 2.0f * meanFreePath / std::max(particleDiameter, 1e-12f);
		return 1.0f + knudsen * (1.257f + 0.4f * std::exp(-1.1f / std::max(knudsen, 1e-6f)));
	}

	// Stokes settling velocity with slip correction, m/s, positive downward.
	// Valid for Re < 1.
	inline float TerminalSettlingVelocity(const ParticulatePhase& phase, const AmbientSample& ambient) {
		const float d = std::max(phase.particleDiameter, 1e-12f);
		const float slip = CunninghamSlipCorrection(d);
		const float mu = std::max(ambient.dynamicViscosity, 1e-9f);
		return std::max(phase.materialDensity - ambient.density, 0.0f) * d * d * kGravity * slip / (18.0f * mu);
	}

	// Black-body colour as linear sRGB, normalised so the brightest channel is 1.
	// Kim et al. cubic fit to the Planckian locus (1667-25000 K), then xy -> XYZ -> sRGB.
	inline glm::vec3 BlackBodyLinearRGB(const float temperatureK) {
		const float t = std::clamp(temperatureK, 1667.0f, 25000.0f);
		const float invT = 1000.0f / t;
		const float invT2 = invT * invT;
		const float invT3 = invT2 * invT;

		float x = 0.0f;
		if (t < 4000.0f) {
			x = -0.2661239f * invT3 - 0.2343589f * invT2 + 0.8776956f * invT + 0.179910f;
		}
		else {
			x = -3.0258469f * invT3 + 2.1070379f * invT2 + 0.2226347f * invT + 0.240390f;
		}
		const float x2 = x * x;
		const float x3 = x2 * x;

		float y = 0.0f;
		if (t < 2222.0f) {
			y = -1.1063814f * x3 - 1.34811020f * x2 + 2.18555832f * x - 0.20219683f;
		}
		else if (t < 4000.0f) {
			y = -0.9549476f * x3 - 1.37418593f * x2 + 2.09137015f * x - 0.16748867f;
		}
		else {
			y = 3.0817580f * x3 - 5.87338670f * x2 + 3.75112997f * x - 0.37001483f;
		}

		// xyY (Y = 1) -> XYZ.
		const float safeY = std::max(y, 1e-4f);
		const glm::vec3 xyz(x / safeY, 1.0f, (1.0f - x - safeY) / safeY);
		// XYZ -> linear sRGB (D65).
		const glm::vec3 rgb(
			3.2404542f * xyz.x - 1.5371385f * xyz.y - 0.4985314f * xyz.z,
			-0.9692660f * xyz.x + 1.8760108f * xyz.y + 0.0415560f * xyz.z,
			0.0556434f * xyz.x - 0.2040259f * xyz.y + 1.0572252f * xyz.z);
		// The locus leaves the sRGB gamut slightly at the red end.
		const glm::vec3 positive = glm::max(rgb, glm::vec3(0.0f));
		const float peak = std::max(std::max(positive.r, positive.g), std::max(positive.b, 1e-4f));
		return positive / peak;
	}

	// Carrier gas plus up to two particulate phases.
	struct SmokeMaterial {
		std::string name = "Smoke";

		// Carrier gas as emitted, J/(kg*K).
		float carrierGasConstant = kAirGasConstant;
		float carrierSpecificHeat = kAirSpecificHeat;

		// Soot, oil, dust, rubber. Only lost through ground deposition.
		ParticulatePhase aerosol{};
		// Water or glycol droplets; evaporates into unsaturated air.
		ParticulatePhase condensate{};

		// Black-body glow starts above this temperature, K.
		float incandescenceThreshold = 900.0f;
		// Grey-body emissivity for radiative cooling and glow. 0 disables both.
		float emissivity = 0.9f;

		// Fraction of the volatile phase deposited per second of ground contact.
		float groundDepositionRate = 0.02f;

		// Extinction per kg of each phase, tinted.
		glm::vec3 AerosolExtinction() const { return aerosol.extinctionTint * aerosol.massExtinction; }
		glm::vec3 CondensateExtinction() const { return condensate.extinctionTint * condensate.massExtinction; }
	};
}
