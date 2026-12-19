/*
 * BCFlight
 * Copyright (C) 2016 Adrien Aubry (drich)
 * 
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 * 
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
**/

#ifndef CAMERA_H
#define CAMERA_H

#include <stdint.h>
#include <string>
#include "Thread.h"
#include "VideoEncoder.h"

using namespace std;

class Servo;

class Camera
{
public:
	Camera();
	~Camera();

	typedef struct {
		uint8_t base;
		uint8_t radius;
		int8_t strength;
	} LensShaderColor;

	typedef enum {
		FIXED,
		DYNAMIC
	} PTZMode;

	virtual void Start();
	virtual void Pause() = 0;
	virtual void Resume() = 0;
	virtual void StartRecording() = 0;
	virtual void StopRecording() = 0;
	virtual void TakePicture() = 0;

	virtual const uint32_t width() = 0;
	virtual const uint32_t height() = 0;
	LUA_PROPERTY("framerate") virtual const uint32_t framerate() = 0;
	virtual const float brightness() = 0;
	virtual const float contrast() = 0;
	virtual const float saturation() = 0;
	virtual const int32_t ISO() = 0;
	virtual const uint32_t shutterSpeed() = 0;
	virtual const bool nightMode() = 0;
	virtual const string whiteBalance() = 0;
	virtual const string exposureMode() = 0;
	virtual const bool recording() = 0;
	virtual const string recordFilename() = 0;
	virtual void setBrightness( float value ) = 0;
	virtual void setContrast( float value ) = 0;
	virtual void setSaturation( float value ) = 0;
	virtual void setISO( int32_t value ) = 0;
	virtual void setShutterSpeed( uint32_t value ) = 0;
	// virtual void setNightMode( bool night_mode ) = 0;
	virtual string switchWhiteBalance() = 0;
	virtual string lockWhiteBalance() = 0;
	virtual string switchExposureMode() = 0;
	virtual void setLensShader( const LensShaderColor& r, const LensShaderColor& g, const LensShaderColor& b ) = 0;
	virtual void getLensShader( LensShaderColor* r, LensShaderColor* g, LensShaderColor* b ) = 0;
	virtual uint32_t getLastPictureID() = 0;

	virtual uint32_t* getFileSnapshot( const string& filename, uint32_t* width, uint32_t* height, uint32_t* bpp ) = 0;

	void setTiltMode( const PTZMode& mode );
	void setPanMode( const PTZMode& mode );
	void setTiltOffset( float degres );
	void setPanOffset( float degres );

	virtual LuaValue infos() { return LuaValue(); }
	virtual float readoutTime() { return 0.0f; }
	static LuaValue infosAll();

protected:
	bool PTZThreadRun();

	LUA_PROPERTY("preview_output") VideoEncoder* mLiveEncoder;
	LUA_PROPERTY("video_output") VideoEncoder* mVideoEncoder;
// 	_LUA_PROPERTY("still_output") ImageEncoder* mStillEncoder;

	LUA_PROPERTY("tilt_motor") Servo* mTiltMotor;
	LUA_PROPERTY("pan_motor") Servo* mPanMotor;
	LUA_PROPERTY("tilt_mode") Camera::PTZMode mTiltMode;
	LUA_PROPERTY("pan_mode") Camera::PTZMode mPanMode;
	LUA_PROPERTY("tilt_offset") float mTiltOffset;
	LUA_PROPERTY("pan_offset") float mPanOffset;
	LUA_PROPERTY("tilt_ratio") float mTiltRatio;
	LUA_PROPERTY("pan_ratio") float mPanRatio;

	Thread* mPTZThread;

	static list<Camera*> sCameras;
};


#endif // CAMERA_H
