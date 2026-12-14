#include "Folders.h"

#include <atomic>
#include <filesystem>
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
}
