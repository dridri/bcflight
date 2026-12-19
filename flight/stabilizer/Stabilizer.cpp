/*
 * BCFlight
 * Copyright (C) 2016 Adrien Aubry (drich)
 * 
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 * 
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
**/

#include <unistd.h>
#include <math.h>
#include <Debug.h>
#include <Main.h>
#include <Board.h>
#include <IMU.h>
#include <Controller.h>
#include "Config.h"
#include "Stabilizer.h"
#include "FlightMetrics.h"


constexpr float lerp(float a, float b, float t) {
	return a + t * (b - a);
}

static const float MIN_COMMAND_INTERVAL = 0.005f;


Stabilizer::Stabilizer()
	: mMain( Main::instance() )
	, mFrame( nullptr )
	, mMode( Rate )
	, mAltitudeHold( false )
	, mRateRollPID( PID<float>() )
	, mRatePitchPID( PID<float>() )
	, mRateYawPID( PID<float>() )
	, mRollHorizonPID( PID<float>() )
	, mPitchHorizonPID( PID<float>() )
	, mAltitudePID( PID<float>() )
	, mAltitudeControl( 0.0f )
	, mDerivativeFilter( nullptr )
	, mFeedForwardGain( 0.0f )
	, mFeedForwardCutoff( 0.0f )
	, mRateScale( 1e-3f )
	, mFilteredCommandDerivative( Vector3f() )
	, mDMinRatio( 1.0f )
	, mDMinGain( 0.0f )
	, mDMinReleaseHz( 2.0f )
	, mDMinActivity( Vector3f() )
	, mLoopTime( 0 )
	, mFixedDt( 0.0f )
	, mTPAMultiplier( 1.0f )
	, mTPAThreshold( 1.0f )
	, mAntiGravityGain( 1.0f )
	, mAntiGravityThreshold( 0.0f )
	, mAntiGravityDecay( 10.0f )
	, mAntigravityThrustAccum( 0.0f )
	, mAntiWindupThreshold( 0.85f )
	, mAntiWindupFactor( 1.0f )
	, mArmed( false )
	, mRunawayTakeoffEnabled( true )
	, mRunawayTakeoffTriggered( false )
	, mExcitationRequest( RateExcitation::Params() )
	, mExcitationRequested( false )
	, mFilteredRPYDerivative( Vector3f() )
	, mLockState( 0 )
	, mHorizonMultiplier( Vector3f( 15.0f, 15.0f, 1.0f ) )
	, mHorizonOffset( Vector3f() )
	, mHorizonMaxRate( Vector3f( 300.0f, 300.0f, 300.0f ) )
	, mMetrics( new FlightMetrics() )
{
	fDebug(this);

	mAltitudePID.setP( 0.001 );
	mAltitudePID.setI( 0.010 );
	mAltitudePID.setDeadBand( 0.05f );
}


Stabilizer::~Stabilizer()
{
	delete mMetrics;
}


Frame* Stabilizer::frame() const
{
	return mFrame;
}


FlightMetrics* Stabilizer::metrics() const
{
	return mMetrics;
}


void Stabilizer::setFrame( Frame* frame )
{
	mFrame = frame;
}


void Stabilizer::setRollP( float p )
{
	mRateRollPID.setP( p );
	LogPIDs();
}


void Stabilizer::setRollI( float i )
{
	mRateRollPID.setI( i );
	LogPIDs();
}


void Stabilizer::setRollD( float d )
{
	mRateRollPID.setD( d );
	LogPIDs();
}


Vector3f Stabilizer::getRollPID() const
{
	return mRateRollPID.getPID();
}


void Stabilizer::setPitchP( float p )
{
	mRatePitchPID.setP( p );
	LogPIDs();
}


void Stabilizer::setPitchI( float i )
{
	mRatePitchPID.setI( i );
	LogPIDs();
}


void Stabilizer::setPitchD( float d )
{
	mRatePitchPID.setD( d );
	LogPIDs();
}


Vector3f Stabilizer::getPitchPID() const
{
	return mRatePitchPID.getPID();
}


void Stabilizer::setYawP( float p )
{
	mRateYawPID.setP( p );
	LogPIDs();
}


void Stabilizer::setYawI( float i )
{
	mRateYawPID.setI( i );
	LogPIDs();
}


void Stabilizer::setYawD( float d )
{
	mRateYawPID.setD( d );
	LogPIDs();
}


Vector3f Stabilizer::getYawPID() const
{
	return mRateYawPID.getPID();
}


void Stabilizer::LogPIDs()
{
	if ( not Main::instance()->blackbox() ) {
		return;
	}
	static const std::string keys[3] = { "Stabilizer:pidRoll", "Stabilizer:pidPitch", "Stabilizer:pidYaw" };
	const Vector3f values[3] = { getRollPID(), getPitchPID(), getYawPID() };
	Main::instance()->blackbox()->Enqueue( keys, values, 3 );
}


Vector3f Stabilizer::lastPIDOutput() const
{
	return Vector3f( mRateRollPID.state(), mRatePitchPID.state(), mRateYawPID.state() );
}


void Stabilizer::setHorizonOffset( const Vector3f& v )
{
	mHorizonOffset = v;
}


Vector3f Stabilizer::horizonOffset() const
{
	return mHorizonOffset;
}


void Stabilizer::setMode( uint32_t mode )
{
	mMode = (Mode)mode;
}


uint32_t Stabilizer::mode() const
{
	return (uint32_t)mMode;
}


void Stabilizer::setAltitudeHold( bool enabled )
{
	mAltitudeHold = enabled;
}


bool Stabilizer::altitudeHold() const
{
	return mAltitudeHold;
}


void Stabilizer::Arm()
{
	LogPIDs();
	mRunawayTakeoff.Reset();
	mArmed = true;
}


void Stabilizer::Disarm()
{
	if ( mArmed and Main::instance()->blackbox() ) {
		Main::instance()->blackbox()->RequestSync();
	}
	mArmed = false;
	mRunawayTakeoffTriggered = false;
}


bool Stabilizer::armed() const
{
	return mArmed;
}


bool Stabilizer::runawayTakeoff() const
{
	return mRunawayTakeoffTriggered;
}


RateExcitation::Params Stabilizer::setExcitation( const RateExcitation::Params& params )
{
	mExcitationRequested = false;
	mExcitationRequest = RateExcitation::Limit( params );
	mExcitationRequested = true;
	return mExcitationRequest;
}


RateExcitation::State Stabilizer::excitationState() const
{
	return mExcitation.state();
}


float Stabilizer::thrust() const
{
	return mThrust;
}


const Vector3f& Stabilizer::RPY() const
{
	return mRPY;
}


const Vector3f& Stabilizer::filteredRPYDerivative() const
{
	return mFilteredRPYDerivative;
}


LuaValue Stabilizer::controls() const
{
	LuaValue ret;
	ret["roll"] = mRPY.x;
	ret["pitch"] = mRPY.y;
	ret["yaw"] = mRPY.z;
	ret["thrust"] = mThrust;
	return ret;
}


void Stabilizer::setLoopTime( uint32_t lt )
{
	mLoopTime = lt;
	mFixedDt = 1.0f / float( 1000000 / lt );
}


uint32_t Stabilizer::loopTime() const
{
	return mLoopTime;
}


void Stabilizer::Reset( const float& yaw )
{
	mRateRollPID.Reset();
	mRatePitchPID.Reset();
	mRateYawPID.Reset();
	mRollHorizonPID.Reset();
	mPitchHorizonPID.Reset();
	mLastRPY = Vector3f();
	mCommandDerivative = Vector3f();
	mFilteredCommandDerivative = Vector3f();
	mDMinActivity = Vector3f();
	mRPY.x = 0.0f;
	mRPY.y = 0.0f;
	mRPY.z = 0.0f;
	mThrust = 0.0f;
}


void Stabilizer::setRoll( float value, float dt )
{
	// Feed-forward : derivative of the setpoint, computed at command rate (dt = command interval).
	// dt <= 0 marks a discontinuous/raw set : no anticipation.
	// Commands queued behind a stalled command thread are handled back to back : dt is floored.
	mCommandDerivative.x = ( dt > 0.0f ) ? ( value - mLastRPY.x ) / std::max( dt, MIN_COMMAND_INTERVAL ) : 0.0f;
	mLastRPY.x = value;
	mRPY.x = value;
}


void Stabilizer::setPitch( float value, float dt )
{
	mCommandDerivative.y = ( dt > 0.0f ) ? ( value - mLastRPY.y ) / std::max( dt, MIN_COMMAND_INTERVAL ) : 0.0f;
	mLastRPY.y = value;
	mRPY.y = value;
}


void Stabilizer::setYaw( float value, float dt )
{
	mCommandDerivative.z = ( dt > 0.0f ) ? ( value - mLastRPY.z ) / std::max( dt, MIN_COMMAND_INTERVAL ) : 0.0f;
	mLastRPY.z = value;
	mRPY.z = value;
}


void Stabilizer::setThrust( float value )
{
	mPreviousThrust = mThrust;
	mThrust = value;
}


void Stabilizer::Update( IMU* imu, float dt )
{
	Vector3f rate_control = Vector3f();

	if ( mExcitationRequested.exchange( false ) ) {
		if ( mExcitationRequest.axis == 0 ) {
			mExcitation.Stop();
		} else {
			mExcitation.Start( mExcitationRequest );
		}
	}

	if ( mLockState >= 1 ) {
		mExcitation.Abort( RateExcitation::StoppedByFlight );
		mLockState = 2;
		return;
	}

	Vector3f rates = imu->rate();

	if ( mDerivativeFilter ) {
		mFilteredRPYDerivative = mDerivativeFilter->filter( rates, mFixedDt > 0.0f ? mFixedDt : dt );
	} else {
		mFilteredRPYDerivative = rates;
	}

	if ( not mArmed or mRunawayTakeoffTriggered ) {
		mExcitation.Abort( RateExcitation::StoppedByFlight );
		return;
	}

	if ( mRunawayTakeoff.grounded( mThrust ) ) {
		mExcitation.Abort( RateExcitation::StoppedByFlight );
		mFrame->Stabilize( Vector3f( 0.0f, 0.0f, 0.0f ), mThrust, dt );
		return;
	}

	Vector3f rollPIDMultiplier = Vector3f( 1.0f, 1.0f, 1.0f );
	Vector3f pitchPIDMultiplier = Vector3f( 1.0f, 1.0f, 1.0f );
	Vector3f yawPIDMultiplier = Vector3f( 1.0f, 1.0f, 1.0f );

	// Throttle PID Attenuation (TPA) : reduce PID gains when throttle is high
	// y=min( 1, 1 − ( (x−t) / (1−t) ) * m )
	// See https://www.desmos.com/calculator/wi8qeuzct6
	if ( mTPAThreshold > 0.0f and mTPAThreshold < 1.0f ) {
		float tpa = ( ( mThrust - mTPAThreshold ) / ( 1.0f - mTPAThreshold ) ) * mTPAMultiplier;
		Vector3f tpaPID = Vector3f(
			1.0f - 0.25f * std::clamp( tpa, 0.0f, 1.0f ),
			1.0f - 0.25f * std::clamp( tpa, 0.0f, 1.0f ),
			1.0f - std::clamp( tpa, 0.0f, 1.0f )
		);
		rollPIDMultiplier = rollPIDMultiplier * tpaPID;
		pitchPIDMultiplier = pitchPIDMultiplier * tpaPID;
		yawPIDMultiplier = yawPIDMultiplier * tpaPID;
	}

	// Anti-gravity
	if ( mAntiGravityThreshold > 0.0f ) {
		float delta = std::abs( mThrust - mPreviousThrust ) / dt;
		mAntigravityThrustAccum = std::min( 1.0f, mAntigravityThrustAccum * ( 1.0f - dt * mAntiGravityDecay ) + delta * dt );
		float ag = 1.0f + (mAntiGravityGain - 1.0f) * std::max(0.0f, std::min( 1.0f, ( mAntigravityThrustAccum - mAntiGravityThreshold ) / (1.0f - mAntiGravityThreshold) ) );
		rollPIDMultiplier.y *= ag;
		pitchPIDMultiplier.y *= ag;
		yawPIDMultiplier.y *= ag;
		if ( ag > 1.0f ) {
			gTrace() << "AG: " << ag << " | " << mAntigravityThrustAccum << " | " << delta;
		}
	}

	switch ( mMode ) {
		case ReturnToHome :
		case Follow :
		case Stabilize : {
			Vector3f drone_state = imu->RPY();
			Vector3f control_angles = mRPY;
			control_angles.x = mHorizonMultiplier.x * min( max( control_angles.x, -1.0f ), 1.0f ) + mHorizonOffset.x;
			control_angles.y = mHorizonMultiplier.y * min( max( control_angles.y, -1.0f ), 1.0f ) + mHorizonOffset.y;
			// TODO : when user-input is 0, set control_angles by using imu->velocity().xy to compensate position drifting, if enabled
			mRollHorizonPID.Process( control_angles.x, drone_state.x, dt );
			mPitchHorizonPID.Process( control_angles.y, drone_state.y, dt );
			rate_control.x = mRollHorizonPID.state();
			rate_control.y = mPitchHorizonPID.state();
			rate_control.x = max( -mHorizonMaxRate.x, min( mHorizonMaxRate.x, rate_control.x ) );
			rate_control.y = max( -mHorizonMaxRate.y, min( mHorizonMaxRate.y, rate_control.y ) );
			rate_control.z = mRPY.z * mRateFactor; // TEST : Bypass heading for now
			break;
		}
		case Rate :
		default : {
			rate_control = mRPY * mRateFactor;
			break;
		}
	}

	Vector3f setpoint = rate_control;
	float excitation = 0.0f;
	if ( mMode != Rate or mThrust <= 0.15f ) {
		mExcitation.Abort( RateExcitation::StoppedByFlight );
	}
	uint8_t excitationAxis = mExcitation.axis();
	if ( excitationAxis != 0 ) {
		excitation = mExcitation.Update( setpoint[excitationAxis - 1], dt );
		rate_control[excitationAxis - 1] += excitation;
	}

	float satHigh = mFrame->motors()->at(0)->speed();
	float satLow = mFrame->motors()->at(0)->speed();
	for ( const auto& motor : *mFrame->motors() ) {
		satHigh = std::max( satHigh, motor->speed() );
		satLow = std::min( satLow, motor->speed() );
	}

	// Anti-windup with progressive transition
	// No effect below 85%, linear transition from 85% to 100%
	float motorSaturation = std::clamp( std::max( satHigh, 1.0f - satLow ), 0.0f, 1.0f );
	float antiWindupValue = 1.0f;
	if ( motorSaturation > mAntiWindupThreshold ) {
		float saturationFactor = ( motorSaturation - mAntiWindupThreshold ) / ( 1.0f - mAntiWindupThreshold );
		antiWindupValue = 1.0f - saturationFactor;  // Linear from 1.0 at mAntiWindupThreshold (default 85%) to 0.0 at 100%
	}
	float deltaR = rate_control.x - rates.x;
	float deltaP = rate_control.y - rates.y;
	float deltaY = rate_control.z - rates.z;
	float deltaRi = deltaR * lerp( 1.0f, antiWindupValue, mAntiWindupFactor );
	float deltaPi = deltaP * lerp( 1.0f, antiWindupValue, mAntiWindupFactor );
	float deltaYi = deltaY * lerp( 1.0f, antiWindupValue, mAntiWindupFactor );
	// float deltaRd = rate_control.x - mFilteredRPYDerivative.x;
	// float deltaPd = rate_control.y - mFilteredRPYDerivative.y;
	// float deltaYd = rate_control.z - mFilteredRPYDerivative.z;
	float inputRd = mFilteredRPYDerivative.x;
	float inputPd = mFilteredRPYDerivative.y;
	float inputYd = mFilteredRPYDerivative.z;
	// D-min : raise D toward d_max on pilot input (setpoint motion), keep it low otherwise.
	// Driven by the setpoint derivative (clean) -> no parametric pumping. Fast attack, slow release.
	// Applied only on the D multiplier (.z), through the same gains mechanism as TPA/anti-gravity.
	if ( mDMinRatio < 1.0f and mDMinGain > 0.0f ) {
		float releaseRC = 1.0f / ( 2.0f * float(M_PI) * mDMinReleaseHz );
		float releaseCoeff = dt / ( releaseRC + dt );
		for ( int i = 0; i < 3; i++ ) {
			float target = std::clamp( std::abs( mCommandDerivative[i] ) * mDMinGain, 0.0f, 1.0f );
			if ( target > mDMinActivity[i] ) {
				mDMinActivity[i] = target; // instant attack
			} else {
				mDMinActivity[i] += ( target - mDMinActivity[i] ) * releaseCoeff; // slow release
			}
		}
		rollPIDMultiplier.z *= mDMinRatio + ( 1.0f - mDMinRatio ) * mDMinActivity.x;
		pitchPIDMultiplier.z *= mDMinRatio + ( 1.0f - mDMinRatio ) * mDMinActivity.y;
		yawPIDMultiplier.z *= mDMinRatio + ( 1.0f - mDMinRatio ) * mDMinActivity.z;
	}

	mRateRollPID.Process( deltaR, deltaRi, inputRd, dt, rollPIDMultiplier * mRateScale );
	mRatePitchPID.Process( deltaP, deltaPi, inputPd, dt, pitchPIDMultiplier * mRateScale );
	mRateYawPID.Process( deltaY, deltaYi, inputYd, dt, yawPIDMultiplier * mRateScale );

	float thrust = mThrust;
/*
	if ( mAltitudeHold ) {
		thrust = thrust * 2.0f - 1.0f;
		if ( abs( thrust ) < 0.1f ) {
			thrust = 0.0f;
		} else if ( thrust > 0.0f ) {
			thrust = ( thrust - 0.1f ) * ( 1.0f / 0.9f );
		} else if ( thrust < 0.0f ) {
			thrust = ( thrust + 0.1f ) * ( 1.0f / 0.9f );
		}
		thrust *= 0.01f; // Reduce to 1m/s
		mAltitudeControl += thrust;
		mAltitudePID.Process( mAltitudeControl, imu->altitude(), dt );
		thrust = mAltitudePID.state();
	}
*/
	// Feed-forward : gain * derivative of the actual rate setpoint (command * rate_speed),
	// computed at command rate in setRoll/Pitch/Yaw. No differentiation here, so no loop-rate spikes.
	// mRateScale applies the same "per 1000" unit convention as the rate PID gains.
	// Optional PT1 on the setpoint derivative to smooth its RC-rate staircase (costs a little lag).
	if ( mFeedForwardCutoff > 0.0f ) {
		float RC = 1.0f / ( 2.0f * float(M_PI) * mFeedForwardCutoff );
		float coeff = dt / ( RC + dt );
		mFilteredCommandDerivative += ( mCommandDerivative - mFilteredCommandDerivative ) * coeff;
	} else {
		mFilteredCommandDerivative = mCommandDerivative;
	}
	Vector3f rateFF = mFeedForwardGain * mFilteredCommandDerivative * mRateFactor * mRateScale;
	Vector3f ratePID = Vector3f( mRateRollPID.state(), mRatePitchPID.state(), mRateYawPID.state() ) + rateFF;
	Vector3f rateIntegral( mRateRollPID.integral(), mRatePitchPID.integral(), mRateYawPID.integral() );

	static const std::string keys[5] = { "Stabilizer:ratePID", "Stabilizer:rateIntegral", "Stabilizer:extras", "Stabilizer:rateFF", "Stabilizer:excitation" };
	const Vector4f values[5] = { ratePID, rateIntegral, Vector3f( mAntigravityThrustAccum, motorSaturation, antiWindupValue ), rateFF, Vector4f( (float)excitationAxis, excitation, (float)mExcitation.state(), 0.0f ) };
	Main::instance()->blackbox()->Enqueue( keys, values, excitationAxis != 0 ? 5 : 4 );

	mMetrics->Push( { Board::GetTicks(), dt, Vector3f( deltaR, deltaP, deltaY ), imu->gyroscope(), rateIntegral, motorSaturation, thrust, setpoint, excitationAxis, excitation } );

	bool runaway = mRunawayTakeoff.Update( ratePID, imu->gyroscope(), rate_control, thrust, dt );
	if ( mRunawayTakeoff.airborne() and not mFrame->airMode() ) {
		mFrame->EngageAirMode();
		Main::instance()->blackbox()->Enqueue( "Stabilizer:air_mode", "true" );
	}
	if ( mRunawayTakeoffEnabled and runaway ) {
		gError() << "Runaway takeoff detected, disarming";
		mRunawayTakeoffTriggered = true;
		mArmed = false;
		mFrame->Disarm();
		Main::instance()->blackbox()->Enqueue( "Stabilizer:runaway_takeoff", "true" );
		Main::instance()->blackbox()->RequestSync();
		return;
	}

	if ( mFrame->Stabilize( ratePID, thrust, dt ) == false ) {
		gDebug() << "stab error";
		Reset( imu->RPY().z );
	}
}

void Stabilizer::MotorTest(uint32_t id) {
	mLockState = 1;
	while ( mLockState != 2 ) {
		usleep( 1000 * 10 );
	}

	mFrame->MotorTest(id);

	mLockState = 0;
}

void Stabilizer::CalibrateESCs()
{
	if ( mMain->imu()->state() != IMU::Off ) {
		mLockState = 1;
		while ( mLockState != 2 ) {
			usleep( 1000 * 10 );
		}
	}

	mFrame->CalibrateESCs();

	mLockState = 0;
}
