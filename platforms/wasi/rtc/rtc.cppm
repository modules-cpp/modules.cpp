// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <chrono>
#include <cstdint>

export module platform.wasi.rtc;

import mm.rtc;

export namespace platform::wasi::rtc_testing {

// The first second a reading is trusted: 2026-01-01T00:00:00Z.
inline constexpr std::int64_t trusted_from = 1'767'225'600;

// Seconds since 1970-01-01T00:00:00Z as UTC calendar fields, weekday from
// Sunday. Negative seconds are before 1970.
[[nodiscard]] mm::rtc::DateTime civil(std::int64_t seconds);

[[nodiscard]] bool trusted_at(std::int64_t seconds);

}  // namespace platform::wasi::rtc_testing

// A named, non-exported namespace rather than an unnamed one: Clang emits an
// interface unit's unnamed-namespace objects again in every importer, and a
// provider object must exist exactly once.
namespace platform::wasi::rtc_provider {

class WasiClock final : public mm::rtc::Clock {
public:
    [[nodiscard]] mm::rtc::Status initialize() override {
        initialized_ = true;
        return mm::rtc::Status::Ok;
    }

    [[nodiscard]] mm::rtc::Status read(mm::rtc::DateTime& value, bool& trusted) override {
        if (!initialized_) return mm::rtc::Status::NotInitialized;
        const auto now = std::chrono::system_clock::now();
        const auto seconds =
            std::chrono::floor<std::chrono::seconds>(now.time_since_epoch()).count();
        value = rtc_testing::civil(seconds);
        trusted = rtc_testing::trusted_at(seconds);
        return mm::rtc::Status::Ok;
    }

    // A guest has no way to set the host's clock.
    [[nodiscard]] mm::rtc::Status write(const mm::rtc::DateTime&) override {
        if (!initialized_) return mm::rtc::Status::NotInitialized;
        return mm::rtc::Status::Unsupported;
    }

private:
    bool initialized_ = false;
};

WasiClock clock;
struct Register { Register() { mm::rtc::set_clock(clock); } };
const Register registered;

}  // namespace platform::wasi::rtc_provider

namespace platform::wasi::rtc_testing {

// Days since 1970-01-01 to a proleptic Gregorian date, by whole 400-year eras
// (H. Hinnant's civil_from_days), so no <ctime> and no time zone.
mm::rtc::DateTime civil(std::int64_t seconds) {
    std::int64_t days = seconds / 86400;
    std::int64_t rest = seconds % 86400;
    if (rest < 0) {
        rest += 86400;
        --days;
    }
    const std::int64_t z = days + 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const std::int64_t doe = z - era * 146097;
    const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const std::int64_t mp = (5 * doy + 2) / 153;
    const std::int64_t day = doy - (153 * mp + 2) / 5 + 1;
    const std::int64_t month = mp < 10 ? mp + 3 : mp - 9;
    const std::int64_t year = yoe + era * 400 + (month <= 2 ? 1 : 0);
    std::int64_t weekday = (days + 4) % 7;    // 1970-01-01 was a Thursday
    if (weekday < 0) weekday += 7;
    mm::rtc::DateTime value;
    value.year = static_cast<unsigned int>(year);
    value.month = static_cast<unsigned int>(month);
    value.day = static_cast<unsigned int>(day);
    value.weekday = static_cast<unsigned int>(weekday);
    value.hour = static_cast<unsigned int>(rest / 3600);
    value.minute = static_cast<unsigned int>(rest % 3600 / 60);
    value.second = static_cast<unsigned int>(rest % 60);
    return value;
}

bool trusted_at(std::int64_t seconds) { return seconds >= trusted_from; }

}  // namespace platform::wasi::rtc_testing
