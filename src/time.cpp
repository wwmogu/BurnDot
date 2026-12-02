#include "burndot/burndot.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace burndot {
namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool take_n(std::string_view& text, int width, int& out) {
    if (static_cast<int>(text.size()) < width) return false;
    int value = 0;
    for (int i = 0; i < width; ++i) {
        if (!is_digit(text[static_cast<std::size_t>(i)])) return false;
        value = value * 10 + (text[static_cast<std::size_t>(i)] - '0');
    }
    text.remove_prefix(static_cast<std::size_t>(width));
    out = value;
    return true;
}

// Howard Hinnant's public-domain civil-from-days conversion.
std::int64_t days_from_civil(int year, unsigned month, unsigned day) {
    year -= month <= 2;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(year - era * 400);
    const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return static_cast<std::int64_t>(era) * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

CivilDate civil_from_days(std::int64_t z) {
    z += 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int y = static_cast<int>(yoe) + static_cast<int>(era * 400);
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    return CivilDate{y + (m <= 2), static_cast<int>(m), static_cast<int>(d)};
}

std::int64_t date_days(CivilDate date) {
    return days_from_civil(date.year, static_cast<unsigned>(date.month), static_cast<unsigned>(date.day));
}

// Shipped IANA transitions. See scripts/build_tzdata.py. Little-endian LUTZ blob.
struct ZoneRow {
    std::uint32_t name_off = 0;
    std::uint16_t name_len = 0;
    int initial = 0;
    std::uint32_t begin = 0;
    std::uint32_t count = 0;
};

struct Tzdb {
    const unsigned char* bytes = nullptr;
    unsigned size = 0;
    std::uint32_t zones = 0;
    std::uint32_t name_bytes = 0;
    std::uint32_t transitions = 0;
    std::vector<ZoneRow> rows;
    std::vector<std::string> names;
    bool ok = false;
};

std::uint32_t read_u32(const unsigned char* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint16_t read_u16(const unsigned char* p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }

int read_i32(const unsigned char* p) { return static_cast<int>(read_u32(p)); }

std::int64_t read_i64(const unsigned char* p) {
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) value |= static_cast<std::uint64_t>(p[i]) << (8 * i);
    return static_cast<std::int64_t>(value);
}

#include "embedded_tz.inc"

const Tzdb& tzdb() {
    static const Tzdb db = [] {
        Tzdb out;
        out.bytes = kEmbeddedTz;
        out.size = kEmbeddedTzSize;
        if (out.size < 20 || std::memcmp(out.bytes, "LUTZ", 4) != 0) return out;
        out.zones = read_u32(out.bytes + 8);
        out.name_bytes = read_u32(out.bytes + 12);
        out.transitions = read_u32(out.bytes + 16);
        const std::uint64_t records = 20ull + static_cast<std::uint64_t>(out.zones) * 20ull;
        const std::uint64_t names_end = records + out.name_bytes;
        const std::uint64_t end = names_end + static_cast<std::uint64_t>(out.transitions) * 12ull;
        if (read_u32(out.bytes + 4) != 1 || end != out.size) return out;
        out.rows.resize(out.zones);
        out.names.reserve(out.zones);
        for (std::uint32_t i = 0; i < out.zones; ++i) {
            const unsigned char* row = out.bytes + 20 + i * 20;
            ZoneRow zone;
            zone.name_off = read_u32(row);
            zone.name_len = read_u16(row + 4);
            zone.initial = read_i32(row + 8);
            zone.begin = read_u32(row + 12);
            zone.count = read_u32(row + 16);
            if (static_cast<std::uint64_t>(zone.name_off) + zone.name_len > out.name_bytes) return Tzdb{};
            if (static_cast<std::uint64_t>(zone.begin) + zone.count > out.transitions) return Tzdb{};
            out.names.emplace_back(reinterpret_cast<const char*>(out.bytes + records + zone.name_off), zone.name_len);
            out.rows[i] = zone;
        }
        out.ok = true;
        return out;
    }();
    return db;
}

int zone_offset(const ZoneRow& zone, std::int64_t epoch_sec) {
    const Tzdb& db = tzdb();
    const unsigned char* times = db.bytes + 20 + db.zones * 20 + db.name_bytes;
    const unsigned char* offsets = times + static_cast<std::size_t>(db.transitions) * 8;
    if (zone.count == 0) return zone.initial;
    std::uint32_t lo = 0;
    std::uint32_t hi = zone.count;
    while (lo < hi) {
        const std::uint32_t mid = lo + (hi - lo) / 2;
        const std::int64_t instant = read_i64(times + (static_cast<std::size_t>(zone.begin) + mid) * 8);
        if (instant <= epoch_sec)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == 0) return zone.initial;
    return read_i32(offsets + (static_cast<std::size_t>(zone.begin) + (lo - 1)) * 4);
}

int find_zone(std::string_view name) {
    const Tzdb& db = tzdb();
    if (!db.ok) return -1;
    int lo = 0;
    int hi = static_cast<int>(db.zones) - 1;
    while (lo <= hi) {
        const int mid = lo + (hi - lo) / 2;
        const int cmp = name.compare(db.names[static_cast<std::size_t>(mid)]);
        if (cmp == 0) return mid;
        if (cmp > 0)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

bool parse_offset(std::string_view text, int& seconds) {
    if (text.empty()) return false;
    int sign = 1;
    if (text.front() == '+') {
        text.remove_prefix(1);
    } else if (text.front() == '-') {
        sign = -1;
        text.remove_prefix(1);
    } else {
        return false;
    }
    int hour = 0;
    int minute = 0;
    if (text.size() >= 2 && text[0] >= '0' && text[0] <= '9' && text[1] >= '0' && text[1] <= '9') {
        if (!take_n(text, 2, hour)) return false;
    } else if (!text.empty() && text[0] >= '0' && text[0] <= '9') {
        hour = text[0] - '0';
        text.remove_prefix(1);
    } else {
        return false;
    }
    if (!text.empty() && text.front() == ':') text.remove_prefix(1);
    if (!text.empty()) {
        if (!take_n(text, 2, minute)) return false;
    }
    if (!text.empty() || hour > 14 || minute > 59) return false;
    seconds = sign * (hour * 3600 + minute * 60);
    return true;
}

bool eq_ignore_ascii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

bool civil_day_ok(int year, int month, int day) {
    static const int kDays[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12 || day < 1) return false;
    int limit = kDays[month];
    const bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
    if (month == 2 && leap) limit = 29;
    return day <= limit;
}

}  // namespace

bool parse_timestamp_ms(std::string_view text, std::int64_t& epoch_ms) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    if (!text.empty()) {
        std::size_t index = text[0] == '+' ? 1 : 0;
        bool digits = index < text.size();
        for (std::size_t i = index; i < text.size(); ++i) {
            if (!is_digit(text[i])) {
                digits = false;
                break;
            }
        }
        if (digits && text.size() - index >= 10 && text.size() - index <= 16) {
            std::int64_t value = 0;
            for (std::size_t i = index; i < text.size(); ++i) {
                const int digit = text[i] - '0';
                if (value > (INT64_MAX - digit) / 10) return false;
                value = value * 10 + digit;
            }
            if (value <= 0) return false;
            epoch_ms = value >= 100000000000LL ? value : value * 1000LL;
            return true;
        }
    }
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    if (!take_n(text, 4, year) || text.empty() || text.front() != '-') return false;
    text.remove_prefix(1);
    if (!take_n(text, 2, month) || text.empty() || text.front() != '-') return false;
    text.remove_prefix(1);
    if (!take_n(text, 2, day)) return false;
    if (!civil_day_ok(year, month, day)) return false;
    if (text.empty()) {
        epoch_ms = days_from_civil(year, static_cast<unsigned>(month), static_cast<unsigned>(day)) * 86400000LL;
        return true;
    }
    if (text.front() != 'T' && text.front() != 't' && text.front() != ' ') return false;
    text.remove_prefix(1);
    if (!take_n(text, 2, hour) || text.empty() || text.front() != ':') return false;
    text.remove_prefix(1);
    if (!take_n(text, 2, minute)) return false;
    if (!text.empty() && text.front() == ':') {
        text.remove_prefix(1);
        if (!take_n(text, 2, second)) return false;
    }
    if (hour > 23 || minute > 59 || second > 60) return false;
    int millis = 0;
    if (!text.empty() && text.front() == '.') {
        text.remove_prefix(1);
        int scale = 100;
        int digits = 0;
        while (!text.empty() && is_digit(text.front()) && digits < 3) {
            millis += (text.front() - '0') * scale;
            scale /= 10;
            text.remove_prefix(1);
            ++digits;
        }
        while (!text.empty() && is_digit(text.front())) text.remove_prefix(1);
    }
    int offset = 0;
    if (text.empty()) return false;
    if (text.front() == 'Z' || text.front() == 'z') {
        text.remove_prefix(1);
    } else if (text.front() == '+' || text.front() == '-') {
        if (!parse_offset(text, offset)) return false;
        text = {};
    } else {
        return false;
    }
    if (!text.empty()) return false;
    const std::int64_t days = days_from_civil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
    const std::int64_t local_ms = days * 86400000LL + hour * 3600000LL + minute * 60000LL + second * 1000LL + millis;
    epoch_ms = local_ms - static_cast<std::int64_t>(offset) * 1000LL;
    return true;
}

std::string format_date(CivilDate date) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", date.year, date.month, date.day);
    return buf;
}

std::string format_month(CivilDate date) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%04d-%02d", date.year, date.month);
    return buf;
}

std::string format_rfc3339_utc(std::int64_t epoch_ms) {
    if (epoch_ms < 0) epoch_ms = 0;
    const std::int64_t sec = epoch_ms / 1000;
    const int ms = static_cast<int>(epoch_ms % 1000);
    const CivilDate date = civil_from_days(sec / 86400);
    const int sod = static_cast<int>(sec % 86400);
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", date.year, date.month, date.day, sod / 3600,
                  (sod % 3600) / 60, sod % 60, ms);
    return buf;
}

CivilDate add_days(CivilDate date, int days) { return civil_from_days(date_days(date) + days); }

int weekday_monday0(CivilDate date) {
    const std::int64_t days = date_days(date);
    int weekday = static_cast<int>((days + 3) % 7);
    if (weekday < 0) weekday += 7;
    return weekday;
}

bool parse_week_start(std::string_view name, int& monday0) {
    static const char* names[] = {"monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"};
    for (int i = 0; i < 7; ++i) {
        if (eq_ignore_ascii(name, names[i])) {
            monday0 = i;
            return true;
        }
    }
    return false;
}

const char* week_start_name(int monday0) {
    static const char* names[] = {"monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"};
    if (monday0 < 0 || monday0 > 6) return "monday";
    return names[monday0];
}

bool TimeZone::parse(std::string_view name, TimeZone& out, std::string& error) {
    out = TimeZone{};
    if (name.empty() || eq_ignore_ascii(name, "local")) {
        out.kind_ = Kind::Local;
        out.name_ = "local";
        return true;
    }
    if (eq_ignore_ascii(name, "utc") || eq_ignore_ascii(name, "gmt") || name == "Z" ||
        eq_ignore_ascii(name, "etc/utc")) {
        out.kind_ = Kind::Utc;
        out.name_ = "UTC";
        return true;
    }
    const int zone = find_zone(name);
    if (zone >= 0) {
        out.kind_ = Kind::Rules;
        out.rule_id_ = zone;
        out.name_ = tzdb().names[static_cast<std::size_t>(zone)];
        return true;
    }
    std::string_view offset_text;
    if (name.size() > 3 && (name.substr(0, 3) == "UTC" || name.substr(0, 3) == "GMT")) {
        offset_text = name.substr(3);
    }
    int seconds = 0;
    if (!offset_text.empty() && parse_offset(offset_text, seconds)) {
        out.kind_ = Kind::Fixed;
        out.fixed_offset_sec_ = seconds;
        out.name_ = std::string(name);
        return true;
    }
    error = "Unknown timezone '" + std::string(name) +
            "'. Use local, UTC, a fixed offset such as UTC+8 or UTC+09:30, or an IANA name such as Australia/Adelaide.";
    return false;
}

int TimeZone::offset_seconds(std::int64_t epoch_ms) const {
    const std::int64_t sec = epoch_ms >= 0 ? epoch_ms / 1000 : (epoch_ms - 999) / 1000;
    if (kind_ == Kind::Fixed) return fixed_offset_sec_;
    if (kind_ == Kind::Rules && rule_id_ >= 0 && tzdb().ok) {
        return zone_offset(tzdb().rows[static_cast<std::size_t>(rule_id_)], sec);
    }
    if (kind_ == Kind::Local) {
        std::time_t time = static_cast<std::time_t>(sec);
        std::tm tm{};
        bool ok = false;
#if defined(_WIN32)
        ok = localtime_s(&tm, &time) == 0;
#else
        ok = localtime_r(&time, &tm) != nullptr;
#endif
        if (ok) {
            std::tm copy = tm;
#if defined(_WIN32)
            const std::time_t as_utc = _mkgmtime(&copy);
#else
            const std::time_t as_utc = timegm(&copy);
#endif
            if (as_utc != static_cast<std::time_t>(-1)) return static_cast<int>(as_utc - time);
        }
    }
    return 0;
}

std::span<const std::string> iana_zone_names() {
    const Tzdb& db = tzdb();
    if (!db.ok) return {};
    return db.names;
}

CivilDate TimeZone::to_local_date(std::int64_t epoch_ms) const {
    std::int64_t sec = epoch_ms >= 0 ? epoch_ms / 1000 : (epoch_ms - 999) / 1000;
    if (kind_ == Kind::Local) {
        std::time_t time = static_cast<std::time_t>(sec);
        std::tm tm{};
        bool ok = false;
#if defined(_WIN32)
        ok = localtime_s(&tm, &time) == 0;
#else
        ok = localtime_r(&time, &tm) != nullptr;
#endif
        if (ok) return CivilDate{tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday};
    }
    const int offset = offset_seconds(epoch_ms);
    sec += offset;
    if (sec < 0) sec = 0;
    return civil_from_days(sec / 86400);
}

}  // namespace burndot
