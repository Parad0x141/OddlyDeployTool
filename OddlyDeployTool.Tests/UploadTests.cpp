// Tests for Upload: what goes out of a folder, what it asks of
// the network before it starts, and the two files that never
// travel. The connection itself has no test here, since that
// would take a server to talk to.
#include "Upload.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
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
				("oddly-upload-" + std::to_string(counter++));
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


	private:


		std::filesystem::path m_path;

	};


	// A file with five bytes in it, in the folder asked for
	void Touch(const std::filesystem::path& folder,
		const std::wstring& name)
	{
		std::filesystem::create_directories(folder);
		std::ofstream file(folder / name, std::ios::binary);
		file << "fresh";
	}


	// The list as plain strings, so a test can say what it expects
	// without caring how a path writes its separators
	std::vector<std::wstring> AsSent(const std::vector<std::filesystem::path>& list)
	{
		std::vector<std::wstring> names;

		for (const std::filesystem::path& name : list)
			names.push_back(name.generic_wstring());

		std::sort(names.begin(), names.end());
		return names;
	}

}


TEST(Upload, TheLocalScriptsNeverTravel)
{
	// The two scripts are for a folder the user runs at home. A
	// server serves the page its own way and would only have them
	// lying around as dead files
	TempDir www;
	Touch(www.Path(), L"index.html");
	Touch(www.Path(), L"app.js");
	Touch(www.Path(), L"run_local_server.py");
	Touch(www.Path(), L"run_local_server.bat");

	const auto list = UploadList(www.Path());
	ASSERT_TRUE(list);

	const std::vector<std::wstring> expected = { L"app.js", L"index.html" };
	EXPECT_EQ(AsSent(*list), expected);
}


TEST(Upload, TheShapeOfTheFolderIsKept)
{
	// The server has to see the same tree the folder had: the page
	// fetches gamefiles by name and a flattened upload would break
	// it
	TempDir www;
	Touch(www.Path(), L"index.html");
	Touch(www.Path() / L"gamefiles", L"s1.lvl");
	Touch(www.Path() / L"gamefiles" / L"sub", L"deeper.ddv");

	const auto list = UploadList(www.Path());
	ASSERT_TRUE(list);

	const std::vector<std::wstring> expected = {
		L"gamefiles/s1.lvl",
		L"gamefiles/sub/deeper.ddv",
		L"index.html"
	};

	EXPECT_EQ(AsSent(*list), expected);
}


TEST(Upload, UploadSizeCountsTheList)
{
	// The denominator of the bar has to be what the list really
	// holds, or the bar arrives somewhere else than the end
	TempDir www;
	Touch(www.Path(), L"index.html");
	Touch(www.Path() / L"gamefiles", L"s1.lvl");

	const auto list = UploadList(www.Path());
	ASSERT_TRUE(list);
	ASSERT_EQ(list->size(), 2u);

	// Two files of five bytes each
	EXPECT_EQ(UploadSize(www.Path(), *list), 10u);

	// And a name the folder does not hold is not counted, the send
	// below is what fails on it
	const std::vector<std::filesystem::path> lying = { L"gone.dat" };
	EXPECT_EQ(UploadSize(www.Path(), lying), 0u);
}


TEST(Upload, AFolderThatCannotBeReadIsABadSource)
{
	TempDir scratch;
	const std::filesystem::path missing = scratch.Path() / L"no-such-www";

	const auto list = UploadList(missing);

	ASSERT_FALSE(list);
	EXPECT_EQ(list.error(), UploadError::BadSource);
}


TEST(Upload, BuildUrlTellsTheProtocolAndEscapesThePath)
{
	UploadSettings settings;
	settings.host = L"ftp.example.com";

	// The port of the protocol is 21 or 22 and nothing else, which
	// is what the field of the interface shows
	EXPECT_EQ(DefaultPort(UploadProtocol::Ftp), 21);
	EXPECT_EQ(DefaultPort(UploadProtocol::Ftps), 21);
	EXPECT_EQ(DefaultPort(UploadProtocol::Sftp), 22);

	// A port of zero leaves the choice to curl
	settings.port = 0;
	EXPECT_EQ(BuildUrl(settings, L"/www/index.html"),
		"ftp://ftp.example.com/www/index.html");

	// A name holding a space or an accent is escaped part by part,
	// because a URL is not a place for either of them
	EXPECT_EQ(BuildUrl(settings, L"/www/mes fichiers/d\u00e9j\u00e0 vu.bin"),
		"ftp://ftp.example.com/www/mes%20fichiers/d%C3%A9j%C3%A0%20vu.bin");

	// The three protocols, and the port when one was named
	settings.port = 21;
	EXPECT_EQ(BuildUrl(settings, L"/x.dat"),
		"ftp://ftp.example.com:21/x.dat");

	settings.protocol = UploadProtocol::Ftps;
	EXPECT_EQ(BuildUrl(settings, L"/x.dat"),
		"ftp://ftp.example.com:21/x.dat");

	settings.protocol = UploadProtocol::Sftp;
	settings.port = 22;
	EXPECT_EQ(BuildUrl(settings, L"/x.dat"),
		"sftp://ftp.example.com:22/x.dat");
}
