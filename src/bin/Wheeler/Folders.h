#pragma once

#include <cstdint>
#include <string>

// Settings and per-folder presentation for folder slots (sub-wheels).
// Backed by Data\SKSE\Plugins\wheeler\Folders.ini, which is optional:
// every value has a built-in default.
namespace Folders
{
	struct Settings
	{
		// Next/Previous Wheel skip wheels that are opened from a folder slot
		// (outside edit mode), so sub-wheels are only reached through their folder.
		bool SkipSubWheelsWhenCycling = true;
		// When the wheel closes while inside a folder, the next open starts
		// on the wheel the folder chain started from.
		bool ReturnToRootOnClose = true;
		// The close-wheel keys (Esc/Tab/gamepad exit) go back one folder level
		// first, and only close the wheel at the top level.
		bool ExitKeyGoesBack = true;
		// Hovering a folder this long opens it (0 = off, click only).
		float HoverToOpenSeconds = 0.0f;

		// Key bindings (DIK scan codes / Wheeler gamepad key ids, 0 = unbound).
		std::uint32_t CreateFolderMKB = 48;  // B (edit mode only)
		std::uint32_t FolderBackMKB = 14;    // Backspace
		std::uint32_t CreateFolderGamepad = 0;
		std::uint32_t FolderBackGamepad = 0;
	};

	// Reads Folders.ini. Safe to call repeatedly.
	void Load();
	// Re-reads Folders.ini only if the file changed since the last read.
	void ReloadIfChanged();

	const Settings& Get();

	// Display name for a folder id: the [Names] entry, or "Folder <id>".
	std::string GetName(std::int32_t a_folderId);
	// Optional icon path for a folder id from [Icons], empty if none.
	std::string GetIconPath(std::int32_t a_folderId);

	// Increments every time names/icons are (re)loaded.
	std::uint64_t GetGeneration();
}
