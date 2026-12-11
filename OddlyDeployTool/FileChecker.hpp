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

#include "GameFiles.hpp" // Game file definition. Everything needed for a full playtrough.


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


		// Never throws: a path that cannot be probed counts as missing
		bool FileExist(const std::filesystem::path& filepath) const noexcept
		{
			std::error_code err;
			return std::filesystem::exists(filepath, err);
		}


		// The folder is read first, the answer comes second: the read is
		// the only part that can fail, a folder that reads fine and
		// lacks files is a plain answer and not an error
		std::expected<void, std::error_code> GetRuntimeFiles(
			const std::filesystem::path& directory)
		{
			return ScanFolder(directory, m_runtimeFilesFound);
		}


		// Expect 7 files: an empty list is a complete runtime
		std::expected<void, MissingFiles> ValidateOddlyRuntime() const
		{
			MissingFiles missingFiles{};

			for (const std::wstring_view file : kRuntimeFiles)
			{
				if (!m_runtimeFilesFound.contains(std::wstring(file)))
					missingFiles.emplace_back(file);
			}

			if (!missingFiles.empty())
				return std::unexpected(std::move(missingFiles));

			// Empty validation result is success
			return {};
		}


		// Expect 125 files
		std::expected<void, MissingFiles> ValidateAOGameFiles() const
		{
			return ValidateSet(kOddyseeFiles);
		}


		// Expect 151 files, including sounds.dat
		std::expected<void, MissingFiles> ValidateAEGameFiles() const
		{
			return ValidateSet(kExoddusFiles);
		}


		std::expected<void, std::error_code> GetGameFiles(
			const std::filesystem::path& directory)
		{
			return ScanFolder(directory, m_gameFilesFound);
		}


	private:


		// The one scan, shared by the game files and by the runtime:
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


		template <std::size_t FileCount>
		std::expected<void, MissingFiles> ValidateSet(
			const std::array<std::wstring_view, FileCount>& required) const
		{
			MissingFiles missingFiles{};

			for (const auto& file : required)
			{
				if (!m_gameFilesFound.contains(std::wstring(file)))
					missingFiles.emplace_back(file);
			}

			if (!missingFiles.empty())
				return std::unexpected(std::move(missingFiles));

			// Empty validation result is success
			return {};
		}


		std::unordered_set<std::wstring> m_gameFilesFound{};
		std::unordered_set<std::wstring> m_runtimeFilesFound{};


		// The seven files a static http server must hand out for a game
		// to run: the two pages, the engine, the logo and the iso
		// reader. The release ships two more, the local server scripts,
		// which a remote server never serves
		static constexpr std::array<std::wstring_view, 7> kRuntimeFiles =
		{
			L"index.html",
			L"index2.html",
			L"oddly-logo.webp",
			L"iso.js",
			L"app.js",
			L"relive.js",
			L"relive.wasm"
		};

	};

} // namespace OddlyDeployTool
