// The optional track outputs against the machine's own mix, with the real firmware: the mix is the same with and
// without them, the Monomachine's tracks add up to it to the bit, the Machinedrum's up to its master effects.

#include "mdLib/mddevice.h"
#include "mdLib/mdrambridge.h"
#include "mdLib/mdromloader.h"
#include "mdLib/mdtypes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
	constexpr uint32_t g_original = 6;	// output channels without the tracks

	void require(const bool _condition, const std::string& _message)
	{
		if(!_condition)
			throw std::runtime_error(_message);
	}

	class Machine
	{
	public:
		using Channels = std::vector<std::vector<float>>;

		Machine(const md::Rom& _rom, const md::MachineModel _model, const bool _trackOutputs) : m_model(_model)
		{
			synthLib::DeviceCreateParams params;
			params.romData = _rom.data();
			params.romName = _rom.getFilename();
			params.customData = md::deviceCustomData(_model, _trackOutputs);
			m_device = std::make_unique<md::Device>(params);
			require(m_device->isValid(), "no valid device");
			for(const auto& output : m_device->getHardware().getAudioOutputs())
				require(output.capacity() >= 1024, "codec storage reserved before rendering");
			require(m_device->getChannelCountOut() == g_original + (_trackOutputs ? 2 * md::trackCount(_model) : 0),
				"wrong number of outputs");
		}

		md::Device& device() { return *m_device; }

		Channels render(const uint32_t _frames, const std::vector<uint32_t>& _blocks,
			std::vector<synthLib::SMidiEvent> _midi = {})
		{
			Channels result(m_device->getChannelCountOut(), std::vector<float>(_frames, 99.0f));
			const std::vector<float> silence(4096, 0.0f);
			const synthLib::TAudioInputs inputs{silence.data(), silence.data(), nullptr, nullptr};
			std::vector<synthLib::SMidiEvent> midiOut;
			uint32_t position = 0;
			for(size_t i = 0; position < _frames; ++i)
			{
				const auto block = std::min(_blocks[i % _blocks.size()], _frames - position);
				synthLib::TAudioOutputs outputs{};
				for(size_t channel = 0; channel < result.size(); ++channel)
					outputs[channel] = result[channel].data() + position;
				midiOut.clear();
				m_device->process(inputs, outputs, block, _midi, midiOut);
				_midi.clear();
				position += block;
			}
			return result;
		}

		void boot()
		{
			render(44100 * (m_model == md::MachineModel::Machinedrum ? 18 : 20), {1024});
			require(m_device->getHardware().isFirmwareMidiReady(), "the firmware did not start");
		}

		// Every track once, with levels and pans that change while they sound
		Channels play(const std::vector<uint32_t>& _blocks)
		{
			static constexpr std::array<uint8_t, 16> drums{36, 38, 40, 41, 43, 45, 47, 48, 50, 52, 53, 55, 57, 59, 60, 62};
			const bool drum = m_model == md::MachineModel::Machinedrum;
			Channels all(m_device->getChannelCountOut());
			for(uint8_t n = 0; n < 16; ++n)
			{
				const auto channel = static_cast<uint8_t>(drum ? 0 : n % 6);
				std::vector<synthLib::SMidiEvent> midi;
				midi.emplace_back(synthLib::MidiEventSource::Host, static_cast<uint8_t>(synthLib::M_NOTEON + channel),
					static_cast<uint8_t>(drum ? drums[n] : 40 + n * 7 % 30), 100);
				const auto control = [&](const uint32_t _track, const uint8_t _controller, const uint8_t _value)
				{
					midi.emplace_back(synthLib::MidiEventSource::Host,
						static_cast<uint8_t>(synthLib::M_CONTROLCHANGE + _track), _controller, _value);
				};
				if(n > 8 && drum)
					control((n - 1u) / 4, static_cast<uint8_t>(8 + (n - 1) % 4), static_cast<uint8_t>(40 + n * 37 % 80));
				if(n > 8 && !drum)
				{
					control(channel, 7, static_cast<uint8_t>(30 + n * 37 % 80));
					control((n + 1u) % 6, 10, static_cast<uint8_t>(n * 53 % 128));
				}
				const auto part = render(8820, _blocks, midi);
				for(size_t i = 0; i < part.size(); ++i)
					all[i].insert(all[i].end(), part[i].begin(), part[i].end());
			}
			return all;
		}

	private:
		const md::MachineModel m_model;
		std::unique_ptr<md::Device> m_device;
	};

	double energy(const std::vector<float>& _samples)
	{
		double sum = 0.0;
		for(const auto sample : _samples)
			sum += static_cast<double>(sample) * sample;
		return sum;
	}

	void verifySum(const Machine::Channels& _out, const md::MachineModel _model, const std::string& _when)
	{
		const auto tracks = md::trackCount(_model);
		uint32_t playing = 0;
		for(uint32_t t = 0; t < tracks; ++t)
			playing += energy(_out[g_original + 2 * t]) + energy(_out[g_original + 2 * t + 1]) > 1e-3;
		require(playing >= (_model == md::MachineModel::Machinedrum ? 8u : 5u), _when + ": too few tracks play");

		for(size_t side = 0; side < 2; ++side)
		{
			double mixEnergy = 0.0, restEnergy = 0.0, highest = 0.0;
			for(size_t i = 0; i < _out[0].size(); ++i)
			{
				double mix = 0.0, sum = 0.0;
				for(size_t output = 0; output < g_original; output += 2)
					mix += _out[output + side][i];
				for(uint32_t t = 0; t < tracks; ++t)
					sum += _out[g_original + 2 * t + side][i];
				mixEnergy += mix * mix;
				restEnergy += (mix - sum) * (mix - sum);
				highest = std::max(highest, std::abs(mix - sum));
			}
			require(mixEnergy > 1.0, _when + ": the machine is silent");
			std::cout << _when << ", side " << side << ": rest " << 10.0 * std::log10(restEnergy / mixEnergy + 1e-30)
				<< " dB, highest " << highest << '\n';
			if(_model == md::MachineModel::Monomachine)
				require(highest == 0.0, _when + ": the tracks do not add up to the mix");
			else
				require(restEnergy < 0.01 * mixEnergy, _when + ": the tracks are too far from the mix");
		}
	}

	void verifyModel(const md::Rom& _rom, const md::MachineModel _model)
	{
		Machine with(_rom, _model, true), without(_rom, _model, false);
		with.boot();
		without.boot();

		// Same machine, same mix
		const auto expected = without.play({256});
		const auto out = with.play({256});
		for(size_t channel = 0; channel < g_original; ++channel)
			require(!std::memcmp(out[channel].data(), expected[channel].data(), expected[channel].size() * sizeof(float)),
				"the track outputs changed the machine's own");
		verifySum(out, _model, "blocks of 256");
		verifySum(with.play({1, 64, 2048, 33, 480, 7}), _model, "mixed blocks");

		if(_model == md::MachineModel::Machinedrum)
		{
			// A track routed to an output of its own moves to another buffer, and so do those after it. The first
			// global slot holds the 16 routings; loading the slot makes the firmware use them.
			constexpr uint32_t track = 2, outputC = 2, routings = 0x1120cc;
			auto& hardware = with.device().getHardware();
			md::MicrocontrollerRamBridgeMemory memory(hardware.getUC());
			const auto setRoute = [&](const uint8_t _output)
			{
				memory.write8(routings + track, _output);
				synthLib::SMidiEvent load(synthLib::MidiEventSource::Host);
				load.sysex = {0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x56, 0x00, 0xf7};
				with.render(22050, {256}, {load});
				require(hardware.getDspMixer().dsp().memory().get(dsp56k::MemArea_Y, 0x100 + 5 * track) == _output,
					"the firmware does not use the routing");
			};
			require(memory.read8(routings + track) == 6, "the track is not routed to the main outputs");
			setRoute(outputC);
			const auto routed = with.play({256});
			setRoute(6);
			const auto& single = routed[outputC];
			const auto& left = routed[g_original + 2 * track];
			require(energy(single) > 0.1, "output C is silent");
			double best = 0.0;
			for(int shift = -64; shift <= 64; ++shift)
			{
				double product = 0.0;
				for(size_t i = 64; i + 64 < single.size(); ++i)
					product += static_cast<double>(single[i]) * left[static_cast<size_t>(static_cast<int64_t>(i) + shift)];
				best = std::max(best, std::abs(product) / std::sqrt(energy(single) * energy(left) + 1e-30));
			}
			std::cout << "routed to output C: correlation " << best << '\n';
			require(best > 0.95, "a track routed to its own output is not at its track output");

			auto rest = routed;
			for(size_t side = 0; side < 2; ++side)
			{
				rest[outputC + side].assign(rest[0].size(), 0.0f);
				rest[g_original + 2 * track + side].assign(rest[0].size(), 0.0f);
			}
			verifySum(rest, _model, "the other tracks");
		}

#if SYNTHLIB_DEMO_MODE == 0
		// Loading a project replaces the machine
		std::vector<uint8_t> state;
		require(with.device().getState(state, synthLib::StateTypeGlobal) && !state.empty(), "no state");
		require(with.device().setState(state, synthLib::StateTypeGlobal), "the state was refused");
		with.boot();
		verifySum(with.play({128}), _model, "after loading a project");
#endif
	}
}

int main(const int _argc, char* _argv[])
{
	try
	{
		bool tested = false;
		for(const auto model : {md::MachineModel::Machinedrum, md::MachineModel::Monomachine})
		{
			const auto* const name = model == md::MachineModel::Machinedrum ? "--md" : "--mm";
			if(_argc > 1 && std::string(_argv[1]) != name)
				continue;
			const auto rom = md::RomLoader::findROM(model);
			if(!rom.isValid())
				continue;
			verifyModel(rom, model);
			tested = true;
		}
		if(!tested)
		{
			std::cout << "no firmware, skipped\n";
			return 77;
		}
		std::cout << "track outputs verified\n";
		return 0;
	}
	catch(const std::exception& e)
	{
		std::cerr << "track outputs test failed: " << e.what() << '\n';
		return 1;
	}
}
