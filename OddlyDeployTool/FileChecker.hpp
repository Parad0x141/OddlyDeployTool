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

		bool Deploy(const std::filesystem::path& stagingDirectory)
		{
			return false;
		}


	private:


		std::filesystem::path m_workingDirectory;

		static constexpr std::array<std::wstring_view, 3> kOddyseeFiles =
		{
			L"Sounds.dat"

		};

		static constexpr std::array<std::wstring_view, 3> kExoddusFiles =
		{
			L"WhatEvever.bleh"
		};


	};




} // namespace OddlyDeployTool