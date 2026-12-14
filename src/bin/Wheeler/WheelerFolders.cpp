// Folder slots (sub-wheels) for Wheeler.
//
// A folder is a slot item (WheelItemFolder) that, when activated, switches the
// open wheel to another wheel instead of using an item. The target wheel is
// tagged with the folder's id (Wheel::GetFolderId), so the link survives wheel
// reordering. A small history stack makes "Back" return to the parent wheel.

#include "Wheeler.h"

#include "FolderEditor.h"
#include "Folders.h"
#include "Wheel.h"
#include "WheelEntry.h"
#include "WheelItems/WheelItemFolder.h"
#include "bin/Utilities/Utils.h"

#include <algorithm>
#include <format>
#include <memory>

namespace
{
	constexpr int kNewSubWheelSlots = 4;
}

int Wheeler::FindWheelIndex_NoLock(const Wheel* a_wheel)
{
	if (!a_wheel) {
		return -1;
	}
	for (std::size_t i = 0; i < _wheels.size(); ++i) {
		if (_wheels[i].get() == a_wheel) {
			return static_cast<int>(i);
		}
	}
	return -1;
}

int Wheeler::FindWheelIndexByFolderId_NoLock(std::int32_t a_folderId)
{
	if (a_folderId <= 0) {
		return -1;
	}
	for (std::size_t i = 0; i < _wheels.size(); ++i) {
		if (_wheels[i] && _wheels[i]->GetFolderId() == a_folderId) {
			return static_cast<int>(i);
		}
	}
	return -1;
}

std::int32_t Wheeler::NextFolderId_NoLock()
{
	std::int32_t maxId = 0;
	for (const auto& wheel : _wheels) {
		if (wheel) {
			maxId = (std::max)(maxId, wheel->GetFolderId());
		}
	}
	return maxId + 1;
}

bool Wheeler::IsSkippedSubWheelIndex_NoLock(int a_index)
{
	if (_editMode || !Folders::Get().SkipSubWheelsWhenCycling) {
		return false;
	}
	if (a_index < 0 || a_index >= static_cast<int>(_wheels.size()) || !_wheels[a_index]) {
		return false;
	}
	return _wheels[a_index]->IsSubWheel();
}

void Wheeler::ResetFolderNavigation(bool a_returnToRoot, const char* a_reason)
{
	if (_folderStack.empty()) {
		return;
	}
	if (a_returnToRoot) {
		const int rootIdx = FindWheelIndex_NoLock(_folderStack.front());
		if (rootIdx >= 0) {
			_activeWheelIdx = rootIdx;
		}
	}
	logger::info("[Folders] navigation reset ({}) depth={} returnToRoot={}", a_reason ? a_reason : "?", _folderStack.size(), a_returnToRoot);
	_folderStack.clear();
}

bool Wheeler::IsHoveredItemFolder()
{
	std::shared_lock<std::shared_mutex> lock(_wheelDataLock);
	if (!HasValidActiveWheel_NoLock()) {
		return false;
	}
	auto item = _wheels[_activeWheelIdx]->GetHoveredSelectedItem();
	return item && dynamic_cast<WheelItemFolder*>(item.get()) != nullptr;
}

bool Wheeler::TryEnterHoveredFolder(const char* a_source)
{
	if (_state != WheelState::KOpened) {
		return false;
	}

	std::int32_t folderId = 0;
	bool missingTarget = false;
	int fromIdx = -1;
	int targetIdx = -1;
	{
		std::unique_lock<std::shared_mutex> lock(_wheelDataLock);
		if (!HasValidActiveWheel_NoLock()) {
			return false;
		}
		Wheel* current = _wheels[_activeWheelIdx].get();
		auto item = current->GetHoveredSelectedItem();
		auto* folder = item ? dynamic_cast<WheelItemFolder*>(item.get()) : nullptr;
		if (!folder) {
			return false;
		}
		folderId = folder->GetFolderId();
		targetIdx = FindWheelIndexByFolderId_NoLock(folderId);
		fromIdx = _activeWheelIdx;
		if (targetIdx < 0) {
			missingTarget = true;
		} else if (targetIdx != _activeWheelIdx) {
			// Guard against cycles (a folder that leads back into the chain).
			auto it = std::find(_folderStack.begin(), _folderStack.end(), _wheels[targetIdx].get());
			if (it != _folderStack.end()) {
				_folderStack.erase(it, _folderStack.end());
			} else {
				_folderStack.push_back(current);
			}
			SwitchToWheelIndexForNavigation(targetIdx);
			_lastHoveredEntry = -1;
			_hoveredEntryTime = 0.0f;
		}
	}

	if (missingTarget) {
		logger::warn("[Folders] folder {} has no target wheel (source={})", folderId, a_source ? a_source : "?");
		Utils::NotificationMessage(std::format("{}: its wheel no longer exists", Folders::GetName(folderId)));
	} else {
		logger::info("[Folders] enter folder {} wheel {} -> {} depth={} source={}",
			folderId, fromIdx, targetIdx, _folderStack.size(), a_source ? a_source : "?");
	}
	return true;
}

void Wheeler::EditHoveredFolder()
{
	if (_state != WheelState::KOpened || FolderEditor::IsOpen()) {
		return;
	}
	std::shared_ptr<WheelItemFolder> folder;
	{
		std::shared_lock<std::shared_mutex> lock(_wheelDataLock);
		if (!HasValidActiveWheel_NoLock()) {
			return;
		}
		folder = std::dynamic_pointer_cast<WheelItemFolder>(_wheels[_activeWheelIdx]->GetHoveredSelectedItem());
	}
	if (folder) {
		FolderEditor::Open(std::move(folder));
	}
}

void Wheeler::FolderBack()
{
	if (_state != WheelState::KOpened) {
		return;
	}
	std::unique_lock<std::shared_mutex> lock(_wheelDataLock);
	while (!_folderStack.empty()) {
		const Wheel* parent = _folderStack.back();
		_folderStack.pop_back();
		const int parentIdx = FindWheelIndex_NoLock(parent);
		if (parentIdx >= 0) {
			SwitchToWheelIndexForNavigation(parentIdx);
			_lastHoveredEntry = -1;
			_hoveredEntryTime = 0.0f;
			logger::info("[Folders] back to wheel {} depth={}", parentIdx, _folderStack.size());
			return;
		}
		// Parent wheel was deleted meanwhile: keep unwinding.
	}
}

bool Wheeler::TryFolderBackOnExit()
{
	if (_state != WheelState::KOpened || !Folders::Get().ExitKeyGoesBack) {
		return false;
	}
	{
		std::shared_lock<std::shared_mutex> lock(_wheelDataLock);
		if (_folderStack.empty()) {
			return false;
		}
	}
	FolderBack();
	return true;
}

void Wheeler::CreateFolderInCurrentWheel()
{
	std::int32_t newId = 0;
	{
		std::unique_lock<std::shared_mutex> lock(_wheelDataLock);
		if (!_editMode || _state == WheelState::KClosed) {
			return;
		}
		if (!EnsureValidActiveWheelForEdit_NoLock(std::nullopt, "CreateFolder")) {
			return;
		}
		Wheel* current = _wheels[_activeWheelIdx].get();
		const int hovered = current->GetHoveredEntryIndex();
		WheelEntry* entry = hovered >= 0 ? current->GetEntry(hovered) : nullptr;
		if (!entry) {
			Utils::NotificationMessage("Wheeler: hover a slot to turn it into a folder");
			return;
		}
		if (!entry->IsEmpty()) {
			Utils::NotificationMessage("Wheeler: folders go in an empty slot");
			return;
		}

		newId = NextFolderId_NoLock();
		auto subWheel = std::make_unique<Wheel>();
		subWheel->SetFolderId(newId);
		for (int i = 0; i < kNewSubWheelSlots; ++i) {
			subWheel->PushEmptyEntry();
		}
		// Appended at the end so existing (managed/transform) wheel indices stay valid.
		_wheels.push_back(std::move(subWheel));
		_lastHoveredEntryByWheel.resize(_wheels.size(), -1);
		entry->PushItem(std::make_shared<WheelItemFolder>(newId));
		logger::info("[Folders] created folder {} in wheel {} slot {} -> new wheel {}",
			newId, _activeWheelIdx, hovered, _wheels.size() - 1);
	}
	Utils::NotificationMessage(std::format("Wheeler: created {} - click it to open and fill it", Folders::GetName(newId)));
}
