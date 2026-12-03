#pragma once

// The application string table (English and Chinese).

#include <span>
#include <string_view>

namespace burndot {

const char* tr(std::string_view language, std::string_view id);
// True when id is in the string table and both English and Chinese text are non-empty.
bool i18n_localized(std::string_view id);
// Every string the Settings window can show. The UI and the localization test share this list.
std::span<const char* const> settings_string_ids();
std::span<const char* const> panel_string_ids();

}  // namespace burndot
