#include "FolderEditor.h"

#include "Folders.h"
#include "Wheeler.h"
#include "WheelItems/WheelItemFolder.h"
#include "bin/Rendering/Drawer.h"

#include <Windows.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <mutex>
#include <string>
#include <vector>

namespace FolderEditor
{
	namespace
	{
		constexpr std::size_t kMaxNameCodepoints = 40;
		constexpr int kColumns = 8;
		constexpr int kDefaultIcon = -1;
		constexpr int kKeepIcon = -2;
		constexpr int kVisibleRows = 4;

		// DirectInput scan codes / Skyrim mouse & gamepad button ids.
		constexpr std::uint32_t kKeyEscape = 1;
		constexpr std::uint32_t kKeyBackspace = 14;
		constexpr std::uint32_t kKeyEnter = 28;
		constexpr std::uint32_t kKeyNumpadEnter = 156;
		constexpr std::uint32_t kKeyDelete = 211;
		constexpr std::uint32_t kMouseLeft = 0;
		constexpr std::uint32_t kMouseWheelUp = 8;
		constexpr std::uint32_t kMouseWheelDown = 9;
		constexpr std::uint32_t kPadStart = 0x0010;
		constexpr std::uint32_t kPadA = 0x1000;
		constexpr std::uint32_t kPadB = 0x2000;
		constexpr std::uint32_t kPadDpadUp = 0x0001;
		constexpr std::uint32_t kPadDpadDown = 0x0002;

		// Pending input, written by the input hook and applied in Draw().
		struct PendingInput
		{
			float mouseDx = 0.0f;
			float mouseDy = 0.0f;
			float stickX = 0.0f;
			float stickY = 0.0f;
			int clicks = 0;
			int scroll = 0;
			int backspaces = 0;
			std::string typed;
			bool save = false;
			bool cancel = false;
			bool clearName = false;
		};

		struct State
		{
			bool open = false;
			std::shared_ptr<WheelItemFolder> target;
			std::string name;
			std::vector<Folders::IconChoice> choices;
			// Index into choices; kDefaultIcon = no override (Folders.ini / theme default);
			// kKeepIcon = current override is not in the list, leave it alone.
			int selected = -1;
			std::string originalIcon;
			int scrollRow = 0;
			ImVec2 mouse{ -1.0f, -1.0f };
			PendingInput pending;
		};

		std::mutex s_lock;
		State s_state;
		// Kept across editor sessions: once the game is seen sending CharEvents,
		// the scan-code fallback is no longer used.
		bool s_sawCharEvent = false;
		std::uint32_t s_lastButtonChar = 0;
		double s_lastButtonCharTime = 0.0;

		void AppendUtf8(std::string& a_out, std::uint32_t a_cp)
		{
			if (a_cp < 0x80) {
				a_out.push_back(static_cast<char>(a_cp));
			} else if (a_cp < 0x800) {
				a_out.push_back(static_cast<char>(0xC0 | (a_cp >> 6)));
				a_out.push_back(static_cast<char>(0x80 | (a_cp & 0x3F)));
			} else if (a_cp < 0x10000) {
				a_out.push_back(static_cast<char>(0xE0 | (a_cp >> 12)));
				a_out.push_back(static_cast<char>(0x80 | ((a_cp >> 6) & 0x3F)));
				a_out.push_back(static_cast<char>(0x80 | (a_cp & 0x3F)));
			} else if (a_cp < 0x110000) {
				a_out.push_back(static_cast<char>(0xF0 | (a_cp >> 18)));
				a_out.push_back(static_cast<char>(0x80 | ((a_cp >> 12) & 0x3F)));
				a_out.push_back(static_cast<char>(0x80 | ((a_cp >> 6) & 0x3F)));
				a_out.push_back(static_cast<char>(0x80 | (a_cp & 0x3F)));
			}
		}

		std::size_t CountCodepoints(const std::string& a_text)
		{
			std::size_t count = 0;
			for (unsigned char c : a_text) {
				if ((c & 0xC0) != 0x80) {
					++count;
				}
			}
			return count;
		}

		void PopCodepoint(std::string& a_text)
		{
			while (!a_text.empty()) {
				const unsigned char c = static_cast<unsigned char>(a_text.back());
				a_text.pop_back();
				if ((c & 0xC0) != 0x80) {
					break;
				}
			}
		}

		bool IsTypeable(std::uint32_t a_cp)
		{
			return a_cp >= 0x20 && a_cp != 0x7F && !(a_cp >= 0xD800 && a_cp <= 0xDFFF) && a_cp < 0x110000;
		}

		double Now()
		{
			return static_cast<double>(GetTickCount64()) / 1000.0;
		}

		// Fallback when the game sends no CharEvents: translate the key with the
		// active Windows keyboard layout (handles Shift/AltGr and AZERTY etc.).
		std::uint32_t TranslateScanCode(std::uint32_t a_scanCode)
		{
			HKL layout = GetKeyboardLayout(0);
			const UINT vk = MapVirtualKeyExW(a_scanCode, MAPVK_VSC_TO_VK_EX, layout);
			if (vk == 0) {
				return 0;
			}
			BYTE keyState[256]{};
			for (int i = 0; i < 256; ++i) {
				keyState[i] = (GetAsyncKeyState(i) & 0x8000) ? 0x80 : 0;
			}
			keyState[VK_CAPITAL] = (GetKeyState(VK_CAPITAL) & 0x0001) ? 0x01 : 0;
			wchar_t buffer[4]{};
			// Flag 0x4: do not change the keyboard state (no dead-key side effects).
			const int written = ToUnicodeEx(vk, a_scanCode, keyState, buffer, 4, 0x4, layout);
			if (written == 1 && IsTypeable(buffer[0])) {
				return buffer[0];
			}
			return 0;
		}

		void ApplySave()
		{
			if (!s_state.target) {
				return;
			}
			// A name equal to the Folders.ini/default name is stored as "no override".
			const std::string defaultName = Folders::GetName(s_state.target->GetFolderId());
			s_state.target->SetCustomName(s_state.name == defaultName ? std::string{} : s_state.name);
			if (s_state.selected >= 0 && s_state.selected < static_cast<int>(s_state.choices.size())) {
				s_state.target->SetCustomIcon(s_state.choices[s_state.selected].id);
			} else if (s_state.selected == kDefaultIcon) {
				s_state.target->SetCustomIcon({});
			}
			logger::info("[Folders] edited folder {}: name='{}' icon='{}'",
				s_state.target->GetFolderId(), s_state.target->GetCustomName(), s_state.target->GetCustomIcon());
		}

		void CloseLocked()
		{
			s_state.open = false;
			s_state.target.reset();
			s_state.choices.clear();
			s_state.pending = {};
		}

		bool Contains(const ImVec2& a_min, const ImVec2& a_max, const ImVec2& a_p)
		{
			return a_p.x >= a_min.x && a_p.x <= a_max.x && a_p.y >= a_min.y && a_p.y <= a_max.y;
		}

		ImTextureID ToTextureId(ID3D11ShaderResourceView* a_texture)
		{
			return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(a_texture));
		}

		void DrawIconFitted(ImDrawList* a_list, const Texture::Image& a_image, ImVec2 a_center, float a_box)
		{
			if (!a_image.texture || a_image.width <= 0 || a_image.height <= 0) {
				return;
			}
			const float scale = a_box / static_cast<float>((std::max)(a_image.width, a_image.height));
			const ImVec2 half(a_image.width * scale * 0.5f, a_image.height * scale * 0.5f);
			a_list->AddImage(ToTextureId(a_image.texture),
				ImVec2(a_center.x - half.x, a_center.y - half.y),
				ImVec2(a_center.x + half.x, a_center.y + half.y));
		}

		void DrawCenteredText(ImDrawList* a_list, ImFont* a_font, float a_size, ImVec2 a_center, ImU32 a_color, const char* a_text, float a_maxWidth = 0.0f)
		{
			ImVec2 textSize = a_font->CalcTextSizeA(a_size, FLT_MAX, 0.0f, a_text);
			float size = a_size;
			if (a_maxWidth > 0.0f && textSize.x > a_maxWidth) {
				size = a_size * a_maxWidth / textSize.x;
				textSize = a_font->CalcTextSizeA(size, FLT_MAX, 0.0f, a_text);
			}
			a_list->AddText(a_font, size, ImVec2(a_center.x - textSize.x * 0.5f, a_center.y - textSize.y * 0.5f), a_color, a_text);
		}
	}

	bool IsOpen()
	{
		std::scoped_lock lock(s_lock);
		return s_state.open;
	}

	void Open(std::shared_ptr<WheelItemFolder> a_folder)
	{
		if (!a_folder) {
			return;
		}
		std::vector<Folders::IconChoice> choices = Folders::ListIconChoices();
		const std::string currentName = a_folder->GetDisplayName();
		const std::string currentIcon = a_folder->GetCustomIcon();

		std::scoped_lock lock(s_lock);
		s_state = State{};
		s_state.open = true;
		s_state.target = std::move(a_folder);
		s_state.name = currentName;
		s_state.choices = std::move(choices);
		s_state.originalIcon = currentIcon;
		s_state.selected = currentIcon.empty() ? kDefaultIcon : kKeepIcon;
		for (std::size_t i = 0; i < s_state.choices.size(); ++i) {
			if (s_state.choices[i].id == currentIcon) {
				s_state.selected = static_cast<int>(i);
				s_state.scrollRow = static_cast<int>(i) / kColumns;
				break;
			}
		}
		logger::info("[Folders] editor opened for folder {} ({} icons available)",
			s_state.target->GetFolderId(), s_state.choices.size());
	}

	void Cancel()
	{
		std::scoped_lock lock(s_lock);
		if (s_state.open) {
			CloseLocked();
		}
	}

	void HandleInputEvent(RE::InputEvent* a_event)
	{
		if (!a_event) {
			return;
		}
		std::scoped_lock lock(s_lock);
		if (!s_state.open) {
			return;
		}
		PendingInput& in = s_state.pending;

		switch (a_event->GetEventType()) {
		case RE::INPUT_EVENT_TYPE::kMouseMove:
			{
				auto* move = static_cast<RE::MouseMoveEvent*>(a_event);
				in.mouseDx += static_cast<float>(move->mouseInputX);
				in.mouseDy += static_cast<float>(move->mouseInputY);
				break;
			}
		case RE::INPUT_EVENT_TYPE::kThumbstick:
			{
				auto* stick = static_cast<RE::ThumbstickEvent*>(a_event);
				if (stick->IsRight()) {
					in.stickX = stick->xValue;
					in.stickY = stick->yValue;
				}
				break;
			}
		case RE::INPUT_EVENT_TYPE::kChar:
			{
				auto* charEvent = a_event->AsCharEvent();
				if (!charEvent) {
					break;
				}
				const std::uint32_t cp = charEvent->keyCode;
				if (!IsTypeable(cp)) {
					break;
				}
				if (!s_sawCharEvent) {
					s_sawCharEvent = true;
					// Avoid doubling the first character if the scan-code fallback already typed it.
					if (s_lastButtonChar == cp && Now() - s_lastButtonCharTime < 0.25) {
						break;
					}
				}
				AppendUtf8(in.typed, cp);
				break;
			}
		case RE::INPUT_EVENT_TYPE::kButton:
			{
				auto* button = static_cast<RE::ButtonEvent*>(a_event);
				if (!button->IsDown()) {
					break;
				}
				const std::uint32_t id = button->GetIDCode();
				switch (button->GetDevice()) {
				case RE::INPUT_DEVICE::kMouse:
					if (id == kMouseLeft) {
						++in.clicks;
					} else if (id == kMouseWheelUp) {
						--in.scroll;
					} else if (id == kMouseWheelDown) {
						++in.scroll;
					}
					break;
				case RE::INPUT_DEVICE::kKeyboard:
					if (id == kKeyEscape) {
						in.cancel = true;
					} else if (id == kKeyEnter || id == kKeyNumpadEnter) {
						in.save = true;
					} else if (id == kKeyBackspace) {
						++in.backspaces;
					} else if (id == kKeyDelete) {
						in.clearName = true;
					} else if (!s_sawCharEvent) {
						const std::uint32_t cp = TranslateScanCode(id);
						if (cp) {
							AppendUtf8(in.typed, cp);
							s_lastButtonChar = cp;
							s_lastButtonCharTime = Now();
						}
					}
					break;
				case RE::INPUT_DEVICE::kGamepad:
					if (id == kPadA) {
						++in.clicks;
					} else if (id == kPadB) {
						in.cancel = true;
					} else if (id == kPadStart) {
						in.save = true;
					} else if (id == kPadDpadUp) {
						--in.scroll;
					} else if (id == kPadDpadDown) {
						++in.scroll;
					}
					break;
				default:
					break;
				}
				break;
			}
		default:
			break;
		}
	}

	void Draw()
	{
		std::scoped_lock lock(s_lock);
		if (!s_state.open) {
			return;
		}
		if (!Wheeler::IsWheelerOpen() || !s_state.target) {
			CloseLocked();
			return;
		}

		ImGuiIO& io = ImGui::GetIO();
		const ImVec2 display = io.DisplaySize;
		if (display.x <= 0.0f || display.y <= 0.0f) {
			return;
		}
		const float s = display.y / 1080.0f;
		PendingInput in = std::move(s_state.pending);
		s_state.pending = {};

		// --- Layout ---
		const float panelW = 760.0f * s;
		const float pad = 24.0f * s;
		const float cell = 80.0f * s;
		const float gridW = cell * kColumns;
		const float titleH = 48.0f * s;
		const float nameH = 46.0f * s;
		const float gridH = cell * kVisibleRows;
		const float labelH = 34.0f * s;
		const float buttonH = 46.0f * s;
		const float hintH = 30.0f * s;
		const float panelH = pad + titleH + nameH + pad + gridH + labelH + pad * 0.5f + buttonH + hintH + pad * 0.5f;
		const ImVec2 pMin((display.x - panelW) * 0.5f, (display.y - panelH) * 0.5f);
		const ImVec2 pMax(pMin.x + panelW, pMin.y + panelH);

		float y = pMin.y + pad;
		const ImVec2 titleCenter(pMin.x + panelW * 0.5f, y + titleH * 0.4f);
		y += titleH;
		const ImVec2 nameMin(pMin.x + pad, y);
		const ImVec2 nameMax(pMax.x - pad, y + nameH);
		y += nameH + pad;
		const ImVec2 gridMin(pMin.x + (panelW - gridW) * 0.5f, y);
		const ImVec2 gridMax(gridMin.x + gridW, gridMin.y + gridH);
		y += gridH;
		const ImVec2 labelCenter(pMin.x + panelW * 0.5f, y + labelH * 0.5f);
		y += labelH + pad * 0.5f;
		const float buttonW = 170.0f * s;
		const float buttonGap = 20.0f * s;
		const float buttonsX = pMin.x + (panelW - (buttonW * 3 + buttonGap * 2)) * 0.5f;
		const ImVec2 saveMin(buttonsX, y), saveMax(buttonsX + buttonW, y + buttonH);
		const ImVec2 cancelMin(saveMax.x + buttonGap, y), cancelMax(cancelMin.x + buttonW, y + buttonH);
		const ImVec2 resetMin(cancelMax.x + buttonGap, y), resetMax(resetMin.x + buttonW, y + buttonH);
		y += buttonH;
		const ImVec2 hintCenter(pMin.x + panelW * 0.5f, y + hintH * 0.5f);

		// --- Apply input ---
		if (s_state.mouse.x < 0.0f) {
			s_state.mouse = ImVec2((saveMin.x + saveMax.x) * 0.5f, (saveMin.y + saveMax.y) * 0.5f);
		}
		const float mouseSpeed = 1.0f;
		s_state.mouse.x += in.mouseDx * mouseSpeed;
		s_state.mouse.y += in.mouseDy * mouseSpeed;
		if (std::abs(in.stickX) > 0.15f || std::abs(in.stickY) > 0.15f) {
			const float stickSpeed = 900.0f * s * io.DeltaTime;
			s_state.mouse.x += in.stickX * stickSpeed;
			s_state.mouse.y -= in.stickY * stickSpeed;
		}
		s_state.mouse.x = std::clamp(s_state.mouse.x, 0.0f, display.x - 1.0f);
		s_state.mouse.y = std::clamp(s_state.mouse.y, 0.0f, display.y - 1.0f);

		if (in.clearName) {
			s_state.name.clear();
		}
		for (int i = 0; i < in.backspaces; ++i) {
			PopCodepoint(s_state.name);
		}
		if (!in.typed.empty()) {
			std::string candidate = s_state.name + in.typed;
			while (CountCodepoints(candidate) > kMaxNameCodepoints) {
				PopCodepoint(candidate);
			}
			s_state.name = std::move(candidate);
		}

		const int total = static_cast<int>(s_state.choices.size());
		const int totalRows = (total + kColumns - 1) / kColumns;
		const int maxScroll = (std::max)(0, totalRows - kVisibleRows);
		s_state.scrollRow = std::clamp(s_state.scrollRow + in.scroll, 0, maxScroll);

		// Hover targets.
		int hoveredIcon = -1;
		if (Contains(gridMin, gridMax, s_state.mouse)) {
			const int col = static_cast<int>((s_state.mouse.x - gridMin.x) / cell);
			const int row = static_cast<int>((s_state.mouse.y - gridMin.y) / cell);
			const int index = (s_state.scrollRow + row) * kColumns + col;
			if (col >= 0 && col < kColumns && row >= 0 && row < kVisibleRows && index < total) {
				hoveredIcon = index;
			}
		}
		const bool hoverSave = Contains(saveMin, saveMax, s_state.mouse);
		const bool hoverCancel = Contains(cancelMin, cancelMax, s_state.mouse);
		const bool hoverReset = Contains(resetMin, resetMax, s_state.mouse);

		bool doSave = in.save;
		bool doCancel = in.cancel;
		if (in.clicks > 0) {
			if (hoveredIcon >= 0) {
				s_state.selected = hoveredIcon;
			} else if (hoverSave) {
				doSave = true;
			} else if (hoverCancel) {
				doCancel = true;
			} else if (hoverReset) {
				// Back to the Folders.ini / default name and icon (applied on Save).
				s_state.name = Folders::GetName(s_state.target->GetFolderId());
				s_state.selected = kDefaultIcon;
			}
		}
		if (doCancel) {
			CloseLocked();
			return;
		}
		if (doSave) {
			ApplySave();
			CloseLocked();
			return;
		}

		// --- Draw ---
		ImDrawList* dl = ImGui::GetForegroundDrawList();
		ImFont* font = ImGui::GetFont();
		const float rounding = 10.0f * s;
		const ImU32 colPanel = IM_COL32(18, 18, 20, 238);
		const ImU32 colBorder = IM_COL32(190, 170, 120, 255);
		const ImU32 colText = IM_COL32(235, 230, 215, 255);
		const ImU32 colDim = IM_COL32(160, 155, 145, 255);
		const ImU32 colBox = IM_COL32(40, 40, 44, 255);
		const ImU32 colHover = IM_COL32(80, 75, 60, 255);
		const ImU32 colSelect = IM_COL32(225, 190, 90, 255);

		dl->AddRectFilled(ImVec2(0, 0), display, IM_COL32(0, 0, 0, 110));
		dl->AddRectFilled(pMin, pMax, colPanel, rounding);
		dl->AddRect(pMin, pMax, colBorder, rounding, 0, 2.0f * s);
		DrawCenteredText(dl, font, 30.0f * s, titleCenter, colText, "Edit folder");

		// Name field with caret.
		dl->AddRectFilled(nameMin, nameMax, colBox, 6.0f * s);
		dl->AddRect(nameMin, nameMax, colBorder, 6.0f * s, 0, 1.5f * s);
		const float nameSize = 26.0f * s;
		const std::string nameShown = s_state.name.empty() ? std::string{} : s_state.name;
		const ImVec2 nameTextSize = font->CalcTextSizeA(nameSize, FLT_MAX, 0.0f, nameShown.c_str());
		const ImVec2 namePos(nameMin.x + 12.0f * s, (nameMin.y + nameMax.y - nameTextSize.y) * 0.5f);
		if (nameShown.empty()) {
			dl->AddText(font, nameSize, namePos, colDim, "Type a name...");
		} else {
			dl->AddText(font, nameSize, namePos, colText, nameShown.c_str());
		}
		if (std::fmod(ImGui::GetTime(), 1.0) < 0.55) {
			const float caretX = namePos.x + (nameShown.empty() ? 0.0f : nameTextSize.x) + 2.0f * s;
			dl->AddLine(ImVec2(caretX, nameMin.y + 9.0f * s), ImVec2(caretX, nameMax.y - 9.0f * s), colText, 2.0f * s);
		}

		// Icon grid.
		dl->AddRectFilled(gridMin, gridMax, IM_COL32(28, 28, 31, 255), 6.0f * s);
		for (int row = 0; row < kVisibleRows; ++row) {
			for (int col = 0; col < kColumns; ++col) {
				const int index = (s_state.scrollRow + row) * kColumns + col;
				if (index >= total) {
					break;
				}
				const ImVec2 cMin(gridMin.x + col * cell, gridMin.y + row * cell);
				const ImVec2 cMax(cMin.x + cell, cMin.y + cell);
				const ImVec2 inset(4.0f * s, 4.0f * s);
				if (index == hoveredIcon) {
					dl->AddRectFilled(ImVec2(cMin.x + inset.x, cMin.y + inset.y), ImVec2(cMax.x - inset.x, cMax.y - inset.y), colHover, 6.0f * s);
				}
				if (index == s_state.selected) {
					dl->AddRect(ImVec2(cMin.x + inset.x, cMin.y + inset.y), ImVec2(cMax.x - inset.x, cMax.y - inset.y), colSelect, 6.0f * s, 0, 3.0f * s);
				}
				const Texture::Image image = Folders::ResolveIcon(s_state.choices[index].id);
				DrawIconFitted(dl, image, ImVec2((cMin.x + cMax.x) * 0.5f, (cMin.y + cMax.y) * 0.5f), cell * 0.66f);
			}
		}
		if (maxScroll > 0) {
			const float trackX = gridMax.x + 8.0f * s;
			const float thumbH = gridH * static_cast<float>(kVisibleRows) / static_cast<float>(totalRows);
			const float thumbY = gridMin.y + (gridH - thumbH) * static_cast<float>(s_state.scrollRow) / static_cast<float>(maxScroll);
			dl->AddRectFilled(ImVec2(trackX, gridMin.y), ImVec2(trackX + 6.0f * s, gridMax.y), IM_COL32(50, 50, 55, 255), 3.0f * s);
			dl->AddRectFilled(ImVec2(trackX, thumbY), ImVec2(trackX + 6.0f * s, thumbY + thumbH), colBorder, 3.0f * s);
		}

		// Icon label (hovered, else selected).
		const int labelIndex = hoveredIcon >= 0 ? hoveredIcon : s_state.selected;
		std::string label = "Icon: ";
		if (labelIndex >= 0 && labelIndex < total) {
			label += s_state.choices[labelIndex].label;
		} else if (s_state.selected == kDefaultIcon) {
			label += "default";
		} else {
			label += "unchanged";
		}
		DrawCenteredText(dl, font, 22.0f * s, labelCenter, colDim, label.c_str(), panelW - pad * 2.0f);

		// Buttons.
		auto drawButton = [&](ImVec2 a_min, ImVec2 a_max, bool a_hover, const char* a_text) {
			dl->AddRectFilled(a_min, a_max, a_hover ? colHover : colBox, 6.0f * s);
			dl->AddRect(a_min, a_max, colBorder, 6.0f * s, 0, 1.5f * s);
			DrawCenteredText(dl, font, 24.0f * s, ImVec2((a_min.x + a_max.x) * 0.5f, (a_min.y + a_max.y) * 0.5f), colText, a_text);
		};
		drawButton(saveMin, saveMax, hoverSave, "Save");
		drawButton(cancelMin, cancelMax, hoverCancel, "Cancel");
		drawButton(resetMin, resetMax, hoverReset, "Reset");
		DrawCenteredText(dl, font, 19.0f * s, hintCenter, colDim,
			"Type to rename  |  Enter: save  |  Esc: cancel  |  Del: clear name  |  Mouse wheel: scroll icons",
			panelW - pad * 2.0f);

		// Cursor.
		const ImVec2 m = s_state.mouse;
		const float cs = 18.0f * s;
		dl->AddTriangleFilled(m, ImVec2(m.x, m.y + cs), ImVec2(m.x + cs * 0.7f, m.y + cs * 0.7f), IM_COL32(255, 255, 255, 255));
		dl->AddTriangle(m, ImVec2(m.x, m.y + cs), ImVec2(m.x + cs * 0.7f, m.y + cs * 0.7f), IM_COL32(0, 0, 0, 255), 1.5f * s);
	}
}
