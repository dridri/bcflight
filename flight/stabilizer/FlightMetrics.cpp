#include <cmath>
#include <Main.h>
#include <BlackBox.h>
#include "FlightMetrics.h"

static constexpr float Q = 0.7071f;

FlightMetrics::FlightMetrics( float window )
	: Thread( "metrics" )
	, mWrite( 0 )
	, mRead( 0 )
	, mDropped( 0 )
	, mWindow( window )
	, mLastTick( 0 )
	, mSettle( 0.0f )
	, mLow( Q, 3.0f, BiquadFilter<Vector3f>::LPF )
	, mMidHigh( Q, 3.0f, BiquadFilter<Vector3f>::HPF )
	, mMidLow( Q, 10.0f, BiquadFilter<Vector3f>::LPF )
	, mHighHigh( Q, 10.0f, BiquadFilter<Vector3f>::HPF )
	, mHighLow( Q, 100.0f, BiquadFilter<Vector3f>::LPF )
	, mVibration( Q, 100.0f, BiquadFilter<Vector3f>::HPF )
	, mResponseAxis( 0 )
	, mCount( 0 )
	, mDuration( 0.0f )
	, mSaturatedCount( 0 )
	, mSumThrust( 0.0f )
	, mSummary( Summary() )
	, mSequence( 0 )
{
	setFrequency( 50 );
	Start();
}


FlightMetrics::~FlightMetrics()
{
	Stop();
	Join();
}


void FlightMetrics::Push( const Sample& sample )
{
	uint32_t w = mWrite.load( std::memory_order_relaxed );
	uint32_t next = ( w + 1 ) % QueueSize;
	if ( next == mRead.load( std::memory_order_acquire ) ) {
		mDropped.fetch_add( 1, std::memory_order_relaxed );
		return;
	}
	mQueue[w] = sample;
	mWrite.store( next, std::memory_order_release );
}


bool FlightMetrics::latest( Summary* summary, uint32_t* sequence )
{
	std::lock_guard<std::mutex> lock( mSummaryMutex );
	if ( mSequence == *sequence ) {
		return false;
	}
	*summary = mSummary;
	*sequence = mSequence;
	return true;
}


bool FlightMetrics::run()
{
	uint32_t r = mRead.load( std::memory_order_relaxed );
	uint32_t w = mWrite.load( std::memory_order_acquire );
	while ( r != w ) {
		Process( mQueue[r] );
		r = ( r + 1 ) % QueueSize;
	}
	mRead.store( r, std::memory_order_release );
	return true;
}


void FlightMetrics::ResetFilters()
{
	mLow.reset();
	mMidHigh.reset();
	mMidLow.reset();
	mHighHigh.reset();
	mHighLow.reset();
	mVibration.reset();
	mResponse.Reset();
}


void FlightMetrics::Process( const Sample& s )
{
	if ( mLastTick == 0 or s.tick - mLastTick > 20000 ) {
		ResetFilters();
		mSettle = 0.3f;
	}
	mLastTick = s.tick;

	Vector3f low = mLow.filter( s.error, s.dt );
	Vector3f mid = mMidLow.filter( mMidHigh.filter( s.error, s.dt ), s.dt );
	Vector3f high = mHighLow.filter( mHighHigh.filter( s.error, s.dt ), s.dt );
	Vector3f vibration = mVibration.filter( s.gyroscope, s.dt );

	if ( mSettle > 0.0f ) {
		mSettle -= s.dt;
		return;
	}

	if ( s.excitationAxis != mResponseAxis ) {
		mResponse.Reset();
		mResponseAxis = s.excitationAxis;
	}
	if ( mResponseAxis >= 1 and mResponseAxis <= 3 ) {
		mResponse.Process( s.excitation, s.error[mResponseAxis - 1], s.setpoint[mResponseAxis - 1], s.dt );
	}

	mCount++;
	mDuration += s.dt;
	mSumLow += low * low;
	mSumMid += mid * mid;
	mSumHigh += high * high;
	mSumVibration += vibration * vibration;
	mSumIntegral += s.integral;
	mSaturatedCount += ( s.saturation >= 0.99f );
	mSumThrust += s.thrust;

	if ( mDuration >= mWindow ) {
		Publish();
	}
}


void FlightMetrics::Publish()
{
	auto rms = [this]( const Vector3f& sum ) {
		return Vector3f( std::sqrt( sum.x / mCount ), std::sqrt( sum.y / mCount ), std::sqrt( sum.z / mCount ) );
	};

	Summary s;
	s.samples = mCount;
	s.dropped = mDropped.exchange( 0, std::memory_order_relaxed );
	s.duration = mDuration;
	s.errorLow = rms( mSumLow );
	s.errorMid = rms( mSumMid );
	s.errorHigh = rms( mSumHigh );
	s.vibration = rms( mSumVibration );
	s.integral = mSumIntegral / (float)mCount;
	s.saturated = (float)mSaturatedCount / (float)mCount;
	s.thrust = mSumThrust / (float)mCount;
	s.responseAxis = mResponseAxis;
	s.response = mResponse.Collect();

	mSummaryMutex.lock();
	mSummary = s;
	mSequence++;
	mSummaryMutex.unlock();

	const StepResponse::Result& r = s.response;
	bool response = r.cycles + r.rejected > 0;
	static const std::string keys[8] = { "Metrics:errorLow", "Metrics:errorMid", "Metrics:errorHigh", "Metrics:vibration", "Metrics:integral", "Metrics:extras", "Metrics:response", "Metrics:responseInfo" };
	const Vector4f values[8] = {
		s.errorLow, s.errorMid, s.errorHigh, s.vibration, s.integral, Vector4f( s.saturated, s.thrust, (float)s.samples, (float)s.dropped ),
		Vector4f( r.rise, r.overshoot, r.error, r.residual ), Vector4f( (float)s.responseAxis, (float)r.cycles, (float)r.rejected, r.amplitude )
	};
	if ( Main::instance()->blackbox() ) {
		Main::instance()->blackbox()->Enqueue( keys, values, response ? 8 : 6 );
	}

	mCount = 0;
	mDuration = 0.0f;
	mSumLow = Vector3f();
	mSumMid = Vector3f();
	mSumHigh = Vector3f();
	mSumVibration = Vector3f();
	mSumIntegral = Vector3f();
	mSaturatedCount = 0;
	mSumThrust = 0.0f;
}
