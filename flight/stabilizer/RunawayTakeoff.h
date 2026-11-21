#pragma once

#include "Vector.h"

class RunawayTakeoff
{
public:
	RunawayTakeoff();

	void Reset();
	bool Update( const Vector3f& pidSum, const Vector3f& gyroscope, const Vector3f& setpoint, float thrust, float dt );
	bool active() const;

protected:
	bool mActive;
	float mTriggerTime;
	float mStableTime;
};
