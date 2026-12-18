#pragma once

#include <string>

namespace Updater
{
	struct SemVersion
	{
		int major = 0;
		int minor = 0;
		int patch = 0;
		int build = 0;
		// The Dash Button part of "v8.9.3+1.0". 0.0 when the text has no "+" part (e.g. 8.9.3 itself).
		int dashMajor = 0;
		int dashMinor = 0;
		int partCount = 0;
		std::string original;
		std::string normalized;
	};

	bool TryParseSemVersion(const std::string& text, SemVersion& outVersion);
	int CompareSemVersion(const SemVersion& lhs, const SemVersion& rhs);
	bool IsSemVersionGreaterThan(const SemVersion& lhs, const SemVersion& rhs);
}
