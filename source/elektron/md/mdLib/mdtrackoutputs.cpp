#include "mdtrackoutputs.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace md
{
	namespace
	{
		// A block is stored before the machine plays it, by up to three blocks, and read after the host's block
		constexpr uint32_t g_aheadFrames = 512;

		uint32_t blockShift(uint32_t _frames)
		{
			assert(_frames && !(_frames & (_frames - 1)));
			uint32_t shift = 0;
			for(; _frames > 1; _frames >>= 1)
				++shift;
			return shift;
		}
	}

	TrackOutputs::TrackOutputs(const uint32_t _tracks, const uint32_t _blockFrames)
		: m_tracks(_tracks), m_blockFrames(_blockFrames), m_blockShift(blockShift(_blockFrames))
	{
		reserve(1024);
	}

	void TrackOutputs::reserve(const uint32_t _hostFrames)
	{
		// Frames that the host left in the codec queue count for its next block: at most one host block more
		const auto needed = 2 * static_cast<uint64_t>(_hostFrames) + g_aheadFrames;
		if(static_cast<uint64_t>(m_blocks) * m_blockFrames >= needed)
			return;
		uint32_t blocks = std::max(m_blocks, 1u);
		while(static_cast<uint64_t>(blocks) * m_blockFrames < needed)
			blocks *= 2;
		m_blocks = blocks;
		const auto entries = std::move(m_entries);
		const auto samples = std::move(m_samples);
		m_entries.assign(static_cast<size_t>(m_tracks) * m_blocks, {});
		m_samples.assign(m_entries.size() * m_blockFrames * 2, 0.0f);
		// What is stored may still be to be played
		const auto oldBlocks = entries.size() / m_tracks;
		for(size_t i = 0; i < entries.size(); ++i)
		{
			if(!entries[i].used)
				continue;
			const auto block = write(static_cast<uint32_t>(i / oldBlocks), entries[i].frame);
			const auto* const source = samples.data() + i * m_blockFrames * 2;
			std::copy_n(source, m_blockFrames, block.left);
			std::copy_n(source + m_blockFrames, m_blockFrames, block.right);
		}
	}

	TrackOutputs::Block TrackOutputs::write(const uint32_t _track, const uint32_t _frame)
	{
		const auto index = blockIndex(_track, _frame);
		m_entries[index] = {_frame, true};
		auto* const samples = m_samples.data() + index * m_blockFrames * 2;
		return {samples, samples + m_blockFrames};
	}

	void TrackOutputs::read(const uint32_t _track, const uint32_t* _frames, const uint32_t _count,
		float* _left, float* _right) const
	{
		// The block that starts at or before the frame is in the place of the frame or in the one before
		const auto* const trackEntries = m_entries.data() + static_cast<size_t>(_track) * m_blocks;
		const auto blockMask = m_blocks - 1;
		const auto find = [&](const uint32_t _frame) -> const Entry*
		{
			for(const auto start : {_frame, _frame - m_blockFrames})
			{
				const auto& entry = trackEntries[(start >> m_blockShift) & blockMask];
				if(entry.used && _frame - entry.frame < m_blockFrames)
					return &entry;
			}
			return nullptr;
		};

		const Entry* entry = nullptr;
		const float* samples = nullptr;
		for(uint32_t i = 0; i < _count; ++i)
		{
			const auto frame = _frames[i];
			if(!entry || frame - entry->frame >= m_blockFrames)
			{
				entry = frame ? find(frame) : nullptr;
				if(entry)
					samples = m_samples.data() + static_cast<size_t>(entry - m_entries.data()) * m_blockFrames * 2;
			}
			const auto offset = entry && frame ? frame - entry->frame : 0;
			_left[i] = entry && frame ? samples[offset] : 0.0f;
			_right[i] = entry && frame ? samples[offset + m_blockFrames] : 0.0f;
		}
	}
}
