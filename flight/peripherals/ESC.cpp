#include <Board.h>
#include <Debug.h>
#include "ESC.h"

#define SERVICE_TIMEOUT ( 60ULL * 1000 * 1000 )


ESC::ESC()
	: mState( Idle )
	, mLastActivity( 0 )
{
}


void ESC::KeepAlive()
{
	mLastActivity = Board::GetTicks();
}


void ESC::RequestEnter()
{
	KeepAlive();
	State expected = Idle;
	mState.compare_exchange_strong( expected, Entering );
}


void ESC::RequestWrite()
{
	KeepAlive();
	State expected = Ready;
	mState.compare_exchange_strong( expected, Writing );
}


void ESC::RequestExit()
{
	KeepAlive();
	State current = mState.load();
	while ( current != Idle and current != Exiting and not mState.compare_exchange_weak( current, Exiting ) ) {
	}
}


bool ESC::Process()
{
	State current = mState.load();
	switch ( current ) {
		case Entering :
		case Writing : {
			const bool ok = ( current == Entering ) ? Enter() : Write();
			// An exit request received meanwhile takes precedence
			mState.compare_exchange_strong( current, ok ? Ready : Error );
			return true;
		}
		case Exiting : {
			Exit();
			mState = Idle;
			return true;
		}
		case Ready :
		case Error : {
			if ( Board::GetTicks() - mLastActivity.load() > SERVICE_TIMEOUT ) {
				gWarning() << "ESC service mode timed out";
				RequestExit();
			}
			return false;
		}
		default:
			return false;
	}
}
