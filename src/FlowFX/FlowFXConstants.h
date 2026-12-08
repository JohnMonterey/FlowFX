#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

// Physical constants and the analytic ambient atmosphere. All values are SI.
namespace FlowFX
{
	// ---- Universal constants ----

	inline constexpr float kGravity = 9.80665f;                 // m/s^2
	inline constexpr float kUniversalGasConstant = 8.314462618f; // J/(mol*K)
	// W/(m^2*K^4), used for radiative cooling of hot soot.
	inline constexpr float kStefanBoltzmann = 5.670374419e-8f;

	// Dry air. R_specific = R_u / M.
	inline constexpr float kAirMolarMass = 0.0289647f;          // kg/mol
	inline constexpr float kAirGasConstant = 287.0528f;         // J/(kg*K)
	inline constexpr float kAirSpecificHeat = 1005.0f;          // J/(kg*K) at constant pressure
	// Reference viscosity at 288 K for Sutherland's law, Pa*s.
	inline constexpr float kAirViscosityRef = 1.7894e-5f;
	inline constexpr float kAirViscosityRefTemperature = 288.15f;
	inline constexpr float kSutherlandConstant = 110.4f;        // K, for air

	// Water vapour.
	inline constexpr float kWaterMolarMass = 0.0180153f;        // kg/mol
	inline constexpr float kWaterVapourGasConstant = 461.523f;  // J/(kg*K)
	inline constexpr float kWaterLatentHeatVaporization = 2.257e6f; // J/kg at 373 K
	inline constexpr float kWaterVapourSpecificHeat = 1864.0f;  // J/(kg*K)
	// Diffusivity of water vapour in air at 298 K, m^2/s (d-squared law evaporation).
	inline constexpr float kVapourDiffusivity = 2.5e-5f;

	// ISA at mean sea level.
	inline constexpr float kSeaLevelPressure = 101325.0f;       // Pa
	inline constexpr float kSeaLevelTemperature = 288.15f;      // K
	inline constexpr float kSeaLevelDensity = 1.225f;           // kg/m^3
	inline constexpr float kStandardLapseRate = 0.0065f;        // K/m

	// g/c_p, ~9.76 K/km.
	inline constexpr float kDryAdiabaticLapseRate = kGravity / kAirSpecificHeat;

	inline constexpr float kKelvinOffset = 273.15f;
	inline constexpr float CelsiusToKelvin(const float celsius) { return celsius + kKelvinOffset; }
	inline constexpr float KelvinToCelsius(const float kelvin) { return kelvin - kKelvinOffset; }

	// ---- Air properties ----

	// Sutherland's law.
	inline float AirDynamicViscosity(const float temperatureK) {
		const float t = std::max(temperatureK, 1.0f);
		const float ratio = t / kAirViscosityRefTemperature;
		return kAirViscosityRef * ratio * std::sqrt(ratio)
			* (kAirViscosityRefTemperature + kSutherlandConstant) / (t + kSutherlandConstant);
	}

	// rho = P / (R * T)
	inline float IdealGasDensity(const float pressurePa, const float temperatureK, const float gasConstant) {
		return pressurePa / (std::max(gasConstant, 1.0f) * std::max(temperatureK, 1.0f));
	}

	// Saturation vapour pressure of water, Pa. Tetens formula, valid roughly -30..+50 C.
	inline float SaturationVapourPressure(const float temperatureK) {
		const float tc = KelvinToCelsius(temperatureK);
		return 610.78f * std::exp(17.27f * tc / std::max(tc + 237.3f, 1.0f));
	}

	// ---- Ambient atmosphere ----

	struct AmbientSample {
		float density = kSeaLevelDensity;        // kg/m^3
		float temperature = kSeaLevelTemperature;// K
		float pressure = kSeaLevelPressure;      // Pa
		float dynamicViscosity = kAirViscosityRef;
		// Vapour mass fraction of the ambient air.
		float humidityMassFraction = 0.006f;
		glm::vec3 wind = glm::vec3(0.0f);        // m/s, world space
	};

	// Analytic ambient field: log-law wind near the ground plus a constant lapse rate.
	struct Atmosphere {
		// World-space ground height; altitude for wind and the ground layer is measured from here.
		float groundHeight = 0.0f;

		float seaLevelTemperature = kSeaLevelTemperature;
		float seaLevelPressure = kSeaLevelPressure;
		// Environmental lapse rate, K/m. Above kDryAdiabaticLapseRate is unstable,
		// below is stable, negative is an inversion.
		float lapseRate = kStandardLapseRate;
		float relativeHumidity = 0.55f;          // 0..1

		// Ground surface temperature relative to the air above it, K.
		// Evaporating ground fog sits below ambient (near wet-bulb), so without
		// heat conducted in from the floor it never lifts.
		float groundTemperatureOffset = 0.0f;

		// Log-law wind profile: u(z) = u_ref * ln(z/z0) / ln(z_ref/z0).
		glm::vec3 windDirection = glm::vec3(1.0f, 0.0f, 0.0f);
		float windSpeedAtReference = 0.0f;       // m/s
		float windReferenceHeight = 10.0f;       // m
		// Roughness length z0, m. 0.0002 open water, 0.03 grass, 0.1 farmland,
		// 0.5 suburb, 1.0+ city centre.
		float surfaceRoughness = 0.03f;
		// Gust amplitude as a fraction of mean wind, and gust period in seconds.
		// Applied by the wind force module.
		float gustFraction = 0.25f;
		float gustPeriod = 7.0f;

		glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f);

		float HeightAboveGround(const glm::vec3& worldPosition) const {
			return glm::dot(worldPosition, up) - groundHeight;
		}

		// Mean wind at a height from the log profile; zero below the roughness length.
		glm::vec3 MeanWind(const float heightAboveGround) const {
			if (windSpeedAtReference <= 0.0f) {
				return glm::vec3(0.0f);
			}
			const float z0 = std::max(surfaceRoughness, 1e-4f);
			const float z = std::max(heightAboveGround, 0.0f);
			if (z <= z0) {
				return glm::vec3(0.0f);
			}
			const float zRef = std::max(windReferenceHeight, z0 * 2.0f);
			const float scale = std::log(z / z0) / std::log(zRef / z0);
			const glm::vec3 dir = glm::length(windDirection) > 1e-6f
				? glm::normalize(windDirection)
				: glm::vec3(0.0f);
			return dir * (windSpeedAtReference * scale);
		}

		AmbientSample Sample(const glm::vec3& worldPosition) const {
			const float height = HeightAboveGround(worldPosition);
			AmbientSample out{};
			out.temperature = std::max(seaLevelTemperature - lapseRate * height, 100.0f);
			// Hydrostatic pressure with constant lapse rate; the isothermal case
			// is handled separately to avoid 0/0.
			if (std::abs(lapseRate) > 1e-6f) {
				const float base = std::max(1.0f - lapseRate * height / seaLevelTemperature, 1e-3f);
				const float exponent = kGravity / (kAirGasConstant * lapseRate);
				out.pressure = seaLevelPressure * std::pow(base, exponent);
			}
			else {
				out.pressure = seaLevelPressure
					* std::exp(-kGravity * height / (kAirGasConstant * seaLevelTemperature));
			}
			out.humidityMassFraction = std::clamp(relativeHumidity, 0.0f, 1.0f)
				* SaturationVapourPressure(out.temperature) * kWaterMolarMass
				/ std::max(out.pressure * kAirMolarMass, 1.0f);
			// Moist air is slightly lighter than dry air.
			const float mixedGasConstant = kAirGasConstant * (1.0f - out.humidityMassFraction)
				+ kWaterVapourGasConstant * out.humidityMassFraction;
			out.density = IdealGasDensity(out.pressure, out.temperature, mixedGasConstant);
			out.dynamicViscosity = AirDynamicViscosity(out.temperature);
			out.wind = MeanWind(height);
			return out;
		}
	};
}
