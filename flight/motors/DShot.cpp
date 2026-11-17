#include "DShot.h"
#include "DShotDriver.h"
#include "AM32.h"
#include <string>
#include <Debug.h>

#ifdef BUILD_DShot

DShot::DShot( uint32_t pin, const string& esc )
	: Motor()
	, mDriver( DShotDriver::instance() )
	, mESC( nullptr )
	, mPin( pin )
	, mSpinning( false )
{
	mDriver->disablePinValue( mPin );
	mDriver->Update();

	if ( esc == "AM32" ) {
		mESC = new AM32( mPin );
	} else if ( esc != "" ) {
		gWarning() << "Unknown ESC type \"" << esc << "\"";
	}
}


DShot::~DShot()
{
	delete mESC;
}


ESC* DShot::esc()
{
	return mESC;
}


bool DShot::inService() const
{
	return mESC and mESC->inService();
}


bool DShot::ServiceProcess()
{
	if ( not mESC ) {
		return false;
	}

	const ESC::State state = mESC->state();
	if ( state == ESC::Entering ) {
		mSpinning = false;
		mDriver->disablePinValue( mPin );
		mDriver->Update();
	}

	const bool ret = mESC->Process();

	if ( state == ESC::Exiting and mESC->state() == ESC::Idle ) {
		mDriver->setPinValue( mPin, 0 );
		mDriver->Update();
	}
	return ret;
}


void DShot::requestTelemetry( bool req )
{
	mRequestTelemetry.store( req );
}


void DShot::setSpeedRaw( float speed, bool force_hw_update )
{
	if ( inService() ) {
		return;
	}
	if ( speed < 0.0f ) {
		speed = 0.0f;
	}
	if ( speed > 1.0f ) {
		speed = 1.0f;
	}

	if ( speed > 0.0f ) {
		mSpinning = true;
	}

	bool tlm = mRequestTelemetry.exchange( false );
	// AM32 tries to start the motor on the lowest throttle step, so keep it stopped until some throttle is given
	mDriver->setPinValue( mPin, mSpinning ? ( 48 + ( 2047 - 48 ) * speed ) : 0, tlm );

	if ( force_hw_update ) {
		mDriver->Update();
	}
}


void DShot::Beep( uint8_t beepMode )
{
	if ( inService() ) {
		return;
	}
	mDriver->setPinValue( mPin, 1 + beepMode % 5, true );
	mDriver->Update();
}


void DShot::Disable()
{
	if ( inService() ) {
		return;
	}
	mSpinning = false;
	mDriver->disablePinValue( mPin );
	mDriver->Update();
}


void DShot::Disarm()
{
	if ( inService() ) {
		return;
	}
	mSpinning = false;
	mDriver->setPinValue( mPin, 0 );
	mDriver->Update();
}


string DShot::toString()
{
	return "DShot(pin=" + to_string( mPin ) + ")";
}


#endif // BUILD_DShot
