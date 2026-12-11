#pragma once

#include <algorithm>
#include <array>
#include <cwctype>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <vector>

#include "RequiredFiles.hpp" // Game and runtime file definition. Everything needed for a full playthrough.


// Windows app, so everything in this codebase will be wstring or wstring_view
namespace OddlyDeployTool
{

	using MissingFiles = std::vector<std::wstring_view>;

	class FileChecker
	{
	public:


		FileChecker() = default;

		// No copy
		FileChecker(const FileChecker&) = delete;
		FileChecker& operator=(const FileChecker&) = delete;


		// Nothing to destroy for now
		~FileChecker() = default;


		// Never throws: a path that cannot be probed counts as missing.
		// A directory counts too, this answers "is there something
		// here" and not "is there a file here"
		bool Exists(const std::filesystem::path& filepath) const noexcept
		{
			std::error_code err;
			return std::filesystem::exists(filepath, err);
		}


		// The folder is read first, the answer comes second: the read is
		// the only part that can fail, a folder that reads fine and
		// lacks files is a plain answer and not an error
		std::expected<void, std::error_code> GetReleaseFiles(
			const std::filesystem::path& directory)
		{
			return ScanFolder(directory, m_releaseFilesFound);
		}


		// Expect 9 files: an empty list is a complete release
		std::expected<void, MissingFiles> ValidateReleaseFiles() const
		{
			return ValidateAgainst(m_releaseFilesFound, kReleaseFiles);
		}


		// Expect 125 files
		std::expected<void, MissingFiles> ValidateOddyseeFiles() const
		{
			return ValidateAgainst(m_gameFilesFound, kOddyseeFiles);
		}


		// Expect 151 files, including sounds.dat
		std::expected<void, MissingFiles> ValidateExoddusFiles() const
		{
			return ValidateAgainst(m_gameFilesFound, kExoddusFiles);
		}


		std::expected<void, std::error_code> GetGameFiles(
			const std::filesystem::path& directory)
		{
			return ScanFolder(directory, m_gameFilesFound);
		}


	private:


		// The one scan, shared by the game files and by the release:
		// the set is folded on the way in, so the comparison against
		// the lists is case insensitive, like the loader does it, and
		// a second scan replaces the first one, it never unions two
		// folders. Only regular files count, a sub folder is walked
		// over without being entered
		static std::expected<void, std::error_code> ScanFolder(
			const std::filesystem::path& directory,
			std::unordered_set<std::wstring>& found)
		{
			found.clear();

			std::error_code err;
			std::filesystem::directory_iterator it(directory, err);

			if (err)
				return std::unexpected(err);

			const std::filesystem::directory_iterator end{};

			while (it != end)
			{
				const bool isRegularFile = it->is_regular_file(err);

				if (err)
					return std::unexpected(err);

				if (isRegularFile)
				{
					std::wstring filename = it->path().filename().wstring();
					ToLowerInPlace(filename);
					found.insert(std::move(filename));
				}

				it.increment(err);

				if (err)
					return std::unexpected(err);
			}

			return {};
		}


		// The required lists are lowercase, disk and image file names are
		// not guaranteed to be: a CD image reads back uppercase. Folding
		// on the way in is what makes the comparison case insensitive
		static void ToLowerInPlace(std::wstring& text)
		{
			for (wchar_t& character : text)
				character = static_cast<wchar_t>(std::towlower(character));
		}


		// The one comparison, shared by the three lists: the names are
		// checked against a set already folded on the way in, so the
		// answer stays case insensitive like the loader does it
		template <std::size_t FileCount>
		static std::expected<void, MissingFiles> ValidateAgainst(
			const std::unordered_set<std::wstring>& found,
			const std::array<std::wstring_view, FileCount>& required)
		{
			MissingFiles missingFiles{};

			for (const auto& file : required)
			{
				if (!found.contains(std::wstring(file)))
					missingFiles.emplace_back(file);
			}

			if (!missingFiles.empty())
				return std::unexpected(std::move(missingFiles));

			// Empty validation result is success
			return {};
		}


		std::unordered_set<std::wstring> m_gameFilesFound{};
		std::unordered_set<std::wstring> m_releaseFilesFound{};

	};

} // namespace OddlyDeployTool
