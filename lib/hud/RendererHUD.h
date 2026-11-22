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

#ifndef RENDERERHUD_H
#define RENDERERHUD_H

#include <GLES2/gl2.h>
#include <vector>
#include <map>
#include <string>
#include <cstring>
#include "Vector.h"
#include "Matrix.h"
#include "Font.h"

class Controller;

typedef struct VideoStats {
	VideoStats(int w = 0, int h = 0, int f = 0, uint32_t p = 0, const std::string& wb = "", const std::string& e = "")
		: width(w)
		, height(h)
		, fps(f)
		, photo_id(p)
		, vtxPower( -1 )
		, vtxPowerDbm( -1 )
		, vtxFrequency( 0 )
		, vtxChannel( 0 )
		{
			strncpy( whitebalance, wb.c_str(), 32 );
			strncpy( exposure, e.c_str(), 32 );
			memset( vtxBand, 0, sizeof(vtxBand) );
		}
	int width;
	int height;
	int fps;
	uint32_t photo_id;
	char whitebalance[32];
	char exposure[32];
	int8_t vtxPower;
	int8_t vtxPowerDbm;
	uint16_t vtxFrequency;
	uint8_t vtxChannel;
	char vtxBand[16];
} VideoStats;

typedef struct LinkStats {
	LinkStats()
		: qual(0)
		, level(0)
		, noise(0)
		, channel(0)
		, source(0)
		{}
	int qual;
	int level;
	int noise;
	int channel;
	char source;
} LinkStats;

typedef enum {
	Rate = 0,
	Stabilize = 1,
	ReturnToHome = 2,
	Follow = 3,
} DroneMode;

typedef struct DroneStats {
	DroneStats()
		: armed(false)
		, mode(DroneMode::Rate)
		, ping(0)
		, blackBoxId(0)
		, cpuUsage(0)
		, memUsage(0)
		, thrust(0)
		, acceleration(0)
		, rpy(Vector3f())
		, batteryLevel(0)
		, batteryVoltage(0)
		, batteryTotalCurrent(0)
		{}
	// Status
	bool armed;
	DroneMode mode;
	uint32_t ping;
	uint32_t blackBoxId;
	// CPU
	uint32_t cpuUsage;
	uint32_t memUsage;
	// Attitude
	float thrust;
	float acceleration;
	Vector3f rpy;
	Vector3f gpsLocation;
	float gpsSpeed;
	uint32_t gpsSatellitesSeen;
	uint32_t gpsSatellitesUsed;
	bool smoothControl;
	// Battery
	float batteryLevel;
	float batteryVoltage;
	uint32_t batteryTotalCurrent;
	// ESCs
	std::vector<float> escTemperatures;
	// Other
	std::string username;
	std::vector< std::string > messages;
} DroneStats;

class RendererHUD
{
public:
	typedef enum {
		START = 0,
		CENTER = 1,
		END = 2,
	} TextAlignment;
	// render_region is top,bottom,left,right
	RendererHUD( int width, int height, float ratio, uint32_t fontsize, Vector4i render_region = Vector4i( 10, 10, 20, 20 ), bool barrel_correction = true );
	virtual ~RendererHUD();

	virtual void Compute() {}
	virtual void Render( DroneStats* dronestats, float localVoltage, VideoStats* videostats, LinkStats* iwstats ) {}

	void RenderQuadTexture( GLuint textureID, int x, int y, int width, int height, bool hmirror = false, bool vmirror = false, const Vector4f& color = { 1.0f, 1.0f, 1.0f, 1.0f } );
	// RenderText with default font
	void RenderText( int x, int y, const std::string& text, uint32_t color, float size = 1.0f, TextAlignment halign = TextAlignment::START, TextAlignment valign = TextAlignment::START );
	void RenderText( int x, int y, const std::string& text, const Vector4f& color, float size = 1.0f, TextAlignment halign = TextAlignment::START, TextAlignment valign = TextAlignment::START, Vector4f outlineColor = Vector4f(), Vector4f shadowColor = Vector4f() );
	// RenderText with explicit font (nullptr = default font)
	void RenderText( Font* font, int x, int y, const std::string& text, uint32_t color, float size = 1.0f, TextAlignment halign = TextAlignment::START, TextAlignment valign = TextAlignment::START );
	void RenderText( Font* font, int x, int y, const std::string& text, const Vector4f& color, float size = 1.0f, TextAlignment halign = TextAlignment::START, TextAlignment valign = TextAlignment::START, Vector4f outlineColor = Vector4f(), Vector4f shadowColor = Vector4f()  );
	void RenderImage( int x, int y, int width, int height, uintptr_t img );
	Vector2f VR_Distort( const Vector2f& coords );

	void RenderRoundedRect( int x, int y, int width, int height, int radius, const Vector4f& bgColor, int strokeWidth = 0, const Vector4f& strokeColor = Vector4f() );
	void RenderGauge( float cx, float cy, float radius, float inner_ratio, float angle_start, float angle_span, float fill, const Vector4f& color, const Vector4f& bgColor = Vector4f(), const Vector4f& outerGlowColor = Vector4f(), const Vector4f& innerGlowColor = Vector4f() );

	void PreRender();
	// Set/replace the default font (empty path = fallback to embedded font32)
	void setFont( const std::string& path );
	// Load an additional font and return it — caller owns the pointer
	Font* loadFont( const std::string& path, uint32_t pixelSize );
	void setNightMode( bool m ) { mNightMode = m; }
	void setStereo( bool en ) { mStereo = en; if ( not mStereo ) { m3DStrength = 0.0f; } }
	void set3DStrength( float strength ) { m3DStrength = strength; }
	uintptr_t LoadImage( const std::string& path ) { return reinterpret_cast<uintptr_t>( LoadTexture(path) ); };

	Font* defaultFont() { return mDefaultFont; }
	bool nightMode() { return mNightMode; }

	// Draw calls recording, replayed offline by hud_replay
	void setRecording( bool enabled );
	bool recording() const { return mRecording; }
	void TakeRecord( std::vector<uint8_t>& out );
	void Replay( const uint8_t* data, size_t size, const std::string& root );
	void setReplayStretch( const Vector2f& stretch ) { mReplayStretch = stretch; }
	static bool ReadRecordSetup( const uint8_t* data, size_t size, float* ratio, uint32_t* fontsize, std::string* fontpath );

protected:
	typedef struct {
		float u, v;
		float x, y;
	} FastVertex;

	typedef struct {
		float u, v;
		uint32_t color;
		float x, y;
	} FastVertexColor;

	typedef struct {
		uint32_t mShader;
		uint32_t mVertexShader;
		uint32_t mFragmentShader;
		uint32_t mVertexTexcoordID;
		uint32_t mVertexColorID;
		uint32_t mVertexPositionID;
		uint32_t mMatrixProjectionID;
		uint32_t mDistorID;
		uint32_t mOffsetID;
		uint32_t mScaleID;
		uint32_t mColorID;
	} Shader;

	typedef struct : public Shader {
		uint32_t mGlowColorID;
	} GaugeShader;

	typedef struct {
		uint32_t width;
		uint32_t height;
		uint32_t* data;
		uint32_t glID;
	} Texture;

	int LoadVertexShader( RendererHUD::Shader* target, const void* data, size_t size );
	int LoadFragmentShader( RendererHUD::Shader* target, const void* data, size_t size );
	void createPipeline( Shader* target );
	Texture* LoadTexture( const std::string& filename );
	Texture* LoadTexture( const uint8_t* data, uint32_t datalen );
	void LoadPNG( Texture* tex, std::istream& filename );

	void FontMeasureString( const std::string& str, int* width, int* height );
	int32_t CharacterWidth( Texture* tex, unsigned char c );
	int32_t CharacterHeight( Texture* tex, unsigned char c );
	int32_t CharacterYOffset( Texture* tex, unsigned char c );

	void DrawArrays( RendererHUD::Shader& shader, int mode, uint32_t ofs, uint32_t count, const Vector2f& offset = Vector2f() );

	template<typename T> void RecordPut( const T& v );
	void RecordPut( const std::string& s );
	void RecordPut( const Vector4f& v );
	void RecordState();
	uint16_t RecordFont( Font* font );
	uint16_t RecordImage( Texture* tex );
	Vector2f ReplayShift( float x, float y ) const;

	uint32_t mDisplayWidth;
	uint32_t mDisplayHeight;
	uint32_t mWidth;
	uint32_t mHeight;
	uint32_t mBorderTop;
	uint32_t mBorderBottom;
	uint32_t mBorderLeft;
	uint32_t mBorderRight;
	bool mStereo;
	bool mNightMode;
	bool mBarrelCorrection;
	float m3DStrength;
	bool mBlinkingViews;
	float mHUDTick;

	Matrix* mMatrixProjection;
	uint32_t mQuadVBO;
	Shader mFlatShader;
	uint32_t mExposureID;
	uint32_t mGammaID;

	Font*    mDefaultFont;
	uint32_t mFontSize;
	uint32_t mFontHeight;
	std::string mFontPath;
	Shader   mTextShader;
	uint32_t mTextOutlineColorID;
	uint32_t mTextShadowColorID;

	Shader mRRectShader;
	uint32_t mRRectSizeID;
	uint32_t mRRectRadiusID;
	uint32_t mRRectStrokeWID;
	uint32_t mRRectStrokeCID;

	GaugeShader   mGaugeShader;
	uint32_t mGaugeVBO;
	uint32_t mGaugeCenterID;
	uint32_t mGaugeRadiusID;
	uint32_t mGaugeInnerRatioID;

	std::string mWhiteBalance;
	std::string mExposureMode;
	float mWhiteBalanceTick;
	uint32_t mLastPhotoID;
	float mPhotoTick;

	float mRatio;
	std::map< const Font*, std::pair< std::string, uint32_t > > mFontSources;
	std::map< const Texture*, std::string > mImageSources;
	bool mRecording;
	bool mRecordSetupDone;
	bool mRecordNightMode;
	std::vector< uint8_t > mRecord;
	std::map< const void*, uint16_t > mRecordIds;
	uint16_t mRecordNextId;
	std::map< uint16_t, Font* > mReplayFonts;
	std::map< uint16_t, Texture* > mReplayImages;
	Vector2f mReplayStretch;
};

#endif // RENDERERHUD_H
