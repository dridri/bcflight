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

#ifndef EXTERNALSOCKET_H
#define EXTERNALSOCKET_H

#include <stdint.h>
#include <string>
#include <vector>
#include <mutex>
#include <functional>
#include "Thread.h"

class ExternalSocket : public Thread
{
public:
	ExternalSocket( const std::string& path, const std::function<void( const uint8_t*, uint32_t )>& onPacket );
	virtual ~ExternalSocket();

	void Broadcast( const std::vector<uint8_t>& data );

protected:
	virtual bool run();

private:
	std::string mPath;
	std::function<void( const uint8_t*, uint32_t )> mOnPacket;
	int mServer;
	std::vector<int> mClients;
	std::mutex mClientsMutex;
};

#endif // EXTERNALSOCKET_H
