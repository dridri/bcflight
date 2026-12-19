#pragma once

#include "Vector.h"

class RunawayTakeoff
{
public:
	RunawayTakeoff();

	void Reset();
	bool Update( const Vector3f& pidSum, const Vector3f& gyroscope, const Vector3f& setpoint, float thrust, float dt );
	bool active() const;
	bool airborne() const;
	bool grounded( float thrust ) const;

protected:
	bool mActive;
	bool mAirborne;
	float mTriggerTime;
	float mStableTime;
	float mAirborneTime;
};
