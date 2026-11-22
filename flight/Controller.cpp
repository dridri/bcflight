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

#include <unistd.h>
#include <stdio.h>
#include <algorithm>
#include <cmath>
#include "Main.h"
#include "Config.h"
#include "Controller.h"
#include <Link.h>
#include <IMU.h>
#include <Gyroscope.h>
#include <Accelerometer.h>
#include <Magnetometer.h>
#include <Sensor.h>
#include <Stabilizer.h>
#include <FlightMetrics.h>
#include <Frame.h>
#include "video/Camera.h"
#include "peripherals/SmartAudio.h"
#include "peripherals/ESC.h"
#include <Motor.h>
#include <DynamicNotchFilter.h>
#include <FilterChain.h>

#ifndef ntohs
inline uint16_t ntohs( uint16_t x ) {
	return ( ( x & 0xff ) << 8 ) | ( x >> 8 );
}
#endif

Controller::Controller()
	: ControllerBase()
	, Thread( "controller" )
	, mMain( Main::instance() )
	, mTimedOut( false )
	, mESCProgMask( 0 )
// 	, mArmed( false )
	, mPing( 0 )
// 	, mRPY( Vector3f() )
// 	, mThrust( 0.0f )
	, mThrustMultiplier( 1.0f )
	, mRollMultiplier( 1.0f )
	, mPitchMultiplier( 1.0f )
	, mYawMultiplier( 1.0f )
	, mRPYSmoothingEnabled( false )
	, mSmoothRPY( Vector3f() )
	, mControlsTicks( 0 )
	, mTelemetryThread( new HookThread< Controller >( "telemetry", this, &Controller::TelemetryRun ) )
	, mTelemetryTick( 0 )
	, mTelemetryCounter( 0 )
	, mEmergencyTick( 0 )
	, mTelemetryFrequency( 0 )
	, mTelemetryFull( false )
	, mMetricsSequence( 0 )
{
	mExpo = Vector4f();
	mExpo.x = 4;
	mExpo.y = 4;
	mExpo.z = 3;
	mExpo.w = 2;
	mThrustExpo = Vector3f( 0.0f, 0.0f, 1.0f );
}


Controller::~Controller()
{
}


void Controller::Start()
{
	gDebug() << "Starting RX thread";
	Thread::Start();
	if ( mTelemetryFrequency > 0 ) {
		gDebug() << "Starting telemetry thread (at " << mTelemetryFrequency << "Hz)";
		mTelemetryThread->setFrequency( mTelemetryFrequency );
		mTelemetryThread->Start();
	}
	gDebug() << "Controller ready !";
}



Link* Controller::link() const
{
	return mLink;
}


bool Controller::connected() const
{
	return isConnected();
}


const uint32_t Controller::ping() const
{
	return mPing;
}


void Controller::onEvent( ControllerBase::Cmd cmdId, const std::function<void(const LuaValue& v)>& f )
{
	fDebug( this, cmdId, "f" );
	mEvents[cmdId] = f;
}


void Controller::Emergency()
{
	gDebug() << "EMERGENCY MODE !";
	mMain->stabilizer()->Reset( 0.0f );
	mMain->frame()->Disarm();
// 	mThrust = 0.0f;
	mSmoothRPY = Vector3f();
// 	mRPY = Vector3f();
	mMain->stabilizer()->Reset( 0.0f );
	mMain->stabilizer()->Disarm();
// 	mArmed = false;
}


void Controller::SendDebug( const string& s )
{
/*
	Packet packet( DEBUG_OUTPUT );
	packet.WriteString( s );

	mSendMutex.lock();
	mLink->Write( &packet );
	mSendMutex.unlock();
*/
}

const float smoothDistanceWeight = 0.1f; // 10% influence of x on alpha
const float smoothGain = 10.0f;

float Controller::setRoll( float value, bool raw, float dt )
{
	if ( not raw ) {
		if ( value >= 0.0f ) {
			value = ( exp( value * mExpo.x ) - 1.0f ) / ( exp( mExpo.x ) - 1.0f );
		} else {
			value = -( exp( -value * mExpo.x ) - 1.0f ) / ( exp( mExpo.x ) - 1.0f );
		}
	}
	value *= mRollMultiplier;
	if ( mRPYSmoothingEnabled ) {
		float delta = value - mSmoothRPY.x;
		float response = std::abs(delta) + std::abs(value) * smoothDistanceWeight;
		float alpha = 1.0f - std::clamp( response * smoothGain, 0.0f, 1.0f );
		alpha = std::pow( std::clamp( alpha, 0.0f, 1.0f ), dt * 100.0f );
		alpha = std::clamp( alpha, 0.001f, 0.95f );
		value = mSmoothRPY.x = mSmoothRPY.x * alpha + value * (1.0f - alpha);
	}
	mMain->stabilizer()->setRoll( value, raw ? 0.0f : dt );
	return value;
}


float Controller::setPitch( float value, bool raw, float dt )
{
	if ( not raw ) {
		if ( value >= 0.0f ) {
			value = ( exp( value * mExpo.y ) - 1.0f ) / ( exp( mExpo.y ) - 1.0f );
		} else {
			value = -( exp( -value * mExpo.y ) - 1.0f ) / ( exp( mExpo.y ) - 1.0f );
		}
	}
	value *= mPitchMultiplier;
	if ( mRPYSmoothingEnabled ) {
		float delta = value - mSmoothRPY.y;
		float response = std::abs(delta) + std::abs(value) * smoothDistanceWeight;
		float alpha = 1.0f - std::clamp( response * smoothGain, 0.0f, 1.0f );
		alpha = std::pow( std::clamp( alpha, 0.0f, 1.0f ), dt * 100.0f );
		alpha = std::clamp( alpha, 0.001f, 0.95f );
		value = mSmoothRPY.y = mSmoothRPY.y * alpha + value * (1.0f - alpha);
	}
	mMain->stabilizer()->setPitch( value, raw ? 0.0f : dt );
	return value;
}


float Controller::setYaw( float value, bool raw, float dt )
{
	if ( abs( value ) < 0.01f ) {
		value = 0.0f;
	}
	if ( not raw ) {
		if ( value >= 0.0f ) {
			value = ( exp( value * mExpo.z ) - 1.0f ) / ( exp( mExpo.z ) - 1.0f );
		} else {
			value = -( exp( -value * mExpo.z ) - 1.0f ) / ( exp( mExpo.z ) - 1.0f );
		}
	}
	value *= mYawMultiplier;
	if ( mRPYSmoothingEnabled ) {
		float delta = value - mSmoothRPY.z;
		float response = std::abs(delta) + std::abs(value) * smoothDistanceWeight;
		float alpha = 1.0f - std::clamp( response * smoothGain, 0.0f, 1.0f );
		alpha = std::pow( std::clamp( alpha, 0.0f, 1.0f ), dt * 100.0f );
		alpha = std::clamp( alpha, 0.001f, 0.95f );
		value = mSmoothRPY.z = mSmoothRPY.z * alpha + value * (1.0f - alpha);
	}
	mMain->stabilizer()->setYaw( value, raw ? 0.0f : dt );
	return value;
}


float Controller::setThrust( float value, bool raw )
{
	if ( abs( value ) < 0.01f ) {
		value = 0.0f;
	}
//	if ( not mMain->stabilizer()->altitudeHold() ) {
	if ( not raw ) {
		// See https://www.desmos.com/calculator/od4rmw0awh
		value = mThrustExpo.x * ( 1.0f - exp( -mThrustExpo.y * value ) ) + ( 1.0f - mThrustExpo.x ) * pow( value, mThrustExpo.z );
		if ( value < 0.0f or isnan( value ) or ( isinf( value ) and value < 0.0f ) ) {
			value = 0.0f;
		}
		if ( value > 1.0f or isinf( value ) ) {
			value = 1.0f;
		}
// 		mThrust = value;
	}
	value *= mThrustMultiplier;
		mMain->stabilizer()->setThrust( value );
//	}
	return value;
}


void Controller::Arm() {
	gDebug() << "Arming";
	mMain->imu()->ResetYaw();
	mMain->stabilizer()->Reset( mMain->imu()->RPY().z );
	mMain->frame()->Arm();
// 	mRPY.x = 0.0f;
// 	mRPY.y = 0.0f;
// 	mRPY.z = 0.0f;
// 	mArmed = true;
	mSmoothRPY = Vector3f();
	mMain->stabilizer()->Arm();
}


void Controller::Disarm() {
	gDebug() << "Disarming";
	mMain->stabilizer()->Disarm();
// 	mArmed = false;
// 	mThrust = 0.0f;
	mMain->stabilizer()->Reset( 0.0f );
// 	mRPY = Vector3f();
	mSmoothRPY = Vector3f();
	mMain->frame()->Disarm();
}


std::vector< ESC* > Controller::ESCProgSelection() const
{
	std::vector< ESC* > ret;
	vector< Motor* >* motors = mMain->frame() ? mMain->frame()->motors() : nullptr;
	if ( motors ) {
		for ( uint32_t i = 0; i < motors->size() and i < 8; i++ ) {
			if ( ( mESCProgMask & ( 1 << i ) ) and (*motors)[i]->esc() ) {
				ret.push_back( (*motors)[i]->esc() );
			}
		}
	}
	return ret;
}


ESCSettings::State Controller::ESCProgState() const
{
	static const ESCSettings::State priority[] = { ESC::Error, ESC::Exiting, ESC::Writing, ESC::Entering, ESC::Ready };
	std::vector< ESC* > escs = ESCProgSelection();
	for ( ESCSettings::State state : priority ) {
		if ( std::any_of( escs.begin(), escs.end(), [state]( ESC* esc ) { return esc->state() == state; } ) ) {
			return state;
		}
	}
	return ESC::Idle;
}


bool Controller::ESCInService() const
{
	for ( Motor* motor : Motor::instances() ) {
		if ( motor->esc() and motor->esc()->inService() ) {
			return true;
		}
	}
	return false;
}


bool Controller::run()
{
	char stmp[64];

	if ( !mMain->ready() ) {
		usleep( 1000 * 250 );
		return true;
	}

	if ( !mLink ) {
		gDebug() << "Controller no link";
		usleep( 1000 * 250 );
		return true;
	}

	if ( !mLink->isConnected() ) {
		mConnected = false;
// 		mRPY.x = 0.0f;
// 		mRPY.y = 0.0f;
		mMain->stabilizer()->Disarm();
		mMain->stabilizer()->setRoll( 0.0f );
		mMain->stabilizer()->setPitch( 0.0f );

		gDebug() << "Link not up, connecting...";
		int ret = mLink->Connect();
		gDebug() << "mLink->Connect() returned " << ret;
		if ( mLink->isConnected() ) {
			gDebug() << "Controller link initialized !";
			mEmergencyTick = 0;
		} else {
			usleep( 1000 * 250 );
		}
		return true;
	}

	SyncReturn readret = CONTINUE;
	Packet command;
	if ( ( readret = mLink->Read( &command, 0 ) ) == TIMEOUT ) {
		if ( not mTimedOut ) {
			mMain->blackbox()->Enqueue( "Controller:connected", "false" );
		}
		mTimedOut = true;
// 		if ( mArmed ) {
		if ( mMain->stabilizer()->armed() ) {
			gDebug() << "Controller connection lost !";
// 			mThrust = 0.0f;
			mMain->stabilizer()->Disarm();
			mMain->stabilizer()->Reset( 0.0f );
			mMain->frame()->Disarm();
// 			mRPY = Vector3f();
			mSmoothRPY = Vector3f();
// 			mArmed = false;
			gDebug() << "STONE MODE !";
			return true;
		}
	} else if ( readret == CONTINUE ) {
		return true;
	} else {
		if ( mTimedOut ) {
			if ( mConnected ) {
				mMain->blackbox()->Enqueue( "Controller:connected", "true" );
			}
			mTimedOut = false;
		}
	}

	mMain->blackbox()->Enqueue( "Link:quality", to_string(mLink->RxQuality()) + "% @" + to_string(mLink->RxLevel()) + "dBm" );

    auto ReadCmd = []( Packet* command, Cmd* cmd ) {
		uint8_t part1 = 0;
		uint8_t part2 = 0;
		if ( command->ReadU8( &part1 ) == sizeof(uint8_t) ) {
			if ( ( part1 & SHORT_COMMAND ) == SHORT_COMMAND ) {
				*cmd = (Cmd)part1;
				return (int)sizeof(uint8_t);
			}
			if ( command->ReadU8( &part2 ) == sizeof(uint8_t) ) {
				*cmd = (Cmd)ntohs( ( ((uint16_t)part2) << 8 ) | part1 );
				return (int)sizeof(uint16_t);
			}
		}
		return 0;
	};

	if ( not mConnected ) {
		// mSendMutex.lock();
		// Packet connect;
		// connect.WriteU8( CONNECT );
		// mLink->Write( &connect );
		// mSendMutex.unlock();
		// printf( "sent CONNECT\n" );
		for ( int32_t i = 0; i < readret; i++ ) {
			uint8_t part1 = 0;
			if ( command.ReadU8( &part1 ) == sizeof(uint8_t) ) {
				// if ( part1 == CONNECT ) {
				if ( part1 == PING ) {
					gDebug() << "Controller connected !";
					mConnected = true;
					mConnectionEstablished = true;
				}
			}
		}
		usleep( 1000 * 10 );
		return true;
	}

	Cmd cmd = (Cmd)0;
	LuaValue commandArg;
	bool acknowledged = false;
	while ( ReadCmd( &command, &cmd ) > 0 ) {
// 		if ( cmd != PING and cmd != TELEMETRY and cmd != CONTROLS and cmd != STATUS ) {
			gTrace() << "Received command (" << hex << (int)cmd << dec << ") : " << mCommandsNames[(cmd)];
// 		}
		bool do_response = false;
		Packet response;
		if ( ( cmd & SHORT_COMMAND ) == SHORT_COMMAND ) {
			response.WriteU8( cmd );
		} else {
			response.WriteU16( cmd );
		}

		if ( ( cmd & ACK_ID ) == ACK_ID ) {
			uint16_t id = cmd & ~ACK_ID;
			gDebug() << "Received ACK with ID " << id;
			if ( id == mRXAckID ) {
				acknowledged = true;
			} else {
				acknowledged = false;
			}
			mRXAckID = id;
			response.WriteU16( cmd );
			do_response = true;
			cmd = ACK_ID;
		}

		if ( not mConnected ) {
			if ( cmd == PING ) {
				gDebug() << "Controller connected !";
				mConnected = true;
				mConnectionEstablished = true;
				mMain->blackbox()->Enqueue( "Controller:connected", "true" );
				mMain->blackbox()->Enqueue( "Controller:armed", mMain->stabilizer()->armed() ? "true" : "false" );
			} else {
				gDebug() << "Ignoring command " << hex << (int)cmd << dec << "(size : " << readret << ")";
				continue;
			}
		}

		switch ( cmd )
		{
			case ACK_ID: {
				break;
			}
			case PING : {
				uint16_t ticks = 0;
				if ( command.ReadU16( &ticks ) == sizeof(uint16_t) ) {
					response.WriteU16( ticks );
					uint16_t last = command.ReadU16();
					mPing = last;
					response.WriteU16( last ); // Copy-back reported ping
					// mMain->blackbox()->Enqueue( "Controller:ping", to_string(mPing) + "ms" );
					do_response = true;
				}
				break;
			}
			case TELEMETRY: {
				Telemetry telemetry;
				telemetry.battery_voltage = (uint16_t)( mMain->powerThread()->VBat() * 100.0f );
				telemetry.total_current = (uint16_t)( mMain->powerThread()->CurrentTotal() * 1000.0f );
				telemetry.current_draw = (uint8_t)( mMain->powerThread()->CurrentDraw() * 10.0f );
				telemetry.battery_level = (uint8_t)( mMain->powerThread()->BatteryLevel() * 100.0f );
				telemetry.cpu_load = Board::CPULoad();
				telemetry.cpu_temp = Board::CPUTemp();
				telemetry.rx_quality = mLink->RxQuality();
				telemetry.rx_level = mLink->RxLevel();
				response.Write( (uint8_t*)&telemetry, sizeof(telemetry) );

				do_response = true;
				break;
			}
			case STATUS: {
				uint32_t status = 0;
				if ( mMain->stabilizer()->armed() ) {
					status |= STATUS_ARMED;
				}
				if ( mMain->imu()->state() == IMU::Running ) {
					status |= STATUS_CALIBRATED;
				} else if ( mMain->imu()->state() == IMU::Calibrating or mMain->imu()->state() == IMU::CalibratingAll ) {
					status |= STATUS_CALIBRATING;
				}
				// if ( mMain->camera() ) {
				// 	if ( mMain->camera()->nightMode() ) {
				// 		status |= STATUS_NIGHTMODE;
				// 	}
				// }
				response.WriteU32( status );

				do_response = true;
				break;
			}
			case CONTROLS : {
				uint64_t tick = Board::GetTicks();
				float dt = ((float)( tick - mControlsTicks ) ) / 1000000.0f;
				mControlsTicks = tick;
				if ( not mConnected ) {
					// Should never happen (except at first controller connection)
					break;
				}
				Controls controls = { 0, 0, 0, 0, 0, 0, 0, 0 };
				if ( command.Read( (uint8_t*)&controls, sizeof(controls) ) == sizeof(controls) ) {
					if ( controls.arm and not mMain->stabilizer()->armed() and not mMain->stabilizer()->runawayTakeoff() and mMain->imu()->state() == IMU::Running and not ESCInService() ) {
						Arm();
						mMain->stabilizer()->Arm();
						mMain->blackbox()->Enqueue( "Controller:armed", mMain->stabilizer()->armed() ? "true" : "false" );
					} else if ( not controls.arm and ( mMain->stabilizer()->armed() or mMain->stabilizer()->runawayTakeoff() ) ) {
						Disarm();
						mMain->stabilizer()->Disarm();
						mMain->blackbox()->Enqueue( "Controller:armed", mMain->stabilizer()->armed() ? "true" : "false" );
					}
					if ( !mRPYSmoothingEnabled and controls.control_smoothing ) {
						gDebug() << "Enable control smoothing";
					} else if ( mRPYSmoothingEnabled and !controls.control_smoothing ) {
						gDebug() << "Disable control smoothing";
					}
					mRPYSmoothingEnabled = ( controls.control_smoothing != 0 );
					if ( mMain->stabilizer()->armed() ) {
						float thrust = ((float)controls.thrust) / 511.0f;
						float roll = ((float)controls.roll) / 511.0f;
						float pitch = ((float)controls.pitch) / 511.0f;
						float yaw = ((float)controls.yaw) / 511.0f;
						gTrace() << "Controls : " << thrust << ", " << roll << ", " << pitch << ", " << yaw;
						sprintf( stmp, "\"%.4f,%.4f,%.4f,%.4f\"", thrust, roll, pitch, yaw );
						mMain->blackbox()->Enqueue( "Controller:trpy_raw", stmp );
						thrust = setThrust( thrust );
						roll = setRoll( roll, false, dt );
						pitch = setPitch( pitch, false, dt );
						yaw = setYaw( yaw, false, dt );
						sprintf( stmp, "\"%.4f,%.4f,%.4f,%.4f\"", thrust, roll, pitch, yaw );
						mMain->blackbox()->Enqueue( "Controller:trpy", stmp );
					}
				}
				break;
			}
			case GET_BOARD_INFOS : {
				string res = mMain->board()->infos();
				response.WriteString( res );
				do_response = true;
				break;
			}
#ifdef BUILD_video
			case GET_SENSORS_INFOS : {
				string res = Sensor::infosAll().serialize();
				response.WriteString( res );
				do_response = true;
				break;
			}
			case GET_CAMERAS_INFOS : {
				string res = Camera::infosAll().serialize();
				response.WriteString( res );
				do_response = true;
				break;
			}
#endif
			case GET_CONFIG_FILE : {
				string conf = mMain->config()->ReadFile();
				response.WriteU32( crc32( (uint8_t*)conf.c_str(), conf.length() ) );
				response.WriteString( conf );
				do_response = true;
				break;
			}
			case SET_CONFIG_FILE : {
				uint32_t crc = command.ReadU32();
				string conf = command.ReadString();
				if ( crc32( (uint8_t*)conf.c_str(), conf.length() ) == crc ) {
					gDebug() << "Received new configuration : " << conf;
					response.WriteU32( 0 );
#ifdef SYSTEM_NAME_Linux
					mSendMutex.lock();
#endif
					mLink->Write( &response );
#ifdef SYSTEM_NAME_Linux
					mSendMutex.unlock();
#endif
					mMain->config()->WriteFile( conf );
					mMain->board()->Reset();
				} else {
					gDebug() << "Received broken configuration";
					response.WriteU32( 1 );
					do_response = true;
				}
				break;
			}
			case UPDATE_UPLOAD_INIT : {
				gDebug() << "UPDATE_UPLOAD_INIT";
				if ( mTelemetryThread->running() ) {
					mTelemetryThread->Pause();
					gDebug() << "Telemetry thread paused";
				}
				break;
			}
			case UPDATE_UPLOAD_DATA : {
				gDebug() << "UPDATE_UPLOAD_DATA";
				uint32_t crc = command.ReadU32();
				uint32_t offset = command.ReadU32();
				uint32_t offset2 = command.ReadU32();
				uint32_t size = command.ReadU32();
				uint32_t size2 = command.ReadU32();
				if ( offset == offset2 and offset < 4 * 1024 * 1024 ) {
					if ( size == size2 and size < 4 * 1024 * 1024 ) {
						uint8_t* buf = new uint8_t[ size + 32 ];
						command.Read( (uint8_t*)buf, size );
						uint32_t local_crc = crc32( buf, size );
						if ( local_crc == crc ) {
							response.WriteU32( 1 );
#ifdef SYSTEM_NAME_Linux
							mSendMutex.lock();
#endif
							mLink->Write( &response );
#ifdef SYSTEM_NAME_Linux
							mSendMutex.unlock();
#endif
							Board::UpdateFirmwareData( buf, offset, size );
						} else {
							gDebug() << "Firmware upload CRC32 is invalid (corrupted WiFi frame ?)";
							response.WriteU32( 2 );
							do_response = true;
						}
					} else {
						gDebug() << "Firmware upload size is incoherent (corrupted WiFi frame ?)";
						response.WriteU32( 3 );
						do_response = true;
					}
				} else {
					gDebug() << "Firmware upload offset is incoherent (corrupted WiFi frame ?)";
					response.WriteU32( 4 );
					do_response = true;
				}
				break;
			}
			case UPDATE_UPLOAD_PROCESS : {
				gDebug() << "UPDATE_UPLOAD_PROCESS";
				uint32_t crc = command.ReadU32();
				gDebug() << "Processing firmware update...";
				Board::UpdateFirmwareProcess( crc );
				break;
			}
			case ENABLE_TUN_DEVICE : {
				gDebug() << "Enabling tun device...";
				Board::EnableTunDevice();
				break;
			}
			case DISABLE_TUN_DEVICE : {
				gDebug() << "Disabling tun device...";
				Board::DisableTunDevice();
				break;
			}
			case CALIBRATE : {
				uint32_t full_recalibration = 0;
				float curr_altitude = 0.0f;
				if ( command.ReadU32( &full_recalibration ) == sizeof(uint32_t) and command.ReadFloat( &curr_altitude ) == sizeof(float) ) {
					if ( mMain->stabilizer()->armed() ) {
						response.WriteU32( 0xFFFFFFFF );
					} else {
						if ( full_recalibration ) {
							mMain->imu()->RecalibrateAll();
						} else {
							mMain->imu()->Recalibrate();
						}
						response.WriteU32( 3 );
					}
					do_response = true;
				}
				response.WriteU16( CALIBRATING );
				response.WriteU32( 1 );
				break;
			}
			case CALIBRATE_ESCS : {
				// TODO : Abort ESC calibration if already done once, or if drone has been armed before
				if ( not mMain->stabilizer()->armed() ) {
					mMain->stabilizer()->CalibrateESCs();
				}
				break;
			}
			case MOTOR_TEST : {
				uint32_t id = command.ReadU32();
				if ( not mMain->stabilizer()->armed() ) {
					mMain->stabilizer()->MotorTest(id);
				}
				break;
			}
			case MOTORS_BEEP : {
				bool enabled = command.ReadU16() != 0;
				gDebug() << "MOTORS_BEEP : " << enabled;
				if ( not mMain->frame()->armed() ) {
					mMain->frame()->MotorsBeep( enabled );
				}
				break;
			}
			case SET_TIMESTAMP : {
				uint32_t timestamp = 0;
				if ( command.ReadU32( &timestamp ) == sizeof(timestamp) ) {
					mMain->board()->setLocalTimestamp( timestamp );
					response.WriteU32( 0 );
					do_response = true;
				}
				break;
			}
			case SET_FULL_TELEMETRY : {
				uint32_t full = 0;
				if ( command.ReadU32( &full ) == sizeof(full) ) {
					mTelemetryFull = full;
				}
				break;
			}
			case ARM : {
				/*
				if ( mMain->imu()->state() != IMU::Running ) {
					response.WriteU32( 0 );
					do_response = true;
					break;
				}
				Arm();
				mMain->blackbox()->Enqueue( "Controller:armed", mArmed ? "true" : "false" );
				response.WriteU32( mArmed );
				do_response = true;
				*/
				break;
			}
			case DISARM : {
				/*
				if ( mMain->imu()->state() == IMU::Off ) {
					response.WriteU32( 0 );
					do_response = true;
					break;
				}
				Disarm();
				mMain->blackbox()->Enqueue( "Controller:armed", mArmed ? "true" : "false" );
				response.WriteU32( mArmed );
				do_response = true;
				*/
				break;
			}
			case RESET_BATTERY : {
				uint32_t value = 0;
				if ( command.ReadU32( &value ) == sizeof(value) ) {
					mMain->powerThread()->ResetFullBattery( value );
				}
				break;
			}
			case SET_ROLL : {
				float value;
				if ( command.ReadFloat( &value ) == 0 ) {
					break;
				}
				setRoll( value );
// 				sprintf( stmp, "%.4f", mRPY.x );
// 				mMain->blackbox()->Enqueue( "Controller:roll", stmp );
				break;
			}
			case SET_PITCH : {
				float value;
				if ( command.ReadFloat( &value ) == 0 ) {
					break;
				}
				setPitch( value );
// 				sprintf( stmp, "%.4f", mRPY.y );
// 				mMain->blackbox()->Enqueue( "Controller:pitch", stmp );
				break;
			}

			case SET_YAW : {
				float value;
				if ( command.ReadFloat( &value ) == 0 ) {
					break;
				}
				setYaw( value );
// 				sprintf( stmp, "%.4f", mRPY.z );
// 				mMain->blackbox()->Enqueue( "Controller:yaw", stmp );
				break;
			}

			case SET_THRUST : {
				float value;
				if ( command.ReadFloat( &value ) == 0 ) {
					break;
				}
				setThrust( value );
// 				sprintf( stmp, "%.4f", mThrust );
// 				mMain->blackbox()->Enqueue( "Controller:thrust", stmp );
				break;
			}

			case RESET_MOTORS : {
// 				mThrust = 0.0f;
				mMain->stabilizer()->Disarm();
				mMain->stabilizer()->Reset( 0.0f );
				mMain->frame()->Disarm();
// 				mRPY = Vector3f();
				break;
			}

			case SET_MODE : {
				uint32_t mode = 0;
				if( command.ReadU32( &mode ) == sizeof(uint32_t) ) {
					gDebug() << "SET_MODE : " << mode;
					mMain->stabilizer()->setMode( mode );
// 					mRPY.x = 0.0f;
// 					mRPY.y = 0.0f;
					setRoll( 0.0f, true );
					setPitch( 0.0f, true );
					if ( mode == (uint32_t)Stabilizer::Rate ) {
						setYaw( 0.0f, true );
						mMain->blackbox()->Enqueue( "Controller:mode", "Rate" );
					} else if ( mode == (uint32_t)Stabilizer::Stabilize ) {
						mMain->imu()->ResetRPY();
						setYaw( mMain->imu()->RPY().z, true );
						mMain->blackbox()->Enqueue( "Controller:mode", "Stabilize" );
					}
					response.WriteU32( mMain->stabilizer()->mode() );
					do_response = true;
				}
				break;
			}

			case SET_ALTITUDE_HOLD : {
				uint32_t enabled = 0;
				if( command.ReadU32( &enabled ) == sizeof(uint32_t) ) {
					mMain->stabilizer()->setAltitudeHold( enabled != 0 and Sensor::Altimeters().size() > 0 );
					response.WriteU32( mMain->stabilizer()->altitudeHold() );
					do_response = true;
				}
				break;
			}

			case SET_ROLL_PID_P : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or not std::isfinite( value ) or value < 0.0f ) {
					break;
				}
				mMain->stabilizer()->setRollP( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case SET_ROLL_PID_I : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or not std::isfinite( value ) or value < 0.0f ) {
					break;
				}
				mMain->stabilizer()->setRollI( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case SET_ROLL_PID_D : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or not std::isfinite( value ) or value < 0.0f ) {
					break;
				}
				mMain->stabilizer()->setRollD( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case ROLL_PID_FACTORS : {
				Vector3f pid = mMain->stabilizer()->getRollPID();
				response.WriteFloat( pid.x );
				response.WriteFloat( pid.y );
				response.WriteFloat( pid.z );
				do_response = true;
				break;
			}
			case SET_PITCH_PID_P : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or not std::isfinite( value ) or value < 0.0f ) {
					break;
				}
				mMain->stabilizer()->setPitchP( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case SET_PITCH_PID_I : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or not std::isfinite( value ) or value < 0.0f ) {
					break;
				}
				mMain->stabilizer()->setPitchI( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case SET_PITCH_PID_D : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or not std::isfinite( value ) or value < 0.0f ) {
					break;
				}
				mMain->stabilizer()->setPitchD( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case PITCH_PID_FACTORS : {
				Vector3f pid = mMain->stabilizer()->getPitchPID();
				response.WriteFloat( pid.x );
				response.WriteFloat( pid.y );
				response.WriteFloat( pid.z );
				do_response = true;
				break;
			}
			case SET_YAW_PID_P : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or not std::isfinite( value ) or value < 0.0f ) {
					break;
				}
				mMain->stabilizer()->setYawP( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case SET_YAW_PID_I : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or not std::isfinite( value ) or value < 0.0f ) {
					break;
				}
				mMain->stabilizer()->setYawI( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case SET_YAW_PID_D : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or not std::isfinite( value ) or value < 0.0f ) {
					break;
				}
				mMain->stabilizer()->setYawD( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case YAW_PID_FACTORS : {
				Vector3f pid = mMain->stabilizer()->getYawPID();
				response.WriteFloat( pid.x );
				response.WriteFloat( pid.y );
				response.WriteFloat( pid.z );
				do_response = true;
				break;
			}
			case PID_OUTPUT : {
				Vector3f pid = mMain->stabilizer()->lastPIDOutput();
				response.WriteFloat( pid.x );
				response.WriteFloat( pid.y );
				response.WriteFloat( pid.z );
				do_response = true;
				break;
			}

			case SET_OUTER_PID_P : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or abs(value) > 50.0f ) {
					break;
				}
				// mMain->stabilizer()->setOuterP( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case SET_OUTER_PID_I : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or abs(value) > 50.0f ) {
					break;
				}
				// mMain->stabilizer()->setOuterI( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case SET_OUTER_PID_D : {
				float value;
				if ( command.ReadFloat( &value ) == 0 or abs(value) > 50.0f ) {
					break;
				}
				// mMain->stabilizer()->setOuterD( value );
				response.WriteFloat( value );
				do_response = true;
				break;
			}
			case OUTER_PID_FACTORS : {
				// Vector3f pid = mMain->stabilizer()->getOuterPID();
				// response.WriteFloat( pid.x );
				// response.WriteFloat( pid.y );
				// response.WriteFloat( pid.z );
				response.WriteFloat( 0.0f );
				response.WriteFloat( 0.0f );
				response.WriteFloat( 0.0f );
				do_response = true;
				break;
			}
			case OUTER_PID_OUTPUT : {
				// Vector3f pid = mMain->stabilizer()->lastOuterPIDOutput();
				// response.WriteFloat( pid.x );
				// response.WriteFloat( pid.y );
				// response.WriteFloat( pid.z );
				response.WriteFloat( 0.0f );
				response.WriteFloat( 0.0f );
				response.WriteFloat( 0.0f );
				do_response = true;
				break;
			}
			case SET_HORIZON_OFFSET : {
				Vector3f v;
				if ( command.ReadFloat( &v.x ) == 0 or command.ReadFloat( &v.y ) == 0 or abs(v.x) > 45.0f or abs(v.y) > 45.0f ) {
					break;
				}
				mMain->stabilizer()->setHorizonOffset( v );
				response.WriteFloat( v.x );
				response.WriteFloat( v.y );
				do_response = true;
				break;
			}
			case SET_EXCITATION : {
				RateExcitation::Params p = RateExcitation::Params();
				if ( command.ReadU8( &p.axis ) == 0 or command.ReadU8( &p.cycles ) == 0 or command.ReadFloat( &p.amplitude ) == 0 or command.ReadFloat( &p.pulse ) == 0 or command.ReadFloat( &p.period ) == 0 or command.ReadFloat( &p.stickLimit ) == 0 ) {
					break;
				}
				p = mMain->stabilizer()->setExcitation( p );
				response.WriteU8( p.axis );
				response.WriteU8( p.cycles );
				response.WriteFloat( p.amplitude );
				response.WriteFloat( p.pulse );
				response.WriteFloat( p.period );
				response.WriteFloat( p.stickLimit );
				do_response = true;
				break;
			}
			case HORIZON_OFFSET : {
				response.WriteFloat( mMain->stabilizer()->horizonOffset().x );
				response.WriteFloat( mMain->stabilizer()->horizonOffset().y );
				do_response = true;
				break;
			}

			case VIDEO_PAUSE : {
				/*
				Camera* cam = mMain->camera();
				if ( cam ) {
					cam->Pause();
					gDebug() << "Video paused";
				}
				*/
				response.WriteU32( 1 );
				do_response = true;
				break;
			}
			case VIDEO_RESUME : {
				/*
				Camera* cam = mMain->camera();
				if ( cam ) {
					cam->Resume();
					gDebug() << "Video resumed";
				}
				*/
				response.WriteU32( 0 );
				do_response = true;
				break;
			}
			case VIDEO_START_RECORD : {
				response.WriteU32( 1 );
				do_response = true;
				break;
			}
			case VIDEO_STOP_RECORD : {
				response.WriteU32( 0 );
				do_response = true;
				break;
			}
			case VIDEO_TAKE_PICTURE : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					cam->TakePicture();
					gDebug() << "Picture taken";
				}
				break;
			}
			case VIDEO_BRIGHTNESS_INCR : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					gDebug() << "Setting camera brightness to " << cam->brightness() + 0.05f;
					cam->setBrightness( cam->brightness() + 0.05f );
				}
				break;
			}
			case VIDEO_BRIGHTNESS_DECR : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					gDebug() << "Setting camera brightness to " << cam->brightness() - 0.05f;
					cam->setBrightness( cam->brightness() - 0.05f );
				}
				break;
			}
			case VIDEO_CONTRAST_INCR : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					gDebug() << "Setting camera contrast to " << cam->contrast() + 0.05f;
					cam->setContrast( cam->contrast() + 0.05f );
				}
				break;
			}
			case VIDEO_CONTRAST_DECR : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					gDebug() << "Setting camera contrast to " << cam->contrast() - 0.05f;
					cam->setContrast( cam->contrast() - 0.05f );
				}
				break;
			}
			case VIDEO_SATURATION_INCR : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					gDebug() << "Setting camera saturation to " << cam->saturation() + 0.05f;
					cam->setSaturation( cam->saturation() + 0.05f );
				}
				break;
			}
			case VIDEO_SATURATION_DECR : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					gDebug() << "Setting camera saturation to " << cam->saturation() - 0.05f;
					cam->setSaturation( cam->saturation() - 0.05f );
				}
				break;
			}
			case VIDEO_ISO_INCR : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					gDebug() << "Setting camera ISO to " << cam->ISO() + 100;
					cam->setISO( cam->ISO() + 100 );
				}
				break;
			}
			case VIDEO_ISO_DECR : {
				Camera* cam = mMain->camera();
				if ( cam and cam->ISO() > 0 ) {
					gDebug() << "Setting camera ISO to " << cam->ISO() - 100;
					cam->setISO( cam->ISO() - 100 );
				}
				break;
			}
			case VIDEO_SHUTTER_SPEED_INCR : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					gDebug() << "Setting camera shutter speed to " << cam->shutterSpeed() + 100;
					cam->setShutterSpeed( cam->shutterSpeed() + 100 );
				}
				break;
			}
			case VIDEO_SHUTTER_SPEED_DECR : {
				Camera* cam = mMain->camera();
				if ( cam and cam->shutterSpeed() > 0 ) {
					gDebug() << "Setting camera shutter speed to " << cam->shutterSpeed() - 100;
					cam->setShutterSpeed( cam->shutterSpeed() - 100 );
				}
				break;
			}
			case VIDEO_ISO : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					response.WriteU32( (uint32_t)cam->ISO() );
					do_response = true;
				}
				break;
			}
			case VIDEO_SHUTTER_SPEED : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					response.WriteU32( cam->shutterSpeed() );
					do_response = true;
				}
				break;
			}
			case VIDEO_LENS_SHADER : {
				Camera* cam = mMain->camera();
				if ( cam ) {
					Camera::LensShaderColor r, g, b;
					cam->getLensShader( &r, &g, &b );
					response.WriteU8( r.base );
					response.WriteU8( r.radius );
					response.WriteU8( r.strength );
					response.WriteU8( g.base );
					response.WriteU8( g.radius );
					response.WriteU8( g.strength );
					response.WriteU8( b.base );
					response.WriteU8( b.radius );
					response.WriteU8( b.strength );
					do_response = true;
				}
				break;
			}
			case VIDEO_SET_LENS_SHADER : {
				Camera::LensShaderColor r, g, b;
				r.base = command.ReadU8();
				r.radius = command.ReadU8();
				r.strength = command.ReadU8();
				g.base = command.ReadU8();
				g.radius = command.ReadU8();
				g.strength = command.ReadU8();
				b.base = command.ReadU8();
				b.radius = command.ReadU8();
				b.strength = command.ReadU8();
				auto int35_float = []( int32_t value ) {
					if ( value < 0 ) {
						return -1.0f * ( (float)( (-value) >> 5 ) + (float)( (-value) & 0b00011111 ) / 32.0f );
					}
					return (float)( value >> 5 ) + (float)( value & 0b00011111 ) / 32.0f;
				};
				if ( r.base != 0 and g.base != 0 and b.base != 0 and r.strength != 0 and g.strength != 0 and b.strength != 0 ) {
					mMain->config()->setNumber( "camera.lens_shading.r.base", int35_float( r.base ) );
					mMain->config()->setInteger( "camera.lens_shading.r.radius", r.radius );
					mMain->config()->setNumber( "camera.lens_shading.r.strength", int35_float( r.strength ) );
					mMain->config()->setNumber( "camera.lens_shading.g.base", int35_float( g.base ) );
					mMain->config()->setInteger( "camera.lens_shading.g.radius", g.radius );
					mMain->config()->setNumber( "camera.lens_shading.g.strength", int35_float( g.strength ) );
					mMain->config()->setNumber( "camera.lens_shading.b.base", int35_float( b.base ) );
					mMain->config()->setInteger( "camera.lens_shading.b.radius", b.radius );
					mMain->config()->setNumber( "camera.lens_shading.b.strength", int35_float( b.strength ) );
					mMain->config()->Save();
					Camera* cam = mMain->camera();
					if ( cam ) {
						cam->setLensShader( r, g, b );
					}
				}
				break;
			}
			case VIDEO_NIGHT_MODE : {
				uint32_t night = command.ReadU32();
				commandArg = night;
				/*
				Camera* cam = mMain->camera();
				if ( cam ) {
					gDebug() << "Setting camera to " << ( night ? "night" : "day" ) << " mode";
					cam->setNightMode( night );
				}
				*/
				response.WriteU32( night );
				do_response = true;
				break;
			}
			case VIDEO_EXPOSURE_MODE : {
				Camera* cam = mMain->camera();
				string ret = "(none)";
				if ( cam ) {
					if ( acknowledged ) {
						ret = cam->exposureMode();
					} else {
						ret = cam->switchExposureMode();
						gDebug() << "Camera exposure mode set to \"" << ret << "\"";
					}
				}
				response.WriteString( ret );
				do_response = true;
				break;
			}
			case VIDEO_WHITE_BALANCE : {
				Camera* cam = mMain->camera();
				string ret = "(none)";
				if ( cam ) {
					if ( acknowledged ) {
						ret = cam->whiteBalance();
					} else {
						ret = cam->switchWhiteBalance();
						gDebug() << "Camera white balance set to \"" << ret << "\"";
					}
				}
				response.WriteString( ret );
				do_response = true;
				break;
			}
			case VIDEO_LOCK_WHITE_BALANCE : {
				Camera* cam = mMain->camera();
				string ret = "(none)";
				if ( cam ) {
					if ( acknowledged ) {
						ret = cam->whiteBalance();
					} else {
						ret = cam->lockWhiteBalance();
						gDebug() << "Camera white balance \"" << ret << "\"";
					}
				}
				response.WriteString( ret );
				do_response = true;
				break;
			}
			case GET_RECORDINGS_LIST : {
				string rec = mMain->getRecordingsList();
				response.WriteU32( crc32( (uint8_t*)rec.c_str(), rec.length() ) );
				response.WriteString( rec );
				do_response = true;
				break;
			}
/*
			case RECORD_DOWNLOAD : {
				string file = command.ReadString();
// 				mMain->UploadFile( filename ); // TODO
				break;
			}
*/
			case GET_USERNAME : {
				if ( mMain->username() != "" ) {
					response.WriteString( mMain->username() );
				} else {
					response.WriteString( "[unknown]" );
				}
				do_response = true;
				break;
			}

			case ESC_PROG_START : {
				uint8_t num = command.ReadU8();
				vector< Motor* >* motors = mMain->frame() ? mMain->frame()->motors() : nullptr;
				if ( not acknowledged and motors and not mMain->stabilizer()->armed() and not mMain->frame()->armed() and ESCProgState() == ESC::Idle ) {
					mESCProgMask = 0;
					for ( uint32_t i = 0; i < motors->size() and i < 8; i++ ) {
						if ( ( num == 0xFF or num == i ) and (*motors)[i]->esc() ) {
							mESCProgMask |= ( 1 << i );
							(*motors)[i]->esc()->RequestEnter();
						}
					}
					gDebug() << "ESC_PROG_START : mask " << (int)mESCProgMask;
				}
				response.WriteU8( ESCProgState() );
				do_response = true;
				break;
			}
			case ESC_PROG_STATUS : {
				vector< Motor* >* motors = mMain->frame() ? mMain->frame()->motors() : nullptr;
				ESC* first = nullptr;
				std::vector< ESC::Setting > reference;
				uint8_t available = 0;
				uint8_t ready = 0;
				bool differs = false;
				for ( uint32_t i = 0; motors and i < motors->size() and i < 8; i++ ) {
					if ( (*motors)[i]->esc() ) {
						available |= ( 1 << i );
					}
					ESC* esc = ( mESCProgMask & ( 1 << i ) ) ? (*motors)[i]->esc() : nullptr;
					if ( not esc ) {
						continue;
					}
					esc->KeepAlive();
					if ( esc->state() != ESC::Ready ) {
						continue;
					}
					ready |= ( 1 << i );
					std::vector< ESC::Setting > settings = esc->Read();
					if ( not first ) {
						first = esc;
						reference = settings;
					} else {
						differs |= ( settings.size() != reference.size() ) or not std::equal( settings.begin(), settings.end(), reference.begin(), []( const ESC::Setting& a, const ESC::Setting& b ) { return a.id == b.id and a.value == b.value; } );
					}
				}
				response.WriteU8( ESCProgState() );
				response.WriteU8( available );
				response.WriteU8( mESCProgMask );
				response.WriteU8( ready );
				response.WriteU8( differs );
				response.WriteU8( reference.size() );
				response.WriteString( first ? first->firmware() : "" );
				do_response = true;
				break;
			}
			case ESC_PROG_READ : {
				uint8_t page = command.ReadU8();
				std::vector< ESC::Setting > settings;
				for ( ESC* esc : ESCProgSelection() ) {
					esc->KeepAlive();
					if ( settings.empty() and esc->state() == ESC::Ready ) {
						settings = esc->Read();
					}
				}
				const uint32_t start = std::min( (uint32_t)page * ESCSettings::PageSize, (uint32_t)settings.size() );
				const uint32_t count = std::min( (uint32_t)ESCSettings::PageSize, (uint32_t)settings.size() - start );
				response.WriteU8( page );
				response.WriteU8( count );
				for ( uint32_t i = start; i < start + count; i++ ) {
					response.WriteU16( settings[i].id );
					response.WriteU32( (uint32_t)settings[i].value );
					response.WriteU32( (uint32_t)settings[i].min );
					response.WriteU32( (uint32_t)settings[i].max );
				}
				do_response = true;
				break;
			}
			case ESC_PROG_SET : {
				uint16_t id = command.ReadU16();
				int32_t value = (int32_t)command.ReadU32();
				std::vector< ESC* > escs = ESCProgSelection();
				bool ok = ( ESCProgState() == ESC::Ready and not escs.empty() );
				int32_t readback = 0;
				for ( ESC* esc : escs ) {
					esc->KeepAlive();
					ok = ok and esc->Set( id, value );
				}
				if ( not escs.empty() ) {
					for ( const ESC::Setting& s : escs[0]->Read() ) {
						if ( s.id == id ) {
							readback = s.value;
						}
					}
				}
				response.WriteU16( id );
				response.WriteU8( ok );
				response.WriteU32( (uint32_t)readback );
				do_response = true;
				break;
			}
			case ESC_PROG_WRITE : {
				if ( not acknowledged and ESCProgState() == ESC::Ready ) {
					for ( ESC* esc : ESCProgSelection() ) {
						esc->RequestWrite();
					}
				}
				response.WriteU8( ESCProgState() );
				do_response = true;
				break;
			}
			case ESC_PROG_END : {
				if ( not acknowledged ) {
					for ( ESC* esc : ESCProgSelection() ) {
						esc->RequestExit();
					}
				}
				response.WriteU8( ESCProgState() );
				do_response = true;
				break;
			}

			case VTX_GET_SETTINGS : {
				SmartAudio* vtx = mMain->config()->Object<SmartAudio>( "vtx" );
				gDebug() << "VTX_GET_SETTINGS, vtx : " << vtx;
				if ( vtx ) {
					response.WriteU8( uint8_t(vtx->getChannel()) );
					response.WriteU16( uint16_t(vtx->getFrequency()) );
					response.WriteU8( uint8_t(vtx->getPower()) );
					response.WriteU8( uint8_t(vtx->getPowerDbm()) );
					response.WriteU8( vtx->getPowerTable().size() );
					for ( auto v : vtx->getPowerTable() ) {
						response.WriteU8( v );
					}
				} else {
					response.WriteU8( 0xFF );
					response.WriteU16( 0xFFFF );
					response.WriteU8( 0xFF );
					response.WriteU8( 0xFF );
					response.WriteU8( 0 );
				}
				do_response = true;
				break;
			}
			case VTX_SET_POWER : {
				SmartAudio* vtx = mMain->config()->Object<SmartAudio>( "vtx" );
				if ( vtx ) {
					vtx->setPower( command.ReadU8() );
					response.WriteU8( uint8_t(vtx->getPower()) );
					response.WriteU8( uint8_t(vtx->getPowerDbm()) );
				} else {
					response.WriteU8( 0xFF );
					response.WriteU8( 0xFF );
				}
				do_response = true;
				break;
			}
			case VTX_SET_CHANNEL : {
				SmartAudio* vtx = mMain->config()->Object<SmartAudio>( "vtx" );
				if ( vtx ) {
					vtx->setChannel( command.ReadU8() );
					response.WriteU8( uint8_t(vtx->getChannel()) );
					response.WriteU16( uint16_t(vtx->getFrequency()) );
				} else {
					response.WriteU8( 0xFF );
					response.WriteU16( 0xFFFF );
				}
				do_response = true;
				break;
			}

			default: {
				printf( "Controller::run() WARNING : Unknown command 0x%08X\n", cmd );
				break;
			}
		}

		const auto& f = mEvents[cmd];
		if ( f ) {
			f(commandArg);
		}

		if ( do_response ) {
#ifdef SYSTEM_NAME_Linux
			mSendMutex.lock();
#endif
			mLink->Write( &response );
#ifdef SYSTEM_NAME_Linux
			mSendMutex.unlock();
#endif
		}
	}

	return true;
}


bool Controller::TelemetryRun()
{
	if ( !mLink or !mLink->isConnected() ) {
		usleep( 1000 * 10 );
		return true;
	}

	Packet telemetry;

	if ( mTelemetryCounter % 10 == 0 ) {
		telemetry.WriteU16( STABILIZER_FREQUENCY );
		telemetry.WriteU32( mMain->loopFrequency() );

		if ( mMain->frame() and mTelemetryFull ) {
			vector< Motor* >* motors = mMain->frame()->motors();
			if ( motors ) {
				telemetry.WriteU16( MOTORS_SPEED );
				telemetry.WriteU32( motors->size() );
				for ( Motor* m : *motors ) {
					telemetry.WriteFloat( m->speed() );
				}
			}
		}

#ifdef CAMERA
		if ( mMain->cameraType() != "" ) {
			telemetry.WriteU16( ERROR_CAMERA_MISSING );
		}
#endif
	}

	if ( mTelemetryCounter % 5 == 0 ) {
		if ( mMain->powerThread() ) {
			telemetry.WriteU16( VBAT );
			telemetry.WriteFloat( mMain->powerThread()->VBat() );

			telemetry.WriteU16( TOTAL_CURRENT );
			telemetry.WriteFloat( mMain->powerThread()->CurrentTotal() );

			telemetry.WriteU16( CURRENT_DRAW );
			telemetry.WriteFloat( mMain->powerThread()->CurrentDraw() );

			telemetry.WriteU16( BATTERY_LEVEL );
			telemetry.WriteFloat( mMain->powerThread()->BatteryLevel() );
		}

		telemetry.WriteU16( CPU_LOAD );
		telemetry.WriteU32( Board::CPULoad() );

		telemetry.WriteU16( CPU_TEMP );
		telemetry.WriteU32( Board::CPUTemp() );

		telemetry.WriteU16( RX_QUALITY );
		telemetry.WriteU32( mLink->RxQuality() );

		telemetry.WriteU16( RX_LEVEL );
		telemetry.WriteU32( mLink->RxLevel() );

	}

	FlightMetrics::Summary metrics;
	if ( mMain->stabilizer() and mMain->stabilizer()->metrics() and mMain->stabilizer()->metrics()->latest( &metrics, &mMetricsSequence ) ) {
		telemetry.WriteU16( FLIGHT_METRICS );
		telemetry.WriteU32( mMetricsSequence );
		telemetry.WriteU32( metrics.samples );
		telemetry.WriteU32( metrics.dropped );
		telemetry.WriteFloat( metrics.duration );
		for ( const Vector3f& v : { metrics.errorLow, metrics.errorMid, metrics.errorHigh, metrics.vibration, metrics.integral } ) {
			telemetry.WriteFloat( v.x );
			telemetry.WriteFloat( v.y );
			telemetry.WriteFloat( v.z );
		}
		telemetry.WriteFloat( metrics.saturated );
		telemetry.WriteFloat( metrics.thrust );
		if ( metrics.responseAxis != 0 ) {
			telemetry.WriteU16( EXCITATION_RESPONSE );
			telemetry.WriteU8( metrics.responseAxis );
			telemetry.WriteU8( (uint8_t)mMain->stabilizer()->excitationState() );
			telemetry.WriteU8( (uint8_t)metrics.response.cycles );
			telemetry.WriteU8( (uint8_t)metrics.response.rejected );
			telemetry.WriteFloat( metrics.response.amplitude );
			telemetry.WriteFloat( metrics.response.rise );
			telemetry.WriteFloat( metrics.response.overshoot );
			telemetry.WriteFloat( metrics.response.error );
			telemetry.WriteFloat( metrics.response.residual );
		}
	}

	if ( mTelemetryFull ) {
		if ( mMain->stabilizer() ) {
			telemetry.WriteU16( SET_THRUST );
			telemetry.WriteFloat( mMain->stabilizer()->thrust() );
		}

		if ( mMain->imu() ) {
			telemetry.WriteU16( ROLL_PITCH_YAW );
			telemetry.WriteFloat( mMain->imu()->RPY().x );
			telemetry.WriteFloat( mMain->imu()->RPY().y );
			telemetry.WriteFloat( mMain->imu()->RPY().z );

			telemetry.WriteU16( CURRENT_ACCELERATION );
			telemetry.WriteFloat( mMain->imu()->acceleration().xyz().length() );

			telemetry.WriteU16( ALTITUDE );
			telemetry.WriteFloat( mMain->imu()->altitude() );

			telemetry.WriteU16( RATES );
			telemetry.WriteFloat( mMain->imu()->rate().x );
			telemetry.WriteFloat( mMain->imu()->rate().y );
			telemetry.WriteFloat( mMain->imu()->rate().z );

			telemetry.WriteU16( GYRO );
			telemetry.WriteFloat( mMain->imu()->gyroscope().x );
			telemetry.WriteFloat( mMain->imu()->gyroscope().y );
			telemetry.WriteFloat( mMain->imu()->gyroscope().z );

			telemetry.WriteU16( ACCEL );
			telemetry.WriteFloat( mMain->imu()->acceleration().x );
			telemetry.WriteFloat( mMain->imu()->acceleration().y );
			telemetry.WriteFloat( mMain->imu()->acceleration().z );

			telemetry.WriteU16( MAGN );
			telemetry.WriteFloat( mMain->imu()->magnetometer().x );
			telemetry.WriteFloat( mMain->imu()->magnetometer().y );
			telemetry.WriteFloat( mMain->imu()->magnetometer().z );

			telemetry.WriteU16( GYRO_DTERM );
			telemetry.WriteFloat( mMain->stabilizer()->filteredRPYDerivative().x );
			telemetry.WriteFloat( mMain->stabilizer()->filteredRPYDerivative().y );
			telemetry.WriteFloat( mMain->stabilizer()->filteredRPYDerivative().z );

			Filter<Vector3f>* ratesFilter = mMain->imu()->ratesFilters();
			if ( ratesFilter ) {
				DynamicNotchFilter<Vector3f>* dnf = nullptr;
				dnf = dynamic_cast<typeof(dnf)>(ratesFilter);
				if ( dnf == nullptr ) {
					FilterChain<Vector3f>* chain = dynamic_cast<FilterChain<Vector3f>*>( ratesFilter );
					if ( chain ) {
						for ( auto f : chain->filters() ) {
							if (( dnf = dynamic_cast<typeof(dnf)>(f) )) {
								break;
							}
						}
					}
				}
				if ( dnf ) {
					const std::vector<Vector3f> data = dnf->dftOutput<float, 3>();
					telemetry.WriteU16( RATE_DNF_DFT );
					telemetry.WriteU16( data.size() * sizeof(Vector3f) );
					telemetry.Write( reinterpret_cast<const uint8_t*>(data.data()), data.size() * sizeof(Vector3f) );
				}
			}
		}
	}

#ifdef SYSTEM_NAME_Linux
	mSendMutex.lock();
#endif
	mLink->Write( &telemetry );
#ifdef SYSTEM_NAME_Linux
	mSendMutex.unlock();
#endif
// 	mTelemetryTick = Board::WaitTick( 1000000 / mTelemetryFrequency, mTelemetryTick );
	mTelemetryCounter++;
	return true;
}


uint32_t Controller::crc32( const uint8_t* buf, uint32_t len )
{
	uint32_t k = 0;
	uint32_t crc = 0;

	crc = ~crc;

	while ( len-- ) {
		crc ^= *buf++;
		for ( k = 0; k < 8; k++ ) {
			crc = ( crc & 1 ) ? ( (crc >> 1) ^ 0x82f63b78 ) : ( crc >> 1 );
		}
	}

	return ~crc;
}
