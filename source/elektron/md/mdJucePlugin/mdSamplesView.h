#pragma once

#include "mdBoardButton.h"
#include "mdSampleFile.h"
#include "mdSequencerView.h"

#include "mdLib/mdsamplebank.h"

#include "juceRmlUi/rmlDragTarget.h"

#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace Rml
{
	class ElementFormControlInput;
}

namespace mdJucePlugin
{
	// The Machinedrum's sample memory: its 48 slots, and audio files to put in them. Files wait in the slots chosen for
	// them until they are sent, all in one go. As the pattern board and the mixer, the editor adds it to any skin's
	// document, over the hardware panel and the same size.
	class SamplesView : juceRmlUi::DragTarget
	{
		friend struct SamplesViewTestAccess;

	public:
		struct Transfer
		{
			enum class State { None, Running, Done, Failed };
			State state = State::None;
			float progress = 0;
			int stored = 0;			// samples the machine took, also of a transfer that failed
			std::string error;
		};

		// What the view asks of the plug-in.
		struct Host
		{
			std::function<void(SequencerModel::ViewTab)> openView;
			std::function<bool(md::SampleBank&)> readBank;
			std::function<std::vector<int16_t>(int _slot, uint32_t _words)> readAudio;	// of a slot, empty if not known
			std::function<void(int _slot, uint32_t _words, const std::string& _name)> setName;
			std::function<bool(std::vector<uint8_t>&&, std::string& _error)> send;
			std::function<Transfer()> transfer;	// of what send() started
			std::function<void()> cancel;
			std::function<void(const std::vector<int16_t>&, double _rate)> listen;
			std::function<void()> stopListening;
			std::function<bool()> isListening;
			std::function<void()> chooseFiles;	// hands them to addFiles()
		};

		SamplesView(const SequencerModel& _model, Rml::Element& _body, Host _host, std::function<void()> _open);
		~SamplesView();

		bool isOpen() const { return m_open; }
		void setOpen(bool _open);
		void tick(double _nowMilliseconds);
		void showButton(const bool _show) { m_button.show(_show); }
		// The first goes to the slot, the others to empty ones after it.
		void addFiles(const std::vector<std::string>& _paths, int _slot = -1);

	private:
		using Rect = SequencerModel::Rect;

		enum class Kind { None, Tab, Slot, SlotMenu, Listen, Send, Remove, Files };

		struct Hit
		{
			Kind kind = Kind::None;
			int index = -1;		// the slot or the tab
			bool operator==(const Hit& _h) const { return kind == _h.kind && index == _h.index; }
		};

		struct Pending
		{
			SampleFile file;
			std::string name;
			std::vector<float> peaks;	// for the picture, 0 to 1
			uint32_t words() const { return static_cast<uint32_t>(file.samples.size()); }
		};

		// The sample in the selected slot, read when it is chosen.
		struct Stored
		{
			int slot = -1;
			uint32_t words = 0;
			std::vector<int16_t> samples;
			std::vector<float> peaks;
		};

		struct Sent
		{
			int slot;
			uint32_t words;
			std::string name;
		};

		// Geometry, in dp
		float sideX() const { return m_model.width() - 330.0f; }
		Rect slotRect(int _slot) const;
		Rect memoryBar() const;
		Rect waveRect() const;
		Rect slotBox() const;
		Rect nameBox() const;
		Rect listenButton() const;
		Rect sendButton() const;
		Rect removeButton() const;
		Rect filesBox() const;
		Hit hitTest(float _x, float _y) const;

		const Pending* pending(int _slot) const;
		const md::SampleSlot& slot(const int _slot) const { return m_bank.slots[static_cast<size_t>(_slot)]; }
		bool isSending() const { return m_transferring || !m_storing.empty(); }
		bool canSend() const;
		// The words in use once what waits has been sent.
		uint32_t wordsAfterSending() const;
		uint32_t capacity() const { return m_bank.usedWords() + m_bank.freeWords; }
		int emptySlotFrom(int _slot) const;
		void setStatus(std::string _text, bool _problem = false);

		void select(int _slot);
		void moveTo(int _slot);
		void send();
		void readStored();
		bool canListen() const;
		void finishTransfer(const Transfer& _transfer);
		void showName();		// the name field, for what is selected
		void nameChanged();
		void openSlotMenu();

		void paint(juce::Graphics& _g) const;
		void paintTopBar(juce::Graphics& _g) const;
		void paintSlot(juce::Graphics& _g, int _slot) const;
		void paintSide(juce::Graphics& _g) const;
		void paintWave(juce::Graphics& _g, const std::vector<float>& _peaks, uint32_t _colour) const;
		void repaint();

		bool pointer(const Rml::Event& _event, float& _x, float& _y) const;
		void onMouseDown(Rml::Event& _event);
		void setHover(const Hit& _hit);

		bool canDrop(const Rml::Event& _event, const juceRmlUi::DragSource* _source) override;
		bool canDropFiles(const Rml::Event& _event, const std::vector<std::string>& _files) override;
		void dropFiles(const Rml::Event& _event, const juceRmlUi::FileDragData* _data,
			const std::vector<std::string>& _files) override;

		const SequencerModel& m_model;
		const Host m_host;
		BoardButton m_button;	// on the panel
		Rml::Element* m_view = nullptr;
		juceRmlUi::ElemCanvas* m_canvas = nullptr;
		Rml::ElementFormControlInput* m_name = nullptr;
		bool m_settingName = false;
		bool m_open = false;

		md::SampleBank m_bank;
		bool m_hasBank = false;
		double m_readAt = 0;
		std::map<int, Pending> m_pending;
		int m_selected = -1;
		Stored m_stored;
		Hit m_hover;
		int m_dropSlot = -1;	// under files dragged over the view
		bool m_dropping = false;

		std::vector<Sent> m_sent;		// what the running transfer carries
		std::vector<Sent> m_storing;	// what the machine took and still writes to its memory
		bool m_transferring = false;
		float m_progress = 0;
		double m_storingSince = 0;
		bool m_listening = false;
		std::string m_status;
		bool m_problem = false;
	};
}
