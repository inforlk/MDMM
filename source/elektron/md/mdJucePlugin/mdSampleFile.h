#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <string>
#include <vector>

namespace mdJucePlugin
{
	// An audio file made ready for the Machinedrum's sample memory: mono, 16 bit, 44.1 kHz at most.
	struct SampleFile
	{
		std::string fileName;
		std::string format;		// what the file was and what became of it
		std::string name;		// suggested for the machine
		std::vector<int16_t> samples;
		double rate = 0;

		double seconds() const { return rate > 0 ? static_cast<double>(samples.size()) / rate : 0.0; }
	};

	bool isSampleFile(const std::string& _path);	// by its extension
	// The pattern for a file dialog.
	juce::String sampleFilePattern();
	// False with the reason in _error.
	bool loadSampleFile(const juce::File& _file, SampleFile& _sample, std::string& _error);
	// Another sample rate, low-passed where it goes down.
	std::vector<float> resample(const std::vector<float>& _in, double _from, double _to);
}
