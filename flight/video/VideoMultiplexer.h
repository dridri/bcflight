#ifndef VIDEOMULTIPLEXER_H
#define VIDEOMULTIPLEXER_H

#include <list>
#include "VideoEncoder.h"


LUA_CLASS class VideoMultiplexer : public VideoEncoder
{
public:
	LUA_EXPORT VideoMultiplexer( const LuaValue& outputs );
	~VideoMultiplexer();
	void Setup();
	void EnqueueBuffer( size_t size, void* mem, int64_t timestamp_us, int fd = -1 );
	void SetInputResolution( int width, int height, int bytesPerLine = 0 );

protected:
	std::vector<VideoEncoder*> children() const;

	std::list<VideoEncoder*> mOutputs;
};

#endif // VIDEOMULTIPLEXER_H
