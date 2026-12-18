// OpenBFME. GPL-3.0.
//
// RawModuleData: the ModuleData of a module class whose typed data class is not ported yet. It
// keeps the module body's lines verbatim (file, source line, text) so the typed parser can be
// plugged in later without re-reading INI files. Acceptance stop S-070: while a class is raw its
// field VALUES are not parsed or validated; only the body's extent and the field NAMES are (the
// rows come from the binary's own table for that class, see RwGrammar.h).

#pragma once

#include "Common/INI.h"
#include "Common/Module.h"

#include <map>
#include <string>
#include <vector>

class RawModuleData : public ModuleData
{
public:
	struct Line
	{
		std::string file;
		int sourceLine = 0;
		std::string text;
		// a value that is a formula (#MULTIPLY( A 2 ), or a #define whose value is one), as INI::scanUnsignedInt evaluates it
		bool hasFormula = false;
		unsigned formula = 0;
	};

	RawModuleData(std::string className, ModuleType type)
		: m_className(std::move(className))
		, m_type(type)
	{
	}

	const std::string &className() const { return m_className; }
	ModuleType moduleType() const { return m_type; }
	// every line of the body after the header line, including the closing End
	const std::vector<Line> &lines() const { return m_lines; }

	// Copies lines [first, last) of the INI's line array (see INI::lineTextAt).
	void capture(INI &ini, size_t first, size_t last)
	{
		for (size_t i = first; i < last; ++i)
		{
			Line l;
			l.file = ini.sourceFileAt(i);
			l.sourceLine = ini.sourceLineAt(i);
			l.text = ini.lineTextAt(i);
			captureMacros(ini, l.text);
			captureFormula(ini, l);
			m_lines.push_back(std::move(l));
		}
	}

	// INI::preprocessMacro for a token of the body: the value of the #define it names, as the table held it when the body was read, or the token itself.
	// The typed parsers do this for every number (INI::scanInt / scanUnsignedInt / scanReal), so whoever reads a number from lines() has to as well
	const std::string &preprocessMacro(const std::string &token) const
	{
		const auto it = m_macros.find(token);
		return it != m_macros.end() ? it->second : token;
	}

private:
	void captureMacros(const INI &ini, const std::string &text)
	{
		static const char kSeparators[] = " \t\r\n=";
		for (size_t at = text.find_first_not_of(kSeparators); at != std::string::npos;)
		{
			const size_t end = text.find_first_of(kSeparators, at);
			const std::string token = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
			const char *value = ini.preprocessMacro(token.c_str());
			if (value != token.c_str())
			{
				m_macros.emplace(token, value);
			}
			at = end == std::string::npos ? end : text.find_first_not_of(kSeparators, end);
		}
	}

	static void captureFormula(INI &ini, Line &l)
	{
		const size_t eq = l.text.find('=');
		const size_t at = eq == std::string::npos ? eq : l.text.find_first_not_of(" \t", eq + 1);
		if (at == std::string::npos)
		{
			return;
		}
		const std::string token = l.text.substr(at, l.text.find_first_of(" \t\r\n", at) - at);
		if (ini.preprocessMacro(token.c_str())[0] != '#')
		{
			return;
		}
		try
		{
			INI value(ini.environment()); // an evaluation of its own: the body's INI keeps its place
			value.pushText(l.text.substr(at));
			const std::string first = value.getNextToken();
			l.formula = value.scanUnsignedInt(first.c_str());
			l.hasFormula = true;
		}
		catch (const INIException &)
		{
			// not a whole-number formula: whoever reads the field as one reports it
		}
	}

	std::string m_className;
	ModuleType m_type;
	std::vector<Line> m_lines;
	std::map<std::string, std::string> m_macros; ///< the body's tokens that name a #define -> its value
};
