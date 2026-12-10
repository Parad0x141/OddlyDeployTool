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


		bool FileExist(const std::filesystem::path& filepath)
		{
			return std::filesystem::exists(filepath);
		}

		bool ValidateGamefiles(const std::filesystem::path& sourceDirectory)
		{
			return false;
		}


	private:


		std::unordered_set<std::wstring> m_runtimeFilesFound{};
		std::unordered_set<std::wstring> m_gameFilesFound{};


		

	};




} // namespace OddlyDeployTool