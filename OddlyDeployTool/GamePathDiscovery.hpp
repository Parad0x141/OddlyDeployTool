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

#include <algorithm>
#include <cwctype>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <vector>

#include "FileChecker.hpp" // The scan, the validation and GameSource
#include "ISOReader.hpp"    // ISOReader, the image half of the two transports


namespace OddlyDeployTool
{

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


	// The folder transport: one candidate in, a GameSource out only
	// when the scan read it and the names answered for one of the two
	// games. Both ways of not being a source end here, and what comes
	// out is never scanned or judged again by anything below. The
	// image transport runs the same three steps with ISOReader on the
	// first line instead of ScanFolder.
	//
	// reason is for the one caller that has to explain itself to a
	// user: the discovery passes none and gets nothing back, a folder
	// the user picked gets the line that tells them why it was not
	// taken. It stays a side channel and never a return value, so
	// nothing downstream can mistake a message for an outcome
	inline void ConfirmCandidate(const std::filesystem::path& folder,
		std::vector<GameSource>& out,
		std::unordered_set<std::wstring>& seen,
		std::wstring* reason = nullptr)
	{
		if (!seen.insert(DedupKey(folder)).second)
			return; // the same folder reached from two sources

		auto files = ScanFolder(folder);

		if (!files)
		{
			if (reason != nullptr)
				*reason = L"This folder could not be read.";

			return; // unreadable, a candidate less and never an error
		}

		const GameKind kind = IdentifyGame(*files);

		if (kind == GameKind::Unknown)
		{
			if (reason != nullptr)
				*reason = L"This folder does not hold a complete copy "
					L"of either game.";

			return; // read fine, simply not a game
		}

		out.push_back({ kind, folder, std::move(*files) });
	}


	// The image transport: the same three steps as ConfirmCandidate,
	// with ISOReader where ScanFolder stands. Names leave the image
	// exactly as it stores them, uppercase and possibly suffixed, so
	// they are folded on the way in before IdentifyGame sees them,
	// which is the one difference between the two transports. An
	// image that will not open, or that holds neither game, ends
	// here: a candidate less, never an error, and never a source
	// made halfway. reason works the same way it does above
	inline void ConfirmImage(const std::filesystem::path& image,
		std::vector<GameSource>& out,
		std::unordered_set<std::wstring>& seen,
		std::wstring* reason = nullptr)
	{
		if (!seen.insert(DedupKey(image)).second)
			return; // the same image reached from two sources

		ISOReader reader(image);

		if (!reader.IsOpen())
		{
			if (reason != nullptr)
				*reason = L"This image could not be read.";

			return; // not an image anyone can read
		}

		auto entries = reader.ListFiles();

		if (!entries)
		{
			if (reason != nullptr)
				*reason = L"This image could not be read.";

			return; // opened, but its directory would not walk
		}

		FoundFiles files;
		files.reserve(entries->size());

		for (const IsoEntry& entry : *entries)
		{
			std::wstring name = entry.name;
			ToLowerInPlace(name);
			files.push_back(std::move(name));
		}

		const GameKind kind = IdentifyGame(files);

		if (kind == GameKind::Unknown)
		{
			if (reason != nullptr)
				*reason = L"This image does not hold a complete copy "
					L"of either game.";

			return; // read fine, simply not a game
		}

		out.push_back({ kind, image, std::move(files) });
	}


	// The games one folder holds: its immediate sub folders first,
	// then the folder itself, which is the shape a folder picked by
	// the user usually has. This is what the folder picker calls
	// when the default roots came up empty, and it is the only
	// other way in.
	//
	// The scan enters the folders below as well now, so the folder
	// asked about and one of its own can both see the same game.
	// A game is one game, so each kind answers once and the sub
	// folders answer first: the report stays on the folder that
	// actually holds the files rather than on the one above it
	inline std::vector<GameSource> DiscoverGamesUnder(
		const std::filesystem::path& folder)
	{
		std::vector<GameSource> found;
		std::unordered_set<std::wstring> seen;

		for (const std::filesystem::path& sub : SubFolders(folder))
			ConfirmCandidate(sub, found, seen);

		ConfirmCandidate(folder, found, seen);

		std::vector<GameSource> kept;

		for (const GameSource& source : found)
		{
			const bool already = std::any_of(kept.begin(), kept.end(),
				[&source](const GameSource& one)
				{
					return one.kind == source.kind;
				});

			if (!already)
				kept.push_back(source);
		}

		return kept;
	}


	// Every game sitting in a default location. Nothing is ever
	// reported that the validation has not confirmed, and nothing
	// outside these paths is even looked at. Every element carries its
	// own file list, so no caller has to read a folder twice
	inline std::vector<GameSource> DiscoverGames()
	{
		std::vector<GameSource> found;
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
