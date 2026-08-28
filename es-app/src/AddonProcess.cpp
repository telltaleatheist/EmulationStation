#include "AddonProcess.h"

#include "Log.h"

#if !defined(_WIN32)
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif // !_WIN32

#define ADDON_READ_CHUNK 4096

// how long an addon gets between SIGTERM and SIGKILL while the GUI is still polling it
#define ADDON_TERMINATE_GRACE_MS 2000

// and how long it gets in the destructor, where nobody is going to poll us again
#define ADDON_DESTRUCTOR_GRACE_MS 200

AddonProcess::AddonProcess() : mPid(-1), mStdinFd(-1), mStdoutFd(-1), mExited(false), mExitStatus(0),
	mTerminateRequested(false)
{
}

#if defined(_WIN32)

// Addons are a POSIX feature for now.  Everything below is a no-op so that ES still
// builds - and behaves exactly as it always has - on Windows.

AddonProcess::~AddonProcess()
{
}

bool AddonProcess::start(const std::string& execPath, const std::string& /*workDir*/)
{
	LOG(LogWarning) << "Addons are not supported on this platform - not starting " << execPath;
	return false;
}

bool AddonProcess::poll(std::vector<std::string>& /*outLines*/)
{
	return false;
}

void AddonProcess::send(const std::string& /*line*/)
{
}

bool AddonProcess::isRunning()
{
	return false;
}

void AddonProcess::terminate()
{
}

bool AddonProcess::exitedCleanly() const
{
	return true;
}

void AddonProcess::closePipes()
{
}

void AddonProcess::flushWrites()
{
}

void AddonProcess::reap()
{
}

#else // _WIN32

AddonProcess::~AddonProcess()
{
	if(mPid > 0 && !mExited)
	{
		// Bounded on purpose: a destructor must not hang the render loop, but it must not
		// leave a zombie behind either.  Ask nicely, wait a moment, then insist.
		if(mStdinFd >= 0)
		{
			close(mStdinFd); // an addon that watches for EOF on its stdin can leave on its own
			mStdinFd = -1;
		}

		kill((pid_t)mPid, SIGTERM);

		for(int waited = 0; waited < ADDON_DESTRUCTOR_GRACE_MS && !mExited; waited += 10)
		{
			reap();
			if(mExited)
				break;

			usleep(10 * 1000);
		}

		if(!mExited)
		{
			kill((pid_t)mPid, SIGKILL);

			int status = 0;
			if(waitpid((pid_t)mPid, &status, 0) == (pid_t)mPid) // returns as soon as SIGKILL lands
				mExitStatus = status;

			mExited = true;
		}
	}

	closePipes();
}

bool AddonProcess::start(const std::string& execPath, const std::string& workDir)
{
	if(mPid > 0)
	{
		LOG(LogError) << "Tried to start addon " << execPath << " twice";
		return false;
	}

	// A write to an addon that has just died has to give us EPIPE, not take ES down with it.
	static bool sIgnoredSigPipe = false;
	if(!sIgnoredSigPipe)
	{
		signal(SIGPIPE, SIG_IGN);
		sIgnoredSigPipe = true;
	}

	int toChild[2];
	int fromChild[2];

	if(pipe(toChild) != 0)
	{
		LOG(LogError) << "Could not create a pipe for addon " << execPath << ": " << strerror(errno);
		return false;
	}

	if(pipe(fromChild) != 0)
	{
		LOG(LogError) << "Could not create a pipe for addon " << execPath << ": " << strerror(errno);
		close(toChild[0]);
		close(toChild[1]);
		return false;
	}

	const pid_t pid = fork();

	if(pid < 0)
	{
		LOG(LogError) << "Could not fork for addon " << execPath << ": " << strerror(errno);
		close(toChild[0]);
		close(toChild[1]);
		close(fromChild[0]);
		close(fromChild[1]);
		return false;
	}

	if(pid == 0)
	{
		// the child: our pipes become its stdin and stdout, stderr stays ours
		dup2(toChild[0], STDIN_FILENO);
		dup2(fromChild[1], STDOUT_FILENO);

		close(toChild[0]);
		close(toChild[1]);
		close(fromChild[0]);
		close(fromChild[1]);

		signal(SIGPIPE, SIG_DFL); // the addon should not inherit our SIGPIPE handling

		if(!workDir.empty() && chdir(workDir.c_str()) != 0)
			_exit(127);

		execl(execPath.c_str(), execPath.c_str(), (char*)NULL);
		_exit(127); // only reached when exec failed
	}

	// the parent
	close(toChild[0]);
	close(fromChild[1]);

	mPid = (int)pid;
	mStdinFd = toChild[1];
	mStdoutFd = fromChild[0];
	mExited = false;
	mExitStatus = 0;
	mTerminateRequested = false;

	fcntl(mStdinFd, F_SETFL, fcntl(mStdinFd, F_GETFL, 0) | O_NONBLOCK);
	fcntl(mStdoutFd, F_SETFL, fcntl(mStdoutFd, F_GETFL, 0) | O_NONBLOCK);

	LOG(LogInfo) << "Started addon " << execPath << " (pid " << mPid << ")";
	return true;
}

bool AddonProcess::poll(std::vector<std::string>& outLines)
{
	if(mPid <= 0)
		return false;

	flushWrites();

	// reap before reading, not after: once waitpid has told us the addon is gone, everything
	// it ever wrote is already in the pipe, so the read below cannot miss its last line
	reap();

	if(mStdoutFd >= 0)
	{
		char chunk[ADDON_READ_CHUNK];

		while(true)
		{
			const ssize_t got = read(mStdoutFd, chunk, sizeof(chunk));

			if(got > 0)
			{
				mReadBuffer.append(chunk, (size_t)got);
				continue;
			}

			if(got == 0)
			{
				// the addon closed its stdout - no further line can ever arrive
				close(mStdoutFd);
				mStdoutFd = -1;
			}
			else if(errno == EINTR)
			{
				continue;
			}
			else if((errno != EAGAIN) && (errno != EWOULDBLOCK))
			{
				LOG(LogWarning) << "Error reading from addon (pid " << mPid << "): " << strerror(errno);
				close(mStdoutFd);
				mStdoutFd = -1;
			}

			break;
		}
	}

	// hand over every complete line, keeping any partial one for a later frame
	size_t newline;
	while((newline = mReadBuffer.find('\n')) != std::string::npos)
	{
		std::string line = mReadBuffer.substr(0, newline);
		mReadBuffer.erase(0, newline + 1);

		if(!line.empty() && (line[line.size() - 1] == '\r'))
			line.erase(line.size() - 1);

		if(!line.empty())
			outLines.push_back(line);
	}

	if(mTerminateRequested && !mExited)
	{
		const long elapsed = (long)std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - mTerminateTime).count();

		if(elapsed >= ADDON_TERMINATE_GRACE_MS)
		{
			LOG(LogWarning) << "Addon (pid " << mPid << ") ignored SIGTERM - killing it";
			kill((pid_t)mPid, SIGKILL);
			mTerminateTime = std::chrono::steady_clock::now(); // do not send SIGKILL every frame
		}
	}

	// the addon is gone once it has exited or has closed its stdout - either way, whatever it
	// had to say has just been handed over in outLines
	return !(mExited || (mStdoutFd < 0));
}

void AddonProcess::send(const std::string& line)
{
	if(mStdinFd < 0)
		return;

	mWriteBuffer += line;
	mWriteBuffer += '\n';

	flushWrites();
}

bool AddonProcess::isRunning()
{
	reap();
	return (mPid > 0) && !mExited;
}

void AddonProcess::terminate()
{
	if((mPid <= 0) || mExited)
		return;

	if(!mTerminateRequested)
	{
		mTerminateRequested = true;
		mTerminateTime = std::chrono::steady_clock::now();
		kill((pid_t)mPid, SIGTERM);
	}

	// closing its stdin is the other half of telling a well behaved addon we are done
	if(mStdinFd >= 0)
	{
		close(mStdinFd);
		mStdinFd = -1;
		mWriteBuffer.clear();
	}
}

bool AddonProcess::exitedCleanly() const
{
	if(!mExited)
		return true; // it has not exited at all, so it has not exited badly either

	if(mTerminateRequested)
		return true; // we are the ones who stopped it

	return WIFEXITED(mExitStatus) && (WEXITSTATUS(mExitStatus) == 0);
}

void AddonProcess::closePipes()
{
	if(mStdinFd >= 0)
	{
		close(mStdinFd);
		mStdinFd = -1;
	}

	if(mStdoutFd >= 0)
	{
		close(mStdoutFd);
		mStdoutFd = -1;
	}
}

void AddonProcess::flushWrites()
{
	while((mStdinFd >= 0) && !mWriteBuffer.empty())
	{
		const ssize_t written = write(mStdinFd, mWriteBuffer.c_str(), mWriteBuffer.size());

		if(written > 0)
		{
			mWriteBuffer.erase(0, (size_t)written);
			continue;
		}

		if(written == 0)
			break;

		if(errno == EINTR)
			continue;

		if((errno == EAGAIN) || (errno == EWOULDBLOCK))
			break; // the addon is not reading right now - try again next frame

		LOG(LogWarning) << "Error writing to addon (pid " << mPid << "): " << strerror(errno);
		close(mStdinFd);
		mStdinFd = -1;
		mWriteBuffer.clear();
		break;
	}
}

void AddonProcess::reap()
{
	if((mPid <= 0) || mExited)
		return;

	int status = 0;
	const pid_t result = waitpid((pid_t)mPid, &status, WNOHANG);

	if(result == (pid_t)mPid)
	{
		mExited = true;
		mExitStatus = status;
	}
	else if((result < 0) && (errno != EINTR))
	{
		// there is no such child any more - somebody else already reaped it
		mExited = true;
		mExitStatus = 0;
	}
}

#endif // _WIN32
