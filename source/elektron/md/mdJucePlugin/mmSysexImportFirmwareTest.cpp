#include "mdAutomationTestSupport.h"

#include "mdLib/mdhardware.h"
#include "mdLib/mdpanel.h"
#include "mdLib/mdrambridge.h"
#include "mdLibTest/sysexContentOracle.h"
#include "synthLib/romLoader.h"

#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>

// The Monomachine takes a file without anyone touching its menus: the plug-in opens the receive windows, the machine
// counts what it takes, and the main screen comes back.
namespace
{
	using namespace mdAutomationTest;
	using md::PanelControl;
	using Bytes = std::vector<uint8_t>;
	using State = md::MidiSysexTransferState;

	constexpr auto g_model = md::MachineModel::Monomachine;
	constexpr uint32_t g_dumpMode = 0x26a3b8;
	constexpr uint32_t g_digiProMode = 0x26a4d0;

	Bytes load(const std::string& _path)
	{
		std::ifstream file(_path, std::ios::binary);
		return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	}

	void append(Bytes& _to, const Bytes& _from) { _to.insert(_to.end(), _from.begin(), _from.end()); }

	// Checksum and length of a dump, the sum starting at _from.
	void seal(Bytes& _message, const size_t _from)
	{
		const auto size = _message.size();
		uint32_t sum = 0;
		for(size_t i = _from; i < size - 5; ++i)
			sum += _message[i];
		_message[size - 5] = static_cast<uint8_t>((sum >> 7) & 0x7f);
		_message[size - 4] = static_cast<uint8_t>(sum & 0x7f);
		_message[size - 3] = static_cast<uint8_t>(((size - 10) >> 7) & 0x7f);
		_message[size - 2] = static_cast<uint8_t>((size - 10) & 0x7f);
	}

	Bytes waveform(const uint8_t _slot, const uint8_t _version = 1)
	{
		Bytes wave;
		for(int i = 0; i < 3066; ++i)
		{
			const auto value = static_cast<int16_t>(12000.0 * std::sin(i * 0.0123 * (_slot + 1)));
			wave.push_back(static_cast<uint8_t>(value >> 8));
			wave.push_back(static_cast<uint8_t>(value));
		}
		Bytes message{0xf0, 0x00, 0x20, 0x3c, 0x03, 0x00, 0x5d, _version, 0x01, _slot, 'T', 'S', 'T',
			static_cast<uint8_t>('1' + _slot)};
		for(size_t i = 0; i < wave.size(); i += 7)
		{
			const auto count = std::min<size_t>(7, wave.size() - i);
			uint8_t high = 0;
			for(size_t k = 0; k < count; ++k)
				high = static_cast<uint8_t>(high | ((wave[i + k] >> 7) << (6 - k)));
			message.push_back(high);
			for(size_t k = 0; k < count; ++k)
				message.push_back(wave[i + k] & 0x7f);
		}
		message.insert(message.end(), {0, 0, 0, 0, 0xf7});
		seal(message, 10);
		return message;
	}

	class Machine
	{
	public:
		Machine() : m_harness(g_model) {}

		void seconds(const double _seconds)
		{
			m_harness.process(static_cast<int>(_seconds * 48000 / BlockSize));
			(void)m_harness.processor.serviceFactoryInitialization();
		}

		void boot()
		{
			m_harness.prepare();
			seconds(20);
			require(m_harness.synchronize(), "firmware synchronization timed out");
		}

		void press(const PanelControl _control)
		{
			const auto packet = md::panelPacket(g_model, _control);
			(void)m_harness.processor.sendPanelEvent(packet->row, packet->mask);
			seconds(0.06);
			(void)m_harness.processor.sendPanelEvent(packet->row, 0);
			seconds(0.2);
		}

		template<typename F> auto device(const F& _func)
		{
			return m_harness.processor.getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
			{
				auto* const local = dynamic_cast<md::Device*>(_device);
				require(local != nullptr, "processor did not own a local device");
				md::MicrocontrollerRamBridgeMemory memory(local->getHardware().getUC());
				return _func(*local, memory);
			});
		}

		uint32_t word(const uint32_t _address)
		{
			return device([&](md::Device&, auto& _memory)
			{
				uint32_t value = 0;
				for(uint32_t i = 0; i < 4; ++i)
					value = (value << 8) | _memory.read8(_address + i);
				return value;
			});
		}

		void set(const uint32_t _address, const uint8_t _value)
		{
			device([&](md::Device&, auto& _memory) { _memory.write8(_address + 3, _value); return true; });
		}

		bool mainScreen()
		{
			const auto& layout = md::RamBridge::layoutFor(g_model);
			return word(layout.screen) == layout.mainScreen;
		}

		md::SysexImportProgress progress()
		{
			return device([](md::Device& _device, auto&) { return _device.userSysexImportProgress(); });
		}

		md::SysexImportTicket start(const Bytes& _file)
		{
			auto file = md::prepareMidiSysexTransfer(_file, g_model);
			require(file.has_value(), "the file is not valid");
			return device([&](md::Device& _device, auto&)
			{
				require(_device.opensReceiveScreen(), "the machine's menus are not known");
				const auto ticket = _device.beginUserSysexImport();
				require(ticket.has_value(), "no import possible");
				require(_device.startUserSysexImport(*ticket, *file, false) == md::SysexImportStartResult::Started,
					"the import did not start");
				return *ticket;
			});
		}

		md::SysexImportProgress finish(const md::SysexImportTicket& _ticket)
		{
			for(int i = 0; i < 1200; ++i)
			{
				seconds(0.1);
				const auto now = progress();
				if(now.state != State::Complete && now.state != State::Failed && now.state != State::Cancelled)
				{
					require(now.state != State::WaitingForReceiveMode, "the import waits for the user");
					continue;
				}
				require(mainScreen(), "the main screen did not come back");
				Bytes retired;
				require(device([&](md::Device& _device, auto&) { return _device.retireUserSysexImport(_ticket, retired); }),
					"the import could not be put away");
				return now;
			}
			require(false, "the import does not end");
			return {};
		}

		md::SysexImportProgress import(const Bytes& _file) { return finish(start(_file)); }

		Bytes flash()
		{
			return device([](md::Device& _device, auto&) { return _device.getHardware().copyFlashData(); });
		}

		std::string kitName(const uint32_t _slot)
		{
			return device([&](md::Device& _device, auto& _memory)
			{
				const auto& layout = _device.getRamBridge()->layout();
				std::string name;
				for(uint32_t i = 0; i < 11; ++i)
					name += static_cast<char>(_memory.read8(layout.kitRecords + _slot * layout.kitRecordBytes + i));
				return name;
			});
		}

	private:
		Harness m_harness;
	};

	void verify(const std::string& _romPath, const std::string& _file)
	{
		// Two kits of another machine, each to go into the slot of the other.
		const auto donorMachine = std::make_unique<md::Hardware>(load(_romPath), _romPath, g_model);
		auto& donor = *donorMachine;
		while(!donor.isFirmwareMidiReady() || !donor.isAudioReady())
			donor.advance(64);
		for(int i = 0; i < 44100 * 10 / 64; ++i)
			donor.advance(64);
		const auto kit = [&](const uint8_t _from, const uint8_t _to)
		{
			auto dump = md::test::requestDump(donor, {0xf0, 0, 0x20, 0x3c, 3, 0, 0x52, 2, 1, _from, 0, 0, 0, 0, 0, 0xf7});
			require(dump.size() > 100, "no kit dump");
			dump[9] = _to;
			seal(dump, 9);
			return dump;
		};
		const auto kit0 = kit(1, 0), kit1 = kit(0, 1);

		Machine machine;
		machine.boot();
		const auto name0 = machine.kitName(0), name1 = machine.kitName(1);
		require(name0 != name1, "the two kits have one name");

		// From whatever the windows were left at.
		machine.set(g_dumpMode, 2);
		machine.set(g_digiProMode, 2);
		machine.press(PanelControl::Play);
		auto file = kit0;
		append(file, kit1);
		auto result = machine.import(file);
		require(result.state == State::Complete && result.automatic && result.messages == 2 && result.accepted == 2
			&& !result.refused, "kits: " + std::to_string(result.accepted) + " taken");
		require(machine.kitName(0) == name1 && machine.kitName(1) == name0, "the kits were not stored");
		machine.press(PanelControl::Stop);
		std::cout << "  kits: 2 of 2, while playing\n";

		// Waveforms use another window, and one file may need both. Keys pressed meanwhile do nothing.
		const auto wave0 = waveform(0), wave1 = waveform(1);
		file = kit(0, 0);
		append(file, wave0);
		append(file, wave1);
		append(file, kit(1, 1));
		const auto ticket = machine.start(file);
		machine.press(PanelControl::Exit);
		machine.press(PanelControl::Down);
		result = machine.finish(ticket);
		require(result.state == State::Complete && result.messages == 4 && result.accepted == 4 && !result.refused,
			"kits and waveforms: " + std::to_string(result.accepted) + " taken");
		require(machine.kitName(0) == name0 && machine.kitName(1) == name1, "the kits did not come back");
		auto waves = wave0;
		append(waves, wave1);
		require(md::test::verifyDigiProContents(waves, machine.flash()), "the waveforms were not stored");
		std::cout << "  kits and waveforms in one file: 4 of 4\n";

		// What the machine refuses is not reported as taken.
		result = machine.import(waveform(2, 2));
		require(result.state == State::Complete && result.messages == 1 && result.accepted == 0, "a refused waveform counted");
		std::cout << "  a waveform the machine refuses: 0 of 1\n";

		// Cancelled before the machine waits: nothing is sent.
		const auto cancelled = machine.start(kit0);
		machine.seconds(0.5);
		Bytes retired;
		require(machine.device([&](md::Device& _device, auto&) { return _device.cancelUserSysexImport(cancelled, retired); }),
			"no cancelling");
		require(machine.finish(cancelled).state == State::Cancelled && machine.kitName(0) == name0, "cancelling failed");
		std::cout << "  cancelled in time\n";

		if(_file.empty())
			return;
		result = machine.import(load(_file));
		std::cout << "  " << _file << ": " << result.accepted << " of " << result.messages << ", " << result.refused
			<< " refused, first kit " << machine.kitName(0) << '\n';
		require(result.state == State::Complete && result.accepted == result.messages, "the file was not taken whole");
	}
}

int main(const int _argc, const char* const* _argv)
{
	juce::ScopedJuceInitialiser_GUI juce;
	try
	{
		const auto* const path = std::getenv("GEARMULATOR_MM_FIRMWARE_BIN");
		if(path && *path)
			synthLib::RomLoader::addSearchPath(juce::File(path).getParentDirectory().getFullPathName().toStdString());
		if(!path || !*path || load(path).empty())
		{
			(void)allowMissingFirmware("mmSysexImportFirmwareTest", g_model);
			return SkipReturnCode;
		}
		verify(path, _argc > 1 ? _argv[1] : "");
		std::cout << "mmSysexImportFirmwareTest: PASS\n";
		return 0;
	}
	catch(const std::exception& error)
	{
		std::cerr << "mmSysexImportFirmwareTest: " << error.what() << '\n';
		return 1;
	}
}
