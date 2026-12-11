// OddlyDeployTool.cpp : the entry point of the tool.
//
// Right now it only prints what the discovery finds on this machine,
// which is the quickest way to see the whole chain run: the known
// folders of Windows, the default install paths of the two stores,
// then the scan and the validation as the judge. The real interface
// comes later and will replace this probe.

#include <cstddef>
#include <iostream>
#include <string>

#include "GamePathDiscovery.hpp"

namespace
{
	// Wide text as UTF8, the console reads that back as it stands.
	// Same two pass dance as the UTF8 reader of the discovery
	std::string AsUtf8(const std::wstring& text)
	{
		if (text.empty())
			return {};

		const int needed = WideCharToMultiByte(CP_UTF8, 0, text.data(),
			static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);

		if (needed <= 0)
			return {};

		std::string utf8(static_cast<std::size_t>(needed), '\0');
		WideCharToMultiByte(CP_UTF8, 0, text.data(),
			static_cast<int>(text.size()), utf8.data(), needed, nullptr, nullptr);

		return utf8;
	}
}

int main()
{
	// Folder names carry accents, the console has to be told to read
	// UTF8 before anything is printed
	SetConsoleOutputCP(CP_UTF8);

	const auto games = OddlyDeployTool::DiscoverGames();

	if (games.empty())
	{
		std::cout << "No game found on this machine.\n";
		return 0;
	}

	for (const auto& game : games)
	{
		const char* label =
			game.kind == OddlyDeployTool::GameKind::Oddysee ? "Oddysee  " : "Exoddus ";

		std::cout << label << AsUtf8(game.origin.wstring()) << '\n';
	}

	return 0;
}
