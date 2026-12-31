#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace mdJucePlugin
{
	// Plays a sample over the plug-in's main output, to hear it before it goes to the machine. The audio thread never
	// waits and never frees: it skips a block while the message thread changes the sample.
	class SamplePreview
	{
	public:
		// Message thread.
		void start(std::vector<int16_t> _samples, const double _rate)
		{
			{
				const juce::SpinLock::ScopedLockType lock(m_lock);
				std::swap(m_samples, _samples);
				m_rate = _rate;
				m_position = 0;
				m_playing = !m_samples.empty() && _rate > 0;
			}
			// What played before is freed here, outside the lock.
		}
		void stop() { m_playing = false; }
		bool isPlaying() const { return m_playing; }

		// Audio thread.
		void process(juce::AudioBuffer<float>& _buffer, const double _hostRate, const float _gain)
		{
			if(!m_playing || _hostRate <= 0)
				return;
			const juce::SpinLock::ScopedTryLockType lock(m_lock);
			if(!lock.isLocked())
				return;
			const auto channels = std::min(2, _buffer.getNumChannels());
			const auto step = m_rate / _hostRate;
			for(int i = 0; i < _buffer.getNumSamples(); ++i, m_position += step)
			{
				const auto k = static_cast<int64_t>(m_position);
				if(k >= static_cast<int64_t>(m_samples.size()))
				{
					m_playing = false;
					return;
				}
				const auto t = static_cast<float>(m_position - static_cast<double>(k));
				const auto a = at(k - 1), b = at(k), c = at(k + 1), d = at(k + 2);
				// Catmull-Rom.
				const auto v = b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
				for(int ch = 0; ch < channels; ++ch)
					_buffer.addSample(ch, i, v * _gain);
			}
		}

	private:
		float at(const int64_t _i) const
		{
			return _i < 0 || _i >= static_cast<int64_t>(m_samples.size()) ? 0.0f
				: static_cast<float>(m_samples[static_cast<size_t>(_i)]) / 32768.0f;
		}

		juce::SpinLock m_lock;
		std::vector<int16_t> m_samples;
		double m_rate = 0;
		double m_position = 0;
		std::atomic<bool> m_playing{false};
	};
}
