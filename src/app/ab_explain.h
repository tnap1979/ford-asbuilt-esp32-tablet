// Plain-English layer over the as-built feature databases, shared by the tablet, the portable
// and the phone app, so all three explain a setting in exactly the same words.
//
//  - Titles and categories from the CyanLabs databases are Ford engineering shorthand
//    ("PA Trailer Connect Cfg"). ab_plain_title() expands the shorthand into words.
//  - ab_explain() writes a short explanation of one setting: what it is, what kind of
//    setting it is (on/off, fitted/not fitted, a number, a choice), where it lives
//    (line + digit numbers), what it's set to now and what it was when read.
//  - Every line is shown as digits numbered 1..N left to right (the way a guide quotes
//    "726-08-01, digit 2"). ab_digit_explain() says which setting a digit belongs to.
#pragma once
#include "asbuilt.h"
#include "fabdb.h"
#include <string>
#include <vector>

// Ford shorthand -> words ("PA Trailer Connect Cfg" -> "Perimeter alarm - trailer connect").
std::string ab_plain_title(const char* title);
// "Battery_Management_System" -> "Battery management system".
std::string ab_plain_category(const char* cat);

// What kind of setting this is, from its list of values.
enum class AbKind : uint8_t { OnOff, Fitted, Number, Choice, Raw };
AbKind ab_feature_kind(const AbDb& db, const AbFeature& f);

// Label of the value held in `b` for feature `f`; "" when it isn't a listed value.
std::string ab_value_text(const AbDb& db, const AbFeature& f, const AbBlock& b, bool original = false);
// "726-08-01, digit 2" or "726-08-01, digits 2-3".
std::string ab_where(uint16_t addr, const AbFeature& f);
// A few plain sentences about the setting (see file comment).
std::string ab_explain(const AbDb& db, const AbFeature& f, const AbBlock& b, uint16_t addr);

// Digits of a line (1 hex digit each), numbered from 0 here; UIs show digit + 1.
int ab_digit_count(const AbBlock& b, int line);
uint8_t ab_digit_get(const AbBlock& b, int line, int nib, bool original = false);
void ab_digit_set(AbBlock& b, int line, int nib, uint8_t v);
// Features covering this digit (usually 0 or 1), as indexes into db.features().
std::vector<int> ab_features_at(const AbDb& db, uint8_t block, uint8_t line, int nib);
// "Digit 2 of 726-08-01 is part of: Tire pressure monitor (digit 2). It's set to: Enabled."
std::string ab_digit_explain(const AbDb& db, const AbBlock& b, uint16_t addr, int line, int nib);
// What the setting covering this digit would mean if the digit became `v`
// ("Enabled", "value 5", or "" if no setting covers the digit).
std::string ab_digit_try(const AbDb& db, const AbBlock& b, int line, int nib, uint8_t v);
