#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <system_error>
#include <vector>

#include "FileChecker.hpp"  // GameSource and RuntimeSource, the validated inputs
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

	enum class DeployPolicy : uint8_t
	{
		Refuse,
		Overwrite
	};

	// In the order the checks run: nothing to deploy, then the
	// destination, then the copies themselves. NoGameFiles comes
	// first because it stops before anything touches the disk
	enum class DeployError : uint8_t
	{
		NoGameFiles,
		DestinationTaken,
		BadDestination,
		CopyFailed
	};


	struct DeployReport
	{
		std::size_t filesCopied = 0;
	};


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

		const std::expected<DestinationState, std::error_code> probe =
			ProbeDestination(destination);

		if (!probe)
			return std::unexpected(DeployError::BadDestination);

		switch (*probe)
		{
		case DestinationState::Missing:
		{
			std::error_code err;
			std::filesystem::create_directories(destination, err);

			if (err)
				return std::unexpected(DeployError::BadDestination);

			break;
		}

		case DestinationState::Empty:
			break;

		case DestinationState::Occupied:
			if (policy == DeployPolicy::Refuse)
				return std::unexpected(DeployError::DestinationTaken);

			break;

		case DestinationState::NotADirectory:
			return std::unexpected(DeployError::BadDestination);
		}

		DeployReport report{};

		// The nine release files, always, always at the root
		{
			std::error_code err;

			for (const std::wstring_view name : kReleaseFiles)
			{
				std::filesystem::copy_file(runtime.origin / name,
					destination / name,
					std::filesystem::copy_options::overwrite_existing, err);

				if (err)
					return std::unexpected(DeployError::CopyFailed);

				report.filesCopied += 1;
			}
		}

		// One turn per chosen game: one turn when the user picked a
		// single game, two when they picked both. The folder and the
		// list both come from the kind, and the list is the required
		// one rather than what the scan happened to see
		for (const GameSource& game : games)
		{
			const bool isOddysee = (game.kind == GameKind::Oddysee);
			const std::wstring_view folder = isOddysee ? L"gamefiles" : L"gamefiles-ae";

			const std::span<const std::wstring_view> list =
				isOddysee ? std::span<const std::wstring_view>(kOddyseeFiles)
				: std::span<const std::wstring_view>(kExoddusFiles);

			const std::filesystem::path target = destination / folder;

			std::error_code err;
			std::filesystem::create_directories(target, err);

			if (err)
				return std::unexpected(DeployError::BadDestination);

			for (const std::wstring_view name : list)
			{
				std::filesystem::copy_file(game.origin / name, target / name,
					std::filesystem::copy_options::overwrite_existing, err);

				if (err)
					return std::unexpected(DeployError::CopyFailed);

				report.filesCopied += 1;
			}
		}

		return report;
	}


} // namespace OddlyDeployTool