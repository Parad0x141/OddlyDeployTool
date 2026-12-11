// Tests for GamePathDiscovery: the default roots, what the folder
// sources hand back, and the test every candidate goes through before
// it counts as a discovery.
#include "GamePathDiscovery.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace
{
	using namespace OddlyDeployTool;

	// A throwaway folder under the system temp folder, removed when the
	// test ends. Every test gets its own, so they cannot see each other
	class Scratch
	{
	public:


		explicit Scratch(const char* name)
		{
			static int counter = 0;
			m_path = std::filesystem::temp_directory_path() /
				("oddly-discovery-" + std::string(name) + "-" +
					std::to_string(counter++));
			std::filesystem::create_directories(m_path);
		}


		~Scratch()
		{
			std::error_code err;
			std::filesystem::remove_all(m_path, err);
		}


		Scratch(const Scratch&) = delete;
		Scratch& operator=(const Scratch&) = delete;


		const std::filesystem::path& Path() const
		{
			return m_path;
		}


	private:


		std::filesystem::path m_path;

	};


	// An empty file with that name inside that folder, the cheapest way
	// to fake a complete game without shipping a single game file
	void TouchFile(const std::filesystem::path& folder, const std::wstring& name)
	{
		std::ofstream file(folder / name, std::ios::binary);
		file.put('\0');
	}
}


TEST(GameDiscovery, DefaultGogRootsAreStoreRoots)
{
	const auto roots = DefaultGogRoots();

	// Every default the GOG installers are documented to use
	ASSERT_EQ(roots.size(), 4u);

	for (const std::filesystem::path& root : roots)
	{
		EXPECT_TRUE(root.is_absolute()) << root.string();

		// A root is a store location and never a game folder, which is
		// what tells the discovery apart from the folder picker: it is
		// either the GOG Games folder of an offline installer, or the
		// Games folder Galaxy keeps inside its own
		const std::wstring leaf = root.filename().wstring();
		EXPECT_TRUE(leaf == L"GOG Games" || leaf == L"Games")
			<< root.string();

		if (leaf == L"Games")
			EXPECT_EQ(root.parent_path().filename().wstring(), L"GOG Galaxy")
				<< root.string();
	}
}


TEST(GameDiscovery, DefaultSteamGamesAreThePublishedFolderNames)
{
	const auto folders = DefaultSteamGames();

	// One entry per program files root that answers, two published
	// names in each of them: no colon, no apostrophe, the way Steam
	// spells installdir for apps 15700 and 15710
	ASSERT_FALSE(folders.empty());

	std::size_t oddysee = 0;
	std::size_t exoddus = 0;

	for (const std::filesystem::path& folder : folders)
	{
		EXPECT_TRUE(folder.is_absolute()) << folder.string();

		// A game folder always sits in the common folder of a library
		EXPECT_EQ(folder.parent_path().filename().wstring(), L"common")
			<< folder.string();

		const std::wstring name = folder.filename().wstring();

		if (name == L"Oddworld Abes Oddysee")
			++oddysee;
		else if (name == L"Oddworld Abes Exoddus")
			++exoddus;
		else
			ADD_FAILURE() << "unexpected folder name: " << folder.string();
	}

	// Both names travel together, one of each per library root
	EXPECT_EQ(oddysee, exoddus);
	EXPECT_GE(oddysee, 1u);
}


TEST(GameDiscovery, SubFoldersKeepsOnlyDirectories)
{
	Scratch scratch("subfolders");
	std::filesystem::create_directories(scratch.Path() / "first");
	std::filesystem::create_directories(scratch.Path() / "second");

	std::ofstream file(scratch.Path() / "readme.txt", std::ios::binary);
	file.put('\0');

	const auto folders = SubFolders(scratch.Path());
	ASSERT_EQ(folders.size(), 2u);

	std::vector<std::wstring> names;
	for (const std::filesystem::path& folder : folders)
		names.push_back(folder.filename().wstring());

	std::sort(names.begin(), names.end());
	EXPECT_EQ(names[0], L"first");
	EXPECT_EQ(names[1], L"second");
}


TEST(GameDiscovery, SubFoldersOfAMissingRootIsEmpty)
{
	// A root that cannot be read yields nothing, it is never an error:
	// the caller simply has no candidate from that source
	Scratch scratch("nosub");

	EXPECT_TRUE(SubFolders(scratch.Path() / "nope").empty());
}


TEST(GameDiscovery, AScanOfACompleteOddyseeIsIdentified)
{
	Scratch scratch("oddysee");
	for (const std::wstring_view name : kOddyseeFiles)
		TouchFile(scratch.Path(), std::wstring(name));

	const auto files = ScanFolder(scratch.Path());
	ASSERT_TRUE(files);

	EXPECT_EQ(IdentifyGame(*files), GameKind::Oddysee);
}


TEST(GameDiscovery, AScanOfACompleteExoddusIsIdentified)
{
	// The Exoddus list alone: the two lists share no name, so the
	// Oddysee check cannot claim this folder first
	Scratch scratch("exoddus");
	for (const std::wstring_view name : kExoddusFiles)
		TouchFile(scratch.Path(), std::wstring(name));

	const auto files = ScanFolder(scratch.Path());
	ASSERT_TRUE(files);

	EXPECT_EQ(IdentifyGame(*files), GameKind::Exoddus);
}


TEST(GameDiscovery, AScanOfAFolderThatIsNotAGameIsUnknown)
{
	// Readable, empty, and neither game: Unknown is not an error, it
	// is the answer to a folder that simply is not ours
	Scratch scratch("notagame");

	const auto files = ScanFolder(scratch.Path());
	ASSERT_TRUE(files);

	EXPECT_EQ(IdentifyGame(*files), GameKind::Unknown);
}


TEST(GameDiscovery, DiscoverGamesUnderOnAMissingFolderIsEmpty)
{
	// A folder that cannot be scanned is dropped without a sound: a
	// failed source reduces discovery, it never kills it
	Scratch scratch("gone");

	EXPECT_TRUE(DiscoverGamesUnder(scratch.Path() / "nope").empty());
}


TEST(GameDiscovery, DedupKeyFoldsCaseAndParents)
{
	Scratch scratch("dedup");
	const std::filesystem::path real = scratch.Path() / "game";
	std::filesystem::create_directories(real / "sub");

	const std::wstring plain = DedupKey(real);

	// The same folder written three ways: as it stands, through a
	// parent link, and in capitals
	EXPECT_EQ(DedupKey(real / L"sub" / L".."), plain);

	std::wstring capitals = real.wstring();
	for (wchar_t& character : capitals)
		character = static_cast<wchar_t>(std::towupper(character));

	EXPECT_EQ(DedupKey(std::filesystem::path(capitals)), plain);
}


TEST(GameDiscovery, TheSameFolderIsReportedOnce)
{
	// Two roots can lead to the same folder, the same folder twice is
	// still one game
	Scratch scratch("dupe");
	const std::filesystem::path game = scratch.Path() / "game";
	std::filesystem::create_directories(game / "sub");
	for (const std::wstring_view name : kOddyseeFiles)
		TouchFile(game, std::wstring(name));

	std::vector<GameSource> found;
	std::unordered_set<std::wstring> seen;

	ConfirmCandidate(game, found, seen);
	ConfirmCandidate(game / L"sub" / L"..", found, seen);

	ASSERT_EQ(found.size(), 1u);
	EXPECT_EQ(found[0].kind, GameKind::Oddysee);
	EXPECT_EQ(found[0].origin, game);
}


TEST(GameDiscovery, DiscoverGamesUnderFindsNothingInAnEmptyFolder)
{
	Scratch scratch("empty");

	const auto found = DiscoverGamesUnder(scratch.Path());

	EXPECT_TRUE(found.empty());
}


TEST(GameDiscovery, DiscoverGamesUnderFindsAGameInASubFolder)
{
	// The shape a folder picked by the user usually has: the game is
	// one level down, not in the folder itself
	Scratch scratch("library");
	const std::filesystem::path game = scratch.Path() / "Oddworld";
	std::filesystem::create_directories(game);
	for (const std::wstring_view name : kExoddusFiles)
		TouchFile(game, std::wstring(name));

	const auto found = DiscoverGamesUnder(scratch.Path());

	ASSERT_EQ(found.size(), 1u);
	EXPECT_EQ(found[0].kind, GameKind::Exoddus);
	EXPECT_EQ(found[0].origin, game);

	// The names travel with the source: a caller that receives one
	// never has to read the folder a second time
	EXPECT_EQ(found[0].files.size(), kExoddusFiles.size());
}
