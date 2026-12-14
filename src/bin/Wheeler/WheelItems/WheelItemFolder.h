#pragma once

#include "WheelItem.h"

#include <cstdint>
#include <string>

// A slot item that opens another wheel (a "sub-wheel") instead of equipping
// or using anything. The target wheel is referenced by a stable folder id
// stored on the target Wheel, so it survives wheel reordering.
//
// Navigation itself is owned by Wheeler (see Wheeler::TryEnterHoveredFolder);
// the item's own activation entry points are intentionally inert so that no
// gameplay path (Release-to-Use, close-after-use, API callbacks) treats a
// folder as a used item.
class WheelItemFolder : public WheelItem
{
public:
	WheelItemFolder() = delete;
	explicit WheelItemFolder(std::int32_t a_folderId);

	void DrawSlot(ImVec2 a_center, bool a_hovered, RE::TESObjectREFR::InventoryItemMap& a_imap, DrawArgs a_drawArgs) override;
	void DrawHighlight(ImVec2 a_center, RE::TESObjectREFR::InventoryItemMap& a_imap, DrawArgs a_drawArgs) override;
	bool IsActive(RE::TESObjectREFR::InventoryItemMap& a_inv) override;
	bool IsAvailable(RE::TESObjectREFR::InventoryItemMap& a_inv) override;

	void ActivateItemPrimary() override {}
	void ActivateItemSecondary() override {}
	void ActivateItemSpecial() override {}
	WheelItemActivationResult ActivateItemWithResult(WheelItemActivationKind) override { return WheelItemActivationResult::Rejected; }
	// Routes prepared activations through Wheeler::ExecutePreparedWheelItemActivation,
	// which is where a folder activation is turned into navigation.
	bool MayQueueTransientGameplayAction() const override { return true; }

	void SerializeIntoJsonObj(nlohmann::json& a_json) override;

	bool RequiresRuntimeFormValidation() const override { return false; }
	RE::TESForm* GetI4Form() const override { return nullptr; }
	const char* GetItemTypeName() const override { return ITEM_TYPE_STR; }
	const char* GetItemName() const override;

	std::int32_t GetFolderId() const { return _folderId; }

	// Per-character overrides set from the in-game folder editor. Empty = use
	// Folders.ini ([Names]/[Icons]) or the defaults.
	const std::string& GetCustomName() const { return _customName; }
	const std::string& GetCustomIcon() const { return _customIcon; }
	void SetCustomName(std::string a_name);
	void SetCustomIcon(std::string a_iconId);
	// Name/icon currently shown (after applying overrides and Folders.ini).
	std::string GetDisplayName();
	std::string GetDisplayIconId();

	static inline const char* ITEM_TYPE_STR = "WheelItemFolder";

private:
	void RefreshPresentation();
	void DrawIcon(ImVec2 a_center, bool a_highlight, DrawArgs a_drawArgs);

	std::int32_t _folderId = 0;
	std::string _customName;
	std::string _customIcon;
	mutable std::string _label;
	std::string _iconPath;
	std::uint64_t _presentationGeneration = 0;
};
