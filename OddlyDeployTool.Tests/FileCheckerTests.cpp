// Tests for FileChecker: what a scan sees and what validation reports.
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
	FileChecker checker;
	ASSERT_TRUE(checker.GetGameFiles(dir.Path()));

	const auto ao = checker.ValidateOddyseeFiles();
	ASSERT_FALSE(ao) << "an empty folder is no complete Oddysee";
	EXPECT_EQ(ao.error().size(), 125u);

	const auto ae = checker.ValidateExoddusFiles();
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

	FileChecker checker;
	ASSERT_TRUE(checker.GetGameFiles(dir.Path()));

	EXPECT_TRUE(checker.ValidateOddyseeFiles());
	EXPECT_TRUE(checker.ValidateExoddusFiles());
}


TEST(FileChecker, UppercaseNamesAreFoldedOnTheWayIn)
{
	// A CD image reads back uppercase, the lists are lowercase
	TempDir dir;
	dir.Touch(L"S1.LVL");

	FileChecker checker;
	ASSERT_TRUE(checker.GetGameFiles(dir.Path()));

	const auto ao = checker.ValidateOddyseeFiles();
	ASSERT_FALSE(ao);
	EXPECT_EQ(ao.error().size(), 124u) << "S1.LVL must count as s1.lvl";
}


TEST(FileChecker, ASecondScanReplacesTheFirst)
{
	TempDir complete;
	for (const auto& name : kOddyseeFiles)
		complete.Touch(std::wstring(name));

	TempDir empty;

	FileChecker checker;
	ASSERT_TRUE(checker.GetGameFiles(complete.Path()));
	ASSERT_TRUE(checker.ValidateOddyseeFiles());

	ASSERT_TRUE(checker.GetGameFiles(empty.Path()));
	EXPECT_FALSE(checker.ValidateOddyseeFiles())
		<< "two scans must never be merged into one set";
}


TEST(FileChecker, ScanningAMissingDirectoryFails)
{
	const std::filesystem::path missing =
		std::filesystem::temp_directory_path() / "oddly-no-such-directory";

	FileChecker checker;
	EXPECT_FALSE(checker.GetGameFiles(missing));
}


TEST(FileChecker, ExistsNeverThrows)
{
	FileChecker checker;
	EXPECT_TRUE(checker.Exists(std::filesystem::temp_directory_path()));
	EXPECT_FALSE(checker.Exists(
		std::filesystem::temp_directory_path() / "oddly-no-such-file"));
}


// The release contract, written out on purpose: the test fails if the
// list in FileChecker ever changes without the intent being obvious
namespace
{
	const std::wstring kReleaseNames[] = {
		L"index.html",
		L"index2.html",
		L"oddly-logo.webp",
		L"iso.js",
		L"app.js",
		L"relive.js",
		L"relive.wasm",
		L"run_local_server.py",
		L"run_local_server.bat",
	};
}


TEST(FileChecker, ACompleteReleaseValidates)
{
	TempDir dir;
	for (const std::wstring& name : kReleaseNames)
		dir.Touch(name);

	FileChecker checker;
	ASSERT_TRUE(checker.GetReleaseFiles(dir.Path()));

	EXPECT_TRUE(checker.ValidateReleaseFiles())
		<< "nine files in, no missing file out";
}


TEST(FileChecker, AReleaseMissingOneFileReportsIt)
{
	TempDir dir;
	for (const std::wstring& name : kReleaseNames)
	{
		// Everything but the local server script a user runs offline
		if (name != L"run_local_server.py")
			dir.Touch(name);
	}

	FileChecker checker;
	ASSERT_TRUE(checker.GetReleaseFiles(dir.Path()));

	const auto release = checker.ValidateReleaseFiles();
	ASSERT_FALSE(release)
		<< "a release without its local server cannot run offline";
	ASSERT_EQ(release.error().size(), 1u);
	EXPECT_EQ(release.error()[0], L"run_local_server.py");
}


TEST(FileChecker, ASubFolderIsWalkedOverNeverEntered)
{
	// Regression: the increment used to sit inside the regular file
	// branch, so any entry that was not a regular file spun the scan
	// forever. A sub folder must be stepped over, and it must never
	// count as a release file
	TempDir dir;
	for (const std::wstring& name : kReleaseNames)
		dir.Touch(name);

	std::filesystem::create_directories(dir.Path() / "assets");

	FileChecker checker;
	ASSERT_TRUE(checker.GetReleaseFiles(dir.Path()))
		<< "a sub folder must not stop the scan or hang it";

	EXPECT_TRUE(checker.ValidateReleaseFiles());
}
