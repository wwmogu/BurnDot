#pragma once

// Public API of the BurnDot core and platform libraries, one header per module. This umbrella
// header includes them all; code in this repository includes only the modules it uses.
// The Windows UI is not part of it.

#include "burndot/version.hpp"
#include "burndot/source.hpp"
#include "burndot/record.hpp"
#include "burndot/time.hpp"
#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/pricing.hpp"
#include "burndot/report.hpp"
#include "burndot/analysis.hpp"
#include "burndot/ball_readout.hpp"
#include "burndot/scan.hpp"
#include "burndot/diagnose.hpp"
#include "burndot/price_update.hpp"
#include "burndot/settings.hpp"
#include "burndot/paths.hpp"
#include "burndot/i18n.hpp"
#include "burndot/account_limits.hpp"
#include "burndot/agy_usage.hpp"
#include "burndot/codex_rpc.hpp"
#include "burndot/claude_usage.hpp"
#include "burndot/sqlite_value.hpp"
#include "burndot/sqlite_read.hpp"

// The standard headers this file included before it was split, kept so that code relying on them
// through this header still builds.
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
