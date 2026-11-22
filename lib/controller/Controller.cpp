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
#include <fcntl.h>
#include <string.h>
#include <signal.h>
#include <math.h>
//#include <netinet/in.h>
//#include <netinet/tcp.h>
#include <stdio.h>
#include <iostream>
#include "Controller.h"
#include "ExternalSocket.h"
#include "RawWifi.h"
#include "Board.h"
#include "Debug.h"


Controller::Controller( Link* link, bool spectate )
	: ControllerBase( link )
	, Thread( "controller-tx" )
	, mPing( 0 )
	, mCalibrated( false )
	, mCalibrating( false )
	, mArmed( false )
	, mTotalCurrent( 0 )
	, mCurrentDraw( 0 )
	, mBatteryVoltage( 0 )
	, mBatteryLevel( 0 )
	, mCPULoad( 0 )
	, mCPUTemp( 0 )
	, mAltitude( 0.0f )
	, mThrust( 0.0f )
	, mControlRPY{ 0.0f, 0.0f, 0.0f }
	, mPIDsLoaded( false )
	, mDroneRxQuality( 0 )
	, mDroneRxLevel( 0 )
	, mNightMode( false )
	, mFlightMetrics{}
	, mExcitationResponse{}
	, mCameraMissing( false )
	, mUpdateFrequency( 100 )
	, mDroneConnected( false )
	, mSpectate( spectate )
	, mTickBase( Thread::GetTick() )
	, mPingTimer( 0 )
	, mTelemetryTimer( 0 )
	, mStatusTimer( 0 )
	, mDataTimer( 0 )
	, mMsCounter( 0 )
	, mMsCounter50( 0 )
	, mRequestAck( false )
	, mPauseControls( false )
	, mExternalSocket( nullptr )
	, mExternalMessageTick( 0 )
	, mBoardInfos( "" )
	, mSensorsInfos( "" )
	, mCamerasInfos( "" )
	, mConfigFile( "" )
	, mRecordingsList( "" )
	, mUpdateUploadValid( false )
	, mConfigUploadValid( false )
	, mTicks( 0 )
	, mSwitches{ 0 }
	, mVideoRecording( false )
	, mVideoWhiteBalance( "" )
	, mVideoExposureMode( "" )
	, mVideoIso( -1 )
	, mVideoShutterSpeed( -1 )
	, mAcceleration( 0.0f )
	, mLocalBatteryVoltage( 0 )
{
	mMode = Rate;
	memset( mSwitches, 0, sizeof( mSwitches ) );
	mESCProgReply = 0;
	mESCProgState = ESCSettings::Unknown;
	mESCProgStatus = { ESCSettings::Unknown, 0, 0, 0, false, 0, "" };
	mESCProgPage = 0;
	mESCProgSetOk = false;
	mESCProgSetValue = 0;

	memset( &mRollPID, 0, sizeof(mRollPID) );
	memset( &mPitchPID, 0, sizeof(mPitchPID) );
	memset( &mYawPID, 0, sizeof(mYawPID) );
	memset( &mOuterPID, 0, sizeof(mOuterPID) );
	memset( &mHorizonOffset, 0, sizeof(mHorizonOffset) );

	memset( &mControls, 0, sizeof(mControls) );

#ifndef WIN32
	signal( SIGPIPE, SIG_IGN );
#endif
	mRxThread = new HookThread<Controller>( "controller-rx", this, &Controller::RxRun );
	mRxThread->setPriority( 99, 1 );

	if ( spectate ) {
		Start();
		mRxThread->Start();
	} else {
		Start();
	}
}


Controller::~Controller()
{
	Stop();
	mRxThread->Stop();
	delete mExternalSocket;
}


void Controller::setUpdateFrequency( uint32_t freq_hz )
{
	mUpdateFrequency = freq_hz;
}


void Controller::OpenExternalSocket( const string& path )
{
	delete mExternalSocket;
	mExternalSocket = new ExternalSocket( path, [this]( const uint8_t* data, uint32_t size ) {
		if ( size >= 2 and data[0] == 0 and data[1] == 0 ) {
			std::lock_guard<std::mutex> lock( mExternalMessageMutex );
			mExternalMessage = string( (const char*)data + 2, size - 2 );
			mExternalMessageTick = Thread::GetTick();
			return;
		}
		mXferMutex.lock();
		mTxFrame.Write( data, size );
		mXferMutex.unlock();
	});
}


string Controller::externalMessage()
{
	std::lock_guard<std::mutex> lock( mExternalMessageMutex );
	if ( mExternalMessage.empty() or Thread::GetTick() - mExternalMessageTick > 10 * 1000000 ) {
		return "";
	}
	return mExternalMessage;
}


string Controller::debugOutput()
{
	string ret = "";

	mDebugMutex.lock();
	ret = mDebug;
	mDebug = "";
	mDebugMutex.unlock();

	return ret;
}


bool Controller::run()
{
	uint64_t ticks = Board::WaitTick( 1000000 / mUpdateFrequency, mTicks );
	float dt = ((float)( Thread::GetTick() - mTicks ) ) / 1000000.0f;
	mTicks = Thread::GetTick();
	uint64_t ticks0 = mTicks;

	if ( mLockState >= 1 ) {
		mLockState = 2;
		usleep( 1000 * 10 );
		return true;
	}

	if ( not mLink ) {
		usleep( 1000 * 500 );
		return true;
	}

	if ( not mLink->isConnected() ) {
		gDebug() << "Connecting...";
		mConnected = ( mLink->Connect() == 0 );
		if ( mConnected ) {
			setPriority( 99, 0 );
			gDebug() << "Ok !" << flush;
// 			uint32_t uid = htonl( 0x12345678 );
// 			mLink->Write( &uid, sizeof( uid ) );
		} else {
			gDebug() << "Nope !" << flush;
			usleep( 1000 * 250 );
		}

		return true;
	}

	// if ( not mDroneConnected ) {
	// 	return true;
	// }

	if ( mSpectate ) {
		mXferMutex.lock();
		if ( mTxFrame.data().size() > 0 ) {
			gDebug() << "Sending " << mTxFrame.data().size()*4 << " bytes";
			mLink->Write( &mTxFrame );
		}
		mTxFrame = Packet();
		mXferMutex.unlock();

		mTicks = Thread::GetTick();
		mMsCounter += ( mTicks - ticks0 );
		usleep( 1000 * 1000 / 100 );
		return true;
	}

	if ( not mPauseControls ) {
		uint32_t oldswitch[12];
		memcpy( oldswitch, mSwitches, sizeof(oldswitch) );
		for ( uint32_t i = 0; i < 12; i++ ) {
			bool on = ReadSwitch( i );
			if ( on and not mSwitches[i] ) {
				gDebug() << "Switch " << i << " on" << flush;
			} else if ( not on and mSwitches[i] ) {
				gDebug() << "Switch " << i << " off" << flush;
			}
			mSwitches[i] = on;
		}

		if ( mSwitches[1] and not oldswitch[1] ) {
			VideoTakePicture();
		}

		bool arm = mSwitches[9];
		if ( mSwitches[9] and not mArmed ) {
			arm = true;
			Arm();
		} else if ( not mSwitches[9] and mArmed ) {
			Disarm();
		}
		if ( mSwitches[5] and mMode != Stabilize ) {
			setMode( Stabilize );
		} else if ( not mSwitches[5] and mMode != Rate ) {
			setMode( Rate );
		}
		if ( mSwitches[6] and mNightMode == false ) {
			gDebug() << "set night mode";
			setNightMode( true );
		} else if ( not mSwitches[6] and mNightMode == true ) {
			setNightMode( false );
		}

		if ( mSwitches[10] and not mVideoRecording ) {
			gDebug() << "start recording";
			mXferMutex.lock();
			mTxFrame.WriteU16( VIDEO_START_RECORD );
			mXferMutex.unlock();
		} else if ( not mSwitches[10] and mVideoRecording ) {
			gDebug() << "stop recording";
			mXferMutex.lock();
			mTxFrame.WriteU16( VIDEO_STOP_RECORD );
			mXferMutex.unlock();
		}

		if ( mSwitches[11] and not mControls.control_smoothing ) {
			gDebug() << "Enable control smoothing";
		} else if ( not mSwitches[11] and mControls.control_smoothing ) {
			gDebug() << "Disable control smoothing";
		}
		mControls.control_smoothing = ( mSwitches[11] != 0 );

		float f_thrust = ReadThrust( dt );
		float f_yaw = ReadYaw( dt );
		float f_pitch = ReadPitch( dt );
		float f_roll = ReadRoll( dt );
		if ( f_thrust >= 0.0f and f_thrust <= 1.0f ) {
			if ( fabsf( f_thrust ) <= 0.01f ) {
				f_thrust = 0.0f;
			} else if ( f_thrust < 0.0f ) {
				f_thrust += 0.01f;
			} else if ( f_thrust > 0.0f ) {
				f_thrust -= 0.01f;
			}
			f_thrust *= 1.0f / ( 1.0f - 0.01f );
			mControls.thrust = (int16_t)( max( 0, min( 511, (int32_t)( f_thrust * 511.0f ) ) ) );
		}
		if ( f_yaw >= -1.0f and f_yaw <= 1.0f ) {
			if ( fabsf( f_yaw ) <= 0.01f ) {
				f_yaw = 0.0f;
			} else if ( f_yaw < 0.0f ) {
				f_yaw += 0.01f;
			} else if ( f_yaw > 0.0f ) {
				f_yaw -= 0.01f;
			}
			f_yaw *= 1.0f / ( 1.0f - 0.01f );
			mControls.yaw = (int16_t)( max( -511, min( 511, (int32_t)( f_yaw * 511.0f ) ) ) );
		}
		if ( f_pitch >= -1.0f and f_pitch <= 1.0f ) {
			if ( fabsf( f_pitch ) <= 0.01f ) {
				f_pitch = 0.0f;
			} else if ( f_pitch < 0.0f ) {
				f_pitch += 0.01f;
			} else if ( f_pitch > 0.0f ) {
				f_pitch -= 0.01f;
			}
			f_pitch *= 1.0f / ( 1.0f - 0.01f );
			mControls.pitch = (int16_t)( max( -511, min( 511, (int32_t)( f_pitch * 511.0f ) ) ) );
		}
		if ( f_roll >= -1.0f and f_roll <= 1.0f ) {
			if ( fabsf( f_roll ) <= 0.01f ) {
				f_roll = 0.0f;
			} else if ( f_roll < 0.0f ) {
				f_roll += 0.01f;
			} else if ( f_roll > 0.0f ) {
				f_roll -= 0.01f;
			}
			f_roll *= 1.0f / ( 1.0f - 0.01f );
			mControls.roll = (int16_t)( max( -511, min( 511, (int32_t)( f_roll * 511.0f ) ) ) );
		}
		// gTrace() << "Controls : " << f_thrust << ", " << f_yaw << ", " << f_pitch << ", " << f_roll << "\n";
		// gTrace() << "Controls : " << mControls.thrust << ", " << mControls.yaw << ", " << mControls.pitch << ", " << mControls.roll;
		mControls.arm = arm;
		mXferMutex.lock();
		mTxFrame.WriteU8( CONTROLS );
		mTxFrame.Write( (uint8_t*)&mControls, sizeof(mControls) );
		mXferMutex.unlock();
	} else {
		// Always allow to disarm
		if ( not mSwitches[9] and mArmed ) {
			Disarm();
			mControls.arm = false;
			mXferMutex.lock();
			mTxFrame.WriteU8( CONTROLS );
			mTxFrame.Write( (uint8_t*)&mControls, sizeof(mControls) );
			mXferMutex.unlock();
		}
	}

	if ( Thread::GetTick() - mPingTimer >= 250000 ) {
		uint64_t ticks = Thread::GetTick();
		mXferMutex.lock();
		mTxFrame.WriteU8( PING );
		mTxFrame.WriteU16( (uint16_t)( ( ticks / 1000 ) & 0x0000FFFFL ) );
		mTxFrame.WriteU16( mPing ); // Report current ping to drone
		mXferMutex.unlock();
		mPingTimer = Thread::GetTick();
	}

	if ( Thread::GetTick() - mTelemetryTimer >= 1000000 ) {
		mXferMutex.lock();
		mTxFrame.WriteU8( TELEMETRY );
		mXferMutex.unlock();
		mTelemetryTimer = Thread::GetTick();
	}

	if ( Thread::GetTick() - mStatusTimer >= 1500000 ) {
		mXferMutex.lock();
		mTxFrame.WriteU8( STATUS );
		mXferMutex.unlock();
		if ( not mRxThread->running() ) {
			mRxThread->Start();
			usleep( 1000 * 1000 );
			mXferMutex.lock();
			// mTxFrame.WriteU8( CONNECT );
			mTxFrame.WriteU16( ROLL_PID_FACTORS );
			mTxFrame.WriteU16( PITCH_PID_FACTORS );
			mTxFrame.WriteU16( YAW_PID_FACTORS );
			mTxFrame.WriteU16( OUTER_PID_FACTORS );
			mTxFrame.WriteU16( HORIZON_OFFSET );
			mTxFrame.WriteU16( VTX_GET_SETTINGS );
			mXferMutex.unlock();
		}
/*
		if ( mUsername.length() == 0 ) {
			mXferMutex.lock();
			mTxFrame.WriteU16( GET_USERNAME );
			mXferMutex.unlock();
		}
*/
		mStatusTimer = Thread::GetTick();
	}

	mXferMutex.lock();
	if ( mTxFrame.data().size() > 0 ) {
		mLink->Write( &mTxFrame );
	}
	mTxFrame = Packet();
	mXferMutex.unlock();

	mMsCounter += ( Thread::GetTick() - ticks0 );
	return true;
}


bool Controller::RxRun()
{
	if ( mSpectate and not mLink->isConnected() ) {
		gDebug() << "Connecting..." << flush;
		mConnected = ( mLink->Connect() == 0 );
		if ( mConnected ) {
			gDebug() << "Ok !" << flush;
		} else {
			gDebug() << "Nope !" << flush;
			usleep( 1000 * 250 );
		}
		return true;
	}

	Packet telemetry;
	int rret = 0;
	if ( ( rret = mLink->Read( &telemetry ) ) <= 0 ) {
		gDebug() << "Controller Link read error : " << rret;
		usleep( 500 );
		return true;
	}
	if ( mExternalSocket ) {
		mExternalSocket->Broadcast( telemetry.data() );
	}

    auto ReadCmd = []( Packet* telemetry, Cmd* cmd ) {
		uint8_t part1 = 0;
		uint8_t part2 = 0;
		if ( telemetry->ReadU8( &part1 ) == sizeof(uint8_t) ) {
			if ( ( part1 & SHORT_COMMAND ) == SHORT_COMMAND ) {
				*cmd = (Cmd)part1;
				return (int)sizeof(uint8_t);
			}
			if ( telemetry->ReadU8( &part2 ) == sizeof(uint8_t) ) {
				*cmd = (Cmd)ntohs( ( ((uint16_t)part2) << 8 ) | part1 );
				return (int)sizeof(uint16_t);
			}
		}
		return 0;
	};

	Cmd cmd = (Cmd)0;
	bool acknowledged = false;
	while ( ReadCmd( &telemetry, &cmd ) > 0 ) {
// 		if ( cmd != PING and cmd != TELEMETRY and cmd != CONTROLS and cmd != STATUS ) {
			gTrace() << "Received command (" << hex << (int)cmd << dec << ") : " << mCommandsNames[(cmd)];
// 		}

		acknowledged = false;
		if ( ( cmd & ACK_ID ) == ACK_ID ) {
			uint16_t id = cmd & ~ACK_ID;
			gDebug() << "Received ACK with ID " << id;
			if ( id == mRXAckID ) {
				acknowledged = true;
			}
			mRXAckID = id;
			continue;
		}

		switch( cmd ) {
			case UNKNOWN : {
				break;
			}
			// case CONNECT : {
			// 	printf( "received CONNECT\n" );
			// 	mDroneConnected = true;
			// 	if ( not mSpectate ) {
			// 		mXferMutex.lock();
			// 		mTxFrame.WriteU8( CONNECT );
			// 		mTxFrame.WriteU16( ROLL_PID_FACTORS );
			// 		mTxFrame.WriteU16( PITCH_PID_FACTORS );
			// 		mTxFrame.WriteU16( YAW_PID_FACTORS );
			// 		mTxFrame.WriteU16( OUTER_PID_FACTORS );
			// 		mTxFrame.WriteU16( HORIZON_OFFSET );
			// 		mTxFrame.WriteU16( VTX_GET_SETTINGS );
			// 			printf( "\n\n\nVTX_GET_SETTINGS sent\n" );
			// 		mXferMutex.unlock();
			// 	}
			// 	break;
			// }
			case PING : {
				uint32_t ret = telemetry.ReadU16();
				uint32_t reported_ping = telemetry.ReadU16();
				uint32_t curr = (uint32_t)( (Thread::GetTick() / 1000) & 0x0000FFFFL );
				mPing = curr - ret;
				if ( mSpectate ) {
					mPing = reported_ping;
				}
				mConnectionEstablished = true;
				break;
			}
			case STATUS : {
				uint32_t status = 0;
				if ( telemetry.ReadU32( &status ) == sizeof(uint32_t) ) {
					mArmed = status & STATUS_ARMED;
					mCalibrated = status & STATUS_CALIBRATED;
					mCalibrating = status & STATUS_CALIBRATING;
					// mNightMode = status & STATUS_NIGHTMODE;
				}
				break;
			}
			case TELEMETRY : {
				Telemetry data;
				memset( &data, 0, sizeof(data) );
				telemetry.Read( (uint8_t*)&data, sizeof(data) );
				mBatteryVoltage = (float)(data.battery_voltage) / 100.0f;
				mTotalCurrent = (float)data.total_current;
				mCurrentDraw = (float)data.current_draw / 10.0f;
				mBatteryLevel = (float)(data.battery_level) / 100.0f;
				mCPULoad = data.cpu_load;
				mCPUTemp = data.cpu_temp;
				mDroneRxQuality = max( 0, min( 100, (int)data.rx_quality ) );
				mDroneRxLevel = max( -127, min( 127, (int)data.rx_level ) );
				break;
			}
			case DEBUG_OUTPUT : {
				mDebugMutex.lock();
				string str = telemetry.ReadString();
				gDebug() << str << flush;
				mDebug += str;
				mDebugMutex.unlock();
				break;
			}
			case CALIBRATE : {
				uint32_t value = telemetry.ReadU32();
				if ( value == 0 ) {
					mCalibrated = true;
					gDebug() << "Calibration success" << flush;
				} else if ( value == 2 ) {
					// This value is regularily sent to tell that the drone is still calibrated
					mCalibrated = true;
				} else if ( value == 3 ) {
					// This value is regularily sent to tell that the drone is not calibrated
					mCalibrated = false;
				} else {
					gDebug() << "WARNING : Calibration failed !" << flush;
				}
				break;
			}
			case CALIBRATING : {
				mCalibrating = telemetry.ReadU32();
				break;
			}
			case ARM : {
				mArmed = telemetry.ReadU32();
				break;
			}
			case DISARM : {
				mArmed = telemetry.ReadU32();
				break;
			}
			case RESET_BATTERY : {
				uint32_t unused = telemetry.ReadU32();
				(void)unused;
				break;
			}

			case GET_BOARD_INFOS : {
				mBoardInfos = telemetry.ReadString();
				break;
			}
			case GET_SENSORS_INFOS : {
				mSensorsInfos = telemetry.ReadString();
				break;
			}
			case GET_CAMERAS_INFOS : {
				mCamerasInfos = telemetry.ReadString();
				break;
			}
			case GET_CONFIG_FILE : {
				uint32_t crc = telemetry.ReadU32();
				string content = telemetry.ReadString();
				if ( crc32( (uint8_t*)content.c_str(), content.length() ) == crc ) {
					mConfigFile = content;
				} else {
					gDebug() << "Received broken config flie, retrying..." << flush;
					mConfigFile = "";
				}
				break;
			}
			case SET_CONFIG_FILE : {
				gDebug() << "SET_CONFIG_FILE";
				mConfigUploadValid = ( telemetry.ReadU32() == 0 );
				break;
			}
			case UPDATE_UPLOAD_DATA : {
				bool ok = ( telemetry.ReadU32() == 1 );
				gDebug() << "UPDATE_UPLOAD_DATA : " << ok << "" << flush;
				mUpdateUploadValid = ok;
				break;
			}

			case VBAT : {
				mBatteryVoltage = telemetry.ReadFloat();
				break;
			}
			case TOTAL_CURRENT : {
				uint32_t value = (uint32_t)( telemetry.ReadFloat() * 1000.0f );
				if ( value < 1000000 ) {
					mTotalCurrent = value;
				}
				break;
			}
			case CURRENT_DRAW : {
				mCurrentDraw = telemetry.ReadFloat();
				break;
			}
			case BATTERY_LEVEL : {
				float level = 0.0f;
				if ( telemetry.ReadFloat( &level ) == sizeof(float) ) {
					mBatteryLevel = level;
				}
				break;
			}
			case CPU_LOAD : {
				mCPULoad = telemetry.ReadU32();
				break;
			}
			case CPU_TEMP : {
				mCPUTemp = telemetry.ReadU32();
				break;
			}
			case RX_QUALITY : {
				uint32_t value = 0;
				if ( telemetry.ReadU32( &value ) == sizeof(uint32_t) ) {
					mDroneRxQuality = value;
				}
				break;
			}
			case RX_LEVEL : {
				uint32_t value = 0;
				if ( telemetry.ReadU32( &value ) == sizeof(uint32_t) ) {
					mDroneRxLevel = (int32_t)value;
				}
				break;
			}
			case FLIGHT_METRICS : {
				FlightMetrics m;
				m.sequence = telemetry.ReadU32();
				m.samples = telemetry.ReadU32();
				m.dropped = telemetry.ReadU32();
				m.duration = telemetry.ReadFloat();
				for ( vec3* v : { &m.errorLow, &m.errorMid, &m.errorHigh, &m.vibration, &m.integral } ) {
					v->x = telemetry.ReadFloat();
					v->y = telemetry.ReadFloat();
					v->z = telemetry.ReadFloat();
				}
				m.saturated = telemetry.ReadFloat();
				m.thrust = telemetry.ReadFloat();
				mFlightMetrics = m;
				break;
			}
			case EXCITATION_RESPONSE : {
				ExcitationResponse r;
				r.axis = telemetry.ReadU8();
				r.state = telemetry.ReadU8();
				r.cycles = telemetry.ReadU8();
				r.rejected = telemetry.ReadU8();
				r.amplitude = telemetry.ReadFloat();
				r.rise = telemetry.ReadFloat();
				r.overshoot = telemetry.ReadFloat();
				r.error = telemetry.ReadFloat();
				r.residual = telemetry.ReadFloat();
				mExcitationResponse = r;
				break;
			}
			case SET_EXCITATION : {
				(void)telemetry.ReadU8();
				(void)telemetry.ReadU8();
				for ( int i = 0; i < 4; i++ ) {
					(void)telemetry.ReadFloat();
				}
				break;
			}
			case STABILIZER_FREQUENCY : {
				uint32_t value = 0;
				if ( telemetry.ReadU32( &value ) == sizeof(uint32_t) ) {
					mStabilizerFrequency = value;
				}
				break;
			}
			case MOTORS_SPEED: {
				uint32_t size = telemetry.ReadU32();
				mMotorsSpeed.clear();
				for ( uint32_t i = 0; i < size; i++ ) {
// 					mMotorsSpeed.push_back( telemetry.ReadFloat() );
					(void)telemetry.ReadFloat();
				}
				break;
			}

			case ROLL_PID_FACTORS : {
				mRollPID.x = telemetry.ReadFloat();
				mRollPID.y = telemetry.ReadFloat();
				mRollPID.z = telemetry.ReadFloat();
				mPIDsLoaded = true;
				break;
			}
			case PITCH_PID_FACTORS : {
				mPitchPID.x = telemetry.ReadFloat();
				mPitchPID.y = telemetry.ReadFloat();
				mPitchPID.z = telemetry.ReadFloat();
				mPIDsLoaded = true;
				break;
			}
			case YAW_PID_FACTORS : {
				mYawPID.x = telemetry.ReadFloat();
				mYawPID.y = telemetry.ReadFloat();
				mYawPID.z = telemetry.ReadFloat();
				mPIDsLoaded = true;
				break;
			}
			case OUTER_PID_FACTORS : {
				mOuterPID.x = telemetry.ReadFloat();
				mOuterPID.y = telemetry.ReadFloat();
				mOuterPID.z = telemetry.ReadFloat();
				mPIDsLoaded = true;
				break;
			}
			case HORIZON_OFFSET : {
				mHorizonOffset.x = telemetry.ReadFloat();
				mHorizonOffset.y = telemetry.ReadFloat();
				break;
			}
			case SET_ROLL_PID_P : {
				mRollPID.x = telemetry.ReadFloat();
				break;
			}
			case SET_ROLL_PID_I : {
				mRollPID.y = telemetry.ReadFloat();
				break;
			}
			case SET_ROLL_PID_D : {
				mRollPID.z = telemetry.ReadFloat();
				break;
			}
			case SET_PITCH_PID_P : {
				mPitchPID.x = telemetry.ReadFloat();
				break;
			}
			case SET_PITCH_PID_I : {
				mPitchPID.y = telemetry.ReadFloat();
				break;
			}
			case SET_PITCH_PID_D : {
				mPitchPID.z = telemetry.ReadFloat();
				break;
			}
			case SET_YAW_PID_P : {
				mYawPID.x = telemetry.ReadFloat();
				break;
			}
			case SET_YAW_PID_I : {
				mYawPID.y = telemetry.ReadFloat();
				break;
			}
			case SET_YAW_PID_D : {
				mYawPID.z = telemetry.ReadFloat();
				break;
			}
			case SET_OUTER_PID_P : {
				mOuterPID.x = telemetry.ReadFloat();
				break;
			}
			case SET_OUTER_PID_I : {
				mOuterPID.y = telemetry.ReadFloat();
				break;
			}
			case SET_OUTER_PID_D : {
				mOuterPID.z = telemetry.ReadFloat();
				break;
			}
			case SET_HORIZON_OFFSET : {
				mHorizonOffset.x = telemetry.ReadFloat();
				mHorizonOffset.y = telemetry.ReadFloat();
				break;
			}

			case SET_THRUST : {
				float value = telemetry.ReadFloat();
				if ( mSpectate ) {
					mThrust = value;
				}
				break;
			}

			case ROLL_PITCH_YAW : {
				mRPY.x = telemetry.ReadFloat();
				mRPY.y = telemetry.ReadFloat();
				mRPY.z = telemetry.ReadFloat();
				vec4 rpy;
				rpy.x = mRPY.x;
				rpy.y = mRPY.y;
				rpy.z = mRPY.z;
				rpy.w = (double)( Thread::GetTick() - mTickBase ) / 1000000.0;
				mHistoryMutex.lock();
				mRPYHistory.emplace_back( rpy );
				if ( mRPYHistory.size() > 2048 ) {
					mRPYHistory.pop_front();
				}
				mHistoryMutex.unlock();
				break;
			}
			case GYRO : {
				vec4 gyro;
				gyro.x = telemetry.ReadFloat();
				gyro.y = telemetry.ReadFloat();
				gyro.z = telemetry.ReadFloat();
				gyro.w = (double)( Thread::GetTick() - mTickBase ) / 1000000.0;
				mHistoryMutex.lock();
				mGyroscopeHistory.emplace_back( gyro );
				if ( mGyroscopeHistory.size() > 2048 ) {
					mGyroscopeHistory.pop_front();
				}
				mHistoryMutex.unlock();
				break;
			}
			case RATES : {
				vec4 rates;
				rates.x = telemetry.ReadFloat();
				rates.y = telemetry.ReadFloat();
				rates.z = telemetry.ReadFloat();
				rates.w = (double)( Thread::GetTick() - mTickBase ) / 1000000.0;
				mHistoryMutex.lock();
				mRatesHistory.emplace_back( rates );
				if ( mRatesHistory.size() > 2048 ) {
					mRatesHistory.pop_front();
				}
				mHistoryMutex.unlock();
				break;
			}
			case GYRO_DTERM : {
				vec4 rates_dterm;
				rates_dterm.x = telemetry.ReadFloat();
				rates_dterm.y = telemetry.ReadFloat();
				rates_dterm.z = telemetry.ReadFloat();
				rates_dterm.w = (double)( Thread::GetTick() - mTickBase ) / 1000000.0;
				mHistoryMutex.lock();
				mRatesDerivativeHistory.emplace_back( rates_dterm );
				if ( mRatesDerivativeHistory.size() > 2048 ) {
					mRatesDerivativeHistory.pop_front();
				}
				mHistoryMutex.unlock();
				break;
			}
			case ACCEL : {
				vec4 accel;
				accel.x = telemetry.ReadFloat();
				accel.y = telemetry.ReadFloat();
				accel.z = telemetry.ReadFloat();
				accel.w = (double)( Thread::GetTick() - mTickBase ) / 1000000.0;
				mHistoryMutex.lock();
				mAccelerationHistory.emplace_back( accel );
				if ( mAccelerationHistory.size() > 2048 ) {
					mAccelerationHistory.pop_front();
				}
				mHistoryMutex.unlock();
				break;
			}
			case MAGN : {
				vec4 magn;
				magn.x = telemetry.ReadFloat();
				magn.y = telemetry.ReadFloat();
				magn.z = telemetry.ReadFloat();
				magn.w = (double)( Thread::GetTick() - mTickBase ) / 1000000.0;
				mHistoryMutex.lock();
				mMagnetometerHistory.emplace_back( magn );
				if ( mMagnetometerHistory.size() > 4096 ) {
					mMagnetometerHistory.pop_front();
				}
				mHistoryMutex.unlock();
				break;
			}
			case CURRENT_ACCELERATION : {
				mAcceleration = telemetry.ReadFloat();
				break;
			}
			case ALTITUDE : {
				vec2 alt;
				alt.x = mAltitude;
				alt.y = (double)( Thread::GetTick() - mTickBase ) / 1000000.0;
				mHistoryMutex.lock();
				mAltitude = telemetry.ReadFloat();
				mAltitudeHistory.emplace_back( alt );
				if ( mAltitudeHistory.size() > 4096 ) {
					mAltitudeHistory.pop_front();
				}
				mHistoryMutex.unlock();
				break;
			}
			case RATE_DNF_DFT : {
				uint16_t size = telemetry.ReadU16();
				vec4* data = new vec4[size / sizeof(vec4)];
				telemetry.Read( reinterpret_cast<uint8_t*>(data), size );
				mHistoryMutex.lock();
				mDnfDft.clear();
				for ( uint16_t i = 0; i < size / sizeof(vec4); i++ ) {
					vec4 v = data[i];
					v.w = i;
					// v.w = i * 4000 / 512;
					// v.w = i * 4000 / 512;
					// v.w = 2 * i * 4000 / 512;
					mDnfDft.push_back( v );
				}
				mHistoryMutex.unlock();
				delete[] data;
				break;
			}
			case SET_MODE : {
				mMode = (Mode)telemetry.ReadU32();
				break;
			}

			case VIDEO_WHITE_BALANCE : {
				mVideoWhiteBalance = telemetry.ReadString();
				break;
			}
			case VIDEO_LOCK_WHITE_BALANCE : {
				mVideoWhiteBalance = telemetry.ReadString();
				break;
			}
			case VIDEO_ISO : {
				mVideoIso = (int32_t)telemetry.ReadU32();
				break;
			}
			case VIDEO_EXPOSURE_MODE : {
				mVideoExposureMode = telemetry.ReadString();
				break;
			}
			case VIDEO_SHUTTER_SPEED : {
				mVideoShutterSpeed = (int32_t)telemetry.ReadU32();
				break;
			}
			case VIDEO_LENS_SHADER : {
				mCameraLensShaderR.base = telemetry.ReadU8();
				mCameraLensShaderR.radius = telemetry.ReadU8();
				mCameraLensShaderR.strength = telemetry.ReadU8();
				mCameraLensShaderG.base = telemetry.ReadU8();
				mCameraLensShaderG.radius = telemetry.ReadU8();
				mCameraLensShaderG.strength = telemetry.ReadU8();
				mCameraLensShaderB.base = telemetry.ReadU8();
				mCameraLensShaderB.radius = telemetry.ReadU8();
				mCameraLensShaderB.strength = telemetry.ReadU8();
				break;
			}
			case VIDEO_START_RECORD : {
				mVideoRecording = telemetry.ReadU32();
				break;
			}
			case VIDEO_STOP_RECORD : {
				mVideoRecording = telemetry.ReadU32();
				break;
			}
			case VIDEO_NIGHT_MODE : {
				uint32_t night = telemetry.ReadU32();
				if ( night != mNightMode ) {
					mNightMode = night;
					gDebug() << "Video switched to " << ( mNightMode ? "night" : "day" ) << " mode";
				}
				break;
			}
			case GET_RECORDINGS_LIST : {
				uint32_t crc = telemetry.ReadU32();
				string content = telemetry.ReadString();
				if ( crc32( (uint8_t*)content.c_str(), content.length() ) == crc ) {
					mRecordingsList = content;
				} else {
					gDebug() << "Received broken recordings list, retrying...";
					mRecordingsList = "broken";
				}
				break;
			}

			case GET_USERNAME : {
				mUsername = telemetry.ReadString();
				break;
			}

			case VTX_GET_SETTINGS : {
				mVTXChannel = int8_t(telemetry.ReadU8());
				mVTXFrequency = int16_t(telemetry.ReadU16());
				mVTXPower = int8_t(telemetry.ReadU8());
				mVTXPowerDbm = int8_t(telemetry.ReadU8());
				printf( "\n\n\nVTX_GET_SETTINGS : %d\n", mVTXChannel );
				uint8_t table_count = telemetry.ReadU8();
				std::vector<int32_t> powerTable;
				if ( table_count > 0 ) {
					for ( uint8_t i = 0; i < table_count; i++ ) {
						powerTable.push_back( telemetry.ReadU8() );
					}
					mVTXPowerTable = powerTable;
				}
				break;
			}
			case VTX_SET_POWER : {
				mVTXPower = int8_t(telemetry.ReadU8());
				mVTXPowerDbm = int8_t(telemetry.ReadU8());
				break;
			}
			case VTX_SET_CHANNEL : {
				mVTXChannel = int8_t(telemetry.ReadU8());
				mVTXFrequency = int16_t(telemetry.ReadU16());
				break;
			}

			case ESC_PROG_START :
			case ESC_PROG_WRITE :
			case ESC_PROG_END : {
				mESCProgState = (ESCSettings::State)telemetry.ReadU8();
				mESCProgReply = cmd;
				break;
			}
			case ESC_PROG_STATUS : {
				ESCProgStatus status;
				status.state = (ESCSettings::State)telemetry.ReadU8();
				status.available = telemetry.ReadU8();
				status.selected = telemetry.ReadU8();
				status.ready = telemetry.ReadU8();
				status.differs = telemetry.ReadU8() != 0;
				status.count = telemetry.ReadU8();
				status.firmware = telemetry.ReadString();
				mESCProgStatus = status;
				mESCProgState = status.state;
				mESCProgReply = cmd;
				break;
			}
			case ESC_PROG_READ : {
				std::lock_guard< std::mutex > lock( mESCProgMutex );
				mESCProgPage = telemetry.ReadU8();
				uint8_t count = telemetry.ReadU8();
				mESCProgPageSettings.clear();
				for ( uint8_t i = 0; i < count; i++ ) {
					ESCSettings::Setting s;
					s.id = telemetry.ReadU16();
					s.value = (int32_t)telemetry.ReadU32();
					s.min = (int32_t)telemetry.ReadU32();
					s.max = (int32_t)telemetry.ReadU32();
					mESCProgPageSettings.push_back( s );
				}
				mESCProgReply = cmd;
				break;
			}
			case ESC_PROG_SET : {
				telemetry.ReadU16();
				mESCProgSetOk = telemetry.ReadU8() != 0;
				mESCProgSetValue = (int32_t)telemetry.ReadU32();
				mESCProgReply = cmd;
				break;
			}

			// Errors
			case ERROR_CAMERA_MISSING : {
				mCameraMissing = true;
				break;
			}

			default :
				gDebug() << "WARNING : Received unknown command (" << (uint16_t)cmd << ") !" << flush;
				break;
		}
	}

	return true;
}


void Controller::LockTX()
{
	mLockState = 1;
	while ( mLockState != 2 ) {
		usleep( 1000 );
	}
}


void Controller::UnlockTX()
{
	mLockState = 0;
}


void Controller::Calibrate()
{
	gDebug() << "Controller::Calibrate()";

	if ( !mLink || !isConnected() ) {
		return;
	}

	mPauseControls = true;

	struct {
		uint32_t cmd = 0;
		uint32_t full_recalibration = 0;
		float current_altitude = 0.0f;
	} calibrate_cmd;
	calibrate_cmd.cmd = htonl( CALIBRATE );
	mCalibrated = false;
	mCalibrating = false;
	while ( not mCalibrating and not mCalibrated ) {
		mXferMutex.lock();
		mTxFrame.Write( (uint8_t*)&calibrate_cmd, sizeof( calibrate_cmd ) );
		mXferMutex.unlock();
		usleep( 50 * 1000 );
		if ( not mCalibrating and not mCalibrated ) {
			usleep( 1000 * 250 );
		}
	}

	mPauseControls = false;
}


void Controller::CalibrateAll()
{
	gDebug() << "Controller::CalibrateAll()";

	if ( !mLink || !isConnected() ) {
		return;
	}

	mPauseControls = true;

	struct {
		uint32_t cmd = 0;
		uint32_t full_recalibration = 1;
		float current_altitude = 0.0f;
	} calibrate_cmd;
	calibrate_cmd.cmd = htonl( CALIBRATE );
	mXferMutex.lock();
	mTxFrame.Write( (uint8_t*)&calibrate_cmd, sizeof( calibrate_cmd ) );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::CalibrateESCs()
{
	if ( !mLink || !isConnected() ) {
		return;
	}

	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( CALIBRATE_ESCS );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::setFullTelemetry( bool fullt )
{
	mPauseControls = true;

	mXferMutex.lock();
	for ( uint32_t retries = 0; retries < 8; retries++ ) {
		mTxFrame.WriteU16( SET_FULL_TELEMETRY );
		mTxFrame.WriteU32( fullt );
	}
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::Arm()
{
/*
	if ( mCalibrated == false ) {
		return;
	}
	mXferMutex.lock();
	for ( uint32_t retries = 0; retries < 1; retries++ ) {
		mTxFrame.WriteU16( ARM );
	}
	mXferMutex.unlock();
*/
}


void Controller::Disarm()
{
/*
	mXferMutex.lock();
	for ( uint32_t retries = 0; retries < 1; retries++ ) {
		mTxFrame.WriteU16( DISARM );
	}
	mThrust = 0.0f;
	mXferMutex.unlock();
*/
}


void Controller::ResetBattery()
{
	mPauseControls = true;

	mXferMutex.lock();
	for ( uint32_t retries = 0; retries < 1; retries++ ) {
		mTxFrame.WriteU16( RESET_BATTERY );
		mTxFrame.WriteU32( 0U );
	}
	mXferMutex.unlock();

	mPauseControls = false;
}


string Controller::getBoardInfos()
{
	mPauseControls = true;

	// Wait for data to be filled by RX Thread (RxRun())
	while ( mBoardInfos.length() == 0 ) {
		mXferMutex.lock();
		for ( uint32_t retries = 0; retries < 1; retries++ ) {
			mTxFrame.WriteU16( GET_BOARD_INFOS );
		}
		mXferMutex.unlock();
		usleep( 1000 * 250 );
	}

	mPauseControls = false;
	return mBoardInfos;
}


string Controller::getSensorsInfos()
{
	mPauseControls = true;

	// Wait for data to be filled by RX Thread (RxRun())
	while ( mSensorsInfos.length() == 0 ) {
		mXferMutex.lock();
		for ( uint32_t retries = 0; retries < 1; retries++ ) {
			mTxFrame.WriteU16( GET_SENSORS_INFOS );
		}
		mXferMutex.unlock();
		usleep( 1000 * 250 );
	}

	mPauseControls = false;
	return mSensorsInfos;
}


string Controller::getCamerasInfos()
{
	mPauseControls = true;

	// Wait for data to be filled by RX Thread (RxRun())
	while ( mCamerasInfos.length() == 0 ) {
		mXferMutex.lock();
		for ( uint32_t retries = 0; retries < 1; retries++ ) {
			mTxFrame.WriteU16( GET_CAMERAS_INFOS );
		}
		mXferMutex.unlock();
		usleep( 1000 * 250 );
	}

	mPauseControls = false;
	return mCamerasInfos;
}


string Controller::getConfigFile()
{
	mPauseControls = true;

	mConfigFile = "";

	// Wait for data to be filled by RX Thread (RxRun())
	while ( mConfigFile.length() == 0 ) {
		mXferMutex.lock();
		mTxFrame.WriteU16( GET_CONFIG_FILE );
		mXferMutex.unlock();
		usleep( 1000 * 250 );
	}

	mPauseControls = false;
	return mConfigFile;
}


void Controller::setConfigFile( const string& content )
{
	mPauseControls = true;

	gDebug() << "setConfigFile..." << flush;
	Packet packet( SET_CONFIG_FILE );
	packet.WriteU32( crc32( (uint8_t*)content.c_str(), content.length() ) );
	packet.WriteString( content );

	mConfigUploadValid = false;
	while ( not mConfigUploadValid ) {
		mXferMutex.lock();
// 		mTxFrame.WriteU16( SET_CONFIG_FILE );
// 		mTxFrame.WriteString( content );
		gDebug() << "Sending " << packet.data().size()*4 << " bytes";
		mLink->Write( &packet );
		mXferMutex.unlock();
		usleep( 1000 * 250 );
	};
	mConfigFile = "";
	gDebug() << "setConfigFile ok" << flush;

	mPauseControls = false;
}


void Controller::UploadUpdateInit()
{
	mPauseControls = true;

	Packet init( UPDATE_UPLOAD_INIT );
	for ( uint32_t retries = 0; retries < 8; retries++ ) {
		mXferMutex.lock();
		mLink->Write( &init );
		mXferMutex.unlock();
		usleep( 1000 * 50 );
	}

	mPauseControls = false;
}


void Controller::UploadUpdateData( const uint8_t* buf, uint32_t offset, uint32_t size )
{
	mPauseControls = true;

	Packet packet( UPDATE_UPLOAD_DATA );
	packet.WriteU32( crc32( buf, size ) );
	packet.WriteU32( offset );
	packet.WriteU32( offset );
	packet.WriteU32( size );
	packet.WriteU32( size );
	packet.Write( buf, size );


	mUpdateUploadValid = false;
	mXferMutex.lock();
	int retries = 1;
	mLink->retriesCount();
	mLink->setRetriesCount( 1 );
	do {
		mLink->Write( &packet );
		usleep( 1000 * 50 );
		if ( not mUpdateUploadValid ) {
			gDebug() << "Broken data received, retrying..." << flush;
			usleep( 1000 * 10 );
		}
	} while ( not mUpdateUploadValid );

	mLink->setRetriesCount( retries );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::UploadUpdateProcess( const uint8_t* buf, uint32_t size )
{
	mPauseControls = true;

	Packet process( UPDATE_UPLOAD_PROCESS );
	process.WriteU32( crc32( buf, size ) );
	for ( uint32_t retries = 0; retries < 8; retries++ ) {
		mXferMutex.lock();
		mLink->Write( &process );
		mXferMutex.unlock();
		usleep( 1000 * 50 );
	}

	mPauseControls = false;
}


void Controller::EnableTunDevice()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( ENABLE_TUN_DEVICE );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::DisableTunDevice()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( DISABLE_TUN_DEVICE );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::ReloadPIDs()
{
	mPauseControls = true;

	for ( uint32_t retries = 0; retries < 4; retries++ ) {
		mXferMutex.lock();
		mTxFrame.WriteU16( ROLL_PID_FACTORS );
		mTxFrame.WriteU16( PITCH_PID_FACTORS );
		mTxFrame.WriteU16( YAW_PID_FACTORS );
		mTxFrame.WriteU16( OUTER_PID_FACTORS );
		mXferMutex.unlock();
		usleep( 1000 * 10 );
	}

	mPauseControls = false;
}


void Controller::setRollPID( const vec3& v )
{
	mPauseControls = true;

	gDebug() << "setRollPID..." << flush;
	while ( mRollPID.x != v.x or mRollPID.y != v.y or mRollPID.z != v.z ) {
		mXferMutex.lock();
		mTxFrame.WriteU16( SET_ROLL_PID_P );
		mTxFrame.WriteFloat( v.x );
		mTxFrame.WriteU16( SET_ROLL_PID_I );
		mTxFrame.WriteFloat( v.y );
		mTxFrame.WriteU16( SET_ROLL_PID_D );
		mTxFrame.WriteFloat( v.z );
		mXferMutex.unlock();
		usleep( 1000 * 100 );
	}
	gDebug() << "setRollPID ok" << flush;

	mPauseControls = false;
}


void Controller::setPitchPID( const vec3& v )
{
	mPauseControls = true;

	gDebug() << "setPitchPID..." << flush;
	while ( mPitchPID.x != v.x or mPitchPID.y != v.y or mPitchPID.z != v.z ) {
		mXferMutex.lock();
		mTxFrame.WriteU16( SET_PITCH_PID_P );
		mTxFrame.WriteFloat( v.x );
		mTxFrame.WriteU16( SET_PITCH_PID_I );
		mTxFrame.WriteFloat( v.y );
		mTxFrame.WriteU16( SET_PITCH_PID_D );
		mTxFrame.WriteFloat( v.z );
		mXferMutex.unlock();
		usleep( 1000 * 100 );
	}
	gDebug() << "setPitchPID ok" << flush;

	mPauseControls = false;
}


void Controller::setYawPID( const vec3& v )
{
	mPauseControls = true;

	gDebug() << "setYawPID..." << flush;
	while ( mYawPID.x != v.x or mYawPID.y != v.y or mYawPID.z != v.z ) {
		mXferMutex.lock();
		mTxFrame.WriteU16( SET_YAW_PID_P );
		mTxFrame.WriteFloat( v.x );
		mTxFrame.WriteU16( SET_YAW_PID_I );
		mTxFrame.WriteFloat( v.y );
		mTxFrame.WriteU16( SET_YAW_PID_D );
		mTxFrame.WriteFloat( v.z );
		mXferMutex.unlock();
		usleep( 1000 * 100 );
	}
	gDebug() << "setYawPID ok" << flush;

	mPauseControls = false;
}


void Controller::setOuterPID( const vec3& v )
{
	mPauseControls = true;

	gDebug() << "setOuterPID..." << flush;
	while ( mOuterPID.x != v.x or mOuterPID.y != v.y or mOuterPID.z != v.z ) {
		mXferMutex.lock();
		mTxFrame.WriteU16( SET_OUTER_PID_P );
		mTxFrame.WriteFloat( v.x );
		mTxFrame.WriteU16( SET_OUTER_PID_I );
		mTxFrame.WriteFloat( v.y );
		mTxFrame.WriteU16( SET_OUTER_PID_D );
		mTxFrame.WriteFloat( v.z );
		mXferMutex.unlock();
		usleep( 1000 * 100 );
	}
	gDebug() << "setOuterPID ok" << flush;

	mPauseControls = false;
}


void Controller::setHorizonOffset( const vec3& v )
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( SET_HORIZON_OFFSET );
	mTxFrame.WriteFloat( v.x );
	mTxFrame.WriteFloat( v.y );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::setThrust( const float& v )
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( SET_THRUST );
	mTxFrame.WriteFloat( v );
	mXferMutex.unlock();
	mThrust = v;

	mPauseControls = false;
}


void Controller::setThrustRelative( const float& v )
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( SET_THRUST );
	mTxFrame.WriteFloat( mThrust + v );
	mThrust += v;
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::setRoll( const float& v )
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( SET_ROLL );
	mTxFrame.WriteFloat( v );
	mControlRPY.x = v;
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::setPitch( const float& v )
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( SET_PITCH );
	mTxFrame.WriteFloat( v );
	mControlRPY.y = v;
	mXferMutex.unlock();

	mPauseControls = false;
}



void Controller::setYaw( const float& v )
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( SET_YAW );
	mTxFrame.WriteFloat( v );
	mControlRPY.z = v;
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::setMode( const Controller::Mode& mode )
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( SET_MODE );
	mTxFrame.WriteU32( (uint32_t)mode );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoPause()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_PAUSE );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoResume()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_RESUME );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoTakePicture()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_TAKE_PICTURE );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoBrightnessIncrease()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_BRIGHTNESS_INCR );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoBrightnessDecrease()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_BRIGHTNESS_DECR );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoContrastIncrease()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_CONTRAST_INCR );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoContrastDecrease()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_CONTRAST_DECR );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoSaturationIncrease()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_SATURATION_INCR );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoSaturationDecrease()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_SATURATION_DECR );
	mXferMutex.unlock();

	mPauseControls = false;
}


string Controller::VideoWhiteBalance()
{
	mPauseControls = true;

	mVideoWhiteBalance = "";

	mXferMutex.lock();
	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );
// 	mXferMutex.unlock();

	uint32_t retry = 0;
	do {
// 		mXferMutex.lock();
		mTxFrame.WriteU16( ACK_ID | ack );
		mTxFrame.WriteU16( VIDEO_WHITE_BALANCE );
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
// 		mXferMutex.unlock();
		usleep( 125 * 1000 );
		gDebug() << "lock " << retry << " ('" << mVideoWhiteBalance << "')";
		retry++;
	} while ( retry < 32 and mVideoWhiteBalance == "" );

	mXferMutex.unlock();

	mPauseControls = false;
	return mVideoWhiteBalance;
}


string Controller::VideoLockWhiteBalance()
{
	mPauseControls = true;

	mVideoWhiteBalance = "";

	mXferMutex.lock();
	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );
// 	mXferMutex.unlock();

	uint32_t retry = 0;
	do {
		// mXferMutex.lock();
		mTxFrame.WriteU16( ACK_ID | ack );
		mTxFrame.WriteU16( VIDEO_LOCK_WHITE_BALANCE );
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
		// mXferMutex.unlock();
		usleep( 125 * 1000 );
		gDebug() << "lock " << retry << " ('" << mVideoWhiteBalance << "')";
		retry++;
	} while ( retry < 32 and mVideoWhiteBalance == "" );

	mXferMutex.unlock();

	mPauseControls = false;
	return mVideoWhiteBalance;
}


string Controller::VideoExposureMode()
{
	mPauseControls = true;

	mVideoExposureMode = "";

	mXferMutex.lock();
	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );
// 	mXferMutex.unlock();

	uint32_t retry = 0;
	do {
// 		mXferMutex.lock();
		mTxFrame.WriteU16( ACK_ID | ack );
		mTxFrame.WriteU16( VIDEO_EXPOSURE_MODE );
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
// 		mXferMutex.unlock();
		usleep( 125 * 1000 );
		gDebug() << "lock " << retry << " ('" << mVideoExposureMode << "')";
		retry++;
	} while ( mVideoExposureMode == "" );

	mXferMutex.unlock();

	mPauseControls = false;
	return mVideoExposureMode;
}


int32_t Controller::VideoGetIso()
{
	mPauseControls = true;

	mVideoIso = -1;

	mXferMutex.lock();
	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );
// 	mXferMutex.unlock();

	uint32_t retry = 0;
	do {
// 		mXferMutex.lock();
		mTxFrame.WriteU16( ACK_ID | ack );
		mTxFrame.WriteU16( VIDEO_ISO );
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
// 		mXferMutex.unlock();
		usleep( 125 * 1000 );
		gDebug() << "lock " << retry << " ('" << mVideoIso << "')";
		retry++;
	} while ( mVideoIso == -1 );

	mXferMutex.unlock();

	mPauseControls = false;
	return mVideoIso;
}


uint32_t Controller::VideoGetShutterSpeed()
{
	mPauseControls = true;

	mVideoShutterSpeed = -1;

	mXferMutex.lock();
	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );
// 	mXferMutex.unlock();

	uint32_t retry = 0;
	do {
// 		mXferMutex.lock();
		mTxFrame.WriteU16( ACK_ID | ack );
		mTxFrame.WriteU16( VIDEO_SHUTTER_SPEED );
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
// 		mXferMutex.unlock();
		usleep( 125 * 1000 );
		gDebug() << "lock " << retry << " ('" << mVideoShutterSpeed << "')";
		retry++;
	} while ( mVideoShutterSpeed == -1 );

	mXferMutex.unlock();

	mPauseControls = false;
	return mVideoShutterSpeed;
}


void Controller::VideoIsoDecrease()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_ISO_DECR );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoIsoIncrease()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_ISO_INCR );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoShutterSpeedDecrease()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_SHUTTER_SPEED_DECR );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VideoShutterSpeedIncrease()
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_SHUTTER_SPEED_INCR );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::getCameraLensShader( CameraLensShaderColor* r, CameraLensShaderColor* g, CameraLensShaderColor* b )
{
	mPauseControls = true;

	mCameraLensShaderR.base = 0;
	mCameraLensShaderG.base = 0;
	mCameraLensShaderB.base = 0;

	mXferMutex.lock();
	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );

	uint32_t retry = 0;
	do {
		mTxFrame.WriteU16( ACK_ID | ack );
		mTxFrame.WriteU16( VIDEO_LENS_SHADER );
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
		usleep( 125 * 1000 );
	} while ( mCameraLensShaderR.base == 0 and mCameraLensShaderG.base == 0 and mCameraLensShaderB.base == 0 );

	mXferMutex.unlock();

	mPauseControls = false;

	// wait until all the entries are filled
	usleep( 40 * 1000 );
	*r = mCameraLensShaderR;
	*g = mCameraLensShaderG;
	*b = mCameraLensShaderB;
}


void Controller::setCameraLensShader( const CameraLensShaderColor& r, const CameraLensShaderColor& g, const CameraLensShaderColor& b )
{
	mPauseControls = true;

	mXferMutex.lock();
	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );

	for ( uint32_t retry = 0; retry < 4; retry++ ) {
		mTxFrame.WriteU16( ACK_ID | ack );
		mTxFrame.WriteU16( VIDEO_SET_LENS_SHADER );
		mTxFrame.WriteU8( r.base );
		mTxFrame.WriteU8( r.radius );
		mTxFrame.WriteU8( r.strength );
		mTxFrame.WriteU8( g.base );
		mTxFrame.WriteU8( g.radius );
		mTxFrame.WriteU8( g.strength );
		mTxFrame.WriteU8( b.base );
		mTxFrame.WriteU8( b.radius );
		mTxFrame.WriteU8( b.strength );
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
		usleep( 20 * 1000 );
	};

	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::setNightMode( const bool& night )
{
	mPauseControls = true;

	mXferMutex.lock();
	mTxFrame.WriteU16( VIDEO_NIGHT_MODE );
	mTxFrame.WriteU32( night );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VTXGetSettings()
{
	mPauseControls = true;

	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );
	uint32_t retry = 0;
	mXferMutex.lock();
	do {
		for ( uint8_t i = 0; i < 2; i++ ) {
			mTxFrame.WriteU16( VTX_GET_SETTINGS );
			mLink->Write( &mTxFrame );
			usleep( 25 * 1000 );
			mTxFrame = Packet();
		}
		mTxFrame.WriteU16( ACK_ID | ack );
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
		usleep( 25 * 1000 );
		gDebug() << "lock " << retry << " (VTX get settings)";
		printf( "ack : %d , %d\n", mTXAckID, mRXAckID );
		retry++;
	} while ( retry < 4 and mRXAckID != mTXAckID );
	mXferMutex.unlock();

	mPauseControls = false;
}


void Controller::VTXSetPower( uint8_t power )
{
	mPauseControls = true;

	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );
	uint32_t retry = 0;
	mXferMutex.lock();
	do {
		for ( uint8_t i = 0; i < 1; i++ ) {
			mTxFrame.WriteU16( VTX_SET_POWER );
			mTxFrame.WriteU8( power );
			mLink->Write( &mTxFrame );
			usleep( 25 * 1000 );
			mTxFrame = Packet();
		}
		mTxFrame.WriteU16( ACK_ID | ack );
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
		usleep( 25 * 1000 );
		gDebug() << "lock " << retry << " (VTX power " << power << ")";
		printf( "ack : %d , %d\n", mTXAckID, mRXAckID );
		retry++;
	} while ( retry < 4 and mRXAckID != mTXAckID );
	mXferMutex.unlock();

	mPauseControls = false;
}


bool Controller::ESCProgRequest( Cmd cmd, const std::function<void(Packet*)>& args )
{
	mPauseControls = true;
	mXferMutex.lock();

	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );
	mESCProgReply = 0;
	uint32_t retry = 0;
	do {
		mTxFrame.WriteU16( ACK_ID | ack );
		mTxFrame.WriteU16( cmd );
		if ( args ) {
			args( &mTxFrame );
		}
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
		for ( uint32_t i = 0; i < 25 and mESCProgReply != cmd; i++ ) {
			usleep( 5 * 1000 );
		}
		retry++;
	} while ( retry < 16 and mESCProgReply != cmd );

	mXferMutex.unlock();
	mPauseControls = false;

	if ( mESCProgReply != cmd ) {
		gDebug() << "No answer to " << mCommandsNames[cmd];
		return false;
	}
	return true;
}


ESCSettings::State Controller::ESCProgStart( uint8_t esc )
{
	if ( not ESCProgRequest( ESC_PROG_START, [esc]( Packet* p ) { p->WriteU8( esc ); } ) ) {
		return ESCSettings::Unknown;
	}
	return mESCProgState;
}


Controller::ESCProgStatus Controller::ESCProgGetStatus()
{
	if ( not ESCProgRequest( ESC_PROG_STATUS ) ) {
		return { ESCSettings::Unknown, 0, 0, 0, false, 0, "" };
	}
	return mESCProgStatus;
}


bool Controller::ESCProgRead( vector< ESCSettings::Setting >* settings )
{
	ESCProgStatus status = ESCProgGetStatus();
	if ( status.state != ESCSettings::Ready ) {
		return false;
	}

	settings->clear();
	const uint8_t pages = ( status.count + ESCSettings::PageSize - 1 ) / ESCSettings::PageSize;
	for ( uint8_t page = 0; page < pages; page++ ) {
		// A late answer to the previous page can be received first
		bool ok = false;
		for ( uint32_t retry = 0; retry < 3 and not ok; retry++ ) {
			if ( ESCProgRequest( ESC_PROG_READ, [page]( Packet* p ) { p->WriteU8( page ); } ) ) {
				std::lock_guard< std::mutex > lock( mESCProgMutex );
				if ( ( ok = ( mESCProgPage == page ) ) ) {
					settings->insert( settings->end(), mESCProgPageSettings.begin(), mESCProgPageSettings.end() );
				}
			}
		}
		if ( not ok ) {
			return false;
		}
	}
	return settings->size() == status.count;
}


bool Controller::ESCProgSet( uint16_t id, int32_t value, int32_t* readback )
{
	if ( not ESCProgRequest( ESC_PROG_SET, [id, value]( Packet* p ) { p->WriteU16( id ); p->WriteU32( (uint32_t)value ); } ) ) {
		return false;
	}
	if ( readback ) {
		*readback = mESCProgSetValue;
	}
	return mESCProgSetOk;
}


ESCSettings::State Controller::ESCProgWrite()
{
	if ( not ESCProgRequest( ESC_PROG_WRITE ) ) {
		return ESCSettings::Unknown;
	}
	return mESCProgState;
}


ESCSettings::State Controller::ESCProgEnd()
{
	if ( not ESCProgRequest( ESC_PROG_END ) ) {
		return ESCSettings::Unknown;
	}
	return mESCProgState;
}


void Controller::VTXSetChannel( uint8_t channel )
{
	mPauseControls = true;

	uint16_t ack = ( mTXAckID = ( ( mTXAckID + 1 ) % 0x7F ) );
	uint32_t retry = 0;
	mXferMutex.lock();
	do {
		for ( uint8_t i = 0; i < 1; i++ ) {
			mTxFrame.WriteU16( VTX_SET_CHANNEL );
			mTxFrame.WriteU8( channel );
			mLink->Write( &mTxFrame );
			usleep( 25 * 1000 );
			mTxFrame = Packet();
		}
		mTxFrame.WriteU16( ACK_ID | ack );
		mLink->Write( &mTxFrame );
		mTxFrame = Packet();
		usleep( 25 * 1000 );
		gDebug() << "lock " << retry << " (VTX channel " << channel << ")";
		printf( "ack : %d , %d\n", mTXAckID, mRXAckID );
		retry++;
	} while ( retry < 4 and mRXAckID != mTXAckID );
	mXferMutex.unlock();

	mPauseControls = false;
}


vector< string > Controller::recordingsList()
{
	mPauseControls = true;

	mRecordingsList = "";

	// Wait for data to be filled by RX Thread (RxRun())
	do {
		mXferMutex.lock();
		mTxFrame.WriteU16( GET_RECORDINGS_LIST );
		mXferMutex.unlock();
		uint32_t retry = 0;
		while ( mRecordingsList.length() == 0 and retry++ < 1000 / 250 ) {
			usleep( 1000 * 250 );
		}
	} while ( mRecordingsList == "broken" );

	gDebug() << "mRecordingsList : " << mRecordingsList;
	vector< string > list;
	string full = mRecordingsList;
	while ( full.length() > 0 ) {
		list.emplace_back( full.substr( 0, full.find( ";" ) ) );
		full = full.substr( full.find( ";" ) + 1 );
	}

	mPauseControls = false;
	return list;
}


float Controller::acceleration() const
{
	return mAcceleration;
}


list< vec4 > Controller::rpyHistory()
{
	mHistoryMutex.lock();
	list< vec4 > ret = mRPYHistory;
	mHistoryMutex.unlock();
	return ret;
}


list< vec4 > Controller::ratesHistory()
{
	mHistoryMutex.lock();
	list< vec4 > ret = mRatesHistory;
	mHistoryMutex.unlock();
	return ret;
}


list< vec4 > Controller::ratesDerivativeHistory()
{
	mHistoryMutex.lock();
	list< vec4 > ret = mRatesDerivativeHistory;
	mHistoryMutex.unlock();
	return ret;
}


list< vec4 > Controller::gyroscopeHistory()
{
	mHistoryMutex.lock();
	list< vec4 > ret = mGyroscopeHistory;
	mHistoryMutex.unlock();
	return ret;
}


list< vec4 > Controller::accelerationHistory()
{
	mHistoryMutex.lock();
	list< vec4 > ret = mAccelerationHistory;
	mHistoryMutex.unlock();
	return ret;
}


list< vec4 > Controller::magnetometerHistory()
{
	mHistoryMutex.lock();
	list< vec4 > ret = mMagnetometerHistory;
	mHistoryMutex.unlock();
	return ret;
}


list< vec3 > Controller::outerPidHistory()
{
	mHistoryMutex.lock();
	list< vec3 > ret = mOuterPIDHistory;
	mHistoryMutex.unlock();
	return ret;
}


list< vec2 > Controller::altitudeHistory()
{
	mHistoryMutex.lock();
	list< vec2 > ret = mAltitudeHistory;
	mHistoryMutex.unlock();
	return ret;
}


list< vec4 > Controller::dnfDftHistory()
{
	mHistoryMutex.lock();
	list< vec4 > ret = mDnfDft;
	mHistoryMutex.unlock();
	return ret;
}


float Controller::localBatteryVoltage() const
{
	return mLocalBatteryVoltage;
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

void Controller::MotorTest( uint32_t id )
{
	if ( !mLink ) {
		return;
	}

	mXferMutex.lock();
	mTxFrame.WriteU16( MOTOR_TEST );
	mTxFrame.WriteU32( id );
	mXferMutex.unlock();
}


void Controller::MotorsBeep( bool enabled )
{
	if ( !mLink ) {
		return;
	}

	mXferMutex.lock();
	mTxFrame.WriteU16( MOTORS_BEEP );
	mTxFrame.WriteU16( enabled );
	mXferMutex.unlock();
}

