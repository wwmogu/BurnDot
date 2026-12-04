#pragma once

// The application string table (English and Chinese).

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

const char* tr(std::string_view language, std::string_view id);
// The text of id with "{n}" replaced by count. For a count of 1 it uses the singular string "<id>One"
// when the table has one ("1 log was skipped" instead of "1 logs were skipped").
std::string tr_count(std::string_view language, std::string_view id, long long count);
// True when id is in the string table and both English and Chinese text are non-empty.
bool i18n_localized(std::string_view id);
// Every id in the string table, in table order. The localization test checks each one.
std::vector<const char*> string_table_ids();
// Every string the Settings window can show. The UI and the localization test share this list.
std::span<const char* const> settings_string_ids();
std::span<const char* const> panel_string_ids();

}  // namespace burndot
