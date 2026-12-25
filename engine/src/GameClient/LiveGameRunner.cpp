// OpenBFME. GPL-3.0.
//
// LiveGame's runner (lane SMOOTH-1, stop S-810): the render side's presentation (the presented frame and alpha, the client events in order, the poses
// from one snapshot) and the logic worker's thread management. CLIENT / HOST code: it never computes simulation state (the worker calls
// LiveGame::runFrameOwned, which is in LiveGame.cpp), so it is excluded from the simulation audit; its arithmetic is render time and alpha only.

#include "GameClient/LiveGame.h"

#include "Common/NumericState.h"
#include "GameClient/EndGame.h"
#include "GameLogic/EconomySettings.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace
{
double secondsSince(const std::chrono::steady_clock::time_point &t0)
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// lane RENDERWAIT-1: "LiveGame.cpp:671" (the source file's name without its directory, which differs between machines)
std::string waitSiteName(const char *file, int line)
{
	std::string f = file ? file : "?";
	const size_t slash = f.find_last_of("/\\");
	if (slash != std::string::npos)
	{
		f.erase(0, slash + 1);
	}
	return f + ":" + std::to_string(line);
}
} // namespace

void LiveGame::noteWait(const std::string &site, double ms) const
{
	for (WaitSite &w : m_waitSites)
	{
		if (w.site == site)
		{
			++w.count;
			w.totalMs += ms;
			w.worstMs = std::max(w.worstMs, ms);
			return;
		}
	}
	m_waitSites.push_back({ site, 1, ms, ms });
}

std::unique_lock<std::mutex> LiveGame::lockPublication(const char *site) const
{
	std::unique_lock<std::mutex> lock(m_pubMutex, std::try_to_lock);
	if (!lock.owns_lock())
	{
		// the worker holds it (publishing a frame, taking a work item): a wait, however short, so it is logged
		const auto t0 = std::chrono::steady_clock::now();
		lock.lock();
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		++m_contendedLocks;
		noteWait(std::string("publication mutex (") + site + ")", ms);
	}
	return lock;
}

std::vector<LiveGame::WaitSite> LiveGame::logicWaitSites() const
{
	std::vector<WaitSite> out;
	{
		std::lock_guard<std::mutex> lock(m_pubMutex);
		out = m_waitSites;
	}
	std::stable_sort(out.begin(), out.end(), [](const WaitSite &a, const WaitSite &b) { return a.totalMs > b.totalMs; });
	return out;
}

void LiveGame::resetLogicWaitSites()
{
	std::lock_guard<std::mutex> lock(m_pubMutex);
	m_waitSites.clear();
	m_windowStats.maxWindowMs = 0.0; // the longest client window is per measurement window too
}

std::uint32_t LiveGame::msUntilNextFrame() const
{
	// lane NETLAG-2: timing only (the frame driver's early orders, Network::setFrameDue); never part of a frame's computation
	const double ms = (1.0 - m_clock.getAlpha()) * 1000.0 / LOGICFRAMES_PER_SECOND;
	return ms > 0.0 ? (std::uint32_t)ms : 0u;
}

void LiveGame::takePublishedEventsLocked()
{
	if (m_heldEvents.empty())
	{
		m_heldEvents.swap(m_publishedEvents);
	}
	else
	{
		m_heldEvents.insert(m_heldEvents.end(), std::make_move_iterator(m_publishedEvents.begin()), std::make_move_iterator(m_publishedEvents.end()));
	}
	m_publishedEvents.clear();
}

void LiveGame::present(double seconds)
{
	// the render side (the caller's thread): take what was published, apply the events of the presented frames in order, pose from one snapshot
	std::shared_ptr<const LogicSnapshot> latest, prev;
	{
		const std::unique_lock<std::mutex> lock = lockPublication("present");
		latest = m_published;
		prev = m_publishedPrev;
		takePublishedEventsLocked();
		// events the main thread caused between frames (createObject, a destroy) when the logic is idle: the recorder is not in use by anyone else
		if (!m_threaded || m_windowOpen || (m_work.empty() && !m_running)) // RENDERWAIT-1: or held for the client window
		{
			for (ClientEvent &e : m_recorder->take(false)) // lane ANIM-1: the flushes are the published frame's (ClientEventRecorder::take)
			{
				m_heldEvents.push_back(std::move(e));
			}
		}
	}
	if (!latest)
	{
		return;
	}
	// the presented time: the clock's, minus the presentation delay (in frames of 200 ms)
	double a = alpha();
	UnsignedInt target = m_dueFrame;
	const bool delayed = !m_options.sixTickPacing && m_options.presentationDelaySeconds > 0.0;
	if (delayed)
	{
		a -= m_options.presentationDelaySeconds * (double)LOGICFRAMES_PER_SECOND + m_extraDelayFrames;
		while (a < 0.0 && target > 0)
		{
			a += 1.0;
			--target;
		}
		if (a < 0.0)
		{
			a = 0.0;
		}
	}
	std::shared_ptr<const LogicSnapshot> shown;
	if (delayed)
	{
		// lane SMOOTH-2 (frame pacing, S-811): the presented time moves continuously. SMOOTH-1 held the last completed frame at its end while the worker was late and
		// then jumped to the clock's time (a freeze and a jump of the whole army: the "lag" the owner saw). Here the presented time follows the clock's at its
		// rate, eased towards it by at most a quarter of the render step (never backwards), stops at the end of the latest completed frame while the worker is
		// late, and each such late frame lengthens the presentation delay a little (decaying again while the worker keeps up), so a worker whose frames take
		// longer than the delay is soon presented without holds. A gap of more than two logic frames (a load, a stall) is not eased: the time is taken over.
		const double desired = (double)target + a;
		const double step = seconds * (double)LOGICFRAMES_PER_SECOND;
		if (!m_presentTimeValid || desired - m_presentTime > 2.0 || m_presentTime - desired > 2.0)
		{
			m_presentTime = desired;
			m_presentTimeValid = true;
		}
		else
		{
			double next = m_presentTime + step;
			const double err = desired - next;
			const double limit = 0.25 * step;
			next += err > limit ? limit : (err < -limit ? -limit : err);
			m_presentTime = next > m_presentTime ? next : m_presentTime;
		}
		const double available = (double)latest->frame + 1.0; // the end of the latest completed frame
		if (m_presentTime > available)
		{
			m_presentTime = available;
			++m_heldPresentations;
			m_extraDelayFrames = std::min(m_extraDelayFrames + kDelayGrowFrames, kMaxExtraDelayFrames);
		}
		else
		{
			m_extraDelayFrames = std::max(0.0, m_extraDelayFrames - step * kDelayDecayPerFrame);
		}
		double whole = std::floor(m_presentTime);
		target = (UnsignedInt)whole;
		a = m_presentTime - whole;
		if (target == latest->frame + 1u)
		{
			target = latest->frame; // exactly the end of the latest frame
			a = 1.0;
		}
		if (latest->frame == target)
		{
			shown = latest;
		}
		else if (prev && prev->frame == target)
		{
			shown = prev;
		}
		else if (prev && target < prev->frame)
		{
			shown = prev; // older than what is kept: the start of the oldest kept frame
			a = 0.0;
		}
		else
		{
			shown = latest; // (a snapshot newer than the presented time without its predecessor: its start)
			a = 0.0;
		}
	}
	else if (latest->frame == target)
	{
		shown = latest;
	}
	else if (latest->frame < target)
	{
		shown = latest; // the worker is late: hold its last completed frame at its end, never a partial one
		a = 1.0;
		++m_heldPresentations;
	}
	else if (prev && prev->frame == target)
	{
		shown = prev;
	}
	else
	{
		shown = latest; // (a snapshot newer than the presented time without its predecessor: its start)
		a = 0.0;
	}
	// the events of every frame up to the presented one, in order; later ones wait
	size_t n = 0;
	while (n < m_heldEvents.size() && m_heldEvents[n].frame <= shown->frame)
	{
		++n;
	}
	if (n > 0)
	{
		std::vector<ClientEvent> now;
		if (n == m_heldEvents.size())
		{
			now.swap(m_heldEvents); // all of them: a big battle's frame has thousands
		}
		else
		{
			now.assign(std::make_move_iterator(m_heldEvents.begin()), std::make_move_iterator(m_heldEvents.begin() + (std::ptrdiff_t)n));
			m_heldEvents.erase(m_heldEvents.begin(), m_heldEvents.begin() + (std::ptrdiff_t)n);
		}
		consumeHeroStatistics(now, shown.get());
		m_drawables->applyEvents(now);
	}
	consumeHeroStatistics({}, shown.get());
	m_presented = shown;
	m_presentedAlpha = a;
	m_drawables->advance(seconds * 1000.0);
	m_drawables->syncTransforms(*shown, a, m_renderInterpolation);
}

double LiveGame::presentationExtraDelaySeconds() const
{
	return m_extraDelayFrames / (double)LOGICFRAMES_PER_SECOND;
}

double LiveGame::presentationExtraDelayMs() const
{
	return presentationExtraDelaySeconds() * 1000.0;
}

void LiveGame::refreshClient(double elapsedMs, double alpha)
{
	holdLogic(); // RENDERWAIT-1: the one caller is a view switch (observePlayer); in the client window the worker is parked between frames
	publish();
	std::vector<ClientEvent> events;
	std::shared_ptr<const LogicSnapshot> snap;
	{
		std::lock_guard<std::mutex> lock(m_pubMutex);
		events.swap(m_publishedEvents);
		snap = m_published;
	}
	for (ClientEvent &e : events)
	{
		m_heldEvents.push_back(std::move(e));
	}
	consumeHeroStatistics(m_heldEvents, snap.get());
	m_drawables->applyEvents(m_heldEvents);
	m_heldEvents.clear();
	m_presented = snap;
	m_presentedAlpha = alpha;
	m_dueFrame = snap->frame;
	m_drawables->advance(elapsedMs);
	m_drawables->syncTransforms(*snap, alpha, m_renderInterpolation);
}

UnsignedInt LiveGame::frame() const
{
	const std::unique_lock<std::mutex> lock = lockPublication("frame");
	return m_published ? m_published->frame : 0;
}

int LiveGame::presentedObjectPosition(ObjectID id, Coord3D &position) const
{
	const std::shared_ptr<const LogicSnapshot> snap = m_presented; // main thread (the presentation's own member)
	if (!snap)
	{
		return -1;
	}
	if (const ObjectSnapshot *rec = snap->find(id))
	{
		position = rec->position;
		return 1;
	}
	return (id >= snap->nextObjectId && !GameLogic::isTreeObjectID(id)) ? -1 : 0; // ids only grow: below the snapshot's next id (or a fixed tree id) and absent means gone
}

std::shared_ptr<const LogicSnapshot> LiveGame::latestSnapshot() const
{
	const std::unique_lock<std::mutex> lock = lockPublication("latestSnapshot");
	return m_published;
}

std::vector<std::pair<UnsignedInt, std::uint32_t>> LiveGame::frameHashes() const
{
	const std::unique_lock<std::mutex> lock = lockPublication("frameHashes");
	return m_frameHashes;
}

size_t LiveGame::pendingClientEvents() const
{
	const std::unique_lock<std::mutex> lock = lockPublication("pendingClientEvents");
	return m_publishedEvents.size() + m_heldEvents.size();
}

bool LiveGame::logicIdle() const
{
	if (!m_threaded)
	{
		return true;
	}
	const std::unique_lock<std::mutex> lock = lockPublication("logicIdle");
	return m_work.empty() && !m_running;
}

void LiveGame::waitIdle(const char *file, int line) const
{
	if (!m_threaded || std::this_thread::get_id() == m_workerId.load())
	{
		return;
	}
	std::unique_lock<std::mutex> lock(m_pubMutex);
	// lane RENDERWAIT-1: the caller's own client window would keep the worker from the frames waited for: it is lifted for the wait and taken again once
	// the worker is idle (a wait for every requested frame: the protocol owner's drain, a switch of the worker, a save)
	const bool liftWindow = m_windowOpen && std::this_thread::get_id() == m_windowThread;
	if (liftWindow)
	{
		const_cast<LiveGame *>(this)->stashHeldCommandsLocked(); // r2: the window's input does not run in the frames waited for
		m_windowOpen = false;
		m_pubCv.notify_all();
	}
	if (!(m_work.empty() && !m_running) && !m_workerError)
	{
		// lane PATHPERF-1: a wait that blocks (the worker is running a frame) is counted with its wall time: the render thread must not do this every frame.
		// RENDERWAIT-1: and logged by its site (the script caller is named before the wait, while the caller's stack is the script's)
		std::string site = waitSiteName(file, line);
		if (m_waitSiteDetail)
		{
			lock.unlock();
			const std::string detail = m_waitSiteDetail();
			lock.lock();
			if (!detail.empty())
			{
				site += " <- " + detail;
			}
		}
		const auto t0 = std::chrono::steady_clock::now();
		m_pubCv.wait(lock, [this] { return (m_work.empty() && !m_running) || m_workerError; });
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		++m_blockingWaits;
		m_blockingWaitMs += ms;
		noteWait(site, ms);
	}
	if (liftWindow)
	{
		m_windowOpen = true; // the worker is idle: nothing runs until the window ends
	}
	if (m_workerError && !m_logicFailureHandler)
	{
		std::rethrow_exception(m_workerError);
	}
}

void LiveGame::setLogicFailureHandler(std::function<void(const std::string &)> handler)
{
	std::lock_guard<std::mutex> lock(m_pubMutex);
	m_logicFailureHandler = std::move(handler);
}

void LiveGame::setWorkerFrameFailure(const std::string &text)
{
	std::lock_guard<std::mutex> lock(m_pubMutex);
	m_workerFrameFailure = text;
}

std::string LiveGame::logicFailure() const
{
	std::lock_guard<std::mutex> lock(m_pubMutex);
	return m_logicFailure;
}

std::string LiveGame::describeWorkerFailure(std::exception_ptr failure)
{
	try
	{
		std::rethrow_exception(failure);
	}
	catch (const std::exception &e)
	{
		return e.what();
	}
	catch (...)
	{
		return "an exception that is no std::exception";
	}
}

void LiveGame::holdLogic(const char *file, int line) const
{
	if (m_windowOpen && std::this_thread::get_id() == m_windowThread)
	{
		return; // the worker holds between frames for this window
	}
	waitIdle(file, line);
}

bool LiveGame::logicHeld() const
{
	if (!m_threaded || (m_windowOpen && std::this_thread::get_id() == m_windowThread))
	{
		return true;
	}
	return logicIdle();
}

bool LiveGame::beginClientWindow()
{
	if (!m_threaded)
	{
		return true; // the frames run on this thread: the logic is always held between them
	}
	const std::unique_lock<std::mutex> lock = lockPublication("beginClientWindow");
	if (m_windowOpen)
	{
		// r2 (Sol r1 #4): the previous render frame's window was never ended (no advance ran): it ends here, and this render frame gets none, so a
		// window never outlives its render frame and the worker can start between two of them
		stashHeldCommandsLocked();
		m_windowOpen = false;
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_windowStart).count();
		m_windowStats.windowMs += ms;
		m_windowStats.maxWindowMs = std::max(m_windowStats.maxWindowMs, ms);
		++m_windowStats.unended;
		m_pubCv.notify_all();
		return false;
	}
	if (m_running)
	{
		// inside a frame: no window this render frame; the worker holds after the frame for the next one
		m_windowWanted = true;
		++m_windowStats.missed;
		return false;
	}
	m_windowOpen = true;
	m_windowWanted = false;
	m_windowThread = std::this_thread::get_id();
	m_windowStart = std::chrono::steady_clock::now();
	++m_windowStats.opened;
	return true;
}

void LiveGame::endClientWindow()
{
	{
		const std::unique_lock<std::mutex> lock = lockPublication("endClientWindow");
		if (!m_windowOpen)
		{
			return;
		}
		stashHeldCommandsLocked(); // r2: before a queued frame may run
		m_windowOpen = false;
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_windowStart).count();
		m_windowStats.windowMs += ms;
		m_windowStats.maxWindowMs = std::max(m_windowStats.maxWindowMs, ms);
	}
	m_pubCv.notify_all();
}

void LiveGame::endWindowForPresent()
{
	if (!m_windowOpen || std::this_thread::get_id() != m_windowThread)
	{
		return;
	}
	{
		// the client events the render thread caused in the window (createObject, a destroy): the recorder is not in use by the held worker
		const std::unique_lock<std::mutex> lock = lockPublication("endWindowForPresent");
		takePublishedEventsLocked(); // the frames' events first, as present() orders them
		for (ClientEvent &e : m_recorder->take(false))
		{
			m_heldEvents.push_back(std::move(e));
		}
	}
	endClientWindow();
}

void LiveGame::setClientWindowParkMs(double ms)
{
	const std::unique_lock<std::mutex> lock = lockPublication("setClientWindowParkMs");
	m_parkMs = ms < 0.0 ? 0.0 : ms;
}

LiveGame::ClientWindowStats LiveGame::clientWindowStats() const
{
	const std::unique_lock<std::mutex> lock = lockPublication("clientWindowStats");
	ClientWindowStats s = m_windowStats;
	s.inputHolds = m_inputHolds;
	return s;
}

void LiveGame::stashHeldCommandsLocked()
{
	// m_pubMutex held; the caller's thread holds the logic (its window is open, or the worker is idle): nobody else touches m_commands
	for (const GameMessage &m : m_commands.messages())
	{
		m_pendingInput.append(m);
	}
	m_commands.reset();
}

void LiveGame::stashHeldCommands()
{
	if (!m_threaded)
	{
		return; // the frames run on this thread: the command list is the next frame's, as ever
	}
	const std::unique_lock<std::mutex> lock = lockPublication("stashHeldCommands");
	if ((m_windowOpen && std::this_thread::get_id() == m_windowThread) || (m_work.empty() && !m_running))
	{
		stashHeldCommandsLocked();
	}
}

void LiveGame::setLogicThread(bool enabled)
{
	if (enabled == m_threaded)
	{
		return;
	}
	if (enabled)
	{
		if (m_options.sixTickPacing || !m_loaded)
		{
			return; // six tick pacing runs its phases on the caller's thread
		}
		{
			std::lock_guard<std::mutex> lock(m_pubMutex);
			m_stop = false;
			m_work.clear();
			m_running = false;
			m_clientPoolPolicy.reset(); // lane PERF-CLIENT: the counts from the worker's start
		}
		m_threaded = true;
		m_worker = std::thread([this] { workerLoop(); });
		return;
	}
	waitIdle(); // the frames already requested run first: none is dropped
	stopWorker();
}

void LiveGame::stopWorker()
{
	if (!m_worker.joinable())
	{
		m_threaded = false;
		std::lock_guard<std::mutex> lock(m_pubMutex);
		m_clientPoolPolicy.reset(); // lane PERF-CLIENT: no worker, so the logic is not behind one
		return;
	}
	{
		std::lock_guard<std::mutex> lock(m_pubMutex);
		m_stop = true;
		m_windowOpen = false; // RENDERWAIT-1: single-threaded from here (the logic is always held)
		m_windowWanted = false;
	}
	m_pubCv.notify_all();
	m_worker.join();
	m_workerId.store(std::thread::id());
	m_threaded = false;
	{
		std::lock_guard<std::mutex> lock(m_pubMutex);
		m_clientPoolPolicy.reset(); // lane PERF-CLIENT: the worker is gone (the #194 review: its last streak must not outlive it); a restart counts afresh
	}
	// r2: single-threaded from here: the command list is the next frame's again (the pending input first, it is the older)
	for (const GameMessage &m : m_commands.messages())
	{
		m_pendingInput.append(m);
	}
	m_commands.reset();
	for (const GameMessage &m : m_pendingInput.messages())
	{
		m_commands.append(m);
	}
	m_pendingInput.reset();
}

void LiveGame::workerLoop()
{
	m_workerId.store(std::this_thread::get_id());
	for (;;)
	{
		WorkItem item;
		{
			std::unique_lock<std::mutex> lock(m_pubMutex);
			// lane RENDERWAIT-1: no frame starts while the render thread's client window is open; after a frame the render thread asked a window for, the
			// worker holds (at most m_parkMs) for that window. The time held with a frame to run is what the windows cost the logic
			bool parking = false;
			std::chrono::steady_clock::time_point parkEnd;
			// the time a frame waited to start: from when one was queued (or this wait began with one queued) to its start
			bool hadWork = !m_work.empty();
			auto workSince = std::chrono::steady_clock::now();
			const auto noteWork = [&]() {
				if (!hadWork && !m_work.empty())
				{
					hadWork = true;
					workSince = std::chrono::steady_clock::now();
				}
			};
			for (;;)
			{
				if (m_stop)
				{
					return; // shutdown / switch: requested frames were waited for by setLogicThread(false); at destruction the game ends
				}
				if (m_windowWanted && !m_windowOpen)
				{
					if (!parking)
					{
						parking = true;
						parkEnd = std::chrono::steady_clock::now() + std::chrono::microseconds((long long)(m_parkMs * 1000.0));
						++m_windowStats.parks;
					}
					if (std::chrono::steady_clock::now() < parkEnd)
					{
						m_pubCv.wait_until(lock, parkEnd);
						noteWork();
						continue;
					}
					m_windowWanted = false; // the render frame came later than the park time: run on (the next window is asked again)
					++m_windowStats.parkTimeouts;
				}
				if (!m_work.empty() && !m_workerError && !m_windowOpen)
				{
					break;
				}
				m_pubCv.wait(lock);
				noteWork();
			}
			if (hadWork)
			{
				m_windowStats.workerHeldMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - workSince).count();
			}
			item = std::move(m_work.front()); // SMOOTH-1 + MP-1: the next numbered batch (or clock frame), in order, exactly once
			m_work.pop_front();
			m_running = true;
		}
		const auto t0 = std::chrono::steady_clock::now();
		try
		{
			const auto worldContext = m_world.enterContext();  // this thread's selection of the world's stores (thread-local chains)
			NumericState::normalizeFloatingPointEnvironment(); // the simulation's floating-point environment on this thread
			if (m_options.workerFrameDelayMs > 0)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(m_options.workerFrameDelayMs)); // SMOOTH-2 diagnostic: a slow frame
			}
			std::string diagnosticFailure;
			{
				std::lock_guard<std::mutex> lock(m_pubMutex);
				diagnosticFailure = m_workerFrameFailure;
			}
			if (!diagnosticFailure.empty())
			{
				throw std::runtime_error(diagnosticFailure); // lane WORKERFAIL-1 diagnostic: a frame that throws
			}
			runFrameOwned(item);
		}
		catch (...)
		{
			// lane WORKERFAIL-1: named before anything waits on it: whatever the failed frame left behind may still bring the process down
			const std::exception_ptr failure = std::current_exception();
			const std::string text = "after logic frame " + std::to_string(frame()) + ": " + describeWorkerFailure(failure);
			std::function<void(const std::string &)> handler;
			{
				std::lock_guard<std::mutex> lock(m_pubMutex);
				handler = m_logicFailureHandler;
			}
			if (handler)
			{
				handler(text);
			}
			std::lock_guard<std::mutex> lock(m_pubMutex);
			m_workerError = failure;
			m_logicFailure = text;
		}
		{
			std::lock_guard<std::mutex> lock(m_pubMutex);
			m_running = false;
			m_lastWorkerFrameMs = secondsSince(t0) * 1000.0;
			m_clientPoolPolicy.frame(m_lastWorkerFrameMs); // lane PERF-CLIENT: every completed worker frame counts, whatever the render rate
		}
		m_pubCv.notify_all();
	}
}


void LiveGame::consumeHeroStatistics(const std::vector<ClientEvent> &events, const LogicSnapshot *snapshot)
{
	if (m_cahHeroID.empty() || m_replayObserver) return;
	for (const auto &event : events)
		if (event.kind == ClientEvent::CAH_STATISTICS && event.heroUniqueID == m_cahHeroID)
			for (const auto &name : event.heroStatistics) { m_heroStatistics.add(name); m_cahStatisticsDirty = true; }
	const auto &system = m_world.createAHeroSystem();
	if (!m_cahResultRecorded && snapshot && snapshot->endGame && !snapshot->endGame->observer)
	{
		const auto &end = *snapshot->endGame;
		const bool won = end.alliedVictory;
		if (won || end.alliedDefeat || end.playerOnlyDefeat)
		{
			// CreateAHeroSystem's named counters, never literal content names.
			const int base = m_cahMode == EconomyContext::MODE_SKIRMISH ? 4 :
				(m_cahMode == EconomyContext::MODE_LAN || m_cahMode == EconomyContext::MODE_INTERNET) ? 6 : -1;
			if (base != -1 && !system.statNames[(size_t)(base + (won ? 1 : 0))].empty())
			{
				m_heroStatistics.add(system.statNames[(size_t)(base + (won ? 1 : 0))]);
				m_cahStatisticsDirty = true;
			}
			m_cahResultRecorded = true;
		}
	}
	// Events and match results are consumed once; failed saves remain pending.
	if (!m_cahStatisticsDirty) return;
	std::string error;
	if (!m_heroStatistics.save(m_options.heroStatsProfile, m_cahHeroID, &error))
	{
		if (error != m_cahSaveError)
		{
			m_cahSaveError = error;
			m_report.errors.push_back(error);
			if (m_options.heroStatsMessage) m_options.heroStatsMessage(error);
		}
		return;
	}
	m_cahStatisticsDirty = false;
	m_cahSaveError.clear();
	for (const auto &award : system.awardSystem.awards)
		if (std::find(m_cahEarned.begin(), m_cahEarned.end(), award.name) == m_cahEarned.end() && award.earned(m_heroStatistics.counters))
		{
			m_cahEarned.push_back(award.name);
			if (m_options.heroStatsMessage) m_options.heroStatsMessage("Create-a-Hero award earned: " + award.name);
		}
}
