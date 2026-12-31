// The samples view in the real editor on the real firmware: audio files dropped on it, named, heard, sent to the
// emulated machine, found in its flash and played by its ROM machines, also from a project loaded into another
// instance. The file import is checked first, without firmware. With GEARMULATOR_SAMPLES_SNAPSHOT_DIR set, the view is
// also painted to <dir>/samples_*.png.
#include "mdBoardTestSupport.h"
#include "mdEditor.h"
#include "mdPluginEditorState.h"
#include "mdSampleFile.h"
#include "mdSamplesView.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlElemCanvas.h"
#include "juceRmlUi/rmlInterfaces.h"

#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/Elements/ElementFormControlInput.h"

#include "synthLib/romLoader.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>

namespace mdJucePlugin
{
	struct SamplesViewTestAccess
	{
		using Rect = SequencerModel::Rect;

		static SamplesView& view(Editor& _editor) { return *_editor.m_samplesView; }
		static void tick(Editor& _editor, const double _now)
		{
			const auto bridge = _editor.getRamBridge();
			_editor.serviceUserSysexProgress();
			_editor.m_sequencerView->tick(bridge, _now);
			_editor.m_mixerView->tick(bridge, _now);
			_editor.m_samplesView->tick(_now);
		}
		static const SequencerModel& model(const SamplesView& _v) { return _v.m_model; }
		static juceRmlUi::ElemCanvas& canvas(const SamplesView& _v) { return *_v.m_canvas; }
		static Rml::ElementFormControlInput& name(const SamplesView& _v) { return *_v.m_name; }
		static void paint(const SamplesView& _v, juce::Graphics& _g) { _v.paint(_g); }
		static Rect slot(const SamplesView& _v, const int _s) { return _v.slotRect(_s); }
		static Rect send(const SamplesView& _v) { return _v.sendButton(); }
		static Rect listen(const SamplesView& _v) { return _v.listenButton(); }
		static Rect files(const SamplesView& _v) { return _v.filesBox(); }
		static Rect remove(const SamplesView& _v) { return _v.removeButton(); }
		static const md::SampleBank& bank(const SamplesView& _v) { return _v.m_bank; }
		static bool hasBank(const SamplesView& _v) { return _v.m_hasBank; }
		static const std::vector<int16_t>& stored(const SamplesView& _v) { return _v.m_stored.samples; }
		static size_t pending(const SamplesView& _v) { return _v.m_pending.size(); }
		static bool hasPending(const SamplesView& _v, const int _s) { return _v.pending(_s) != nullptr; }
		static int selected(const SamplesView& _v) { return _v.m_selected; }
		static bool sending(const SamplesView& _v) { return _v.isSending(); }
		static bool canSend(const SamplesView& _v) { return _v.canSend(); }
		static bool problem(const SamplesView& _v) { return _v.m_problem; }
		static const std::string& status(const SamplesView& _v) { return _v.m_status; }
		static void moveTo(SamplesView& _v, const int _s) { _v.moveTo(_s); }
	};
}

namespace
{
	using namespace mdJucePlugin::boardTest;
	using Access = mdJucePlugin::SamplesViewTestAccess;
	constexpr double g_tone = 1000.0;

	juce::File writeTone(const juce::File& _folder, const char* const _name, const double _rate, const int _channels,
		const int _bits, const double _seconds, const double _frequency = g_tone)
	{
		juce::AudioBuffer<float> audio(_channels, static_cast<int>(_rate * _seconds));
		for(int c = 0; c < _channels; ++c)
			for(int i = 0; i < audio.getNumSamples(); ++i)
				audio.setSample(c, i, 0.8f * static_cast<float>(std::sin(juce::MathConstants<double>::twoPi * _frequency * i / _rate)));
		const auto file = _folder.getChildFile(_name);
		juce::WavAudioFormat format;
		auto stream = std::make_unique<juce::FileOutputStream>(file);
		std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(stream.get(), _rate,
			static_cast<unsigned>(_channels), _bits, {}, 0));
		require(writer != nullptr, "could not write a test file");
		(void)stream.release();
		require(writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples()), "could not write a test file");
		return file;
	}

	// How much of a signal is a tone of this frequency, 0 to 1.
	double purity(const std::vector<float>& _x, const double _rate, const double _frequency)
	{
		double s = 0, c = 0, total = 0;
		for(size_t i = 0; i < _x.size(); ++i)
		{
			const auto w = juce::MathConstants<double>::twoPi * _frequency * static_cast<double>(i) / _rate;
			const auto x = static_cast<double>(_x[i]);
			s += x * std::sin(w);
			c += x * std::cos(w);
			total += x * x;
		}
		return total > 0 ? 2.0 * (s * s + c * c) / (static_cast<double>(_x.size()) * total) : 0.0;
	}

	std::vector<float> asFloat(const std::vector<int16_t>& _x) { return {_x.begin(), _x.end()}; }

	void testFiles(const juce::File& _folder)
	{
		mdJucePlugin::SampleFile sample;
		std::string error;
		require(loadSampleFile(writeTone(_folder, "kick 909.wav", 48000.0, 2, 24, 0.5), sample, error), error);
		require(sample.rate == 44100.0 && sample.samples.size() == 22050 && sample.name == "KICK",
			"a 48 kHz stereo file was not made mono at 44.1 kHz");
		require(purity(asFloat(sample.samples), 44100.0, g_tone) > 0.999, "converting changed the pitch");
		const auto peak = *std::max_element(sample.samples.begin(), sample.samples.end());
		require(peak > 25900 && peak < 26500, "converting changed the level");
		// Above what the lower rate can hold nothing folds back.
		require(loadSampleFile(writeTone(_folder, "high.wav", 96000.0, 1, 16, 0.2, 30000.0), sample, error), error);
		require(std::all_of(sample.samples.begin() + 100, sample.samples.end() - 100,
			[](const int16_t _v) { return std::abs(_v) < 40; }), "a tone above the new rate folded back");
		require(loadSampleFile(writeTone(_folder, "low.wav", 22050.0, 1, 16, 0.2), sample, error)
			&& sample.rate == 22050.0 && sample.samples.size() == 4410, "a lower rate was not kept");
		const auto text = _folder.getChildFile("text.wav");
		require(text.replaceWithText("not audio") && !loadSampleFile(text, sample, error) && !error.empty(),
			"a file that is not audio was accepted");

		// The dump is one the machine's own transfer code accepts, and holds the samples.
		const std::vector<int16_t> words{0, 1, -1, 32767, -32768, 1234};
		const auto dump = md::encodeSampleDump(47, "ab c1", words, 44100.0);
		require(md::prepareMidiSysexTransfer(dump).has_value(), "the sample dump is not valid");
		require(dump[4] == 47 && std::string(dump.begin() + 29, dump.begin() + 33) == "ABC1", "slot or name are wrong");
		for(size_t i = 0; i < words.size(); ++i)
		{
			const auto* b = &dump[34 + 5 + i * 3];
			const auto v = static_cast<int16_t>(((b[0] << 14 | b[1] << 7 | b[2]) >> 5) ^ 0x8000);
			require(v == words[i], "the sample dump holds other samples");
		}
		require(md::encodeSampleDump(48, "A", words, 44100.0).empty() && md::encodeSampleDump(0, "A", {}, 44100.0).empty(),
			"a sample out of range was encoded");
		// A sample in the flash that starts in the area's last sector and goes on in a free one near its beginning.
		std::vector<int16_t> longSample(40000);
		for(size_t i = 0; i < longSample.size(); ++i)
			longSample[i] = static_cast<int16_t>(i * 7 - 9000);
		std::vector<uint8_t> flash(0x800000, 0xff);
		const auto put = [&](const size_t _at, const std::initializer_list<uint8_t> _bytes)
		{
			std::copy(_bytes.begin(), _bytes.end(), flash.begin() + static_cast<std::ptrdiff_t>(_at));
		};
		put(0x790000, {0x18, 45, 0, 16, 0x58, 0x94, 0, 0, 0x9c, 0x40, 0, 0});
		put(0x310000, {0x1a, 45, 0xff, 0xff});
		put(0x320000, {0x00, 45, 0xff, 0xff});	// one that was deleted
		constexpr size_t inFirst = (0x10000 - 24) / 2;
		for(size_t i = 0; i < longSample.size(); ++i)
		{
			const auto at = i < inFirst ? 0x790000 + 24 + i * 2 : 0x310000 + 4 + (i - inFirst) * 2;
			flash[at] = static_cast<uint8_t>(static_cast<uint16_t>(longSample[i]) >> 8);
			flash[at + 1] = static_cast<uint8_t>(longSample[i] & 0xff);
		}
		require(md::readSampleAudio(flash, 45, 40000) == longSample, "a sample in two sectors was not read");
		require(md::readSampleAudio(flash, 45, 40001).empty() && md::readSampleAudio(flash, 44, 40000).empty(),
			"a sample that is not there was read");
		std::cout << "  files are read, made mono and converted\n";
	}

	class Session
	{
	public:
		Session() : m_machine(md::MachineModel::Machinedrum) {}

		void start()
		{
			m_machine.boot();
			m_machine.seconds(12.0);
			m_machine.synchronize();
			auto& state = static_cast<mdJucePlugin::PluginEditorState&>(m_machine.processor().getOrCreateEditorState());
			m_editor = dynamic_cast<mdJucePlugin::Editor*>(state.getEditor());
			require(m_editor && m_editor->getRmlComponent() && m_editor->getRmlComponent()->getContext(), "no editor");
		}

		Machine& machine() { return m_machine; }
		mdJucePlugin::Editor& editor() { return *m_editor; }
		mdJucePlugin::SamplesView& view() { return Access::view(*m_editor); }
		Rml::Context& context() { return *m_editor->getRmlComponent()->getContext(); }

		void settle(const int _ticks = 30)
		{
			for(int i = 0; i < _ticks; ++i)
			{
				m_machine.process(2);
				m_machine.serviceController();
				Access::tick(*m_editor, m_now += 21.3);
				context().Update();
			}
		}

		Rml::Vector2f point(const Access::Rect& _r)
		{
			auto& canvas = Access::canvas(view());
			const auto& model = Access::model(view());
			const auto offset = canvas.GetAbsoluteOffset(Rml::BoxArea::Content);
			const auto size = canvas.GetBox().GetSize(Rml::BoxArea::Content);
			return {offset.x + (_r.x + _r.w / 2) / model.width() * size.x, offset.y + (_r.y + _r.h / 2) / model.height() * size.y};
		}

		void click(const Rml::Vector2f _p)
		{
			context().ProcessMouseMove(static_cast<int>(_p.x), static_cast<int>(_p.y), 0);
			context().ProcessMouseButtonDown(0, 0);
			context().ProcessMouseButtonUp(0, 0);
			settle(2);
		}
		void click(const Access::Rect& _r) { click(point(_r)); }

		void drop(const std::vector<juce::File>& _files, const Access::Rect& _r)
		{
			juce::StringArray files;
			for(const auto& file : _files)
				files.add(file.getFullPathName());
			auto& component = *m_editor->getRmlComponent();
			const auto p = point(_r);
			// The component takes its own coordinates; find those of this point.
			const auto one = component.toRmlPosition(component.getWidth(), component.getHeight());
			const auto x = juce::roundToInt(p.x * static_cast<float>(component.getWidth()) / static_cast<float>(one.x));
			const auto y = juce::roundToInt(p.y * static_cast<float>(component.getHeight()) / static_cast<float>(one.y));
			component.fileDragEnter(files, x, y);
			component.fileDragMove(files, x, y);
			component.filesDropped(files, x, y);
			settle(2);
		}

		void finishSending()
		{
			for(int i = 0; Access::sending(view()); ++i)
			{
				require(i < 400, "the samples were not stored");
				settle(10);
			}
		}

		std::vector<float> record(const double _seconds)
		{
			std::vector<float> out;
			juce::MidiBuffer midi;
			juce::AudioBuffer<float> audio(2, g_blockSize);
			while(static_cast<double>(out.size()) < _seconds * 48000.0)
			{
				audio.clear();
				static_cast<juce::AudioProcessor&>(m_machine.processor()).processBlock(audio, midi);
				midi.clear();
				out.insert(out.end(), audio.getReadPointer(0), audio.getReadPointer(0) + g_blockSize);
			}
			return out;
		}

		void snapshot(const std::string& _name)
		{
			const auto* folder = std::getenv("GEARMULATOR_SAMPLES_SNAPSHOT_DIR");
			if(!folder || !*folder)
				return;
			constexpr float scale = 2.0f;
			const auto& model = Access::model(view());
			const auto canvas = Access::canvas(view()).GetBox().GetSize(Rml::BoxArea::Content);
			juce::Image image(juce::Image::ARGB, static_cast<int>(model.width() * scale),
				static_cast<int>(model.height() * scale), true);
			{
				juce::Graphics g(image);
				g.addTransform(juce::AffineTransform::scale(static_cast<float>(image.getWidth()) / canvas.x));
				Access::paint(view(), g);
			}
			const auto file = juce::File(folder).getChildFile("samples_" + juce::String(_name) + ".png");
			file.deleteFile();
			juce::FileOutputStream stream(file);
			require(juce::PNGImageFormat().writeImageToStream(image, stream), "could not write a snapshot");
		}

		// Plays a slot's ROM machine on the first track, as a note from the host.
		double tonePurity(const int _slot)
		{
			const auto machine = _slot < 32 ? 128 + _slot : 176 + _slot - 32;
			dynamic_cast<mdJucePlugin::Controller&>(m_machine.processor().getController()).assignMachine(0, machine);
			m_machine.seconds(0.5);
			require(m_machine.readKit().machines[0] == machine, "the ROM machine was not put on the track");
			// Played as it is: pitch, decay, hold, bit reduction, start and end.
			const std::array<int, 6> parameters{64, 127, 127, 0, 0, 127};
			juce::MidiBuffer midi;
			for(size_t i = 0; i < parameters.size(); ++i)
				midi.addEvent(juce::MidiMessage::controllerEvent(1, 16 + static_cast<int>(i), parameters[i]), 0);
			juce::AudioBuffer<float> audio(2, g_blockSize);
			audio.clear();
			static_cast<juce::AudioProcessor&>(m_machine.processor()).processBlock(audio, midi);
			m_machine.seconds(0.3);
			m_machine.note(1, 36);
			m_machine.process(6);
			const auto sound = record(0.15);
			const auto peak = *std::max_element(sound.begin(), sound.end());
			std::cout << "    peak " << peak << '\n';
			require(peak > 0.01f, "the sample is not heard");
			double best = 0;
			for(double f = g_tone * 0.99; f < g_tone * 1.01; f += 0.5)
				best = std::max(best, purity(sound, 48000.0, f));
			return best;
		}

	private:
		Machine m_machine;
		mdJucePlugin::Editor* m_editor = nullptr;
		double m_now = 0;
	};

	bool contains(const std::vector<uint8_t>& _flash, const std::vector<int16_t>& _samples)
	{
		std::vector<uint8_t> bytes;
		for(const auto s : _samples)
		{
			bytes.push_back(static_cast<uint8_t>(static_cast<uint16_t>(s) >> 8));
			bytes.push_back(static_cast<uint8_t>(s & 0xff));
		}
		return std::search(_flash.begin(), _flash.end(), bytes.begin(), bytes.end()) != _flash.end();
	}

	void run(const juce::File& _folder)
	{
		using Tab = mdJucePlugin::SequencerModel::ViewTab;
		Session session;
		session.start();
		auto& editor = session.editor();
		auto& view = session.view();
		juceRmlUi::RmlInterfaces::ScopedAccess access(*editor.getRmlComponent());
		session.context().Update();

		// From the mixer's tab.
		editor.setSamplesViewOpen(true);
		session.settle(2);
		const auto tab = session.point(Access::model(view).viewTab(Tab::Samples)); // the same place in every view
		editor.setMixerViewOpen(true);
		session.settle();
		require(!editor.isSamplesViewOpen(), "the mixer did not take the samples view's place");
		session.click(tab);
		session.settle();
		require(editor.isSamplesViewOpen() && !editor.isMixerViewOpen(), "the Samples tab did not open the view");
		require(Access::hasBank(view), "the machine's samples were not read");
		const auto before = Access::bank(view);
		int filled = 0;
		for(const auto& slot : before.slots)
			filled += slot.words != 0;
		std::cout << "  the machine has " << filled << " samples, " << before.usedWords() * 2 << " bytes, "
			<< before.freeWords * 2 << " free\n";
		require(filled > 0 && filled < 48 && before.freeWords > 0, "the factory samples were not read");
		require(!before.slots[static_cast<size_t>(Access::selected(view))].words, "no empty slot was chosen");
		session.snapshot("empty");
		// The factory samples show their wave and can be heard.
		for(int s = 0; s < filled; ++s)
		{
			session.click(Access::slot(view, s));
			require(Access::stored(view).size() == before.slots[static_cast<size_t>(s)].words, "no audio of slot "
				+ std::to_string(s + 1));
		}
		session.click(Access::slot(view, 27));
		session.snapshot("factory");
		session.click(Access::listen(view));
		const auto factory = session.record(0.2);
		require(*std::max_element(factory.begin(), factory.end()) > 0.05f, "Listen did not play a factory sample");
		session.click(Access::listen(view));
		session.click(Access::slot(view, filled));

		// One file on a slot, then two more, of which the second goes on to the next empty one.
		const auto kick = writeTone(_folder, "kick_909.wav", 48000.0, 2, 24, 0.6);
		const auto snare = writeTone(_folder, "snare.wav", 44100.0, 1, 16, 0.4, 500.0);
		const auto hat = writeTone(_folder, "hat.wav", 22050.0, 1, 16, 0.2, 700.0);
		session.drop({kick}, Access::slot(view, 40));
		require(Access::hasPending(view, 40) && Access::selected(view) == 40, "the file was not taken by the slot under it");
		session.snapshot("one");
		session.click(Access::slot(view, 5));
		session.drop({snare, _folder.getChildFile("notes.txt"), hat}, Access::files(view));
		require(Access::pending(view) == 3 && Access::hasPending(view, 5) && Access::hasPending(view, filled),
			"several files did not go to the chosen slot and the next empty one");
		session.snapshot("three");

		// Hear it first.
		session.click(Access::slot(view, 40));
		const auto silence = session.record(0.1);
		session.click(Access::listen(view));
		const auto heard = session.record(0.1);
		std::cout << "  Listen: before " << *std::max_element(silence.begin(), silence.end()) << ", then "
			<< *std::max_element(heard.begin(), heard.end()) << ", tone " << purity(heard, 48000.0, g_tone) << '\n';
		require(*std::max_element(silence.begin(), silence.end()) < 0.01f && purity(heard, 48000.0, g_tone) > 0.99,
			"Listen did not play the file");
		session.click(Access::listen(view));

		// Another slot, and a name typed over the suggested one.
		Access::moveTo(view, 41);
		require(!Access::hasPending(view, 40) && Access::hasPending(view, 41), "the file did not move to the other slot");
		auto& name = Access::name(view);
		require(name.IsVisible() && name.GetValue() == "KICK", "the suggested name is not shown");
		session.click(name.GetAbsoluteOffset(Rml::BoxArea::Border) + name.GetBox().GetSize(Rml::BoxArea::Border) / 2.0f);
		require(session.context().GetFocusElement() == &name, "the name cannot be typed");
		session.context().ProcessKeyDown(Rml::Input::KI_A, Rml::Input::KM_CTRL);
		session.context().ProcessTextInput("bd#1x");
		session.context().Update();

		mdJucePlugin::SampleFile sent;
		std::string error;
		require(loadSampleFile(kick, sent, error), error);
		session.click(Access::send(view));
		require(Access::sending(view) && !name.IsVisible(), "the samples were not sent");
		session.settle(40);
		session.snapshot("sending");
		session.finishSending();
		std::cout << "  " << Access::status(view) << '\n';
		require(!Access::problem(view) && Access::pending(view) == 0, "sending did not work: " + Access::status(view));
		session.settle();
		session.click(Access::slot(view, 41));
		session.snapshot("done");
		require(Access::stored(view) == sent.samples, "the slot's audio is not what was sent");
		session.click(Access::listen(view));
		const auto again = session.record(0.1);
		require(purity(again, 48000.0, g_tone) > 0.99, "Listen did not play the slot");
		session.click(Access::listen(view));
		const auto after = Access::bank(view);
		std::cout << "  now " << after.usedWords() * 2 << " bytes, " << after.freeWords * 2 << " free\n";
		require(after.slots[41].words == sent.samples.size() && after.slots[41].name == "BD#1"
			&& std::abs(after.slots[41].rate - 44100.0) < 10.0, "the slot does not show the sample");
		require(after.slots[5].words == 17640 && after.slots[5].name == "SNAR" && after.slots[static_cast<size_t>(filled)].words == 4410
			&& std::abs(after.slots[static_cast<size_t>(filled)].rate - 22050.0) < 10.0, "the other slots are wrong");
		for(size_t i = 0; i < 48; ++i)
			require(i == 5 || i == 41 || i == static_cast<size_t>(filled) || after.slots[i].words == before.slots[i].words,
				"another slot changed");
		require(contains(session.machine().withDevice([](md::Device& _d) { return _d.getHardware().copyFlashData(); }),
			sent.samples), "the machine's memory does not hold the samples");
		std::cout << "  stored word for word\n";
		const auto pure = session.tonePurity(41);
		std::cout << "  played by ROM-42, " << pure * 100.0 << " % of it the tone\n";
		require(pure > 0.95, "the machine plays something else");

		// Too much for the memory is not sent.
		const auto large = writeTone(_folder, "large.wav", 44100.0, 1, 16, 25.0);
		session.drop({large}, Access::slot(view, 45));
		require(Access::hasPending(view, 45) && !Access::canSend(view), "more than the memory holds can be sent");
		session.snapshot("full");
		session.click(Access::remove(view));
		require(Access::pending(view) == 0, "the file was not taken away");

		// A project keeps them, names included.
		juce::MemoryBlock project;
		static_cast<juce::AudioProcessor&>(session.machine().processor()).getStateInformation(project);
		session.click(Access::model(view).viewTab(Tab::Panel));
		require(!editor.isSamplesViewOpen(), "the Panel tab did not close the view");

		Machine other(md::MachineModel::Machinedrum);
		other.boot();
		static_cast<juce::AudioProcessor&>(other.processor()).setStateInformation(project.getData(),
			static_cast<int>(project.getSize()));
		md::SampleBank restored;
		for(int i = 0; !(other.processor().readSampleBank(restored) && restored.slots[41].words == sent.samples.size()); ++i)
		{
			require(i < 300, "the project did not bring the samples back");
			other.process(20);
			(void)other.processor().serviceProjectStateRestore();
			(void)other.processor().serviceFactoryInitialization();
		}
		require(restored.slots[41].name == "BD#1" && restored.slots[5].name == "SNAR", "the project lost the names");
		std::cout << "  a project brings them back\nMachinedrum: PASS\n";
	}
}

int main()
{
	juce::ScopedJuceInitialiser_GUI gui;
	const auto folder = juce::File::createTempFile("mdSamplesViewTest");
	try
	{
		require(folder.createDirectory().wasOk(), "could not create a folder");
		testFiles(folder);
		const auto* path = std::getenv("GEARMULATOR_MD_FIRMWARE_BIN");
		if(!path || !*path)
		{
			folder.deleteRecursively();
			std::cout << "mdSamplesViewFirmwareTest: SKIP (GEARMULATOR_MD_FIRMWARE_BIN not set)\n";
			return 77;
		}
		synthLib::RomLoader::addSearchPath(juce::File(path).getParentDirectory().getFullPathName().toStdString());
		run(folder);
		folder.deleteRecursively();
		return 0;
	}
	catch(const std::exception& _e)
	{
		folder.deleteRecursively();
		std::cerr << "mdSamplesViewFirmwareTest: " << _e.what() << '\n';
		return 1;
	}
}
