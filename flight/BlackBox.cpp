#include <unistd.h>
#ifdef SYSTEM_NAME_Linux
#include <dirent.h>
#endif
#include <Board.h>
#include <Debug.h>
#include "BlackBox.h"

BlackBox::BlackBox()
	: Thread( "BlackBox" )
	, mID( 0 )
	, mFile( nullptr )
#ifdef SYSTEM_NAME_Linux
	, mLastSyncTicks( 0 )
	, mSyncRequested( false )
#endif
{
#ifdef SYSTEM_NAME_Linux
	pthread_mutexattr_t attr;
	pthread_mutexattr_init( &attr );
	pthread_mutexattr_setprotocol( &attr, PTHREAD_PRIO_INHERIT );
	pthread_mutex_init( &mQueueMutex, &attr );
	pthread_mutexattr_destroy( &attr );

	char filename[256];
	DIR* dir;
	struct dirent* ent;
	if ( ( dir = opendir( "/var/BLACKBOX" ) ) != nullptr ) {
		while ( ( ent = readdir( dir ) ) != nullptr ) {
			string file = string( ent->d_name );
			uint32_t id = atoi( file.substr( file.rfind( "_" ) + 1 ).c_str() );
			if ( id >= mID ) {
				mID = id + 1;
			}
		}
		closedir( dir );

		sprintf( filename, "/var/BLACKBOX/blackbox_%06u.csv", mID );
		mFile = fopen( filename, "wb" );
		gDebug() << "mFile : " << mFile << ", filename : " << filename;
	}
#elif defined( SYSTEM_NAME_Generic )
	// TODO
#endif

	if ( mFile == nullptr ) {
		Board::defectivePeripherals()["BlackBox"] = true;
		Stop();
		return;
	}

	setFrequency( 100 );
	Start();
}


BlackBox::~BlackBox()
{
}


void BlackBox::Start( bool enabled )
{
	if ( not enabled ) {
		Thread::Stop();
	} else if ( not Thread::running() ) {
		Thread::Start();
	}
}


void BlackBox::RequestSync()
{
#ifdef SYSTEM_NAME_Linux
	mSyncRequested = true;
#endif
}


const uint32_t BlackBox::id() const
{
	if ( this == nullptr or not Thread::running() ) {
		return 0;
	}

	return mID;
}


void BlackBox::Enqueue( const string& data, const string& value )
{
	if ( this == nullptr or not Thread::running() ) {
		return;
	}

#ifdef SYSTEM_NAME_Linux
	uint64_t time = Board::GetTicks();
	list< string > entries;
	entries.emplace_back( to_string(time) + "," + data + "," + value );
	Push( entries );
#endif
}


#ifdef SYSTEM_NAME_Linux
void BlackBox::Push( list< string >& entries )
{
	pthread_mutex_lock( &mQueueMutex );
	mQueue.splice( mQueue.end(), entries );
	pthread_mutex_unlock( &mQueueMutex );
}
#endif


#define CHECK_ENABLED() \
	if ( this == nullptr or not Thread::running() ) { \
		return; \
	}


template<> void BlackBox::Enqueue( const string& data, const Vector<float, 1>& v )
{
	CHECK_ENABLED();
	char stmp[64];
	sprintf( stmp, "\"%.4f\"", v.x );
	Enqueue( data, stmp );
}


template<> void BlackBox::Enqueue( const string& data, const Vector<float, 2>& v )
{
	CHECK_ENABLED();
	char stmp[64];
	sprintf( stmp, "\"%.4f,%.4f\"", v.x, v.y );
	Enqueue( data, stmp );
}


template<> void BlackBox::Enqueue( const string& data, const Vector<float, 3>& v )
{
	CHECK_ENABLED();
	char stmp[64];
	sprintf( stmp, "\"%.4f,%.4f,%.4f\"", v.x, v.y, v.z );
	Enqueue( data, stmp );
}


template<> void BlackBox::Enqueue( const string& data, const Vector<float, 4>& v )
{
	CHECK_ENABLED();
	char stmp[64];
	sprintf( stmp, "\"%.4f,%.4f,%.4f,%.4f\"", v.x, v.y, v.z, v.w );
	Enqueue( data, stmp );
}


template<> void BlackBox::Enqueue( const string& data, const Vector<int, 1>& v )
{
	CHECK_ENABLED();
	char stmp[64];
	sprintf( stmp, "\"%d\"", v.x );
	Enqueue( data, stmp );
}


template<> void BlackBox::Enqueue( const string& data, const Vector<int, 2>& v )
{
	CHECK_ENABLED();
	char stmp[64];
	sprintf( stmp, "\"%d,%d\"", v.x, v.y );
	Enqueue( data, stmp );
}


template<> void BlackBox::Enqueue( const string& data, const Vector<int, 3>& v )
{
	CHECK_ENABLED();
	char stmp[64];
	sprintf( stmp, "\"%d,%d,%d\"", v.x, v.y, v.z );
	Enqueue( data, stmp );
}


template<> void BlackBox::Enqueue( const string& data, const Vector<int, 4>& v )
{
	CHECK_ENABLED();
	char stmp[64];
	sprintf( stmp, "\"%d,%d,%d,%d\"", v.x, v.y, v.z, v.w );
	Enqueue( data, stmp );
}


void BlackBox::Enqueue( const string* data, const string* values, int n )
{
	CHECK_ENABLED();

#ifdef SYSTEM_NAME_Linux
	uint64_t time = Board::GetTicks();
	list< string > entries;
	for ( int i = 0; i < n; i++ ) {
		entries.emplace_back( to_string(time) + "," + data[i] + "," + values[i] );
	}
	Push( entries );
#endif
}


void BlackBox::Enqueue( const char* data[], const char* values[], int n )
{
	if ( this == nullptr or not Thread::running() ) {
		return;
	}

#ifdef SYSTEM_NAME_Linux
	uint64_t time = Board::GetTicks();
	char str[2048] = "";
	list< string > entries;
	for ( int i = 0; i < n; i++ ) {
		sprintf( str, "%llu,%s,%s", time, data[i], values[i] );
		entries.emplace_back( str );
	}
	Push( entries );
#endif
}


void BlackBox::Enqueue( const string& data, const float* values, int n )
{
	if ( this == nullptr or not Thread::running() ) {
		return;
	}
	char stmp[2048] = "";
	for ( int i = 0; i < n; i++ ) {
		sprintf( stmp + strlen(stmp), "%c%.4f", i == 0 ? '"' : ',', values[i] );
	}
	sprintf( stmp + strlen(stmp), "\"" );
	Enqueue( data, stmp );
}


bool BlackBox::run()
{
	// exit(0);
	// return false;
#ifdef SYSTEM_NAME_Linux
	string data;
	list< string > queue;

	pthread_mutex_lock( &mQueueMutex );
	queue.swap( mQueue );
	pthread_mutex_unlock( &mQueueMutex );

	// Overrun detection: if the queue is too big, drop entries
	if ( queue.size() > MAX_QUEUE_SIZE ) {
		uint32_t dropped = 0;
		while ( queue.size() > 0 and dropped < OVERRUN_DROP_COUNT ) {
			queue.pop_front();
			dropped++;
		}
		queue.push_back( to_string(Board::GetTicks()) + ",BlackBox overrun: dropped " + to_string(dropped) + " entries" );
	}

	for ( const string& str : queue ) {
		data += str + "\n";
	}

	if ( data.length() > 0 ) {
		if ( fwrite( data.c_str(), data.length(), 1, mFile ) != 1 ) {
			if ( errno == ENOSPC ) {
				Board::setDiskFull();
			}
		}
	}

	// Each fsync() commits the ext4 journal, which stalls the video recording sharing the SD card
	uint64_t now = Board::GetTicks();
	if ( mFile and ( mSyncRequested.exchange( false ) or now - mLastSyncTicks >= 1000 * 1000 ) ) {
		mLastSyncTicks = now;
		if ( fflush( mFile ) < 0 or fsync( fileno( mFile ) ) < 0 ) {
			if ( errno == ENOSPC ) {
				Board::setDiskFull();
			}
		}
	}
#endif

	return true;
}
