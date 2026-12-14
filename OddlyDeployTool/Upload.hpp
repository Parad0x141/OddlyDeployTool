// Upload.hpp : what leaves for a server.
//
// The deployment writes a www folder and this file pushes it
// somewhere, nothing more. It reads the folder as it is, so the
// two never have to agree on anything but the shape of that
// folder, and it knows nothing about a window: the interface
// calls it from a thread and reads the progress while it works.
//
// curl does the talking, which is what gives the tool its three
// protocols. The folders of the server are made on the way, since
// curl knows how to do that for FTP and SFTP both.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <curl/curl.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "Encoding.hpp" // ToUtf8, the same boundary as everywhere else


namespace OddlyDeployTool
{

	// In the order the checks run: the source folder, then the
	// server, then the files themselves
	enum class UploadError : uint8_t
	{
		BadSource,        // the folder to send cannot be read
		NoConnection,     // the server never answered
		BadLogin,         // the server refused the identity
		BadRemoteFolder,  // the folder on the server will not be made
		TransferFailed,   // one file would not go through
	};


	// The three things a server can be reached with
	enum class UploadProtocol : uint8_t
	{
		Ftp,   // plain, port 21
		Ftps,  // the same, with TLS on top, port 21
		Sftp,  // over SSH, port 22
	};


	// The port that comes with each of the three, so the field of
	// the interface can follow a change of protocol on its own
	constexpr std::uint16_t DefaultPort(UploadProtocol protocol)
	{
		return (protocol == UploadProtocol::Sftp) ? 22 : 21;
	}


	// Where the folder goes, and who is allowed to put it there.
	// The password is a plain value like every other one here and
	// is never written anywhere
	struct UploadSettings
	{
		UploadProtocol protocol = UploadProtocol::Ftp;
		std::wstring host;
		std::uint16_t port = DefaultPort(UploadProtocol::Ftp);
		std::wstring user;
		std::wstring password;

		// The folder on the server, from its root: "/www" or
		// "/public_html/oddly". The files keep the shape they had
		// in the local folder below it
		std::wstring remoteFolder;
	};


	// What a running upload reports while it works. The send runs
	// on its own thread, so both fields are atomics: the worker
	// writes them, the frame only ever reads them
	struct UploadProgress
	{
		std::atomic<std::uintmax_t> bytesDone{ 0 };
		std::atomic<std::uintmax_t> bytesTotal{ 0 };
	};


	struct UploadReport
	{
		std::size_t filesUploaded = 0;

		// What the server does not hold once the send is over: the
		// send answered for these files and a check after it found
		// them gone or cut short. A free host can do that, and no
		// error of the send would ever say so
		std::vector<std::wstring> missing;
	};


	// The two files that only make sense on the machine of the
	// user: a server serves the page its own way and those two are
	// never part of what goes out
	inline constexpr std::array<std::wstring_view, 2> kLocalOnlyFiles = {
		L"run_local_server.py",
		L"run_local_server.bat"
	};

	// A server that is gone must not hold the tool for ever
	inline constexpr long kConnectTimeout = 30;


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
		const std::vector<std::filesystem::path>& list)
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


	// One part of a path, escaped for a URL. curl does the
	// escaping and what it hands back is freed with curl_free and
	// nothing else
	inline std::string EscapePart(const std::string& part)
	{
		char* escaped = curl_easy_escape(nullptr, part.c_str(),
			static_cast<int>(part.size()));

		std::string out = (escaped != nullptr) ? escaped : part;
		curl_free(escaped);

		return out;
	}


	// The URL of one file on the server. The parts of the path are
	// escaped one by one, because a name holding a space or an
	// accent is a name curl would otherwise never find
	inline std::string BuildUrl(const UploadSettings& settings,
		const std::wstring& remotePath)
	{
		std::string url = (settings.protocol == UploadProtocol::Sftp)
			? "sftp://"
			: "ftp://";

		url += ToUtf8(settings.host);

		if (settings.port != 0)
			url += ":" + std::to_string(settings.port);

		std::wstring path = remotePath;

		if (path.empty() || path.front() != L'/')
			path.insert(path.begin(), L'/');

		std::size_t start = 1;

		while (start <= path.size())
		{
			const std::size_t slash = path.find(L'/', start);
			const std::size_t length = (slash == std::wstring::npos)
				? std::wstring::npos
				: slash - start;

			url += "/";
			url += EscapePart(ToUtf8(path.substr(start, length)));

			if (slash == std::wstring::npos)
				break;

			start = slash + 1;
		}

		return url;
	}


	// What a curl error means for the person waiting for the send.
	// The codes are curl's own and the two that carry weight are
	// the login and the folder of the server
	inline UploadError CurlError(CURLcode code)
	{
		switch (code)
		{
		case CURLE_COULDNT_CONNECT:
		case CURLE_COULDNT_RESOLVE_HOST:
		case CURLE_OPERATION_TIMEDOUT:
		case CURLE_SSL_CONNECT_ERROR:
			return UploadError::NoConnection;

		case CURLE_LOGIN_DENIED:
		case CURLE_AUTH_ERROR:
			return UploadError::BadLogin;

		case CURLE_REMOTE_FILE_NOT_FOUND:
		case CURLE_REMOTE_ACCESS_DENIED:
			return UploadError::BadRemoteFolder;

		default:
			return UploadError::TransferFailed;
		}
	}


	// What the two callbacks of curl share: the file being read,
	// the bar to move, and where the count stood when this file
	// started
	struct SendContext
	{
		std::ifstream* in = nullptr;
		UploadProgress* progress = nullptr;
		std::uintmax_t base = 0;
	};


	// What curl asks for when it is ready to take more bytes. A
	// return of zero is the end of the file
	inline std::size_t ReadBlock(char* buffer, std::size_t size,
		std::size_t count, void* userdata)
	{
		SendContext& context = *static_cast<SendContext*>(userdata);

		const std::streamsize wanted = static_cast<std::streamsize>(size * count);
		context.in->read(buffer, wanted);

		return static_cast<std::size_t>(context.in->gcount());
	}


	// What curl says while the bytes travel. The count is that of
	// the file in flight, so the start of it is added back for the
	// bar to mean the whole job. A return that is not zero would
	// cancel the send, and nothing here wants that
	inline int ReportProgress(void* userdata, curl_off_t, curl_off_t,
		curl_off_t, curl_off_t sent)
	{
		SendContext& context = *static_cast<SendContext*>(userdata);

		if (context.progress != nullptr)
			context.progress->bytesDone =
				context.base + static_cast<std::uintmax_t>(sent);

		return 0;
	}


	// The three things every transfer of curl here needs: where it
	// goes, who is asking, and which of the three protocols. curl
	// copies the strings it is handed, so nothing here has to
	// outlive the call
	inline void SetTarget(CURL* curl, const UploadSettings& settings,
		const std::wstring& remote)
	{
		const std::string url = BuildUrl(settings, remote);
		const std::string identity =
			ToUtf8(settings.user) + ":" + ToUtf8(settings.password);

		curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
		curl_easy_setopt(curl, CURLOPT_USERPWD, identity.c_str());
		curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, kConnectTimeout);

		// The plain one stays plain and the secure one asks the
		// server for TLS before anything travels
		if (settings.protocol == UploadProtocol::Ftps)
			curl_easy_setopt(curl, CURLOPT_USE_SSL, CURLUSESSL_ALL);
	}


	// One file, straight from the disk to the server. Everything
	// curl needs to know is set here and nowhere else, and the
	// handle it gets is gone before this function returns. It
	// answers with the size of the file, which is what the caller
	// adds to the count
	inline std::expected<std::uintmax_t, UploadError> UploadFile(
		const UploadSettings& settings,
		const std::filesystem::path& local,
		const std::wstring& remote,
		std::uintmax_t base,
		UploadProgress* progress)
	{
		std::ifstream in(local, std::ios::binary);

		if (!in)
			return std::unexpected(UploadError::BadSource);

		std::error_code err;
		std::uintmax_t size = std::filesystem::file_size(local, err);

		if (err)
			size = 0;

		SendContext context{ &in, progress, base };

		CURL* curl = curl_easy_init();

		if (curl == nullptr)
			return std::unexpected(UploadError::TransferFailed);

		SetTarget(curl, settings, remote);

		curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);

		// The folders of the server are made on the way up, for
		// FTP and SFTP alike
		curl_easy_setopt(curl, CURLOPT_FTP_CREATE_MISSING_DIRS,
			CURLFTP_CREATE_DIR_RETRY);

		curl_easy_setopt(curl, CURLOPT_READFUNCTION, ReadBlock);
		curl_easy_setopt(curl, CURLOPT_READDATA, &context);
		curl_easy_setopt(curl, CURLOPT_INFILESIZE_LARGE,
			static_cast<curl_off_t>(size));

		curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
		curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, ReportProgress);
		curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &context);

		const CURLcode code = curl_easy_perform(curl);

		curl_easy_cleanup(curl);

		if (code != CURLE_OK)
			return std::unexpected(CurlError(code));

		return size;
	}


	// What the server really has, asked about one file at a time.
	// The send answers that the file went out, this answers that
	// it is still there and whole, which is not the same question:
	// a host can take a file and drop it a second later, and no
	// error of the send would ever say so
	inline bool ServerHas(const UploadSettings& settings,
		const std::wstring& remote, std::uintmax_t size)
	{
		CURL* curl = curl_easy_init();

		if (curl == nullptr)
			return false;

		SetTarget(curl, settings, remote);

		// Nothing travels: curl only asks for the size of the file
		curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);

		const CURLcode code = curl_easy_perform(curl);

		curl_off_t found = -1;

		if (code == CURLE_OK)
			curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &found);

		curl_easy_cleanup(curl);

		if (code != CURLE_OK)
			return false;

		// A server that gives no size cannot be called a liar, so
		// only a size it does give is checked
		if (found < 0)
			return true;

		return static_cast<std::uintmax_t>(found) == size;
	}


	// Everything reaching this point has already been through a
	// deployment: the folder holds what it holds and this function
	// sends it. The shape of the folder is rebuilt on the server
	// and each file goes to the path it had locally
	inline std::expected<UploadReport, UploadError> Upload(
		const std::filesystem::path& www,
		const UploadSettings& settings,
		UploadProgress* progress = nullptr)
	{
		// curl wants to be told once that the program starts and
		// once that it is over. A value that is built on the first
		// call does both and cannot be forgotten
		static const struct CurlGuard
		{
			CurlGuard() { curl_global_init(CURL_GLOBAL_DEFAULT); }
			~CurlGuard() { curl_global_cleanup(); }
		} curlGuard;

		const std::expected<std::vector<std::filesystem::path>, UploadError> list =
			UploadList(www);

		if (!list)
			return std::unexpected(list.error());

		if (progress != nullptr)
		{
			progress->bytesDone = 0;
			progress->bytesTotal = UploadSize(www, *list);
		}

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

		UploadReport report{};
		std::uintmax_t sent = 0;

		for (const std::filesystem::path& name : *list)
		{
			const std::wstring remote = root + name.generic_wstring();

			const std::expected<std::uintmax_t, UploadError> one =
				UploadFile(settings, www / name, remote, sent, progress);

			if (!one)
				return std::unexpected(one.error());

			sent += *one;
			report.filesUploaded += 1;
		}

		// The proof, once the send is over: every file is asked
		// about, and the names the server does not have any more
		// come back with the report rather than stay silent
		for (const std::filesystem::path& name : *list)
		{
			std::error_code err;
			const std::uintmax_t size =
				std::filesystem::file_size(www / name, err);

			const std::wstring remote = root + name.generic_wstring();

			if (!ServerHas(settings, remote, err ? 0 : size))
				report.missing.push_back(name.generic_wstring());
		}

		return report;
	}


} // namespace OddlyDeployTool
