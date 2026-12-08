#pragma once

#include "FlowFX/FlowFXSystem.h"

#include <glm/glm.hpp>

// Built-in smoke materials and effect presets. Values are physical measurements
// or estimates, so presets respond sensibly to wind, temperature and humidity.
namespace FlowFX::Presets
{
	// ---- Materials ----
	// Flame soot: diesel, rich petrol, anything burning dirty.
	SmokeMaterial Soot();
	// Lube oil burnt in the cylinder (worn valve seals, two-strokes). Blue smoke.
	SmokeMaterial BurntEngineOil();
	// Glycol/water coolant flashed into a droplet fog.
	SmokeMaterial CoolantFog();
	SmokeMaterial Steam();
	// Pyrolysed rubber from a spinning or locked tyre.
	SmokeMaterial TyreRubber();
	SmokeMaterial RoadDust();
	// Iron-rich brake pad and disc debris.
	SmokeMaterial BrakeDust();

	// ---- Effects ----
	enum class Effect : uint8_t {
		// Blue oil smoke from a tailpipe.
		ExhaustOilSmoke = 0,
		// Black soot from a truck stack under load.
		DieselStack,
		// Cold-start condensation plume; invisible in warm air.
		ColdStartVapour,
		// Coolant flashing to steam on a hot surface.
		CoolantVent,
		// Dense fog that sinks, spreads along the floor, then lifts once warmed.
		ThickCoolantFog,
		// Thicker and colder; stays down much longer.
		HeavyFloorFog,
		TyreSmoke,
		WheelDust,
		BrakeSmoke,

		Count,
	};

	const char* EffectName(Effect effect);

	SmokeMaterial MaterialFor(Effect effect);
	// Emitter at the origin pointing along +Y. materialIndex is left for the
	// caller to set; Install() does it for you.
	EmitterDesc EmitterFor(Effect effect);
	// Turbulence is global, so this only suits scenes dominated by one effect.
	CurlNoiseParams TurbulenceFor(Effect effect);

	// Adds the effect's material and emitter to the system.
	EmitterHandle Install(System& system, Effect effect, const glm::vec3& position,
		const glm::vec3& direction);

	// Sets up atmosphere, ground layer, turbulence and one emitter. For previews
	// and tests; real scenes should configure their own atmosphere.
	EmitterHandle InstallStandalone(System& system, Effect effect, const glm::vec3& position,
		const glm::vec3& direction);
}
