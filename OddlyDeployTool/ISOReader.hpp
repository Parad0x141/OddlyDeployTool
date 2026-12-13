#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace OddlyDeployTool
{

	// Where a chunk of data lives inside the image
	struct IsoRecord
	{
		std::uint32_t lba = 0;
		std::uint32_t size = 0;
	};

	// One file of the image, subdirectories included
	struct IsoEntry
	{
		std::wstring name;
		IsoRecord record;
	};

	// Minimal ISO9660 + Joliet reader: list the files of a CD image and
	// read them back, nothing is cached. Names come exactly as the image
	// stores them, the caller folds their case, like FileChecker does.
	// Pretty much the exact match of the one from the loader.
	class ISOReader
	{
	public:


		explicit ISOReader(const std::filesystem::path& isoPath)
			: m_stream(isoPath, std::ios::binary)
		{
			if (auto root = FindRoot())
				m_root = *root;
		}


		// No copy, the stream is the resource
		ISOReader(const ISOReader&) = delete;
		ISOReader& operator=(const ISOReader&) = delete;


		// The image opened and a root directory record was found
		bool IsOpen() const
		{
			return m_stream.is_open() && m_root.lba != 0;
		}


		// Every file of the image, subdirectories included
		std::expected<std::vector<IsoEntry>, std::error_code> ListFiles()
		{
			if (!IsOpen())
				return std::unexpected(
					std::make_error_code(std::errc::no_such_file_or_directory));

			std::vector<IsoEntry> entries;
			auto walked = WalkDirectory(m_root, entries, 0);
			if (!walked)
				return std::unexpected(walked.error());

			return entries;
		}


		// The bytes of one entry, handed to out as they come off the
		// image rather than gathered first: a file the size of
		// Exoddus' sounds.dat never has to exist in memory, once or
		// twice, for the copy to happen
		std::expected<void, std::error_code> ReadFile(
			const IsoEntry& entry, std::ostream& out)
		{
			std::uint64_t offset =
				static_cast<std::uint64_t>(entry.record.lba) * kSectorSize;
			std::uint32_t left = entry.record.size;

			while (left > 0)
			{
				const std::uint32_t block =
					(left < kBlockSize) ? left : kBlockSize;

				const auto bytes = ReadRange(offset, block);

				if (!bytes)
					return std::unexpected(bytes.error());

				out.write(reinterpret_cast<const char*>(bytes->data()),
					static_cast<std::streamsize>(bytes->size()));

				if (!out)
					return std::unexpected(
						std::make_error_code(std::errc::io_error));

				offset += block;
				left -= block;
			}

			return {};
		}


	private:


		static constexpr std::uint32_t kSectorSize = 2048;
		static constexpr std::uint32_t kBlockSize = 1024 * 1024;
		static constexpr int kMaxDepth = 8;


		// Read length bytes at byte offset (offset = lba * 2048)
		std::expected<std::vector<std::byte>, std::error_code> ReadRange(
			std::uint64_t offset, std::uint32_t length)
		{
			if (length == 0)
				return std::vector<std::byte>{};

			std::vector<std::byte> buffer(length);

			m_stream.clear(); // a previous short read left eofbit set
			m_stream.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
			if (!m_stream)
				return std::unexpected(std::make_error_code(std::errc::io_error));

			m_stream.read(reinterpret_cast<char*>(buffer.data()),
				static_cast<std::streamsize>(length));
			if (m_stream.gcount() != static_cast<std::streamsize>(length))
				return std::unexpected(std::make_error_code(std::errc::io_error));

			return buffer;
		}



		std::expected<IsoRecord, std::error_code> FindRoot()
		{
			bool found = false;
			IsoRecord root{};

			for (std::uint32_t sector = 16; sector < 32; ++sector)
			{
				auto descriptor = ReadRange(static_cast<std::uint64_t>(sector) * kSectorSize,
					kSectorSize);
				if (!descriptor)
					return std::unexpected(descriptor.error());

				const std::byte* d = descriptor->data();

				//  "CD001" magic who lives at bytes 1 to 5
				if (std::to_integer<unsigned char>(d[1]) != 'C' ||
					std::to_integer<unsigned char>(d[2]) != 'D' ||
					std::to_integer<unsigned char>(d[3]) != '0' ||
					std::to_integer<unsigned char>(d[4]) != '0' ||
					std::to_integer<unsigned char>(d[5]) != '1')
					break;

				const auto type = std::to_integer<unsigned char>(d[0]);

				if (type == 255)
					break; // is a terminator

				if (type == 2 && IsJoliet(d))
				{
					// Joliet beats the standard descriptor, nothing that
					// follows it can do better
					m_joliet = true;
					return ParseRootRecord(d);
				}

				if (type == 1 && !found)
				{
					// The standard descriptor, good enough until a Joliet
					// one shows up further down the set
					root = ParseRootRecord(d);
					found = true;
				}
			}

			if (!found)
				return std::unexpected(
					std::make_error_code(std::errc::invalid_argument)); // not an ISO9660 image

			return root;
		}


		// A Joliet supplementary descriptor announces itself with one of
		// three escape sequences at bytes 88 to 90
		static bool IsJoliet(const std::byte* descriptor)
		{
			const std::string_view sequences[] = { "%/@", "%/C", "%/E" };
			const std::string_view first(reinterpret_cast<const char*>(descriptor + 88), 3);

			for (const auto& sequence : sequences)
				if (first == sequence)
					return true;

			return false;
		}


		// The root directory record at byte 156 of any volume descriptor:
		// LBA at +2, data length at +10, both little endian halves of
		// their double endian fields
		static IsoRecord ParseRootRecord(const std::byte* descriptor)
		{
			IsoRecord root;
			root.lba = ReadLE32(descriptor + 156 + 2);
			root.size = ReadLE32(descriptor + 156 + 10);
			return root;
		}


		// The little endian half of a double endian 32 bit field
		static std::uint32_t ReadLE32(const std::byte* p)
		{
			const auto at = [p](std::size_t i) -> std::uint32_t {
				return std::to_integer<unsigned char>(p[i]);
				};
			return at(0) | (at(1) << 8) | (at(2) << 16) | (at(3) << 24);
		}


		// read one directory and append every file it holds,
		// recursing into its subdirectories
		std::expected<void, std::error_code> WalkDirectory(
			const IsoRecord& directory, std::vector<IsoEntry>& out, int depth)
		{
			if (depth > kMaxDepth)
				return {}; // Corrupted image, protect again recursion

			auto data = ReadRange(static_cast<std::uint64_t>(directory.lba) * kSectorSize,
				directory.size);
			if (!data)
				return std::unexpected(data.error());

			const std::vector<std::byte>& bytes = *data;
			std::size_t offset = 0;

			while (offset < bytes.size())
			{
				const auto recordLength = std::to_integer<unsigned char>(bytes[offset]);

				if (recordLength == 0)
				{
					// The last record of a sector is padded: jump to the next one
					offset = ((offset / kSectorSize) + 1) * kSectorSize;
					continue;
				}

				if (static_cast<std::size_t>(recordLength) > bytes.size() - offset)
					return std::unexpected(
						std::make_error_code(std::errc::protocol_error));

				const std::byte* record = bytes.data() + offset;

				if (recordLength < 33)
					return std::unexpected(
						std::make_error_code(std::errc::protocol_error));

				const auto nameLength = std::to_integer<unsigned char>(record[32]);

				if (static_cast<std::size_t>(recordLength) < 33 + nameLength)
					return std::unexpected(
						std::make_error_code(std::errc::protocol_error));

				// "." and ".." point at this directory and its parent,
				// wwe don't want to run around in circles
				const bool isDot = nameLength == 1 &&
					(std::to_integer<unsigned char>(record[33]) == 0 ||
						std::to_integer<unsigned char>(record[33]) == 1);

				if (!isDot)
				{
					IsoEntry entry;
					entry.name = DecodeName(record + 33, nameLength, m_joliet);
					entry.record.lba = ReadLE32(record + 2);
					entry.record.size = ReadLE32(record + 10);

					if (!entry.name.empty())
					{
						const bool isDirectory =
							(std::to_integer<unsigned char>(record[25]) & 0x02) != 0;

						if (isDirectory)
						{
							// Its files join the same flat list
							auto walked = WalkDirectory(entry.record, out, depth + 1);
							if (!walked)
								return walked;
						}
						else
						{
							out.push_back(std::move(entry));
						}
					}
				}

				offset += recordLength;
			}

			return {};
		}


		// The name inside a record, decoded and cleaned: Joliet names are
		// UCS-2 big endian, plain ones are one byte per character, and
		// both may carry a ";1" version suffix or a trailing dot
		static std::wstring DecodeName(const std::byte* name, std::size_t length, bool joliet)
		{
			std::wstring out;
			out.reserve(length);

			if (joliet)
			{
				// UCS-2 big endian: two bytes per character, high byte first
				for (std::size_t i = 0; i + 1 < length; i += 2)
				{
					const auto hi = std::to_integer<unsigned char>(name[i]);
					const auto lo = std::to_integer<unsigned char>(name[i + 1]);
					out.push_back(static_cast<wchar_t>((hi << 8) | lo));
				}
			}
			else
			{
				for (std::size_t i = 0; i < length; ++i)
					out.push_back(static_cast<wchar_t>(std::to_integer<unsigned char>(name[i])));
			}

			// The ISO9660 version suffix: "ST.LVL;1" becomes "ST.LVL"
			const auto version = out.find(L';');
			if (version != std::wstring::npos)
				out.resize(version);

			// Directory names of interchange level 1 end with a dot
			if (!out.empty() && out.back() == L'.')
				out.pop_back();

			return out;
		}


		std::ifstream m_stream{};
		bool m_joliet = false;
		IsoRecord m_root{};

	};

} // namespace OddlyDeployTool