#include <Main.h>
#include "DynamicNotchFilter.h"


DynamicNotchFilter_3::DynamicNotchFilter_3()
	: DynamicNotchFilter<Vector<float, 3>>( 1000000 / Main::instance()->config()->Integer( "stabilizer.loop_time", 2000 ) )
	, mAnalysisThread( new HookThread<DynamicNotchFilter_3>( "dnf", this, &DynamicNotchFilter_3::analysisRun ) )
{
	mAnalysisThread->setFrequency( ( 1000000 / Main::instance()->config()->Integer( "stabilizer.loop_time", 2000 ) ) / 12 );
	mAnalysisThread->Start();
}


bool DynamicNotchFilter_3::analysisRun()
{
	analyze( 1.0f / float(mAnalysisThread->frequency()) );

	BlackBox* bb = Main::instance()->blackbox();
	if ( bb == nullptr ) {
		return true;
	}
	std::vector<float> centerFrequencies( DYNAMIC_NOTCH_COUNT );
	for ( uint8_t i = 0; i < mN; i++ ) {
		bool allZeros = true;
		for ( int j = 0; j < DYNAMIC_NOTCH_COUNT; j++ ) {
			centerFrequencies[j] = centerFrequency( i, j );
			allZeros &= ( centerFrequencies[j] == 0.0f );
		}
		if ( not allZeros ) {
			bb->Enqueue( "DynamicNotchFilter:centerFrequencies[" + std::to_string(i) + "]", centerFrequencies );
		}
	}
	return true;
}
