#pragma once

// No black magic here. The discovery reads the default install
// locations of the stores and nothing else. No registry, no store
// specific file format, nothing that a store update could quietly
// break: a game that lives elsewhere is found with the folder
// picker, and that is the whole design.
//
// The Win32 include still comes in, for the known folders, so the two
// macros that keep its min and max from shadowing the std:: ones have
// to be in place before it, in every translation unit.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <knownfolders.h> // FOLDERID_ProgramFilesX86, FOLDERID_Windows
#include <objbase.h>      // CoTaskMemFree, the pair of SHGetKnownFolderPath
#include <shlobj.h>       // SHGetKnownFolderPath

#include <cwctype>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <vector>

#include "FileChecker.hpp" // The judge: a folder is a game only when it says so


namespace OddlyDeployTool
{

	// Which of the two games a folder turned out to hold
	enum class GameKind
	{
		Oddysee,
		Exoddus,

		// A folder that read back fine and holds neither game. The error
		// channel of std::expected stays reserved for a folder that could
		// not be scanned at all, which is a different kind of bad news
		Unknown,
	};


	// A folder FileChecker confirmed. Nothing else ever reaches the rest
	// of the tool, a folder that merely exists is not a discovery
	struct DiscoveredGame
	{
		GameKind kind = GameKind::Unknown;
		std::filesystem::path folder;
	};


	// A known folder of the system, whatever the language or the drive:
	// a hard coded C:\Program Files (x86) dies on a German Windows and
	// on a machine whose system drive is not C:
	inline std::expected<std::filesystem::path, std::error_code> KnownFolder(
		REFKNOWNFOLDERID id)
	{
		PWSTR raw = nullptr;
		const HRESULT result = SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw);

		if (FAILED(result))
			return std::unexpected(std::error_code(static_cast<int>(result),
				std::system_category()));

		const std::filesystem::path folder(raw);
		CoTaskMemFree(raw); // Windows allocated it, Windows frees it

		return folder;
	}


	// Where GOG puts its games by default, and nowhere else. Every
	// root below is a documented default of a GOG installer, with its
	// source written next to it. The roots are walked and FileChecker
	// tells which folder of them is ours
	inline std::vector<std::filesystem::path> DefaultGogRoots()
	{
		std::vector<std::filesystem::path> roots;

		// <system drive>\GOG Games, the default of the offline backup
		// installers, stated by GOG support in the 2019 installer
		// thread and confirmed by installs found on disk. The drive
		// comes from Windows, so no C: is written anywhere in this
		// file
		if (const auto windows = KnownFolder(FOLDERID_Windows))
			roots.push_back(windows->root_path() / L"GOG Games");

		if (const auto programFilesX86 = KnownFolder(FOLDERID_ProgramFilesX86))
		{
			// Program Files (x86)\GOG Galaxy\Games, the GOG Galaxy
			// default, given by GOG moderators in the 2019 installer
			// thread and in the 2021 library thread, and listed as
			// such by TechSpot in 2021
			roots.push_back(*programFilesX86 / L"GOG Galaxy" / L"Games");

			// Program Files (x86)\GOG Games, where the offline
			// installers put things before the drive root became
			// the default, still named in the same 2019 thread
			roots.push_back(*programFilesX86 / L"GOG Games");
		}

		// Program Files\GOG Galaxy\Games, the same Galaxy default
		// reported on 64 bit Windows by users in the 2026 library
		// thread. The known folder is asked for by its 64 bit id, so
		// the answer does not depend on the bitness of this process
		if (const auto programFilesX64 = KnownFolder(FOLDERID_ProgramFilesX64))
			roots.push_back(*programFilesX64 / L"GOG Galaxy" / L"Games");

		return roots;
	}


	// The two folders Steam really names for these games, taken from
	// the installdir Steam publishes for apps 15700 and 15710 and
	// checked against installs found on disk: no colon, no apostrophe,
	// where GOG keeps the apostrophe. The library itself holds every
	// game of the machine and is never walked, these folders are
	// validated directly instead
	inline std::vector<std::filesystem::path> DefaultSteamGames()
	{
		// The published installdir of the two apps, in the order the
		// store lists them
		const std::wstring_view gameFolders[] = {
			L"Oddworld Abes Oddysee",
			L"Oddworld Abes Exoddus",
		};

		// Both program files roots: the Steam installer writes to
		// Program Files (x86) on 64 bit Windows and to Program Files
		// on 32 bit Windows, which PCGamingWiki and the installer
		// itself both document
		const KNOWNFOLDERID libraries[] = {
			FOLDERID_ProgramFilesX86,
			FOLDERID_ProgramFilesX64,
		};

		std::vector<std::filesystem::path> folders;

		for (const KNOWNFOLDERID& id : libraries)
		{
			const auto programFiles = KnownFolder(id);

			if (!programFiles)
				continue; // a machine without that root, no candidate

			const std::filesystem::path library =
				*programFiles / L"Steam" / L"steamapps" / L"common";

			for (const std::wstring_view game : gameFolders)
				folders.push_back(library / std::filesystem::path(game));
		}

		return folders;
	}


	// The immediate sub folders of a root, errors ignored: a root that
	// cannot be read simply yields nothing, and a missing one does too
	inline std::vector<std::filesystem::path> SubFolders(
		const std::filesystem::path& root)
	{
		std::vector<std::filesystem::path> folders;
		std::error_code err;

		const std::filesystem::directory_iterator end{};

		for (std::filesystem::directory_iterator it(root, err); it != end;
			it.increment(err))
		{
			if (err)
				break;

			const bool isDirectory = it->is_directory(err);

			if (err)
				break;

			if (isDirectory)
				folders.push_back(it->path());
		}

		return folders;
	}


	// The same folder can be reached from two roots: fold it to a
	// canonical, lower case string so the set of seen folders sees a
	// single entry
	inline std::wstring DedupKey(const std::filesystem::path& folder)
	{
		std::error_code err;
		const std::filesystem::path canonical =
			std::filesystem::weakly_canonical(folder, err);

		// A folder that cannot be canonicalised still has to be deduped,
		// the path as it stands is the best identity available
		const std::filesystem::path& usable = err ? folder : canonical;

		std::wstring key = usable.wstring();

		for (wchar_t& character : key)
			character = static_cast<wchar_t>(std::towlower(character));

		return key;
	}


	// The judge for one folder: a folder is a game only when
	// FileChecker says so, and this is the single way a folder becomes a
	// discovery anywhere in the tool, whether it came from the default
	// roots or from the user's own hands
	inline std::expected<GameKind, std::error_code> IdentifyGameFolder(
		const std::filesystem::path& folder)
	{
		FileChecker checker;

		if (auto scanned = checker.GetGameFiles(folder); !scanned)
			return std::unexpected(scanned.error());

		if (checker.ValidateOddyseeFiles())
			return GameKind::Oddysee;

		if (checker.ValidateExoddusFiles())
			return GameKind::Exoddus;

		return GameKind::Unknown;
	}


	// One candidate folder through the judge, appended to the list only
	// when FileChecker confirms a game and only once per real folder
	inline void ConfirmCandidate(const std::filesystem::path& folder,
		std::vector<DiscoveredGame>& out,
		std::unordered_set<std::wstring>& seen)
	{
		if (!seen.insert(DedupKey(folder)).second)
			return; // the same folder reached from two sources

		const auto kind = IdentifyGameFolder(folder);

		if (!kind || *kind == GameKind::Unknown)
			return; // a candidate less, never an error

		out.push_back({ *kind, folder });
	}


	// The games one folder holds: the folder itself, then each of its
	// immediate sub folders, which is the shape a folder picked by the
	// user usually has. This is what the folder picker calls when the
	// default roots came up empty, and it is the only other way in
	inline std::vector<DiscoveredGame> DiscoverGamesUnder(
		const std::filesystem::path& folder)
	{
		std::vector<DiscoveredGame> found;
		std::unordered_set<std::wstring> seen;

		ConfirmCandidate(folder, found, seen);

		for (const std::filesystem::path& sub : SubFolders(folder))
			ConfirmCandidate(sub, found, seen);

		return found;
	}


	// Every game sitting in a default location. Nothing is ever
	// reported that FileChecker has not confirmed, and nothing outside
	// these paths is even looked at
	inline std::vector<DiscoveredGame> DiscoverGames()
	{
		std::vector<DiscoveredGame> found;
		std::unordered_set<std::wstring> seen;

		for (const std::filesystem::path& root : DefaultGogRoots())
		{
			for (const std::filesystem::path& folder : SubFolders(root))
				ConfirmCandidate(folder, found, seen);
		}

		for (const std::filesystem::path& folder : DefaultSteamGames())
			ConfirmCandidate(folder, found, seen);

		return found;
	}

} // namespace OddlyDeployTool
