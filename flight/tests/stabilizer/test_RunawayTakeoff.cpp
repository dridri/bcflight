#include <catch2/catch_all.hpp>
#include <stabilizer/RunawayTakeoff.h>

static const float DT = 0.00025f;


static float RunUntilTrip( RunawayTakeoff& guard, const Vector3f& pid, const Vector3f& gyro, const Vector3f& setpoint, float thrust, float duration )
{
	for ( float t = 0.0f; t < duration; t += DT ) {
		if ( guard.Update( pid, gyro, setpoint, thrust, DT ) ) {
			return t;
		}
	}
	return -1.0f;
}


TEST_CASE("RunawayTakeoff trips after 75 ms of saturated PID while rotating", "[RunawayTakeoff]") {
	RunawayTakeoff guard;
	float t = RunUntilTrip( guard, Vector3f( 0.0f, -0.8f, 0.0f ), Vector3f( 0.0f, 200.0f, 0.0f ), Vector3f(), 0.15f, 1.0f );
	REQUIRE( t == Catch::Approx( 0.075f ).margin( 0.001f ) );
}


TEST_CASE("RunawayTakeoff ignores saturated PID without rotation", "[RunawayTakeoff]") {
	RunawayTakeoff guard;
	REQUIRE( RunUntilTrip( guard, Vector3f( 0.8f, 0.8f, 0.8f ), Vector3f( 10.0f, 10.0f, 40.0f ), Vector3f(), 0.15f, 1.0f ) < 0.0f );
}


TEST_CASE("RunawayTakeoff restarts its delay when the condition drops", "[RunawayTakeoff]") {
	RunawayTakeoff guard;
	REQUIRE( RunUntilTrip( guard, Vector3f( 0.8f, 0.0f, 0.0f ), Vector3f( 100.0f, 0.0f, 0.0f ), Vector3f(), 0.15f, 0.07f ) < 0.0f );
	guard.Update( Vector3f( 0.3f, 0.0f, 0.0f ), Vector3f( 100.0f, 0.0f, 0.0f ), Vector3f(), 0.15f, DT );
	float t = RunUntilTrip( guard, Vector3f( 0.8f, 0.0f, 0.0f ), Vector3f( 100.0f, 0.0f, 0.0f ), Vector3f(), 0.15f, 1.0f );
	REQUIRE( t == Catch::Approx( 0.075f ).margin( 0.001f ) );
}


TEST_CASE("RunawayTakeoff turns off after 500 ms of stable flight", "[RunawayTakeoff]") {
	RunawayTakeoff guard;
	REQUIRE( RunUntilTrip( guard, Vector3f( 0.02f, 0.02f, 0.0f ), Vector3f( 5.0f, 5.0f, 5.0f ), Vector3f( 50.0f, 0.0f, 0.0f ), 0.22f, 0.3f ) < 0.0f );
	REQUIRE( guard.active() );
	RunUntilTrip( guard, Vector3f( 0.02f, 0.02f, 0.0f ), Vector3f( 5.0f, 5.0f, 5.0f ), Vector3f(), 0.22f, 0.5f );
	REQUIRE( guard.active() );
	RunUntilTrip( guard, Vector3f( 0.02f, 0.02f, 0.0f ), Vector3f( 5.0f, 5.0f, 5.0f ), Vector3f( 50.0f, 0.0f, 0.0f ), 0.22f, 0.25f );
	REQUIRE( not guard.active() );
	REQUIRE( RunUntilTrip( guard, Vector3f( 0.8f, 0.0f, 0.0f ), Vector3f( 300.0f, 0.0f, 0.0f ), Vector3f(), 0.5f, 1.0f ) < 0.0f );
	guard.Reset();
	REQUIRE( guard.active() );
}


TEST_CASE("RunawayTakeoff sees a hover without stick input as airborne", "[RunawayTakeoff]") {
	RunawayTakeoff guard;
	REQUIRE( guard.grounded( 0.13f ) );
	REQUIRE( not guard.grounded( 0.16f ) );
	RunUntilTrip( guard, Vector3f( 0.02f, 0.02f, 0.0f ), Vector3f( 5.0f, 5.0f, 5.0f ), Vector3f(), 0.21f, 0.45f );
	REQUIRE( not guard.airborne() );
	RunUntilTrip( guard, Vector3f( 0.02f, 0.02f, 0.0f ), Vector3f( 5.0f, 5.0f, 5.0f ), Vector3f(), 0.21f, 0.1f );
	REQUIRE( guard.airborne() );
	REQUIRE( guard.active() );
	REQUIRE( not guard.grounded( 0.0f ) );
	guard.Reset();
	REQUIRE( not guard.airborne() );
	REQUIRE( guard.grounded( 0.13f ) );
}


TEST_CASE("RunawayTakeoff is airborne once it turns off", "[RunawayTakeoff]") {
	RunawayTakeoff guard;
	RunUntilTrip( guard, Vector3f( 0.02f, 0.0f, 0.0f ), Vector3f(), Vector3f(), 0.3f, 0.6f );
	REQUIRE( not guard.active() );
	REQUIRE( guard.airborne() );
}


TEST_CASE("RunawayTakeoff is not airborne while fighting the PID", "[RunawayTakeoff]") {
	RunawayTakeoff guard;
	RunUntilTrip( guard, Vector3f( 0.3f, 0.0f, 0.0f ), Vector3f(), Vector3f(), 0.22f, 2.0f );
	REQUIRE( not guard.airborne() );
}


TEST_CASE("RunawayTakeoff does not turn off on the ground at low thrust", "[RunawayTakeoff]") {
	RunawayTakeoff guard;
	RunUntilTrip( guard, Vector3f(), Vector3f(), Vector3f( 50.0f, 0.0f, 0.0f ), 0.17f, 2.0f );
	REQUIRE( guard.active() );
	RunUntilTrip( guard, Vector3f(), Vector3f(), Vector3f( 4.0f, 0.0f, 0.0f ), 0.22f, 2.0f );
	REQUIRE( guard.active() );
}
