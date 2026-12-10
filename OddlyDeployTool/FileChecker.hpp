#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif // !WIN32_LEAN_AND_MEAN

#include <Windows.h>


#include <iostream>
#include <string>
#include <string_view>
#include <filesystem>
#include <array>
#include <expected>
#include <unordered_set>
#include <system_error>

#include "GameFiles.hpp"


// Windows app, so everything in this codebase will be wstring or wstring_view

namespace OddlyDeployTool
{



	class FileChecker
	{
	public:


		FileChecker() = default;

		// No copy
		FileChecker(const FileChecker&) = delete;
		FileChecker& operator=(const FileChecker&) = delete;


		// Nothing to destroy for now
		~FileChecker() = default;


		bool FileExist(const std::filesystem::path& filepath) const
		{
			return std::filesystem::exists(filepath);
		}

		bool ValidateGamefiles() const
		{
			for (const auto& required : kOddyseeFiles)
			{
				if (!m_gameFilesFound.contains(std::wstring(required)))
					return false;
			}

			return true;
		}

		std::expected<void, std::error_code> GetGameFiles(
			const std::filesystem::path& directory,
			std::unordered_set<std::wstring>& gameFilesFound)
		{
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
					gameFilesFound.insert(it->path().filename().wstring());

				it.increment(err);

				if (err)
					return std::unexpected(err);
			}

			return {};
		}


	private:


		std::unordered_set<std::wstring> m_runtimeFilesFound{};
		std::unordered_set<std::wstring> m_gameFilesFound{};

	};




} // namespace OddlyDeployTool