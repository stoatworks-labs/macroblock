#pragma once

#include <chrono>

/**
	How long the last frame was, which FFGL does not say.

	Two problems, both of which look trivial and are not.

	**What unit is the host's clock in?** The FFGL header never says. Resolume
	hands over milliseconds -- measured live in Arena 7.27.1 at 20.0 per frame at
	its 50 fps, and the SDK's own Particles sample divides by 1000 -- while the
	offline harness, and any host taking the header's silence at face value,
	sends seconds. Guess wrong here and every envelope in Audio.cpp runs 1000x
	fast or 1000x slow: an attack of 10 ms becomes 10 s, the audio side appears
	simply not to work, and no in-repo test can catch it because the harness is
	the one sending seconds. So the unit is *measured* against a wall clock over
	the first few frames and then stuck to.

	**How long was this frame?** The difference between two readings, clamped.
	Unclamped, the first frame after a window drag or a transport scrub reports
	half a second, every envelope jumps to its target at once, and the picture
	takes a visible lurch for one frame. Clamping is one line and it is not
	optional.

	**Is this a frame at all?** Resolume renders the same instant more than once
	-- the preview, the output, a thumbnail -- calling SetTime with the same time
	before each, so the step between two of them is zero (measured in Arena
	7.29). Clamped up to the shortest frame like any other short step, every one
	of those draws moved the analyser on by 1/240 s: its release, hold, peak and
	refractory timers ran fast whenever a preview was open, by an amount that
	depended on how many monitors were showing the layer. A step under
	kRepeatSeconds is therefore not clamped but reported as Repeated(), and
	nothing moves.

	This is vectrix's Clock with the sample-rate arithmetic removed -- that
	plugin needs to know how many audio samples a frame is worth and this one
	only needs the seconds. Kept as a copy rather than shared: the fleet has no
	common library, and a header shared between two repos by hand is a header
	that diverges silently.
*/
namespace macroblock
{
class Clock
{
public:
	/// Advance to this frame. `hostTime` is whatever the host last handed to
	/// SetTime, or negative if it never called it.
	void Update( double hostTime );

	/// Declare the host's unit instead of letting Update infer it. The offline
	/// harness renders as fast as the GPU allows, so the calibration -- which
	/// measures host time against real elapsed time -- has nothing to measure.
	void SetScaleForTest( double scale )
	{
		clockScale = scale;
	}

	/// Seconds since the plugin started. Monotonic.
	double Now() const
	{
		return now;
	}

	/// The frame just entered, in seconds, already clamped.
	float FrameSeconds() const
	{
		return static_cast< float >( frameSeconds );
	}

	/// True when this call is the same instant drawn again: Now(),
	/// FrameSeconds() and the unit calibration have not moved, and the caller
	/// owes the audio analysis nothing. Never true together with Jumped().
	bool Repeated() const
	{
		return repeated;
	}

	/// True on a frame whose raw delta was outside every plausible bound -- a
	/// scrub, a stall, or the transport jumping. The audio analysis resets on
	/// one rather than trying to follow it.
	bool Jumped() const
	{
		return jumped;
	}

	/// 1.0 for a seconds host, 0.001 for a milliseconds host, 0.0 undecided.
	double ClockScale() const
	{
		return clockScale;
	}

	void Reset();

private:
	/// A frame shorter than this is clamped up to it, one longer (a stall or a
	/// scrub) down to the other. A clock that has not moved at all is neither:
	/// see Repeated().
	static constexpr double kMinFrameSeconds = 1.0 / 240.0;
	static constexpr double kMaxFrameSeconds = 1.0 / 24.0;

	/// Closer together than this is the same instant drawn again. Half a
	/// millisecond is 2000 fps, which no real frame rate reaches, and a host
	/// repeating an instant hands over exactly the same time anyway.
	static constexpr double kRepeatSeconds = 0.0005;

	/// More repeats in a row than any host draws one instant for. Past this the
	/// clock is stuck -- a host that never advances it, or one paused while the
	/// picture still runs -- and every draw counts again, at the shortest
	/// frame, exactly as it did before repeats were recognised. Without the cap
	/// a host that never moves its clock would freeze the audio side solid.
	static constexpr int kMaxRepeats = 8;

	/// True for a step of `seconds` that is the same instant again, up to
	/// kMaxRepeats of them in a row. Counts the run, and resets it on any step
	/// that is not one.
	bool repeatOf( double seconds );

	std::chrono::steady_clock::time_point startTime = std::chrono::steady_clock::now();

	double clockScale   = 0.0;
	double lastWallTime = -1.0;
	int secondsVotes    = 0;
	int millisVotes     = 0;
	double lastRawTime  = -1.0;
	double now          = 0.0;
	double lastNow      = -1.0;
	double frameSeconds = 1.0 / 60.0;
	bool jumped         = false;
	bool repeated       = false;
	int repeatRun       = 0; ///< repeats in a row, so a stuck clock is told from a repeat
};

} // namespace macroblock
