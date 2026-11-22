#pragma once

#include <stdint.h>

class RateExcitation
{
public:
	typedef enum {
		Off = 0,
		Running = 1,
		Done = 2,
		StoppedByStick = 3,
		StoppedByFlight = 4,
	} State;

	typedef struct {
		uint8_t axis;
		uint8_t cycles;
		float amplitude;
		float pulse;
		float period;
		float stickLimit;
	} Params;

	RateExcitation();

	static Params Limit( const Params& params );

	void Start( const Params& params );
	void Stop();
	void Abort( State reason );
	float Update( float setpoint, float dt );

	State state() const;
	uint8_t axis() const;

protected:
	Params mParams;
	State mState;
	float mTime;
	uint8_t mCycle;
};
