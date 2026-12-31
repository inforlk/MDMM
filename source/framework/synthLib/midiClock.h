#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace synthLib
{
	class Plugin;

	class MidiClock
	{
	public:
		explicit MidiClock(Plugin& _plugin) : m_plugin(_plugin) {}

		void process(double _bpm, double _ppqPos, bool _isPlaying, size_t _sampleCount, bool _ppqKnown = true);

		void restart();

		// Whether the device starts and stops with the host. The timing clocks are sent either way. Any thread
		void setTransportEnabled(const bool _enabled) { m_transportWanted.store(_enabled, std::memory_order_relaxed); }
		bool isTransportEnabled() const { return m_transportWanted.load(std::memory_order_relaxed); }

	private:
		void stop();
		void start(double _ppqPos);

		Plugin& m_plugin;

		std::atomic<bool> m_transportWanted{true};
		bool m_transport = true;	// what the device has been told so far, as seen by the audio thread
		bool m_isPlaying = false;
		int64_t m_nextClockTick = 0;
		double m_expectedPpq = 0.0;
		double m_lastBpm = 0.0;
	};
}
