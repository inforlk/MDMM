#include "mdPluginEditorState.h"

#include "mdEditor.h"
#include "mdPluginProcessor.h"
#include "mdProductSkinPolicy.h"
#include "mdStandaloneRendererPolicy.h"

#include "mdProductSkins.h"

#include "juce_events/juce_events.h"
#include "jucePluginEditorLib/rendererPreferenceKeys.h"
#include "juceRmlUi/rmlMenu.h"

namespace mdJucePlugin
{
	PluginEditorState::PluginEditorState(AudioPluginAudioProcessor& _processor)
		: jucePluginEditorLib::PluginEditorState(_processor, _processor.getController(),
			productSkins(_processor.getModel()))
	{
		#if JUCE_MAC
		constexpr bool isMacOS = true;
		#else
		constexpr bool isMacOS = false;
		#endif

		auto& config = _processor.getConfig();
		using namespace jucePluginEditorLib;
		if(shouldRemoveLegacyStandaloneSoftwareRenderer(isMacOS,
			juce::JUCEApplicationBase::isStandaloneApp(),
			_processor.getForceSoftwareRendererForSession().has_value(),
			config.getBoolValue(forceSoftwareRendererUserSelectedKey, false),
			config.containsKey(forceSoftwareRendererKey),
			config.getBoolValue(forceSoftwareRendererKey, false)))
		{
			config.removeValue(forceSoftwareRendererKey);
			config.saveIfNeeded();
		}

		const auto configuredSkin = readSkinFromConfig();
		if(configuredSkin.isValid() && isSkinCompatible(_processor.getModel(),
			configuredSkin.displayName, configuredSkin.filename))
		{
			loadSkin(configuredSkin);
			return;
		}

		const auto* const defaultSkin = defaultSkinName(_processor.getModel());

		for(const auto& skin : getIncludedSkins())
		{
			if(skin.displayName == defaultSkin)
			{
				loadSkin(skin);
				return;
			}
		}

		loadDefaultSkin();
	}

	jucePluginEditorLib::Editor* PluginEditorState::createEditor(const jucePluginEditorLib::Skin& _skin)
	{
		return new Editor(m_processor, _skin);
	}

	void PluginEditorState::addStartupMemoryMenu(juceRmlUi::Menu& _menu)
	{
		auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
		if(!processor.supportsStartupMemory())
			return;

		const auto standalone = processor.isStandalone();
		const auto selected = processor.getSelectedStartupMemory();
		const auto names = processor.getStartupMemories();
		juceRmlUi::Menu startup;
		const auto addSelection = [&](const juce::String& _text, const juce::String& _name)
		{
			startup.addEntry(_text.toStdString(), true, _name == selected, [this, &processor, _name]
			{
				run([&processor](const juce::String& _n, juce::String& _e)
					{ return processor.selectStartupMemory(_n, _e); }, _name);
			});
		};
		if(standalone)
		{
			for(const auto& name : names)
				startup.addEntry("Load " + name.toStdString(), [this, name] { confirmMemoryLoad(name); });
		}
		else
		{
			addSelection("Factory memory", {});
			for(const auto& name : names)
				addSelection(name, name);
		}
		if(!standalone || !names.isEmpty())
			startup.addSeparator();
		startup.addEntry("Save this machine's memory as...", [this, &processor, selected]
		{
			chooseName("Name this memory", processor.getStartupMemoryFolder(), ".state",
				selected.isEmpty() ? juce::String("My memory") : selected,
				[&processor](const juce::String& _n, juce::String& _e) { return processor.saveStartupMemory(_n, _e); });
		});
		if(!names.isEmpty())
		{
			juceRmlUi::Menu remove;
			for(const auto& name : names)
			{
				remove.addEntry(name.toStdString(), [this, &processor, name]
				{
					confirmRemoval("saved memory", name, [&processor](const juce::String& _n, juce::String& _e)
						{ return processor.deleteStartupMemory(_n, _e); });
				});
			}
			startup.addSubMenu("Delete", std::move(remove));
		}
		_menu.addSubMenu(standalone ? "Saved memories" : "New instances start with", std::move(startup));
	}

	void PluginEditorState::addKitMenu(juceRmlUi::Menu& _menu)
	{
		auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
		const auto ready = processor.isKitLibraryReady();
		const auto names = processor.getKits();
		juceRmlUi::Menu kits;
		kits.addEntry("Save this kit as...", ready, false, [this, &processor]
		{
			const auto current = processor.getCurrentKitName();
			chooseName("Name this kit", processor.getKitFolder(), ".kit",
				current.isEmpty() ? juce::String("My kit") : current,
				[&processor](const juce::String& _n, juce::String& _e) { return processor.saveKit(_n, _e); });
		});
		kits.addEntry("Undo the last kit load", ready && processor.canUndoKitLoad(), false, [this, &processor]
		{
			run([&processor](const juce::String&, juce::String& _e) { return processor.undoKitLoad(_e); }, {});
		});
		if(!names.isEmpty())
		{
			kits.addSeparator();
			juceRmlUi::Menu remove;
			for(const auto& name : names)
			{
				kits.addEntry(name.toStdString(), ready, false, [this, &processor, name]
				{
					run([&processor](const juce::String& _n, juce::String& _e)
						{ return processor.loadKit(_n, _e); }, name);
				});
				remove.addEntry(name.toStdString(), [this, &processor, name]
				{
					confirmRemoval("kit", name, [&processor](const juce::String& _n, juce::String& _e)
						{ return processor.deleteKit(_n, _e); });
				});
			}
			kits.addSeparator();
			kits.addSubMenu("Delete", std::move(remove));
		}
		_menu.addSubMenu("Kits", std::move(kits));
	}

	void PluginEditorState::showError(const juce::String& _error) const
	{
		genericUI::MessageBox::showOk(genericUI::MessageBox::Icon::Warning,
			m_processor.getProperties().name, _error.toStdString(), getUiRoot());
	}

	void PluginEditorState::run(const NamedAction& _action, const juce::String& _name) const
	{
		juce::String error;
		if(!_action(_name, error) && error.isNotEmpty())
			showError(error);
	}

	void PluginEditorState::chooseName(const juce::String& _title, const juce::File& _folder,
		const juce::String& _extension, const juce::String& _suggestion, NamedAction _save)
	{
		juce::MessageManager::callAsync([=, save = std::move(_save)]
		{
			_folder.createDirectory();
			genericUI::MessageBox::FileDialogDesc desc;
			desc.title = _title.toStdString();
			desc.initialPath = _folder.getChildFile(_suggestion + _extension).getFullPathName().toStdString();
			desc.patterns = "*" + _extension.toStdString();
			desc.flags = juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
				| juce::FileBrowserComponent::warnAboutOverwriting;
			m_nameDialog = genericUI::MessageBox::showFileDialog(desc,
				[=](const std::vector<std::string>& _files)
				{
					if(_files.empty())
						return;
					const juce::File file(juce::String::fromUTF8(_files.front().c_str()));
					if(file.getParentDirectory() != _folder)
					{
						showError("It has to stay in this folder to appear in the menu:\n\n"
							+ _folder.getFullPathName());
						return;
					}
					run(save, file.hasFileExtension(_extension)
						? file.getFileNameWithoutExtension() : file.getFileName());
				});
		});
	}

	void PluginEditorState::confirmRemoval(const juce::String& _what, const juce::String& _name, NamedAction _delete)
	{
		juce::MessageManager::callAsync([=, remove = std::move(_delete)]
		{
			genericUI::MessageBox::showYesNo(genericUI::MessageBox::Icon::Question, m_processor.getProperties().name,
				("Delete the " + _what + " \"" + _name + "\"?").toStdString(),
				[=](const genericUI::MessageBox::Result _result)
				{
					if(_result == genericUI::MessageBox::Result::Yes)
						run(remove, _name);
				});
		});
	}

	void PluginEditorState::confirmMemoryLoad(const juce::String& _name)
	{
		juce::MessageManager::callAsync([this, _name]
		{
			genericUI::MessageBox::showYesNo(genericUI::MessageBox::Icon::Question, m_processor.getProperties().name,
				("Load \"" + _name + "\"?\n\nIt replaces the kits, patterns, songs and settings now in the machine.")
					.toStdString(),
				[this, _name](const genericUI::MessageBox::Result _result)
				{
					if(_result != genericUI::MessageBox::Result::Yes)
						return;
					auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
					run([&processor](const juce::String& _n, juce::String& _e)
						{ return processor.loadStartupMemory(_n, _e); }, _name);
				});
		});
	}

	void PluginEditorState::addPanelMenu(juceRmlUi::Menu& _menu)
	{
		juceRmlUi::Menu panel;
		for(const auto& skin : getIncludedSkins())
		{
			panel.addEntry(isDarkSkin(skin.filename) ? "Dark" : "Light", true, skin == getCurrentSkin(),
				[this, skin]
				{
					juce::MessageManager::callAsync([this, skin] { loadSkin(skin); });
				});
		}
		_menu.addSubMenu("Panel", std::move(panel));
	}

	void PluginEditorState::createMenu(juceRmlUi::Menu& _menu)
	{
		_menu.setItemsPerColumn(20);	// all of it in one column
		if(auto* const editor = dynamic_cast<Editor*>(getEditor()))
		{
			_menu.addEntry("Pattern", editor->isSequencerViewAvailable(), editor->isSequencerViewOpen(),
				[editor] { editor->setSequencerViewOpen(!editor->isSequencerViewOpen()); });
			_menu.addEntry("Mixer", editor->isSequencerViewAvailable(), editor->isMixerViewOpen(),
				[editor] { editor->setMixerViewOpen(!editor->isMixerViewOpen()); });
			if(static_cast<AudioPluginAudioProcessor&>(m_processor).getModel() == md::MachineModel::Machinedrum)
				_menu.addEntry("Samples", editor->isSequencerViewAvailable(), editor->isSamplesViewOpen(),
					[editor] { editor->setSamplesViewOpen(!editor->isSamplesViewOpen()); });
		}
		addKitMenu(_menu);
		_menu.addSeparator();
		addMachineMenus(_menu);
		_menu.addSeparator();
		addPanelMenu(_menu);
		addScaleMenu(_menu);
		_menu.addSeparator();
		addSysexMenu(_menu);
		_menu.addSeparator();
		addSettingsEntry(_menu);
		addDiagnosticsMenu(_menu);
	}

	void PluginEditorState::addMachineMenus(juceRmlUi::Menu& _menu)
	{
		auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
		if(!processor.isStandalone())
		{
			const auto starts = processor.startsWithHost();
			_menu.addEntry("Start with DAW", true, starts, [&processor, starts] { processor.setStartsWithHost(!starts); });
		}
		const auto external = processor.isTempoExternal();
		juceRmlUi::Menu tempo;
		tempo.addEntry("Internal", external.has_value(), external == false,
			[&processor] { processor.setTempoExternal(false); });
		tempo.addEntry(processor.isStandalone() ? "External (MIDI clock)" : "External (DAW)",
			external.has_value(), external == true,
			[&processor] { processor.setTempoExternal(true); });
		_menu.addSubMenu("Tempo sync", std::move(tempo));
		if(!processor.isStandalone())
		{
			const auto wanted = processor.wantsTrackOutputs();
			juceRmlUi::Menu tracks;
			tracks.addEntry("Off", true, !wanted, [&processor] { processor.setWantsTrackOutputs(false); });
			tracks.addEntry("One stereo output per track", true, wanted,
				[&processor] { processor.setWantsTrackOutputs(true); });
			tracks.addSeparator();
			tracks.addEntry(wanted == processor.hasTrackOutputs() ? "For plug-ins loaded from now on"
				: "Load the plug-in again to use this setting", false, false, {});
			_menu.addSubMenu("Track outputs", std::move(tracks));
		}
		if(processor.getModel() == md::MachineModel::Machinedrum)
		{
			const bool available = processor.isRamRecordingModeAvailable();
			const auto mode = processor.getRamRecordingMode();
			juceRmlUi::Menu ramRecording;
			ramRecording.addEntry("Complete tails (recommended)", available,
				mode == md::RamRecordingMode::CompleteTail, [&processor]
				{
					processor.setRamRecordingMode(md::RamRecordingMode::CompleteTail);
				});
			ramRecording.addEntry("Original finalization", available,
				mode == md::RamRecordingMode::Original, [&processor]
				{
					processor.setRamRecordingMode(md::RamRecordingMode::Original);
				});
			_menu.addSubMenu("RAM recording", std::move(ramRecording));
		}
		addStartupMemoryMenu(_menu);
	}

	void PluginEditorState::addDiagnosticsMenu(juceRmlUi::Menu& _menu)
	{
		const auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
		juceRmlUi::Menu diagnostics;
		diagnostics.addEntry(processor.performanceDiagnosticsActive()
			? "Stop performance capture" : "Start performance capture", [this]
			{
				auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
				processor.setPerformanceDiagnosticsEnabled(!processor.performanceDiagnosticsActive());
			});
		diagnostics.addEntry("Open logs folder", [folder = processor.performanceDiagnosticsFolder()]
			{
				// Open Finder/Explorer after the Rml menu has closed.
				juce::MessageManager::callAsync([folder]
					{
						if(folder.createDirectory().wasOk()) folder.revealToUser();
					});
			});
		diagnostics.addSeparator();
		diagnostics.addEntry(processor.performanceDiagnosticsStatus(), false, false, {});
		_menu.addSubMenu("Performance diagnostics", std::move(diagnostics));
	}

	void PluginEditorState::addSysexMenu(juceRmlUi::Menu& _menu)
	{
		auto* const editor = dynamic_cast<Editor*>(getEditor());
		if(!editor)
			return;

		juceRmlUi::Menu sysex;
		const bool active = editor->isUserSysexTransferActive();
		if(editor->canResumeUserSysexTransfer())
			sysex.addEntry("Resume SysEx Transfer - machine is ready", true, false,
				[editor] { editor->resumeUserSysexTransfer(); });
		const bool cancellable = editor->canCancelUserSysexTransfer();
		const bool recording = editor->isSysexRecording();
		sysex.addEntry(editor->getUserSysexMenuText(),
			(!active && !recording) || cancellable, false, [this, editor, cancellable]
			{
				if(cancellable)
				{
					editor->cancelUserSysexTransfer();
					return;
				}
				// Menu actions run before the Rml menu closes. Defer the native picker
				// until that teardown has completed.
				const auto lifetime = editor->getLifetimeToken();
				juce::MessageManager::callAsync([lifetime, editor]
				{
					if(!lifetime.expired())
						editor->chooseUserSysexFile();
				});
			});
		const bool exporting = editor->isSysexDumpExportRunning();
		const auto addExport = [&](const char* _text, const md::SysexDumpScope _scope)
		{
			sysex.addEntry(_text, !active && !recording, false, [editor, _scope]
			{
				const auto lifetime = editor->getLifetimeToken();
				juce::MessageManager::callAsync([lifetime, editor, _scope]
				{
					if(!lifetime.expired())
						editor->chooseSysexDumpExport(_scope);
				});
			});
		};
		addExport("Save Current Kit to SysEx File...", md::SysexDumpScope::CurrentKit);
		addExport("Save Current Pattern to SysEx File...", md::SysexDumpScope::CurrentPattern);
		addExport("Save All Kits, Patterns, Songs and Globals...", md::SysexDumpScope::AllUserData);
		sysex.addEntry(editor->getSysexRecordingMenuText(),
			recording || !active, false, [editor, recording, exporting]
			{
				const auto lifetime = editor->getLifetimeToken();
				juce::MessageManager::callAsync([lifetime, editor, recording, exporting]
				{
					if(lifetime.expired())
						return;
					if(exporting)
						editor->chooseSysexDumpExport(md::SysexDumpScope::AllUserData);
					else if(recording)
						editor->stopSysexRecordingAndSave();
					else
						editor->startSysexRecording();
				});
			});
		_menu.addSubMenu(editor->canResumeUserSysexTransfer() ? "SysEx (machine is ready)"
			: active ? "SysEx (sending)" : recording ? "SysEx (recording)" : "SysEx", std::move(sysex));
	}
}
