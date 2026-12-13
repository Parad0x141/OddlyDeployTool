#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <span>
#include <system_error>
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
	// before anything is written, Overwrite empties the folder
	// first: from the moment the user agrees, www holds this
	// deployment and nothing else
	enum class DeployPolicy : uint8_t
	{
		Refuse,
		Overwrite
	};

	// In the order the checks run: nothing to deploy, then the
	// destination, then the copies themselves, then the manifest
	// that describes them. NoGameFiles comes first because it
	// stops before anything touches the disk
	enum class DeployError : uint8_t
	{
		NoGameFiles,
		DestinationTaken,
		BadDestination,
		CopyFailed,
		ManifestFailed
	};


	struct DeployReport
	{
		std::size_t filesCopied = 0;
	};


	// The folder the deployment lands in: the one an upload step
	// pushes to a server, made by the tool inside the folder the
	// user chose. The folder they chose is never judged and never
	// written to, so it can hold whatever they keep there, and only
	// www is probed, created and filled
	inline constexpr std::wstring_view kUploadFolder = L"www";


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
		const std::filesystem::path& target)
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

			const auto bytes = reader.ReadFile(*it);

			if (!bytes)
				return std::unexpected(DeployError::CopyFailed);

			std::ofstream out(target / name, std::ios::binary);
			out.write(reinterpret_cast<const char*>(bytes->data()),
				static_cast<std::streamsize>(bytes->size()));
			out.close();

			if (!out)
				return std::unexpected(DeployError::CopyFailed);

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
		const std::filesystem::path& target)
	{
		std::size_t written = 0;
		std::error_code err;

		for (const std::wstring_view name : list)
		{
			std::filesystem::copy_file(game.origin / name, target / name,
				std::filesystem::copy_options::overwrite_existing, err);

			if (err)
				return std::unexpected(DeployError::CopyFailed);

			++written;
		}

		return written;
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
	// only copies what it was handed and counts what it wrote
	inline std::expected<DeployReport, DeployError> Deploy(
		const RuntimeSource& runtime,
		const std::vector<GameSource>& games,
		const std::filesystem::path& destination,
		DeployPolicy policy)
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

		const std::expected<DestinationState, std::error_code> probe =
			ProbeDestination(upload);

		if (!probe)
			return std::unexpected(DeployError::BadDestination);

		switch (*probe)
		{
		case DestinationState::Missing:
		{
			std::error_code err;
			std::filesystem::create_directories(upload, err);

			if (err)
				return std::unexpected(DeployError::BadDestination);

			break;
		}

		case DestinationState::Empty:
			break;

		case DestinationState::Occupied:
		{
			if (policy == DeployPolicy::Refuse)
				return std::unexpected(DeployError::DestinationTaken);

			// The user agreed to an occupied folder, so that folder
			// starts over before the first copy. What this really
			// buys is the file the new list no longer holds: an
			// update of the runtime alone would otherwise leave it
			// in place, looking exactly like part of the deployment.
			// A failure here stops the deploy with nothing written
			std::error_code err;
			std::filesystem::remove_all(upload, err);

			if (err)
				return std::unexpected(DeployError::BadDestination);

			std::filesystem::create_directories(upload, err);

			if (err)
				return std::unexpected(DeployError::BadDestination);

			break;
		}

		case DestinationState::NotADirectory:
			return std::unexpected(DeployError::BadDestination);
		}

		DeployReport report{};

		// The nine release files, always, always at the root of www
		{
			std::error_code err;

			for (const std::wstring_view name : kReleaseFiles)
			{
				std::filesystem::copy_file(runtime.origin / name,
					upload / name,
					std::filesystem::copy_options::overwrite_existing, err);

				if (err)
					return std::unexpected(DeployError::CopyFailed);

				report.filesCopied += 1;
			}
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

			const std::filesystem::path gameFolder = upload / folder;

			std::error_code err;
			std::filesystem::create_directories(gameFolder, err);

			if (err)
				return std::unexpected(DeployError::BadDestination);

			// Two transports, one result: the required names ending up
			// in gameFolder. Which one runs is decided by the origin alone
			const auto written = IsImage(game.origin)
				? CopyFromImage(game, list, gameFolder)
				: CopyFromFolder(game, list, gameFolder);

			if (!written)
				return std::unexpected(written.error());

			report.filesCopied += *written;

			// The copy is done, so the folder on disk is the truth:
			// the manifest is written after it, always, and it is
			// the last thing this turn does
			const std::expected<void, DeployError> listed =
				WriteManifest(upload / manifest, gameFolder, list);

			if (!listed)
				return std::unexpected(listed.error());
		}

		return report;
	}


} // namespace OddlyDeployTool