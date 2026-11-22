add_executable(
	flight_tests
	main.cpp
	stabilizer/test_BiquadFilter.cpp
	stabilizer/test_RunawayTakeoff.cpp
	../stabilizer/RunawayTakeoff.cpp
	stabilizer/test_RateExcitation.cpp
	../stabilizer/RateExcitation.cpp
	../stabilizer/StepResponse.cpp
)

target_link_libraries(flight_tests PRIVATE -L../ controllerbase luacore debuglib ${LIBS} ${BOARD_LIBS} Catch2::Catch2)

include(CTest)
include(Catch)
catch_discover_tests(flight_tests)

