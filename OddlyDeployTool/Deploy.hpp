#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

#include "FileChecker.hpp"  // GameSource and RuntimeSource, the validated inputs
#include "ISOReader.hpp"    // ISOReader, for a source that came in as an image
#include "Manifest.hpp"     // BuildManifest, the file the page fetches
#include "RequiredFiles.hpp" // The three lists: release, Oddysee, Exoddus


namespace OddlyDeployTool
{

	enum class DestinationState : uint8_t
	{
		Missing,
		Empty,
		Occupied,
		NotADirectory,
	};

	// The two answers to an occupied www folder. Refuse stops
	// before anything is written, Overwrite replaces the folder
	// only once the new one is complete: from the moment the user
	// agrees, www holds this deployment and nothing else, and it
	// is never half of it
	enum class DeployPolicy : uint8_t
	{
		Refuse,
		Overwrite
	};

	// In the order the checks run: nothing to deploy, then the
	// destination, then the room left on the drive, then the copies
	// themselves, then the manifest that describes them, then the
	// swap that puts them in place. NoGameFiles comes first because
	// it stops before anything touches the disk
	enum class DeployError : uint8_t
	{
		NoGameFiles,
		DestinationTaken,
		BadDestination,
		NotEnoughSpace,
		CopyFailed,
		ManifestFailed
	};


	struct DeployReport
	{
		std::size_t filesCopied = 0;
	};


	// What a running deployment reports while it works, so the
	// window can draw a bar instead of looking stuck. The copies
	// run on their own thread, so both fields are atomics: the
	// worker writes them, the frame only ever reads them
	struct DeployProgress
	{
		std::atomic<std::uintmax_t> bytesDone{ 0 };
		std::atomic<std::uintmax_t> bytesTotal{ 0 };
	};


	// The folder the deployment lands in: the one an upload step
	// pushes to a server, made by the tool inside the folder the
	// user chose. The folder they chose is never judged and never
	// written to, so it can hold whatever they keep there, and only
	// www is probed, created and filled
	inline constexpr std::wstring_view kUploadFolder = L"www";

	// The two folders a deployment passes through beside www. The
	// staging folder is where everything is written first, so a copy
	// that dies halfway leaves the www that was there exactly as it
	// was, and the retired folder is the old www waiting out the
	// swap: it is renamed away before the new one appears and it is
	// never left behind, whatever happens after that
	inline constexpr std::wstring_view kStagingFolder = L"www.tmp";
	inline constexpr std::wstring_view kRetiredFolder = L"www.old";


	inline std::expected<DestinationState, std::error_code> ProbeDestination(const std::filesystem::path& destination)
	{
		std::error_code err{};

		const std::filesystem::file_status fileStatus = std::filesystem::symlink_status(destination, err);

		using type = std::filesystem::file_type;

		// not_found is the answer being looked for and not a failure.
		// On Windows symlink_status sets err for a path that does not
		// exist yet, so the type has to be read before err is, or the
		// Missing branch below never runs
		if (fileStatus.type() == type::not_found)
			return DestinationState::Missing;

		if (err)
			return std::unexpected(err);


		switch (fileStatus.type())
		{
		case type::directory:
		{
			const bool isEmpty = std::filesystem::is_empty(destination, err);

			if (err)
				return std::unexpected(err);

			return isEmpty ? DestinationState::Empty : DestinationState::Occupied;

		}

		// A file, a symlink, a junction: never a place to drop a release
		default:
			return DestinationState::NotADirectory;

		}

	}

	// Which transport a source came in by, decided by extension the
	// same way the file picker filters. A folder source has a
	// directory for an origin, an image source a file ending in .iso,
	// and neither can be mistaken for the other on disk
	inline bool IsImage(const std::filesystem::path& origin)
	{
		std::wstring extension = origin.extension().wstring();
		ToLowerInPlace(extension);

		return extension == L".iso";
	}


	// One chosen game written out of an image: the image is opened
	// once, its names folded once, then every required entry is read
	// back and written. Only names from the required list are looked
	// up, so whatever else the image carries, AbeWin.exe and Auto.exe
	// among them, stays on the disc. Returns how many files were
	// written, or the first thing that went wrong
	inline std::expected<std::size_t, DeployError> CopyFromImage(
		const GameSource& game,
		const std::span<const std::wstring_view>& list,
		const std::filesystem::path& target,
		DeployProgress* progress)
	{
		ISOReader reader(game.origin);

		if (!reader.IsOpen())
			return std::unexpected(DeployError::CopyFailed);

		auto entries = reader.ListFiles();

		if (!entries)
			return std::unexpected(DeployError::CopyFailed);

		// The required list is lowercase, so the image names are
		// folded once here rather than once per lookup
		for (IsoEntry& entry : *entries)
			ToLowerInPlace(entry.name);

		std::size_t written = 0;

		for (const std::wstring_view name : list)
		{
			const auto it = std::find_if(entries->begin(), entries->end(),
				[&name](const IsoEntry& entry) { return name == entry.name; });

			if (it == entries->end())
				return std::unexpected(DeployError::CopyFailed);

			// The image is read in blocks straight into the file, so
			// no copy of a game file is ever held in memory here
			std::ofstream out(target / name, std::ios::binary);
			const std::expected<void, std::error_code> read =
				reader.ReadFile(*it, out);
			out.close();

			if (!read || !out)
				return std::unexpected(DeployError::CopyFailed);

			// The directory already said how big the entry is, so
			// the bar moves without asking the disk anything
			if (progress != nullptr)
				progress->bytesDone += it->record.size;

			++written;
		}

		return written;
	}


	// Every name of the list, copied from wherever the map says it
	// sits and landed in the target under its own name. The map is
	// what one walk of a folder produced, so a source that nests
	// its files copies exactly like one that keeps them at the top,
	// and the copy is always flat because that is the only shape
	// the page can download
	inline std::expected<std::size_t, DeployError> CopyLocated(
		const std::unordered_map<std::wstring, std::filesystem::path>& located,
		const std::span<const std::wstring_view>& list,
		const std::filesystem::path& target,
		DeployProgress* progress)
	{
		std::size_t written = 0;

		for (const std::wstring_view name : list)
		{
			const auto it = located.find(std::wstring(name));

			if (it == located.end())
				return std::unexpected(DeployError::CopyFailed);

			std::error_code err;
			std::filesystem::copy_file(it->second, target / name,
				std::filesystem::copy_options::overwrite_existing, err);

			if (err)
				return std::unexpected(DeployError::CopyFailed);

			// The size of the file that just landed. A size that
			// cannot be read is not a failed deployment, it is only
			// a bar that does not move for this one file
			if (progress != nullptr)
			{
				std::error_code sizeErr;
				const std::uintmax_t bytes =
					std::filesystem::file_size(target / name, sizeErr);

				if (!sizeErr)
					progress->bytesDone += bytes;
			}

			++written;
		}

		return written;
	}


	// One chosen game written out of a folder, with the same face
	// as CopyFromImage: the required list, a target folder, a count
	// of what went in, or the first thing that went wrong. Two
	// transports, one shape, which is what lets the loop below have
	// no continue in it and therefore nothing to forget after it
	inline std::expected<std::size_t, DeployError> CopyFromFolder(
		const GameSource& game,
		const std::span<const std::wstring_view>& list,
		const std::filesystem::path& target,
		DeployProgress* progress)
	{
		return CopyLocated(LocateFiles(game.origin), list, target, progress);
	}


	// The bytes a list of names takes out of a folder, measured on
	// the files where that folder actually keeps them, which for a
	// store can be one level down. A name the folder does not hold
	// is left out of the total: the copy further down is the thing
	// that decides whether it is there, and it fails on it anyway
	inline std::uintmax_t FolderSize(const std::filesystem::path& folder,
		const std::span<const std::wstring_view>& list)
	{
		const std::unordered_map<std::wstring, std::filesystem::path> located =
			LocateFiles(folder);

		std::uintmax_t total = 0;

		for (const std::wstring_view name : list)
		{
			const auto it = located.find(std::wstring(name));

			if (it == located.end())
				continue;

			std::error_code err;
			const std::uintmax_t bytes =
				std::filesystem::file_size(it->second, err);

			if (!err)
				total += bytes;
		}

		return total;
	}


	// The same total for a source that came in as an image: the
	// required names are looked up in the directory once more, so
	// the drive can be measured before anything is written rather
	// than after half of it
	inline std::uintmax_t ImageSize(const GameSource& game,
		const std::span<const std::wstring_view>& list)
	{
		ISOReader reader(game.origin);

		if (!reader.IsOpen())
			return 0;

		auto entries = reader.ListFiles();

		if (!entries)
			return 0;

		for (IsoEntry& entry : *entries)
			ToLowerInPlace(entry.name);

		std::uintmax_t total = 0;

		for (const std::wstring_view name : list)
		{
			const auto it = std::find_if(entries->begin(), entries->end(),
				[name](const IsoEntry& entry) { return name == entry.name; });

			if (it != entries->end())
				total += it->record.size;
		}

		return total;
	}


	// The bytes this deployment will put on the drive: the nine
	// release files and the required list of every chosen game. It
	// is measured on the sources, which is the only place that
	// knows what the copy is about to ask the disk for
	inline std::uintmax_t DeploymentSize(const RuntimeSource& runtime,
		const std::vector<GameSource>& games)
	{
		std::uintmax_t total = FolderSize(runtime.origin, kReleaseFiles);

		for (const GameSource& game : games)
		{
			const bool isOddysee = (game.kind == GameKind::Oddysee);
			const std::span<const std::wstring_view> list =
				isOddysee ? std::span<const std::wstring_view>(kOddyseeFiles)
				: std::span<const std::wstring_view>(kExoddusFiles);

			total += IsImage(game.origin)
				? ImageSize(game, list)
				: FolderSize(game.origin, list);
		}

		return total;
	}


	// The manifest of the folder that was just filled. The sizes are
	// read back from the copies on disk rather than taken from the
	// transport that wrote them, because the folder is the only
	// thing the page will ever download and the two must agree. The
	// base is the folder's own name with a trailing slash, so the
	// path the page builds cannot drift from the folder beside it
	inline std::expected<void, DeployError> WriteManifest(
		const std::filesystem::path& target,
		const std::filesystem::path& gameFolder,
		const std::span<const std::wstring_view>& list)
	{
		std::vector<ManifestEntry> entries;
		entries.reserve(list.size());

		for (const std::wstring_view name : list)
		{
			std::error_code err;
			const std::uintmax_t bytes =
				std::filesystem::file_size(gameFolder / name, err);

			if (err)
				return std::unexpected(DeployError::ManifestFailed);

			entries.push_back({ name, static_cast<std::uint64_t>(bytes) });
		}

		const std::string json = BuildManifest(
			ToUtf8(gameFolder.filename().wstring()) + "/", entries);

		std::ofstream out(target, std::ios::binary);
		out.write(json.data(), static_cast<std::streamsize>(json.size()));
		out.close();

		// Checked after the close, not after the write: a buffer
		// that fails to reach the disk only says so when it is
		// emptied, and a manifest nobody can read is a broken page
		if (!out)
			return std::unexpected(DeployError::ManifestFailed);

		return {};
	}


	// Everything reaching this point has already been validated: the
	// runtime holds its nine files and every game in the list holds
	// its complete set. Nothing here rechecks any of it, the function
	// only copies what it was handed and counts what it wrote. It
	// writes into the folder it is handed and never into www, which
	// is what makes the swap below possible: a failure in here costs
	// a staging folder and nothing the user had
	inline std::expected<DeployReport, DeployError> FillFolder(
		const RuntimeSource& runtime,
		const std::vector<GameSource>& games,
		const std::filesystem::path& target,
		DeployProgress* progress)
	{
		DeployReport report{};

		// The nine release files, always, always at the root, and
		// found the same way the game files below are: wherever the
		// folder keeps them
		{
			const std::expected<std::size_t, DeployError> written = CopyLocated(
				LocateFiles(runtime.origin), kReleaseFiles, target, progress);

			if (!written)
				return std::unexpected(written.error());

			report.filesCopied += *written;
		}

		// One turn per chosen game: one turn when the user picked a
		// single game, two when they picked both. The folder, the
		// manifest and the list all come from the kind, and the list
		// is the required one rather than what the scan happened to
		// see. Nothing in this body can be skipped: the copy runs,
		// then the manifest that describes it
		for (const GameSource& game : games)
		{
			const bool isOddysee = (game.kind == GameKind::Oddysee);
			const std::wstring_view folder = isOddysee ? L"gamefiles" : L"gamefiles-ae";
			const std::wstring_view manifest =
				isOddysee ? kOddyseeManifest : kExoddusManifest;

			const std::span<const std::wstring_view> list =
				isOddysee ? std::span<const std::wstring_view>(kOddyseeFiles)
				: std::span<const std::wstring_view>(kExoddusFiles);

			const std::filesystem::path gameFolder = target / folder;

			std::error_code err;
			std::filesystem::create_directories(gameFolder, err);

			if (err)
				return std::unexpected(DeployError::BadDestination);

			// Two transports, one result: the required names ending up
			// in gameFolder. Which one runs is decided by the origin alone
			const auto written = IsImage(game.origin)
				? CopyFromImage(game, list, gameFolder, progress)
				: CopyFromFolder(game, list, gameFolder, progress);

			if (!written)
				return std::unexpected(written.error());

			report.filesCopied += *written;

			// The copy is done, so the folder on disk is the truth:
			// the manifest is written after it, always, and it is
			// the last thing this turn does
			const std::expected<void, DeployError> listed =
				WriteManifest(target / manifest, gameFolder, list);

			if (!listed)
				return std::unexpected(listed.error());
		}

		return report;
	}


	// Everything goes into the staging folder first and www only ever
	// receives a finished result by rename, so the www the user has
	// is either the one they had before or this deployment whole.
	// Nothing in between is ever shown to them
	inline std::expected<DeployReport, DeployError> Deploy(
		const RuntimeSource& runtime,
		const std::vector<GameSource>& games,
		const std::filesystem::path& destination,
		DeployPolicy policy,
		DeployProgress* progress = nullptr)
	{
		// Nothing to deploy stops before anything touches the disk:
		// the destination is not probed, not created, not even looked
		// at. An empty vector is a tool that has nothing to offer
		if (games.empty())
			return std::unexpected(DeployError::NoGameFiles);

		// Everything goes into the www folder and it is that folder
		// alone which is judged and made. The folder the user chose
		// is left alone, which is what lets it hold their own files
		const std::filesystem::path upload = destination / kUploadFolder;
		const std::filesystem::path staging = destination / kStagingFolder;
		const std::filesystem::path retired = destination / kRetiredFolder;

		const std::expected<DestinationState, std::error_code> probe =
			ProbeDestination(upload);

		if (!probe)
			return std::unexpected(DeployError::BadDestination);

		// Refuse answers before anything is made: no staging folder,
		// no removal, the www that is there stays as it is
		if (*probe == DestinationState::Occupied && policy == DeployPolicy::Refuse)
			return std::unexpected(DeployError::DestinationTaken);

		if (*probe == DestinationState::NotADirectory)
			return std::unexpected(DeployError::BadDestination);

		// What the copies are about to ask the drive for, measured
		// once and used twice: the bar needs a denominator from its
		// first frame, and the check further down needs the same
		// number rather than one of its own
		const std::uintmax_t needed = DeploymentSize(runtime, games);

		if (progress != nullptr)
		{
			progress->bytesDone = 0;
			progress->bytesTotal = needed;
		}

		// The staging folder starts empty, whatever a run that died
		// left in it. Making it is also what makes the destination
		// folder itself, when the user picked one they do not have
		// yet
		{
			std::error_code err;
			std::filesystem::remove_all(staging, err);

			std::filesystem::create_directories(staging, err);

			if (err)
				return std::unexpected(DeployError::BadDestination);
		}

		// The drive, measured before the first copy rather than in
		// the middle of it: a deployment that cannot fit says so
		// and takes its staging folder with it, instead of filling
		// the drive halfway through and failing on the last file
		{
			std::error_code spaceErr;
			const std::filesystem::space_info space =
				std::filesystem::space(staging, spaceErr);

			if (!spaceErr && space.available < needed)
			{
				std::error_code err;
				std::filesystem::remove_all(staging, err);

				return std::unexpected(DeployError::NotEnoughSpace);
			}
		}

		const std::expected<DeployReport, DeployError> filled =
			FillFolder(runtime, games, staging, progress);

		if (!filled)
		{
			// www was never opened, so the staging folder is the
			// only thing this run wrote and it goes now
			std::error_code err;
			std::filesystem::remove_all(staging, err);

			return std::unexpected(filled.error());
		}

		// The swap. The old www is moved aside first, so a failure
		// on the next line puts it back rather than leaving the user
		// with none at all. The staging folder is only ever renamed
		// away, never emptied, so it cannot half arrive in www
		const bool hadUpload = (*probe != DestinationState::Missing);

		if (hadUpload)
		{
			// A retired folder from a run that died mid swap has no
			// value left: the new www is the truth from here
			std::error_code err;
			std::filesystem::remove_all(retired, err);

			std::filesystem::rename(upload, retired, err);

			if (err)
			{
				std::filesystem::remove_all(staging, err);
				return std::unexpected(DeployError::BadDestination);
			}
		}

		{
			std::error_code err;
			std::filesystem::rename(staging, upload, err);

			if (err)
			{
				// Put back exactly what was there before this run
				if (hadUpload)
				{
					std::error_code back;
					std::filesystem::rename(retired, upload, back);
				}

				std::filesystem::remove_all(staging, err);
				return std::unexpected(DeployError::BadDestination);
			}
		}

		if (hadUpload)
		{
			// The new www is in place, so the old one is only space.
			// A failure here is not a failed deployment and is not
			// reported as one: the next run retires it before the
			// next swap
			std::error_code err;
			std::filesystem::remove_all(retired, err);
		}

		return *filled;
	}


} // namespace OddlyDeployTool