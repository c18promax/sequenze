#pragma once

class MainComponent;

// Every technical option in one window, by subject: the main screen stays simple.
enum class SettingsPage { Audio = 0, Click, Pad, Midi, Control, Look, Library, Voice, Cloud }; // (Cloud: only in Sequenze Libera)
void showSettingsWindow (MainComponent& owner, SettingsPage page = SettingsPage::Audio);

// This song: title, key, tempo, versions in other keys, analysis.
void showSongWindow (MainComponent& owner);
