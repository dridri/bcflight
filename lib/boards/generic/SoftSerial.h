#pragma once

#include <stdint.h>

class SoftSerial
{
public:
	SoftSerial( uint32_t pin, uint32_t baudrate ) {}
	~SoftSerial() {}

	int Write( const uint8_t* buf, uint32_t len ) { return -1; }
	int Read( uint8_t* buf, uint32_t len, uint32_t timeout_ms ) { return -1; }
	void flushInput() {}
	void setDriveHigh( bool enabled ) {}
};
