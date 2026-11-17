#pragma once

#include <stdint.h>

namespace ESCSettings {

typedef enum : uint16_t {
	Reversed = 1,
	Bidirectional = 2,
	TimingAdvance = 3,
	AutoTiming = 4,
	PWMFrequency = 5,
	VariablePWM = 6,
	ComplementaryPWM = 7,
	StartupPower = 8,
	SineStartup = 9,
	SineRange = 10,
	SinePower = 11,
	MotorKV = 12,
	MotorPoles = 13,
	BrakeOnStop = 14,
	BrakeStrength = 15,
	RunningBrake = 16,
	ActiveBrakePower = 17,
	StuckRotorProtection = 18,
	StallProtection = 19,
	BeepVolume = 20,
	TemperatureLimit = 21,
	CurrentLimit = 22,
	LowVoltageCutoff = 23,
	LowCellVoltage = 24,
	AbsoluteCutoff = 25,
	Ramp = 26,
	MinimumDuty = 27,
} ID;

typedef enum : uint8_t {
	Idle = 0,
	Entering,
	Ready,
	Writing,
	Exiting,
	Error,
	Unknown = 0xFF,
} State;

typedef struct {
	uint16_t id;
	int32_t value;
	int32_t min;
	int32_t max;
} Setting;

// Settings per ESC_PROG_READ page
static const uint8_t PageSize = 4;

typedef struct {
	ID id;
	const char* name;
	const char* unit;
	uint8_t decimals;
	const char* options; // '|' separated labels for enumerated values starting at 0, nullptr otherwise
} Definition;

static const Definition definitions[] = {
	{ Reversed, "Reversed direction", "", 0, "No|Yes" },
	{ Bidirectional, "Bidirectional", "", 0, "No|Yes" },
	{ TimingAdvance, "Timing advance", "°", 1, nullptr },
	{ AutoTiming, "Auto timing advance", "", 0, "No|Yes" },
	{ PWMFrequency, "PWM frequency", "kHz", 0, nullptr },
	{ VariablePWM, "Variable PWM", "", 0, "Off|On|By RPM" },
	{ ComplementaryPWM, "Complementary PWM", "", 0, "No|Yes" },
	{ StartupPower, "Startup power", "%", 0, nullptr },
	{ SineStartup, "Sine startup", "", 0, "No|Yes" },
	{ SineRange, "Sine startup range", "%", 0, nullptr },
	{ SinePower, "Sine startup power", "", 0, nullptr },
	{ MotorKV, "Motor KV", "rpm/V", 0, nullptr },
	{ MotorPoles, "Motor poles", "", 0, nullptr },
	{ BrakeOnStop, "Brake on stop", "", 0, "Off|On|Active" },
	{ BrakeStrength, "Brake strength", "", 0, nullptr },
	{ RunningBrake, "Running brake level", "", 0, nullptr },
	{ ActiveBrakePower, "Active brake power", "%", 0, nullptr },
	{ StuckRotorProtection, "Stuck rotor protection", "", 0, "No|Yes" },
	{ StallProtection, "Stall protection", "", 0, "No|Yes" },
	{ BeepVolume, "Beep volume", "", 0, nullptr },
	{ TemperatureLimit, "Temperature limit (max = off)", "°C", 0, nullptr },
	{ CurrentLimit, "Current limit (max = off)", "A", 0, nullptr },
	{ LowVoltageCutoff, "Low voltage cutoff", "", 0, "Off|Per cell|Absolute" },
	{ LowCellVoltage, "Cell cutoff voltage", "V", 2, nullptr },
	{ AbsoluteCutoff, "Absolute cutoff voltage", "V", 1, nullptr },
	{ Ramp, "Max ramp", "%/ms", 1, nullptr },
	{ MinimumDuty, "Minimum duty cycle", "%", 1, nullptr },
};

static inline const Definition* definition( uint16_t id )
{
	for ( const Definition& d : definitions ) {
		if ( d.id == id ) {
			return &d;
		}
	}
	return nullptr;
}

} // namespace ESCSettings
