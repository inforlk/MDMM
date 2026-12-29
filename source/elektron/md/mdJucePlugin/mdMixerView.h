#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "mdBoardButton.h"
#include "mdSequencerView.h"

namespace mdJucePlugin
{
	// The mixer: a channel strip per track with its level, pan and effect sends, mute and solo. As the pattern board,
	// the editor adds it to any skin's document, over the hardware panel and the same size. It shows the kit the
	// machine plays, read through the pattern board, whose mutes and solos it shares. What it sets goes through the
	// plugin's parameters, so the host's automation follows.
	class MixerView
	{
		friend struct MixerViewTestAccess;

	public:
		using Press = SequencerView::Press;
		using Close = std::function<void()>;
		using Open = std::function<void()>;
		using SetKit = SequencerView::SetKit;
		using SetTempo = SequencerView::SetTempo;
		// The value a double click on a track's parameter sets.
		using Default = std::function<int(int _track, int _param)>;

		MixerView(SequencerView& _board, Rml::Element& _body, Press _press, Close _close, Open _open, SetKit _setKit,
			SetTempo _setTempo, Default _default);
		~MixerView();

		bool isOpen() const { return m_open; }
		void setOpen(bool _open);
		// The panel's button to the mixer: shown while no view covers the panel and the machine can be read.
		void showButton(bool _show) { m_button.show(_show); }

	private:
		using Rect = SequencerModel::Rect;

		enum class Kind { None, Play, Tempo, Panel, Slider, Fader, Mute, Solo };

		struct Hit
		{
			Kind kind = Kind::None;
			int track = -1;
			int slider = -1;
			bool operator==(const Hit& _h) const { return kind == _h.kind && track == _h.track && slider == _h.slider; }
		};

		struct Slider
		{
			int param;
			const char* label;
		};

		const SequencerModel& model() const { return m_board.model(); }
		int param(const Hit& _hit) const;	// the lock parameter number, or the level's
		int value(int _track, int _param) const;	// -1 unknown

		float columnWidth() const { return model().width() / static_cast<float>(model().tracks()); }
		Rect playButton() const;
		Rect tempoBox() const;
		Rect panelButton() const;
		Rect sliderRect(int _track, int _slider) const;
		Rect faderRect(int _track) const;	// the slot the cap moves in
		Rect muteRect(int _track) const;
		Rect soloRect(int _track) const;
		float faderTravel() const;
		Hit hitTest(float _x, float _y) const;

		void paint(juce::Graphics& _g) const;
		void paintTopBar(juce::Graphics& _g) const;
		void paintTrack(juce::Graphics& _g, int _track) const;
		void paintSlider(juce::Graphics& _g, int _track, int _slider, float _alpha) const;
		void paintFader(juce::Graphics& _g, int _track, float _alpha) const;
		void repaint();

		bool pointer(const Rml::Event& _event, float& _x, float& _y) const;
		void onMouseDown(Rml::Event& _event);
		void onDrag(Rml::Event& _event);
		void onMouseUp();
		void onDoubleClick(Rml::Event& _event);
		void onMouseMove(const Rml::Event& _event);

		SequencerView& m_board;
		Press m_press;
		Close m_close;
		SetKit m_setKit;
		SetTempo m_setTempo;
		Default m_default;
		const std::vector<Slider> m_sliders;
		const int m_level;	// the level's parameter number
		BoardButton m_button;	// on the panel
		Rml::Element* m_view = nullptr;
		juceRmlUi::ElemCanvas* m_canvas = nullptr;
		bool m_open = false;

		Hit m_hover;
		Hit m_down;		// what the pointer holds
		md::PanelControl m_transport = md::PanelControl::Play;
		float m_last = 0;	// the pointer along the direction that raises the value
		float m_start = 0;	// the value held at the press, and how far the drag has moved it
		float m_moved = 0;
		int m_sent = 0;
	};
}
