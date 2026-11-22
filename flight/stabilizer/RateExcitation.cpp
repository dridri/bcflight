#include <cmath>
#include <algorithm>
#include "RateExcitation.h"

static constexpr float MAX_AMPLITUDE = 60.0f;
static constexpr float MAX_ANGLE = 10.0f;
static constexpr float MIN_PULSE = 0.02f;
static constexpr float MAX_PULSE = 0.5f;
static constexpr float MIN_REST = 0.1f;
static constexpr float MAX_PERIOD = 2.0f;
static constexpr uint8_t MAX_CYCLES = 30;
static constexpr float MAX_STICK_LIMIT = 200.0f;


RateExcitation::RateExcitation()
	: mParams( Params() )
	, mState( Off )
	, mTime( 0.0f )
	, mCycle( 0 )
{
}


RateExcitation::Params RateExcitation::Limit( const Params& params )
{
	Params p = params;
	if ( p.axis > 3 or not std::isfinite( p.amplitude ) or not std::isfinite( p.pulse ) or not std::isfinite( p.period ) ) {
		p = Params();
		return p;
	}
	p.pulse = std::clamp( p.pulse, MIN_PULSE, MAX_PULSE );
	p.amplitude = std::min( { std::abs( p.amplitude ), MAX_AMPLITUDE, MAX_ANGLE / p.pulse } );
	p.period = std::clamp( p.period, 2.0f * p.pulse + MIN_REST, MAX_PERIOD );
	p.cycles = std::clamp( p.cycles, (uint8_t)1, MAX_CYCLES );
	if ( not std::isfinite( p.stickLimit ) or p.stickLimit <= 0.0f ) {
		p.stickLimit = p.amplitude;
	}
	p.stickLimit = std::min( p.stickLimit, MAX_STICK_LIMIT );
	if ( p.amplitude == 0.0f ) {
		p.axis = 0;
	}
	return p;
}


void RateExcitation::Start( const Params& params )
{
	mParams = Limit( params );
	mTime = 0.0f;
	mCycle = 0;
	mState = ( mParams.axis != 0 ) ? Running : Off;
}


void RateExcitation::Stop()
{
	mState = Off;
}


void RateExcitation::Abort( State reason )
{
	if ( mState == Running ) {
		mState = reason;
	}
}


float RateExcitation::Update( float setpoint, float dt )
{
	if ( mState != Running ) {
		return 0.0f;
	}
	if ( std::abs( setpoint ) > mParams.stickLimit ) {
		mState = StoppedByStick;
		return 0.0f;
	}

	float sign = ( mCycle % 2 ) ? -1.0f : 1.0f;
	float value = 0.0f;
	if ( mTime < mParams.pulse ) {
		value = sign * mParams.amplitude;
	} else if ( mTime < 2.0f * mParams.pulse ) {
		value = -sign * mParams.amplitude;
	}

	mTime += dt;
	if ( mTime >= mParams.period ) {
		mTime -= mParams.period;
		mCycle++;
		if ( mCycle >= mParams.cycles ) {
			mState = Done;
		}
	}

	return value;
}


RateExcitation::State RateExcitation::state() const
{
	return mState;
}


uint8_t RateExcitation::axis() const
{
	return ( mState != Off ) ? mParams.axis : 0;
}
