#include <unistd.h>
#include <cmath>
#include <algorithm>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTableWidget>
#include <QtWidgets/QVBoxLayout>
#include "ESCTab.h"

using namespace ESCSettings;

static const char* stateName( State state )
{
	switch ( state ) {
		case Idle : return "Idle";
		case Entering : return "Entering bootloader...";
		case Ready : return "Ready";
		case Writing : return "Writing...";
		case Exiting : return "Exiting...";
		case Error : return "Error";
		default : return "No answer";
	}
}


ESCTab::ESCTab( Controller* controller, QWidget* parent )
	: QWidget( parent )
	, mController( controller )
	, mQuit( false )
	, mOperations( 0 )
	, mESCStatus( { Unknown, 0, 0, 0, false, 0, "" } )
	, mAvailable( 0xFFFF )
{
	mTarget = new QComboBox();
	mTarget->setSizeAdjustPolicy( QComboBox::AdjustToContents );
	mEnter = new QPushButton( "Enter bootloader" );
	mReload = new QPushButton( "Reload settings" );
	mWrite = new QPushButton( "Write settings" );
	mExit = new QPushButton( "Exit bootloader" );

	QHBoxLayout* top = new QHBoxLayout();
	top->addWidget( mTarget );
	top->addWidget( mEnter );
	top->addWidget( mReload );
	top->addWidget( mWrite );
	top->addWidget( mExit );
	top->addStretch();

	mTable = new QTableWidget( 0, 3 );
	mTable->setHorizontalHeaderLabels( { "Setting", "Value", "Range" } );
	mTable->horizontalHeader()->setSectionResizeMode( 0, QHeaderView::Stretch );
	mTable->horizontalHeader()->setSectionResizeMode( 1, QHeaderView::ResizeToContents );
	mTable->horizontalHeader()->setSectionResizeMode( 2, QHeaderView::ResizeToContents );
	mTable->verticalHeader()->hide();
	mTable->setEditTriggers( QAbstractItemView::NoEditTriggers );
	mTable->setSelectionMode( QAbstractItemView::NoSelection );

	mStatus = new QLabel();
	mMessage = new QLabel();
	mMessage->setWordWrap( true );

	QVBoxLayout* layout = new QVBoxLayout( this );
	layout->addLayout( top );
	layout->addWidget( mTable );
	layout->addWidget( mStatus );
	layout->addWidget( mMessage );

	connect( mEnter, &QPushButton::clicked, this, &ESCTab::Enter );
	connect( mReload, &QPushButton::clicked, this, &ESCTab::Reload );
	connect( mWrite, &QPushButton::clicked, this, &ESCTab::Write );
	connect( mExit, &QPushButton::clicked, this, &ESCTab::Exit );
	connect( &mPollTimer, &QTimer::timeout, this, &ESCTab::PollStatus );
	mPollTimer.start( 1000 );

	mWorker = std::thread( &ESCTab::WorkerRun, this );
	UpdateTargets( 0xFFFF );
	SetStatus( mESCStatus );
}


ESCTab::~ESCTab()
{
	{
		std::lock_guard< std::mutex > lock( mJobsMutex );
		mQuit = true;
		mJobs.clear();
	}
	mJobsCond.notify_all();
	mWorker.join();
}


void ESCTab::Run( const std::function<void()>& job, bool operation )
{
	if ( operation ) {
		mOperations++;
		UpdateButtons();
	}
	std::lock_guard< std::mutex > lock( mJobsMutex );
	mJobs.push_back( [this, job, operation]() {
		job();
		if ( operation ) {
			mOperations--;
			Ui( [this]() { UpdateButtons(); } );
		}
	} );
	mJobsCond.notify_one();
}


void ESCTab::WorkerRun()
{
	while ( true ) {
		std::function<void()> job;
		{
			std::unique_lock< std::mutex > lock( mJobsMutex );
			mJobsCond.wait( lock, [this]() { return mQuit or not mJobs.empty(); } );
			if ( mQuit ) {
				return;
			}
			job = mJobs.front();
			mJobs.pop_front();
		}
		job();
	}
}


void ESCTab::Ui( const std::function<void()>& f )
{
	QMetaObject::invokeMethod( this, f, Qt::QueuedConnection );
}


State ESCTab::WaitState( const std::function<bool(State)>& done, uint32_t timeout_ms )
{
	Controller::ESCProgStatus status = { Unknown, 0, 0, 0, false, 0, "" };
	for ( uint32_t t = 0; t < timeout_ms; t += 250 ) {
		status = mController->ESCProgGetStatus();
		Ui( [this, status]() { SetStatus( status ); } );
		if ( done( status.state ) ) {
			break;
		}
		usleep( 250 * 1000 );
	}
	return status.state;
}


void ESCTab::Enter()
{
	const uint8_t target = mTarget->currentData().toInt();
	Run( [this, target]() {
		State state = mController->ESCProgStart( target );
		if ( state == Unknown or state == Idle or state == Error ) {
			Ui( [this, state]() { mMessage->setText( state == Error ? "A previous session ended with an error, exit first" : ( state == Idle ? "Refused (drone armed ?)" : "No answer from the drone" ) ); } );
			return;
		}
		Ui( [this]() { mMessage->setText( "" ); } );
		state = WaitState( []( State s ) { return s != Entering; }, 30000 );
		if ( state == Ready ) {
			ReadSettings();
		} else {
			Ui( [this]() { mMessage->setText( "Bootloader not reached" ); } );
		}
	} );
}


void ESCTab::Reload()
{
	Run( [this]() { ReadSettings(); } );
}


void ESCTab::Write()
{
	Run( [this]() {
		State state = mController->ESCProgWrite();
		if ( state == Writing ) {
			state = WaitState( []( State s ) { return s != Writing; }, 30000 );
		}
		if ( state == Ready ) {
			Ui( [this]() { mMessage->setText( "Settings written and verified" ); } );
			ReadSettings();
		} else {
			Ui( [this, state]() { mMessage->setText( QString( "Write failed (" ) + stateName( state ) + ")" ); } );
		}
	} );
}


void ESCTab::Exit()
{
	Run( [this]() {
		mController->ESCProgEnd();
		WaitState( []( State s ) { return s == Idle; }, 30000 );
		Ui( [this]() {
			mStored.clear();
			FillTable( {} );
			mMessage->setText( "" );
		} );
	} );
}


void ESCTab::PollStatus()
{
	if ( mOperations > 0 or not isVisible() ) {
		return;
	}
	// Outside of a session, only ask once for the list of ESCs, and never while armed since requests pause the controls
	const bool session = ( mESCStatus.state != Idle and mESCStatus.state != Unknown );
	if ( not session and not mController->isConnected() and mAvailable != 0xFFFF ) {
		UpdateTargets( 0xFFFF );
	}
	if ( not session and ( mAvailable != 0xFFFF or mController->armed() or not mController->isConnected() ) ) {
		return;
	}
	Run( [this]() {
		Controller::ESCProgStatus status = mController->ESCProgGetStatus();
		Ui( [this, status]() { SetStatus( status ); } );
	}, false );
}


void ESCTab::ReadSettings()
{
	std::vector< Setting > settings;
	if ( mController->ESCProgRead( &settings ) ) {
		Ui( [this, settings]() {
			mStored = settings;
			FillTable( settings );
		} );
	} else {
		Ui( [this]() { mMessage->setText( "Cannot read the settings" ); } );
	}
}


void ESCTab::FillTable( const std::vector< Setting >& settings )
{
	mSettings = settings;
	mTable->setRowCount( 0 );
	mTable->setRowCount( settings.size() );

	for ( uint32_t row = 0; row < settings.size(); row++ ) {
		const Setting& s = settings[row];
		const Definition* def = definition( s.id );
		const int decimals = def ? def->decimals : 0;
		const double scale = std::pow( 10.0, decimals );
		const QString unit = def ? QString::fromUtf8( def->unit ) : QString();

		mTable->setItem( row, 0, new QTableWidgetItem( def ? QString::fromUtf8( def->name ) : QString( "Setting %1" ).arg( s.id ) ) );

		if ( def and def->options ) {
			QComboBox* combo = new QComboBox();
			QStringList options = QString::fromUtf8( def->options ).split( '|' );
			for ( int32_t v = s.min; v <= s.max; v++ ) {
				combo->addItem( v < options.size() ? options[v] : QString::number( v ), v );
			}
			combo->setCurrentIndex( combo->findData( s.value ) );
			connect( combo, QOverload<int>::of( &QComboBox::activated ), this, [this, combo, s]( int ) {
				SetValue( s.id, combo->currentData().toInt() );
			} );
			mTable->setCellWidget( row, 1, combo );
			mTable->setItem( row, 2, new QTableWidgetItem( "" ) );
		} else {
			QDoubleSpinBox* spin = new QDoubleSpinBox();
			spin->setDecimals( decimals );
			spin->setRange( s.min / scale, s.max / scale );
			spin->setSingleStep( 1.0 / scale );
			spin->setSuffix( unit.isEmpty() ? "" : " " + unit );
			spin->setValue( s.value / scale );
			spin->setKeyboardTracking( false );
			connect( spin, &QDoubleSpinBox::editingFinished, this, [this, spin, s, scale]() {
				SetValue( s.id, std::lround( spin->value() * scale ) );
			} );
			mTable->setCellWidget( row, 1, spin );
			mTable->setItem( row, 2, new QTableWidgetItem( QString( "%1 .. %2" ).arg( s.min / scale, 0, 'f', decimals ).arg( s.max / scale, 0, 'f', decimals ) ) );
		}
	}
	UpdateButtons();
}


void ESCTab::SetValue( uint16_t id, int32_t value )
{
	auto it = std::find_if( mSettings.begin(), mSettings.end(), [id]( const Setting& s ) { return s.id == id; } );
	if ( it == mSettings.end() or it->value == value ) {
		return;
	}
	Run( [this, id, value]() {
		int32_t readback = value;
		bool ok = mController->ESCProgSet( id, value, &readback );
		Ui( [this, id, value, readback, ok]() {
			if ( not ok ) {
				const Definition* def = definition( id );
				mMessage->setText( QString( "%1 : value refused" ).arg( def ? def->name : "?" ) );
			}
			ShowValue( id, readback );
		} );
	}, false );
}


void ESCTab::ShowValue( uint16_t id, int32_t value )
{
	for ( uint32_t row = 0; row < mSettings.size(); row++ ) {
		if ( mSettings[row].id != id ) {
			continue;
		}
		mSettings[row].value = value;
		const Definition* def = definition( id );
		const double scale = std::pow( 10.0, def ? def->decimals : 0 );
		QWidget* w = mTable->cellWidget( row, 1 );
		if ( QComboBox* combo = qobject_cast<QComboBox*>( w ) ) {
			QSignalBlocker block( combo );
			combo->setCurrentIndex( combo->findData( value ) );
		} else if ( QDoubleSpinBox* spin = qobject_cast<QDoubleSpinBox*>( w ) ) {
			QSignalBlocker block( spin );
			spin->setValue( value / scale );
		}
		const bool modified = ( row < mStored.size() and mStored[row].value != value );
		QFont font = mTable->item( row, 0 )->font();
		font.setBold( modified );
		mTable->item( row, 0 )->setFont( font );
	}
	UpdateButtons();
}


void ESCTab::SetStatus( const Controller::ESCProgStatus& status )
{
	if ( status.state == Unknown and mESCStatus.state != Idle and mESCStatus.state != Unknown ) {
		// Keep the last known state, a single request can be lost
		mMessage->setText( "No answer from the drone" );
		return;
	}
	mESCStatus = status;
	if ( status.state != Unknown and status.available != mAvailable ) {
		UpdateTargets( status.available );
	}
	QString text = QString( "State : " ) + stateName( status.state );
	if ( status.state != Idle and status.state != Unknown ) {
		QStringList escs;
		for ( int i = 0; i < 8; i++ ) {
			if ( status.selected & ( 1 << i ) ) {
				escs << QString( "%1%2" ).arg( i + 1 ).arg( ( status.ready & ( 1 << i ) ) ? "" : " (not ready)" );
			}
		}
		text += "    |    ESC " + escs.join( ", " );
		if ( not status.firmware.empty() ) {
			text += "    |    " + QString::fromStdString( status.firmware );
		}
	}
	mStatus->setText( text );
	if ( status.differs ) {
		mMessage->setText( "Warning : the selected ESCs do not have the same settings, the first one is shown and any change applies to all of them" );
	}
	if ( status.state == Idle and not mSettings.empty() ) {
		mStored.clear();
		FillTable( {} );
	}
	UpdateButtons();
}


void ESCTab::UpdateTargets( uint16_t available )
{
	const QVariant previous = mTarget->currentData();
	mAvailable = available;
	mTarget->clear();
	int count = 0;
	for ( int i = 0; i < 8 and available != 0xFFFF; i++ ) {
		if ( available & ( 1 << i ) ) {
			mTarget->addItem( QString( "ESC %1" ).arg( i + 1 ), i );
			count++;
		}
	}
	if ( count > 1 ) {
		mTarget->insertItem( 0, QString( "All %1 ESCs" ).arg( count ), 0xFF );
	}
	if ( count == 0 ) {
		mTarget->addItem( available == 0xFFFF ? "Waiting for the drone..." : "No configurable ESC" );
	}
	const int index = mTarget->findData( previous );
	mTarget->setCurrentIndex( index >= 0 ? index : 0 );
	UpdateButtons();
}


void ESCTab::UpdateButtons()
{
	const bool busy = ( mOperations > 0 );
	const State state = mESCStatus.state;
	bool modified = false;
	for ( uint32_t i = 0; i < mSettings.size() and i < mStored.size(); i++ ) {
		modified |= ( mSettings[i].value != mStored[i].value );
	}
	const bool target = mTarget->currentData().isValid();
	mTarget->setEnabled( not busy and target and ( state == Idle or state == Unknown ) );
	mEnter->setEnabled( not busy and target and ( state == Idle or state == Unknown ) );
	mReload->setEnabled( not busy and state == Ready );
	mWrite->setEnabled( not busy and state == Ready and modified );
	mExit->setEnabled( not busy and state != Idle );
	mTable->setEnabled( not busy and state == Ready );
	mExit->setText( modified ? "Exit bootloader (discard changes)" : "Exit bootloader" );
}
