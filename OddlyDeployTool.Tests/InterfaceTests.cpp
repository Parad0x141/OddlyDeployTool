// Tests for Interface: who wins between a pick and the discovery,
// what the missing files line says, and the one place where wide
// text becomes UTF8 for ImGui. No window and no disk here, which
// is the point of the struct being plain data.
#include "Interface.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
	using namespace OddlyDeployTool;

	// A source as the builders would have left it. Tests build these
	// by hand, since the point of this file is the state and not the
	// rules that birth a source
	GameSource Source(GameKind kind, const wchar_t* origin)
	{
		GameSource source;
		source.kind = kind;
		source.origin = origin;
		return source;
	}


	TEST(Interface, ThePickWinsOverTheDiscovery)
	{
		GameRow row;
		row.kind = GameKind::Oddysee;
		row.discovered = Source(GameKind::Oddysee, L"c:\\discovered");
		row.chosen = Source(GameKind::Oddysee, L"c:\\picked");

		const GameSource* source = Effective(row);

		ASSERT_NE(source, nullptr);
		EXPECT_EQ(source->origin, L"c:\\picked");
	}


	TEST(Interface, TheDiscoveryIsUsedWhenNothingIsPicked)
	{
		GameRow row;
		row.kind = GameKind::Oddysee;
		row.discovered = Source(GameKind::Oddysee, L"c:\\discovered");

		const GameSource* source = Effective(row);

		ASSERT_NE(source, nullptr);
		EXPECT_EQ(source->origin, L"c:\\discovered");
	}


	TEST(Interface, ARowWithNeitherOffersNothing)
	{
		GameRow row;
		row.kind = GameKind::Exoddus;

		EXPECT_EQ(Effective(row), nullptr);
	}


	TEST(Interface, ChosenGamesSkipsTheRowsWithoutASource)
	{
		WindowState state = MakeState();
		state.games[0].discovered = Source(GameKind::Oddysee, L"c:\\oddysee");

		const std::vector<GameSource> games = ChosenGames(state.games);

		ASSERT_EQ(games.size(), 1u);
		EXPECT_EQ(games[0].kind, GameKind::Oddysee);
		EXPECT_EQ(games[0].origin, L"c:\\oddysee");
	}


	TEST(Interface, ChosenGamesKeepsTheOrderOfTheRows)
	{
		WindowState state = MakeState();
		state.games[0].discovered = Source(GameKind::Oddysee, L"c:\\oddysee");
		state.games[1].discovered = Source(GameKind::Exoddus, L"c:\\exoddus");

		const std::vector<GameSource> games = ChosenGames(state.games);

		ASSERT_EQ(games.size(), 2u);
		EXPECT_EQ(games[0].kind, GameKind::Oddysee);
		EXPECT_EQ(games[1].kind, GameKind::Exoddus);
	}


	TEST(Interface, TheRowsAreTheTwoGamesInTheOrderOfThePage)
	{
		const WindowState state = MakeState();

		EXPECT_EQ(state.games[0].kind, GameKind::Oddysee);
		EXPECT_EQ(state.games[1].kind, GameKind::Exoddus);
		EXPECT_EQ(GameLabel(GameKind::Oddysee), L"Abe's Oddysee");
		EXPECT_EQ(GameLabel(GameKind::Exoddus), L"Abe's Exoddus");
	}


	TEST(Interface, AMissingListSaysNothingWhenItIsEmpty)
	{
		EXPECT_TRUE(DescribeMissing(MissingFiles{}).empty());
	}


	TEST(Interface, AFewMissingNamesAreListed)
	{
		const MissingFiles missing = { L"s1.lvl", L"s2.lvl", L"s3.lvl" };

		EXPECT_EQ(DescribeMissing(missing), L"s1.lvl, s2.lvl, s3.lvl");
	}


	TEST(Interface, ALongMissingListIsACount)
	{
		const MissingFiles missing = {
			L"a.ddv", L"b.ddv", L"c.ddv", L"d.ddv", L"e.ddv", L"f.ddv" };

		EXPECT_EQ(DescribeMissing(missing), L"6 files missing");
	}


	TEST(Interface, WideTextReachesImGuiAsUtf8)
	{
		EXPECT_EQ(ToUtf8(L""), "");
		EXPECT_EQ(ToUtf8(L"deploy"), "deploy");
		EXPECT_EQ(ToUtf8(L"\u00e9"), "\xc3\xa9"); // e acute
	}

} // namespace
