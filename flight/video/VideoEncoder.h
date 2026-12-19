#ifndef VIDEOENCODER_H
#define VIDEOENCODER_H

#include <stdint.h>
#include <vector>
#include "Lua.h"
#include "Link.h"
#include "Recorder.h"

class VideoEncoder
{
public:
	VideoEncoder();
	~VideoEncoder();
	virtual void Setup() = 0;
	virtual void EnqueueBuffer( size_t size, void* mem, int64_t timestamp_us, int fd = -1 ) = 0;
	virtual void SetInputResolution( int width, int height, int bytesPerLine = 0 );

	template<typename T> T* find() {
		if ( T* self = dynamic_cast<T*>( this ) ) {
			return self;
		}
		for ( VideoEncoder* child : children() ) {
			if ( T* found = child->find<T>() ) {
				return found;
			}
		}
		return nullptr;
	}

protected:
	virtual std::vector<VideoEncoder*> children() const { return {}; }

	LUA_PROPERTY("recorder") Recorder* mRecorder;
	LUA_PROPERTY("link") Link* mLink;
	uint32_t mRecorderTrackId;
	uint32_t mInputWidth;
	uint32_t mInputHeight;
	uint32_t mInputBytesPerLine;
};

#endif // VIDEOENCODER_H
