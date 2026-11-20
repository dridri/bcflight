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

#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <algorithm>
#include "ExternalSocket.h"
#include "Debug.h"


ExternalSocket::ExternalSocket( const std::string& path, const std::function<void( const uint8_t*, uint32_t )>& onPacket )
	: Thread( "controller-ext" )
	, mPath( path )
	, mOnPacket( onPacket )
	, mServer( -1 )
{
	struct sockaddr_un addr;
	memset( &addr, 0, sizeof(addr) );
	addr.sun_family = AF_UNIX;
	if ( path.length() >= sizeof(addr.sun_path) ) {
		gError() << "Socket path too long : " << path;
		return;
	}
	strcpy( addr.sun_path, path.c_str() );

	mServer = socket( AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0 );
	if ( mServer < 0 ) {
		gError() << "socket() failed : " << strerror(errno);
		return;
	}
	unlink( path.c_str() );
	if ( bind( mServer, (struct sockaddr*)&addr, sizeof(addr) ) < 0 or listen( mServer, 4 ) < 0 ) {
		gError() << "Cannot listen on " << path << " : " << strerror(errno);
		close( mServer );
		mServer = -1;
		return;
	}

	gDebug() << "Listening on " << path;
	Start();
}


ExternalSocket::~ExternalSocket()
{
	if ( mServer >= 0 ) {
		Stop();
		Join();
	}
	std::lock_guard<std::mutex> lock( mClientsMutex );
	for ( int fd : mClients ) {
		close( fd );
	}
	mClients.clear();
	if ( mServer >= 0 ) {
		close( mServer );
		unlink( mPath.c_str() );
	}
}


void ExternalSocket::Broadcast( const std::vector<uint8_t>& data )
{
	if ( data.empty() ) {
		return;
	}
	std::lock_guard<std::mutex> lock( mClientsMutex );
	for ( int fd : mClients ) {
		send( fd, data.data(), data.size(), MSG_DONTWAIT | MSG_NOSIGNAL );
	}
}


bool ExternalSocket::run()
{
	std::vector<struct pollfd> fds;
	fds.push_back( { mServer, POLLIN, 0 } );
	{
		std::lock_guard<std::mutex> lock( mClientsMutex );
		for ( int fd : mClients ) {
			fds.push_back( { fd, POLLIN, 0 } );
		}
	}

	if ( poll( fds.data(), fds.size(), 100 ) <= 0 ) {
		return true;
	}

	if ( fds[0].revents & POLLIN ) {
		int fd = accept4( mServer, nullptr, nullptr, SOCK_CLOEXEC );
		if ( fd >= 0 ) {
			gDebug() << "External client connected";
			std::lock_guard<std::mutex> lock( mClientsMutex );
			mClients.push_back( fd );
		}
	}

	uint8_t buf[2048];
	for ( size_t i = 1; i < fds.size(); i++ ) {
		if ( fds[i].revents == 0 ) {
			continue;
		}
		ssize_t n = ( fds[i].revents & POLLIN ) ? recv( fds[i].fd, buf, sizeof(buf), 0 ) : 0;
		if ( n > 0 ) {
			mOnPacket( buf, n );
		} else if ( n == 0 or ( errno != EAGAIN and errno != EINTR ) ) {
			gDebug() << "External client disconnected";
			std::lock_guard<std::mutex> lock( mClientsMutex );
			mClients.erase( std::remove( mClients.begin(), mClients.end(), fds[i].fd ), mClients.end() );
			close( fds[i].fd );
		}
	}

	return true;
}
