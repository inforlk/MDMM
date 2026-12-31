#pragma once

#include "jucePluginEditorLib/pluginEditorState.h"

#include "juceUiLib/messageBox.h"

#include "juce_core/juce_core.h"

#include <functional>

namespace mdJucePlugin
{
	class AudioPluginAudioProcessor;

	class PluginEditorState : public jucePluginEditorLib::PluginEditorState
	{
	public:
		explicit PluginEditorState(AudioPluginAudioProcessor& _processor);

	private:
		jucePluginEditorLib::Editor* createEditor(const jucePluginEditorLib::Skin& _skin) override;
		void createMenu(juceRmlUi::Menu& _menu) override;
		void addMachineMenus(juceRmlUi::Menu& _menu);
		void addDiagnosticsMenu(juceRmlUi::Menu& _menu);
		void addSysexMenu(juceRmlUi::Menu& _menu);
		void addStartupMemoryMenu(juceRmlUi::Menu& _menu);
		void addPanelMenu(juceRmlUi::Menu& _menu);
		void addKitMenu(juceRmlUi::Menu& _menu);
		void addPatternMenu(juceRmlUi::Menu& _menu);
		void addMemoryMenu(juceRmlUi::Menu& _menu);	// all the machine holds, saved under a name
		// Saves or deletes a named file; false with a text to show if that failed.
		using NamedAction = std::function<bool(const juce::String& _name, juce::String& _error)>;
		void showError(const juce::String& _error) const;
		void run(const NamedAction& _action, const juce::String& _name) const;
		// Native windows, opened once the Rml menu has closed.
		void chooseName(const juce::String& _title, const juce::File& _folder, const juce::String& _extension,
			const juce::String& _suggestion, NamedAction _save);
		void confirmMemoryLoad(const juce::String& _name);
		void confirmRemoval(const juce::String& _what, const juce::String& _name, NamedAction _delete);

		std::unique_ptr<genericUI::MessageBox::FileDialog> m_nameDialog;
	};
}
