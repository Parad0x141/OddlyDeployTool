// Tests for FileChecker: what a scan sees and what validation reports.
#include "FileChecker.hpp"

#include <gtest/gtest.h>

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

	const auto ao = checker.ValidateAOGameFiles();
	ASSERT_FALSE(ao) << "an empty folder is no complete Oddysee";
	EXPECT_EQ(ao.error().size(), 125u);

	const auto ae = checker.ValidateAEGameFiles();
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

	EXPECT_TRUE(checker.ValidateAOGameFiles());
	EXPECT_TRUE(checker.ValidateAEGameFiles());
}


TEST(FileChecker, UppercaseNamesAreFoldedOnTheWayIn)
{
	// A CD image reads back uppercase, the lists are lowercase
	TempDir dir;
	dir.Touch(L"S1.LVL");

	FileChecker checker;
	ASSERT_TRUE(checker.GetGameFiles(dir.Path()));

	const auto ao = checker.ValidateAOGameFiles();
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
	ASSERT_TRUE(checker.ValidateAOGameFiles());

	ASSERT_TRUE(checker.GetGameFiles(empty.Path()));
	EXPECT_FALSE(checker.ValidateAOGameFiles())
		<< "two scans must never be merged into one set";
}


TEST(FileChecker, ScanningAMissingDirectoryFails)
{
	const std::filesystem::path missing =
		std::filesystem::temp_directory_path() / "oddly-no-such-directory";

	FileChecker checker;
	EXPECT_FALSE(checker.GetGameFiles(missing));
}


TEST(FileChecker, FileExistNeverThrows)
{
	FileChecker checker;
	EXPECT_TRUE(checker.FileExist(std::filesystem::temp_directory_path()));
	EXPECT_FALSE(checker.FileExist(
		std::filesystem::temp_directory_path() / "oddly-no-such-file"));
}
