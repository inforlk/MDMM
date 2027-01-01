// Track output storage without a firmware image: both firmware block sizes,
// missing/discontinuous codec frames, growth, overwrites and the 32-bit wrap.
#include "mdLib/mdtrackoutputs.h"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace
{
	void require(bool condition, const char* message)
	{
		if(!condition)
			throw std::runtime_error(message);
	}

	float sample(uint32_t track, uint32_t offset)
	{
		return static_cast<float>(track * 128 + offset + 1);
	}

	void write(md::TrackOutputs& outputs, uint32_t track, uint32_t frame)
	{
		const auto block = outputs.write(track, frame);
		for(uint32_t i = 0; i < outputs.blockFrames(); ++i)
		{
			block.left[i] = sample(track, i);
			block.right[i] = -block.left[i];
		}
	}

	void check(const md::TrackOutputs& outputs, uint32_t track,
		const std::vector<uint32_t>& frames, const std::vector<uint32_t>& starts)
	{
		std::vector<float> left(frames.size(), 999.0f), right(left);
		outputs.read(track, frames.data(), static_cast<uint32_t>(frames.size()), left.data(), right.data());
		for(size_t i = 0; i < frames.size(); ++i)
		{
			float expectedLeft = 0.0f, expectedRight = 0.0f;
			if(frames[i])
				for(const auto start : starts)
				{
					const auto offset = frames[i] - start;
					if(offset < outputs.blockFrames())
					{
						expectedLeft = sample(track, offset);
						expectedRight = -expectedLeft;
						break;
					}
				}
			require(!std::memcmp(&left[i], &expectedLeft, sizeof(float)), "left sample differs");
			require(!std::memcmp(&right[i], &expectedRight, sizeof(float)), "right sample differs");
		}
	}

	void test(uint32_t blockFrames, uint32_t tracks)
	{
		md::TrackOutputs outputs(tracks, blockFrames);
		constexpr uint32_t first = 13;
		const auto second = first + 2 * blockFrames;
		for(uint32_t track = 0; track < tracks; ++track)
		{
			write(outputs, track, first);
			if(track % 2 == 0)
				write(outputs, track, second);
		}
		std::vector<uint32_t> frames;
		for(uint32_t i = 0; i < 4 * blockFrames; ++i)
			frames.push_back(first - 1 + i);
		frames.insert(frames.begin() + 5, 0);
		frames.push_back(first + 3);
		frames.push_back(0);
		frames.push_back(second + 1);

		for(int pass = 0; pass < 2; ++pass)
		{
			for(uint32_t track = 0; track < tracks; ++track)
				check(outputs, track, frames, track % 2 == 0 ?
					std::vector<uint32_t>{first, second} : std::vector<uint32_t>{first});
			outputs.reserve(4096);
		}

		// 16,384 frames is the new ring capacity (2 * 4096 + 512 rounded up).
		// Only the matching track and time slot are replaced.
		const auto replacement = first + 16384;
		write(outputs, 0, replacement);
		check(outputs, 0, {first, second, replacement, replacement + blockFrames - 1}, {second, replacement});
		check(outputs, 1, {first, replacement}, {first});

		md::TrackOutputs wrapped(tracks, blockFrames);
		const auto start = std::numeric_limits<uint32_t>::max() - 7;
		write(wrapped, 0, start);
		frames.clear();
		for(uint32_t i = 0; i < blockFrames + 2; ++i)
			frames.push_back(start + i);
		check(wrapped, 0, frames, {start});
	}
}

int main()
{
	try
	{
		test(32, 16);
		test(16, 6);
		std::cout << "mdTrackOutputsTest: PASS\n";
		return 0;
	}
	catch(const std::exception& e)
	{
		std::cerr << "mdTrackOutputsTest: " << e.what() << '\n';
		return 1;
	}
}
