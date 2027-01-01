// OpenBFME. GPL-3.0.
// See GameLogic/Module/RawModuleFields.h.

#include "GameLogic/Module/RawModuleFields.h"

#include "Common/INI.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace
{
const char kBlanks[] = " \t\r\n";

std::string trimmed(const std::string &s)
{
	const size_t b = s.find_first_not_of(kBlanks);
	return b == std::string::npos ? std::string() : s.substr(b, s.find_last_not_of(kBlanks) - b + 1);
}

bool sameNoCase(const std::string &a, const std::string &b)
{
	if (a.size() != b.size())
	{
		return false;
	}
	for (size_t i = 0; i < a.size(); ++i)
	{
		if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i]))
		{
			return false;
		}
	}
	return true;
}

std::string withoutComment(const std::string &text)
{
	return text.substr(0, std::min(text.find(';'), text.find("//")));
}

std::string valueOf(const RawModuleData::Line &line)
{
	const std::string text = withoutComment(line.text);
	return trimmed(text.substr(text.find('=') + 1));
}
} // namespace

const RawModuleData::Line *RawModuleFields::find(const char *field) const
{
	const RawModuleData::Line *found = nullptr;
	if (m_data)
	{
		for (const RawModuleData::Line &line : m_data->lines())
		{
			const std::string text = withoutComment(line.text);
			const size_t eq = text.find('=');
			if (eq != std::string::npos && sameNoCase(trimmed(text.substr(0, eq)), field))
			{
				found = &line;
			}
		}
	}
	return found;
}

void RawModuleFields::parse(const char *field, INIFieldParseProc parser, void *store, bool wholeNumber) const
{
	const RawModuleData::Line *line = find(field);
	if (!line)
	{
		return;
	}
	const std::string value = valueOf(*line);
	std::string expanded;
	if (line->hasFormula && wholeNumber)
	{
		expanded = std::to_string((int)line->formula); // the same bits for the signed and the unsigned parser
	}
	else
	{
		for (size_t at = value.find_first_not_of(kBlanks); at != std::string::npos;)
		{
			const size_t end = value.find_first_of(kBlanks, at);
			expanded += m_data->preprocessMacro(value.substr(at, end == std::string::npos ? end : end - at)) + ' ';
			at = end == std::string::npos ? end : value.find_first_not_of(kBlanks, end);
		}
	}
	try
	{
		INIEnvironment environment;
		INI ini(environment);
		ini.pushText(expanded);
		parser(&ini, nullptr, store, nullptr);
	}
	catch (const INIException &e)
	{
		throw std::runtime_error(m_className + ": " + field + " = " + value + " is not a value its parser accepts (" + e.what() + ")");
	}
}

int RawModuleFields::integer(const char *field, int def) const
{
	parse(field, INI::parseInt, &def, true);
	return def;
}

unsigned RawModuleFields::unsignedInteger(const char *field, unsigned def) const
{
	parse(field, INI::parseUnsignedInt, &def, true);
	return def;
}

float RawModuleFields::real(const char *field, float def) const
{
	parse(field, INI::parseReal, &def, false);
	return def;
}

bool RawModuleFields::boolean(const char *field, bool def) const
{
	parse(field, INI::parseBool, &def, false);
	return def;
}

unsigned RawModuleFields::duration(const char *field, unsigned defFrames) const
{
	parse(field, INI::parseDurationUnsignedInt, &defFrames, true);
	return defFrames;
}

bool RawModuleFields::text(const char *field, std::string &value) const
{
	const RawModuleData::Line *line = find(field);
	if (line)
	{
		value = valueOf(*line);
	}
	return line != nullptr;
}
