#ifndef BLACKBOX_H
#define BLACKBOX_H

#include <Thread.h>
#include <mutex>
#include <atomic>
#include "Config.h"
#include "Vector.h"

using namespace STD;


LUA_CLASS class BlackBox : public Thread
{
public:
	LUA_EXPORT BlackBox();
	~BlackBox();

	LUA_PROPERTY("id") const uint32_t id() const;
	void RequestSync();
	LUA_EXPORT void Enqueue( const string& data, const string& value );
	template<typename T, int n> void Enqueue( const string& data, const Vector<T, n>& v );
	void Enqueue( const string* data, const string* values, int n );
	void Enqueue( const char* data[], const char* values[], int n );
	void Enqueue( const string& data, const float* values, int n );
	template<typename T, int n> void Enqueue( const string* data, const Vector<T, n>* values, int m ) {
		if ( this == nullptr or not Thread::running() ) {
			return;
		}
		for ( int i = 0; i < m; i++ ) {
			Enqueue( data[i], values[i] );
		}
	}
	template<typename T> void Enqueue( const string& data, const std::vector<T>& v ) {
		if ( this == nullptr or not Thread::running() ) {
			return;
		}
		Enqueue( data, v.data(), (int)v.size() );
	}
	LUA_PROPERTY("enabled") void Start( bool enabled = true );

protected:
	virtual bool run();

	uint32_t mID;
	FILE* mFile;
#ifdef SYSTEM_NAME_Linux
	void Push( list< string >& entries );
	pthread_mutex_t mQueueMutex;
	uint64_t mLastSyncTicks;
	std::atomic<bool> mSyncRequested;
	static const uint32_t MAX_QUEUE_SIZE = 1000; // overrun threshold
	static const uint32_t OVERRUN_DROP_COUNT = 100; // number of entries to skip in case of overrun
#endif
	list< string > mQueue;
};

#endif // BLACKBOX_H
