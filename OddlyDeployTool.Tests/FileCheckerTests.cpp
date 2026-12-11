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


TEST(FileChecker, FileExistNeverThrows)
{
	FileChecker checker;
	EXPECT_TRUE(checker.FileExist(std::filesystem::temp_directory_path()));
	EXPECT_FALSE(checker.FileExist(
		std::filesystem::temp_directory_path() / "oddly-no-such-file"));
}


// The runtime contract, written out on purpose: the test fails if the
// list in FileChecker ever changes without the intent being obvious
namespace
{
	const std::wstring kRuntimeNames[] = {
		L"index.html",
		L"index2.html",
		L"oddly-logo.webp",
		L"iso.js",
		L"app.js",
		L"relive.js",
		L"relive.wasm",
	};
}


TEST(FileChecker, ACompleteRuntimeValidates)
{
	TempDir dir;
	for (const std::wstring& name : kRuntimeNames)
		dir.Touch(name);

	FileChecker checker;
	ASSERT_TRUE(checker.GetServerRuntimeFiles(dir.Path()));

	EXPECT_TRUE(checker.ValidateServerRuntimeFiles())
		<< "seven files in, no missing file out";
}


TEST(FileChecker, ARuntimeMissingOneFileReportsIt)
{
	TempDir dir;
	for (const std::wstring& name : kRuntimeNames)
	{
		// Everything except relive.wasm, the engine itself
		if (name != L"relive.wasm")
			dir.Touch(name);
	}

	FileChecker checker;
	ASSERT_TRUE(checker.GetServerRuntimeFiles(dir.Path()));

	const auto runtime = checker.ValidateServerRuntimeFiles();
	ASSERT_FALSE(runtime) << "a runtime without the engine cannot run";
	ASSERT_EQ(runtime.error().size(), 1u);
	EXPECT_EQ(runtime.error()[0], L"relive.wasm");
}


TEST(FileChecker, RuntimeNamesAreFoldedOnTheWayIn)
{
	// The same case insensitivity as the game files: a folder copied
	// from somewhere that capitalises names still validates
	TempDir dir;
	for (const std::wstring& name : kRuntimeNames)
	{
		std::wstring upper = name;
		for (wchar_t& character : upper)
			character = static_cast<wchar_t>(std::towupper(character));

		dir.Touch(upper);
	}

	FileChecker checker;
	ASSERT_TRUE(checker.GetServerRuntimeFiles(dir.Path()));

	EXPECT_TRUE(checker.ValidateServerRuntimeFiles());
}


TEST(FileChecker, ScanningAMissingRuntimeDirectoryFails)
{
	const std::filesystem::path missing =
		std::filesystem::temp_directory_path() / "oddly-no-such-runtime";

	FileChecker checker;
	EXPECT_FALSE(checker.GetServerRuntimeFiles(missing));
}


TEST(FileChecker, ASubFolderIsWalkedOverNeverEntered)
{
	// Regression: the increment used to sit inside the regular file
	// branch, so any entry that was not a regular file spun the scan
	// forever. A sub folder must be stepped over, and it must never
	// count as a runtime file
	TempDir dir;
	for (const std::wstring& name : kRuntimeNames)
		dir.Touch(name);

	std::filesystem::create_directories(dir.Path() / "assets");

	FileChecker checker;
	ASSERT_TRUE(checker.GetServerRuntimeFiles(dir.Path()))
		<< "a sub folder must not stop the scan or hang it";

	EXPECT_TRUE(checker.ValidateServerRuntimeFiles());
}
