#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace md
{
	/*	How loud each track is, for the mixer view: the highest level since the last look, 1 for full scale, after the
		track's level and volume and before its pan and the effects. Hardware::readMeters takes it from the DSPs'
		memory, between their slices, and only reads there: the machine runs the same with and without it.

		It costs nothing unless somebody looks: a look keeps the emulation measuring for half a second.
	*/
	class Meters
	{
	public:
		static constexpr size_t MaxTracks = 16;
		static constexpr size_t Outputs = 2;	// the main ones, left and right

		struct Levels
		{
			std::array<float, MaxTracks> tracks{};
			std::array<float, Outputs> main{};
		};

		// Any one thread.
		Levels take()
		{
			m_framesLeft.store(FramesPerLook, std::memory_order_relaxed);
			Levels levels;
			for(size_t i = 0; i < m_tracks.size(); ++i)
				levels.tracks[i] = m_tracks[i].exchange(0.0f, std::memory_order_relaxed);
			for(size_t i = 0; i < m_main.size(); ++i)
				levels.main[i] = m_main[i].exchange(0.0f, std::memory_order_relaxed);
			return levels;
		}

		// Emulation thread.
		bool wanted() const { return m_framesLeft.load(std::memory_order_relaxed) > 0; }
		void advance(const uint32_t _frames)
		{
			if(wanted())
				m_framesLeft.fetch_sub(static_cast<int32_t>(_frames), std::memory_order_relaxed);
		}
		void track(const size_t _track, const float _level) { raise(m_tracks[_track], _level); }
		void main(const size_t _output, const float _level) { raise(m_main[_output], _level); }

	private:
		static constexpr int32_t FramesPerLook = 22050;

		static void raise(std::atomic<float>& _level, const float _value)
		{
			auto level = _level.load(std::memory_order_relaxed);
			while(level < _value && !_level.compare_exchange_weak(level, _value, std::memory_order_relaxed)) {}
		}

		std::array<std::atomic<float>, MaxTracks> m_tracks{};
		std::array<std::atomic<float>, Outputs> m_main{};
		std::atomic<int32_t> m_framesLeft{0};
	};
}
