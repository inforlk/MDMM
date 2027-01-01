#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace md
{
	/*	Each track on its own, in stereo, for the optional track outputs of the plug-in: after the track's effects,
		level and pan, before the Machinedrum's master effects.

		The firmware has no such outputs. Hardware::readTrackOutputs copies every block that the DSPs render for a
		track from their memory, between their slices, and only reads there: the machine runs the same with and
		without it. Blocks are stored here by the codec frame at which the same block leaves the machine in the mix.
		Every codec frame carries its number to the host (Hardware::m_audioOutputs), and what is played for a track
		is looked up by it. So the tracks stay sample-aligned with the original outputs, whatever the host's block
		size, and a frame that the mix lost is lost here too.

		Emulation thread only.
	*/
	class TrackOutputs
	{
	public:
		static constexpr size_t MaxTracks = 16;

		// _blockFrames: what the firmware renders at a time, a power of two
		TrackOutputs(uint32_t _tracks, uint32_t _blockFrames);

		uint32_t tracks() const { return m_tracks; }
		uint32_t blockFrames() const { return m_blockFrames; }

		// Makes room for host blocks of this length, before one is rendered.
		void reserve(uint32_t _hostFrames);

		// The two channels of a block, to be filled in. _frame is the codec frame its first sample belongs to.
		struct Block
		{
			float* left;
			float* right;
		};
		Block write(uint32_t _track, uint32_t _frame);

		// The track at the given codec frames. 0 stands for a frame without audio, and frames nobody stored are silent.
		void read(uint32_t _track, const uint32_t* _frames, uint32_t _count, float* _left, float* _right) const;

	private:
		struct Entry
		{
			uint32_t frame = 0;
			bool used = false;
		};

		size_t blockIndex(const uint32_t _track, const uint32_t _frame) const
		{
			return static_cast<size_t>(_track) * m_blocks + ((_frame >> m_blockShift) & (m_blocks - 1));
		}

		const uint32_t m_tracks;
		const uint32_t m_blockFrames;
		const uint32_t m_blockShift;
		uint32_t m_blocks = 0;			// per track, a power of two
		std::vector<Entry> m_entries;	// per track and block
		std::vector<float> m_samples;	// per track and block: left, then right
	};
}
