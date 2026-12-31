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
		// The standalone app resumes where it was closed.
		if(!processor.supportsStartupMemory() || processor.isStandalone())
			return;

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
		addSelection("Factory Memory", {});
		for(const auto& name : names)
			addSelection(name, name);
		startup.addSeparator();
		startup.addEntry("Save This Machine's Memory As...", [this, &processor, selected]
		{
			chooseName("Name this memory", processor.getStartupMemoryFolder(), ".state",
				selected.isEmpty() ? juce::String("My Memory") : selected,
				[&processor](const juce::String& _n, juce::String& _e) { return processor.saveStartupMemory(_n, _e); });
		});
		_menu.addSubMenu("New Instances Start With", std::move(startup));
	}

	void PluginEditorState::addMemoryMenu(juceRmlUi::Menu& _menu)
	{
		auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
		if(!processor.supportsStartupMemory())
			return;

		const auto names = processor.getStartupMemories();
		juceRmlUi::Menu memories;
		memories.addEntry("Save All As...", [this, &processor]
		{
			chooseName("Name these kits, patterns and songs", processor.getStartupMemoryFolder(), ".state", "My Songs",
				[&processor](const juce::String& _n, juce::String& _e)
					{ return processor.saveStartupMemory(_n, _e, false); });
		});
		if(!names.isEmpty())
		{
			memories.addSeparator();
			juceRmlUi::Menu remove;
			for(const auto& name : names)
			{
				memories.addEntry(name.toStdString(), [this, name] { confirmMemoryLoad(name); });
				remove.addEntry(name.toStdString(), [this, &processor, name]
				{
					confirmRemoval("saved memory", name, [&processor](const juce::String& _n, juce::String& _e)
						{ return processor.deleteStartupMemory(_n, _e); });
				});
			}
			memories.addSeparator();
			memories.addSubMenu("Delete", std::move(remove));
		}
		_menu.addSubMenu("Kits, Patterns & Songs", std::move(memories));
	}

	void PluginEditorState::addKitMenu(juceRmlUi::Menu& _menu)
	{
		auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
		const auto ready = processor.isKitLibraryReady();
		const auto names = processor.getKits();
		juceRmlUi::Menu kits;
		kits.addEntry("Save This Kit As...", ready, false, [this, &processor]
		{
			const auto current = processor.getCurrentKitName();
			chooseName("Name this kit", processor.getKitFolder(), ".kit",
				current.isEmpty() ? juce::String("My Kit") : current,
				[&processor](const juce::String& _n, juce::String& _e) { return processor.saveKit(_n, _e); });
		});
		kits.addEntry("Undo Last Kit Load", ready && processor.canUndoKitLoad(), false, [this, &processor]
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

	void PluginEditorState::addPatternMenu(juceRmlUi::Menu& _menu)
	{
		auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
		const auto ready = processor.isKitLibraryReady();
		const auto names = processor.getPatterns();
		const auto current = processor.getCurrentPatternName();
		juceRmlUi::Menu patterns;
		patterns.addEntry("Save " + (current.isEmpty() ? std::string("Pattern") : current.toStdString())
			+ " & Its Kit As...", ready, false, [this, &processor]
		{
			const auto kit = processor.getCurrentKitName();
			// Read now: a playing song may be in another pattern when the name is typed.
			const auto record = processor.readPatternAndKit();
			chooseName("Name this pattern", processor.getPatternFolder(), ".pattern",
				kit.isEmpty() ? juce::String("My Pattern") : kit,
				[&processor, record](const juce::String& _n, juce::String& _e)
					{ return processor.savePattern(_n, record, _e); });
		});
		patterns.addEntry("Undo Last Pattern Load", ready && processor.canUndoPatternLoad(), false, [this, &processor]
		{
			run([&processor](const juce::String&, juce::String& _e) { return processor.undoKitLoad(_e); }, {});
		});
		if(!names.isEmpty())
		{
			patterns.addSeparator();
			juceRmlUi::Menu remove;
			for(const auto& name : names)
			{
				patterns.addEntry(name.toStdString(), ready, false, [this, &processor, name]
				{
					run([&processor](const juce::String& _n, juce::String& _e)
						{ return processor.loadPattern(_n, _e); }, name);
				});
				remove.addEntry(name.toStdString(), [this, &processor, name]
				{
					confirmRemoval("pattern", name, [&processor](const juce::String& _n, juce::String& _e)
						{ return processor.deletePattern(_n, _e); });
				});
			}
			patterns.addSeparator();
			patterns.addSubMenu("Delete", std::move(remove));
		}
		_menu.addSubMenu("Pattern & Kit", std::move(patterns));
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
			if(static_cast<AudioPluginAudioProcessor&>(m_processor).getModel() == md::MachineModel::Machinedrum)
				_menu.addEntry("Samples", editor->isSequencerViewAvailable(), editor->isSamplesViewOpen(),
					[editor] { editor->setSamplesViewOpen(!editor->isSamplesViewOpen()); });
			_menu.addEntry("Mixer", editor->isSequencerViewAvailable(), editor->isMixerViewOpen(),
				[editor] { editor->setMixerViewOpen(!editor->isMixerViewOpen()); });
		}
		addKitMenu(_menu);
		addPatternMenu(_menu);
		addMemoryMenu(_menu);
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
			_menu.addEntry("Start With DAW", true, starts, [&processor, starts] { processor.setStartsWithHost(!starts); });
		}
		const auto external = processor.isTempoExternal();
		juceRmlUi::Menu tempo;
		tempo.addEntry("Internal", external.has_value(), external == false,
			[&processor] { processor.setTempoExternal(false); });
		tempo.addEntry(processor.isStandalone() ? "External (MIDI Clock)" : "External (DAW)",
			external.has_value(), external == true,
			[&processor] { processor.setTempoExternal(true); });
		_menu.addSubMenu("Tempo Sync", std::move(tempo));
		if(!processor.isStandalone())
		{
			const auto wanted = processor.wantsTrackOutputs();
			juceRmlUi::Menu tracks;
			tracks.addEntry("Off", true, !wanted, [&processor] { processor.setWantsTrackOutputs(false); });
			tracks.addEntry("One Stereo Output per Track", true, wanted,
				[&processor] { processor.setWantsTrackOutputs(true); });
			tracks.addSeparator();
			tracks.addEntry(wanted == processor.hasTrackOutputs() ? "For Plug-ins Loaded From Now On"
				: "Load the Plug-in Again to Use This Setting", false, false, {});
			_menu.addSubMenu("Track Outputs", std::move(tracks));
		}
		if(processor.getModel() == md::MachineModel::Machinedrum)
		{
			const bool available = processor.isRamRecordingModeAvailable();
			const auto mode = processor.getRamRecordingMode();
			juceRmlUi::Menu ramRecording;
			ramRecording.addEntry("Complete Tails (Recommended)", available,
				mode == md::RamRecordingMode::CompleteTail, [&processor]
				{
					processor.setRamRecordingMode(md::RamRecordingMode::CompleteTail);
				});
			ramRecording.addEntry("Original Finalization", available,
				mode == md::RamRecordingMode::Original, [&processor]
				{
					processor.setRamRecordingMode(md::RamRecordingMode::Original);
				});
			_menu.addSubMenu("RAM Recording", std::move(ramRecording));
		}
		addStartupMemoryMenu(_menu);
	}

	void PluginEditorState::addDiagnosticsMenu(juceRmlUi::Menu& _menu)
	{
		const auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
		juceRmlUi::Menu diagnostics;
		diagnostics.addEntry(processor.performanceDiagnosticsActive()
			? "Stop Performance Capture" : "Start Performance Capture", [this]
			{
				auto& processor = static_cast<AudioPluginAudioProcessor&>(m_processor);
				processor.setPerformanceDiagnosticsEnabled(!processor.performanceDiagnosticsActive());
			});
		diagnostics.addEntry("Open Logs Folder", [folder = processor.performanceDiagnosticsFolder()]
			{
				// Open Finder/Explorer after the Rml menu has closed.
				juce::MessageManager::callAsync([folder]
					{
						if(folder.createDirectory().wasOk()) folder.revealToUser();
					});
			});
		diagnostics.addSeparator();
		diagnostics.addEntry(processor.performanceDiagnosticsStatus(), false, false, {});
		_menu.addSubMenu("Performance Diagnostics", std::move(diagnostics));
	}

	void PluginEditorState::addSysexMenu(juceRmlUi::Menu& _menu)
	{
		auto* const editor = dynamic_cast<Editor*>(getEditor());
		if(!editor)
			return;

		juceRmlUi::Menu sysex;
		const bool active = editor->isUserSysexTransferActive();
		if(editor->canResumeUserSysexTransfer())
			sysex.addEntry("Resume SysEx Transfer - Machine Is Ready", true, false,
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
		_menu.addSubMenu(editor->canResumeUserSysexTransfer() ? "SysEx (Machine Is Ready)"
			: active ? "SysEx (Sending)" : recording ? "SysEx (Recording)" : "SysEx", std::move(sysex));
	}
}
