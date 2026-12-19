#include <cmath>
#include <algorithm>
#include "RunawayTakeoff.h"

static constexpr float TRIGGER_PIDSUM = 0.6f;
static constexpr float TRIGGER_GYRO_RP = 15.0f;
static constexpr float TRIGGER_GYRO_YAW = 50.0f;
static constexpr float TRIGGER_DELAY = 0.075f;
static constexpr float STABLE_PIDSUM = 0.1f;
static constexpr float STABLE_THRUST = 0.18f;
static constexpr float STABLE_THRUST_HIGH = 0.27f;
static constexpr float STABLE_SETPOINT = 5.0f;
static constexpr float STABLE_DELAY = 0.5f;
static constexpr float GROUNDED_THRUST = 0.15f;


RunawayTakeoff::RunawayTakeoff()
{
	Reset();
}


void RunawayTakeoff::Reset()
{
	mActive = true;
	mAirborne = false;
	mTriggerTime = 0.0f;
	mStableTime = 0.0f;
	mAirborneTime = 0.0f;
}


bool RunawayTakeoff::active() const
{
	return mActive;
}


bool RunawayTakeoff::airborne() const
{
	return mAirborne;
}


bool RunawayTakeoff::grounded( float thrust ) const
{
	return not mAirborne and thrust <= GROUNDED_THRUST;
}


bool RunawayTakeoff::Update( const Vector3f& pidSum, const Vector3f& gyroscope, const Vector3f& setpoint, float thrust, float dt )
{
	if ( not mActive ) {
		return false;
	}

	float maxPidSum = std::max( { std::abs( pidSum.x ), std::abs( pidSum.y ), std::abs( pidSum.z ) } );
	float maxSetpoint = std::max( { std::abs( setpoint.x ), std::abs( setpoint.y ), std::abs( setpoint.z ) } );

	if ( not mAirborne and maxPidSum < STABLE_PIDSUM and thrust >= STABLE_THRUST ) {
		mAirborneTime += dt;
		mAirborne = mAirborneTime > STABLE_DELAY;
	}

	bool stable = maxPidSum < STABLE_PIDSUM and ( thrust >= STABLE_THRUST_HIGH or ( thrust >= STABLE_THRUST and maxSetpoint >= STABLE_SETPOINT ) );
	if ( stable ) {
		mStableTime += dt;
		if ( mStableTime > STABLE_DELAY ) {
			mActive = false;
			mAirborne = true;
			return false;
		}
	}

	bool spinning = std::abs( gyroscope.x ) > TRIGGER_GYRO_RP or std::abs( gyroscope.y ) > TRIGGER_GYRO_RP or std::abs( gyroscope.z ) > TRIGGER_GYRO_YAW;
	if ( maxPidSum >= TRIGGER_PIDSUM and spinning ) {
		mTriggerTime += dt;
	} else {
		mTriggerTime = 0.0f;
	}

	return mTriggerTime > TRIGGER_DELAY;
}
