#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <SoftSerial.h>
#include <Debug.h>
#include "AM32.h"

using namespace ESCSettings;

#define ACK 0x30
#define BACKUP_DIR "/var/flight/esc_backup"
#define CMD_RUN 0x00
#define CMD_PROG_FLASH 0x01
#define CMD_READ_FLASH 0x03
#define CMD_SET_BUFFER 0xFE
#define CMD_SET_ADDRESS 0xFF


AM32::AM32( uint32_t pin )
	: mPin( pin )
	, mSerial( nullptr )
	, mEepromAddress( 0 )
	, mFileNameAddress( 0 )
	, mEepromValid( false )
{
	memset( mDeviceInfo, 0, sizeof(mDeviceInfo) );
	memset( mEeprom, 0, sizeof(mEeprom) );
	memset( mEepromWritten, 0, sizeof(mEepromWritten) );
}


AM32::~AM32()
{
	if ( mSerial ) {
		Exit();
	}
}


bool AM32::Enter()
{
	mEepromValid = false;
	if ( not mSerial ) {
		mSerial = new SoftSerial( mPin, 19200 );
	}

	if ( not Connect() ) {
		// Without signal the firmware resets after 2s, and its bootloader stays active while the line is held high
		gDebug() << "No bootloader on pin " << mPin << ", holding the line high";
		mSerial->setDriveHigh( true );
		usleep( 3000 * 1000 );
		mSerial->setDriveHigh( false );
		if ( not Connect() ) {
			gWarning() << "No AM32 bootloader on pin " << mPin;
			return false;
		}
	}

	uint32_t eeprom = 0;
	uint32_t shift = 0;
	switch ( mDeviceInfo[4] ) {
		case 0x1F:
			eeprom = 0x7C00;
			break;
		case 0x35:
			eeprom = 0xF800;
			break;
		case 0x2B:
			eeprom = 0x1F800;
			shift = 2;
			break;
		default:
			gWarning() << "Unsupported flash size code " << (int)mDeviceInfo[4] << " on pin " << mPin;
			return false;
	}
	mEepromAddress = eeprom >> shift;
	mFileNameAddress = ( eeprom - 32 ) >> shift;

	char name[33] = { 0 };
	mFileName = "";
	if ( ReadFlash( mFileNameAddress, (uint8_t*)name, 32 ) ) {
		for ( int i = 0; i < 32 and name[i] >= 0x20 and name[i] < 0x7F; i++ ) {
			mFileName += name[i];
		}
	}

	if ( not ReadFlash( mEepromAddress, mEeprom, EEPROM_SIZE ) ) {
		gWarning() << "Cannot read EEPROM on pin " << mPin;
		return false;
	}
	memcpy( mEepromWritten, mEeprom, EEPROM_SIZE );

	if ( mEeprom[0] != 0x01 ) {
		// Most likely an interrupted write, the next Write() restores the backup
		if ( not LoadBackup( "last", mEeprom ) and not LoadBackup( "original", mEeprom ) ) {
			gError() << "EEPROM not initialized on pin " << mPin << " and no valid backup";
			return false;
		}
		gWarning() << "EEPROM not initialized on pin " << mPin << ", restoring the backup on next Write()";
	} else if ( access( BackupPath( "original" ).c_str(), F_OK ) != 0 ) {
		SaveBackup( "original", mEeprom );
	}

	mEepromValid = true;
	return true;
}


void AM32::Exit()
{
	if ( not mSerial ) {
		return;
	}
	uint8_t cmd[6] = { CMD_RUN, 0, 0, 0, 0, 0 };
	uint16_t crc = crc16( cmd, 4 );
	cmd[4] = crc & 0xFF;
	cmd[5] = crc >> 8;
	mSerial->Write( cmd, sizeof(cmd) );
	delete mSerial;
	mSerial = nullptr;
}


std::string AM32::firmware() const
{
	if ( not mEepromValid ) {
		return mFileName;
	}
	char version[16];
	snprintf( version, sizeof(version), "%u.%02u", mEeprom[3], mEeprom[4] );
	return mFileName + " " + version;
}


std::vector<ESC::Setting> AM32::Read()
{
	std::vector<Setting> ret;
	if ( not mEepromValid ) {
		return ret;
	}

	const uint8_t layout = mEeprom[1];
	const uint8_t* e = mEeprom;
	auto add = [&ret]( ID id, int32_t value, int32_t min, int32_t max ) {
		ret.push_back( { id, value, min, max } );
	};

	add( Reversed, e[17], 0, 1 );
	add( Bidirectional, e[18], 0, 1 );
	if ( e[23] < 10 ) {
		add( TimingAdvance, e[23] * 75, 0, layout >= 3 ? 300 : 225 );
	} else {
		add( TimingAdvance, lroundf( ( e[23] - 10 ) * 9.375f ), 0, 300 );
	}
	add( PWMFrequency, e[24], layout >= 3 ? 8 : 24, layout >= 3 ? 144 : 48 );
	add( VariablePWM, e[21], 0, layout >= 3 ? 2 : 1 );
	add( ComplementaryPWM, e[20], 0, 1 );
	add( StartupPower, e[25], 50, 150 );
	add( SineStartup, e[19], 0, 1 );
	add( MotorKV, e[26] * 40 + 20, 20, 10220 );
	add( MotorPoles, e[27], 2, 36 );
	add( BrakeOnStop, e[28], 0, layout >= 3 ? 2 : 1 );
	add( StuckRotorProtection, e[22], 0, 1 );
	add( StallProtection, e[29], 0, 1 );
	if ( layout >= 1 ) {
		add( BeepVolume, e[30], 0, 11 );
		add( LowVoltageCutoff, e[36], 0, layout >= 3 ? 2 : 1 );
		add( LowCellVoltage, e[37] + 250, 250, 350 );
	}
	if ( layout >= 2 ) {
		add( SineRange, e[40], 5, 25 );
		add( SinePower, e[45], 1, 10 );
		add( BrakeStrength, e[41], 1, 10 );
		add( RunningBrake, e[42], 1, 10 );
		add( TemperatureLimit, std::min( (int)e[43], 141 ), 70, 141 );
		add( CurrentLimit, std::min( (int)e[44], 101 ) * 2, 0, 202 );
	}
	if ( layout >= 3 ) {
		add( AutoTiming, e[47], 0, 1 );
		add( ActiveBrakePower, e[12], 0, 5 );
		add( AbsoluteCutoff, e[8] * 5, 5, 500 );
		add( Ramp, e[5], 1, 200 );
		add( MinimumDuty, e[6] * 5, 0, 250 );
	}

	return ret;
}


bool AM32::Set( uint16_t id, int32_t value )
{
	if ( not mEepromValid ) {
		return false;
	}

	const std::vector<Setting> settings = Read();
	auto it = std::find_if( settings.begin(), settings.end(), [id]( const Setting& s ) { return s.id == id; } );
	if ( it == settings.end() ) {
		gWarning() << "Setting " << id << " not supported on pin " << mPin;
		return false;
	}
	if ( value < it->min or value > it->max ) {
		gWarning() << "Setting " << id << " : " << value << " out of range [" << it->min << ", " << it->max << "]";
		return false;
	}

	uint8_t* e = mEeprom;
	switch ( id ) {
		case Reversed: e[17] = value; break;
		case Bidirectional: e[18] = value; break;
		case TimingAdvance:
			if ( e[23] < 10 ) {
				if ( value % 75 != 0 ) {
					gWarning() << "Timing advance must be a multiple of 7.5 degrees";
					return false;
				}
				e[23] = value / 75;
			} else {
				e[23] = lroundf( value / 9.375f ) + 10;
			}
			break;
		case PWMFrequency: e[24] = value; break;
		case VariablePWM: e[21] = value; break;
		case ComplementaryPWM: e[20] = value; break;
		case StartupPower: e[25] = value; break;
		case SineStartup: e[19] = value; break;
		case MotorKV: e[26] = lroundf( ( value - 20 ) / 40.0f ); break;
		case MotorPoles: e[27] = value; break;
		case BrakeOnStop: e[28] = value; break;
		case StuckRotorProtection: e[22] = value; break;
		case StallProtection: e[29] = value; break;
		case BeepVolume: e[30] = value; break;
		case LowVoltageCutoff: e[36] = value; break;
		case LowCellVoltage: e[37] = value - 250; break;
		case SineRange: e[40] = value; break;
		case SinePower: e[45] = value; break;
		case BrakeStrength: e[41] = value; break;
		case RunningBrake: e[42] = value; break;
		case TemperatureLimit: e[43] = value; break;
		case CurrentLimit: e[44] = value / 2; break;
		case AutoTiming: e[47] = value; break;
		case ActiveBrakePower: e[12] = value; break;
		case AbsoluteCutoff: e[8] = value / 5; break;
		case Ramp: e[5] = value; break;
		case MinimumDuty: e[6] = value / 5; break;
		default: return false;
	}
	return true;
}


bool AM32::Write()
{
	if ( not mEepromValid ) {
		return false;
	}
	if ( memcmp( mEeprom, mEepromWritten, EEPROM_SIZE ) == 0 ) {
		return true;
	}

	if ( mEepromWritten[0] == 0x01 and not SaveBackup( "last", mEepromWritten ) ) {
		gError() << "Cannot backup EEPROM of pin " << mPin << ", not writing";
		return false;
	}

	// The bootloader erases the whole page before writing it, so retry until the content is back
	uint8_t check[EEPROM_SIZE];
	for ( int retry = 0; retry < 3; retry++ ) {
		if ( not WriteFlash( mEepromAddress, mEeprom, EEPROM_SIZE ) ) {
			continue;
		}
		if ( not ReadFlash( mEepromAddress, check, EEPROM_SIZE ) ) {
			continue;
		}
		// Byte 2 is replaced by the bootloader version
		mEeprom[2] = check[2];
		if ( memcmp( check, mEeprom, EEPROM_SIZE ) == 0 ) {
			memcpy( mEepromWritten, mEeprom, EEPROM_SIZE );
			return true;
		}
	}

	gError() << "EEPROM write failed on pin " << mPin;
	return false;
}


bool AM32::Connect()
{
	static const uint8_t init[] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x0D, 'B', 'L', 'H', 'e', 'l', 'i', 0xF4, 0x7D };

	for ( int retry = 0; retry < 3; retry++ ) {
		mSerial->flushInput();
		mSerial->Write( init, sizeof(init) );
		if ( mSerial->Read( mDeviceInfo, sizeof(mDeviceInfo), 100 ) == sizeof(mDeviceInfo) and mDeviceInfo[0] == '4' and mDeviceInfo[1] == '7' and mDeviceInfo[2] == '1' and mDeviceInfo[8] == ACK ) {
			return true;
		}
		usleep( 50 * 1000 );
	}
	return false;
}


bool AM32::Command( const uint8_t* cmd, uint32_t len, uint32_t timeout_ms )
{
	uint8_t buf[16];
	memcpy( buf, cmd, len );
	uint16_t crc = crc16( buf, len );
	buf[len] = crc & 0xFF;
	buf[len + 1] = crc >> 8;

	mSerial->flushInput();
	mSerial->Write( buf, len + 2 );
	uint8_t ack = 0;
	return mSerial->Read( &ack, 1, timeout_ms ) == 1 and ack == ACK;
}


bool AM32::SetAddress( uint16_t address )
{
	const uint8_t cmd[4] = { CMD_SET_ADDRESS, 0x00, (uint8_t)( address >> 8 ), (uint8_t)( address & 0xFF ) };
	return Command( cmd, sizeof(cmd) );
}


bool AM32::ReadFlash( uint16_t address, uint8_t* buf, uint32_t len )
{
	for ( int retry = 0; retry < 3; retry++ ) {
		if ( not SetAddress( address ) ) {
			continue;
		}
		uint8_t cmd[4] = { CMD_READ_FLASH, (uint8_t)len, 0, 0 };
		uint16_t crc = crc16( cmd, 2 );
		cmd[2] = crc & 0xFF;
		cmd[3] = crc >> 8;
		mSerial->flushInput();
		mSerial->Write( cmd, sizeof(cmd) );

		uint8_t reply[256 + 3];
		if ( mSerial->Read( reply, len + 3, 100 + len ) != (int)( len + 3 ) ) {
			continue;
		}
		crc = crc16( reply, len );
		if ( reply[len] == ( crc & 0xFF ) and reply[len + 1] == ( crc >> 8 ) and reply[len + 2] == ACK ) {
			memcpy( buf, reply, len );
			return true;
		}
	}
	return false;
}


bool AM32::WriteFlash( uint16_t address, const uint8_t* buf, uint32_t len )
{
	if ( not SetAddress( address ) ) {
		return false;
	}

	uint8_t cmd[6] = { CMD_SET_BUFFER, 0x00, (uint8_t)( len == 256 ), (uint8_t)( len & 0xFF ), 0, 0 };
	uint16_t crc = crc16( cmd, 4 );
	cmd[4] = crc & 0xFF;
	cmd[5] = crc >> 8;
	mSerial->flushInput();
	mSerial->Write( cmd, sizeof(cmd) );
	// No ACK on this one, let the bootloader decode it before sending the payload
	usleep( 5 * 1000 );

	uint8_t payload[256 + 2];
	memcpy( payload, buf, len );
	crc = crc16( payload, len );
	payload[len] = crc & 0xFF;
	payload[len + 1] = crc >> 8;
	mSerial->flushInput();
	mSerial->Write( payload, len + 2 );
	uint8_t ack = 0;
	if ( mSerial->Read( &ack, 1, 100 + len ) != 1 or ack != ACK ) {
		gWarning() << "AM32 buffer not acknowledged on pin " << mPin << " (" << (int)ack << ")";
		return false;
	}

	const uint8_t prog[2] = { CMD_PROG_FLASH, 0x01 };
	if ( not Command( prog, sizeof(prog), 500 ) ) {
		gWarning() << "AM32 flash programming failed on pin " << mPin;
		return false;
	}
	return true;
}


std::string AM32::BackupPath( const std::string& name ) const
{
	return std::string( BACKUP_DIR ) + "/am32_pin" + std::to_string( mPin ) + "_" + name + ".bin";
}


bool AM32::SaveBackup( const std::string& name, const uint8_t* eeprom )
{
	uint8_t file[4 + 1 + EEPROM_SIZE + 2] = { 'A', 'M', '3', '2', EEPROM_SIZE };
	memcpy( &file[5], eeprom, EEPROM_SIZE );
	uint16_t crc = crc16( file, sizeof(file) - 2 );
	file[sizeof(file) - 2] = crc & 0xFF;
	file[sizeof(file) - 1] = crc >> 8;

	mkdir( BACKUP_DIR, 0755 );
	const std::string path = BackupPath( name );
	const std::string tmp = path + ".tmp";
	int fd = open( tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644 );
	if ( fd < 0 ) {
		gError() << "Cannot open " << tmp << " : " << strerror( errno );
		return false;
	}
	bool ok = ( write( fd, file, sizeof(file) ) == sizeof(file) ) and ( fsync( fd ) == 0 );
	close( fd );
	if ( not ok or rename( tmp.c_str(), path.c_str() ) != 0 ) {
		gError() << "Cannot write " << path << " : " << strerror( errno );
		return false;
	}

	uint8_t check[EEPROM_SIZE];
	if ( not LoadBackup( name, check ) or memcmp( check, eeprom, EEPROM_SIZE ) != 0 ) {
		gError() << "Backup " << path << " does not read back identical";
		return false;
	}
	gDebug() << "EEPROM of pin " << mPin << " saved to " << path;
	return true;
}


bool AM32::LoadBackup( const std::string& name, uint8_t* eeprom )
{
	const std::string path = BackupPath( name );
	uint8_t file[4 + 1 + EEPROM_SIZE + 2];
	int fd = open( path.c_str(), O_RDONLY );
	if ( fd < 0 ) {
		return false;
	}
	ssize_t len = read( fd, file, sizeof(file) );
	uint8_t extra;
	bool trailing = ( read( fd, &extra, 1 ) > 0 );
	close( fd );

	uint16_t crc = crc16( file, sizeof(file) - 2 );
	if ( len != sizeof(file) or trailing or memcmp( file, "AM32", 4 ) != 0 or file[4] != EEPROM_SIZE or file[sizeof(file) - 2] != ( crc & 0xFF ) or file[sizeof(file) - 1] != ( crc >> 8 ) or file[5] != 0x01 ) {
		gError() << "Backup " << path << " is corrupted";
		return false;
	}
	memcpy( eeprom, &file[5], EEPROM_SIZE );
	return true;
}


uint16_t AM32::crc16( const uint8_t* buf, uint32_t len )
{
	uint16_t crc = 0;
	for ( uint32_t i = 0; i < len; i++ ) {
		uint8_t b = buf[i];
		for ( int j = 0; j < 8; j++ ) {
			if ( ( ( b ^ crc ) & 0x01 ) != 0 ) {
				crc = ( crc >> 1 ) ^ 0xA001;
			} else {
				crc >>= 1;
			}
			b >>= 1;
		}
	}
	return crc;
}
