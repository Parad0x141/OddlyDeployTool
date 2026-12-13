// Tests for Deploy: what it writes, what it refuses, and the rule
// that a source is only ever copied and never judged again.
#include "Deploy.hpp"
#include "GamePathDiscovery.hpp" // ConfirmCandidate, to birth the fixtures

#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>
#include <unordered_set>
#include <vector>

namespace
{
	using namespace OddlyDeployTool;

	// A throwaway folder, removed when the test ends
	class TempDir
	{
	public:


		TempDir()
		{
			static int counter = 0;
			m_path = std::filesystem::temp_directory_path() /
				("oddly-deploy-" + std::to_string(counter++));
			std::filesystem::create_directories(m_path);
		}


		~TempDir()
		{
			std::error_code err;
			std::filesystem::remove_all(m_path, err);
		}


		TempDir(const TempDir&) = delete;
		TempDir& operator=(const TempDir&) = delete;


		const std::filesystem::path& Path() const
		{
			return m_path;
		}


		// An empty file with that name
		void Touch(const std::wstring& name) const
		{
			std::ofstream file(m_path / name, std::ios::binary);
			file.put('\0');
		}


	private:


		std::filesystem::path m_path;

	};


	// What every source file holds, so a test can tell a fresh copy
	// from the STALE marker it leaves behind in the destination
	inline constexpr const char* kFresh = "fresh";


	// One file per name of a list, which is the cheapest way to fake
	// a complete folder without shipping a single real game file
	template <std::size_t Count>
	void Fill(const std::filesystem::path& folder,
		const std::array<std::wstring_view, Count>& names)
	{
		for (const std::wstring_view name : names)
		{
			std::ofstream file(folder / std::wstring(name), std::ios::binary);
			file << kFresh;
		}
	}


	// A file already sitting in the www folder of a destination,
	// which is the only place a deployment ever judges or writes.
	// The folder is made first, since the tool would have made it
	void TouchInWww(const std::filesystem::path& destination,
		const std::wstring& name)
	{
		std::filesystem::create_directories(destination / L"www");
		std::ofstream file(destination / L"www" / name, std::ios::binary);
		file.put('\0');
	}


	// One game filled and born: the folder gets the complete list,
	// then ConfirmCandidate runs the same three lines production
	// runs. A fixture that stops being complete yields nothing here,
	// and the deployment under test fails further down rather than
	// quietly writing fewer files
	void AddGame(const std::filesystem::path& folder, GameKind kind,
		std::vector<GameSource>& out)
	{
		if (kind == GameKind::Oddysee)
			Fill(folder, kOddyseeFiles);
		else
			Fill(folder, kExoddusFiles);

		const std::size_t before = out.size();
		std::unordered_set<std::wstring> seen;
		ConfirmCandidate(folder, out, seen);

		EXPECT_EQ(out.size(), before + 1)
			<< "the fixture must hold a complete game";
	}


	// The names sitting directly in a folder, sorted, so a test can
	// check that nothing extra was written
	std::vector<std::wstring> Entries(const std::filesystem::path& folder)
	{
		std::vector<std::wstring> names;

		for (const auto& entry : std::filesystem::directory_iterator(folder))
			names.push_back(entry.path().filename().wstring());

		std::sort(names.begin(), names.end());
		return names;
	}


	// The exact bytes of a file, for telling a fresh copy from a
	// stale file left behind by an earlier deployment
	std::string ReadAll(const std::filesystem::path& file)
	{
		std::ifstream in(file, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in),
			std::istreambuf_iterator<char>());
	}


	// What each deployment writes, counted: the nine release files
	// plus whichever game lists were handed over
	constexpr std::size_t kOddyseeDeployed =
		kReleaseFiles.size() + kOddyseeFiles.size();
	constexpr std::size_t kExoddusDeployed =
		kReleaseFiles.size() + kExoddusFiles.size();
	constexpr std::size_t kBothDeployed =
		kOddyseeDeployed + kExoddusFiles.size();
}


TEST(Deploy, ProbeDestinationReadsTheFourStates)
{
	const std::filesystem::path missing =
		std::filesystem::temp_directory_path() / "oddly-deploy-probe-missing";

	auto probe = ProbeDestination(missing);
	ASSERT_TRUE(probe);
	EXPECT_EQ(*probe, DestinationState::Missing);

	TempDir empty;
	probe = ProbeDestination(empty.Path());
	ASSERT_TRUE(probe);
	EXPECT_EQ(*probe, DestinationState::Empty);

	TempDir occupied;
	occupied.Touch(L"something.txt");
	probe = ProbeDestination(occupied.Path());
	ASSERT_TRUE(probe);
	EXPECT_EQ(*probe, DestinationState::Occupied);

	// A file where a folder should be: never a place to drop a release
	TempDir parent;
	const std::filesystem::path file = parent.Path() / L"not-a-folder";
	{
		std::ofstream out(file, std::ios::binary);
		out.put('\0');
	}

	probe = ProbeDestination(file);
	ASSERT_TRUE(probe);
	EXPECT_EQ(*probe, DestinationState::NotADirectory);
}


TEST(Deploy, ADeployToAMissingFolderCreatesIt)
{
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	// One level under a folder that exists, so the cleanup still
	// finds it after the test
	TempDir scratch;
	const std::filesystem::path destination = scratch.Path() / L"new-folder";

	const auto report =
		Deploy(RuntimeSource{ release.Path() }, games, destination, DeployPolicy::Refuse);

	ASSERT_TRUE(report) << "a destination that does not exist yet is created";
	EXPECT_EQ(report->filesCopied, kOddyseeDeployed);
	EXPECT_TRUE(Exists(destination / L"www"))
		<< "the tool makes the www folder itself";
}


TEST(Deploy, ADeployToAnOccupiedFolderIsRefused)
{
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	TempDir destination;
	TouchInWww(destination.Path(), L"precious.txt");

	const auto report = Deploy(RuntimeSource{ release.Path() }, games, destination.Path(),
		DeployPolicy::Refuse);

	ASSERT_FALSE(report);
	EXPECT_EQ(report.error(), DeployError::DestinationTaken);
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"index.html"))
		<< "a refused deployment writes nothing at all";
	EXPECT_EQ(Entries(destination.Path() / L"www").size(), 1u);
}


TEST(Deploy, ADeployToAnOccupiedFolderOverwrites)
{
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	TempDir destination;
	std::filesystem::create_directories(destination.Path() / L"www");
	{
		// An earlier deployment, or a file the user edited by hand
		std::ofstream stale(destination.Path() / L"www" / L"index.html", std::ios::binary);
		stale << "STALE";
	}

	const auto report = Deploy(RuntimeSource{ release.Path() }, games, destination.Path(),
		DeployPolicy::Overwrite);

	ASSERT_TRUE(report);
	EXPECT_EQ(ReadAll(destination.Path() / L"www" / L"index.html"), kFresh)
		<< "Overwrite must replace what was already there";
}


TEST(Deploy, ADeployToAFileIsRefused)
{
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	TempDir parent;
	const std::filesystem::path file = parent.Path() / L"not-a-folder";
	{
		std::ofstream out(file, std::ios::binary);
		out.put('\0');
	}

	const auto report =
		Deploy(RuntimeSource{ release.Path() }, games, file, DeployPolicy::Overwrite);

	ASSERT_FALSE(report);
	EXPECT_EQ(report.error(), DeployError::BadDestination);
}


TEST(Deploy, ADeployFromAMissingReleaseFails)
{
	TempDir scratch;
	const std::filesystem::path release = scratch.Path() / L"no-such-release";

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release }, games, destination.Path(),
		DeployPolicy::Refuse);

	ASSERT_FALSE(report);
	EXPECT_EQ(report.error(), DeployError::CopyFailed);
}


TEST(Deploy, ADeployWithoutAnyGameSourceFails)
{
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir scratch;
	const std::filesystem::path destination = scratch.Path() / L"never-created";

	// The user picked nothing that validates, or nothing at all: the
	// tool fails, and it fails before it writes a single byte
	const std::vector<GameSource> games;

	const auto report =
		Deploy(RuntimeSource{ release.Path() }, games, destination, DeployPolicy::Refuse);

	ASSERT_FALSE(report);
	EXPECT_EQ(report.error(), DeployError::NoGameFiles);
	EXPECT_FALSE(Exists(destination))
		<< "the check runs before anything touches the disk";
}


TEST(Deploy, ADeployWritesOnlyTheChosenGame)
{
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir oddysee;
	std::vector<GameSource> games;
	AddGame(oddysee.Path(), GameKind::Oddysee, games);

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release.Path() }, games, destination.Path(),
		DeployPolicy::Refuse);

	ASSERT_TRUE(report);
	EXPECT_EQ(report->filesCopied, kOddyseeDeployed);
	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"gamefiles"));
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"gamefiles-ae"))
		<< "the other game was not chosen, its folder must not exist";
}


TEST(Deploy, ADeployWritesTheOtherGameWhenChosen)
{
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir exoddus;
	std::vector<GameSource> games;
	AddGame(exoddus.Path(), GameKind::Exoddus, games);

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release.Path() }, games, destination.Path(),
		DeployPolicy::Refuse);

	ASSERT_TRUE(report);
	EXPECT_EQ(report->filesCopied, kExoddusDeployed);
	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"gamefiles-ae"));
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"gamefiles"))
		<< "the other game was not chosen, its folder must not exist";
}


TEST(Deploy, ADeployWritesBothGamesWhenGivenBoth)
{
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir oddysee;
	TempDir exoddus;
	std::vector<GameSource> games;
	AddGame(oddysee.Path(), GameKind::Oddysee, games);
	AddGame(exoddus.Path(), GameKind::Exoddus, games);

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release.Path() }, games, destination.Path(),
		DeployPolicy::Refuse);

	ASSERT_TRUE(report);
	EXPECT_EQ(report->filesCopied, kBothDeployed)
		<< "nine plus Oddysee plus Exoddus, the count is what tells "
		   "both apart from one";

	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"gamefiles"));
	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"gamefiles-ae"));

	// One manifest per deployed game, each beside the page that
	// fetches it and describing only its own folder
	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"manifest.json"));
	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"manifest-ae.json"));

	// Each folder holds its own game and nothing of the other
	EXPECT_EQ(Entries(destination.Path() / L"www" / L"gamefiles").size(),
		kOddyseeFiles.size());
	EXPECT_EQ(Entries(destination.Path() / L"www" / L"gamefiles-ae").size(),
		kExoddusFiles.size());
}


TEST(Deploy, ADeployCopiesTheRequiredListNotTheScan)
{
	// A store install holds more than the game: the scan sees the
	// extra file, the deployment must not ship it
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	game.Touch(L"AbeWin.exe");

	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release.Path() }, games, destination.Path(),
		DeployPolicy::Refuse);

	ASSERT_TRUE(report);
	EXPECT_EQ(report->filesCopied, kOddyseeDeployed)
		<< "the extra file is not part of the game and does not travel";
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"gamefiles" / L"AbeWin.exe"));
}


TEST(Deploy, ADeployEmptiesAnOccupiedFolder)
{
	// The user said yes to an occupied folder, so from that moment
	// www holds this deployment and nothing else. Two kinds of
	// leftovers are put here on purpose: a file at the root, which
	// is the user's own, and a stale file inside the game folder
	// that the required list no longer names. The second one is the
	// real reason for the wipe: an update of the runtime alone
	// would leave it sitting there, looking exactly like part of
	// the new deployment
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	TempDir destination;
	TouchInWww(destination.Path(), L"my-readme.txt");

	const std::filesystem::path stale =
		destination.Path() / L"www" / L"gamefiles" / L"old-version.ddv";
	{
		std::filesystem::create_directories(stale.parent_path());
		std::ofstream file(stale, std::ios::binary);
		file << "STALE";
	}

	const auto report = Deploy(RuntimeSource{ release.Path() }, games, destination.Path(),
		DeployPolicy::Overwrite);

	ASSERT_TRUE(report);
	EXPECT_EQ(report->filesCopied, kOddyseeDeployed);

	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"my-readme.txt"))
		<< "Overwrite empties www before the first copy";
	EXPECT_FALSE(Exists(stale))
		<< "a file the required list does not hold must not survive an update";

	// And the folder the user chose is still untouched by all of it
	const std::vector<std::wstring> chosen = { L"www" };
	EXPECT_EQ(Entries(destination.Path()), chosen);
	EXPECT_EQ(Entries(destination.Path() / L"www" / L"gamefiles").size(),
		kOddyseeFiles.size());
}


TEST(Deploy, AFailingCopyKeepsTheOldWww)
{
	// The worst moment of a deployment is a copy that dies in the
	// middle of it. The www the user had must still be there, whole
	// and unchanged, and no half written folder may be left beside
	// it for them to find
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	// A source that passed its check and broke afterwards. Deploy
	// copies what it was handed and never judges it again, which is
	// exactly what makes a failure this late possible at all
	std::error_code broken;
	std::filesystem::remove(game.Path() / L"begin.ddv", broken);
	ASSERT_FALSE(broken) << "the fixture must be breakable";

	TempDir destination;
	TouchInWww(destination.Path(), L"my-readme.txt");

	const auto report = Deploy(RuntimeSource{ release.Path() }, games,
		destination.Path(), DeployPolicy::Overwrite);

	ASSERT_FALSE(report);
	EXPECT_EQ(report.error(), DeployError::CopyFailed);

	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"my-readme.txt"))
		<< "a copy that fails must not cost the www that was there";
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"index.html"))
		<< "and it must not be half replaced either";

	// The staging folder went with the failure: the folder the user
	// chose holds www and nothing else, before and after
	const std::vector<std::wstring> chosen = { L"www" };
	EXPECT_EQ(Entries(destination.Path()), chosen);
}


TEST(Deploy, AGameKeptInSubFoldersStillDeploys)
{
	// Some stores keep the game files one level down. The required
	// list names files and never the folders they sit in, so the
	// source validates and the copy lands them flat, which is the
	// only shape the page can download
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	const std::filesystem::path nested = game.Path() / L"GAME DATA";
	std::filesystem::create_directories(nested);
	Fill(nested, kOddyseeFiles);

	std::vector<GameSource> games;
	std::unordered_set<std::wstring> seen;
	ConfirmCandidate(game.Path(), games, seen);

	ASSERT_EQ(games.size(), 1u)
		<< "a game one level down is a game all the same";

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release.Path() }, games,
		destination.Path(), DeployPolicy::Refuse);

	ASSERT_TRUE(report);
	EXPECT_EQ(report->filesCopied, kOddyseeDeployed);

	EXPECT_EQ(Entries(destination.Path() / L"www" / L"gamefiles").size(),
		kOddyseeFiles.size());
	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"gamefiles" / L"begin.ddv"));
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"GAME DATA"))
		<< "the folder is not copied, only the files are";

	// And the drive was asked for all of it, even though not one of
	// those files sits where a name on its own would look for it
	EXPECT_EQ(DeploymentSize(RuntimeSource{ release.Path() }, games),
		(kReleaseFiles.size() + kOddyseeFiles.size()) * 5);
}


TEST(Deploy, AStagingLeftoverFromAnEarlierRunIsDiscarded)
{
	// A run that died between two lines leaves www.tmp behind. It
	// holds no deployment anyone could use, so the next run starts
	// from an empty staging folder rather than adding to it
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	TempDir destination;
	{
		std::filesystem::create_directories(destination.Path() / L"www.tmp");
		std::ofstream junk(destination.Path() / L"www.tmp" / L"junk.txt",
			std::ios::binary);
		junk << "half a deployment";
	}

	const auto report = Deploy(RuntimeSource{ release.Path() }, games,
		destination.Path(), DeployPolicy::Refuse);

	ASSERT_TRUE(report);
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"junk.txt"))
		<< "the leftover never reaches www";

	const std::vector<std::wstring> chosen = { L"www" };
	EXPECT_EQ(Entries(destination.Path()), chosen)
		<< "the staging folder was renamed away, not left standing";
}


TEST(Deploy, DeploymentSizeCountsWhatTheSourcesHold)
{
	// The drive is measured before the first copy, so this number
	// has to be the one the copy would ask for: the nine release
	// files and every required file of the chosen games. Every
	// fixture file holds the five bytes of kFresh
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir oddysee;
	std::vector<GameSource> games;
	AddGame(oddysee.Path(), GameKind::Oddysee, games);

	const std::uintmax_t oneGame =
		(kReleaseFiles.size() + kOddyseeFiles.size()) * 5;

	EXPECT_EQ(DeploymentSize(RuntimeSource{ release.Path() }, games), oneGame);

	TempDir exoddus;
	AddGame(exoddus.Path(), GameKind::Exoddus, games);

	EXPECT_EQ(DeploymentSize(RuntimeSource{ release.Path() }, games),
		oneGame + kExoddusFiles.size() * 5)
		<< "the second game adds exactly its own list";

	// A name the source does not hold is not counted: the copy
	// fails on it further down, and the total must not pretend
	// otherwise
	std::error_code err;
	std::filesystem::remove(exoddus.Path() / L"aslikexp.ddv", err);
	ASSERT_FALSE(err);

	EXPECT_EQ(DeploymentSize(RuntimeSource{ release.Path() }, games),
		oneGame + (kExoddusFiles.size() - 1) * 5);
}


TEST(Deploy, TheProgressFillsUpWithTheDeployment)
{
	// The bar is only worth drawing when its two numbers end up
	// equal: the total is what the sources were measured at, and
	// the count is the bytes that reached the folder
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir oddysee;
	TempDir exoddus;
	std::vector<GameSource> games;
	AddGame(oddysee.Path(), GameKind::Oddysee, games);
	AddGame(exoddus.Path(), GameKind::Exoddus, games);

	TempDir destination;

	DeployProgress progress;
	const auto report = Deploy(RuntimeSource{ release.Path() }, games,
		destination.Path(), DeployPolicy::Refuse, &progress);

	ASSERT_TRUE(report);

	EXPECT_EQ(progress.bytesTotal.load(),
		DeploymentSize(RuntimeSource{ release.Path() }, games))
		<< "the denominator is the size of everything asked for";

	EXPECT_EQ(progress.bytesDone.load(), progress.bytesTotal.load())
		<< "the bar arrives at the end, and not part way";
}


TEST(Deploy, ADeployWritesNothingElse)
{
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release.Path() }, games, destination.Path(),
		DeployPolicy::Refuse);
	ASSERT_TRUE(report);

	// The nine release files, the one game folder and the manifest
	// that describes it, nothing more
	std::vector<std::wstring> expected;
	for (const auto& name : kReleaseFiles)
		expected.push_back(std::wstring(name));
	expected.push_back(L"gamefiles");
	expected.push_back(L"manifest.json");
	std::sort(expected.begin(), expected.end());

	EXPECT_EQ(Entries(destination.Path() / L"www"), expected);

	// And the folder the user chose gains one folder and nothing
	// else: the deployment lives in www and nowhere outside it
	const std::vector<std::wstring> chosen = { L"www" };
	EXPECT_EQ(Entries(destination.Path()), chosen);
}


TEST(Deploy, TheManifestCountsWhatWasCopied)
{
	// The page builds its progress bar out of count and totalSize
	// and refuses any download whose size disagrees with the file,
	// so the manifest is checked against what landed on disk rather
	// than against the list it was built from
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release.Path() }, games,
		destination.Path(), DeployPolicy::Refuse);

	ASSERT_TRUE(report);

	const std::string json =
		ReadAll(destination.Path() / L"www" / L"manifest.json");

	// Every fixture file holds the five bytes of kFresh, and there
	// are exactly one hundred and twenty five of them
	EXPECT_NE(json.find("\"base\": \"gamefiles/\""), std::string::npos);
	EXPECT_NE(json.find("\"count\": 125"), std::string::npos);
	EXPECT_NE(json.find("\"totalSize\": 625"), std::string::npos);
	EXPECT_NE(json.find("\"name\": \"begin.ddv\""), std::string::npos);
}


TEST(Deploy, ADeployWritesTheManifestOfTheDeployedGameOnly)
{
	// A game that was not deployed gets no manifest: app.js reads a
	// missing one as "this server holds no game files for me", which
	// is the truth, while an empty one would answer count 0 against
	// a cache of 0 and tell the page everything is already there
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir game;
	std::vector<GameSource> games;
	AddGame(game.Path(), GameKind::Oddysee, games);

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release.Path() }, games,
		destination.Path(), DeployPolicy::Refuse);

	ASSERT_TRUE(report);
	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"manifest.json"));
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"manifest-ae.json"))
		<< "the other game was not deployed, its page must keep "
		   "saying the server holds nothing for it";
}


TEST(Deploy, IsImageReadsTheExtensionOnly)
{
	// The routing between the two transports is an extension and
	// nothing else: the same file with a suffix attached is not an
	// image, and a folder with a dot in its name is still a folder
	EXPECT_TRUE(IsImage(L"C:\\images\\odd.iso"));
	EXPECT_TRUE(IsImage(L"C:\\images\\ODD.ISO"));
	EXPECT_FALSE(IsImage(L"C:\\images\\odd.iso.bak"));
	EXPECT_FALSE(IsImage(L"C:\\images\\odd"));
	EXPECT_FALSE(IsImage(L"C:\\GOG Games\\Abe's Oddysee"));
}


TEST(Deploy, ADeployFromAMissingImageFails)
{
	// The source is valid by type and the image behind it is gone.
	// Nothing reaches www at all: the runtime is written into the
	// staging folder like everything else, and a failure there
	// takes the staging folder with it
	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir scratch;
	const std::filesystem::path missing = scratch.Path() / L"gone.iso";

	std::vector<GameSource> games;
	games.push_back({ GameKind::Oddysee, missing, FoundFiles{} });

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release.Path() }, games,
		destination.Path(), DeployPolicy::Refuse);

	ASSERT_FALSE(report);
	EXPECT_EQ(report.error(), DeployError::CopyFailed);

	EXPECT_FALSE(Exists(destination.Path() / L"www"))
		<< "a deployment that failed writes nothing the user can see";
	EXPECT_TRUE(Entries(destination.Path()).empty())
		<< "not even the staging folder is left standing";
}


TEST(Deploy, ADeployWritesAnImageIntoTheGameFolder)
{
	// Opt in: point ODDLY_TEST_ISO at a real image. The repository
	// holds no game content, so a machine without one skips this and
	// every other test still reports what it can
	// Wide, like every path in this codebase: an empty result means no
	// image was pointed at, and this test then has nothing to say
	wchar_t iso[4096];
	const DWORD length = GetEnvironmentVariableW(L"ODDLY_TEST_ISO", iso, 4096);

	if (length == 0 || length >= 4096)
		GTEST_SKIP() << "ODDLY_TEST_ISO is not set to an image";

	std::vector<GameSource> games;
	std::unordered_set<std::wstring> seen;
	ConfirmImage(iso, games, seen);
	ASSERT_EQ(games.size(), 1u) << "a real image must birth a source";

	TempDir release;
	Fill(release.Path(), kReleaseFiles);

	TempDir destination;

	const auto report = Deploy(RuntimeSource{ release.Path() }, games,
		destination.Path(), DeployPolicy::Refuse);

	ASSERT_TRUE(report);

	// The same count as the folder transport: nine plus one hundred
	// and twenty five, which is what proves both write the same thing
	EXPECT_EQ(report->filesCopied, kOddyseeDeployed);

	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"gamefiles"));
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"gamefiles-ae"));

	EXPECT_EQ(Entries(destination.Path() / L"www" / L"gamefiles").size(),
		kOddyseeFiles.size());

	// The image transport writes the same manifest as the folder
	// transport, since the sizes come from the copies and not from
	// where the copies came from
	EXPECT_TRUE(Exists(destination.Path() / L"www" / L"manifest.json"));

	// The image carries its own installer and launcher. They are in
	// the source, they are not in the required list, and they stay
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"gamefiles" / L"AbeWin.exe"));
	EXPECT_FALSE(Exists(destination.Path() / L"www" / L"gamefiles" / L"Auto.exe"));

	// Every copy on disk is the size the image gives it. The image
	// is read in blocks and never in one piece, so a block that
	// stopped short would show up here and nowhere else
	ISOReader reader(iso);
	auto listed = reader.ListFiles();
	ASSERT_TRUE(listed);

	for (const std::wstring_view name : kOddyseeFiles)
	{
		const auto it = std::find_if(listed->begin(), listed->end(),
			[name](const IsoEntry& entry)
			{
				std::wstring folded = entry.name;
				ToLowerInPlace(folded);
				return folded == name;
			});

		ASSERT_NE(it, listed->end()) << ToUtf8(std::wstring(name));

		std::error_code err;
		const std::uintmax_t bytes = std::filesystem::file_size(
			destination.Path() / L"www" / L"gamefiles" / std::wstring(name), err);

		ASSERT_FALSE(err) << ToUtf8(std::wstring(name));
		EXPECT_EQ(bytes, it->record.size) << ToUtf8(std::wstring(name));
	}
}
