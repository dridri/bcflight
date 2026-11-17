#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>
#include "Controller.h"
#include "ESCSettings.h"

class QComboBox;
class QPushButton;
class QLabel;
class QTableWidget;

class ESCTab : public QWidget
{
	Q_OBJECT

public:
	ESCTab( Controller* controller, QWidget* parent = nullptr );
	~ESCTab();

private slots:
	void Enter();
	void Reload();
	void Write();
	void Exit();
	void PollStatus();

private:
	// Controller requests are blocking, they run one at a time in mWorker
	void Run( const std::function<void()>& job, bool operation = true );
	void WorkerRun();
	void Ui( const std::function<void()>& f );
	ESCSettings::State WaitState( const std::function<bool(ESCSettings::State)>& done, uint32_t timeout_ms );
	void ReadSettings();
	void FillTable( const std::vector< ESCSettings::Setting >& settings );
	void SetValue( uint16_t id, int32_t value );
	void ShowValue( uint16_t id, int32_t value );
	void SetStatus( const Controller::ESCProgStatus& status );
	void UpdateTargets( uint16_t available );
	void UpdateButtons();

	Controller* mController;
	QComboBox* mTarget;
	QPushButton* mEnter;
	QPushButton* mReload;
	QPushButton* mWrite;
	QPushButton* mExit;
	QTableWidget* mTable;
	QLabel* mStatus;
	QLabel* mMessage;
	QTimer mPollTimer;

	std::thread mWorker;
	std::mutex mJobsMutex;
	std::condition_variable mJobsCond;
	std::deque< std::function<void()> > mJobs;
	bool mQuit;
	std::atomic<int> mOperations;

	Controller::ESCProgStatus mESCStatus;
	// Motors whose ESC can be configured, 0xFFFF until the drone answered once
	uint16_t mAvailable;
	std::vector< ESCSettings::Setting > mStored;
	std::vector< ESCSettings::Setting > mSettings;
};
