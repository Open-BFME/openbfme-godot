// OpenBFME. GPL-3.0.
//
// RawModuleFields: the typed fields of a module whose data is kept as raw lines (RawModuleData; the AI module classes, S-070). A value goes through the same
// INI parser retail's field table names, after the #define and formula values the data had when it was read. A field the body does not set keeps the default;
// a value its parser refuses is an error that names the class, the field and the value.

#pragma once

#include "Common/Thing/RawModuleData.h"

#include <string>

class RawModuleFields
{
public:
	RawModuleFields(const ModuleData *data, std::string className)
		: m_data(dynamic_cast<const RawModuleData *>(data))
		, m_className(std::move(className))
	{
	}

	int integer(const char *field, int def) const;                   // INI::parseInt (RW 0x42EC5E)
	unsigned unsignedInteger(const char *field, unsigned def) const; // INI::parseUnsignedInt (RW 0x42ECB2)
	float real(const char *field, float def) const;                  // INI::parseReal (RW 0x42ED00)
	bool boolean(const char *field, bool def) const;                 // INI::parseBool (RW 0x42E558)
	unsigned duration(const char *field, unsigned defFrames) const;  // INI::parseDurationUnsignedInt (RW 0x73A429): milliseconds to frames
	bool text(const char *field, std::string &value) const;          // the value as written (no comment, no blanks around it); false when the body does not set it

private:
	// the last `field = value` line of the body (a later line of a field replaces an earlier one), or null
	const RawModuleData::Line *find(const char *field) const;
	// `parser` on the value of `field`; `store` keeps its default when the body does not set the field. `wholeNumber`: a formula's value is the one the data
	// was read with (RawModuleData::Line::formula)
	void parse(const char *field, INIFieldParseProc parser, void *store, bool wholeNumber) const;

	const RawModuleData *m_data;
	std::string m_className;
};
