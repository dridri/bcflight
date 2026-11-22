#if ( BUILD_HUD == 1 )

#include <Main.h>
#include <RendererHUDNeo.h>
#include <limits>
#include "Camera.h"
#include "HUD.h"
#include "Recorder.h"
#include <GLContext.h>
#include <Stabilizer.h>
#include <IMU.h>
#include <Link.h>
#include <Config.h>
#include <Sensor.h>
#include <Controller.h>
#include <DShotTelemetry.h>
#include <peripherals/SmartAudio.h>


HUD::HUD()
	: Thread( "HUD" )
	, mGLContext( nullptr )
	, mRendererHUD( nullptr )
	, mNightMode( false )
	, mHUDFramerate( 30 )
	, mWaitTicks( 0 )
	, mShowFrequency( false )
	, mAccelerationAccum( 0.0f )
	, mFrameTop( 0 )
	, mFrameBottom( 0 )
	, mFrameLeft( 0 )
	, mFrameRight( 0 )
	, mRatio( 1.0f )
	, mFontSize( 60 )
	, mCorrection( false )
	, mStereo( false )
	, mStereoStrength( 0.004f )
	, mReady( false )
	, mVTX( nullptr )
{

	mGLContext = GLContext::instance();
	// Start();

	mGLContext->runOnGLThread( [this]() {
		gDebug() << "HUD Init 1";
		Vector4i render_region = Vector4i( mFrameTop, mFrameBottom, mFrameLeft, mFrameRight );
		gDebug() << "HUD Init 2";
		mRendererHUD = new RendererHUD( mGLContext->glWidth(), mGLContext->glHeight(), mRatio, mFontSize, render_region, false );
		gDebug() << "HUD Init 3 (" << mFontPath << ")";
		if ( !mFontPath.empty() ) {
			mRendererHUD->setFont( mFontPath );
		}
		mRendererHUD->setStereo( false );
		gDebug() << "HUD Init 4";
	}, false );

	mGLContext->addLayer( [this]() {
		RecordFrame();
	}, std::numeric_limits<int32_t>::max() );
}


void HUD::RecordFrame()
{
	if ( not mRendererHUD ) {
		return;
	}
	Recorder* recorder = nullptr;
	for ( Recorder* r : Recorder::recorders() ) {
		if ( r->recording() ) {
			recorder = r;
			break;
		}
	}
	if ( not recorder ) {
		if ( mRendererHUD->recording() ) {
			mRendererHUD->setRecording( false );
		}
		return;
	}
	if ( not mRendererHUD->recording() ) {
		mRendererHUD->setRecording( true );
		return;
	}
	std::vector<uint8_t> frame;
	mRendererHUD->TakeRecord( frame );
	if ( not recorder->WriteHUD( Board::GetTicks(), frame ) ) {
		// Restart from scratch so that the first written frame carries the setup and all resource definitions
		mRendererHUD->setRecording( false );
	}
}


HUD::~HUD()
{
}


const uint32_t HUD::width() const
{
	return mGLContext->glWidth();
}


const uint32_t HUD::height() const
{
	return mGLContext->glHeight();
}


bool HUD::run()
{
	if ( not mReady ) {
		mReady = true;
		setFrequency( mHUDFramerate );
		mVTX = Main::instance()->config()->Object<SmartAudio>( "vtx" );

		mGLContext->runOnGLThread( [this]() {
			gDebug() << "Initializing HUD renderer 1";
			Config* config = Main::instance()->config();
			gDebug() << "Initializing HUD renderer 2";
			Vector4i render_region = Vector4i( mFrameTop, mFrameBottom, mFrameLeft, mFrameRight );
			gDebug() << "Initializing HUD renderer 3";
			mRendererHUD = new RendererHUDNeo( mGLContext->glWidth(), mGLContext->glHeight(), mRatio, mFontSize, render_region, mCorrection );
			gDebug() << "Initializing HUD renderer 4";
			if ( !mFontPath.empty() ) {
				mRendererHUD->setFont( mFontPath );
			}
			gDebug() << "Initializing HUD renderer 5";
			mRendererHUD->setStereo( mStereo );
			mRendererHUD->set3DStrength( mStereoStrength );
			mRendererHUD->setStereo( false );
			mRendererHUD->set3DStrength( 0.0f );
			gDebug() << "Initializing HUD renderer 6";
		}, true );
/*
		mGLContext->addLayer( [this]() {
			mRendererHUD->PreRender();
			mRendererHUD->Render( &mDroneStats, 0.0f, &mVideoStats, &mLinkStats );
			mImagesMutex.lock();
			for ( std::pair< uintptr_t, Image > image : mImages ) {
				Image img = image.second;
				mRendererHUD->RenderImage( mFrameLeft + img.x, mFrameTop + img.y, img.width, img.height, img.img );
			}
			mImagesMutex.unlock();

			if ( false ) {
				uint32_t time = Board::GetTicks() / 1000;
				uint32_t minuts = time / ( 1000 * 60 );
				uint32_t seconds = ( time / 1000 ) % 60;
				uint32_t ms = time % 1000;
				char txt[256];
				sprintf( txt, "%02d:%02d:%03d", minuts, seconds, ms );
				mRendererHUD->RenderText( 200, 200, txt, 0xFFFFFFFF, 4.0f, RendererHUD::TextAlignment::CENTER );
			}
		});
*/
	}

	if ( frequency() != mHUDFramerate ) {
		setFrequency( mHUDFramerate );
	}

	return true;

	Controller* controller = Main::instance()->controller();
	Stabilizer* stabilizer = Main::instance()->stabilizer();
	IMU* imu = Main::instance()->imu();
	PowerThread* powerThread = Main::instance()->powerThread();
	Camera* camera = Main::instance()->camera();
	DShotTelemetry* dshotTelemetry = DShotTelemetry::instance();

	mFrameRate = min( camera ? camera->framerate() : 0, mGLContext->displayFrameRate() );

	if ( mNightMode != mRendererHUD->nightMode() ) {
		mRendererHUD->setNightMode( mNightMode );
	}

	DroneStats dronestats;
	LinkStats linkStats;
	VideoStats videoStats;

	dronestats.username = Main::instance()->username();
	dronestats.messages = Board::messages();
	dronestats.blackBoxId = Main::instance()->blackbox()->id();
	dronestats.cpuUsage = Board::CPULoad();
	dronestats.memUsage = Board::MemoryUsage();
	if ( controller and stabilizer ) {
		dronestats.armed = stabilizer->armed();
		dronestats.mode = (DroneMode)stabilizer->mode();
		dronestats.ping = controller->ping();
		dronestats.thrust = stabilizer->thrust();
		dronestats.smoothControl = controller->rpySmoothing();
	}
	if ( dshotTelemetry ) {
		dronestats.escTemperatures.clear();
		for ( DShot* esc : dshotTelemetry->escs() ) {
			dronestats.escTemperatures.push_back( dshotTelemetry->escData( esc ).temperature );
		}
	}
	if ( imu ) {
		mAccelerationAccum = ( mAccelerationAccum * 0.995f + imu->acceleration().length() * 0.005f );
		dronestats.acceleration = mAccelerationAccum;
		dronestats.rpy = imu->RPY();
		if ( Sensor::GPSes().size() > 0 ) {
			dronestats.gpsLocation = imu->gpsLocation();
			dronestats.gpsSpeed = imu->gpsSpeed();
			dronestats.gpsSatellitesSeen = imu->gpsSatellitesSeen();
			dronestats.gpsSatellitesUsed = imu->gpsSatellitesUsed();
		} else {
			dronestats.gpsSpeed = NAN;
		}
	}
	if ( powerThread ) {
		dronestats.batteryLevel = powerThread->BatteryLevel();
		dronestats.batteryVoltage = powerThread->VBat();
		dronestats.batteryTotalCurrent = (uint32_t)( powerThread->CurrentTotal() * 1000 );
	}
	if ( controller and controller->link() ) {
		linkStats.qual = controller->link()->RxQuality();
		linkStats.level = controller->link()->RxLevel();
		linkStats.noise = 0;
		linkStats.channel = ( mShowFrequency ? controller->link()->Frequency() : controller->link()->Channel() );
		linkStats.source = 0;
	}

	if ( camera ) {
		videoStats.width = (int)camera->width();
		videoStats.height = (int)camera->height();
		videoStats.fps = (int)camera->framerate();
		strncpy( videoStats.whitebalance, camera->whiteBalance().c_str(), sizeof(videoStats.whitebalance) );
		// strncpy( video_stats.whitebalance, camera->whiteBalance().c_str(), 32 );
		// strncpy( video_stats.exposure, camera->exposureMode().c_str(), 32 );
		// video_stats.photo_id = camera->getLastPictureID();
	}
	if ( mVTX ) {
		videoStats.vtxPower = (int8_t)mVTX->getPower();
		videoStats.vtxPowerDbm = mVTX->getPowerDbm();
		videoStats.vtxFrequency = mVTX->getFrequency();
		videoStats.vtxChannel = mVTX->getChannel();
		strncpy( videoStats.vtxBand, mVTX->getBandName().c_str(), sizeof(videoStats.vtxBand) );
	}


	mDroneStats = dronestats;
	mLinkStats = linkStats;
	memcpy( &mVideoStats, &videoStats, sizeof(VideoStats) );

	return true;
}


uintptr_t HUD::LoadImage( const std::string& path )
{
	uintptr_t ret = 0;
	mGLContext->runOnGLThread( [this, &ret, path]() {
		ret = mRendererHUD->LoadImage( path );
	}, true);
	return ret;
}


void HUD::ShowImage( int32_t x, int32_t y, uint32_t w, uint32_t h, const uintptr_t img )
{
	mImagesMutex.lock();
	if ( mImages.find(img) == mImages.end() ) {
		Image struc = { img, x, y, w, h };
		mImages.insert( std::make_pair( img, struc ) );
	}
	mImagesMutex.unlock();
}


void HUD::HideImage( const uintptr_t img )
{
	mImagesMutex.lock();
	if ( mImages.find(img) != mImages.end() ) {
		mImages.erase( img );
	}
	mImagesMutex.unlock();
}


uintptr_t testimg = 0;
void HUD::AddLayer( const std::function<void()>& func )
{
	mGLContext->addLayer( [this, func]() {
		// if ( !testimg ) {
			// testimg = mRendererHUD->LoadImage( "data/hud-background.png" );
		// }
		// mRendererHUD->PreRender();
		// mRendererHUD->RenderImage( 0, 0, mGLContext->glWidth(), mGLContext->glHeight(), testimg );
		func();
		// mRendererHUD->RenderQuadTexture( mRendererHUD->defaultFont()->glTextureID(), 0, 0, 1200, 1200 );
	} );
}


void HUD::PrintText( int32_t x, int32_t y, const std::string& text, uint32_t color_, TextAlignment halign, TextAlignment valign, uint32_t outlineColor_, uint32_t shadowColor_ )
{
	Vector4f color = Vector4f( (float)( color_ & 0xFF ) / 256.0f, (float)( ( color_ >> 8 ) & 0xFF ) / 256.0f, (float)( ( color_ >> 16 ) & 0xFF ) / 256.0f, (float)( ( color_ >> 24 ) & 0xFF ) / 256.0f );
	Vector4f outlineColor = Vector4f( (float)( outlineColor_ & 0xFF ) / 256.0f, (float)( ( outlineColor_ >> 8 ) & 0xFF ) / 256.0f, (float)( ( outlineColor_ >> 16 ) & 0xFF ) / 256.0f, (float)( ( outlineColor_ >> 24 ) & 0xFF ) / 256.0f );
	Vector4f shadowColor = Vector4f( (float)( shadowColor_ & 0xFF ) / 256.0f, (float)( ( shadowColor_ >> 8 ) & 0xFF ) / 256.0f, (float)( ( shadowColor_ >> 16 ) & 0xFF ) / 256.0f, (float)( ( shadowColor_ >> 24 ) & 0xFF ) / 256.0f );
	mRendererHUD->RenderText( x, y, text, color, mRendererHUD->defaultFont()->swScale(), (RendererHUD::TextAlignment)halign, (RendererHUD::TextAlignment)valign, outlineColor, shadowColor );
}


void HUD::PrintTextFont( Font* font, int32_t x, int32_t y, const std::string& text, uint32_t color_, TextAlignment halign, TextAlignment valign, uint32_t outlineColor_, uint32_t shadowColor_ )
{
	Vector4f color = Vector4f( (float)( color_ & 0xFF ) / 256.0f, (float)( ( color_ >> 8 ) & 0xFF ) / 256.0f, (float)( ( color_ >> 16 ) & 0xFF ) / 256.0f, (float)( ( color_ >> 24 ) & 0xFF ) / 256.0f );
	Vector4f outlineColor = Vector4f( (float)( outlineColor_ & 0xFF ) / 256.0f, (float)( ( outlineColor_ >> 8 ) & 0xFF ) / 256.0f, (float)( ( outlineColor_ >> 16 ) & 0xFF ) / 256.0f, (float)( ( outlineColor_ >> 24 ) & 0xFF ) / 256.0f );
	Vector4f shadowColor = Vector4f( (float)( shadowColor_ & 0xFF ) / 256.0f, (float)( ( shadowColor_ >> 8 ) & 0xFF ) / 256.0f, (float)( ( shadowColor_ >> 16 ) & 0xFF ) / 256.0f, (float)( ( shadowColor_ >> 24 ) & 0xFF ) / 256.0f );
	mRendererHUD->RenderText( font, x, y, text, color, font->swScale(), (RendererHUD::TextAlignment)halign, (RendererHUD::TextAlignment)valign, outlineColor, shadowColor );
}


Font* HUD::LoadFont( const std::string& path, uint32_t pixelSize, float swScale )
{
	Font* font = nullptr;
	mGLContext->runOnGLThread( [this, &font, path, pixelSize, swScale]() {
		font = mRendererHUD->loadFont( path, pixelSize );
		font->setSwScale( swScale );
	}, true );
	return font;
}


void HUD::RenderRoundedRect( int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t radius, uint32_t bgColor, uint32_t strokeWidth, uint32_t strokeColor )
{
	Vector4f bg = Vector4f( (float)( bgColor & 0xFF ) / 256.0f, (float)( ( bgColor >> 8 ) & 0xFF ) / 256.0f, (float)( ( bgColor >> 16 ) & 0xFF ) / 256.0f, (float)( ( bgColor >> 24 ) & 0xFF ) / 256.0f );
	Vector4f stroke = Vector4f( (float)( strokeColor & 0xFF ) / 256.0f, (float)( ( strokeColor >> 8 ) & 0xFF ) / 256.0f, (float)( ( strokeColor >> 16 ) & 0xFF ) / 256.0f, (float)( ( strokeColor >> 24 ) & 0xFF ) / 256.0f );
	mRendererHUD->RenderRoundedRect( x, y, w, h, radius, bg, strokeWidth, stroke );
}


void HUD::RenderGauge( float cx, float cy, float radius, float inner_ratio, float angle_start, float angle_span, float fill, uint32_t color_, uint32_t bgColor_, uint32_t outerGlowColor_, uint32_t innerGlowColor_ )
{
	Vector4f color = Vector4f( (float)( color_ & 0xFF ) / 256.0f, (float)( ( color_ >> 8 ) & 0xFF ) / 256.0f, (float)( ( color_ >> 16 ) & 0xFF ) / 256.0f, (float)( ( color_ >> 24 ) & 0xFF ) / 256.0f );
	Vector4f bgColor = Vector4f( (float)( bgColor_ & 0xFF ) / 256.0f, (float)( ( bgColor_ >> 8 ) & 0xFF ) / 256.0f, (float)( ( bgColor_ >> 16 ) & 0xFF ) / 256.0f, (float)( ( bgColor_ >> 24 ) & 0xFF ) / 256.0f );
	Vector4f outerGlowColor = Vector4f( (float)( outerGlowColor_ & 0xFF ) / 256.0f, (float)( ( outerGlowColor_ >> 8 ) & 0xFF ) / 256.0f, (float)( ( outerGlowColor_ >> 16 ) & 0xFF ) / 256.0f, (float)( ( outerGlowColor_ >> 24 ) & 0xFF ) / 256.0f );
	Vector4f innerGlowColor = Vector4f( (float)( innerGlowColor_ & 0xFF ) / 256.0f, (float)( ( innerGlowColor_ >> 8 ) & 0xFF ) / 256.0f, (float)( ( innerGlowColor_ >> 16 ) & 0xFF ) / 256.0f, (float)( ( innerGlowColor_ >> 24 ) & 0xFF ) / 256.0f );
	mRendererHUD->RenderGauge( cx, cy, radius, inner_ratio, angle_start, angle_span, fill, color, bgColor, outerGlowColor, innerGlowColor );
}


void HUD::RenderImage( int32_t x, int32_t y, uint32_t w, uint32_t h, const uintptr_t img )
{
	mRendererHUD->RenderImage( x, y, w, h, img );
}


#endif // ( BUILD_HUD == 1 )
