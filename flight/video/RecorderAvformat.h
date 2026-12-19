#ifndef RECORDERAVFORMAT_H
#define RECORDERAVFORMAT_H

extern "C" {
	#include <libavformat/avformat.h>
	#include <libavcodec/avcodec.h>
};
#include <atomic>
#include "Recorder.h"
#include "Thread.h"

LUA_CLASS class RecorderAvformat : public Recorder, protected Thread
{
public:
	LUA_EXPORT RecorderAvformat();
	~RecorderAvformat();
	LUA_EXPORT virtual bool recording();
	LUA_EXPORT virtual void Stop();
	LUA_EXPORT virtual void Start();

	virtual uint32_t AddAudioTrack( const std::string& format, uint32_t channels, uint32_t sample_rate, const std::string& extension );
	virtual uint32_t AddVideoTrack( const std::string& format, uint32_t width, uint32_t height, uint32_t average_fps, const std::string& extension );
	virtual void WriteSample( uint32_t track_id, uint64_t record_time_us, void* buf, uint32_t buflen, bool keyframe = false );

	virtual void WriteGyro( uint64_t record_time_us, const Vector3f& gyro, const Vector3f& accel = Vector3f() );
	virtual bool WriteHUD( uint64_t record_time_us, std::vector<uint8_t>& frame );

protected:
	typedef struct {
		uint32_t id;
		AVStream* stream;
		TrackType type;
		char format[32];
		uint64_t start_sample_time_us;
		uint64_t last_sample_time_us;
		// video
		uint32_t width;
		uint32_t height;
		uint32_t average_fps;
		// audio
		uint32_t channels;
		uint32_t sample_rate;
	} Track;

	typedef struct {
		Track* track;
		uint64_t record_time_us;
		uint8_t* buf;
		uint32_t buflen;
		bool keyframe;
	} PendingSample;

	typedef struct {
		uint64_t t;
		float gx;
		float gy;
		float gz;
		float ax;
		float ay;
		float az;
	} PendingGyro;

	bool run();
	void WriteSample( PendingSample* sample );
	void WritePendingHUD();
	void DropWrittenFromCache();
	void OutOfSpace();
	static bool EnoughFreeSpace( int fd );

	static constexpr uint64_t MIN_FREE_SPACE = 1ULL << 30;

	LUA_PROPERTY("base_directory") string mBaseDirectory;
	uint32_t mRecordId;
	uint64_t mRecordStartTickMonotonic;
	std::string mRecordFilename;
	bool mActive;
	std::mutex mActiveMutex;

	std::vector< Track* > mTracks;
	std::mutex mWriteMutex;
	std::list< PendingSample* > mPendingSamples;
	size_t mPendingBytes;
	uint64_t mDroppedSamples;
	AVFormatContext* mOutputContext;
	bool mMuxerReady;
	bool mStopWrite;
	std::atomic<bool> mWriteHalted;
	uint64_t mWriteTicks;
	uint64_t mFlushTicks;

	std::vector< uint8_t > mVideoHeader;
	std::vector< uint8_t > mAudioHeader;

	uint8_t mOutputBuffer[1024 * 1024];
	FILE* mOutputFile;
	int64_t mCacheWriteStart;
	int64_t mCacheDropStart;
	FILE* mGyroFile;
	std::mutex mGyroMutex;
	std::list< PendingGyro* > mPendingGyros;
	FILE* mHUDFile;
	std::mutex mHUDMutex;
	std::list< std::pair< uint64_t, std::vector<uint8_t> > > mPendingHUD;

	bool mConsumerRegistered;
};

#endif // RECORDERAVFORMAT_H
