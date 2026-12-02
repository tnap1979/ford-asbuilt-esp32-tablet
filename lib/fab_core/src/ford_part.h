// Ford part-number decoder: turns "HS7A-14C204-BYB" into plain English.
//
// Ford numbers are PREFIX-BASE-SUFFIX:
//   prefix  [year letter][vehicle line, 2 chars][engineering group]   e.g. H S7 A
//   base    what the part is (12A650 = engine computer, 14C204 = its software, ...)
//   suffix  revision level
#pragma once
#include <stddef.h>

// Short description of the component the base number names ("Engine computer software"),
// or nullptr if the base is not in the table.
const char* ford_part_base_name(const char* pn);

// One-line summary, e.g. "Engine computer software - 2017 Fusion/Mondeo - rev BYB".
// Returns false (and writes "") if pn doesn't look like a Ford part number.
bool ford_part_describe(const char* pn, char* out, size_t cap);
