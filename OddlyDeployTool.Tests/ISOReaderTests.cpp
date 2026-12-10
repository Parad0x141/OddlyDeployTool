// Tests for ISOReader: what a CD image lists and what it reads back.
#include "ISOReader.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace
{
	using namespace OddlyDeployTool;

	// The two fixtures cover the two ways an image stores its names
	const std::filesystem::path kJolietImage =
		std::filesystem::path(ODDLY_FIXTURE_DIR) / "joliet.iso";
	const std::filesystem::path kPlainImage =
		std::filesystem::path(ODDLY_FIXTURE_DIR) / "plain.iso";


	// The reader hands names back as the image stores them, the caller
	// folds their case, like FileChecker does
	std::string Folded(const std::wstring& name)
	{
		std::string out;
		out.reserve(name.size());
		for (const wchar_t character : name)
			out.push_back(static_cast<char>(std::tolower(
				static_cast<unsigned char>(character))));
		return out;
	}


	bool HasFile(const std::vector<IsoEntry>& entries, const char* name)
	{
		return std::any_of(entries.begin(), entries.end(),
			[&](const IsoEntry& entry) { return Folded(entry.name) == name; });
	}
}


TEST(ISOReader, RefusesAPathThatIsNotAFile)
{
	// A folder, a drive root or a mounted image: std::ifstream only opens
	// files, those sources are scanned with FileChecker instead
	const std::filesystem::path directory = std::filesystem::temp_directory_path();
	const ISOReader reader(directory);

	EXPECT_FALSE(reader.IsOpen());
}


TEST(ISOReader, RefusesAMissingFile)
{
	const std::filesystem::path missing =
		std::filesystem::temp_directory_path() / "oddly-no-such-image.iso";
	const ISOReader reader(missing);

	EXPECT_FALSE(reader.IsOpen());
}


TEST(ISOReader, ListFilesFailsWhenTheImageDidNotOpen)
{
	const std::filesystem::path missing =
		std::filesystem::temp_directory_path() / "oddly-no-such-image.iso";
	ISOReader reader(missing);

	const auto entries = reader.ListFiles();
	EXPECT_FALSE(entries);
}


TEST(ISOReader, ListsEveryFileOfTheJolietImage)
{
	ISOReader reader(kJolietImage);
	ASSERT_TRUE(reader.IsOpen()) << "the fixture must open";

	auto entries = reader.ListFiles();
	ASSERT_TRUE(entries);
	ASSERT_EQ(entries->size(), 6u);

	EXPECT_TRUE(HasFile(*entries, "abemorph.ddv"));
	EXPECT_TRUE(HasFile(*entries, "d1p2p1.ddv"));
	EXPECT_TRUE(HasFile(*entries, "s1.lvl"));
	EXPECT_TRUE(HasFile(*entries, "sounds.dat"));
	EXPECT_TRUE(HasFile(*entries, "readme.txt"));
	EXPECT_TRUE(HasFile(*entries, "begin.ddv"));
}


TEST(ISOReader, ListsEveryFileOfThePlainImage)
{
	// The same six files without Joliet: names come uppercase and carry
	// the ISO9660 version suffix
	ISOReader reader(kPlainImage);
	ASSERT_TRUE(reader.IsOpen()) << "the fixture must open";

	auto entries = reader.ListFiles();
	ASSERT_TRUE(entries);
	ASSERT_EQ(entries->size(), 6u);

	EXPECT_TRUE(HasFile(*entries, "abemorph.ddv"));
	EXPECT_TRUE(HasFile(*entries, "d1p2p1.ddv"));
	EXPECT_TRUE(HasFile(*entries, "s1.lvl"));
	EXPECT_TRUE(HasFile(*entries, "sounds.dat"));
	EXPECT_TRUE(HasFile(*entries, "readme.txt"));
	EXPECT_TRUE(HasFile(*entries, "begin.ddv"));
}


TEST(ISOReader, ReadFileReturnsTheStoredBytes)
{
	ISOReader reader(kJolietImage);
	ASSERT_TRUE(reader.IsOpen());

	auto entries = reader.ListFiles();
	ASSERT_TRUE(entries);

	const auto it = std::find_if(entries->begin(), entries->end(),
		[](const IsoEntry& entry) { return Folded(entry.name) == "abemorph.ddv"; });
	ASSERT_NE(it, entries->end());

	auto bytes = reader.ReadFile(*it);
	ASSERT_TRUE(bytes);
	ASSERT_EQ(bytes->size(), 512u) << "the fixture stores 512 bytes";

	for (const std::byte byte : *bytes)
		EXPECT_EQ(std::to_integer<unsigned char>(byte), 'A');
}
