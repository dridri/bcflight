#include <pigpio.h>
#include <unistd.h>
#include <Debug.h>
#include "Board.h"
#include "SoftSerial.h"


SoftSerial::SoftSerial( uint32_t pin, uint32_t baudrate )
	: mPin( pin )
	, mBaudrate( baudrate )
	, mEcho( 0 )
	, mOpened( false )
{
	gpioSetPullUpDown( mPin, PI_PUD_UP );
	gpioSetMode( mPin, PI_INPUT );
	int ret = gpioSerialReadOpen( mPin, mBaudrate, 8 );
	if ( ret != 0 ) {
		gError() << "gpioSerialReadOpen( " << mPin << " ) failed : " << ret;
		return;
	}
	mOpened = true;
}


SoftSerial::~SoftSerial()
{
	if ( mOpened ) {
		gpioSerialReadClose( mPin );
	}
	gpioSetPullUpDown( mPin, PI_PUD_UP );
	gpioSetMode( mPin, PI_INPUT );
}


void SoftSerial::setDriveHigh( bool enabled )
{
	if ( enabled ) {
		gpioWrite( mPin, 1 );
		gpioSetMode( mPin, PI_OUTPUT );
	} else {
		gpioSetMode( mPin, PI_INPUT );
	}
}


int SoftSerial::Write( const uint8_t* buf, uint32_t len )
{
	if ( not mOpened ) {
		return -1;
	}

	gpioWaveClear();
	gpioWaveAddNew();
	if ( gpioWaveAddSerial( mPin, mBaudrate, 8, 2, 0, len, (char*)buf ) < 0 ) {
		return -1;
	}
	int wave = gpioWaveCreate();
	if ( wave < 0 ) {
		return -1;
	}

	gpioWrite( mPin, 1 );
	gpioSetMode( mPin, PI_OUTPUT );
	gpioWaveTxSend( wave, PI_WAVE_MODE_ONE_SHOT );
	while ( gpioWaveTxBusy() ) {
	}
	// The peer answers a few bit times after our last stop bit
	gpioSetMode( mPin, PI_INPUT );
	gpioWaveDelete( wave );

	mEcho += len;
	return len;
}


int SoftSerial::Read( uint8_t* buf, uint32_t len, uint32_t timeout_ms )
{
	if ( not mOpened ) {
		return -1;
	}

	const uint64_t end = Board::GetTicks() + (uint64_t)timeout_ms * 1000;
	uint32_t count = 0;
	while ( count < len and Board::GetTicks() < end ) {
		uint8_t c;
		if ( gpioSerialRead( mPin, &c, 1 ) == 1 ) {
			if ( mEcho > 0 ) {
				mEcho--;
			} else {
				buf[count++] = c;
			}
		} else {
			usleep( 200 );
		}
	}

	return count;
}


void SoftSerial::flushInput()
{
	if ( not mOpened ) {
		return;
	}
	uint8_t tmp[64];
	while ( gpioSerialRead( mPin, tmp, sizeof(tmp) ) > 0 ) {
	}
	mEcho = 0;
}
