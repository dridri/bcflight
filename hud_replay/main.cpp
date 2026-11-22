#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <csignal>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <RendererHUD.h>


struct HUDFrame {
	uint64_t t;
	size_t offset;
	uint32_t size;
};


static std::string ShellQuote( const std::string& s )
{
	std::string ret = "'";
	for ( char c : s ) {
		if ( c == '\'' ) {
			ret += "'\\''";
		} else {
			ret += c;
		}
	}
	return ret + "'";
}


static std::string ReplaceExtension( const std::string& path, const std::string& ext )
{
	size_t dot = path.rfind( '.' );
	size_t slash = path.rfind( '/' );
	if ( dot == std::string::npos or ( slash != std::string::npos and dot < slash ) ) {
		return path + ext;
	}
	return path.substr( 0, dot ) + ext;
}


static bool FileExists( const std::string& path )
{
	std::ifstream f( path );
	return f.good();
}


static bool ProbeVideo( const std::string& video, uint32_t* width, uint32_t* height, uint32_t* fpsNum, uint32_t* fpsDen, std::string* startTime )
{
	std::string cmd = "ffprobe -v error -select_streams v:0 -show_entries stream=width,height,avg_frame_rate,start_time -of default=nw=1 " + ShellQuote( video );
	FILE* p = popen( cmd.c_str(), "r" );
	if ( not p ) {
		return false;
	}
	char line[256];
	while ( fgets( line, sizeof(line), p ) ) {
		std::string l( line );
		l = l.substr( 0, l.find_last_not_of( "\r\n" ) + 1 );
		std::string key = l.substr( 0, l.find( '=' ) );
		std::string value = l.substr( l.find( '=' ) + 1 );
		if ( key == "width" ) {
			*width = atoi( value.c_str() );
		} else if ( key == "height" ) {
			*height = atoi( value.c_str() );
		} else if ( key == "avg_frame_rate" ) {
			sscanf( value.c_str(), "%u/%u", fpsNum, fpsDen );
		} else if ( key == "start_time" and value != "N/A" ) {
			*startTime = value;
		}
	}
	pclose( p );
	return *width > 0 and *height > 0 and *fpsNum > 0 and *fpsDen > 0;
}


static bool LoadHUD( const std::string& path, std::vector<uint8_t>& data, std::vector<HUDFrame>& frames )
{
	std::ifstream f( path, std::ios::binary );
	if ( not f ) {
		std::cerr << "Cannot open " << path << "\n";
		return false;
	}
	data.assign( std::istreambuf_iterator<char>( f ), std::istreambuf_iterator<char>() );
	if ( data.size() < 8 or memcmp( data.data(), "BCHUD001", 8 ) != 0 ) {
		std::cerr << path << " is not a BCFlight HUD record\n";
		return false;
	}
	size_t pos = 8;
	while ( pos + 12 <= data.size() ) {
		HUDFrame frame;
		memcpy( &frame.t, &data[pos], 8 );
		memcpy( &frame.size, &data[pos + 8], 4 );
		frame.offset = pos + 12;
		if ( frame.offset + frame.size > data.size() ) {
			break;
		}
		frames.push_back( frame );
		pos = frame.offset + frame.size;
	}
	return true;
}


static bool InitEGL( uint32_t width, uint32_t height )
{
	EGLDisplay display = EGL_NO_DISPLAY;
	PFNEGLGETPLATFORMDISPLAYEXTPROC getPlatformDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress( "eglGetPlatformDisplayEXT" );
	if ( getPlatformDisplay ) {
		display = getPlatformDisplay( EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr );
	}
	if ( display == EGL_NO_DISPLAY ) {
		display = eglGetDisplay( EGL_DEFAULT_DISPLAY );
	}
	if ( display == EGL_NO_DISPLAY or not eglInitialize( display, nullptr, nullptr ) ) {
		std::cerr << "EGL initialization failed\n";
		return false;
	}
	eglBindAPI( EGL_OPENGL_ES_API );

	const EGLint configAttribs[] = {
		EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
		EGL_RED_SIZE, 8,
		EGL_GREEN_SIZE, 8,
		EGL_BLUE_SIZE, 8,
		EGL_ALPHA_SIZE, 8,
		EGL_NONE
	};
	EGLConfig config;
	EGLint count = 0;
	if ( not eglChooseConfig( display, configAttribs, &config, 1, &count ) or count == 0 ) {
		std::cerr << "No suitable EGL config\n";
		return false;
	}
	const EGLint surfaceAttribs[] = { EGL_WIDTH, (EGLint)width, EGL_HEIGHT, (EGLint)height, EGL_NONE };
	EGLSurface surface = eglCreatePbufferSurface( display, config, surfaceAttribs );
	const EGLint contextAttribs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	EGLContext context = eglCreateContext( display, config, EGL_NO_CONTEXT, contextAttribs );
	if ( surface == EGL_NO_SURFACE or context == EGL_NO_CONTEXT or not eglMakeCurrent( display, surface, surface, context ) ) {
		std::cerr << "Cannot create a " << width << "x" << height << " offscreen GL context\n";
		return false;
	}
	return true;
}


static void Usage( const char* name )
{
	std::cerr << "Usage : " << name << " <record_N.mkv | record_N.hud> [options]\n"
	          << "  -o <file>        output (default : record_N_hud.mkv, or record_N_hud.mov with --layer)\n"
	          << "  --layer          write the HUD alone with transparency (QuickTime Animation) instead of overlaying it\n"
	          << "  --root <dir>     directory that relative font and image paths start from (default : " << HUD_REPLAY_DEFAULT_ROOT << ")\n"
	          << "  --padding <n>    margin used by the HUD layout, in the 1280x720 HUD space (default : 40, as in config.lua)\n"
	          << "  --margin <n>     margin wanted on the video : positions are stretched from the center, sizes are kept (default : 10)\n"
	          << "  --size <WxH>     output size (default : video size)\n"
	          << "  --fps <n>        output frame rate (default : video frame rate)\n";
}


int main( int ac, char** av )
{
	std::string input;
	std::string output;
	std::string root = HUD_REPLAY_DEFAULT_ROOT;
	bool layer = false;
	float padding = 40.0f;
	float margin = 10.0f;
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t fpsNum = 0;
	uint32_t fpsDen = 1;

	for ( int i = 1; i < ac; i++ ) {
		std::string arg = av[i];
		if ( arg == "-o" and i + 1 < ac ) {
			output = av[++i];
		} else if ( arg == "--root" and i + 1 < ac ) {
			root = av[++i];
		} else if ( arg == "--layer" ) {
			layer = true;
		} else if ( arg == "--padding" and i + 1 < ac ) {
			padding = atof( av[++i] );
		} else if ( arg == "--margin" and i + 1 < ac ) {
			margin = atof( av[++i] );
		} else if ( arg == "--size" and i + 1 < ac ) {
			sscanf( av[++i], "%ux%u", &width, &height );
		} else if ( arg == "--fps" and i + 1 < ac ) {
			fpsNum = atoi( av[++i] );
			fpsDen = 1;
		} else if ( arg[0] != '-' and input.empty() ) {
			input = arg;
		} else {
			Usage( av[0] );
			return 1;
		}
	}
	if ( input.empty() ) {
		Usage( av[0] );
		return 1;
	}

	std::string hudPath = ReplaceExtension( input, ".hud" );
	std::string videoPath = ReplaceExtension( input, ".mkv" );
	bool haveVideo = FileExists( videoPath );
	if ( not layer and not haveVideo ) {
		std::cerr << "Video " << videoPath << " not found (use --layer to render the HUD alone)\n";
		return 1;
	}
	if ( output.empty() ) {
		output = ReplaceExtension( input, layer ? "_hud.mov" : "_hud.mkv" );
	}

	uint32_t probedWidth = 0, probedHeight = 0, probedNum = 0, probedDen = 1;
	std::string startTime = "0";
	if ( haveVideo and not ProbeVideo( videoPath, &probedWidth, &probedHeight, &probedNum, &probedDen, &startTime ) ) {
		std::cerr << "Cannot read the size and frame rate of " << videoPath << "\n";
		return 1;
	}
	if ( width == 0 or height == 0 ) {
		width = probedWidth;
		height = probedHeight;
	}
	if ( fpsNum == 0 ) {
		fpsNum = probedNum;
		fpsDen = probedDen;
	}
	if ( width == 0 or height == 0 or fpsNum == 0 ) {
		std::cerr << "No video to take the size and frame rate from, use --size and --fps\n";
		return 1;
	}

	std::vector<uint8_t> data;
	std::vector<HUDFrame> frames;
	if ( not LoadHUD( hudPath, data, frames ) ) {
		return 1;
	}
	if ( frames.empty() ) {
		std::cerr << hudPath << " contains no frame\n";
		return 1;
	}

	float ratio = 1.0f;
	uint32_t fontsize = 0;
	std::string fontpath;
	if ( not RendererHUD::ReadRecordSetup( &data[frames[0].offset], frames[0].size, &ratio, &fontsize, &fontpath ) ) {
		std::cerr << hudPath << " does not start with the HUD setup\n";
		return 1;
	}

	if ( not InitEGL( width, height ) ) {
		return 1;
	}
	glViewport( 0, 0, width, height );
	RendererHUD hud( width, height, ratio, fontsize, Vector4i(), false );
	const float halfWidth = 1280.0f * ratio / 2.0f;
	const float halfHeight = 720.0f / 2.0f;
	hud.setReplayStretch( Vector2f( ( halfWidth - margin ) / ( halfWidth - padding ), ( halfHeight - margin ) / ( halfHeight - padding ) ) );
	if ( not fontpath.empty() ) {
		std::string path = ( fontpath[0] == '/' ) ? fontpath : root + "/" + fontpath;
		if ( FileExists( path ) ) {
			hud.setFont( path );
		} else {
			std::cerr << "Default font " << path << " not found, using the embedded one\n";
		}
	}
	glViewport( 0, 0, width, height );
	glDisable( GL_DEPTH_TEST );
	glDisable( GL_CULL_FACE );
	glEnable( GL_BLEND );
	glBlendFuncSeparate( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA );
	glClearColor( 0.0f, 0.0f, 0.0f, 0.0f );

	char rawInput[256];
	snprintf( rawInput, sizeof(rawInput), "-f rawvideo -pix_fmt rgba -video_size %ux%u -framerate %u/%u -i -", width, height, fpsNum, fpsDen );
	std::string cmd = "ffmpeg -hide_banner -loglevel warning -stats -y ";
	if ( layer ) {
		cmd += std::string( rawInput ) + " -vf vflip,unpremultiply=inplace=1 -c:v qtrle ";
	} else {
		cmd += "-i " + ShellQuote( videoPath ) + " -itsoffset " + ShellQuote( startTime ) + " " + rawInput
		     + " -filter_complex \"[1:v]vflip[hud];[0:v][hud]overlay=eof_action=pass:alpha=premultiplied:format=yuv444\""
		     + " -c:v libx264 -preset veryfast -crf 18 -pix_fmt yuv420p -c:a copy ";
	}
	cmd += ShellQuote( output );
	signal( SIGPIPE, SIG_IGN );
	FILE* ffmpeg = popen( cmd.c_str(), "w" );
	if ( not ffmpeg ) {
		std::cerr << "Cannot run ffmpeg\n";
		return 1;
	}

	std::vector<uint8_t> pixels( (size_t)width * height * 4, 0 );
	const uint64_t lastT = frames.back().t;
	uint64_t count = lastT * fpsNum / ( 1000000ULL * fpsDen ) + 1;
	size_t next = 0;
	for ( uint64_t n = 0; n < count; n++ ) {
		uint64_t t = n * 1000000ULL * fpsDen / fpsNum;
		bool changed = false;
		while ( next < frames.size() and frames[next].t <= t ) {
			glClear( GL_COLOR_BUFFER_BIT );
			hud.Replay( &data[frames[next].offset], frames[next].size, root );
			changed = true;
			next++;
		}
		if ( changed ) {
			glReadPixels( 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data() );
		}
		if ( fwrite( pixels.data(), 1, pixels.size(), ffmpeg ) != pixels.size() ) {
			// ffmpeg stops reading once the video ends
			count = n;
			break;
		}
	}

	int ret = pclose( ffmpeg );
	if ( ret != 0 ) {
		std::cerr << "ffmpeg failed\n";
		return 1;
	}
	std::cerr << "Wrote " << output << " (" << frames.size() << " HUD frames, " << count << " video frames)\n";
	return 0;
}
