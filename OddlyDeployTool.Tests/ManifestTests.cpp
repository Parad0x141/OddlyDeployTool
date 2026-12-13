// Tests for the manifest: the exact bytes the page fetches, since
// app.js has no room to be lenient about them. These are pure
// string tests, no disk: the writing side is covered by Deploy.
#include "Manifest.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
	using namespace OddlyDeployTool;
}


TEST(Manifest, BuildManifestWritesTheShapeThePageReads)
{
	// The reference layout, down to the one space of indent per
	// level: the same content as the manifest.json the Oddly out
	// folder already holds, which is what app.js is known to read
	const std::vector<ManifestEntry> files = {
		{ L"begin.ddv", 10 },
		{ L"c1.lvl", 5 },
	};

	EXPECT_EQ(BuildManifest("gamefiles/", files),
		"{\n"
		" \"base\": \"gamefiles/\",\n"
		" \"count\": 2,\n"
		" \"totalSize\": 15,\n"
		" \"files\": [\n"
		"  {\n"
		"   \"url\": \"begin.ddv\",\n"
		"   \"name\": \"begin.ddv\",\n"
		"   \"size\": 10\n"
		"  },\n"
		"  {\n"
		"   \"url\": \"c1.lvl\",\n"
		"   \"name\": \"c1.lvl\",\n"
		"   \"size\": 5\n"
		"  }\n"
		" ]\n"
		"}");
}


TEST(Manifest, TheCountAndTheTotalComeFromTheSameList)
{
	// A total that disagrees with the entries is a page that shows
	// a progress bar which never reaches its end
	const std::vector<ManifestEntry> files = {
		{ L"a.lvl", 100 },
		{ L"b.lvl", 200 },
		{ L"c.lvl", 300 },
	};

	const std::string json = BuildManifest("gamefiles-ae/", files);

	EXPECT_NE(json.find("\"count\": 3"), std::string::npos);
	EXPECT_NE(json.find("\"totalSize\": 600"), std::string::npos);
	EXPECT_NE(json.find("\"base\": \"gamefiles-ae/\""), std::string::npos);
}


TEST(Manifest, JsonStringClosesTheTwoCharactersThatCouldBreakOut)
{
	// No required file name holds either character today, and none
	// ever should: this is what keeps that true tomorrow
	EXPECT_EQ(JsonString("plain"), "\"plain\"");
	EXPECT_EQ(JsonString("a\"b"), "\"a\\\"b\"");
	EXPECT_EQ(JsonString("a\\b"), "\"a\\\\b\"");
	EXPECT_EQ(JsonString(""), "\"\"");
}


TEST(Manifest, ANonAsciiNameCrossesAsUtf8)
{
	// JSON is UTF8 by definition and r.json() decodes it as such,
	// so a wide name has to be converted exactly once, on this side
	const std::vector<ManifestEntry> files = { { L"\u00e9.ddv", 7 } };

	const std::string json = BuildManifest("gamefiles/", files);

	EXPECT_NE(json.find("\"name\": \"\xc3\xa9.ddv\""), std::string::npos)
		<< "the name must arrive as UTF8 bytes, not as wide ones";
}


TEST(Manifest, TheTwoGamesHaveTwoDifferentNames)
{
	// index.html fetches one, index2.html the other, both relative
	// to the root of www: one name shared would make the second
	// page describe the first game
	EXPECT_NE(kOddyseeManifest, kExoddusManifest);
	EXPECT_EQ(kOddyseeManifest, L"manifest.json");
	EXPECT_EQ(kExoddusManifest, L"manifest-ae.json");
}
