#pragma once

#include <stdint.h>
#include <atomic>
#include <string>
#include <vector>
#include <ESCSettings.h>

class ESC
{
public:
	typedef ESCSettings::Setting Setting;
	typedef ESCSettings::State State;
	static const State Idle = ESCSettings::Idle;
	static const State Entering = ESCSettings::Entering;
	static const State Ready = ESCSettings::Ready;
	static const State Writing = ESCSettings::Writing;
	static const State Exiting = ESCSettings::Exiting;
	static const State Error = ESCSettings::Error;

	ESC();
	virtual ~ESC() {}

	// Service mode : the motor output is not usable until Exit() is called
	virtual bool Enter() = 0;
	virtual void Exit() = 0;

	virtual std::string firmware() const = 0;
	virtual std::vector<Setting> Read() = 0;
	// Only changes the settings in memory, Write() stores all of them at once
	virtual bool Set( uint16_t id, int32_t value ) = 0;
	virtual bool Write() = 0;

	// Asynchronous service mode, Process() runs the blocking parts from the service thread
	State state() const { return mState.load(); }
	bool inService() const { return mState.load() != Idle; }
	void RequestEnter();
	void RequestWrite();
	void RequestExit();
	void KeepAlive();
	bool Process();

protected:
	std::atomic<State> mState;
	std::atomic<uint64_t> mLastActivity;
};
