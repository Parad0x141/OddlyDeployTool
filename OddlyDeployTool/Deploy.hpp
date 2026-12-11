#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <system_error>


#include "RequiredFiles.hpp"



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

	enum class DeployError : uint8_t
	{

		SourceIncomplete,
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
		
		if (err)
			return std::unexpected(err);

		using type = std::filesystem::file_type;


		switch (fileStatus.type())
		{
		case type::not_found:
			return DestinationState::Missing;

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






} // namespace OddlyDeployTool