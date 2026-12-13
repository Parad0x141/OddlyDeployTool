// Encoding.hpp : the one place a wide string becomes UTF8.
//
// This codebase writes wide and the two consumers on the other side
// read bytes: ImGui wants UTF8, and JSON is UTF8 by definition. The
// conversion lives in its own file rather than in the interface,
// because the deployment side needs it too and a layer must never
// reach up to the one above it to get something it needs.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h> // WideCharToMultiByte, the encoding boundary

#include <cstddef>
#include <string>
#include <string_view>

namespace OddlyDeployTool
{

	// ImGui reads UTF8 and this codebase writes wide, so every
	// string crosses here and nothing else in the tool knows the
	// encoding exists. A string that cannot be converted comes back
	// empty rather than half converted
	inline std::string ToUtf8(std::wstring_view text)
	{
		if (text.empty())
			return {};

		const int needed = WideCharToMultiByte(CP_UTF8, 0, text.data(),
			static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);

		if (needed <= 0)
			return {};

		std::string utf8(static_cast<std::size_t>(needed), '\0');

		WideCharToMultiByte(CP_UTF8, 0, text.data(),
			static_cast<int>(text.size()), utf8.data(), needed, nullptr, nullptr);

		return utf8;
	}


	// And the other way round: the interface writes UTF8 and this
	// codebase reads wide, so a text that comes back from a field
	// crosses here. Same rule as above, a text that cannot be
	// converted comes back empty rather than half converted
	inline std::wstring ToWide(std::string_view text)
	{
		if (text.empty())
			return {};

		const int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(),
			static_cast<int>(text.size()), nullptr, 0);

		if (needed <= 0)
			return {};

		std::wstring wide(static_cast<std::size_t>(needed), L'\0');

		MultiByteToWideChar(CP_UTF8, 0, text.data(),
			static_cast<int>(text.size()), wide.data(), needed);

		return wide;
	}

} // namespace OddlyDeployTool
