// Upload.hpp : what leaves for a FTP server.
//
// The deployment writes a www folder and this file pushes it
// somewhere, nothing more. It reads the folder as it is, so the
// two never have to agree on anything but the shape of that
// folder, and it knows nothing about a window: the interface
// calls it from a thread and reads the progress while it works.
//
// wininet is in Windows and needs no dependency, which is why the
// line that links it travels here rather than in the project.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <wininet.h> // InternetOpenW, InternetConnectW and the FTP calls

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// InternetOpenW and the rest of wininet live in wininet.lib
#pragma comment(lib, "wininet.lib")


namespace OddlyDeployTool
{

	// In the order the checks run: the source folder, the
	// connection to the server, the folders on that server, then
	// the files themselves
	enum class UploadError : uint8_t
	{
		BadSource,        // the folder to send cannot be read
		NoConnection,     // the server never answered
		BadLogin,         // the server refused the identity
		BadRemoteFolder,  // the folder on the server will not be made
		TransferFailed,   // one file would not go through
	};


	// Where the folder goes, and who is allowed to put it there.
	// The password is a plain value like every other one here and
	// is never written anywhere
	struct UploadSettings
	{
		std::wstring host;
		std::uint16_t port = 21;
		std::wstring user;
		std::wstring password;

		// The folder on the server, from its root: "/www" or
		// "/public_html/oddly". The files keep the shape they had
		// in the local folder below it
		std::wstring remoteFolder;
	};


	// What a running upload reports while it works. The copies run
	// on their own thread, so both fields are atomics: the worker
	// writes them, the frame only ever reads them
	struct UploadProgress
	{
		std::atomic<std::uintmax_t> bytesDone{ 0 };
		std::atomic<std::uintmax_t> bytesTotal{ 0 };
	};


	struct UploadReport
	{
		std::size_t filesUploaded = 0;
	};


	// The two files that only make sense on the machine of the
	// user: a server serves the page its own way and those two are
	// never part of what goes out
	inline constexpr std::array<std::wstring_view, 2> kLocalOnlyFiles = {
		L"run_local_server.py",
		L"run_local_server.bat"
	};

	// How much is asked of the network at a time. A game file is
	// tens of megabytes and none of them has to exist in memory
	inline constexpr std::uint32_t kBlockSize = 1024 * 1024;

	// A server that is gone must not hold the tool for ever
	inline constexpr DWORD kTimeoutMs = 15000;


	// Every file of the folder, with the path it sits at, so the
	// upload can rebuild the same shape on the server. A subfolder
	// is entered and the two local scripts are stepped over
	inline std::expected<std::vector<std::filesystem::path>, UploadError> UploadList(
		const std::filesystem::path& www)
	{
		std::vector<std::filesystem::path> list;

		std::error_code err;
		std::filesystem::recursive_directory_iterator it(www,
			std::filesystem::directory_options::skip_permission_denied, err);

		if (err)
			return std::unexpected(UploadError::BadSource);

		const std::filesystem::recursive_directory_iterator end{};

		while (it != end)
		{
			const bool isRegularFile = it->is_regular_file(err);

			if (err)
				return std::unexpected(UploadError::BadSource);

			if (isRegularFile)
			{
				const std::wstring name = it->path().filename().wstring();

				const bool localOnly = std::any_of(
					kLocalOnlyFiles.begin(), kLocalOnlyFiles.end(),
					[&name](std::wstring_view one) { return one == name; });

				if (!localOnly)
					list.push_back(it->path().lexically_relative(www));
			}

			it.increment(err);

			if (err)
				return std::unexpected(UploadError::BadSource);
		}

		return list;
	}


	// The bytes the list is about to ask the network for. A name
	// that cannot be measured is left out of the total: the send
	// further down is the thing that decides whether it is there
	inline std::uintmax_t UploadSize(const std::filesystem::path& www,
		const std::span<const std::filesystem::path>& list)
	{
		std::uintmax_t total = 0;

		for (const std::filesystem::path& name : list)
		{
			std::error_code err;
			const std::uintmax_t bytes = std::filesystem::file_size(www / name, err);

			if (!err)
				total += bytes;
		}

		return total;
	}


	// The two handles a FTP connection is made of, closed in the
	// order they were opened. This is the only place in the file
	// that knows what a HINTERNET is
	struct FtpLink
	{
		HINTERNET session = nullptr;
		HINTERNET link = nullptr;

		FtpLink() = default;

		FtpLink(const FtpLink&) = delete;
		FtpLink& operator=(const FtpLink&) = delete;

		~FtpLink() { Close(); }


		void Close()
		{
			if (link != nullptr)
			{
				InternetCloseHandle(link);
				link = nullptr;
			}

			if (session != nullptr)
			{
				InternetCloseHandle(session);
				session = nullptr;
			}
		}
	};


	// The connection, opened into the link it is handed. A failure
	// leaves that link closed, so the caller never has to clean up
	// after a connection that did not happen
	inline std::expected<void, UploadError> OpenFtp(
		const UploadSettings& settings, FtpLink& link)
	{
		link.session = InternetOpenW(L"OddlyDeployTool",
			INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);

		if (link.session == nullptr)
			return std::unexpected(UploadError::NoConnection);

		// The buffer of InternetSetOptionW is not const, so the
		// delay is a plain value of its own
		DWORD timeout = kTimeoutMs;
		InternetSetOptionW(link.session, INTERNET_OPTION_CONNECT_TIMEOUT,
			&timeout, sizeof(timeout));
		InternetSetOptionW(link.session, INTERNET_OPTION_SEND_TIMEOUT,
			&timeout, sizeof(timeout));
		InternetSetOptionW(link.session, INTERNET_OPTION_RECEIVE_TIMEOUT,
			&timeout, sizeof(timeout));

		// Passive, because that is the one that works behind a
		// router, and binary, because a wasm file that travels as
		// text is a dead file
		link.link = InternetConnectW(link.session, settings.host.c_str(),
			settings.port, settings.user.c_str(), settings.password.c_str(),
			INTERNET_SERVICE_FTP, INTERNET_FLAG_PASSIVE, 0);

		if (link.link == nullptr)
		{
			return std::unexpected(GetLastError() == ERROR_INTERNET_LOGIN_FAILURE
				? UploadError::BadLogin
				: UploadError::NoConnection);
		}

		return {};
	}


	// The folder on the server, made level by level. Entering a
	// level proves it is there, so the create is only asked for
	// when the enter failed, and a level that already exists is
	// never an error
	inline std::expected<void, UploadError> EnsureDirectory(
		const FtpLink& link, const std::wstring& remotePath)
	{
		std::wstring level;

		std::size_t start = 0;

		while (start < remotePath.size())
		{
			const std::size_t slash = remotePath.find(L'/', start);
			const std::size_t length = (slash == std::wstring::npos)
				? std::wstring::npos
				: slash - start;

			const std::wstring part = remotePath.substr(start, length);

			if (!part.empty())
			{
				level += L"/" + part;

				if (!FtpSetCurrentDirectoryW(link.link, level.c_str()))
				{
					FtpCreateDirectoryW(link.link, level.c_str());

					if (!FtpSetCurrentDirectoryW(link.link, level.c_str()))
						return std::unexpected(UploadError::BadRemoteFolder);
				}
			}

			if (slash == std::wstring::npos)
				break;

			start = slash + 1;
		}

		return {};
	}


	// One file, in blocks, straight from the disk to the server.
	// The counter moves with what the network really took and not
	// with what was asked of it, because the two are not always
	// the same
	inline std::expected<void, UploadError> UploadFile(const FtpLink& link,
		const std::filesystem::path& local,
		const std::wstring& remote,
		UploadProgress* progress)
	{
		HINTERNET file = FtpOpenFileW(link.link, remote.c_str(),
			GENERIC_WRITE, FTP_TRANSFER_TYPE_BINARY, 0);

		if (file == nullptr)
			return std::unexpected(UploadError::TransferFailed);

		std::ifstream in(local, std::ios::binary);
		std::vector<char> block(kBlockSize);

		bool failed = !in;

		while (!failed)
		{
			in.read(block.data(), static_cast<std::streamsize>(block.size()));
			const std::streamsize got = in.gcount();

			if (got <= 0)
				break;

			std::streamsize sent = 0;

			while (sent < got)
			{
				DWORD written = 0;

				if (!InternetWriteFile(file, block.data() + sent,
					static_cast<DWORD>(got - sent), &written))
				{
					failed = true;
					break;
				}

				if (written == 0)
				{
					failed = true;
					break;
				}

				sent += written;

				if (progress != nullptr)
					progress->bytesDone += written;
			}
		}

		// Checked after the close and not before: the server only
		// has the file once the handle is gone, and a send that
		// died at the very end is still a failed send
		if (!InternetCloseHandle(file))
			failed = true;

		if (failed)
			return std::unexpected(UploadError::TransferFailed);

		return {};
	}


	// Everything reaching this point has already been through a
	// deployment: the folder holds what it holds and this function
	// sends it. The folders of the server are made as the walk
	// meets them and each file goes to the path it had locally
	inline std::expected<UploadReport, UploadError> Upload(
		const std::filesystem::path& www,
		const UploadSettings& settings,
		UploadProgress* progress = nullptr)
	{
		const std::expected<std::vector<std::filesystem::path>, UploadError> list =
			UploadList(www);

		if (!list)
			return std::unexpected(list.error());

		if (progress != nullptr)
		{
			progress->bytesDone = 0;
			progress->bytesTotal = UploadSize(www, *list);
		}

		FtpLink link;

		const std::expected<void, UploadError> open = OpenFtp(settings, link);

		if (!open)
			return std::unexpected(open.error());

		UploadReport report{};
		std::wstring lastFolder;

		// The paths of the server are absolute from its root, so
		// whatever was typed becomes one: "/www", "www" and "/www/"
		// all mean the same folder there
		std::wstring root = settings.remoteFolder;

		while (!root.empty() && root.back() == L'/')
			root.pop_back();

		if (root.empty())
			root = L"/";
		else if (root.front() != L'/')
			root.insert(root.begin(), L'/');

		if (root.back() != L'/')
			root.push_back(L'/');

		for (const std::filesystem::path& name : *list)
		{
			const std::wstring remote = root + name.generic_wstring();

			const std::wstring folder =
				remote.substr(0, remote.find_last_of(L'/'));

			// The walk can jump from one folder to another, so the
			// folder is made when it changes and not before every
			// single file
			if (folder != lastFolder)
			{
				const std::expected<void, UploadError> made =
					EnsureDirectory(link, folder);

				if (!made)
					return std::unexpected(made.error());

				lastFolder = folder;
			}

			const std::expected<void, UploadError> sent =
				UploadFile(link, www / name, remote, progress);

			if (!sent)
				return std::unexpected(sent.error());

			report.filesUploaded += 1;
		}

		return report;
	}


} // namespace OddlyDeployTool
