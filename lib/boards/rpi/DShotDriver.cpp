#include <string.h>
#include <sys/fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <mutex>
#include <GPIO.h>
#include "Board.h"
#include "DShotDriver.h"
#include "Debug.h"
#include "DRM.h"

// TODO : ifdef PI_VARIANT = 4
#include <xf86drm.h>
#include <xf86drmMode.h>

extern std::mutex __global_rpi_drm_mutex;
DShotDriver* DShotDriver::sInstance = nullptr;
uint8_t DShotDriver::sDPIMode = 7;
// Format : [ channel (R/G/B), pin bit ]
uint8_t DShotDriver::sDPIPinMap[8][28][2] = {
	{},	// invalid
	{},	// unused
	{	// mode 2, RGB565, total of 16 pins available
		{}, {}, {}, {}, // pins 0,1,2,3 unused
		{ 0, 3 }, { 0, 4 }, { 0, 5 }, { 0, 6 }, { 0, 7 },
		{ 1, 2 }, { 1, 3 }, { 1, 4 }, { 1, 5 }, { 1, 6 }, { 1, 7 },
		{ 2, 3 }, { 2, 4 }, { 2, 5 }, { 2, 6 }, { 2, 7 }
	},
	{	// mode 3, RGB565, total of 16 pins available
		{}, {}, {}, {}, // pins 0,1,2,3 unused
		{ 0, 3 }, { 0, 4 }, { 0, 5 }, { 0, 6 }, { 0, 7 },
		{}, {}, {}, // pins 10,11,12 unused
		{ 1, 2 }, { 1, 3 }, { 1, 4 }, { 1, 5 }, { 1, 6 }, { 1, 7 },
		{}, {}, // pins 18,19 unused
		{ 2, 3 }, { 2, 4 }, { 2, 5 }, { 2, 6 }, { 2, 7 }
	},
	{	// mode 4, RGB565, total of 16 pins available
		{}, {}, {}, {}, {}, // pins 0,1,2,3,4 unused
		{ 0, 3 }, { 0, 4 }, { 0, 5 }, { 0, 6 }, { 0, 7 },
		{}, {}, // pins 10,11 unused
		{ 1, 2 }, { 1, 3 }, { 1, 4 }, { 1, 5 }, { 1, 6 }, { 1, 7 },
		{}, {}, {}, // pins 18,19,20 unused
		{ 2, 3 }, { 2, 4 }, { 2, 5 }, { 2, 6 }, { 2, 7 }
	},
	{	// mode 5, RGB666, total of 18 pins available
		{}, {}, {}, {}, // pins 0,1,2,3 unused
		{ 0, 2 }, { 0, 3 }, { 0, 4 }, { 0, 5 }, { 0, 6 }, { 0, 7 },
		{ 1, 2 }, { 1, 3 }, { 1, 4 }, { 1, 5 }, { 1, 6 }, { 1, 7 },
		{ 2, 2 }, { 2, 3 }, { 2, 4 }, { 2, 5 }, { 2, 6 }, { 2, 7 }
	},
	{	// mode 6, RGB666, total of 18 pins available
		{}, {}, {}, {}, // pins 0,1,2,3 unused
		{ 0, 2 }, { 0, 3 }, { 0, 4 }, { 0, 5 }, { 0, 6 }, { 0, 7 },
		{}, {}, // pins 10,11 unused
		{ 1, 2 }, { 1, 3 }, { 1, 4 }, { 1, 5 }, { 1, 6 }, { 1, 7 },
		{}, {}, // pins 18,19 unused
		{ 2, 2 }, { 2, 3 }, { 2, 4 }, { 2, 5 }, { 2, 6 }, { 2, 7 }
	},
	{	// mode 7, RGB888, total of 24 pins available
		{}, {}, {}, {}, // pins 0,1,2,3 unused
		{ 0, 0 }, { 0, 1 }, { 0, 2 }, { 0, 3 }, { 0, 4 }, { 0, 5 }, { 0, 6 }, { 0, 7 },
		{ 1, 0 }, { 1, 1 }, { 1, 2 }, { 1, 3 }, { 1, 4 }, { 1, 5 }, { 1, 6 }, { 1, 7 },
		{ 2, 0 }, { 2, 1 }, { 2, 2 }, { 2, 3 }, { 2, 4 }, { 2, 5 }, { 2, 6 }, { 2, 7 }
	},
};
bool DShotDriver::sKilled = false;


DShotDriver* DShotDriver::instance( bool create_new )
{
	if ( !sInstance and create_new ) {
		sInstance = new DShotDriver();
	}
	return sInstance;
}


DShotDriver::DShotDriver()
{
	int fd = DRM::drmFd();

	// Step 2 : find a suitable CRTC/Connector
	uint32_t crtc_id = 0xffffffff; //87;
	uint32_t connector_id = 0xffffffff; //89;
	drmModeRes* modes = drmModeGetResources(fd);
	for ( int32_t i = 0; i < modes->count_crtcs and crtc_id == 0xffffffff; i++ ) {
		drmModeCrtcPtr crtc = drmModeGetCrtc(fd, modes->crtcs[i]);
		if ( !strcmp( crtc->mode.name, "FIXED_MODE" ) and ( crtc->width == 32 or crtc->width == 512 or crtc->width == 1024 or crtc->width == 3072 ) ) {
			crtc_id = crtc->crtc_id;
		}
		drmModeFreeCrtc(crtc);
	}
	for ( int32_t i = 0; i < modes->count_connectors and connector_id == 0xffffffff; i++ ) {
		drmModeConnectorPtr connector = drmModeGetConnector(fd, modes->connectors[i]);
		drmModeEncoderPtr encoder = drmModeGetEncoder(fd, connector->encoders[0]);
		if ( connector->connection == DRM_MODE_CONNECTED and ( connector->connector_type == DRM_MODE_CONNECTOR_DPI or connector->connector_type == DRM_MODE_CONNECTOR_DSI ) and encoder->crtc_id == crtc_id ) {
			connector_id = connector->connector_id;
		}
		drmModeFreeEncoder(encoder);
		drmModeFreeConnector(connector);
	}
	drmModeFreeResources(modes);

	gDebug() << "CRTC : " << crtc_id;
	gDebug() << "Connector : " << connector_id;
	if ( crtc_id == 0xffffffff or connector_id == 0xffffffff ) {
		gError() << "No DPI CRTC/Connector found";
		exit(3);
	}


	// Step 3 : Create and allocate buffer, then attach it to CRTC
	struct drm_mode_create_dumb creq;
	struct drm_mode_map_dumb mreq;
	uint32_t fb_id;
	drmModeCrtcPtr crtc_info = drmModeGetCrtc( fd, crtc_id );

	memset( &creq, 0, sizeof(struct drm_mode_create_dumb) );
	creq.width = crtc_info->mode.hdisplay;
	creq.height = crtc_info->mode.vdisplay;
	creq.bpp = 24;
	gDebug() << creq.width << " x " << creq.height;

	if ( drmIoctl( fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq ) < 0 ) {
		gError() << "drmIoctl DRM_IOCTL_MODE_CREATE_DUMB failed : " << strerror(errno);
		exit(3);
	}

	gDebug() << "drmModeAddFB(" << fd << ", " << creq.width << ", " << creq.height << ", " << 24 << ", " << 24 << ", " << creq.pitch << ", " << creq.handle << ", &fb_id)";
	if ( drmModeAddFB(fd, creq.width, creq.height, 24, 24, creq.pitch, creq.handle, &fb_id) ) {
		gError() << "drmModeAddFB failed : " << strerror(errno);
		exit(3);
	}
	gDebug() << "fb_id: " << fb_id;
	gDebug() << "pitch: " << creq.pitch;

	memset( &mreq, 0, sizeof(struct drm_mode_map_dumb) );
	mreq.handle = creq.handle;

	if ( drmIoctl( fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq ) ) {
		gError() << "drmIoctl DRM_IOCTL_MODE_MAP_DUMB failed : " << strerror(errno);
		exit(3);
	}

	if ( drmModeSetCrtc( fd, crtc_id, fb_id, 0, 0, &connector_id, 1, &crtc_info->mode ) ) {
		gError() << "drmModeSetCrtc() failed : " << strerror(errno);
		exit(3);
	}
	drmModeFreeCrtc(crtc_info);

	// TODO
	// struct sg_table * dma_buf_map_attachment(struct dma_buf_attachment * attach, enum dma_data_direction direction)
	// sg_table->dma_address should be the needed bus-address


	mDRMBuffer = (uint8_t*)mmap( 0, creq.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, mreq.offset );
	if ( mDRMBuffer == MAP_FAILED ) {
		gError() << "mmap fb failed : " << strerror(errno);
		exit(3);
	}

	mDRMPitch = creq.pitch;
	mDRMWidth = creq.width;
	mDRMHeight = creq.height;
	gDebug() << "DRM buffer : " << mDRMBuffer << "(" << mDRMWidth << "x" << mDRMHeight << ") [" << mDRMPitch << "]";
	memset( mDRMBuffer, 0, mDRMPitch * mDRMHeight );

	atexit( []() { DShotDriver::AtExit(); });
}


DShotDriver::~DShotDriver()
{
}


void DShotDriver::AtExit()
{
	if ( sInstance ) {
		sInstance->Kill();
	}
}


void DShotDriver::Kill() noexcept
{
	fDebug();
	sKilled = true;
	for ( uint8_t retry = 0; retry < 10; retry++ ) {
		for ( auto iter = mPinValues.begin(); iter != mPinValues.end(); ++iter ) {
			mFlatValues[iter->first] = true;
			mPinValues[iter->first] = 0;
		}
		_Update();
		usleep( 1000 );
	}
	memset( mDRMBuffer, 0, mDRMPitch * mDRMHeight );
	// Once the DRM master is gone, fbcon is restored on every output, including the DPI
	for ( auto iter = mPinValues.begin(); iter != mPinValues.end(); ++iter ) {
		GPIO::setPUD( iter->first, GPIO::PullUp );
		GPIO::setMode( iter->first, GPIO::Input );
	}
}


void DShotDriver::setPinValue( uint32_t pin, uint16_t value, bool telemetry )
{
	if ( mPinValues.find(pin) == mPinValues.end() or mFlatValues[pin] ) {
		gDebug() << "Setting pin " << pin << " to Alt2";
		GPIO::setMode( pin, GPIO::Alt2 );
	}

	value = (value << 1) | telemetry;
	mPinValues[pin] = ( value << 4 ) | ( (value ^ (value >> 4) ^ (value >> 8)) & 0x0F );
	mFlatValues[pin] = false;
}


void DShotDriver::disablePinValue( uint32_t pin )
{
	// Released to the ESC pull-up rather than driven flat, so that no DPI output (e.g. fbcon) can reach the ESC
	GPIO::setPUD( pin, GPIO::PullUp );
	GPIO::setMode( pin, GPIO::Input );

	mFlatValues[pin] = true;
	mPinValues[pin] = 0xFFFFFFFF;
}


void DShotDriver::Update()
{
	if ( sKilled ) {
		return;
	}
	_Update();
}


void DShotDriver::_Update()
{
	// uint16_t valueFlat[DSHOT_MAX_OUTPUTS] = { 0 };
	uint16_t valueMap[DSHOT_MAX_OUTPUTS] = { 0 };
	uint16_t channelMap[DSHOT_MAX_OUTPUTS] = { 0 };
	uint16_t bitmaskMap[DSHOT_MAX_OUTPUTS] = { 0 };
	uint8_t count = 0;

	for ( auto iter = mPinValues.begin(); iter != mPinValues.end(); ++iter ) {
		if ( iter->second == 0xFFFFFFFF ) {
			continue;
		}
		// valueFlat[count] = mFlatValues[iter->first];
		valueMap[count] = uint16_t(iter->second);
		uint8_t* mapped = sDPIPinMap[sDPIMode][iter->first];
		channelMap[count] = mapped[0];
		bitmaskMap[count] = mapped[1];
		count++;
		// Reset telemetry request
		uint16_t value = ( iter->second >> 4 ) & 0b111111111110;
		iter->second = ( value << 4 ) | ( (value ^ (value >> 4) ^ (value >> 8)) & 0x0F );
	}

	const uint32_t bitwidth = 32; // mDRMWidth / 16;
	const uint32_t t0h = bitwidth * 1250 / 3333;
	uint8_t outbuf[16 * bitwidth * 3];
	memset( outbuf, 0, 16 * bitwidth * 3 );
	for ( uint32_t ivalue = 0; ivalue < count; ivalue++ ) {
		uint16_t value = valueMap[ivalue];
		uintptr_t map = channelMap[ivalue];
		uintptr_t bitmask = ( 1 << bitmaskMap[ivalue] );
		uint8_t* bPointer = outbuf;
		for ( int8_t i = 15; i >= 0; i-- ) {
			uint8_t repeat = t0h << ((value >> i) & 1);
			uint8_t rep = repeat;
			while ( rep-- > 0 ) {
				*(bPointer + map) |= bitmask;
				bPointer += 3;
			}
			bPointer += 3 * (bitwidth - repeat);
		}
	}

	memcpy( mDRMBuffer, outbuf, 16 * bitwidth * 3 );
	// for ( uint32_t y = 0; y < mDRMHeight; y++ ) {
		// memcpy( mDRMBuffer + y * mDRMPitch, outbuf, 16 * bitwidth * 3 );
	// }
}

