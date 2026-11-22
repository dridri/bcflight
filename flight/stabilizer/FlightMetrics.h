#pragma once

#include <atomic>
#include <mutex>
#include <Thread.h>
#include "Vector.h"
#include "BiquadFilter.h"
#include "StepResponse.h"

class FlightMetrics : public Thread
{
public:
	typedef struct {
		uint64_t tick;
		float dt;
		Vector3f error;
		Vector3f gyroscope;
		Vector3f integral;
		float saturation;
		float thrust;
		Vector3f setpoint;
		uint8_t excitationAxis;
		float excitation;
	} Sample;

	typedef struct {
		uint32_t samples;
		uint32_t dropped;
		float duration;
		Vector3f errorLow;
		Vector3f errorMid;
		Vector3f errorHigh;
		Vector3f vibration;
		Vector3f integral;
		float saturated;
		float thrust;
		uint8_t responseAxis;
		StepResponse::Result response;
	} Summary;

	FlightMetrics( float window = 1.0f );
	~FlightMetrics();

	void Push( const Sample& sample );
	bool latest( Summary* summary, uint32_t* sequence );

protected:
	virtual bool run();

private:
	static constexpr uint32_t QueueSize = 4096;

	void Process( const Sample& s );
	void ResetFilters();
	void Publish();

	Sample mQueue[QueueSize];
	std::atomic<uint32_t> mWrite;
	std::atomic<uint32_t> mRead;
	std::atomic<uint32_t> mDropped;

	float mWindow;
	uint64_t mLastTick;
	float mSettle;

	BiquadFilter<Vector3f> mLow;
	BiquadFilter<Vector3f> mMidHigh;
	BiquadFilter<Vector3f> mMidLow;
	BiquadFilter<Vector3f> mHighHigh;
	BiquadFilter<Vector3f> mHighLow;
	BiquadFilter<Vector3f> mVibration;
	StepResponse mResponse;
	uint8_t mResponseAxis;

	uint32_t mCount;
	float mDuration;
	Vector3f mSumLow;
	Vector3f mSumMid;
	Vector3f mSumHigh;
	Vector3f mSumVibration;
	Vector3f mSumIntegral;
	uint32_t mSaturatedCount;
	float mSumThrust;

	std::mutex mSummaryMutex;
	Summary mSummary;
	uint32_t mSequence;
};
