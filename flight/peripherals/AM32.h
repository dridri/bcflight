#pragma once

#include <stdint.h>
#include "ESC.h"

class SoftSerial;

class AM32 : public ESC
{
public:
	AM32( uint32_t pin );
	~AM32();

	bool Enter();
	void Exit();

	std::string firmware() const;
	std::vector<Setting> Read();
	bool Set( uint16_t id, int32_t value );
	bool Write();

private:
	static const uint32_t EEPROM_SIZE = 184;

	bool Connect();
	bool Command( const uint8_t* cmd, uint32_t len, uint32_t timeout_ms = 100 );
	bool SetAddress( uint16_t address );
	bool ReadFlash( uint16_t address, uint8_t* buf, uint32_t len );
	bool WriteFlash( uint16_t address, const uint8_t* buf, uint32_t len );
	std::string BackupPath( const std::string& name ) const;
	bool SaveBackup( const std::string& name, const uint8_t* eeprom );
	bool LoadBackup( const std::string& name, uint8_t* eeprom );
	static uint16_t crc16( const uint8_t* buf, uint32_t len );

	uint32_t mPin;
	SoftSerial* mSerial;
	uint8_t mDeviceInfo[9];
	uint16_t mEepromAddress;
	uint16_t mFileNameAddress;
	std::string mFileName;
	uint8_t mEeprom[EEPROM_SIZE];
	uint8_t mEepromWritten[EEPROM_SIZE];
	bool mEepromValid;
};
