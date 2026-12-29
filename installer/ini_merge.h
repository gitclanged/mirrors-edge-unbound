#pragma once
#include "../src/core/parts.h"

#include <optional>
#include <string>
#include <string_view>

namespace ub_inst {

std::optional<unsigned> ParseParts(std::wstring_view list);
std::wstring PartsList(unsigned parts);
unsigned IniParts(std::string_view ini);

// Merges an existing user unbound.ini into a new default template.
// - Preserves comments, section order, and newly added options from newTemplate.
// - Keeps every key=value present in existingUserIni (case-insensitive section/key match).
// - Preserves any extra user-defined keys in existing sections (e.g. [Modules] SharpFonts=0)
//   and any extra user-defined sections not present in newTemplate.
// - Always emits clean CRLF line endings.
// A specified mask replaces only the five known keys in [Parts].
std::string MergeIniPreservingUserSettings(std::string_view newTemplate, std::string_view existingUserIni,
                                          std::optional<unsigned> parts = {});

} // namespace ub_inst
