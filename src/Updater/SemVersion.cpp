#include "SemVersion.h"

#include <cctype>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace Updater
{
	namespace
	{
		bool ParsePart(const std::string& token, int& value)
		{
			if (token.empty())
				return false;

			for (size_t i = 0; i < token.size(); ++i)
			{
				if (!std::isdigit(static_cast<unsigned char>(token[i])))
					return false;
			}

			char* end = nullptr;
			const long parsed = std::strtol(token.c_str(), &end, 10);
			if (!end || *end != '\0' || parsed < 0 || parsed > 999999)
				return false;

			value = static_cast<int>(parsed);
			return true;
		}

		std::string BuildNormalized(const std::vector<int>& parts)
		{
			std::ostringstream oss;
			for (size_t i = 0; i < parts.size(); ++i)
			{
				if (i > 0)
					oss << ".";

				oss << parts[i];
			}

			return oss.str();
		}
	}

	bool TryParseSemVersion(const std::string& text, SemVersion& outVersion)
	{
		outVersion = SemVersion();

		if (text.empty())
			return false;

		std::string trimmed = text;
		while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front())))
			trimmed.erase(trimmed.begin());
		while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
			trimmed.pop_back();

		// "v8.9.3+1.0" or "v8.9.3 + 1.0": the part after "+" is the Dash Button version, exactly
		// two numbers. It is split off first so the base part is read as before.
		int dashMajor = 0;
		int dashMinor = 0;
		const size_t plus = trimmed.find('+');
		if (plus != std::string::npos)
		{
			std::string dash = trimmed.substr(plus + 1);
			trimmed = trimmed.substr(0, plus);
			while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
				trimmed.pop_back();
			while (!dash.empty() && std::isspace(static_cast<unsigned char>(dash.front())))
				dash.erase(dash.begin());
			const size_t dot = dash.find('.');
			if (dot == std::string::npos
				|| !ParsePart(dash.substr(0, dot), dashMajor)
				|| !ParsePart(dash.substr(dot + 1), dashMinor))
				return false;
		}

		if (trimmed.empty())
			return false;

		if (trimmed[0] == 'v' || trimmed[0] == 'V')
			trimmed.erase(trimmed.begin());

		if (trimmed.empty())
			return false;

		std::vector<int> parts;
		size_t start = 0;
		while (start <= trimmed.size())
		{
			const size_t dot = trimmed.find('.', start);
			const std::string token = dot == std::string::npos
				? trimmed.substr(start)
				: trimmed.substr(start, dot - start);

			int value = 0;
			if (!ParsePart(token, value))
				return false;

			parts.push_back(value);
			if (parts.size() > 4)
				return false;

			if (dot == std::string::npos)
				break;

			start = dot + 1;
		}

		if (parts.size() < 2)
			return false;

		outVersion.original = text;
		outVersion.normalized = BuildNormalized(parts);
		outVersion.partCount = static_cast<int>(parts.size());
		outVersion.major = parts[0];
		outVersion.minor = parts[1];
		outVersion.patch = parts.size() > 2 ? parts[2] : 0;
		outVersion.build = parts.size() > 3 ? parts[3] : 0;
		outVersion.dashMajor = dashMajor;
		outVersion.dashMinor = dashMinor;
		if (plus != std::string::npos)
			outVersion.normalized += "+" + std::to_string(dashMajor) + "." + std::to_string(dashMinor);
		return true;
	}

	int CompareSemVersion(const SemVersion& lhs, const SemVersion& rhs)
	{
		const int leftParts[] = { lhs.major, lhs.minor, lhs.patch, lhs.build };
		const int rightParts[] = { rhs.major, rhs.minor, rhs.patch, rhs.build };

		for (int i = 0; i < 4; ++i)
		{
			if (leftParts[i] < rightParts[i])
				return -1;
			if (leftParts[i] > rightParts[i])
				return 1;
		}

		// Same base version: the Dash Button version decides (8.9.3+1.1 is newer than 8.9.3+1.0).
		if (lhs.dashMajor != rhs.dashMajor)
			return lhs.dashMajor < rhs.dashMajor ? -1 : 1;
		if (lhs.dashMinor != rhs.dashMinor)
			return lhs.dashMinor < rhs.dashMinor ? -1 : 1;

		return 0;
	}

	bool IsSemVersionGreaterThan(const SemVersion& lhs, const SemVersion& rhs)
	{
		return CompareSemVersion(lhs, rhs) > 0;
	}
}
