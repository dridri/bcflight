#include <cmath>
#include <algorithm>
#include "StepResponse.h"

static constexpr float SMOOTH_HZ = 100.0f;
static constexpr float REST_PULSES = 3.0f;
static constexpr float MIN_SPAN = 0.25f;
static constexpr float MAX_SETPOINT_MOTION = 0.25f;


StepResponse::StepResponse()
{
	Reset();
}


void StepResponse::Reset()
{
	mResponse = 0.0f;
	mLevel = 0.0f;
	mLevelTime = 0.0f;
	mPulse = 0.0f;
	mEdgeActive = false;
	mCycleActive = false;
	mTotal = Result();
}


void StepResponse::Process( float excitation, float error, float setpoint, float dt )
{
	float previous = mResponse;
	float rc = 1.0f / ( 2.0f * float(M_PI) * SMOOTH_HZ );
	mResponse += ( ( excitation - error ) - mResponse ) * dt / ( rc + dt );

	if ( excitation != mLevel ) {
		CloseEdge();
		if ( mLevel == 0.0f ) {
			CloseCycle();
			mCycleActive = true;
			mAmplitude = std::abs( excitation );
			mCycleTime = 0.0f;
			mCycleSum = 0.0f;
			mResidualTime = 0.0f;
			mResidualSum = 0.0f;
			mSetpointMin = setpoint;
			mSetpointMax = setpoint;
			mEdges = 0;
			mRiseSum = 0.0f;
			mOvershootSum = 0.0f;
		}
		if ( excitation == 0.0f ) {
			mPulse = mLevelTime;
		}
		mEdgeStart = previous;
		mEdgeSpan = excitation - previous;
		mEdgeActive = mCycleActive and std::abs( mEdgeSpan ) >= MIN_SPAN * mAmplitude;
		mEdgeTime = 0.0f;
		mEdgeCrossed = false;
		mEdgeRise = 0.0f;
		mEdgePeak = 0.0f;
		mLevel = excitation;
		mLevelTime = 0.0f;
	}

	if ( not mCycleActive ) {
		return;
	}

	if ( mEdgeActive ) {
		float progress = ( mResponse - mEdgeStart ) / mEdgeSpan;
		if ( not mEdgeCrossed and progress >= 0.5f ) {
			mEdgeCrossed = true;
			mEdgeRise = mEdgeTime;
		}
		mEdgePeak = std::max( mEdgePeak, progress );
		mEdgeTime += dt;
	}

	mCycleSum += error * error * dt;
	mCycleTime += dt;
	mSetpointMin = std::min( mSetpointMin, setpoint );
	mSetpointMax = std::max( mSetpointMax, setpoint );
	if ( mLevel == 0.0f and mLevelTime >= mPulse ) {
		mResidualSum += error * error * dt;
		mResidualTime += dt;
	}

	mLevelTime += dt;
	if ( mLevel == 0.0f and mLevelTime >= REST_PULSES * mPulse ) {
		CloseEdge();
		CloseCycle();
	}
}


void StepResponse::CloseEdge()
{
	if ( mEdgeActive ) {
		mRiseSum += mEdgeCrossed ? mEdgeRise : mEdgeTime;
		mOvershootSum += mEdgePeak - 1.0f;
		mEdges++;
	}
	mEdgeActive = false;
}


void StepResponse::CloseCycle()
{
	if ( not mCycleActive ) {
		return;
	}
	mCycleActive = false;

	if ( mEdges == 0 or mCycleTime <= 0.0f or mSetpointMax - mSetpointMin > MAX_SETPOINT_MOTION * mAmplitude ) {
		mTotal.rejected++;
		return;
	}

	mTotal.cycles++;
	mTotal.amplitude += mAmplitude;
	mTotal.rise += mRiseSum / (float)mEdges;
	mTotal.overshoot += mOvershootSum / (float)mEdges;
	mTotal.error += std::sqrt( mCycleSum / mCycleTime ) / mAmplitude;
	if ( mResidualTime > 0.0f ) {
		mTotal.residual += std::sqrt( mResidualSum / mResidualTime ) / mAmplitude;
	}
}


StepResponse::Result StepResponse::Collect()
{
	Result r = mTotal;
	mTotal = Result();
	if ( r.cycles > 0 ) {
		float scale = 1.0f / (float)r.cycles;
		r.amplitude *= scale;
		r.rise *= scale;
		r.overshoot *= scale;
		r.error *= scale;
		r.residual *= scale;
	}
	return r;
}
