// Manifest.hpp : the file app.js fetches before it offers anything.
//
// The shape is not ours to invent. loadManifest in out/app.js reads
// base, count, totalSize and files, and the manifest.json sitting in
// the Oddly out folder is the reference for the keys, their order
// and the layout. The content comes out identical to it; only the
// line endings differ, and r.json() never sees those. Everything
// here is plain data and string building: writing the file belongs
// to Deploy, which is the only thing that touches a disk.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "Encoding.hpp" // ToUtf8: a name is wide, JSON is not

namespace OddlyDeployTool
{

	// One file as the page reads it back: the name it looks up in
	// its local cache, and the size it checks every download
	// against. A size that disagrees with the file on disk stops
	// the download cold, which is why these are read back from the
	// copies and never computed a second way
	struct ManifestEntry
	{
		std::wstring_view name;
		std::uint64_t size = 0;
	};


	// The two manifests, at the root of www next to the page that
	// fetches them: index.html asks for the first, index2.html for
	// the second, both with a relative path. A game that was not
	// deployed gets no manifest at all, and its page then says what
	// it always said when a manifest is not there: this server
	// holds no game files for it
	inline constexpr std::wstring_view kOddyseeManifest = L"manifest.json";
	inline constexpr std::wstring_view kExoddusManifest = L"manifest-ae.json";


	// A JSON string: quotes around it, and the only two characters
	// that could break out of them. The names come from the required
	// lists, all of them lowercase ASCII, but a writer that cannot
	// emit invalid JSON is worth the six lines it costs
	inline std::string JsonString(std::string_view text)
	{
		std::string out;
		out.reserve(text.size() + 2);
		out += '"';

		for (const char c : text)
		{
			if (c == '"' || c == '\\')
				out += '\\';

			out += c;
		}

		out += '"';
		return out;
	}


	// The manifest in the exact shape app.js reads. totalSize is
	// summed as it goes so it cannot disagree with the entries
	// above it, and url is the name because the game folders are
	// flat: base + url is the whole path to the file
	inline std::string BuildManifest(std::string_view base,
		std::span<const ManifestEntry> files)
	{
		std::uint64_t totalSize = 0;

		for (const ManifestEntry& file : files)
			totalSize += file.size;

		std::string json;
		json += "{\n";
		json += " \"base\": " + JsonString(base) + ",\n";
		json += " \"count\": " + std::to_string(files.size()) + ",\n";
		json += " \"totalSize\": " + std::to_string(totalSize) + ",\n";
		json += " \"files\": [\n";

		for (std::size_t i = 0; i < files.size(); ++i)
		{
			const std::string name = ToUtf8(files[i].name);

			json += "  {\n";
			json += "   \"url\": " + JsonString(name) + ",\n";
			json += "   \"name\": " + JsonString(name) + ",\n";
			json += "   \"size\": " + std::to_string(files[i].size) + "\n";
			json += (i + 1 == files.size()) ? "  }\n" : "  },\n";
		}

		json += " ]\n";
		json += "}";

		return json;
	}

} // namespace OddlyDeployTool
