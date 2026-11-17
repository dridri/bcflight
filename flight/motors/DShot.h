#ifndef DSHOT_H
#define DSHOT_H

#include <atomic>
#include <PWM.h>
#include "Motor.h"

class DShotDriver;

LUA_CLASS class DShot : public Motor
{
public:
	LUA_EXPORT DShot( uint32_t pin, const string& esc = "" );
	~DShot();

	virtual void Disarm();
	virtual void Disable();
	virtual void Beep( uint8_t beepMode = 0 );
	virtual ESC* esc();
	virtual bool ServiceProcess();
	virtual string toString();

	void requestTelemetry( bool req );

protected:
	bool inService() const;
	virtual void setSpeedRaw( float speed, bool force_hw_update );
	DShotDriver* mDriver;
	ESC* mESC;
	uint32_t mPin;
	bool mSpinning;
	std::atomic<bool> mRequestTelemetry;
};

#endif // DSHOT_H
