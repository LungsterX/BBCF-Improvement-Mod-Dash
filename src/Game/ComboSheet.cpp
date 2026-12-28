#include "ComboSheet.h"

#include <cstdint>
#include <fstream>

namespace
{
	uint32_t Crc(const std::string& data)
	{
		uint32_t crc = 0xFFFFFFFFu;
		for (unsigned char byte : data)
		{
			crc ^= byte;
			for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
		}
		return ~crc;
	}

	void Number(std::string& out, uint32_t value, int bytes)
	{
		for (int i = 0; i < bytes; ++i) out += static_cast<char>((value >> (8 * i)) & 0xFF);
	}

	// A zip with its files stored as they are: an .xlsx is nothing more.
	struct Zip
	{
		std::string data, directory;
		int files = 0;

		void Add(const std::string& name, const std::string& body)
		{
			const uint32_t at = static_cast<uint32_t>(data.size());
			std::string common;
			Number(common, 20, 2); Number(common, 0, 2); Number(common, 0, 2);
			Number(common, 0, 2); Number(common, 0x21, 2);   // 1980-01-01
			Number(common, Crc(body), 4);
			Number(common, static_cast<uint32_t>(body.size()), 4);
			Number(common, static_cast<uint32_t>(body.size()), 4);
			Number(common, static_cast<uint32_t>(name.size()), 2); Number(common, 0, 2);

			Number(data, 0x04034B50, 4);
			data += common + name + body;

			Number(directory, 0x02014B50, 4); Number(directory, 20, 2);
			directory += common;
			Number(directory, 0, 2); Number(directory, 0, 2); Number(directory, 0, 2); Number(directory, 0, 4);
			Number(directory, at, 4);
			directory += name;
			++files;
		}

		std::string Finish() const
		{
			std::string out = data + directory;
			Number(out, 0x06054B50, 4); Number(out, 0, 4);
			Number(out, files, 2); Number(out, files, 2);
			Number(out, static_cast<uint32_t>(directory.size()), 4);
			Number(out, static_cast<uint32_t>(data.size()), 4);
			Number(out, 0, 2);
			return out;
		}
	};

	std::string Escape(const std::string& text)
	{
		std::string out;
		for (char c : text)
		{
			if (c == '&') out += "&amp;";
			else if (c == '<') out += "&lt;";
			else if (c == '>') out += "&gt;";
			else out += c;
		}
		return out;
	}

	std::string ColumnName(size_t index)
	{
		std::string name;
		for (size_t n = index + 1; n > 0; n = (n - 1) / 26)
			name.insert(name.begin(), static_cast<char>('A' + (n - 1) % 26));
		return name;
	}
}

bool ComboSheet::Write(const std::wstring& path, const std::vector<std::vector<Cell>>& columns, int width)
{
	const std::string head = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>";
	const std::string main = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
	const std::string rel = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
	const std::string type = "application/vnd.openxmlformats-officedocument.spreadsheetml.";

	// Fill colors in the order of Color, after the two fills every workbook starts with.
	const char* const fills[] = { "00FF00", "FF0000", "666666", "4A86E8", "FF00FF", "00FFFF" };
	std::string styles = head + "<styleSheet xmlns=\"" + main + "\">"
		"<fonts count=\"1\"><font><sz val=\"10\"/><name val=\"Arial\"/></font></fonts>"
		"<fills count=\"8\"><fill><patternFill patternType=\"none\"/></fill><fill><patternFill patternType=\"gray125\"/></fill>";
	for (const char* rgb : fills)
		styles += std::string("<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FF") + rgb + "\"/></patternFill></fill>";
	styles += "</fills><borders count=\"1\"><border/></borders>"
		"<cellStyleXfs count=\"1\"><xf/></cellStyleXfs><cellXfs count=\"7\"><xf/>";
	for (int fill = 2; fill < 8; ++fill)
		styles += "<xf fillId=\"" + std::to_string(fill) + "\" applyFill=\"1\"/>";
	styles += "</cellXfs><cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles></styleSheet>";

	size_t rows = 0;
	for (const auto& column : columns) if (column.size() > rows) rows = column.size();
	std::string sheet = head + "<worksheet xmlns=\"" + main + "\">";
	if (!columns.empty())
		sheet += "<cols><col min=\"1\" max=\"" + std::to_string(columns.size()) + "\" width=\"" + std::to_string(width) + "\" customWidth=\"1\"/></cols>";
	sheet += "<sheetData>";
	for (size_t r = 0; r < rows; ++r)
	{
		const std::string row = std::to_string(r + 1);
		sheet += "<row r=\"" + row + "\">";
		for (size_t c = 0; c < columns.size(); ++c)
		{
			if (r >= columns[c].size()) continue;
			const Cell& cell = columns[c][r];
			sheet += "<c r=\"" + ColumnName(c) + row + "\" s=\"" + std::to_string(static_cast<int>(cell.color));
			// Whole numbers are stored as numbers, so the sheet sorts them as such.
			if (!cell.text.empty() && cell.text.size() < 10 && cell.text.find_first_not_of("0123456789") == std::string::npos)
				sheet += "\"><v>" + cell.text + "</v></c>";
			else sheet += "\" t=\"inlineStr\"><is><t>" + Escape(cell.text) + "</t></is></c>";
		}
		sheet += "</row>";
	}
	sheet += "</sheetData></worksheet>";

	Zip zip;
	zip.Add("[Content_Types].xml", head + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
		"<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
		"<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
		"<Override PartName=\"/xl/workbook.xml\" ContentType=\"" + type + "sheet.main+xml\"/>"
		"<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"" + type + "worksheet+xml\"/>"
		"<Override PartName=\"/xl/styles.xml\" ContentType=\"" + type + "styles+xml\"/></Types>");
	zip.Add("_rels/.rels", head + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
		"<Relationship Id=\"rId1\" Type=\"" + rel + "/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>");
	zip.Add("xl/workbook.xml", head + "<workbook xmlns=\"" + main + "\" xmlns:r=\"" + rel + "\">"
		"<sheets><sheet name=\"Sheet1\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>");
	zip.Add("xl/_rels/workbook.xml.rels", head + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
		"<Relationship Id=\"rId1\" Type=\"" + rel + "/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
		"<Relationship Id=\"rId2\" Type=\"" + rel + "/styles\" Target=\"styles.xml\"/></Relationships>");
	zip.Add("xl/styles.xml", styles);
	zip.Add("xl/worksheets/sheet1.xml", sheet);

	const std::string bytes = zip.Finish();
	std::ofstream out(path, std::ios::binary);
	out.write(bytes.data(), bytes.size());
	return static_cast<bool>(out);
}
