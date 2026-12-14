#include "Folders.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <iterator>
#include <string_view>
#include <mutex>
#include <unordered_map>

namespace Folders
{
	namespace
	{
		constexpr const char* kIniPath = "Data\\SKSE\\Plugins\\wheeler\\Folders.ini";

		std::mutex s_lock;
		Settings s_settings{};
		std::unordered_map<std::int32_t, std::string> s_names;
		std::unordered_map<std::int32_t, std::string> s_icons;
		std::filesystem::file_time_type s_lastWrite{};
		bool s_haveLastWrite = false;
		std::atomic<std::uint64_t> s_generation{ 1 };

		void ReadSection(const CSimpleIniA& a_ini, const char* a_section, std::unordered_map<std::int32_t, std::string>& a_out)
		{
			a_out.clear();
			CSimpleIniA::TNamesDepend keys;
			a_ini.GetAllKeys(a_section, keys);
			for (const auto& key : keys) {
				if (!key.pItem) {
					continue;
				}
				try {
					const int id = std::stoi(key.pItem);
					const char* value = a_ini.GetValue(a_section, key.pItem, "");
					if (id > 0 && value && *value) {
						a_out[id] = value;
					}
				} catch (...) {
					logger::warn("[Folders] ignoring non-numeric key '{}' in [{}]", key.pItem, a_section);
				}
			}
		}

		void LoadLocked()
		{
			Settings settings{};
			std::unordered_map<std::int32_t, std::string> names;
			std::unordered_map<std::int32_t, std::string> icons;

			std::error_code ec;
			const bool exists = std::filesystem::exists(kIniPath, ec);
			if (exists) {
				CSimpleIniA ini;
				ini.SetUnicode();
				if (ini.LoadFile(kIniPath) >= 0) {
					settings.SkipSubWheelsWhenCycling = ini.GetBoolValue("Settings", "SkipSubWheelsWhenCycling", settings.SkipSubWheelsWhenCycling);
					settings.ReturnToRootOnClose = ini.GetBoolValue("Settings", "ReturnToRootOnClose", settings.ReturnToRootOnClose);
					settings.ExitKeyGoesBack = ini.GetBoolValue("Settings", "ExitKeyGoesBack", settings.ExitKeyGoesBack);
					settings.HoverToOpenSeconds = static_cast<float>(ini.GetDoubleValue("Settings", "HoverToOpenSeconds", settings.HoverToOpenSeconds));
					if (settings.HoverToOpenSeconds < 0.0f) {
						settings.HoverToOpenSeconds = 0.0f;
					}
					settings.CreateFolderMKB = static_cast<std::uint32_t>(ini.GetLongValue("Keys", "CreateFolderMKB", settings.CreateFolderMKB));
					settings.FolderBackMKB = static_cast<std::uint32_t>(ini.GetLongValue("Keys", "FolderBackMKB", settings.FolderBackMKB));
					settings.CreateFolderGamepad = static_cast<std::uint32_t>(ini.GetLongValue("Keys", "CreateFolderGamepad", settings.CreateFolderGamepad));
					settings.FolderBackGamepad = static_cast<std::uint32_t>(ini.GetLongValue("Keys", "FolderBackGamepad", settings.FolderBackGamepad));
					settings.EditFolderMKB = static_cast<std::uint32_t>(ini.GetLongValue("Keys", "EditFolderMKB", settings.EditFolderMKB));
					settings.EditFolderGamepad = static_cast<std::uint32_t>(ini.GetLongValue("Keys", "EditFolderGamepad", settings.EditFolderGamepad));
					ReadSection(ini, "Names", names);
					ReadSection(ini, "Icons", icons);
				} else {
					logger::warn("[Folders] failed to read {}, using defaults", kIniPath);
				}
				s_lastWrite = std::filesystem::last_write_time(kIniPath, ec);
				s_haveLastWrite = !ec;
			} else {
				s_haveLastWrite = false;
			}

			s_settings = settings;
			s_names = std::move(names);
			s_icons = std::move(icons);
			s_generation.fetch_add(1, std::memory_order_relaxed);
			logger::info(
				"[Folders] loaded (file={}) skipCycling={} rootOnClose={} exitGoesBack={} hoverOpen={:.2f}s keys mkb create={} back={} pad create={} back={} names={} icons={}",
				exists,
				s_settings.SkipSubWheelsWhenCycling,
				s_settings.ReturnToRootOnClose,
				s_settings.ExitKeyGoesBack,
				s_settings.HoverToOpenSeconds,
				s_settings.CreateFolderMKB,
				s_settings.FolderBackMKB,
				s_settings.CreateFolderGamepad,
				s_settings.FolderBackGamepad,
				s_names.size(),
				s_icons.size());
		}
	}

	void Load()
	{
		std::scoped_lock lock(s_lock);
		LoadLocked();
	}

	void ReloadIfChanged()
	{
		std::scoped_lock lock(s_lock);
		std::error_code ec;
		const bool exists = std::filesystem::exists(kIniPath, ec);
		if (!exists) {
			if (s_haveLastWrite) {
				LoadLocked();  // file was removed: fall back to defaults
			}
			return;
		}
		const auto writeTime = std::filesystem::last_write_time(kIniPath, ec);
		if (ec) {
			return;
		}
		if (!s_haveLastWrite || writeTime != s_lastWrite) {
			LoadLocked();
		}
	}

	const Settings& Get()
	{
		return s_settings;
	}

	std::string GetName(std::int32_t a_folderId)
	{
		std::scoped_lock lock(s_lock);
		if (auto it = s_names.find(a_folderId); it != s_names.end()) {
			return it->second;
		}
		return "Folder " + std::to_string(a_folderId);
	}

	std::string GetIconPath(std::int32_t a_folderId)
	{
		std::scoped_lock lock(s_lock);
		if (auto it = s_icons.find(a_folderId); it != s_icons.end()) {
			return it->second;
		}
		return {};
	}

	std::uint64_t GetGeneration()
	{
		return s_generation.load(std::memory_order_relaxed);
	}

	void BumpGeneration()
	{
		s_generation.fetch_add(1, std::memory_order_relaxed);
	}

	namespace
	{
		using IT = Texture::icon_image_type;
		struct BuiltinIcon
		{
			const char* name;
			const char* label;
			IT type;
		};
		constexpr BuiltinIcon kBuiltinIcons[] = {
			{ "icon_default", "Default", IT::icon_default },
			{ "spell_default", "Spell", IT::spell_default },
			{ "destruction", "Destruction", IT::destruction },
			{ "destruction_fire", "Fire", IT::destruction_fire },
			{ "destruction_frost", "Frost", IT::destruction_frost },
			{ "destruction_shock", "Shock", IT::destruction_shock },
			{ "restoration", "Restoration", IT::restoration },
			{ "alteration", "Alteration", IT::alteration },
			{ "conjuration", "Conjuration", IT::conjuration },
			{ "illusion", "Illusion", IT::illusion },
			{ "shout", "Shout", IT::shout },
			{ "power", "Power", IT::power },
			{ "scroll", "Scroll", IT::scroll },
			{ "potion_default", "Potion", IT::potion_default },
			{ "potion_health", "Health", IT::potion_health },
			{ "potion_magicka", "Magicka", IT::potion_magicka },
			{ "potion_stamina", "Stamina", IT::potion_stamina },
			{ "potion_fire_resist", "Fire Resist", IT::potion_fire_resist },
			{ "potion_frost_resist", "Frost Resist", IT::potion_frost_resist },
			{ "potion_shock_resist", "Shock Resist", IT::potion_shock_resist },
			{ "potion_magic_resist", "Magic Resist", IT::potion_magic_resist },
			{ "poison_default", "Poison", IT::poison_default },
			{ "food", "Food", IT::food },
			{ "sword_one_handed", "Sword", IT::sword_one_handed },
			{ "axe_one_handed", "Axe", IT::axe_one_handed },
			{ "mace", "Mace", IT::mace },
			{ "dagger", "Dagger", IT::dagger },
			{ "sword_two_handed", "Greatsword", IT::sword_two_handed },
			{ "axe_two_handed", "Battleaxe", IT::axe_two_handed },
			{ "warhammer_two_handed", "Warhammer", IT::warhammer_two_handed },
			{ "staff", "Staff", IT::staff },
			{ "bow", "Bow", IT::bow },
			{ "crossbow", "Crossbow", IT::crossbow },
			{ "arrow", "Arrow", IT::arrow },
			{ "weapon_enchanted", "Enchanted", IT::weapon_enchanted },
			{ "hand_to_hand", "Unarmed", IT::hand_to_hand },
			{ "shield", "Shield", IT::shield },
			{ "armor_heavy_shield", "Heavy Shield", IT::armor_heavy_shield },
			{ "armor_light_shield", "Light Shield", IT::armor_light_shield },
			{ "armor_heavy_chest", "Heavy Armor", IT::armor_heavy_chest },
			{ "armor_light_chest", "Light Armor", IT::armor_light_chest },
			{ "armor_clothing_chest", "Clothing", IT::armor_clothing_chest },
			{ "armor_heavy_head", "Heavy Helmet", IT::armor_heavy_head },
			{ "armor_light_head", "Light Helmet", IT::armor_light_head },
			{ "armor_clothing_head", "Hat", IT::armor_clothing_head },
			{ "armor_heavy_arm", "Heavy Gauntlets", IT::armor_heavy_arm },
			{ "armor_light_arm", "Light Gloves", IT::armor_light_arm },
			{ "armor_heavy_foot", "Heavy Boots", IT::armor_heavy_foot },
			{ "armor_light_foot", "Light Boots", IT::armor_light_foot },
			{ "armor_necklace", "Necklace", IT::armor_necklace },
			{ "armor_ring", "Ring", IT::armor_ring },
			{ "armor_circlet", "Circlet", IT::armor_circlet },
			{ "mask", "Mask", IT::mask },
			{ "armor_default", "Armor", IT::armor_default },
			{ "torch", "Torch", IT::torch },
			{ "lantern", "Lantern", IT::lantern },
		};

		constexpr const char* kUserIconDir = "Data\\SKSE\\Plugins\\wheeler\\resources\\folder_icons";
		constexpr const char* kCustomIconDir = "Data\\SKSE\\Plugins\\wheeler\\resources\\icons_custom";

		bool IsIconFile(const std::filesystem::path& a_path)
		{
			std::string ext = a_path.extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return ext == ".svg" || ext == ".png" || ext == ".dds";
		}

		void AppendDirectory(std::vector<IconChoice>& a_out, const char* a_dir, std::string_view a_requiredPrefix, std::string_view a_stripPrefix)
		{
			std::error_code ec;
			if (!std::filesystem::is_directory(a_dir, ec)) {
				return;
			}
			std::vector<IconChoice> found;
			for (const auto& entry : std::filesystem::directory_iterator(a_dir, ec)) {
				if (ec) {
					break;
				}
				if (!entry.is_regular_file(ec) || !IsIconFile(entry.path())) {
					continue;
				}
				std::string stem = entry.path().stem().string();
				if (!a_requiredPrefix.empty() && stem.rfind(a_requiredPrefix, 0) != 0) {
					continue;
				}
				std::string label = stem;
				if (!a_stripPrefix.empty() && label.rfind(a_stripPrefix, 0) == 0) {
					label = label.substr(a_stripPrefix.size());
				}
				found.push_back({ std::string(a_dir) + "\\" + entry.path().filename().string(), label });
			}
			std::sort(found.begin(), found.end(), [](const IconChoice& a, const IconChoice& b) { return a.label < b.label; });
			a_out.insert(a_out.end(), found.begin(), found.end());
		}
	}

	std::vector<IconChoice> ListIconChoices()
	{
		std::vector<IconChoice> out;
		out.reserve(std::size(kBuiltinIcons) + 64);
		for (const auto& icon : kBuiltinIcons) {
			out.push_back({ std::string("builtin:") + icon.name, icon.label });
		}
		AppendDirectory(out, kUserIconDir, {}, {});
		AppendDirectory(out, kCustomIconDir, "KWD_", "KWD_DBWR_");
		return out;
	}

	Texture::Image ResolveIcon(const std::string& a_id)
	{
		if (a_id.empty()) {
			return {};
		}
		constexpr std::string_view kBuiltinPrefix = "builtin:";
		if (a_id.rfind(kBuiltinPrefix, 0) == 0) {
			const std::string_view name = std::string_view(a_id).substr(kBuiltinPrefix.size());
			for (const auto& icon : kBuiltinIcons) {
				if (name == icon.name) {
					return Texture::GetIconImage(icon.type);
				}
			}
			return {};
		}
		return Texture::GetImageByPath(a_id);
	}
}
