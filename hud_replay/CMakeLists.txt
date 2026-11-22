cmake_minimum_required( VERSION 3.10 )

project( hud_replay CXX )

set( CMAKE_CXX_STANDARD 17 )
set( CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -O2 -fpermissive -Wno-pmf-conversions" )

find_package( PkgConfig REQUIRED )
pkg_check_modules( DEPS REQUIRED egl glesv2 freetype2 libpng )

set( LIB ${CMAKE_SOURCE_DIR}/../lib )

include_directories(
	${CMAKE_SOURCE_DIR}
	${LIB}/hud
	${LIB}/maths
	${LIB}/debug
	${DEPS_INCLUDE_DIRS}
)

add_definitions( -DHUD_REPLAY_DEFAULT_ROOT="${CMAKE_SOURCE_DIR}/../flight" )

add_executable( hud_replay
	main.cpp
	${LIB}/hud/RendererHUD.cpp
	${LIB}/hud/Font.cpp
	${LIB}/maths/Matrix.cpp
	${LIB}/debug/Debug.cpp
)

target_link_libraries( hud_replay ${DEPS_LIBRARIES} -pthread )
