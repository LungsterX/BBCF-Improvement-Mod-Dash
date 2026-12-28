#pragma once

#include <string>
#include <vector>

// The combo hunt's frame-by-frame spreadsheet: a small .xlsx writer (no dependencies).
namespace ComboSheet
{
	enum Color { White, Startup, Active, Hitstop, Recovery, Landing, Movement };
	struct Cell
	{
		std::string text;
		Color color;
	};
	// One inner vector per column, top row first.
	bool Write(const std::wstring& path, const std::vector<std::vector<Cell>>& columns, int width = 34);
}
