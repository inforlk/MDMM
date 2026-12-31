#include "mdSampleFile.h"

#include "mdLib/mdsamplebank.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace mdJucePlugin
{
	namespace
	{
		constexpr double g_maxSeconds = 60.0;	// the memory holds less than half of it at 44.1 kHz

		std::string kilohertz(const double _rate)
		{
			auto text = juce::String(_rate / 1000.0, 2);
			while(text.endsWithChar('0'))
				text = text.dropLastCharacters(1);
			return text.trimCharactersAtEnd(".").toStdString() + " kHz";
		}
	}

	bool isSampleFile(const std::string& _path)
	{
		return juce::File::createFileWithoutCheckingPath(juce::String::fromUTF8(_path.c_str()))
			.hasFileExtension("wav;aif;aiff;flac");
	}

	juce::String sampleFilePattern()
	{
		return "*.wav;*.aif;*.aiff;*.flac";
	}

	std::vector<float> resample(const std::vector<float>& _in, const double _from, const double _to)
	{
		if(_in.empty() || _from <= 0 || _to <= 0 || _from == _to)
			return _in;
		// A windowed sinc, its cut-off below half of the lower rate.
		constexpr double zeroCrossings = 32.0;
		constexpr double pi = juce::MathConstants<double>::pi;
		const auto step = _from / _to;
		const auto cutoff = std::min(1.0, _to / _from) * 0.97;
		const auto reach = zeroCrossings / cutoff;
		const auto size = static_cast<int64_t>(_in.size());
		std::vector<float> out(static_cast<size_t>(std::max(1.0, std::round(static_cast<double>(size) / step))));
		for(size_t i = 0; i < out.size(); ++i)
		{
			const auto centre = static_cast<double>(i) * step;
			const auto first = std::max<int64_t>(0, static_cast<int64_t>(std::ceil(centre - reach)));
			const auto last = std::min(size - 1, static_cast<int64_t>(std::floor(centre + reach)));
			double sum = 0;
			for(auto k = first; k <= last; ++k)
			{
				const auto x = static_cast<double>(k) - centre;
				const auto t = pi * x * cutoff;
				const auto sinc = std::abs(t) < 1e-9 ? 1.0 : std::sin(t) / t;
				const auto window = 0.42 + 0.5 * std::cos(pi * x / reach) + 0.08 * std::cos(2.0 * pi * x / reach);
				sum += static_cast<double>(_in[static_cast<size_t>(k)]) * sinc * window;
			}
			out[i] = static_cast<float>(sum * cutoff);
		}
		return out;
	}

	bool loadSampleFile(const juce::File& _file, SampleFile& _sample, std::string& _error)
	{
		juce::AudioFormatManager formats;
		formats.registerBasicFormats();
		const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(_file));
		if(!reader || reader->sampleRate <= 0 || reader->numChannels == 0 || reader->lengthInSamples <= 0)
		{
			_error = "This file could not be read as audio.";
			return false;
		}
		if(static_cast<double>(reader->lengthInSamples) / reader->sampleRate > g_maxSeconds)
		{
			_error = "This file is longer than the sample memory of the machine.";
			return false;
		}
		const auto length = static_cast<int>(reader->lengthInSamples);
		const auto channels = static_cast<int>(reader->numChannels);
		juce::AudioBuffer<float> audio(channels, length);
		if(!reader->read(audio.getArrayOfWritePointers(), channels, 0, length))
		{
			_error = "This file could not be read completely.";
			return false;
		}
		std::vector<float> mono(static_cast<size_t>(length));
		for(int c = 0; c < channels; ++c)
		{
			const auto* in = audio.getReadPointer(c);
			for(size_t i = 0; i < mono.size(); ++i)
				mono[i] += in[i] / static_cast<float>(channels);
		}

		SampleFile sample;
		sample.rate = std::min(reader->sampleRate, md::SampleBank::MaxRate);
		mono = resample(mono, reader->sampleRate, sample.rate);
		sample.samples.reserve(mono.size());
		for(const auto v : mono)
			sample.samples.push_back(static_cast<int16_t>(std::lround(std::clamp(static_cast<double>(v), -1.0, 1.0) * 32767.0)));

		sample.fileName = _file.getFileName().toStdString();
		sample.name = md::sampleName(_file.getFileNameWithoutExtension().toStdString());
		if(sample.name.empty())
			sample.name = "SMPL";
		const auto source = std::string(channels == 1 ? "Mono" : channels == 2 ? "Stereo"
			: std::to_string(channels) + " channels") + ", " + std::to_string(reader->bitsPerSample) + " bit, "
			+ kilohertz(reader->sampleRate);
		const auto result = "mono, 16 bit, " + kilohertz(sample.rate);
		sample.format = source + " \xe2\x86\x92 " + result;
		if(channels == 1 && reader->bitsPerSample == 16 && sample.rate == reader->sampleRate)
			sample.format = source;
		_sample = std::move(sample);
		return true;
	}
}
