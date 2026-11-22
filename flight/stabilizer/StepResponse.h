#pragma once

#include <stdint.h>

class StepResponse
{
public:
	typedef struct {
		uint32_t cycles;
		uint32_t rejected;
		float amplitude;
		float rise;
		float overshoot;
		float error;
		float residual;
	} Result;

	StepResponse();

	void Reset();
	void Process( float excitation, float error, float setpoint, float dt );
	Result Collect();

protected:
	void CloseEdge();
	void CloseCycle();

	float mResponse;
	float mLevel;
	float mLevelTime;
	float mPulse;

	bool mEdgeActive;
	float mEdgeStart;
	float mEdgeSpan;
	float mEdgeTime;
	bool mEdgeCrossed;
	float mEdgeRise;
	float mEdgePeak;

	bool mCycleActive;
	float mAmplitude;
	float mCycleTime;
	float mCycleSum;
	float mResidualTime;
	float mResidualSum;
	float mSetpointMin;
	float mSetpointMax;
	uint32_t mEdges;
	float mRiseSum;
	float mOvershootSum;

	Result mTotal;
};
