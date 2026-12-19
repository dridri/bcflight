#include "VideoMultiplexer.h"

VideoMultiplexer::VideoMultiplexer( const LuaValue& outputs )
	: VideoEncoder()
	, mOutputs( outputs )
{
}


VideoMultiplexer::~VideoMultiplexer()
{
}


void VideoMultiplexer::Setup()
{
	for ( VideoEncoder* output : mOutputs ) {
		output->Setup();
	}
}


void VideoMultiplexer::EnqueueBuffer( size_t size, void* mem, int64_t timestamp_us, int fd )
{
	for ( VideoEncoder* output : mOutputs ) {
		output->EnqueueBuffer( size, mem, timestamp_us, fd );
	}
}


void VideoMultiplexer::SetInputResolution( int width, int height, int bytesPerLine )
{
	VideoEncoder::SetInputResolution( width, height, bytesPerLine );
	for ( VideoEncoder* output : mOutputs ) {
		output->SetInputResolution( width, height, bytesPerLine );
	}
}


std::vector<VideoEncoder*> VideoMultiplexer::children() const
{
	return std::vector<VideoEncoder*>( mOutputs.begin(), mOutputs.end() );
}
