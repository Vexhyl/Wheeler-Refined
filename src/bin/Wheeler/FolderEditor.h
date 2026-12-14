#pragma once

#include <memory>

namespace RE
{
	class InputEvent;
}

class WheelItemFolder;

// Small in-game editor for a folder slot: rename it and pick its icon.
// Opened with the Edit Folder key (default: middle mouse) while hovering a folder.
//
// It draws its own panel with ImGui draw lists and takes its input straight
// from Skyrim's input events (see Input.cpp), because Wheeler's ImGui context
// does not receive mouse/keyboard input from Windows.
namespace FolderEditor
{
	bool IsOpen();
	void Open(std::shared_ptr<WheelItemFolder> a_folder);
	// Closes without saving (e.g. when the wheel closes).
	void Cancel();

	// Called for every input event while the editor is open; the caller consumes it.
	void HandleInputEvent(RE::InputEvent* a_event);

	// Draws the editor; call once per frame inside the ImGui frame.
	void Draw();
}
