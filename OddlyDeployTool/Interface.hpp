// Interface.hpp : what the window remembers between frames, and
// the decisions taken from it.
//
// Everything here is plain data and free functions: no window, no
// ImGui, no disk. That is what lets the tests build a state and
// read the same code the buttons run, instead of a copy of it.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h> // WideCharToMultiByte, the encoding boundary

#include <array>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "FileChecker.hpp" // GameSource, MissingFiles, the validations

namespace OddlyDeployTool
{

	// The names are listed inline only while the list stays short
	// enough to read. Past this the line stops being a list and the
	// count takes its place, because a wall of names tells nobody
	// which one to go and find
	inline constexpr std::size_t kInlineMissingLimit = 5;


	// One row of the games section: what the discovery found on
	// this machine, and what the user picked. The report is what
	// the last pick had to say, kept because the reason a folder
	// was refused is the only part of it the user can act on
	struct GameRow
	{
		GameKind kind = GameKind::Unknown;
		GameSource discovered;
		GameSource chosen;

		std::wstring report;
		bool reportIsError = false;
	};


	// Everything the window keeps. Plain values so a test can build
	// one without a window existing, and so the state can be reset
	// without tearing the interface down
	struct WindowState
	{
		// The folder holding the nine release files, whether the
		// scan and the validation both passed, and what the last
		// pick had to say when it did not
		std::filesystem::path releaseFolder;
		std::wstring releaseReport;
		bool releaseReady = false;

		// The two games, in the order they are drawn
		std::array<GameRow, 2> games;

		// Where the deployment goes
		std::filesystem::path destination;

		// Set when the first pass came back refused, which is what
		// puts the question on screen. The button consumes it in the
		// same frame it appears in, so a dismissed question stays
		// dismissed
		bool confirmOverwrite = false;

		// The line at the bottom, and whether it is bad news
		std::wstring status;
		bool statusIsError = false;
	};


	// The state the window starts in: two rows, one per game, in
	// the order the page lists them, and nothing chosen yet
	inline WindowState MakeState()
	{
		WindowState state;
		state.games[0].kind = GameKind::Oddysee;
		state.games[1].kind = GameKind::Exoddus;
		return state;
	}


	// The name the stores and the page use for each game
	inline std::wstring_view GameLabel(GameKind kind)
	{
		switch (kind)
		{
		case GameKind::Oddysee: return L"Abe's Oddysee";
		case GameKind::Exoddus: return L"Abe's Exoddus";
		default:                return L"Unknown game";
		}
	}


	// The source this row deploys: the pick if there is one, the
	// discovery if there is no pick, and nothing if there is
	// neither. The pick wins even when the discovery is valid,
	// because the user asked for a specific folder and a guess
	// about the machine is not a reason to overrule them. A null
	// answer means the row has nothing to offer, which is a normal
	// state and not an error
	inline const GameSource* Effective(const GameRow& row)
	{
		if (row.chosen.kind != GameKind::Unknown)
			return &row.chosen;

		if (row.discovered.kind != GameKind::Unknown)
			return &row.discovered;

		return nullptr;
	}


	// What Deploy is handed: one entry per row that has a source,
	// in the order the rows are drawn. A row with neither is simply
	// absent from the list, which is what lets a single game deploy
	// one folder instead of failing on the other
	inline std::vector<GameSource> ChosenGames(std::span<const GameRow> rows)
	{
		std::vector<GameSource> games;

		for (const GameRow& row : rows)
		{
			if (const GameSource* source = Effective(row))
				games.push_back(*source);
		}

		return games;
	}


	// What the missing files line says: the names while they are
	// few enough to read, the count when they are not. An empty
	// list is a pass and says nothing at all
	inline std::wstring DescribeMissing(const MissingFiles& missing)
	{
		if (missing.empty())
			return {};

		if (missing.size() > kInlineMissingLimit)
			return std::to_wstring(missing.size()) + L" files missing";

		std::wstring text;

		for (const std::wstring_view name : missing)
		{
			if (!text.empty())
				text += L", ";

			text += name;
		}

		return text;
	}


	// ImGui reads UTF8 and this codebase writes wide, so every
	// string crosses here and nothing else in the tool knows the
	// encoding exists. A string that cannot be converted comes back
	// empty rather than half converted
	inline std::string ToUtf8(std::wstring_view text)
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

} // namespace OddlyDeployTool
