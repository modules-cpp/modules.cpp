// platform.wasi.rtc: conversion, trust, and the provider seam.
//
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <cstdint>

import mm.rtc;
import mm.test;
import platform.wasi.rtc;

namespace {

using mm::test::expect;
using platform::wasi::rtc_testing::civil;

[[nodiscard]] bool is(const mm::rtc::DateTime& v, unsigned int year, unsigned int month,
                      unsigned int day, unsigned int hour, unsigned int minute,
                      unsigned int second, unsigned int weekday) {
    return v.year == year && v.month == month && v.day == day && v.hour == hour &&
           v.minute == minute && v.second == second && v.weekday == weekday;
}

void converts_known_instants() {
    expect(is(civil(0), 1970, 1, 1, 0, 0, 0, 4), "the epoch is Thursday 1970-01-01");
    expect(is(civil(-1), 1969, 12, 31, 23, 59, 59, 3), "a second earlier is the Wednesday before");
    expect(is(civil(951'782'400), 2000, 2, 29, 0, 0, 0, 2), "2000-02-29, a leap day");
    expect(is(civil(1'700'000'000), 2023, 11, 14, 22, 13, 20, 2), "a known instant");
    expect(is(civil(4'102'444'799), 2099, 12, 31, 23, 59, 59, 4), "the end of 2099");
    expect(is(civil(-2'207'520'000), 1900, 1, 18, 0, 0, 0, 4), "1900, not a leap year");
}

void trust_starts_in_2026() {
    using platform::wasi::rtc_testing::trusted_at;
    using platform::wasi::rtc_testing::trusted_from;
    expect(is(civil(trusted_from), 2026, 1, 1, 0, 0, 0, 4), "the boundary is 2026-01-01");
    expect(!trusted_at(trusted_from - 1) && trusted_at(trusted_from),
           "a reading before it is untrusted, from it trusted");
}

void the_clock_reads_and_will_not_be_set() {
    auto& clock = mm::rtc::selected_clock();
    mm::rtc::DateTime value;
    bool trusted = false;
    expect(clock.read(value, trusted) == mm::rtc::Status::NotInitialized,
           "a read before initialize is NotInitialized");
    expect(clock.initialize() == mm::rtc::Status::Ok, "the WASI clock is the selected one");
    expect(clock.read(value, trusted) == mm::rtc::Status::Ok, "it reads");
    expect(trusted && value.year >= 2026 && value.month >= 1 && value.month <= 12 &&
               value.day >= 1 && value.day <= 31 && value.hour < 24 && value.minute < 60 &&
               value.second < 60 && value.weekday < 7,
           "the host clock is set, so the reading is trusted and well formed");
    expect(clock.write(value) == mm::rtc::Status::Unsupported, "a guest cannot set it");
}

const mm::test::case_ cases[] = {
    {"converts known instants", &converts_known_instants},
    {"trust starts in 2026", &trust_starts_in_2026},
    {"the clock reads and will not be set", &the_clock_reads_and_will_not_be_set},
};

const mm::test::registrar reg{"platform.wasi.rtc", cases};

}  // namespace
