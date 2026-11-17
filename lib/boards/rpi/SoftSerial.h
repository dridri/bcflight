#pragma once

#include <stdint.h>

// Half-duplex bit-banged UART on a single GPIO (idle high)
class SoftSerial
{
public:
	SoftSerial( uint32_t pin, uint32_t baudrate );
	~SoftSerial();

	int Write( const uint8_t* buf, uint32_t len );
	int Read( uint8_t* buf, uint32_t len, uint32_t timeout_ms );
	void flushInput();
	void setDriveHigh( bool enabled );

private:
	uint32_t mPin;
	uint32_t mBaudrate;
	uint32_t mEcho;
	bool mOpened;
};
