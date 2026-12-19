/* BCFlight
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
#include <fcntl.h>
// #include <wiringPi.h>

#ifdef SYSTEM_NAME_Linux
#include <dirent.h>
#include <thread>
#include <sys/ioctl.h>
#include <sys/statvfs.h>
#include <linux/fs.h>
#endif
#include <sys/stat.h>
#include <sys/mman.h>
#include "Main.h"
#include "Config.h"
#include "Console.h"
#include "Controller.h"
#include <SPI.h>
#include <I2C.h>
#include <IMU.h>
#include <Sensor.h>
#include <Gyroscope.h>
#include <Accelerometer.h>
#include <Magnetometer.h>
#include <Altimeter.h>
#include <GPS.h>
#include <Voltmeter.h>
#include <CurrentSensor.h>
#include <fake_sensors/FakeAccelerometer.h>
#include <fake_sensors/FakeGyroscope.h>
#include <Servo.h>
#include <Motor.h>
#include <ESC.h>
#include <Stabilizer.h>
#include <Frame.h>
#include <Camera.h>
#include <Microphone.h>
#include <HUD.h>
#ifdef BUILD_SOCKET
	#include <Socket.h>
#endif
#ifdef BUILD_RAWWIFI
	#include <RawWifi.h>
#endif

Main* Main::mInstance = nullptr;


#ifdef SYSTEM_NAME_Linux
// Without it the SD card still considers deleted recordings as used, and stalls for seconds while writing new ones
// Once per boot only (/run is a tmpfs), so that a flight restarted after a crash does not stall the card
static void TrimStorage()
{
	static constexpr const char* marker = "/run/flight-trimmed";
	static constexpr uint64_t CHUNK = 1ULL << 30;

	if ( access( marker, F_OK ) == 0 ) {
		return;
	}
	close( open( marker, O_CREAT | O_WRONLY, 0644 ) );

	int fd = open( "/var", O_RDONLY | O_DIRECTORY );
	struct statvfs st;
	if ( fd < 0 or fstatvfs( fd, &st ) < 0 ) {
		gWarning() << "Cannot trim /var : " << strerror( errno );
		if ( fd >= 0 ) {
			close( fd );
		}
		return;
	}

	uint64_t size = (uint64_t)st.f_blocks * st.f_frsize;
	uint64_t trimmed = 0;
	for ( uint64_t start = 0; start < size; start += CHUNK ) {
		Board::setTrimProgress( start * 100 / size );
		Stabilizer* stabilizer = Main::instance()->stabilizer();
		if ( stabilizer and stabilizer->armed() ) {
			gWarning() << "SD card trim interrupted by arming";
			break;
		}
		struct fstrim_range range = { start, CHUNK, 0 };
		if ( ioctl( fd, FITRIM, &range ) < 0 ) {
			gWarning() << "SD card trim failed : " << strerror( errno );
			break;
		}
		trimmed += range.len;
	}
	Board::setTrimProgress( -1 );
	close( fd );
	gDebug() << "Trimmed " << ( trimmed >> 20 ) << " MB on /var";
}
#endif


Main* Main::instance()
{
	return mInstance;
}


int Main::flight_entry( int ac, char** av )
{
	new Main( ac, av );
	return 0;
}


Main::Main( int ac, char** av )
	: mReady( false )
	, mLPS( 0 )
	, mLPSCounter( 0 )
	, mWorkSum( 0 )
	, mWorkMax( 0 )
	, mDtMax( 0 )
	, mPowerThread( nullptr )
	, mBlackBox( nullptr )
	, mIMU( nullptr )
	, mStabilizer( nullptr )
	, mController( nullptr )
	, mCamera( nullptr )
	, mHUD( nullptr )
	, mMicrophone( nullptr )
	, mRecorder( nullptr )
	, mCameraType( "" )
{
	mInstance = this;
#ifdef SYSTEM_NAME_Linux
	gDebug() << "Invocation ID : " << std::getenv("INVOCATION_ID");
	if ( std::getenv("INVOCATION_ID") != nullptr ) {
		Debug::setColors( false );
	}
	// With ~150 MB of normal memory, the page cache of the recordings evicts our code, and a page fault behind a saturated SD card stalls a thread for seconds
	if ( mlockall( MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT ) < 0 ) {
		gWarning() << "mlockall failed : " << strerror( errno );
	}
	std::thread( TrimStorage ).detach();
#endif

	mBoard = new Board();
	Board::InformLoading();

#if defined( SYSTEM_NAME_Linux )
	string config_path = "/var/flight/config.lua";
	if ( ac > 1 and string(av[1]).find(".lua") != string::npos ) {
		config_path = av[1];
	}
	gDebug() << "Using config file : " << config_path;
	mConfig = new Config( config_path, "/var/flight/settings.lua" );
#endif
	for ( int i = 1; i < ac; i++ ) {
		gDebug() << "argv[" << i << "] = " << av[i];
		if ( i == 1 and string(av[i]).find(".lua") != string::npos ) {
			continue;
		}
		const string arg = string(av[i]);
		const string key = arg.substr( 0, arg.find( "=" ) );
		if ( key.substr( 0, 2 ) == "--" ) {
			const string value = arg.substr( arg.find( "=" ) + 1 );
			mConfig->addOverride( key.substr( 2 ), value );
		}
	}
	mConfig->Reload();
	Debug::setDebugLevel( static_cast<Debug::Level>( mConfig->Integer( "debug_level", 3 ) ) );
	Board::InformLoading();
	DetectDevices();
	Board::InformLoading();
	mConfig->Apply();
	Board::InformLoading();

	mUsername = mConfig->String( "username" );

#ifdef BUILD_blackbox
	mBlackBox = mConfig->Object<BlackBox>( "blackbox" );
	Board::InformLoading();
#endif

#ifdef BUILD_power
	mPowerThread = new PowerThread( this );
	mPowerThread->setFrequency( 20 );
	mPowerThread->Start();
	mPowerThread->setPriority( 97 );
	Board::InformLoading();
#endif

	mIMU = mConfig->Object<IMU>( "imu" );
	mFrame = mConfig->Object<Frame>( "frame" );
	mStabilizer = mConfig->Object<Stabilizer>( "stabilizer" );
	mController = mConfig->Object<Controller>( "controller" );
	mCamera = mConfig->Object<Camera>( "camera" );
	mMicrophone = mConfig->Object<Microphone>( "microphone" );
	mHUD = mConfig->Object<HUD>( "hud" );
	if ( mConfig->Boolean( "esc_info", false ) ) {
		ESCInfo();
		exit( 0 );
	}
	if ( mFrame ) {
		mFrame->WarmUp();
	}
	if ( mStabilizer and mStabilizer->frame() == nullptr ) {
		mStabilizer->setFrame( mFrame );
	}
	if ( mCamera ) {
		mCamera->Start();
	}
	if ( mMicrophone ) {
		mMicrophone->Setup();
	}
	if ( mController ) {
		mController->setPriority( 98 );
		mController->Start();
	}

#ifdef BUILD_stabilizer
	mLoopTime = mConfig->Integer( "stabilizer.loop_time", 2000 );
	gDebug() << "Stabilizer frequency : " << ( 1000000 / mLoopTime ) << "Hz";
	mTicks = 0;
	mWaitTicks = 0;
	mLPSTicks = 0;
	mLPS = 0;
	mStabilizerThread = new HookThread< Main >( "stabilizer", this, &Main::StabilizerThreadRun );
	mStabilizerThread->setFrequency( 100 );
	mTicks = mBoard->GetTicks();
	mStabilizerThread->Start();
	mStabilizerThread->setPriority( 99, 3, true );
	mStabilizerThread->setSpinWait( 30 );
#endif // BUILD_stabilizer

#ifdef SYSTEM_NAME_Linux
	atexit( []() {
		fDebug();
		Thread::StopAll();
	});
#endif

	mReady = true;

	usleep( 1 * 1000 * 1000 );
#ifdef SYSTEM_NAME_Linux
	if ( std::getenv("INVOCATION_ID") == nullptr ) {
#endif
		mConsole = new Console( mConfig );
		mConsole->Start();
		mConsole->setPriority( 2 );
#ifdef SYSTEM_NAME_Linux
	}
#endif

	Thread::setMainPriority( 1 );
}


const bool Main::ready() const
{
	return mReady;
}


bool Main::StabilizerThreadRun()
{
#ifdef BUILD_stabilizer
	if ( ESCServiceRun() ) {
		mTicks = mBoard->GetTicks();
		return true;
	}

	uint64_t tick = mBoard->GetTicks();
	float dt = ((float)( tick - mTicks ) ) / 1000000.0f;
	mDtMax = std::max( mDtMax, tick - mTicks );
	mTicks = tick;

	// Limit dT to 2x the loop time
	const float loopFreq = mStabilizerThread->frequency();
	const float dtMax = 1.0f / loopFreq * 2.0f;
	if ( abs( dt ) >= dtMax ) {
		// gWarning() << "dt clamped from " << dt << " to " << dtMax;
		dt = dtMax;
	}

	mIMU->Loop( tick, dt );
	if ( mIMU->state() == IMU::Running ) {
		mStabilizer->Update( mIMU, dt );
// 		mWaitTicks = mBoard->WaitTick( mLoopTime, mWaitTicks, -150 );
	} else if ( mIMU->state() == IMU::Off ) {
		// Nothing to do
	} else if ( mIMU->state() == IMU::Calibrating or mIMU->state() == IMU::CalibratingAll ) {
		mStabilizerThread->setFrequency( 1000000 / mLoopTime );
		Board::InformLoading();
	} else if ( mIMU->state() == IMU::CalibrationDone ) {
		Board::LoadingDone();
		mStabilizerThread->setFrequency( 1000000 / mLoopTime );
	}

	const uint64_t work = mBoard->GetTicks() - tick;
	mWorkSum += work;
	mWorkMax = std::max( mWorkMax, work );

	mLPSCounter++;
	const uint64_t lpsTicks = mBoard->GetTicks();
	if ( lpsTicks >= mLPSTicks + 1000 * 1000 / 10 ) {
		mLPS = (uint32_t)( ( (uint64_t)mLPSCounter * 1000000ULL + ( lpsTicks - mLPSTicks ) / 2 ) / ( lpsTicks - mLPSTicks ) );
		mBlackBox->Enqueue( "Stabilizer:lps", to_string(mLPS) );
		mBlackBox->Enqueue( "Stabilizer:timing", "\"" + to_string( mWorkSum / mLPSCounter ) + "," + to_string( mWorkMax ) + "," + to_string( mDtMax ) + "\"" );
		mLPSCounter = 0;
		mWorkSum = 0;
		mWorkMax = 0;
		mDtMax = 0;
		mLPSTicks = lpsTicks;
	}

	return true;
#else // BUILD_stabilizer
	return false;
#endif // BUILD_stabilizer
}


Main::~Main()
{
}


bool Main::ESCServiceRun()
{
	bool active = false;
	bool busy = false;
	for ( Motor* motor : Motor::instances() ) {
		if ( motor->esc() and motor->esc()->inService() ) {
			active = true;
			busy |= motor->ServiceProcess();
		}
	}
	if ( active and not busy ) {
		usleep( 10 * 1000 );
	}
	return active;
}


void Main::ESCInfo()
{
	const int num = mConfig->Integer( "esc_num", -1 );
	const int set_id = mConfig->Integer( "esc_set_id", 0 );
	const int set_value = mConfig->Integer( "esc_set_value", 0 );

	int i = -1;
	for ( Motor* motor : Motor::instances() ) {
		i++;
		if ( num >= 0 and i != num ) {
			continue;
		}
		ESC* esc = motor->esc();
		if ( not esc ) {
			gInfo() << "Motor " << i << " : no ESC configuration support";
			continue;
		}
		motor->Disable();
		bool ok = esc->Enter();
		gInfo() << "Motor " << i << " : " << ( ok ? "" : "[error] " ) << esc->firmware();
		if ( ok and set_id > 0 ) {
			ok = esc->Set( set_id, set_value );
			gInfo() << "Motor " << i << " : set " << set_id << " to " << set_value << ( ok ? "" : " FAILED" );
		}
		if ( ok ) {
			ok = esc->Write();
			gInfo() << "Motor " << i << " : write " << ( ok ? "ok" : "FAILED" );
		}
		for ( const ESC::Setting& s : esc->Read() ) {
			const ESCSettings::Definition* def = ESCSettings::definition( s.id );
			const int decimals = def ? def->decimals : 0;
			auto fmt = [decimals]( int32_t v ) {
				char str[32];
				snprintf( str, sizeof(str), "%.*f", decimals, (double)v / pow( 10.0, decimals ) );
				return string( str );
			};
			gInfo() << "    " << s.id << " " << ( def ? def->name : "" ) << " = " << fmt( s.value ) << " " << ( def ? def->unit : "" ) << " [" << fmt( s.min ) << ", " << fmt( s.max ) << "]";
		}
		esc->Exit();
	}
}


string Main::getRecordingsList() const
{
	string ret;

#ifdef SYSTEM_NAME_Linux
	DIR* dir;
	struct dirent* ent;

	if ( ( dir = opendir( "/var/VIDEO/" ) ) != nullptr ) {
		while ( ( ent = readdir( dir ) ) != nullptr ) {
			struct stat st;
			stat( ( "/var/VIDEO/" + string( ent->d_name ) ).c_str(), &st );
			/*if ( mCamera ) {
				uint32_t width = 0;
				uint32_t height = 0;
				uint32_t bpp = 0;
				uint32_t* data = mCamera->getFileSnapshot( "/var/VIDEO/" + string( ent->d_name ), &width, &height, &bpp );
				string b64_data = base64_encode( (uint8_t*)data, width * height * ( bpp / 8 ) );
				ret += string( ent->d_name ) + ":" + to_string( st.st_size ) + ":" + to_string( width ) + ":" + to_string( height ) + ":" + to_string( bpp ) + ":" + b64_data + ";";
			} else */{
				ret += string( ent->d_name ) + ":" + to_string( st.st_size ) + ":::;";
			}
		}
		closedir( dir );
	}
#endif

	if ( ret.length() == 0 or ret == "" ) {
		ret = ";";
	}
	gDebug() << "Recordings : " << ret;
	return ret;
}


uint32_t Main::loopFrequency() const
{
	return mLPS;
}


Config* Main::config() const
{
	return mConfig;
}


PowerThread* Main::powerThread() const
{
	return mPowerThread;
}


Board* Main::board() const
{
	return mBoard;
}


BlackBox* Main::blackbox() const
{
	return mBlackBox;
}


IMU* Main::imu() const
{
	return mIMU;
}


Frame* Main::frame() const
{
	return mFrame;
}


Stabilizer* Main::stabilizer() const
{
	return mStabilizer;
}


Controller* Main::controller() const
{
	return mController;
}


Camera* Main::camera() const
{
	return mCamera;
}


HUD* Main::hud() const
{
	return mHUD;
}


Microphone* Main::microphone() const
{
	return mMicrophone;
}


const string& Main::cameraType() const
{
	return mCameraType;
}


const string& Main::username() const
{
	return mUsername;
}


void Main::DetectDevices()
{
#ifdef BUILD_sensors
	int countGyro = 0;
	int countAccel = 0;
	int countMagn = 0;
	int countAlti = 0;
	int countGps = 0;
	int countVolt = 0;
	int countCurrent = 0;

	Sensor::UpdateDevices();
/*
	list< int > I2Cdevs = I2C::ScanAll();
	for ( int dev : I2Cdevs ) {
		string name = mConfig->String( "sensors_map_i2c[" + to_string(dev) + "]", "" );
// 		Sensor::RegisterDevice( dev, name, mConfig, "" );
		Sensor::RegisterDevice( dev, name );
	}
	// TODO : register SPI/1-wire/.. devices
*/
	for ( Sensor* s : Sensor::Devices() ) {

		if ( dynamic_cast< Gyroscope* >( s ) != nullptr ) {
			countGyro++;
		}
		if ( dynamic_cast< Accelerometer* >( s ) != nullptr ) {
			countAccel++;
		}
		if ( dynamic_cast< Magnetometer* >( s ) != nullptr ) {
			countMagn++;
		}
		if ( dynamic_cast< Altimeter* >( s ) != nullptr ) {
			countAlti++;
		}
		if ( dynamic_cast< GPS* >( s ) != nullptr ) {
			countGps++;
		}
		if ( dynamic_cast< Voltmeter* >( s ) != nullptr ) {
			countVolt++;
		}
		if ( dynamic_cast< CurrentSensor* >( s ) != nullptr ) {
			countCurrent++;
		}
	}

	gDebug() << countGyro << " gyroscope(s) found";
	for ( Sensor* s : Sensor::Devices() ) {
		if ( dynamic_cast< Gyroscope* >( s ) != nullptr ) {
			gDebug() << "    " << s->names().front();
		}
	}

	gDebug() << countAccel << " accelerometer(s) found";
	for ( Sensor* s : Sensor::Devices() ) {
		if ( dynamic_cast< Accelerometer* >( s ) != nullptr ) {
			gDebug() << "    " << s->names().front();
		}
	}

	gDebug() << countMagn << " magnetometer(s) found";
	for ( Sensor* s : Sensor::Devices() ) {
		if ( dynamic_cast< Magnetometer* >( s ) != nullptr ) {
			gDebug() << "    " << s->names().front();
		}
	}

	gDebug() << countAlti << " altimeter(s) found";
	for ( Sensor* s : Sensor::Devices() ) {
		if ( dynamic_cast< Altimeter* >( s ) != nullptr ) {
			gDebug() << "    " << s->names().front();
		}
	}

	gDebug() << countGps << " GPS(es) found";
	for ( Sensor* s : Sensor::Devices() ) {
		if ( dynamic_cast< GPS* >( s ) != nullptr ) {
			gDebug() << "    " << s->names().front();
		}
	}

	gDebug() << countVolt << " voltmeter(s) found";
	for ( Sensor* s : Sensor::Devices() ) {
		if ( dynamic_cast< Voltmeter* >( s ) != nullptr ) {
			gDebug() << "    " << s->names().front();
		}
	}

	gDebug() << countCurrent << " current sensor(s) found";
	for ( Sensor* s : Sensor::Devices() ) {
		if ( dynamic_cast< CurrentSensor* >( s ) != nullptr ) {
			gDebug() << "    " << s->names().front();
		}
	}
#endif // BUILD_sensors
#ifdef BUILD_links
	int countLink = 0;

	for ( Link* l : Link::links() ) {
		countLink++;
	}

	gDebug() << countLink << " link(s) found";
	for ( Link* l : Link::links() ) {
		gDebug() << "    " << l->name();
	}
#endif // BUILD_links
}

static const string base64_chars = 
			"ABCDEFGHIJKLMNOPQRSTUVWXYZ"
			"abcdefghijklmnopqrstuvwxyz"
			"0123456789+/";
string Main::base64_encode( const uint8_t* buf, uint32_t size )
{
	string ret;
	int i = 0;
	int j = 0;
	unsigned char char_array_3[3];
	unsigned char char_array_4[4];

	while ( size-- ) {
		char_array_3[i++] = *(buf++);
		if ( i == 3 ) {
			char_array_4[0] = (char_array_3[0] & 0xfc) >> 2;
			char_array_4[1] = ((char_array_3[0] & 0x03) << 4) + ((char_array_3[1] & 0xf0) >> 4);
			char_array_4[2] = ((char_array_3[1] & 0x0f) << 2) + ((char_array_3[2] & 0xc0) >> 6);
			char_array_4[3] = char_array_3[2] & 0x3f;
			for ( i = 0; i < 4; i++ ) {
				ret += base64_chars[char_array_4[i]];
			}
			i = 0;
		}
	}

	if ( i ) {
		for(j = i; j < 3; j++)
		char_array_3[j] = '\0';

		char_array_4[0] = (char_array_3[0] & 0xfc) >> 2;
		char_array_4[1] = ((char_array_3[0] & 0x03) << 4) + ((char_array_3[1] & 0xf0) >> 4);
		char_array_4[2] = ((char_array_3[1] & 0x0f) << 2) + ((char_array_3[2] & 0xc0) >> 6);
		char_array_4[3] = char_array_3[2] & 0x3f;

		for ( j = 0; j < (i + 1); j++ ) {
			ret += base64_chars[char_array_4[j]];
		}

		while ( i++ < 3 ) {
			ret += '=';
		}
	}

	return ret;
}
