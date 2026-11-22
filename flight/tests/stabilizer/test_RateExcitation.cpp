#include <cmath>
#include <catch2/catch_all.hpp>
#include <stabilizer/RateExcitation.h>
#include <stabilizer/StepResponse.h>

static const float DT = 0.00025f;


static RateExcitation::Params Doublet( uint8_t axis, uint8_t cycles, float amplitude, float pulse, float period, float stickLimit = 0.0f )
{
	RateExcitation::Params p;
	p.axis = axis;
	p.cycles = cycles;
	p.amplitude = amplitude;
	p.pulse = pulse;
	p.period = period;
	p.stickLimit = stickLimit;
	return p;
}


TEST_CASE("RateExcitation plays doublets in deg/s that bring the angle back", "[RateExcitation]") {
	RateExcitation excitation;
	excitation.Start( Doublet( 3, 4, 30.0f, 0.3f, 1.0f ) );
	REQUIRE( excitation.state() == RateExcitation::Running );
	REQUIRE( excitation.axis() == 3 );

	float angle = 0.0f;
	float maxAngle = 0.0f;
	float maxRate = 0.0f;
	float firstRate = 0.0f;
	float secondCycleRate = 0.0f;
	for ( int i = 0; i < 5 * 4000; i++ ) {
		float rate = excitation.Update( 0.0f, DT );
		if ( i == 10 ) {
			firstRate = rate;
		}
		if ( i == 4000 + 10 ) {
			secondCycleRate = rate;
		}
		angle += rate * DT;
		maxAngle = std::max( maxAngle, std::abs( angle ) );
		maxRate = std::max( maxRate, std::abs( rate ) );
	}

	REQUIRE( firstRate == 30.0f );
	REQUIRE( secondCycleRate == -30.0f );
	REQUIRE( maxRate == 30.0f );
	REQUIRE( maxAngle == Catch::Approx( 9.0f ).margin( 0.05f ) );
	REQUIRE( angle == Catch::Approx( 0.0f ).margin( 0.05f ) );
	REQUIRE( excitation.state() == RateExcitation::Done );
	REQUIRE( excitation.Update( 0.0f, DT ) == 0.0f );
}


TEST_CASE("RateExcitation bounds amplitude, angle, timing and cycles", "[RateExcitation]") {
	RateExcitation::Params p = RateExcitation::Limit( Doublet( 3, 200, 500.0f, 0.1f, 0.0f ) );
	REQUIRE( p.amplitude == 60.0f );
	REQUIRE( p.cycles == 30 );
	REQUIRE( p.period == Catch::Approx( 0.3f ) );
	REQUIRE( p.stickLimit == 60.0f );

	p = RateExcitation::Limit( Doublet( 1, 5, -60.0f, 5.0f, 10.0f ) );
	REQUIRE( p.pulse == 0.5f );
	REQUIRE( p.amplitude == Catch::Approx( 20.0f ) );
	REQUIRE( p.period == 2.0f );

	REQUIRE( RateExcitation::Limit( Doublet( 4, 5, 30.0f, 0.3f, 1.0f ) ).axis == 0 );
	REQUIRE( RateExcitation::Limit( Doublet( 3, 5, NAN, 0.3f, 1.0f ) ).axis == 0 );
	REQUIRE( RateExcitation::Limit( Doublet( 3, 5, 0.0f, 0.3f, 1.0f ) ).axis == 0 );

	RateExcitation excitation;
	excitation.Start( Doublet( 4, 5, 30.0f, 0.3f, 1.0f ) );
	REQUIRE( excitation.state() == RateExcitation::Off );
	REQUIRE( excitation.Update( 0.0f, DT ) == 0.0f );
}


TEST_CASE("RateExcitation stops as soon as the pilot commands more than the limit", "[RateExcitation]") {
	RateExcitation excitation;
	excitation.Start( Doublet( 3, 10, 30.0f, 0.3f, 1.0f ) );
	for ( int i = 0; i < 400; i++ ) {
		REQUIRE( excitation.Update( 25.0f, DT ) == 30.0f );
	}
	REQUIRE( excitation.Update( -31.0f, DT ) == 0.0f );
	REQUIRE( excitation.state() == RateExcitation::StoppedByStick );
	REQUIRE( excitation.Update( 0.0f, DT ) == 0.0f );
	REQUIRE( excitation.axis() == 3 );
}


TEST_CASE("RateExcitation abort only acts while running, stop clears the axis", "[RateExcitation]") {
	RateExcitation excitation;
	excitation.Abort( RateExcitation::StoppedByFlight );
	REQUIRE( excitation.state() == RateExcitation::Off );
	excitation.Start( Doublet( 2, 10, 20.0f, 0.1f, 0.5f ) );
	excitation.Abort( RateExcitation::StoppedByFlight );
	REQUIRE( excitation.state() == RateExcitation::StoppedByFlight );
	REQUIRE( excitation.Update( 0.0f, DT ) == 0.0f );
	excitation.Stop();
	REQUIRE( excitation.axis() == 0 );
}


static StepResponse::Result RunFirstOrder( float tau, float setpointStep )
{
	RateExcitation excitation;
	StepResponse response;
	excitation.Start( Doublet( 1, 4, 20.0f, 0.1f, 0.5f, 100.0f ) );
	float rate = 0.0f;
	for ( int i = 0; i < 3 * 4000; i++ ) {
		float setpoint = ( i > 2200 and i < 3000 ) ? setpointStep : 0.0f;
		float u = excitation.Update( setpoint, DT );
		float error = setpoint + u - rate;
		response.Process( u, error, setpoint, DT );
		rate += error * DT / tau;
	}
	return response.Collect();
}


TEST_CASE("StepResponse measures the rise time of a first order axis", "[StepResponse]") {
	StepResponse::Result r = RunFirstOrder( 0.03f, 0.0f );
	REQUIRE( r.cycles == 4 );
	REQUIRE( r.rejected == 0 );
	REQUIRE( r.amplitude == Catch::Approx( 20.0f ) );
	REQUIRE( r.rise == Catch::Approx( 0.03f * std::log( 2.0f ) + 0.0016f ).margin( 0.0015f ) );
	REQUIRE( r.overshoot < 0.01f );
	REQUIRE( r.overshoot > -0.06f );
	REQUIRE( r.error > 0.2f );
	REQUIRE( r.error < 0.6f );
	REQUIRE( r.residual < 0.02f );

	StepResponse::Result slow = RunFirstOrder( 0.06f, 0.0f );
	REQUIRE( slow.rise > r.rise * 1.6f );
	REQUIRE( slow.error > r.error * 1.2f );
}


TEST_CASE("StepResponse rejects the cycles where the pilot setpoint moved", "[StepResponse]") {
	StepResponse::Result r = RunFirstOrder( 0.03f, 10.0f );
	REQUIRE( r.cycles == 3 );
	REQUIRE( r.rejected == 1 );
}


static StepResponse::Result RunSecondOrder( float zeta )
{
	RateExcitation excitation;
	StepResponse response;
	excitation.Start( Doublet( 3, 4, 30.0f, 0.3f, 1.0f ) );
	float omega = 2.0f * float(M_PI) * 8.0f;
	float rate = 0.0f;
	float slope = 0.0f;
	for ( int i = 0; i < 6 * 4000; i++ ) {
		float u = excitation.Update( 0.0f, DT );
		float error = u - rate;
		response.Process( u, error, 0.0f, DT );
		slope += ( omega * omega * error - 2.0f * zeta * omega * slope ) * DT;
		rate += slope * DT;
	}
	return response.Collect();
}


TEST_CASE("StepResponse sees the overshoot and ringing of an underdamped axis", "[StepResponse]") {
	StepResponse::Result damped = RunSecondOrder( 0.3f );
	REQUIRE( damped.cycles == 4 );
	REQUIRE( damped.overshoot > 0.25f );
	REQUIRE( damped.overshoot < 0.5f );
	REQUIRE( damped.residual < 0.02f );

	StepResponse::Result ringing = RunSecondOrder( 0.05f );
	REQUIRE( ringing.cycles == 4 );
	REQUIRE( ringing.overshoot > damped.overshoot * 1.5f );
	REQUIRE( ringing.residual > 0.1f );
}
