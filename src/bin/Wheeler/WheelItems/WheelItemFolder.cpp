#include "WheelItemFolder.h"

#include "bin/Rendering/Drawer.h"
#include "bin/Wheeler/Folders.h"

#include <algorithm>
#include <cmath>

WheelItemFolder::WheelItemFolder(std::int32_t a_folderId) :
	_folderId(a_folderId)
{
	RefreshPresentation();
}

void WheelItemFolder::RefreshPresentation()
{
	const std::uint64_t generation = Folders::GetGeneration();
	if (generation == _presentationGeneration) {
		return;
	}
	_presentationGeneration = generation;
	_label = _customName.empty() ? Folders::GetName(_folderId) : _customName;
	_iconPath = _customIcon.empty() ? Folders::GetIconPath(_folderId) : _customIcon;
	_description = "Opens folder";
}

void WheelItemFolder::SetCustomName(std::string a_name)
{
	_customName = std::move(a_name);
	_presentationGeneration = 0;
}

void WheelItemFolder::SetCustomIcon(std::string a_iconId)
{
	_customIcon = std::move(a_iconId);
	_presentationGeneration = 0;
}

std::string WheelItemFolder::GetDisplayName()
{
	RefreshPresentation();
	return _label;
}

std::string WheelItemFolder::GetDisplayIconId()
{
	RefreshPresentation();
	return _iconPath;
}

const char* WheelItemFolder::GetItemName() const
{
	return _label.c_str();
}

void WheelItemFolder::DrawIcon(ImVec2 a_center, bool a_highlight, DrawArgs a_drawArgs)
{
	Texture::Image custom{};
	if (!_iconPath.empty()) {
		custom = Folders::ResolveIcon(_iconPath);
	}
	if (!custom.texture || custom.width <= 0 || custom.height <= 0) {
		// Falls back to the theme's default icon (icon_default) inside the helpers.
		_texture = Texture::Image();
		if (a_highlight) {
			drawHighlightTexture(a_center, a_drawArgs);
		} else {
			drawSlotTexture(a_center, a_drawArgs);
		}
		return;
	}

	// Fit a custom raster icon into the slot background, like external hotkey icons.
	const float baseScale = a_highlight ?
		Config::Styling::Item::Highlight::Texture::Scale :
		Config::Styling::Item::Slot::Texture::Scale;
	ImVec2 drawSize(custom.width * baseScale, custom.height * baseScale);
	const Texture::Image slotBg = Texture::GetIconImage(Texture::icon_image_type::slot_background);
	const float bgScale = Config::Styling::Item::Slot::BackgroundTexture::Scale;
	ImVec2 fitBox(slotBg.width * bgScale, slotBg.height * bgScale);
	if (a_highlight) {
		fitBox.x *= 1.15f;
		fitBox.y *= 1.15f;
	}
	if (fitBox.x > 0.0f && fitBox.y > 0.0f) {
		const float fitScale = (std::min)(fitBox.x / static_cast<float>(custom.width), fitBox.y / static_cast<float>(custom.height));
		if (std::isfinite(fitScale) && fitScale > 0.0f) {
			const float finalScale = (std::max)(baseScale, fitScale * (a_highlight ? 0.72f : 0.58f));
			drawSize = ImVec2(custom.width * finalScale, custom.height * finalScale);
		}
	}
	if (a_highlight) {
		Drawer::draw_texture(custom.texture, a_center,
			Config::Styling::Item::Highlight::Texture::OffsetX,
			Config::Styling::Item::Highlight::Texture::OffsetY,
			drawSize, C_SKYRIMWHITE, a_drawArgs);
	} else {
		Drawer::draw_texture(custom.texture, a_center,
			Config::Styling::Item::Slot::Texture::OffsetX,
			Config::Styling::Item::Slot::Texture::OffsetY,
			drawSize, C_SKYRIMWHITE, a_drawArgs);
	}
}

void WheelItemFolder::DrawSlot(ImVec2 a_center, bool, RE::TESObjectREFR::InventoryItemMap&, DrawArgs a_drawArgs)
{
	RefreshPresentation();
	DrawIcon(a_center, false, a_drawArgs);
	drawSlotText(a_center, _label.c_str(), a_drawArgs);
}

void WheelItemFolder::DrawHighlight(ImVec2 a_center, RE::TESObjectREFR::InventoryItemMap&, DrawArgs a_drawArgs)
{
	RefreshPresentation();
	const float textShiftY = calculateHighlightTextShiftY(_description.c_str());
	DrawIcon(a_center, true, a_drawArgs);
	drawHighlightText(a_center, _label.c_str(), a_drawArgs, textShiftY);
	drawHighlightDescription(a_center, _description.c_str(), a_drawArgs, textShiftY);
}

bool WheelItemFolder::IsActive(RE::TESObjectREFR::InventoryItemMap&)
{
	return false;
}

bool WheelItemFolder::IsAvailable(RE::TESObjectREFR::InventoryItemMap&)
{
	return true;
}

void WheelItemFolder::SerializeIntoJsonObj(nlohmann::json& a_json)
{
	a_json["type"] = ITEM_TYPE_STR;
	a_json["formID"] = 0;
	a_json["folderId"] = _folderId;
	if (!_customName.empty()) {
		a_json["name"] = _customName;
	}
	if (!_customIcon.empty()) {
		a_json["icon"] = _customIcon;
	}
}
