// Tests for the scan and the validation: what a scan sees, what the
// comparison reports, and the answer IdentifyGame gives to a list.
#include "FileChecker.hpp"

#include <gtest/gtest.h>

#include <cwctype>
#include <fstream>
#include <string>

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
				("oddly-filechecker-" + std::to_string(counter++));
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


		// An empty file with that name, whatever its case
		void Touch(const std::wstring& name) const
		{
			std::ofstream file(m_path / name, std::ios::binary);
			file.put('\0');
		}


	private:


		std::filesystem::path m_path;

	};
}


TEST(FileChecker, EmptyScanReportsEveryRequiredFile)
{
	TempDir dir;

	const auto files = ScanFolder(dir.Path());
	ASSERT_TRUE(files);

	const auto ao = ValidateOddyseeFiles(*files);
	ASSERT_FALSE(ao) << "an empty folder is no complete Oddysee";
	EXPECT_EQ(ao.error().size(), 125u);

	const auto ae = ValidateExoddusFiles(*files);
	ASSERT_FALSE(ae) << "an empty folder is no complete Exoddus";
	EXPECT_EQ(ae.error().size(), 151u);
}


TEST(FileChecker, ACompleteSetValidatesForBothGames)
{
	TempDir dir;
	for (const auto& name : kOddyseeFiles)
		dir.Touch(std::wstring(name));
	for (const auto& name : kExoddusFiles)
		dir.Touch(std::wstring(name));

	const auto files = ScanFolder(dir.Path());
	ASSERT_TRUE(files);

	EXPECT_TRUE(ValidateOddyseeFiles(*files));
	EXPECT_TRUE(ValidateExoddusFiles(*files));
}


TEST(FileChecker, UppercaseNamesAreFoldedOnTheWayIn)
{
	// A CD image reads back uppercase, the lists are lowercase
	TempDir dir;
	dir.Touch(L"S1.LVL");

	const auto files = ScanFolder(dir.Path());
	ASSERT_TRUE(files);

	const auto ao = ValidateOddyseeFiles(*files);
	ASSERT_FALSE(ao);
	EXPECT_EQ(ao.error().size(), 124u) << "S1.LVL must count as s1.lvl";
}


TEST(FileChecker, ScanningAMissingDirectoryFails)
{
	const std::filesystem::path missing =
		std::filesystem::temp_directory_path() / "oddly-no-such-directory";

	EXPECT_FALSE(ScanFolder(missing));
}


TEST(FileChecker, TwoScansAreTwoValues)
{
	// The state that used to live in a member is gone: a scan hands
	// its names to whoever asked, so a second scan cannot silently
	// replace a first one and leave a caller reading stale data
	TempDir complete;
	for (const auto& name : kOddyseeFiles)
		complete.Touch(std::wstring(name));

	TempDir empty;

	const auto first = ScanFolder(complete.Path());
	const auto second = ScanFolder(empty.Path());
	ASSERT_TRUE(first);
	ASSERT_TRUE(second);

	EXPECT_TRUE(ValidateOddyseeFiles(*first));
	EXPECT_FALSE(ValidateOddyseeFiles(*second))
		<< "the empty scan must answer for itself, not for the other one";
}


TEST(FileChecker, ExistsNeverThrows)
{
	EXPECT_TRUE(Exists(std::filesystem::temp_directory_path()));
	EXPECT_FALSE(Exists(
		std::filesystem::temp_directory_path() / "oddly-no-such-file"));
}


TEST(FileChecker, ACompleteReleaseValidates)
{
	TempDir dir;
	for (const auto& name : kReleaseFiles)
		dir.Touch(std::wstring(name));

	const auto files = ScanFolder(dir.Path());
	ASSERT_TRUE(files);

	EXPECT_TRUE(ValidateReleaseFiles(*files))
		<< "nine files in, no missing file out";
}


TEST(FileChecker, AReleaseMissingOneFileReportsIt)
{
	TempDir dir;
	for (const auto& name : kReleaseFiles)
	{
		// Everything but the local server script a user runs offline
		if (name != L"run_local_server.py")
			dir.Touch(std::wstring(name));
	}

	const auto files = ScanFolder(dir.Path());
	ASSERT_TRUE(files);

	const auto release = ValidateReleaseFiles(*files);
	ASSERT_FALSE(release)
		<< "a release without its local server cannot run offline";
	ASSERT_EQ(release.error().size(), 1u);
	EXPECT_EQ(release.error()[0], L"run_local_server.py");
}


TEST(FileChecker, ASubFolderIsEnteredAndItsFilesCount)
{
	// Regression: the increment used to sit inside the regular file
	// branch, so any entry that was not a regular file spun the
	// scan forever. And a store keeps its game files one level
	// down, so the folders below are entered now: a file of the
	// list sitting in one counts exactly like one at the top
	TempDir dir;
	for (const auto& name : kReleaseFiles)
	{
		if (name == L"app.js")
			continue;

		dir.Touch(std::wstring(name));
	}

	std::filesystem::create_directories(dir.Path() / "assets");
	{
		std::ofstream file(dir.Path() / "assets" / "app.js", std::ios::binary);
		file.put('\0');
	}

	const auto files = ScanFolder(dir.Path());
	ASSERT_TRUE(files)
		<< "a sub folder must not stop the scan or hang it";

	EXPECT_TRUE(ValidateReleaseFiles(*files))
		<< "the file one level down is the file the list names";

	// And the copy knows where that file is, which is the second
	// half of the same fact: the name alone would not reach it
	const auto located = LocateFiles(dir.Path());
	const auto it = located.find(L"app.js");
	ASSERT_NE(it, located.end());
	EXPECT_EQ(it->second.parent_path().filename(), L"assets");
}


TEST(FileChecker, IdentifyGameAnswersYesOrNoOnly)
{
	// The birth condition of a GameSource: a list either holds one of
	// the two games or it holds neither, and Unknown is the neither
	TempDir dir;

	const auto empty = ScanFolder(dir.Path());
	ASSERT_TRUE(empty);
	EXPECT_EQ(IdentifyGame(*empty), GameKind::Unknown);

	for (const auto& name : kOddyseeFiles)
		dir.Touch(std::wstring(name));

	const auto oddysee = ScanFolder(dir.Path());
	ASSERT_TRUE(oddysee);
	EXPECT_EQ(IdentifyGame(*oddysee), GameKind::Oddysee);
}
