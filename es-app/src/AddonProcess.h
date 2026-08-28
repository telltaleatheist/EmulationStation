#pragma once
#ifndef ES_APP_ADDON_PROCESS_H
#define ES_APP_ADDON_PROCESS_H

#include <chrono>
#include <string>
#include <vector>

// Runs an addon as a headless child process and talks to it over its stdin and stdout,
// one JSON object per line (see ADDONS.md).  ES is single threaded and must not miss a
// frame, so none of this ever waits for the child: poll() is meant to be called once per
// frame from a GuiComponent::update() and returns whatever happens to have arrived.
//
// The child's stderr is left alone, so anything the addon prints there lands wherever
// ES's own stderr goes.
class AddonProcess
{
public:
	AddonProcess();
	~AddonProcess();

	AddonProcess(const AddonProcess&) = delete;            // it owns file descriptors
	AddonProcess& operator=(const AddonProcess&) = delete;

	// Forks and execs execPath with workDir as the child's working directory.
	bool start(const std::string& execPath, const std::string& workDir);

	// Appends every complete line the addon has written since the last call to outLines.
	// Returns false once the addon has exited or has closed its stdout - once, that is, no
	// further line can arrive.  Whatever it did write is in outLines either way.
	bool poll(std::vector<std::string>& outLines);

	// Queues line (a newline is appended) for the addon's stdin.  Whatever the pipe will
	// not take right now is written by a later poll().
	void send(const std::string& line);

	bool isRunning();

	// Asks the addon to stop: SIGTERM now, and a later poll() escalates to SIGKILL if it
	// is still alive a couple of seconds on.
	void terminate();

	// Only meaningful once poll() or isRunning() report the addon is gone.  An addon we
	// stopped ourselves always counts as clean.
	bool exitedCleanly() const;

private:
	void closePipes();
	void flushWrites();
	void reap();

	int mPid;      // -1 when nothing has been started
	int mStdinFd;  // our end of the addon's stdin,  -1 when closed
	int mStdoutFd; // our end of the addon's stdout, -1 when closed

	std::string mReadBuffer;  // the tail of the addon's output, not a complete line yet
	std::string mWriteBuffer; // what the addon's stdin has not accepted yet

	bool mExited;
	int mExitStatus;
	bool mTerminateRequested;
	std::chrono::steady_clock::time_point mTerminateTime;
};

#endif // ES_APP_ADDON_PROCESS_H
