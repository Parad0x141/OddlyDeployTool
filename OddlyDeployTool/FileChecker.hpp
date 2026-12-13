#pragma once

#include <array>
#include <cwctype>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <vector>

#include "RequiredFiles.hpp" // The three lists: Oddysee, Exoddus, release


// Windows app, so everything in this codebase will be wstring or wstring_view
namespace OddlyDeployTool
{

	// What a validation reports as missing: the names of the required
	// files that were not in the scan. An empty vector is a pass
	using MissingFiles = std::vector<std::wstring_view>;


	// Every regular file a scan saw, lowercased. A value and not a
	// state: produced once, carried by whoever asked for it, and
	// dropped when nobody needs it any more. It owns its strings and
	// points at nothing, which is why it travels in a struct instead
	// of living in a member somewhere
	using FoundFiles = std::vector<std::wstring>;


	// Which of the two games a source turned out to hold
	enum class GameKind
	{
		Oddysee,
		Exoddus,

		// A folder that read back fine and holds neither game. The
		// error channel of std::expected stays reserved for a folder
		// that could not be scanned at all, which is a different kind
		// of bad news
		Unknown,
	};



	// A folder or an image that the scan and the validation both
	// passed: one of the two games, with the names it holds. Three
	// origins feed it, the discovery, a folder the user picked and an
	// image the user picked, and all three run the same test.
	//
	// THE RULE: never returned half made. Whoever receives one copies
	// from it without asking again whether it is complete, so nothing
	// downstream ever rescans or revalidates
	struct GameSource
	{
		GameKind kind = GameKind::Unknown;
		std::filesystem::path origin; // the folder, or the image file
		FoundFiles files;
	};


	// Same rules as the GameSource struct.
	struct RuntimeSource
	{
		std::filesystem::path origin;
		FoundFiles files;
	};



	// Never throws: a path that cannot be probed counts as missing.
	// A directory counts too, this answers "is there something here"
	// and not "is there a file here"
	inline bool Exists(const std::filesystem::path& filepath) noexcept
	{
		std::error_code err;
		return std::filesystem::exists(filepath, err);
	}


	// The required lists are lowercase, disk and image file names are
	// not guaranteed to be: a CD image reads back uppercase. Folding
	// on the way in is what makes the comparison case insensitive
	inline void ToLowerInPlace(std::wstring& text)
	{
		for (wchar_t& character : text)
			character = static_cast<wchar_t>(std::towlower(character));
	}


	// The scan, and the only step of the chain that fails with an
	// error. A value out and never a member in: no ordering trap, no
	// "second scan replaces the first" rule to remember, two scans
	// are two values. Only regular files count, and the folders
	// below the one asked about are entered as well: a store keeps
	// its game files wherever it likes and the required lists name
	// files, never the folders they sit in
	inline std::expected<FoundFiles, std::error_code> ScanFolder(
		const std::filesystem::path& directory)
	{
		FoundFiles found;

		std::error_code err;
		std::filesystem::recursive_directory_iterator it(directory,
			std::filesystem::directory_options::skip_permission_denied, err);

		if (err)
			return std::unexpected(err);

		const std::filesystem::recursive_directory_iterator end{};

		while (it != end)
		{
			const bool isRegularFile = it->is_regular_file(err);

			if (err)
				return std::unexpected(err);

			if (isRegularFile)
			{
				std::wstring filename = it->path().filename().wstring();
				ToLowerInPlace(filename);
				found.push_back(std::move(filename));
			}

			it.increment(err);

			if (err)
				return std::unexpected(err);
		}

		return found;
	}


	// The same walk as the scan, with the question the scan cannot
	// answer: where each file sits. The copy needs the path and not
	// just the name, since a name the required lists hold can live
	// one level down. A file found twice keeps the first one, and a
	// folder that cannot be walked comes back empty, which the copy
	// then answers for by failing on the first name
	inline std::unordered_map<std::wstring, std::filesystem::path> LocateFiles(
		const std::filesystem::path& directory)
	{
		std::unordered_map<std::wstring, std::filesystem::path> located;

		std::error_code err;
		std::filesystem::recursive_directory_iterator it(directory,
			std::filesystem::directory_options::skip_permission_denied, err);

		if (err)
			return located;

		const std::filesystem::recursive_directory_iterator end{};

		while (it != end)
		{
			const bool isRegularFile = it->is_regular_file(err);

			if (err)
				return located;

			if (isRegularFile)
			{
				std::wstring filename = it->path().filename().wstring();
				ToLowerInPlace(filename);
				located.emplace(std::move(filename), it->path());
			}

			it.increment(err);

			if (err)
				return located;
		}

		return located;
	}


	// One required name against what the scan saw. Both sides are
	// already lowercase, so a plain walk answers and no string is
	// built on the way
	inline bool Contains(const FoundFiles& found, std::wstring_view name)
	{
		for (const std::wstring& candidate : found)
		{
			if (std::wstring_view(candidate) == name)
				return true;
		}

		return false;
	}


	// The one comparison, shared by the three lists. A folder that
	// reads fine and lacks files is a plain answer and not an error:
	// the missing names come back in the error channel of expected,
	// which is an answer rather than a failure
	template <std::size_t FileCount>
	std::expected<void, MissingFiles> ValidateAgainst(
		const FoundFiles& found,
		const std::array<std::wstring_view, FileCount>& required)
	{
		MissingFiles missingFiles{};

		for (const std::wstring_view file : required)
		{
			if (!Contains(found, file))
				missingFiles.emplace_back(file);
		}

		if (!missingFiles.empty())
			return std::unexpected(std::move(missingFiles));

		// Empty validation result is success
		return {};
	}


	// Expect 125 files
	inline std::expected<void, MissingFiles> ValidateOddyseeFiles(
		const FoundFiles& files)
	{
		return ValidateAgainst(files, kOddyseeFiles);
	}


	// Expect 151 files, including sounds.dat
	inline std::expected<void, MissingFiles> ValidateExoddusFiles(
		const FoundFiles& files)
	{
		return ValidateAgainst(files, kExoddusFiles);
	}


	// Expect 9 files: an empty list is a complete release
	inline std::expected<void, MissingFiles> ValidateReleaseFiles(
		const FoundFiles& files)
	{
		return ValidateAgainst(files, kReleaseFiles);
	}


	// The yes or no, one answer for the whole file list: it holds one
	// of the two games or it holds neither. Unknown is the no, there
	// is no third state and no wrapper around the question, which is
	// what makes it the condition a GameSource is born under
	inline GameKind IdentifyGame(const FoundFiles& files)
	{
		if (ValidateOddyseeFiles(files))
			return GameKind::Oddysee;

		if (ValidateExoddusFiles(files))
			return GameKind::Exoddus;

		return GameKind::Unknown;
	}

} // namespace OddlyDeployTool
