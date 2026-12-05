// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cctype>
#include <charconv>
#include <climits>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

module mm.sketch;

import mm.mcu;
import mm.parse;
import mm.stdio;

namespace mm::sketch {

namespace {

Status from(mm::mcu::Status s) {
    switch (s) {
        case mm::mcu::Status::Ok: return Status::Ok;
        case mm::mcu::Status::BadArgument: return Status::BadArgument;
        case mm::mcu::Status::Unsupported: return Status::Unsupported;
        case mm::mcu::Status::Busy: return Status::Busy;
        case mm::mcu::Status::Timeout: return Status::Timeout;
        case mm::mcu::Status::TransportError: return Status::TransportError;
    }
    return Status::Unsupported;
}

Status from(mm::stdio::Status s) {
    switch (s) {
        case mm::stdio::Status::Ok: return Status::Ok;
        case mm::stdio::Status::BadArgument: return Status::BadArgument;
        case mm::stdio::Status::Unsupported: return Status::Unsupported;
        case mm::stdio::Status::NotInitialized: return Status::NotInitialized;
        case mm::stdio::Status::Busy: return Status::Busy;
        case mm::stdio::Status::Timeout: return Status::Timeout;
        case mm::stdio::Status::TransportError: return Status::TransportError;
        // Arduino's Serial has no end of input: available() stays 0.
        case mm::stdio::Status::EndOfInput: return Status::Ok;
    }
    return Status::Unsupported;
}

static Status latched_error_ = Status::Ok;
static const char* latched_call_ = "";
static const char* active_call_ = nullptr;

struct CallScope {
    const char* prev_;
    bool set_;
    explicit CallScope(const char* name) : prev_(active_call_), set_(false) {
        if (!active_call_) {
            active_call_ = name;
            set_ = true;
        }
    }
    ~CallScope() {
        if (set_) {
            active_call_ = prev_;
        }
    }
};

void record_failure(Status s, const char* default_call) {
    if (s != Status::Ok && latched_error_ == Status::Ok) {
        latched_error_ = s;
        latched_call_ = active_call_ ? active_call_ : default_call;
    }
}

uint64_t div128_64(uint64_t hi, uint64_t lo, uint64_t w) {
    if (w == 0) return 0;
    if (hi >= w) return UINT64_MAX;
    uint64_t rem = hi;
    uint64_t quot = 0;
    for (int i = 63; i >= 0; --i) {
        const uint64_t carry = rem >> 63;
        rem = (rem << 1) | ((lo >> i) & 1ULL);
        if (carry != 0 || rem >= w) {
            rem -= w;
            quot |= (1ULL << i);
        }
    }
    return quot;
}

void mul64_64(uint64_t u, uint64_t v, uint64_t& hi, uint64_t& lo) {
    const uint64_t u1 = u >> 32;
    const uint64_t u0 = u & 0xFFFFFFFFULL;
    const uint64_t v1 = v >> 32;
    const uint64_t v0 = v & 0xFFFFFFFFULL;

    const uint64_t t0 = u0 * v0;
    const uint64_t t1 = u0 * v1;
    const uint64_t t2 = u1 * v0;
    const uint64_t t3 = u1 * v1;

    uint64_t mid = t1 + (t0 >> 32);
    uint64_t carry = (mid < t1) ? 1ULL : 0ULL;
    mid += t2;
    if (mid < t2) {
        carry += 1ULL;
    }

    hi = t3 + (mid >> 32) + (carry << 32);
    lo = (t0 & 0xFFFFFFFFULL) | (mid << 32);
}

static bool exit_requested_ = false;
static int exit_code_ = 0;

static mm::stdio::Status console_init_status_ = mm::stdio::Status::NotInitialized;

constexpr std::size_t ring_capacity = 64;
static std::byte ring_buffer_[ring_capacity];
static std::size_t ring_head_ = 0;
static std::size_t ring_tail_ = 0;
static std::size_t ring_count_ = 0;

bool fill_ring() {
    if (ring_count_ >= ring_capacity) return true;
    auto& console = mm::stdio::selected_console();
    std::byte temp[ring_capacity];
    const std::size_t space = ring_capacity - ring_count_;
    std::size_t read_count = 0;
    const auto status = console.read(std::span{temp, space}, read_count);
    // The end of input is not a failure to Serial: nothing more arrives, and
    // available() stays 0.
    if (status == mm::stdio::Status::EndOfInput) return true;
    if (status != mm::stdio::Status::Ok) {
        record_failure(from(status), "Serial.read");
        return false;
    }
    if (read_count > 0) {
        for (std::size_t i = 0; i < read_count; ++i) {
            ring_buffer_[ring_head_] = temp[i];
            ring_head_ = (ring_head_ + 1) % ring_capacity;
            ++ring_count_;
        }
    }
    return true;
}

static bool dispatching_ = false;
// Set between noInterrupts and interrupts: dispatch leaves the attached
// handlers' edges latched until it is cleared.
static bool interrupts_held_ = false;

static std::minstd_rand random_engine_{1};

using SerialCallback = void (*)();
static SerialCallback serial_callback_ = nullptr;

struct InterruptEntry {
    bool active = false;
    unsigned int pin = 0;
    void (*handler)() = nullptr;
    unsigned int generation = 0;
};

constexpr std::size_t max_interrupts = 8;
static InterruptEntry interrupt_table_[max_interrupts]{};

constexpr std::size_t pin_pull_count = 64;
static mm::mcu::Pull pin_pulls_[pin_pull_count]{};

mm::mcu::SpiMode to_mcu_spi_mode(SpiMode mode) {
    switch (mode) {
        case SpiMode::Mode0: return mm::mcu::SpiMode::Mode0;
        case SpiMode::Mode1: return mm::mcu::SpiMode::Mode1;
        case SpiMode::Mode2: return mm::mcu::SpiMode::Mode2;
        case SpiMode::Mode3: return mm::mcu::SpiMode::Mode3;
    }
    return mm::mcu::SpiMode::Mode0;
}

mm::mcu::BitOrder to_mcu_bit_order(BitOrder order) {
    switch (order) {
        case MSBFIRST: return mm::mcu::BitOrder::MostSignificantFirst;
        case LSBFIRST: return mm::mcu::BitOrder::LeastSignificantFirst;
    }
    return mm::mcu::BitOrder::MostSignificantFirst;
}

static bool spi_begun_ = false;
static SPISettings spi_current_settings_{};

constexpr std::size_t wire_buffer_capacity = 32;
constexpr unsigned int wire_bus_count = 3;

// One I2C bus as a sketch sees it: Wire is bus 0 on the board's I2C wiring,
// Wire1 bus 1 on its second. setSDA and setSCL replace a wiring's pins before
// begin; the instance stays the bus's own.
struct WireState {
    bool begun = false;
    unsigned long clock = 100'000;
    unsigned int tx_address = 0;
    bool transmitting = false;
    bool tx_overflow = false;
    bool pending_write_read = false;
    std::byte tx_buf[wire_buffer_capacity]{};
    std::size_t tx_len = 0;
    std::byte rx_buf[wire_buffer_capacity]{};
    std::size_t rx_len = 0;
    std::size_t rx_head = 0;
    std::optional<unsigned int> sda;
    std::optional<unsigned int> scl;
    std::optional<mm::mcu::I2cWiring> wiring;  // the one begin configured
};

static WireState wire_states_[wire_bus_count];

// The call name a diagnostic carries: Wire.x for bus 0, Wire1.x for bus 1.
struct WireNames {
    const char* begin;
    const char* end;
    const char* set_clock;
    const char* set_sda;
    const char* set_scl;
    const char* begin_transmission;
    const char* write;
    const char* end_transmission;
    const char* request_from;
    const char* available;
    const char* read;
    const char* peek;
    const char* flush;
};

constexpr WireNames wire_names_[wire_bus_count] = {
    {"Wire.begin", "Wire.end", "Wire.setClock", "Wire.setSDA", "Wire.setSCL",
     "Wire.beginTransmission", "Wire.write", "Wire.endTransmission",
     "Wire.requestFrom", "Wire.available", "Wire.read", "Wire.peek", "Wire.flush"},
    {"Wire1.begin", "Wire1.end", "Wire1.setClock", "Wire1.setSDA", "Wire1.setSCL",
     "Wire1.beginTransmission", "Wire1.write", "Wire1.endTransmission",
     "Wire1.requestFrom", "Wire1.available", "Wire1.read", "Wire1.peek", "Wire1.flush"},
    {"Wire2.begin", "Wire2.end", "Wire2.setClock", "Wire2.setSDA", "Wire2.setSCL",
     "Wire2.beginTransmission", "Wire2.write", "Wire2.endTransmission",
     "Wire2.requestFrom", "Wire2.available", "Wire2.read", "Wire2.peek", "Wire2.flush"},
};

// The board's default wiring for a bus, if it has one. No board has one for
// Wire2.
std::optional<mm::mcu::I2cWiring> board_wiring(unsigned int bus) {
    const auto board = mm::mcu::board();
    if (bus == 0) return board.i2c;
    if (bus == 1) return board.second_i2c;
    return std::nullopt;
}

// Serial1 and Serial2: a hardware UART each, with pins chosen by setTX and
// setRX before begin, and a receive buffer that available fills.
constexpr unsigned int serial_port_count = 3;  // index 0 unused: ports are 1 and 2
constexpr std::size_t serial_buffer_capacity = 64;

struct SerialState {
    bool begun = false;
    std::optional<unsigned int> tx;
    std::optional<unsigned int> rx;
    std::optional<mm::mcu::UartWiring> wiring;
    std::byte buffer[serial_buffer_capacity]{};
    std::size_t head = 0;
    std::size_t length = 0;
};

static SerialState serial_states_[serial_port_count];

struct SerialNames {
    const char* begin;
    const char* end;
    const char* write;
    const char* read;
};

constexpr SerialNames serial_names_[serial_port_count] = {
    {"Serial.begin", "Serial.end", "Serial.write", "Serial.read"},
    {"Serial1.begin", "Serial1.end", "Serial1.write", "Serial1.read"},
    {"Serial2.begin", "Serial2.end", "Serial2.write", "Serial2.read"},
};

std::optional<mm::mcu::UartWiring> board_uart(unsigned int port) {
    const auto board = mm::mcu::board();
    if (port == 1) return board.uart;
    if (port == 2) return board.second_uart;
    return std::nullopt;
}

// Moves what has arrived into the port's buffer, keeping what is unread.
void fill_serial(unsigned int port) {
    if (port < 1 || port >= serial_port_count) return;
    auto& state = serial_states_[port];
    if (!state.begun || !state.wiring) return;
    if (state.head > 0) {
        for (std::size_t i = 0; i < state.length; ++i)
            state.buffer[i] = state.buffer[state.head + i];
        state.head = 0;
    }
    const std::span<std::byte> room{state.buffer + state.length,
                                    serial_buffer_capacity - state.length};
    if (room.empty()) return;
    std::size_t count = 0;
    const auto st = mm::mcu::uart_read(state.wiring->instance, room, count);
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), serial_names_[port].read);
        return;
    }
    state.length += count;
}

void reset_wire(WireState& state) {
    state.begun = false;
    state.transmitting = false;
    state.tx_overflow = false;
    state.pending_write_read = false;
    state.tx_len = 0;
    state.rx_len = 0;
    state.rx_head = 0;
}

bool flush_pending_wire_write(unsigned int bus) {
    if (bus >= wire_bus_count) return true;
    auto& state = wire_states_[bus];
    if (!state.pending_write_read) return true;
    state.pending_write_read = false;
    bool ok = true;
    if (state.wiring && state.tx_len > 0) {
        const auto st = mm::mcu::i2c_write(state.wiring->instance, state.tx_address,
                                           std::span<const std::byte>(state.tx_buf, state.tx_len));
        if (st != mm::mcu::Status::Ok) {
            const char* const saved_call = active_call_;
            active_call_ = nullptr;
            record_failure(from(st), wire_names_[bus].end_transmission);
            active_call_ = saved_call;
            ok = false;
        }
    }
    state.tx_len = 0;
    return ok;
}

bool flush_pending_wire_writes() {
    bool ok = true;
    for (unsigned int bus = 0; bus < wire_bus_count; ++bus)
        ok = flush_pending_wire_write(bus) && ok;
    return ok;
}

static unsigned int analog_read_resolution_ = 10;
static unsigned int analog_write_resolution_ = 8;

constexpr std::uint64_t default_pwm_period_ns = 2'040'816; // 490 Hz

constexpr std::size_t max_pwm_outputs = 64;
struct PwmState {
    bool configured = false;
    std::uint64_t period_ns = 0;
};
static PwmState pwm_states_[max_pwm_outputs]{};

constexpr std::size_t max_adc_channels = 64;
static bool adc_configured_[max_adc_channels]{};

struct ActiveTone {
    bool active = false;
    unsigned int pin = 0;
    unsigned int output = 0;
    bool has_deadline = false;
    unsigned long start_ms = 0;
    unsigned long duration_ms = 0;
};
constexpr std::size_t max_tones = 8;
static ActiveTone active_tones_[max_tones]{};

void check_tones() {
    unsigned long now = 0;
    if (mm::mcu::ticks_ms(now) == mm::mcu::Status::Ok) {
        for (std::size_t i = 0; i < max_tones; ++i) {
            if (active_tones_[i].active && active_tones_[i].has_deadline) {
                const unsigned long elapsed = now - active_tones_[i].start_ms;
                if (elapsed >= active_tones_[i].duration_ms) {
                    const char* const saved_call = active_call_;
                    active_call_ = nullptr;
                    noTone(active_tones_[i].pin);
                    active_call_ = saved_call;
                }
            }
        }
    }
}

const mm::mcu::AdcChannel* find_adc_channel(unsigned int pin, unsigned int& channel) {
    const auto desc = mm::mcu::adc_description();
    if (mm::mcu::adc_channel_for_gpio(pin, channel) == mm::mcu::Status::Ok) {
        for (const auto& ch : desc.channels) {
            if (ch.number == channel) {
                return &ch;
            }
        }
    }
    for (const auto& ch : desc.channels) {
        if (ch.number == pin) {
            channel = pin;
            return &ch;
        }
    }
    return nullptr;
}

const mm::mcu::PwmOutput* find_pwm_output(unsigned int pin, unsigned int& output) {
    const auto desc = mm::mcu::pwm_description();
    if (mm::mcu::pwm_output_for_gpio(pin, output) == mm::mcu::Status::Ok) {
        for (const auto& out : desc.outputs) {
            if (out.number == output) {
                return &out;
            }
        }
    }
    for (const auto& out : desc.outputs) {
        if (out.number == pin) {
            output = pin;
            return &out;
        }
    }
    return nullptr;
}

} // namespace

Status lastError() {
    return latched_error_;
}

const char* lastCall() {
    return latched_call_;
}

void clearError() {
    latched_error_ = Status::Ok;
    latched_call_ = "";
}

void requestExit(int code) {
    exit_requested_ = true;
    exit_code_ = code;
}

bool exitRequested() {
    return exit_requested_;
}

int exitCode() {
    return exit_code_;
}

void onSerial(void (*fn)()) {
    serial_callback_ = fn;
}

void dispatch() {
    if (dispatching_) return;
    dispatching_ = true;

    fill_ring();
    check_tones();

    unsigned int snapshot_generations[max_interrupts];
    for (std::size_t i = 0; i < max_interrupts; ++i) {
        snapshot_generations[i] = interrupt_table_[i].generation;
    }

    for (std::size_t i = 0; i < max_interrupts; ++i) {
        if (exit_requested_ || interrupts_held_) break;
        if (!interrupt_table_[i].active) {
            continue;
        }
        if (interrupt_table_[i].generation != snapshot_generations[i]) {
            continue;
        }
        const unsigned int pin = interrupt_table_[i].pin;
        bool pending = false;
        const auto status = mm::mcu::gpio_take(pin, pending);
        if (status != mm::mcu::Status::Ok) {
            record_failure(from(status), "dispatch");
            continue;
        }
        if (pending && interrupt_table_[i].active &&
            interrupt_table_[i].generation == snapshot_generations[i]) {
            auto handler = interrupt_table_[i].handler;
            if (handler) {
                const char* const saved_call = active_call_;
                active_call_ = nullptr;
                handler();
                active_call_ = saved_call;
                if (exit_requested_) break;
            }
        }
    }

    if (!exit_requested_ && serial_callback_ && ring_count_ > 0) {
        serial_callback_();
    }

    dispatching_ = false;
}

int run(Setup setup, Loop loop) {
    exit_requested_ = false;
    exit_code_ = 0;
    ring_head_ = 0;
    ring_tail_ = 0;
    ring_count_ = 0;
    serial_callback_ = nullptr;
    Serial.setTimeout(1000);
    dispatching_ = false;
    interrupts_held_ = false;
    spi_begun_ = false;
    for (auto& state : wire_states_) {
        reset_wire(state);
        state.sda.reset();
        state.scl.reset();
        state.wiring.reset();
    }
    for (auto& state : serial_states_) state = {};
    analog_read_resolution_ = 10;
    analog_write_resolution_ = 8;

    for (std::size_t i = 0; i < max_pwm_outputs; ++i) {
        if (pwm_states_[i].configured) {
            const auto st = mm::mcu::pwm_release(i);
            if (st == mm::mcu::Status::Ok) {
                pwm_states_[i] = {};
            } else {
                record_failure(from(st), "run");
            }
        }
    }
    for (std::size_t i = 0; i < max_adc_channels; ++i) {
        if (adc_configured_[i]) {
            const auto st = mm::mcu::adc_release(i);
            if (st == mm::mcu::Status::Ok) {
                adc_configured_[i] = false;
            } else {
                record_failure(from(st), "run");
            }
        }
    }
    for (std::size_t i = 0; i < max_tones; ++i) {
        if (active_tones_[i].active) {
            if (active_tones_[i].output < max_pwm_outputs &&
                !pwm_states_[active_tones_[i].output].configured) {
                active_tones_[i] = {};
            }
        }
    }

    for (std::size_t i = 0; i < pin_pull_count; ++i) {
        pin_pulls_[i] = mm::mcu::Pull::None;
    }

    auto& console = mm::stdio::selected_console();
    console_init_status_ = console.initialize();

    if (setup) {
        setup();
    }

    while (!exit_requested_) {
        if (loop) {
            loop();
        }
        if (exit_requested_) {
            break;
        }
        dispatch();
    }

    flush_pending_wire_writes();
    for (unsigned int port = 1; port < serial_port_count; ++port) {
        auto& state = serial_states_[port];
        if (state.begun && state.wiring) {
            const auto st = mm::mcu::uart_release(state.wiring->instance);
            if (st != mm::mcu::Status::Ok) record_failure(from(st), "run");
        }
        state.begun = false;
    }
    for (std::size_t i = 0; i < max_pwm_outputs; ++i) {
        if (pwm_states_[i].configured) {
            const auto st = mm::mcu::pwm_release(i);
            if (st == mm::mcu::Status::Ok) {
                pwm_states_[i] = {};
            } else {
                record_failure(from(st), "run");
            }
        }
    }
    for (std::size_t i = 0; i < max_adc_channels; ++i) {
        if (adc_configured_[i]) {
            const auto st = mm::mcu::adc_release(i);
            if (st == mm::mcu::Status::Ok) {
                adc_configured_[i] = false;
            } else {
                record_failure(from(st), "run");
            }
        }
    }
    for (std::size_t i = 0; i < max_tones; ++i) {
        if (active_tones_[i].active) {
            if (active_tones_[i].output < max_pwm_outputs &&
                !pwm_states_[active_tones_[i].output].configured) {
                active_tones_[i] = {};
            }
        }
    }
    const int code = exit_code_;
    exit_requested_ = false;
    exit_code_ = 0;
    return code;
}

bool pinMode(unsigned int pin, Mode mode) {
    CallScope scope{"pinMode"};
    mm::mcu::Direction dir = mm::mcu::Direction::In;
    mm::mcu::Pull pull = mm::mcu::Pull::None;
    switch (mode) {
        case INPUT:
            dir = mm::mcu::Direction::In; pull = mm::mcu::Pull::None; break;
        case OUTPUT:
            dir = mm::mcu::Direction::Out; pull = mm::mcu::Pull::None; break;
        case INPUT_PULLUP:
            dir = mm::mcu::Direction::In; pull = mm::mcu::Pull::Up; break;
        case INPUT_PULLDOWN:
            dir = mm::mcu::Direction::In; pull = mm::mcu::Pull::Down; break;
    }
    const auto status = mm::mcu::gpio_configure(pin, dir, pull);
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "pinMode");
        return false;
    }
    if (pin < pin_pull_count) {
        pin_pulls_[pin] = pull;
    }
    return true;
}

bool digitalWrite(unsigned int pin, Level level) {
    CallScope scope{"digitalWrite"};
    const auto status = mm::mcu::gpio_write(pin, level == HIGH);
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "digitalWrite");
        return false;
    }
    return true;
}

Level digitalRead(unsigned int pin) {
    CallScope scope{"digitalRead"};
    bool high = false;
    const auto status = mm::mcu::gpio_read(pin, high);
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "digitalRead");
        return LOW;
    }
    return high ? HIGH : LOW;
}

namespace {

constexpr std::size_t usb_sector_size = 512;
std::uint32_t usb_storage_sectors_ = 0;

}  // namespace

bool usbStoragePresent() {
    CallScope scope{"usbStoragePresent"};
    bool present = false;
    const auto status = mm::mcu::storage_poll(present);
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "usbStoragePresent");
        return false;
    }
    return present;
}

bool usbStorageBegin(unsigned long timeout_ms) {
    CallScope scope{"usbStorageBegin"};
    usb_storage_sectors_ = 0;
    const unsigned long start = millis();
    while (true) {
        bool present = false;
        const auto status = mm::mcu::storage_poll(present);
        if (status != mm::mcu::Status::Ok) {
            record_failure(from(status), "usbStorageBegin");
            return false;
        }
        if (present) {
            mm::mcu::StorageGeometry geometry;
            const auto read = mm::mcu::storage_geometry(geometry);
            if (read != mm::mcu::Status::Ok) {
                record_failure(from(read), "usbStorageBegin");
                return false;
            }
            if (geometry.block_size != usb_sector_size ||
                geometry.block_count > 0xffffffffULL) {
                record_failure(Status::Unsupported, "usbStorageBegin");
                return false;
            }
            usb_storage_sectors_ = static_cast<std::uint32_t>(geometry.block_count);
            return true;
        }
        if (millis() - start >= timeout_ms) {
            record_failure(Status::Timeout, "usbStorageBegin");
            return false;
        }
        if (!delay(10)) return false;
    }
}

std::uint32_t usbStorageSectorCount() { return usb_storage_sectors_; }

bool usbStorageRead(std::uint32_t sector, byte* destination, std::size_t count) {
    CallScope scope{"usbStorageRead"};
    if (destination == nullptr || count == 0 ||
        count > std::numeric_limits<std::size_t>::max() / usb_sector_size) {
        record_failure(Status::BadArgument, "usbStorageRead");
        return false;
    }
    const auto status = mm::mcu::storage_read(
        sector, std::span<std::byte>{reinterpret_cast<std::byte*>(destination),
                                     count * usb_sector_size});
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "usbStorageRead");
        return false;
    }
    return true;
}

bool usbStorageWrite(std::uint32_t sector, const byte* source, std::size_t count) {
    CallScope scope{"usbStorageWrite"};
    if (source == nullptr || count == 0 ||
        count > std::numeric_limits<std::size_t>::max() / usb_sector_size) {
        record_failure(Status::BadArgument, "usbStorageWrite");
        return false;
    }
    const auto status = mm::mcu::storage_write(
        sector, std::span<const std::byte>{reinterpret_cast<const std::byte*>(source),
                                           count * usb_sector_size});
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "usbStorageWrite");
        return false;
    }
    return true;
}

SpiPin::operator unsigned int() const {
    const auto board = mm::mcu::board();
    if (!board.spi) return no_pin;
    switch (role) {
        case Role::Select: return board.spi->chip_select_gpio.value_or(no_pin);
        case Role::Transmit: return board.spi->transmit_gpio;
        case Role::Receive: return board.spi->receive_gpio.value_or(no_pin);
        case Role::Clock: return board.spi->clock_gpio;
    }
    return no_pin;
}

bool hasBuiltinLed() {
    return mm::mcu::board().led.has_value();
}

bool pinMode(Led, Mode mode) {
    CallScope scope{"pinMode"};
    const auto desc = mm::mcu::board();
    if (!desc.led) {
        record_failure(Status::Unsupported, "pinMode");
        return false;
    }
    return pinMode(desc.led->gpio, mode);
}

bool digitalWrite(Led, Level level) {
    CallScope scope{"digitalWrite"};
    const auto desc = mm::mcu::board();
    if (!desc.led) {
        record_failure(Status::Unsupported, "digitalWrite");
        return false;
    }
    return digitalWrite(desc.led->gpio, level);
}

Level digitalRead(Led) {
    CallScope scope{"digitalRead"};
    const auto desc = mm::mcu::board();
    if (!desc.led) {
        record_failure(Status::Unsupported, "digitalRead");
        return LOW;
    }
    return digitalRead(desc.led->gpio);
}

bool ledOn() {
    CallScope scope{"ledOn"};
    const auto desc = mm::mcu::board();
    if (!desc.led) {
        record_failure(Status::Unsupported, "ledOn");
        return false;
    }
    const Level level = desc.led->active_high ? HIGH : LOW;
    return digitalWrite(desc.led->gpio, level);
}

bool ledOff() {
    CallScope scope{"ledOff"};
    const auto desc = mm::mcu::board();
    if (!desc.led) {
        record_failure(Status::Unsupported, "ledOff");
        return false;
    }
    const Level level = desc.led->active_high ? LOW : HIGH;
    return digitalWrite(desc.led->gpio, level);
}

int analogRead(unsigned int pin) {
    CallScope scope{"analogRead"};
    const auto desc = mm::mcu::adc_description();
    if (desc.channels.empty()) {
        record_failure(Status::Unsupported, "analogRead");
        return 0;
    }
    unsigned int channel = 0;
    const auto* entry = find_adc_channel(pin, channel);
    if (!entry) {
        record_failure(Status::BadArgument, "analogRead");
        return 0;
    }
    if (channel >= max_adc_channels) {
        record_failure(Status::Unsupported, "analogRead");
        return 0;
    }

    const auto status = mm::mcu::adc_configure(channel);
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "analogRead");
        return 0;
    }
    adc_configured_[channel] = true;

    unsigned int raw_count = 0;
    const auto read_status = mm::mcu::adc_read(channel, raw_count);
    if (read_status != mm::mcu::Status::Ok) {
        record_failure(from(read_status), "analogRead");
        return 0;
    }

    const unsigned int hw_bits = entry->bits;
    const unsigned int target_bits = analog_read_resolution_;
    unsigned int scaled = raw_count;
    if (hw_bits != 0 && target_bits != 0) {
        if (target_bits < hw_bits) {
            scaled = raw_count >> (hw_bits - target_bits);
        } else if (target_bits > hw_bits) {
            scaled = raw_count << (target_bits - hw_bits);
        }
    }
    return static_cast<int>(scaled);
}


void analogReadResolution(int bits) {
    CallScope scope{"analogReadResolution"};
    if (bits < 1 || bits > 31) {
        record_failure(Status::BadArgument, "analogReadResolution");
        return;
    }
    analog_read_resolution_ = static_cast<unsigned int>(bits);
}

void analogWrite(unsigned int pin, int value) {
    CallScope scope{"analogWrite"};
    const auto desc = mm::mcu::pwm_description();
    if (desc.outputs.empty()) {
        record_failure(Status::Unsupported, "analogWrite");
        return;
    }
    unsigned int output = 0;
    const auto* entry = find_pwm_output(pin, output);
    if (!entry) {
        record_failure(Status::BadArgument, "analogWrite");
        return;
    }
    if (output >= max_pwm_outputs) {
        record_failure(Status::Unsupported, "analogWrite");
        return;
    }

    bool need_configure = true;
    if (pwm_states_[output].configured) {
        if (pwm_states_[output].period_ns == default_pwm_period_ns) {
            need_configure = false;
        } else {
            const auto st = mm::mcu::pwm_release(output);
            if (st != mm::mcu::Status::Ok) {
                record_failure(from(st), "analogWrite");
                return;
            }
            pwm_states_[output].configured = false;
            pwm_states_[output].period_ns = 0;
        }
    }

    for (std::size_t i = 0; i < max_tones; ++i) {
        if (active_tones_[i].active && active_tones_[i].output == output) {
            active_tones_[i] = {};
        }
    }

    if (need_configure) {
        const auto st = mm::mcu::pwm_configure(output, default_pwm_period_ns);
        if (st != mm::mcu::Status::Ok) {
            record_failure(from(st), "analogWrite");
            return;
        }
        pwm_states_[output].configured = true;
        pwm_states_[output].period_ns = default_pwm_period_ns;
    }

    std::uint64_t actual_period_ns = 0;
    auto st = mm::mcu::pwm_period(output, actual_period_ns);
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), "analogWrite");
        return;
    }

    std::uint64_t duty_ns = 0;
    const std::uint64_t max_val = (analog_write_resolution_ >= 64)
                                      ? UINT64_MAX
                                      : ((1ULL << analog_write_resolution_) - 1);
    if (value <= 0) {
        duty_ns = 0;
    } else if (static_cast<std::uint64_t>(value) >= max_val) {
        duty_ns = actual_period_ns;
    } else {
        uint64_t hi = 0, lo = 0;
        mul64_64(actual_period_ns, static_cast<uint64_t>(value), hi, lo);
        duty_ns = div128_64(hi, lo, max_val);
    }

    st = mm::mcu::pwm_write(output, duty_ns);
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), "analogWrite");
    }
}

void analogWrite(Led, int value) {
    CallScope scope{"analogWrite"};
    const auto board = mm::mcu::board();
    if (!board.led) {
        record_failure(Status::Unsupported, "analogWrite");
        return;
    }
    analogWrite(board.led->gpio, value);
}

void analogWriteResolution(int bits) {
    CallScope scope{"analogWriteResolution"};
    if (bits < 1 || bits > 31) {
        record_failure(Status::BadArgument, "analogWriteResolution");
        return;
    }
    analog_write_resolution_ = static_cast<unsigned int>(bits);
}

void tone(unsigned int pin, unsigned int frequency, unsigned long duration) {
    CallScope scope{"tone"};
    if (frequency == 0) {
        noTone(pin);
        return;
    }
    if (duration > (ULONG_MAX / 2UL)) {
        record_failure(Status::BadArgument, "tone");
        return;
    }
    const auto desc = mm::mcu::pwm_description();
    if (desc.outputs.empty()) {
        record_failure(Status::Unsupported, "tone");
        return;
    }
    unsigned int output = 0;
    const auto* entry = find_pwm_output(pin, output);
    if (!entry) {
        record_failure(Status::BadArgument, "tone");
        return;
    }
    if (output >= max_pwm_outputs) {
        record_failure(Status::Unsupported, "tone");
        return;
    }

    const std::uint64_t period_ns = 1'000'000'000ULL / frequency;
    if (period_ns == 0) {
        record_failure(Status::BadArgument, "tone");
        return;
    }

    std::size_t slot = max_tones;
    for (std::size_t i = 0; i < max_tones; ++i) {
        if (active_tones_[i].active && active_tones_[i].output == output) {
            slot = i;
            break;
        }
    }
    if (slot == max_tones) {
        for (std::size_t i = 0; i < max_tones; ++i) {
            if (!active_tones_[i].active) {
                slot = i;
                break;
            }
        }
    }

    unsigned long now = 0;
    if (duration > 0) {
        if (slot == max_tones) {
            record_failure(Status::Busy, "tone");
            return;
        }
        const auto clk_st = mm::mcu::ticks_ms(now);
        if (clk_st != mm::mcu::Status::Ok) {
            record_failure(from(clk_st), "tone");
            return;
        }
    }

    bool need_configure = true;
    if (pwm_states_[output].configured) {
        if (pwm_states_[output].period_ns == period_ns) {
            need_configure = false;
        } else {
            const auto st = mm::mcu::pwm_release(output);
            if (st != mm::mcu::Status::Ok) {
                record_failure(from(st), "tone");
                return;
            }
            pwm_states_[output].configured = false;
            pwm_states_[output].period_ns = 0;
        }
    }

    if (need_configure) {
        const auto st = mm::mcu::pwm_configure(output, period_ns);
        if (st != mm::mcu::Status::Ok) {
            if (slot < max_tones && active_tones_[slot].output == output) {
                active_tones_[slot] = {};
            }
            record_failure(from(st), "tone");
            return;
        }
        pwm_states_[output].configured = true;
        pwm_states_[output].period_ns = period_ns;
    }

    std::uint64_t actual_period_ns = 0;
    auto st = mm::mcu::pwm_period(output, actual_period_ns);
    if (st != mm::mcu::Status::Ok) {
        if (slot < max_tones && active_tones_[slot].output == output) {
            active_tones_[slot] = {};
        }
        record_failure(from(st), "tone");
        return;
    }

    const std::uint64_t duty_ns = actual_period_ns / 2;
    st = mm::mcu::pwm_write(output, duty_ns);
    if (st != mm::mcu::Status::Ok) {
        if (slot < max_tones && active_tones_[slot].output == output) {
            active_tones_[slot] = {};
        }
        record_failure(from(st), "tone");
        return;
    }

    if (slot < max_tones) {
        active_tones_[slot].active = true;
        active_tones_[slot].pin = pin;
        active_tones_[slot].output = output;
        if (duration > 0) {
            active_tones_[slot].has_deadline = true;
            active_tones_[slot].start_ms = now;
            active_tones_[slot].duration_ms = duration;
        } else {
            active_tones_[slot].has_deadline = false;
            active_tones_[slot].start_ms = 0;
            active_tones_[slot].duration_ms = 0;
        }
    }
}

void noTone(unsigned int pin) {
    CallScope scope{"noTone"};
    const auto desc = mm::mcu::pwm_description();
    if (desc.outputs.empty()) {
        record_failure(Status::Unsupported, "noTone");
        return;
    }
    unsigned int output = 0;
    const auto* entry = find_pwm_output(pin, output);
    if (!entry) {
        record_failure(Status::BadArgument, "noTone");
        return;
    }
    if (output >= max_pwm_outputs) {
        record_failure(Status::Unsupported, "noTone");
        return;
    }

    if (pwm_states_[output].configured) {
        const auto st = mm::mcu::pwm_release(output);
        if (st != mm::mcu::Status::Ok) {
            record_failure(from(st), "noTone");
            return;
        }
        pwm_states_[output].configured = false;
        pwm_states_[output].period_ns = 0;
    }

    for (std::size_t i = 0; i < max_tones; ++i) {
        if (active_tones_[i].active && active_tones_[i].output == output) {
            active_tones_[i] = {};
        }
    }
}

bool delay(unsigned long ms) {
    CallScope scope{"delay"};
    if (exit_requested_) return false;
    if (ms == 0) {
        dispatch();
        return !exit_requested_;
    }
    while (ms > 0) {
        if (exit_requested_) return false;
        const unsigned long slice = ms > 10 ? 10 : ms;
        const auto status = mm::mcu::delay_ms(slice);
        if (status != mm::mcu::Status::Ok) {
            record_failure(from(status), "delay");
            return false;
        }
        ms -= slice;
        dispatch();
        if (exit_requested_) return false;
    }
    return true;
}

unsigned long millis() {
    CallScope scope{"millis"};
    unsigned long ticks = 0;
    const auto status = mm::mcu::ticks_ms(ticks);
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "millis");
        return 0;
    }
    return ticks;
}

bool delayMicroseconds(unsigned int us) {
    CallScope scope{"delayMicroseconds"};
    if (exit_requested_) return false;
    const auto status = mm::mcu::delay_us(static_cast<unsigned long>(us));
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "delayMicroseconds");
        return false;
    }
    return true;
}

unsigned long micros() {
    CallScope scope{"micros"};
    unsigned long ticks = 0;
    const auto status = mm::mcu::ticks_us(ticks);
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "micros");
        return 0;
    }
    return ticks;
}

namespace {
unsigned long pulse_in_impl(const char* func_name, unsigned int pin, Level value, unsigned long timeout) {
    CallScope scope{func_name};
    if (exit_requested_) return 0;
    unsigned long start_micros = 0;
    const auto t_status = mm::mcu::ticks_us(start_micros);
    if (t_status != mm::mcu::Status::Ok) {
        record_failure(from(t_status), func_name);
        return 0;
    }

    // 1. Wait for any previous pulse to finish (pin != value)
    while (!exit_requested_) {
        bool pin_state = false;
        const auto r_status = mm::mcu::gpio_read(pin, pin_state);
        if (r_status != mm::mcu::Status::Ok) {
            record_failure(from(r_status), func_name);
            return 0;
        }
        const Level cur = pin_state ? HIGH : LOW;
        if (cur != value) break;

        unsigned long now = 0;
        if (mm::mcu::ticks_us(now) != mm::mcu::Status::Ok) {
            record_failure(from(t_status), func_name);
            return 0;
        }
        if (now - start_micros >= timeout) return 0;
    }
    if (exit_requested_) return 0;

    // 2. Wait for pulse to start (pin == value)
    unsigned long pulse_start = 0;
    while (!exit_requested_) {
        bool pin_state = false;
        const auto r_status = mm::mcu::gpio_read(pin, pin_state);
        if (r_status != mm::mcu::Status::Ok) {
            record_failure(from(r_status), func_name);
            return 0;
        }
        const Level cur = pin_state ? HIGH : LOW;
        if (cur == value) {
            if (mm::mcu::ticks_us(pulse_start) != mm::mcu::Status::Ok) {
                record_failure(from(t_status), func_name);
                return 0;
            }
            break;
        }

        unsigned long now = 0;
        if (mm::mcu::ticks_us(now) != mm::mcu::Status::Ok) {
            record_failure(from(t_status), func_name);
            return 0;
        }
        if (now - start_micros >= timeout) return 0;
    }
    if (exit_requested_) return 0;

    // 3. Wait for pulse to end (pin != value)
    while (!exit_requested_) {
        bool pin_state = false;
        const auto r_status = mm::mcu::gpio_read(pin, pin_state);
        if (r_status != mm::mcu::Status::Ok) {
            record_failure(from(r_status), func_name);
            return 0;
        }
        const Level cur = pin_state ? HIGH : LOW;
        if (cur != value) {
            unsigned long pulse_end = 0;
            if (mm::mcu::ticks_us(pulse_end) != mm::mcu::Status::Ok) {
                record_failure(from(t_status), func_name);
                return 0;
            }
            return pulse_end - pulse_start;
        }

        unsigned long now = 0;
        if (mm::mcu::ticks_us(now) != mm::mcu::Status::Ok) {
            record_failure(from(t_status), func_name);
            return 0;
        }
        if (now - start_micros >= timeout) return 0;
    }
    return 0;
}
} // namespace

unsigned long pulseIn(unsigned int pin, Level value, unsigned long timeout) {
    return pulse_in_impl("pulseIn", pin, value, timeout);
}

unsigned long pulseInLong(unsigned int pin, Level value, unsigned long timeout) {
    return pulse_in_impl("pulseInLong", pin, value, timeout);
}

byte shiftIn(unsigned int data_pin, unsigned int clock_pin, BitOrder bit_order) {
    CallScope scope{"shiftIn"};
    byte value = 0;
    for (unsigned int i = 0; i < 8; ++i) {
        digitalWrite(clock_pin, HIGH);
        const Level bit_val = digitalRead(data_pin);
        if (bit_val == HIGH) {
            if (bit_order == LSBFIRST) {
                value = static_cast<byte>(value | (1u << i));
            } else {
                value = static_cast<byte>(value | (1u << (7 - i)));
            }
        }
        digitalWrite(clock_pin, LOW);
    }
    return value;
}

void shiftOut(unsigned int data_pin, unsigned int clock_pin, BitOrder bit_order, byte val) {
    CallScope scope{"shiftOut"};
    for (unsigned int i = 0; i < 8; ++i) {
        Level bit_val = LOW;
        if (bit_order == LSBFIRST) {
            bit_val = ((val & (1u << i)) != 0) ? HIGH : LOW;
        } else {
            bit_val = ((val & (1u << (7 - i))) != 0) ? HIGH : LOW;
        }
        digitalWrite(data_pin, bit_val);
        digitalWrite(clock_pin, HIGH);
        digitalWrite(clock_pin, LOW);
    }
}

long sq(long x) {
    return x * x;
}

double sq(double x) {
    return x * x;
}

long constrain(long x, long a, long b) {
    if (x < a) return a;
    if (x > b) return b;
    return x;
}

double constrain(double x, double a, double b) {
    if (x < a) return a;
    if (x > b) return b;
    return x;
}

long map(long x, long in_min, long in_max, long out_min, long out_max) {
    if (in_max == in_min) {
        return out_min;
    }

    bool neg_in = false;
    uint64_t diff_x = 0;
    if (x >= in_min) {
        diff_x = static_cast<uint64_t>(x) - static_cast<uint64_t>(in_min);
    } else {
        neg_in = true;
        diff_x = static_cast<uint64_t>(in_min) - static_cast<uint64_t>(x);
    }

    bool neg_out_range = false;
    uint64_t range_out = 0;
    if (out_max >= out_min) {
        range_out = static_cast<uint64_t>(out_max) - static_cast<uint64_t>(out_min);
    } else {
        neg_out_range = true;
        range_out = static_cast<uint64_t>(out_min) - static_cast<uint64_t>(out_max);
    }

    bool neg_in_range = false;
    uint64_t range_in = 0;
    if (in_max >= in_min) {
        range_in = static_cast<uint64_t>(in_max) - static_cast<uint64_t>(in_min);
    } else {
        neg_in_range = true;
        range_in = static_cast<uint64_t>(in_min) - static_cast<uint64_t>(in_max);
    }

    const bool negative = (neg_in ^ neg_out_range ^ neg_in_range);

    uint64_t hi = 0;
    uint64_t lo = 0;
    mul64_64(diff_x, range_out, hi, lo);
    const uint64_t quot = div128_64(hi, lo, range_in);

    if (negative) {
        return static_cast<long>(static_cast<uint64_t>(out_min) - quot);
    }
    return static_cast<long>(static_cast<uint64_t>(out_min) + quot);
}

double map(double x, double in_min, double in_max, double out_min, double out_max) {
    if (in_max == in_min) {
        return out_min;
    }
    return (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min;
}

bool isAlpha(int c) {
    return std::isalpha(static_cast<unsigned char>(c)) != 0;
}

bool isAlphaNumeric(int c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0;
}

bool isAscii(int c) {
    return c >= 0 && c <= 127;
}

bool isControl(int c) {
    return std::iscntrl(static_cast<unsigned char>(c)) != 0;
}

bool isDigit(int c) {
    return std::isdigit(static_cast<unsigned char>(c)) != 0;
}

bool isGraph(int c) {
    return std::isgraph(static_cast<unsigned char>(c)) != 0;
}

bool isHexadecimalDigit(int c) {
    return std::isxdigit(static_cast<unsigned char>(c)) != 0;
}

bool isLowerCase(int c) {
    return std::islower(static_cast<unsigned char>(c)) != 0;
}

bool isPrintable(int c) {
    return std::isprint(static_cast<unsigned char>(c)) != 0;
}

bool isPunct(int c) {
    return std::ispunct(static_cast<unsigned char>(c)) != 0;
}

bool isSpace(int c) {
    return std::isspace(static_cast<unsigned char>(c)) != 0;
}

bool isUpperCase(int c) {
    return std::isupper(static_cast<unsigned char>(c)) != 0;
}

bool isWhitespace(int c) {
    return std::isblank(static_cast<unsigned char>(c)) != 0;
}

long random(long max) {
    if (max <= 0) return 0;
    const unsigned long umax = static_cast<unsigned long>(max);
    const unsigned long val = static_cast<unsigned long>(random_engine_()) % umax;
    return static_cast<long>(val);
}

long random(long min, long max) {
    if (min >= max) return min;
    const unsigned long span = static_cast<unsigned long>(max) - static_cast<unsigned long>(min);
    uint64_t rand_val = (static_cast<uint64_t>(random_engine_()) << 32) | static_cast<uint64_t>(random_engine_());
    const unsigned long offset = static_cast<unsigned long>(rand_val % span);
    return static_cast<long>(static_cast<unsigned long>(min) + offset);
}

void randomSeed(unsigned long seed) {
    if (seed == 0) {
        random_engine_.seed(1);
    } else {
        random_engine_.seed(seed);
    }
}

unsigned long bit(unsigned int n) {
    if (n >= sizeof(unsigned long) * 8) return 0;
    return 1ul << n;
}

unsigned int bitRead(unsigned char x, unsigned int n) {
    if (n >= 8) return 0;
    return (static_cast<unsigned int>(x) >> n) & 1u;
}

unsigned int bitRead(unsigned int x, unsigned int n) {
    if (n >= sizeof(unsigned int) * 8) return 0;
    return (x >> n) & 1u;
}

unsigned int bitRead(unsigned long x, unsigned int n) {
    if (n >= sizeof(unsigned long) * 8) return 0;
    return static_cast<unsigned int>((x >> n) & 1u);
}

void bitSet(unsigned char& x, unsigned int n) {
    if (n < 8) {
        x = static_cast<unsigned char>(x | (1u << n));
    }
}

void bitSet(unsigned int& x, unsigned int n) {
    if (n < sizeof(unsigned int) * 8) {
        x |= (1u << n);
    }
}

void bitSet(unsigned long& x, unsigned int n) {
    if (n < sizeof(unsigned long) * 8) {
        x |= (1ul << n);
    }
}

void bitClear(unsigned char& x, unsigned int n) {
    if (n < 8) {
        x = static_cast<unsigned char>(x & ~(1u << n));
    }
}

void bitClear(unsigned int& x, unsigned int n) {
    if (n < sizeof(unsigned int) * 8) {
        x &= ~(1u << n);
    }
}

void bitClear(unsigned long& x, unsigned int n) {
    if (n < sizeof(unsigned long) * 8) {
        x &= ~(1ul << n);
    }
}

void bitWrite(unsigned char& x, unsigned int n, byte b) {
    if (b != 0) {
        bitSet(x, n);
    } else {
        bitClear(x, n);
    }
}

void bitWrite(unsigned int& x, unsigned int n, byte b) {
    if (b != 0) {
        bitSet(x, n);
    } else {
        bitClear(x, n);
    }
}

void bitWrite(unsigned long& x, unsigned int n, byte b) {
    if (b != 0) {
        bitSet(x, n);
    } else {
        bitClear(x, n);
    }
}

void bitWrite(unsigned char& x, unsigned int n, Level b) {
    bitWrite(x, n, b == HIGH ? static_cast<byte>(1) : static_cast<byte>(0));
}

void bitWrite(unsigned int& x, unsigned int n, Level b) {
    bitWrite(x, n, b == HIGH ? static_cast<byte>(1) : static_cast<byte>(0));
}

void bitWrite(unsigned long& x, unsigned int n, Level b) {
    bitWrite(x, n, b == HIGH ? static_cast<byte>(1) : static_cast<byte>(0));
}

byte lowByte(unsigned char x) {
    return x;
}

byte lowByte(unsigned int x) {
    return static_cast<byte>(x & 0xFFu);
}

byte lowByte(unsigned long x) {
    return static_cast<byte>(x & 0xFFu);
}

byte highByte(unsigned char) {
    return 0;
}

byte highByte(unsigned int x) {
    return static_cast<byte>((x >> 8) & 0xFFu);
}

byte highByte(unsigned long x) {
    return static_cast<byte>((x >> 8) & 0xFFu);
}

bool attachInterrupt(unsigned int pin, void (*handler)(), Trigger trigger) {
    CallScope scope{"attachInterrupt"};
    if (!handler) {
        record_failure(Status::BadArgument, "attachInterrupt");
        return false;
    }
    mm::mcu::Edge edge = mm::mcu::Edge::Both;
    if (trigger == Trigger::Rising) {
        edge = mm::mcu::Edge::Rising;
    } else if (trigger == Trigger::Falling) {
        edge = mm::mcu::Edge::Falling;
    } else if (trigger == Trigger::Change) {
        edge = mm::mcu::Edge::Both;
    } else {
        record_failure(Status::BadArgument, "attachInterrupt");
        return false;
    }

    const mm::mcu::Pull pull = (pin < pin_pull_count) ? pin_pulls_[pin] : mm::mcu::Pull::None;

    int existing_slot = -1;
    int free_slot = -1;
    for (std::size_t i = 0; i < max_interrupts; ++i) {
        if (interrupt_table_[i].active && interrupt_table_[i].pin == pin) {
            existing_slot = static_cast<int>(i);
            break;
        }
        if (!interrupt_table_[i].active && free_slot == -1) {
            free_slot = static_cast<int>(i);
        }
    }

    if (existing_slot >= 0) {
        static_cast<void>(mm::mcu::gpio_unwatch(pin));
        const auto status = mm::mcu::gpio_watch(pin, pull, edge);
        if (status != mm::mcu::Status::Ok) {
            interrupt_table_[existing_slot].active = false;
            interrupt_table_[existing_slot].handler = nullptr;
            interrupt_table_[existing_slot].pin = 0;
            record_failure(from(status), "attachInterrupt");
            return false;
        }
        interrupt_table_[existing_slot].generation++;
        interrupt_table_[existing_slot].handler = handler;
        interrupt_table_[existing_slot].active = true;
        return true;
    }

    if (free_slot < 0) {
        record_failure(Status::Busy, "attachInterrupt");
        return false;
    }

    const auto status = mm::mcu::gpio_watch(pin, pull, edge);
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "attachInterrupt");
        return false;
    }
    interrupt_table_[free_slot].pin = pin;
    interrupt_table_[free_slot].handler = handler;
    interrupt_table_[free_slot].generation++;
    interrupt_table_[free_slot].active = true;
    return true;
}

bool attachInterrupt(int pin, void (*handler)(), Trigger trigger) {
    CallScope scope{"attachInterrupt"};
    if (pin < 0) {
        record_failure(Status::BadArgument, "attachInterrupt");
        return false;
    }
    return attachInterrupt(static_cast<unsigned int>(pin), handler, trigger);
}

bool detachInterrupt(unsigned int pin) {
    CallScope scope{"detachInterrupt"};
    for (std::size_t i = 0; i < max_interrupts; ++i) {
        if (interrupt_table_[i].active && interrupt_table_[i].pin == pin) {
            interrupt_table_[i].active = false;
            interrupt_table_[i].handler = nullptr;
            interrupt_table_[i].pin = 0;
            const auto status = mm::mcu::gpio_unwatch(pin);
            if (status != mm::mcu::Status::Ok) {
                record_failure(from(status), "detachInterrupt");
                return false;
            }
            return true;
        }
    }
    const auto status = mm::mcu::gpio_unwatch(pin);
    if (status != mm::mcu::Status::Ok) {
        record_failure(from(status), "detachInterrupt");
        return false;
    }
    return true;
}

bool detachInterrupt(int pin) {
    CallScope scope{"detachInterrupt"};
    if (pin < 0) {
        record_failure(Status::BadArgument, "detachInterrupt");
        return false;
    }
    return detachInterrupt(static_cast<unsigned int>(pin));
}

void noInterrupts() {
    interrupts_held_ = true;
}

void interrupts() {
    interrupts_held_ = false;
}

int digitalPinToInterrupt(int pin) {
    return pin;
}

unsigned int digitalPinToInterrupt(unsigned int pin) {
    return pin;
}

// Serial implementation
SerialPort Serial;

bool SerialPort::begin(unsigned long, unsigned int) {
    CallScope scope{"Serial.begin"};
    if (console_init_status_ == mm::stdio::Status::NotInitialized) {
        console_init_status_ = mm::stdio::selected_console().initialize();
    }
    if (console_init_status_ != mm::stdio::Status::Ok) {
        record_failure(from(console_init_status_), "Serial.begin");
        return false;
    }
    return true;
}

bool SerialPort::end() {
    return true;
}

namespace {
std::size_t serial_write(const byte* buffer, std::size_t size) {
    if (buffer == nullptr || size == 0) return 0;
    auto& console = mm::stdio::selected_console();
    std::span<const std::byte> bytes{reinterpret_cast<const std::byte*>(buffer), size};
    std::size_t offset = 0;
    constexpr unsigned int write_limit = 8;
    for (unsigned int attempt = 0; attempt < write_limit && offset < size; ++attempt) {
        std::size_t written = 0;
        const auto status = console.write(bytes.subspan(offset), written);
        if (status != mm::stdio::Status::Ok) {
            record_failure(from(status), "Serial.write");
            return offset;
        }
        offset += written;
    }
    if (offset < size) {
        record_failure(Status::Timeout, "Serial.write");
    }
    return offset;
}

struct Deadline {
    unsigned long start_ms = 0;
    unsigned long timeout_ms = 0;
    bool clock_ok = false;

    explicit Deadline(unsigned long timeout) : timeout_ms(timeout) {
        const auto status = mm::mcu::ticks_ms(start_ms);
        if (status == mm::mcu::Status::Ok) {
            clock_ok = true;
        } else {
            record_failure(from(status), "Serial.read");
        }
    }

    [[nodiscard]] bool expired() const {
        if (!clock_ok) return true;
        unsigned long now = 0;
        const auto status = mm::mcu::ticks_ms(now);
        if (status != mm::mcu::Status::Ok) {
            record_failure(from(status), "Serial.read");
            return true;
        }
        return (now - start_ms) >= timeout_ms;
    }
};

int timed_peek(const Deadline& deadline) {
    while (!exitRequested()) {
        if (!fill_ring()) {
            return -1;
        }
        if (ring_count_ > 0) {
            if (deadline.clock_ok && deadline.timeout_ms > 0 && deadline.expired()) {
                return -1;
            }
            return static_cast<int>(static_cast<byte>(ring_buffer_[ring_tail_]));
        }
        if (deadline.expired()) {
            break;
        }
        dispatch();
        if (exitRequested()) return -1;
        const auto status = mm::mcu::delay_ms(1);
        if (status != mm::mcu::Status::Ok) {
            record_failure(from(status), "Serial.read");
            return -1;
        }
    }
    return -1;
}

int timed_read(const Deadline& deadline) {
    while (!exitRequested()) {
        if (!fill_ring()) {
            return -1;
        }
        if (ring_count_ > 0) {
            if (deadline.clock_ok && deadline.timeout_ms > 0 && deadline.expired()) {
                return -1;
            }
            const byte b = static_cast<byte>(ring_buffer_[ring_tail_]);
            ring_tail_ = (ring_tail_ + 1) % ring_capacity;
            --ring_count_;
            return static_cast<int>(b);
        }
        if (deadline.expired()) {
            break;
        }
        dispatch();
        if (exitRequested()) return -1;
        const auto status = mm::mcu::delay_ms(1);
        if (status != mm::mcu::Status::Ok) {
            record_failure(from(status), "Serial.read");
            return -1;
        }
    }
    return -1;
}

} // namespace

// --- String ------------------------------------------------------------
//
// Every operation here is a std::string operation under the name a sketch
// writes, and with the sketch answer for the edges: an index past the end is
// not an error, a
// search that finds nothing is -1, and a number that will not parse is 0.

namespace {

// String(value, base) takes the base as a number rather than a Base, and
// renders nothing for one std::to_chars will not accept. The case is the C
// conversion's, which is lower; Print's is upper, because the print a sketch
// was written against is. docs/modules-sketch.mdy records the difference.
std::string unsigned_text(unsigned long long value, unsigned char base) {
    if (base < 2 || base > 36) return {};
    char buf[72];
    const auto res = std::to_chars(buf, buf + sizeof(buf), value,
                                   static_cast<int>(base));
    if (res.ec != std::errc{}) return {};
    return std::string(buf, static_cast<std::size_t>(res.ptr - buf));
}

// Only decimal carries the sign. Every other base renders the bit pattern,
// which is the caller's own width rather than the widest this function
// could hold: String(-1, 16) answers for an int what an int holds.
std::string signed_text(long long value, unsigned long long pattern,
                        unsigned char base) {
    if (base != 10) return unsigned_text(pattern, base);
    char buf[72];
    const auto res = std::to_chars(buf, buf + sizeof(buf), value);
    if (res.ec != std::errc{}) return {};
    return std::string(buf, static_cast<std::size_t>(res.ptr - buf));
}

std::string double_text(double value, unsigned char decimal_places) {
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof(buf), value,
                             std::chars_format::fixed,
                             static_cast<int>(decimal_places));
    if (res.ec != std::errc{}) return {};
    return std::string(buf, static_cast<std::size_t>(res.ptr - buf));
}

// A position std::string reports, as the int a sketch expects.
int as_index(std::string::size_type position) {
    return position == std::string::npos ? -1 : static_cast<int>(position);
}

char lower(char c) {
    return static_cast<char>(
        std::tolower(static_cast<unsigned char>(c)));
}

} // namespace

String::String(const char* s) : text_(s != nullptr ? s : "") {}

String::String(const char* buffer, unsigned int length)
    : text_(buffer != nullptr ? std::string(buffer, length) : std::string()) {}

String::String(char c) : text_(1, c) {}

String::String(std::string_view s) : text_(s) {}

String::String(int value, unsigned char base)
    : text_(signed_text(value, static_cast<unsigned int>(value), base)) {}

String::String(unsigned int value, unsigned char base)
    : text_(unsigned_text(value, base)) {}

String::String(long value, unsigned char base)
    : text_(signed_text(value, static_cast<unsigned long>(value), base)) {}

String::String(unsigned long value, unsigned char base)
    : text_(unsigned_text(value, base)) {}

String::String(int value, Base base)
    : String(value, static_cast<unsigned char>(base)) {}

String::String(unsigned int value, Base base)
    : String(value, static_cast<unsigned char>(base)) {}

String::String(long value, Base base)
    : String(value, static_cast<unsigned char>(base)) {}

String::String(unsigned long value, Base base)
    : String(value, static_cast<unsigned char>(base)) {}

String::String(double value, unsigned char decimal_places)
    : text_(double_text(value, decimal_places)) {}

String::String(float value, unsigned char decimal_places)
    : text_(double_text(static_cast<double>(value), decimal_places)) {}

String& String::operator=(const char* s) {
    text_ = s != nullptr ? s : "";
    return *this;
}

String& String::operator=(std::string_view s) {
    text_ = s;
    return *this;
}

unsigned int String::length() const noexcept {
    return static_cast<unsigned int>(text_.size());
}

bool String::reserve(unsigned int size) {
    text_.reserve(size);
    return true;
}

char String::charAt(unsigned int index) const {
    return index < text_.size() ? text_[index] : '\0';
}

void String::setCharAt(unsigned int index, char c) {
    if (index < text_.size()) text_[index] = c;
}

char String::operator[](unsigned int index) const { return charAt(index); }

bool String::concat(const String& other) {
    text_ += other.text_;
    return true;
}

bool String::concat(const char* s) {
    if (s != nullptr) text_ += s;
    return true;
}

bool String::concat(char c) {
    text_ += c;
    return true;
}

bool String::concat(int value) { return concat(String(value).c_str()); }
bool String::concat(unsigned int value) { return concat(String(value).c_str()); }
bool String::concat(long value) { return concat(String(value).c_str()); }
bool String::concat(unsigned long value) { return concat(String(value).c_str()); }
bool String::concat(double value) { return concat(String(value).c_str()); }

String& String::operator+=(const String& other) { concat(other); return *this; }
String& String::operator+=(const char* s) { concat(s); return *this; }
String& String::operator+=(char c) { concat(c); return *this; }
String& String::operator+=(int value) { concat(value); return *this; }
String& String::operator+=(unsigned int value) { concat(value); return *this; }
String& String::operator+=(long value) { concat(value); return *this; }
String& String::operator+=(unsigned long value) { concat(value); return *this; }
String& String::operator+=(double value) { concat(value); return *this; }

int String::compareTo(const String& other) const {
    // strcmp, because that is what upstream's compareTo is, and a library
    // that prints or thresholds this value sees whatever the C library
    // answers. The sign is the comparison; the magnitude is the C library's
    // and is not a promise this project can make.
    return std::strcmp(text_.c_str(), other.text_.c_str());
}

bool String::equals(const String& other) const { return text_ == other.text_; }

bool String::equals(const char* s) const {
    return s != nullptr && text_ == s;
}

bool String::equalsIgnoreCase(const String& other) const {
    if (text_.size() != other.text_.size()) return false;
    for (std::size_t i = 0; i < text_.size(); ++i)
        if (lower(text_[i]) != lower(other.text_[i])) return false;
    return true;
}

bool String::startsWith(const String& prefix) const {
    return text_.starts_with(prefix.text_);
}

bool String::startsWith(const String& prefix, unsigned int offset) const {
    if (offset > text_.size()) return false;
    return std::string_view(text_).substr(offset).starts_with(prefix.text_);
}

bool String::endsWith(const String& suffix) const {
    return text_.ends_with(suffix.text_);
}

int String::indexOf(char c) const { return as_index(text_.find(c)); }

int String::indexOf(char c, unsigned int from) const {
    return as_index(text_.find(c, from));
}

int String::indexOf(const String& needle) const {
    return as_index(text_.find(needle.text_));
}

int String::indexOf(const String& needle, unsigned int from) const {
    return as_index(text_.find(needle.text_, from));
}

int String::lastIndexOf(char c) const { return as_index(text_.rfind(c)); }

int String::lastIndexOf(char c, unsigned int from) const {
    return as_index(text_.rfind(c, from));
}

int String::lastIndexOf(const String& needle) const {
    return as_index(text_.rfind(needle.text_));
}

int String::lastIndexOf(const String& needle, unsigned int from) const {
    return as_index(text_.rfind(needle.text_, from));
}

String String::substring(unsigned int from) const {
    if (from >= text_.size()) return String();
    return String(std::string_view(text_).substr(from));
}

String String::substring(unsigned int from, unsigned int to) const {
    // The two bounds are accepted in either order, and both are clamped.
    unsigned int first = from;
    unsigned int last = to;
    if (first > last) std::swap(first, last);
    if (first >= text_.size()) return String();
    if (last > text_.size()) last = static_cast<unsigned int>(text_.size());
    return String(std::string_view(text_).substr(first, last - first));
}

void String::replace(char from, char to) {
    for (char& c : text_)
        if (c == from) c = to;
}

void String::replace(const String& from, const String& to) {
    if (from.text_.empty()) return;
    std::string out;
    std::string::size_type position = 0;
    for (;;) {
        const auto hit = text_.find(from.text_, position);
        if (hit == std::string::npos) break;
        out.append(text_, position, hit - position);
        out += to.text_;
        position = hit + from.text_.size();
    }
    if (position == 0) return;
    out.append(text_, position, std::string::npos);
    text_ = std::move(out);
}

void String::remove(unsigned int index) {
    if (index < text_.size()) text_.erase(index);
}

void String::remove(unsigned int index, unsigned int count) {
    if (index >= text_.size()) return;
    text_.erase(index, count);
}

void String::toLowerCase() {
    for (char& c : text_)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

void String::toUpperCase() {
    for (char& c : text_)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
}

void String::trim() {
    const auto first = text_.find_first_not_of(" \t\n\r\f\v");
    if (first == std::string::npos) {
        text_.clear();
        return;
    }
    const auto last = text_.find_last_not_of(" \t\n\r\f\v");
    text_ = text_.substr(first, last - first + 1);
}

void String::toCharArray(char* buffer, unsigned int size,
                         unsigned int index) const {
    if (buffer == nullptr || size == 0) return;
    if (index >= text_.size()) {
        buffer[0] = '\0';
        return;
    }
    const std::size_t available = text_.size() - index;
    const std::size_t copied = std::min<std::size_t>(available, size - 1);
    std::memcpy(buffer, text_.data() + index, copied);
    buffer[copied] = '\0';
}

void String::getBytes(byte* buffer, unsigned int size,
                      unsigned int index) const {
    toCharArray(reinterpret_cast<char*>(buffer), size, index);
}

long String::toInt() const {
    // Text that does not begin with a number answers 0, and parsing stops
    // at the first character that is not part of one.
    const auto num = mm::parse::parse_number(std::string_view{text_});
    if (num.kind != mm::parse::NumberKind::Integer) return 0;
    return static_cast<long>(num.integer);
}

double String::toDouble() const {
    const auto num = mm::parse::parse_number(std::string_view{text_});
    if (num.kind != mm::parse::NumberKind::Float &&
        num.kind != mm::parse::NumberKind::Scientific &&
        num.kind != mm::parse::NumberKind::Integer) {
        return 0.0;
    }
    return num.kind == mm::parse::NumberKind::Integer
               ? static_cast<double>(num.integer)
               : num.real;
}

float String::toFloat() const { return static_cast<float>(toDouble()); }

bool operator==(const String& a, const String& b) { return a.str() == b.str(); }

bool operator==(const String& a, const char* b) {
    return b != nullptr && a.str() == b;
}

std::strong_ordering operator<=>(const String& a, const String& b) {
    return a.str() <=> b.str();
}

String operator+(const String& a, const String& b) {
    String out(a);
    out += b;
    return out;
}

String operator+(const String& a, const char* b) {
    String out(a);
    out += b;
    return out;
}

String operator+(const char* a, const String& b) {
    String out(a);
    out += b;
    return out;
}

String operator+(const String& a, char b) { String out(a); out += b; return out; }
String operator+(const String& a, int b) { String out(a); out += b; return out; }
String operator+(const String& a, unsigned int b) { String out(a); out += b; return out; }
String operator+(const String& a, long b) { String out(a); out += b; return out; }
String operator+(const String& a, unsigned long b) { String out(a); out += b; return out; }
String operator+(const String& a, double b) { String out(a); out += b; return out; }

// --- Print -------------------------------------------------------------
//
// A sink supplies write; everything else is written here once, in terms of
// it. The number formatting is SerialPort's, which keeps its own copies
// because it reaches the console directly rather than through a virtual
// call, and the two are expected to agree character for character.

namespace {

bool is_valid_base(Base b) {
    return b == Base::Bin || b == Base::Oct || b == Base::Dec || b == Base::Hex;
}

// Formats into caller storage and reports the length, or none when the
// value does not fit or the base is not one of the four. Shared by every
// Print overload so one buffer size and one base policy govern them all.
std::optional<std::size_t> format_unsigned(char* buffer, std::size_t capacity,
                                           unsigned long long value, Base base) {
    if (!is_valid_base(base)) return std::nullopt;
    auto res = std::to_chars(buffer, buffer + capacity, value,
                             static_cast<int>(base));
    if (res.ec != std::errc{}) return std::nullopt;
    if (base == Base::Hex) {
        for (char* p = buffer; p < res.ptr; ++p)
            if (*p >= 'a' && *p <= 'f')
                *p = static_cast<char>(*p - 'a' + 'A');
    }
    return static_cast<std::size_t>(res.ptr - buffer);
}

std::optional<std::size_t> format_signed(char* buffer, std::size_t capacity,
                                         long long value, Base base) {
    if (!is_valid_base(base)) return std::nullopt;
    // Only decimal carries the sign; the other bases print the bit pattern,
    // which is what a sketch reading Serial.print(-1, HEX) expects.
    if (base != Base::Dec)
        return format_unsigned(buffer, capacity,
                               static_cast<unsigned long long>(value), base);
    auto res = std::to_chars(buffer, buffer + capacity, value);
    if (res.ec != std::errc{}) return std::nullopt;
    return static_cast<std::size_t>(res.ptr - buffer);
}

} // namespace

std::size_t Print::write(const byte* buffer, std::size_t size) {
    if (buffer == nullptr) return 0;
    std::size_t written = 0;
    for (std::size_t i = 0; i < size; ++i) {
        if (write(buffer[i]) != 1) break;
        ++written;
    }
    return written;
}

std::size_t Print::write(const char* buffer, std::size_t size) {
    return write(reinterpret_cast<const byte*>(buffer), size);
}

std::size_t Print::write(const char* s) {
    if (s == nullptr) return 0;
    return write(reinterpret_cast<const byte*>(s), std::string_view(s).size());
}

std::size_t Print::print(const char* s) {
    if (s == nullptr) return 0;
    return write(reinterpret_cast<const byte*>(s), std::string_view(s).size());
}

std::size_t Print::print(char c) {
    return write(static_cast<byte>(c));
}

std::size_t Print::print(std::string_view s) {
    return write(reinterpret_cast<const byte*>(s.data()), s.size());
}

std::size_t Print::print(bool b) {
    return write(static_cast<byte>(b ? '1' : '0'));
}

std::size_t Print::print(int n, Base base) {
    char buf[64];
    const auto length = format_signed(buf, sizeof(buf), n, base);
    if (!length) {
        setWriteError();
        record_failure(Status::BadArgument, "Print.print");
        return 0;
    }
    return write(reinterpret_cast<const byte*>(buf), *length);
}

std::size_t Print::print(unsigned int n, Base base) {
    char buf[64];
    const auto length = format_unsigned(buf, sizeof(buf), n, base);
    if (!length) {
        setWriteError();
        record_failure(Status::BadArgument, "Print.print");
        return 0;
    }
    return write(reinterpret_cast<const byte*>(buf), *length);
}

std::size_t Print::print(long n, Base base) {
    char buf[64];
    const auto length = format_signed(buf, sizeof(buf), n, base);
    if (!length) {
        setWriteError();
        record_failure(Status::BadArgument, "Print.print");
        return 0;
    }
    return write(reinterpret_cast<const byte*>(buf), *length);
}

std::size_t Print::print(unsigned long n, Base base) {
    char buf[64];
    const auto length = format_unsigned(buf, sizeof(buf), n, base);
    if (!length) {
        setWriteError();
        record_failure(Status::BadArgument, "Print.print");
        return 0;
    }
    return write(reinterpret_cast<const byte*>(buf), *length);
}

std::size_t Print::print(double n, int digits) {
    char buf[64];
    const int precision = digits >= 0 ? digits : 0;
    auto res = std::to_chars(buf, buf + sizeof(buf), n,
                             std::chars_format::fixed, precision);
    if (res.ec != std::errc{}) {
        setWriteError();
        record_failure(Status::BadArgument, "Print.print");
        return 0;
    }
    return write(reinterpret_cast<const byte*>(buf),
                 static_cast<std::size_t>(res.ptr - buf));
}

std::size_t Print::print(long long n, Base base) {
    char buf[80];
    const auto length = format_signed(buf, sizeof(buf), n, base);
    if (!length) {
        setWriteError();
        record_failure(Status::BadArgument, "Print.print");
        return 0;
    }
    return write(reinterpret_cast<const byte*>(buf), *length);
}

std::size_t Print::print(unsigned long long n, Base base) {
    char buf[80];
    const auto length = format_unsigned(buf, sizeof(buf), n, base);
    if (!length) {
        setWriteError();
        record_failure(Status::BadArgument, "Print.print");
        return 0;
    }
    return write(reinterpret_cast<const byte*>(buf), *length);
}

std::size_t Print::print(const Printable& object) {
    return object.printTo(*this);
}

std::size_t Print::print(const String& s) { return print(s.view()); }

std::size_t Print::println(const char* s) { return print(s) + print("\r\n"); }
std::size_t Print::println(char c) { return print(c) + print("\r\n"); }
std::size_t Print::println(std::string_view s) { return print(s) + print("\r\n"); }
std::size_t Print::println(bool b) { return print(b) + print("\r\n"); }
std::size_t Print::println(int n, Base base) { return print(n, base) + print("\r\n"); }
std::size_t Print::println(unsigned int n, Base base) { return print(n, base) + print("\r\n"); }
std::size_t Print::println(long n, Base base) { return print(n, base) + print("\r\n"); }
std::size_t Print::println(unsigned long n, Base base) { return print(n, base) + print("\r\n"); }
std::size_t Print::println(double n, int digits) { return print(n, digits) + print("\r\n"); }
std::size_t Print::println(long long n, Base base) { return print(n, base) + print("\r\n"); }
std::size_t Print::println(unsigned long long n, Base base) { return print(n, base) + print("\r\n"); }
std::size_t Print::println(const Printable& object) { return print(object) + print("\r\n"); }
std::size_t Print::println(const String& s) { return print(s) + print("\r\n"); }
std::size_t Print::println() { return print("\r\n"); }

std::size_t Print::printf(const char* format, ...) {
    char buffer[256];
    std::va_list args;
    va_start(args, format);
    const int len = std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    if (len <= 0) return 0;
    if (static_cast<std::size_t>(len) < sizeof buffer) {
        return write(reinterpret_cast<const byte*>(buffer), static_cast<std::size_t>(len));
    }
    std::vector<char> dynamic_buf(static_cast<std::size_t>(len) + 1);
    va_start(args, format);
    std::vsnprintf(dynamic_buf.data(), dynamic_buf.size(), format, args);
    va_end(args);
    return write(reinterpret_cast<const byte*>(dynamic_buf.data()), static_cast<std::size_t>(len));
}

// --- Stream ------------------------------------------------------------
//
// Written once on top of the three virtual functions a stream supplies. The
// console keeps its own copies of these, because those reach the console's
// waiting read directly rather than by polling through a virtual call, and
// the two are expected to answer the same.

void Stream::setTimeout(unsigned long ms) { timeout_ms_ = ms; }

unsigned long Stream::getTimeout() const { return timeout_ms_; }

int Stream::timedRead() {
    // Deadline, rather than millis arithmetic: a platform with no clock
    // answers that the deadline has passed, so a stream on such a platform
    // does not wait rather than waiting for ever.
    Deadline deadline{timeout_ms_};
    for (;;) {
        const int c = read();
        if (c >= 0) return c;
        if (exitRequested() || deadline.expired()) return -1;
        dispatch();
    }
}

int Stream::timedPeek() {
    Deadline deadline{timeout_ms_};
    for (;;) {
        const int c = peek();
        if (c >= 0) return c;
        if (exitRequested() || deadline.expired()) return -1;
        dispatch();
    }
}

std::size_t Stream::readBytes(char* buffer, std::size_t length) {
    if (buffer == nullptr || length == 0) return 0;
    std::size_t count = 0;
    while (count < length) {
        const int c = timedRead();
        if (c < 0) break;
        buffer[count++] = static_cast<char>(c);
    }
    return count;
}

std::size_t Stream::readBytes(byte* buffer, std::size_t length) {
    return readBytes(reinterpret_cast<char*>(buffer), length);
}

std::size_t Stream::readBytesUntil(char terminator, char* buffer,
                                   std::size_t length) {
    if (buffer == nullptr || length == 0) return 0;
    std::size_t count = 0;
    while (count < length) {
        const int c = timedRead();
        if (c < 0) break;
        if (static_cast<char>(c) == terminator) break;
        buffer[count++] = static_cast<char>(c);
    }
    return count;
}

std::size_t Stream::readBytesUntil(byte terminator, byte* buffer,
                                   std::size_t length) {
    return readBytesUntil(static_cast<char>(terminator),
                          reinterpret_cast<char*>(buffer), length);
}

String Stream::readString() {
    std::string text;
    for (;;) {
        const int c = timedRead();
        if (c < 0) break;
        text.push_back(static_cast<char>(c));
    }
    return String(std::string_view(text));
}

String Stream::readStringUntil(char terminator) {
    std::string text;
    for (;;) {
        const int c = timedRead();
        if (c < 0) break;
        if (static_cast<char>(c) == terminator) break;
        text.push_back(static_cast<char>(c));
    }
    return String(std::string_view(text));
}

bool Stream::findUntil(const char* target, const char* terminator) {
    if (target == nullptr || *target == '\0') return true;
    const std::string_view wanted(target);
    const std::string_view stop(terminator != nullptr ? terminator : "");
    std::size_t matched = 0;
    std::size_t stopped = 0;
    for (;;) {
        const int c = timedRead();
        if (c < 0) return false;
        const char seen = static_cast<char>(c);

        matched = seen == wanted[matched] ? matched + 1
                                          : (seen == wanted[0] ? 1 : 0);
        if (matched == wanted.size()) return true;

        if (!stop.empty()) {
            stopped = seen == stop[stopped] ? stopped + 1
                                            : (seen == stop[0] ? 1 : 0);
            if (stopped == stop.size()) return false;
        }
    }
}

bool Stream::findUntil(const char* target, char terminator) {
    const char stop[2] = {terminator, '\0'};
    return findUntil(target, stop);
}

bool Stream::find(const char* target) { return findUntil(target, nullptr); }

bool Stream::find(char target) {
    const char wanted[2] = {target, '\0'};
    return findUntil(wanted, nullptr);
}

long Stream::parseInt() {
    // Skip whatever is not part of a number, then take the number.
    for (;;) {
        const int c = timedPeek();
        if (c < 0) return 0;
        if ((c >= '0' && c <= '9') || c == '-' || c == '+') break;
        if (timedRead() < 0) return 0;
    }

    bool negative = false;
    long value = 0;
    bool first = true;
    for (;;) {
        const int c = timedPeek();
        if (c < 0) break;
        if (first && (c == '-' || c == '+')) {
            negative = c == '-';
            first = false;
            if (timedRead() < 0) break;
            continue;
        }
        if (c < '0' || c > '9') break;
        value = value * 10 + (c - '0');
        first = false;
        if (timedRead() < 0) break;
    }
    return negative ? -value : value;
}

double Stream::parseFloat() {
    for (;;) {
        const int c = timedPeek();
        if (c < 0) return 0.0;
        if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.') break;
        if (timedRead() < 0) return 0.0;
    }

    std::string text;
    bool seen_point = false;
    for (;;) {
        const int c = timedPeek();
        if (c < 0) break;
        const char seen = static_cast<char>(c);
        if (seen == '.') {
            if (seen_point) break;
            seen_point = true;
        } else if (!((seen >= '0' && seen <= '9') ||
                     ((seen == '-' || seen == '+') && text.empty()))) {
            break;
        }
        text.push_back(seen);
        if (timedRead() < 0) break;
    }

    double value = 0.0;
    const auto res = std::from_chars(text.data(), text.data() + text.size(),
                                     value);
    if (res.ec != std::errc{}) return 0.0;
    return value;
}

// --- SerialPort --------------------------------------------------------

std::size_t SerialPort::write(byte b) {
    CallScope scope{"Serial.write"};
    return serial_write(&b, 1);
}

std::size_t SerialPort::write(const byte* buffer, std::size_t size) {
    CallScope scope{"Serial.write"};
    return serial_write(buffer, size);
}

std::size_t SerialPort::write(const char* buffer, std::size_t size) {
    CallScope scope{"Serial.write"};
    return serial_write(reinterpret_cast<const byte*>(buffer), size);
}

std::size_t SerialPort::write(const char* s) {
    CallScope scope{"Serial.write"};
    if (!s) return 0;
    return serial_write(reinterpret_cast<const byte*>(s), std::string_view(s).size());
}

std::size_t SerialPort::print(const char* s) {
    CallScope scope{"Serial.print"};
    if (!s) return 0;
    return serial_write(reinterpret_cast<const byte*>(s), std::string_view(s).size());
}

std::size_t SerialPort::print(char c) {
    CallScope scope{"Serial.print"};
    const byte b = static_cast<byte>(c);
    return serial_write(&b, 1);
}

std::size_t SerialPort::print(std::string_view s) {
    CallScope scope{"Serial.print"};
    return serial_write(reinterpret_cast<const byte*>(s.data()), s.size());
}

std::size_t SerialPort::print(bool b) {
    CallScope scope{"Serial.print"};
    const char c = b ? '1' : '0';
    return serial_write(reinterpret_cast<const byte*>(&c), 1);
}

std::size_t SerialPort::print(int n, Base base) {
    CallScope scope{"Serial.print"};
    if (!is_valid_base(base)) {
        record_failure(Status::BadArgument, "Serial.print");
        return 0;
    }
    char buf[64];
    if (base == Base::Dec) {
        auto res = std::to_chars(buf, buf + sizeof(buf), n);
        if (res.ec != std::errc{}) {
            record_failure(Status::BadArgument, "Serial.print");
            return 0;
        }
        return serial_write(reinterpret_cast<const byte*>(buf), res.ptr - buf);
    }
    auto res = std::to_chars(buf, buf + sizeof(buf), static_cast<unsigned int>(n), static_cast<int>(base));
    if (res.ec != std::errc{}) {
        record_failure(Status::BadArgument, "Serial.print");
        return 0;
    }
    if (base == Base::Hex) {
        for (char* p = buf; p < res.ptr; ++p) {
            if (*p >= 'a' && *p <= 'f') {
                *p = static_cast<char>(*p - 'a' + 'A');
            }
        }
    }
    return serial_write(reinterpret_cast<const byte*>(buf), res.ptr - buf);
}

std::size_t SerialPort::print(unsigned int n, Base base) {
    CallScope scope{"Serial.print"};
    if (!is_valid_base(base)) {
        record_failure(Status::BadArgument, "Serial.print");
        return 0;
    }
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof(buf), n, static_cast<int>(base));
    if (res.ec != std::errc{}) {
        record_failure(Status::BadArgument, "Serial.print");
        return 0;
    }
    if (base == Base::Hex) {
        for (char* p = buf; p < res.ptr; ++p) {
            if (*p >= 'a' && *p <= 'f') {
                *p = static_cast<char>(*p - 'a' + 'A');
            }
        }
    }
    return serial_write(reinterpret_cast<const byte*>(buf), res.ptr - buf);
}

std::size_t SerialPort::print(long n, Base base) {
    CallScope scope{"Serial.print"};
    if (!is_valid_base(base)) {
        record_failure(Status::BadArgument, "Serial.print");
        return 0;
    }
    char buf[64];
    if (base == Base::Dec) {
        auto res = std::to_chars(buf, buf + sizeof(buf), n);
        if (res.ec != std::errc{}) {
            record_failure(Status::BadArgument, "Serial.print");
            return 0;
        }
        return serial_write(reinterpret_cast<const byte*>(buf), res.ptr - buf);
    }
    auto res = std::to_chars(buf, buf + sizeof(buf), static_cast<unsigned long>(n), static_cast<int>(base));
    if (res.ec != std::errc{}) {
        record_failure(Status::BadArgument, "Serial.print");
        return 0;
    }
    if (base == Base::Hex) {
        for (char* p = buf; p < res.ptr; ++p) {
            if (*p >= 'a' && *p <= 'f') {
                *p = static_cast<char>(*p - 'a' + 'A');
            }
        }
    }
    return serial_write(reinterpret_cast<const byte*>(buf), res.ptr - buf);
}

std::size_t SerialPort::print(unsigned long n, Base base) {
    CallScope scope{"Serial.print"};
    if (!is_valid_base(base)) {
        record_failure(Status::BadArgument, "Serial.print");
        return 0;
    }
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof(buf), n, static_cast<int>(base));
    if (res.ec != std::errc{}) {
        record_failure(Status::BadArgument, "Serial.print");
        return 0;
    }
    if (base == Base::Hex) {
        for (char* p = buf; p < res.ptr; ++p) {
            if (*p >= 'a' && *p <= 'f') {
                *p = static_cast<char>(*p - 'a' + 'A');
            }
        }
    }
    return serial_write(reinterpret_cast<const byte*>(buf), res.ptr - buf);
}

std::size_t SerialPort::print(double n, int digits) {
    CallScope scope{"Serial.print"};
    char buf[64];
    const int precision = digits >= 0 ? digits : 0;
    auto res = std::to_chars(buf, buf + sizeof(buf), n, std::chars_format::fixed, precision);
    if (res.ec != std::errc{}) {
        record_failure(Status::BadArgument, "Serial.print");
        return 0;
    }
    return serial_write(reinterpret_cast<const byte*>(buf), res.ptr - buf);
}

std::size_t SerialPort::println(const char* s) {
    CallScope scope{"Serial.println"};
    std::size_t written = print(s);
    written += print("\r\n");
    return written;
}

std::size_t SerialPort::println(char c) {
    CallScope scope{"Serial.println"};
    std::size_t written = print(c);
    written += print("\r\n");
    return written;
}

std::size_t SerialPort::println(std::string_view s) {
    CallScope scope{"Serial.println"};
    std::size_t written = print(s);
    written += print("\r\n");
    return written;
}

std::size_t SerialPort::println(bool b) {
    CallScope scope{"Serial.println"};
    std::size_t written = print(b);
    written += print("\r\n");
    return written;
}

std::size_t SerialPort::println(int n, Base base) {
    CallScope scope{"Serial.println"};
    std::size_t written = print(n, base);
    written += print("\r\n");
    return written;
}

std::size_t SerialPort::println(unsigned int n, Base base) {
    CallScope scope{"Serial.println"};
    std::size_t written = print(n, base);
    written += print("\r\n");
    return written;
}

std::size_t SerialPort::println(long n, Base base) {
    CallScope scope{"Serial.println"};
    std::size_t written = print(n, base);
    written += print("\r\n");
    return written;
}

std::size_t SerialPort::println(unsigned long n, Base base) {
    CallScope scope{"Serial.println"};
    std::size_t written = print(n, base);
    written += print("\r\n");
    return written;
}

std::size_t SerialPort::println(double n, int digits) {
    CallScope scope{"Serial.println"};
    std::size_t written = print(n, digits);
    written += print("\r\n");
    return written;
}

std::size_t SerialPort::println() {
    CallScope scope{"Serial.println"};
    return print("\r\n");
}

int SerialPort::available() {
    CallScope scope{"Serial.available"};
    if (!fill_ring()) return 0;
    return static_cast<int>(ring_count_);
}

int SerialPort::read() {
    CallScope scope{"Serial.read"};
    if (!fill_ring()) return -1;
    if (ring_count_ == 0) return -1;
    const byte b = static_cast<byte>(ring_buffer_[ring_tail_]);
    ring_tail_ = (ring_tail_ + 1) % ring_capacity;
    --ring_count_;
    return static_cast<int>(b);
}

int SerialPort::peek() {
    CallScope scope{"Serial.peek"};
    if (!fill_ring()) return -1;
    if (ring_count_ == 0) return -1;
    return static_cast<int>(static_cast<byte>(ring_buffer_[ring_tail_]));
}

void SerialPort::flush() {
    CallScope scope{"Serial.flush"};
    auto& console = mm::stdio::selected_console();
    const auto status = console.flush();
    if (status != mm::stdio::Status::Ok) {
        setWriteError();
        record_failure(from(status), "Serial.flush");
    }
}

int SerialPort::availableForWrite() {
    // The console takes what it is given and blocks for as long as that
    // takes, so there is no count to report and zero is the honest answer:
    // a single write may block.
    return 0;
}

unsigned short makeWord(unsigned short value) { return value; }

unsigned short makeWord(byte high, byte low) {
    return static_cast<unsigned short>(
        (static_cast<unsigned short>(high) << 8) | low);
}

bool SerialPort::connected() {
    CallScope scope{"Serial.connected"};
    auto& console = mm::stdio::selected_console();
    bool value = false;
    const auto status = console.connected(value);
    if (status != mm::stdio::Status::Ok) {
        record_failure(from(status), "Serial.connected");
        return false;
    }
    return value;
}

std::size_t SerialPort::readBytes(char* buffer, std::size_t length) {
    CallScope scope{"Serial.readBytes"};
    if (!buffer || length == 0) return 0;
    Deadline deadline{getTimeout()};
    std::size_t count = 0;
    while (count < length && !exitRequested()) {
        const int c = timed_read(deadline);
        if (c < 0) break;
        buffer[count++] = static_cast<char>(c);
    }
    return count;
}

std::size_t SerialPort::readBytes(byte* buffer, std::size_t length) {
    CallScope scope{"Serial.readBytes"};
    return readBytes(reinterpret_cast<char*>(buffer), length);
}

std::size_t SerialPort::readBytesUntil(char terminator, char* buffer, std::size_t length) {
    CallScope scope{"Serial.readBytesUntil"};
    if (!buffer || length == 0) return 0;
    Deadline deadline{getTimeout()};
    std::size_t count = 0;
    while (count < length && !exitRequested()) {
        const int c = timed_read(deadline);
        if (c < 0) break;
        if (static_cast<char>(c) == terminator) break;
        buffer[count++] = static_cast<char>(c);
    }
    return count;
}

std::size_t SerialPort::readBytesUntil(byte terminator, byte* buffer, std::size_t length) {
    CallScope scope{"Serial.readBytesUntil"};
    return readBytesUntil(static_cast<char>(terminator), reinterpret_cast<char*>(buffer), length);
}

std::string SerialPort::readString() {
    CallScope scope{"Serial.readString"};
    std::string result;
    Deadline deadline{getTimeout()};
    while (!exitRequested()) {
        const int c = timed_read(deadline);
        if (c < 0) break;
        result.push_back(static_cast<char>(c));
    }
    return result;
}

std::string SerialPort::readStringUntil(char terminator) {
    CallScope scope{"Serial.readStringUntil"};
    std::string result;
    Deadline deadline{getTimeout()};
    while (!exitRequested()) {
        const int c = timed_read(deadline);
        if (c < 0) break;
        if (static_cast<char>(c) == terminator) break;
        result.push_back(static_cast<char>(c));
    }
    return result;
}

namespace {
std::vector<std::size_t> compute_kmp_table(std::string_view pattern) {
    const std::size_t m = pattern.size();
    std::vector<std::size_t> pi(m, 0);
    for (std::size_t i = 1; i < m; ++i) {
        std::size_t j = pi[i - 1];
        while (j > 0 && pattern[i] != pattern[j]) {
            j = pi[j - 1];
        }
        if (pattern[i] == pattern[j]) {
            ++j;
        }
        pi[i] = j;
    }
    return pi;
}

void stream_kmp_step(char ch, std::string_view pattern, const std::vector<std::size_t>& pi, std::size_t& idx) {
    while (idx > 0 && ch != pattern[idx]) {
        idx = pi[idx - 1];
    }
    if (ch == pattern[idx]) {
        ++idx;
    }
}
} // namespace

bool SerialPort::findUntil(const char* target, const char* terminator) {
    CallScope scope{"Serial.findUntil"};
    if (!target || target[0] == '\0') return true;

    const std::string_view tgt{target};
    const std::string_view trm{terminator ? terminator : ""};
    const auto pi_tgt = compute_kmp_table(tgt);
    const auto pi_trm = trm.empty() ? std::vector<std::size_t>{} : compute_kmp_table(trm);

    Deadline deadline{getTimeout()};
    std::size_t target_idx = 0;
    std::size_t term_idx = 0;

    while (!exitRequested()) {
        const int c = timed_read(deadline);
        if (c < 0) return false;
        const char ch = static_cast<char>(c);

        stream_kmp_step(ch, tgt, pi_tgt, target_idx);
        if (target_idx == tgt.size()) return true;

        if (!trm.empty()) {
            stream_kmp_step(ch, trm, pi_trm, term_idx);
            if (term_idx == trm.size()) return false;
        }
    }
    return false;
}

bool SerialPort::find(const char* target) {
    CallScope scope{"Serial.find"};
    return findUntil(target, "");
}

bool SerialPort::find(char target) {
    CallScope scope{"Serial.find"};
    const char buf[2] = {target, '\0'};
    return find(buf);
}

bool SerialPort::findUntil(const char* target, char terminator) {
    CallScope scope{"Serial.findUntil"};
    const char buf[2] = {terminator, '\0'};
    return findUntil(target, buf);
}

long SerialPort::parseInt() {
    CallScope scope{"Serial.parseInt"};
    Deadline deadline{getTimeout()};
    while (!exitRequested()) {
        const int c = timed_peek(deadline);
        if (c < 0) return 0;
        if ((c >= '0' && c <= '9') || c == '-' || c == '+') {
            break;
        }
        timed_read(deadline);
    }
    if (exitRequested()) return 0;

    bool negative = false;
    int c = timed_peek(deadline);
    if (c == '-' || c == '+') {
        timed_read(deadline);
        if (c == '-') negative = true;
        c = timed_peek(deadline);
        if (c < '0' || c > '9') return 0;
    }

    uint64_t accum = 0;
    bool has_digits = false;
    bool overflow = false;
    const uint64_t limit = negative ?
        (static_cast<uint64_t>(-(LONG_MIN + 1)) + 1ULL) :
        static_cast<uint64_t>(LONG_MAX);

    while (!exitRequested()) {
        c = timed_peek(deadline);
        if (c >= '0' && c <= '9') {
            timed_read(deadline);
            has_digits = true;
            const unsigned int digit = static_cast<unsigned int>(c - '0');
            if (overflow) {
                continue;
            }
            if (accum > (limit - digit) / 10ULL) {
                overflow = true;
                record_failure(Status::BadArgument, "Serial.parseInt");
                continue;
            }
            accum = accum * 10ULL + digit;
        } else {
            break;
        }
    }

    if (!has_digits) return 0;
    if (overflow) {
        return negative ? LONG_MIN : LONG_MAX;
    }
    if (negative) {
        if (accum == (static_cast<uint64_t>(-(LONG_MIN + 1)) + 1ULL)) {
            return LONG_MIN;
        }
        return -static_cast<long>(accum);
    }
    return static_cast<long>(accum);
}

double SerialPort::parseFloat() {
    CallScope scope{"Serial.parseFloat"};
    Deadline deadline{getTimeout()};
    while (!exitRequested()) {
        const int c = timed_peek(deadline);
        if (c < 0) return 0.0;
        if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.') {
            break;
        }
        timed_read(deadline);
    }
    if (exitRequested()) return 0.0;

    bool negative = false;
    int c = timed_peek(deadline);
    if (c == '-' || c == '+') {
        timed_read(deadline);
        if (c == '-') negative = true;
        c = timed_peek(deadline);
        if ((c < '0' || c > '9') && c != '.') return 0.0;
    }

    double value = 0.0;
    while (!exitRequested()) {
        c = timed_peek(deadline);
        if (c >= '0' && c <= '9') {
            timed_read(deadline);
            value = value * 10.0 + (c - '0');
        } else {
            break;
        }
    }

    c = timed_peek(deadline);
    if (c == '.') {
        timed_read(deadline);
        double frac = 1.0;
        while (!exitRequested()) {
            const int d = timed_peek(deadline);
            if (d >= '0' && d <= '9') {
                timed_read(deadline);
                frac *= 0.1;
                value += (d - '0') * frac;
            } else {
                break;
            }
        }
    }
    return negative ? -value : value;
}

// SPIClass implementation
bool SPIClass::begin() {
    CallScope scope{"SPI.begin"};
    const auto board = mm::mcu::board();
    if (!board.spi) {
        record_failure(Status::Unsupported, "SPI.begin");
        return false;
    }
    spi_current_settings_ = SPISettings{};
    const mm::mcu::SpiConfiguration config{
        board.spi->instance,
        board.spi->clock_gpio,
        board.spi->transmit_gpio,
        board.spi->receive_gpio,
        spi_current_settings_.clock,
        to_mcu_spi_mode(spi_current_settings_.data_mode),
        to_mcu_bit_order(spi_current_settings_.bit_order)
    };
    const auto st = mm::mcu::spi_configure(config);
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), "SPI.begin");
        return false;
    }
    spi_begun_ = true;
    return true;
}

bool SPIClass::end() {
    CallScope scope{"SPI.end"};
    spi_begun_ = false;
    return true;
}

void SPIClass::beginTransaction(SPISettings settings) {
    CallScope scope{"SPI.beginTransaction"};
    if (!spi_begun_) {
        record_failure(Status::NotInitialized, "SPI.beginTransaction");
        return;
    }
    const auto board = mm::mcu::board();
    if (!board.spi) {
        record_failure(Status::Unsupported, "SPI.beginTransaction");
        return;
    }
    const mm::mcu::SpiConfiguration config{
        board.spi->instance,
        board.spi->clock_gpio,
        board.spi->transmit_gpio,
        board.spi->receive_gpio,
        settings.clock,
        to_mcu_spi_mode(settings.data_mode),
        to_mcu_bit_order(settings.bit_order)
    };
    const auto st = mm::mcu::spi_configure(config);
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), "SPI.beginTransaction");
        return;
    }
    spi_current_settings_ = settings;
}

void SPIClass::endTransaction() {
    CallScope scope{"SPI.endTransaction"};
    if (!spi_begun_) {
        record_failure(Status::NotInitialized, "SPI.endTransaction");
    }
}

byte SPIClass::transfer(byte val) {
    CallScope scope{"SPI.transfer"};
    if (!spi_begun_) {
        record_failure(Status::NotInitialized, "SPI.transfer");
        return 0;
    }
    const auto board = mm::mcu::board();
    if (!board.spi) {
        record_failure(Status::Unsupported, "SPI.transfer");
        return 0;
    }
    const std::byte tx = static_cast<std::byte>(val);
    std::byte rx{0};
    const auto st = mm::mcu::spi_transfer(board.spi->instance,
                                          std::span<const std::byte>(&tx, 1),
                                          std::span<std::byte>(&rx, 1));
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), "SPI.transfer");
        return 0;
    }
    return static_cast<byte>(rx);
}

word SPIClass::transfer16(word val) {
    CallScope scope{"SPI.transfer16"};
    if (!spi_begun_) {
        record_failure(Status::NotInitialized, "SPI.transfer16");
        return 0;
    }
    const auto board = mm::mcu::board();
    if (!board.spi) {
        record_failure(Status::Unsupported, "SPI.transfer16");
        return 0;
    }
    std::byte tx[2];
    std::byte rx[2]{};
    if (spi_current_settings_.bit_order == MSBFIRST) {
        tx[0] = static_cast<std::byte>((val >> 8) & 0xFF);
        tx[1] = static_cast<std::byte>(val & 0xFF);
    } else {
        tx[0] = static_cast<std::byte>(val & 0xFF);
        tx[1] = static_cast<std::byte>((val >> 8) & 0xFF);
    }
    const auto st = mm::mcu::spi_transfer(board.spi->instance, tx, rx);
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), "SPI.transfer16");
        return 0;
    }
    if (spi_current_settings_.bit_order == MSBFIRST) {
        return static_cast<word>((static_cast<word>(static_cast<byte>(rx[0])) << 8) |
                                 static_cast<word>(static_cast<byte>(rx[1])));
    } else {
        return static_cast<word>(static_cast<word>(static_cast<byte>(rx[0])) |
                                 (static_cast<word>(static_cast<byte>(rx[1])) << 8));
    }
}

void SPIClass::transfer(void* buffer, std::size_t size) {
    CallScope scope{"SPI.transfer"};
    if (!buffer || size == 0) return;
    if (!spi_begun_) {
        record_failure(Status::NotInitialized, "SPI.transfer");
        return;
    }
    const auto board = mm::mcu::board();
    if (!board.spi) {
        record_failure(Status::Unsupported, "SPI.transfer");
        return;
    }
    std::vector<std::byte> tx(size);
    std::memcpy(tx.data(), buffer, size);
    std::vector<std::byte> rx(size);
    const auto st = mm::mcu::spi_transfer(board.spi->instance, tx, rx);
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), "SPI.transfer");
        return;
    }
    std::memcpy(buffer, rx.data(), size);
}

void SPIClass::transfer(byte* buffer, std::size_t size) {
    transfer(static_cast<void*>(buffer), size);
}

SPIClass SPI;

// TwoWire implementation. Each object is one bus; all of its state lives in
// wire_states_[bus_].
bool TwoWire::begin() {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.begin");
        return false;
    }
    const auto& names = wire_names_[bus_];
    auto& state = wire_states_[bus_];
    CallScope scope{names.begin};
    flush_pending_wire_write(bus_);
    auto wiring = board_wiring(bus_);
    if (!wiring && state.sda && state.scl) wiring = mm::mcu::I2cWiring{bus_, 0, 0};
    if (!wiring) {
        record_failure(Status::Unsupported, names.begin);
        return false;
    }
    if (state.sda) wiring->data_gpio = *state.sda;
    if (state.scl) wiring->clock_gpio = *state.scl;
    state.clock = 100'000;
    const mm::mcu::I2cConfiguration config{
        wiring->instance, wiring->data_gpio, wiring->clock_gpio, state.clock};
    const auto st = mm::mcu::i2c_configure(config);
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), names.begin);
        return false;
    }
    reset_wire(state);
    state.wiring = wiring;
    state.begun = true;
    return true;
}

bool TwoWire::begin(int sda, int scl) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.begin");
        return false;
    }
    auto& state = wire_states_[bus_];
    if (!state.begun) {
        if (sda >= 0) state.sda = static_cast<unsigned int>(sda);
        if (scl >= 0) state.scl = static_cast<unsigned int>(scl);
    }
    return begin();
}

bool TwoWire::begin(int sda, int scl, unsigned long frequency) {
    if (!begin(sda, scl)) return false;
    if (frequency != 0) setClock(frequency);
    return bus_ < wire_bus_count && wire_states_[bus_].begun;
}

bool TwoWire::end() {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.end");
        return false;
    }
    CallScope scope{wire_names_[bus_].end};
    const bool flushed = flush_pending_wire_write(bus_);
    reset_wire(wire_states_[bus_]);
    return flushed;
}

// The RP2040 and RP2350 cores' spelling: a pin chosen before begin. A running
// bus keeps its pins, so after begin the pin must be the one in use.
bool TwoWire::setSDA(unsigned int pin) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.setSDA");
        return false;
    }
    CallScope scope{wire_names_[bus_].set_sda};
    auto& state = wire_states_[bus_];
    if (state.begun) return state.wiring && state.wiring->data_gpio == pin;
    state.sda = pin;
    return true;
}

bool TwoWire::setSCL(unsigned int pin) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.setSCL");
        return false;
    }
    CallScope scope{wire_names_[bus_].set_scl};
    auto& state = wire_states_[bus_];
    if (state.begun) return state.wiring && state.wiring->clock_gpio == pin;
    state.scl = pin;
    return true;
}

void TwoWire::setClock(unsigned long clock_speed) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.setClock");
        return;
    }
    const auto& names = wire_names_[bus_];
    auto& state = wire_states_[bus_];
    CallScope scope{names.set_clock};
    if (!state.begun || !state.wiring) {
        record_failure(Status::NotInitialized, names.set_clock);
        return;
    }
    state.clock = clock_speed;
    const mm::mcu::I2cConfiguration config{
        state.wiring->instance, state.wiring->data_gpio, state.wiring->clock_gpio,
        state.clock};
    const auto st = mm::mcu::i2c_configure(config);
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), names.set_clock);
    }
}

void TwoWire::beginTransmission(byte address) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.beginTransmission");
        return;
    }
    const auto& names = wire_names_[bus_];
    auto& state = wire_states_[bus_];
    CallScope scope{names.begin_transmission};
    if (address > 0x7F) {
        record_failure(Status::BadArgument, names.begin_transmission);
        return;
    }
    flush_pending_wire_write(bus_);
    state.tx_address = static_cast<unsigned int>(address);
    state.tx_len = 0;
    state.tx_overflow = false;
    state.transmitting = true;
}

void TwoWire::beginTransmission(int address) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.beginTransmission");
        return;
    }
    if (address < 0 || address > 0x7F) {
        CallScope scope{wire_names_[bus_].begin_transmission};
        record_failure(Status::BadArgument, wire_names_[bus_].begin_transmission);
        return;
    }
    beginTransmission(static_cast<byte>(address));
}

std::size_t TwoWire::write(byte val) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.write");
        return 0;
    }
    auto& state = wire_states_[bus_];
    CallScope scope{wire_names_[bus_].write};
    if (!state.transmitting) return 0;
    if (state.tx_len >= wire_buffer_capacity) {
        state.tx_overflow = true;
        return 0;
    }
    state.tx_buf[state.tx_len++] = static_cast<std::byte>(val);
    return 1;
}

std::size_t TwoWire::write(const byte* buffer, std::size_t size) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.write");
        return 0;
    }
    auto& state = wire_states_[bus_];
    CallScope scope{wire_names_[bus_].write};
    if (!state.transmitting || !buffer || size == 0) return 0;
    const std::size_t space = wire_buffer_capacity - state.tx_len;
    const std::size_t count = std::min(size, space);
    for (std::size_t i = 0; i < count; ++i) {
        state.tx_buf[state.tx_len++] = static_cast<std::byte>(buffer[i]);
    }
    if (size > space) {
        state.tx_overflow = true;
    }
    return count;
}

std::size_t TwoWire::write(const char* s) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.write");
        return 0;
    }
    CallScope scope{wire_names_[bus_].write};
    if (!s) return 0;
    return write(reinterpret_cast<const byte*>(s), std::strlen(s));
}

byte TwoWire::endTransmission(bool send_stop) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.endTransmission");
        return 4;
    }
    const auto& names = wire_names_[bus_];
    auto& state = wire_states_[bus_];
    CallScope scope{names.end_transmission};
    if (!state.begun || !state.wiring) {
        record_failure(Status::NotInitialized, names.end_transmission);
        state.transmitting = false;
        state.tx_len = 0;
        return 4;
    }
    if (!state.transmitting) {
        return 4;
    }
    state.transmitting = false;
    if (state.tx_overflow) {
        record_failure(Status::BadArgument, names.end_transmission);
        state.tx_len = 0;
        state.tx_overflow = false;
        return 1;
    }
    if (!send_stop) {
        if (state.tx_address > 0x7F) {
            record_failure(Status::BadArgument, names.end_transmission);
            state.tx_len = 0;
            return 2;
        }
        state.pending_write_read = true;
        return 0;
    }
    state.pending_write_read = false;
    const auto st = mm::mcu::i2c_write(state.wiring->instance, state.tx_address,
                                       std::span<const std::byte>(state.tx_buf, state.tx_len));
    state.tx_len = 0;
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), names.end_transmission);
        switch (st) {
            case mm::mcu::Status::BadArgument: return 2;
            case mm::mcu::Status::Timeout: return 5;
            default: return 4;
        }
    }
    return 0;
}

std::size_t TwoWire::requestFrom(byte address, std::size_t quantity, bool send_stop) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.requestFrom");
        return 0;
    }
    const auto& names = wire_names_[bus_];
    auto& state = wire_states_[bus_];
    CallScope scope{names.request_from};
    (void)send_stop;
    if (address > 0x7F) {
        record_failure(Status::BadArgument, names.request_from);
        return 0;
    }
    if (!state.begun || !state.wiring) {
        record_failure(Status::NotInitialized, names.request_from);
        return 0;
    }
    if (quantity == 0) return 0;
    const std::size_t count = std::min(quantity, wire_buffer_capacity);
    state.rx_len = 0;
    state.rx_head = 0;

    mm::mcu::Status st;
    if (state.pending_write_read && state.tx_address == static_cast<unsigned int>(address)) {
        state.pending_write_read = false;
        st = mm::mcu::i2c_write_read(
            state.wiring->instance, address,
            std::span<const std::byte>(state.tx_buf, state.tx_len),
            std::span<std::byte>(state.rx_buf, count));
        state.tx_len = 0;
    } else {
        if (!flush_pending_wire_write(bus_)) {
            return 0;
        }
        st = mm::mcu::i2c_read(state.wiring->instance, address,
                               std::span<std::byte>(state.rx_buf, count));
    }

    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), names.request_from);
        return 0;
    }
    state.rx_len = count;
    return count;
}

std::size_t TwoWire::requestFrom(int address, int quantity, int send_stop) {
    if (bus_ >= wire_bus_count) {
        record_failure(Status::Unsupported, "Wire.requestFrom");
        return 0;
    }
    if (address < 0 || address > 0x7F) {
        CallScope scope{wire_names_[bus_].request_from};
        record_failure(Status::BadArgument, wire_names_[bus_].request_from);
        return 0;
    }
    if (quantity <= 0) return 0;
    return requestFrom(static_cast<byte>(address), static_cast<std::size_t>(quantity), send_stop != 0);
}

int TwoWire::available() {
    if (bus_ >= wire_bus_count) return 0;
    const auto& state = wire_states_[bus_];
    CallScope scope{wire_names_[bus_].available};
    return static_cast<int>(state.rx_len - state.rx_head);
}

int TwoWire::read() {
    if (bus_ >= wire_bus_count) return -1;
    auto& state = wire_states_[bus_];
    CallScope scope{wire_names_[bus_].read};
    if (state.rx_head >= state.rx_len) return -1;
    return static_cast<int>(static_cast<byte>(state.rx_buf[state.rx_head++]));
}

int TwoWire::peek() {
    if (bus_ >= wire_bus_count) return -1;
    const auto& state = wire_states_[bus_];
    CallScope scope{wire_names_[bus_].peek};
    if (state.rx_head >= state.rx_len) return -1;
    return static_cast<int>(static_cast<byte>(state.rx_buf[state.rx_head]));
}

void TwoWire::flush() {
    if (bus_ >= wire_bus_count) return;
    CallScope scope{wire_names_[bus_].flush};
}

TwoWire Wire{0};
TwoWire Wire1{1};
TwoWire Wire2{2};

// HardwareSerial implementation. Each object is one port; its state lives in
// serial_states_[port_].
bool HardwareSerial::begin(unsigned long baud, unsigned int config) {
    if (port_ < 1 || port_ >= serial_port_count) {
        record_failure(Status::Unsupported, "HardwareSerial.begin");
        return false;
    }
    const auto& names = serial_names_[port_];
    auto& state = serial_states_[port_];
    CallScope scope{names.begin};
    if (config != SERIAL_8N1) {
        record_failure(Status::Unsupported, names.begin);
        return false;
    }
    auto wiring = board_uart(port_);
    if (!wiring && state.tx && state.rx) wiring = mm::mcu::UartWiring{port_ - 1, 0, 0};
    if (!wiring) {
        record_failure(Status::Unsupported, names.begin);
        return false;
    }
    if (state.tx) wiring->transmit_gpio = *state.tx;
    if (state.rx) wiring->receive_gpio = *state.rx;
    if (state.begun && state.wiring) (void)mm::mcu::uart_release(state.wiring->instance);
    const mm::mcu::UartConfiguration uart_config{wiring->instance, wiring->transmit_gpio,
                                                  wiring->receive_gpio, baud};
    const auto st = mm::mcu::uart_configure(uart_config);
    if (st != mm::mcu::Status::Ok) {
        state.begun = false;
        record_failure(from(st), names.begin);
        return false;
    }
    state.wiring = wiring;
    state.begun = true;
    state.head = 0;
    state.length = 0;
    return true;
}

bool HardwareSerial::end() {
    if (port_ < 1 || port_ >= serial_port_count) {
        record_failure(Status::Unsupported, "HardwareSerial.end");
        return false;
    }
    auto& state = serial_states_[port_];
    CallScope scope{serial_names_[port_].end};
    if (!state.begun || !state.wiring) return true;
    const auto st = mm::mcu::uart_release(state.wiring->instance);
    state.begun = false;
    state.head = 0;
    state.length = 0;
    if (st != mm::mcu::Status::Ok) {
        record_failure(from(st), serial_names_[port_].end);
        return false;
    }
    return true;
}

bool HardwareSerial::setTX(unsigned int pin) {
    if (port_ < 1 || port_ >= serial_port_count) return false;
    auto& state = serial_states_[port_];
    if (state.begun) return state.wiring && state.wiring->transmit_gpio == pin;
    state.tx = pin;
    return true;
}

bool HardwareSerial::setRX(unsigned int pin) {
    if (port_ < 1 || port_ >= serial_port_count) return false;
    auto& state = serial_states_[port_];
    if (state.begun) return state.wiring && state.wiring->receive_gpio == pin;
    state.rx = pin;
    return true;
}

HardwareSerial::HardwareSerial() = default;
HardwareSerial::HardwareSerial(unsigned int port) : port_(port) {}

std::size_t HardwareSerial::write(byte b) { return write(&b, 1); }

// Queues all of buffer, waiting for room up to the stream's timeout. What was
// queued is returned; a timeout or a failure records the error.
std::size_t HardwareSerial::write(const byte* buffer, std::size_t size) {
    if (port_ < 1 || port_ >= serial_port_count) {
        record_failure(Status::Unsupported, "HardwareSerial.write");
        setWriteError();
        return 0;
    }
    const auto& names = serial_names_[port_];
    auto& state = serial_states_[port_];
    CallScope scope{names.write};
    if (!state.begun || !state.wiring) {
        record_failure(Status::NotInitialized, names.write);
        setWriteError();
        return 0;
    }
    if (buffer == nullptr || size == 0) return 0;
    std::size_t done = 0;
    auto start = millis();
    while (done < size) {
        std::size_t accepted = 0;
        const auto st = mm::mcu::uart_write(
            state.wiring->instance,
            std::span<const std::byte>(reinterpret_cast<const std::byte*>(buffer) + done,
                                       size - done),
            accepted);
        if (st != mm::mcu::Status::Ok) {
            record_failure(from(st), names.write);
            setWriteError();
            return done;
        }
        done += accepted;
        if (done == size) break;
        if (exit_requested_) break;
        if (accepted > 0) {
            start = millis();
        } else {
            if (millis() - start >= getTimeout()) {
                record_failure(Status::Timeout, names.write);
                setWriteError();
                break;
            }
            (void)mm::mcu::delay_us(100);
        }
    }
    return done;
}

int HardwareSerial::available() {
    if (port_ < 1 || port_ >= serial_port_count) return 0;
    fill_serial(port_);
    return static_cast<int>(serial_states_[port_].length);
}

int HardwareSerial::read() {
    if (port_ < 1 || port_ >= serial_port_count) return -1;
    auto& state = serial_states_[port_];
    if (state.length == 0) fill_serial(port_);
    if (state.length == 0) return -1;
    const auto value = static_cast<int>(static_cast<byte>(state.buffer[state.head]));
    ++state.head;
    --state.length;
    return value;
}

int HardwareSerial::peek() {
    if (port_ < 1 || port_ >= serial_port_count) return -1;
    auto& state = serial_states_[port_];
    if (state.length == 0) fill_serial(port_);
    if (state.length == 0) return -1;
    return static_cast<int>(static_cast<byte>(state.buffer[state.head]));
}

void HardwareSerial::flush() {}

HardwareSerial::operator bool() const {
    if (port_ < 1 || port_ >= serial_port_count) return false;
    return serial_states_[port_].begun;
}

HardwareSerial Serial1{1};
HardwareSerial Serial2{2};

// The legacy profile. Each forwards to the core function it loosens; a value
// the core has no spelling for is refused here with BadArgument, under the
// core function's name, and the core function is not called.
namespace legacy {

namespace {

constexpr unsigned int no_analog_pin = ~0u;

[[nodiscard]] Level level_of(int value) { return value == 0 ? LOW : HIGH; }

[[nodiscard]] bool mode_of(int value, Mode& mode) {
    switch (value) {
        case 0: mode = INPUT; return true;
        case 1: mode = OUTPUT; return true;
        case 2: mode = INPUT_PULLUP; return true;
        case 3: mode = INPUT_PULLDOWN; return true;
        default: return false;
    }
}

[[nodiscard]] bool bit_order_of(int value, BitOrder& order) {
    switch (value) {
        case 0: order = LSBFIRST; return true;
        case 1: order = MSBFIRST; return true;
        default: return false;
    }
}

}  // namespace

bool digitalWrite(unsigned int pin, int level) {
    return mm::sketch::digitalWrite(pin, level_of(level));
}

bool digitalWrite(Led led, int level) {
    return mm::sketch::digitalWrite(led, level_of(level));
}

bool pinMode(unsigned int pin, int mode) {
    Mode chosen = INPUT;
    if (!mode_of(mode, chosen)) {
        CallScope scope{"pinMode"};
        record_failure(Status::BadArgument, "pinMode");
        return false;
    }
    return mm::sketch::pinMode(pin, chosen);
}

bool pinMode(Led led, int mode) {
    Mode chosen = INPUT;
    if (!mode_of(mode, chosen)) {
        CallScope scope{"pinMode"};
        record_failure(Status::BadArgument, "pinMode");
        return false;
    }
    return mm::sketch::pinMode(led, chosen);
}

int analogRead(unsigned char pin) {
    return mm::sketch::analogRead(static_cast<unsigned int>(pin));
}

int analogRead(int pin) {
    return mm::sketch::analogRead(pin < 0 ? no_analog_pin : static_cast<unsigned int>(pin));
}

int analogRead(long pin) {
    return mm::sketch::analogRead(pin < 0 || static_cast<unsigned long>(pin) > no_analog_pin
                                      ? no_analog_pin
                                      : static_cast<unsigned int>(pin));
}

int analogRead(unsigned long pin) {
    return mm::sketch::analogRead(pin > no_analog_pin ? no_analog_pin
                                                      : static_cast<unsigned int>(pin));
}

unsigned long pulseIn(unsigned int pin, int value, unsigned long timeout) {
    return mm::sketch::pulseIn(pin, level_of(value), timeout);
}

unsigned long pulseInLong(unsigned int pin, int value, unsigned long timeout) {
    return mm::sketch::pulseInLong(pin, level_of(value), timeout);
}

byte shiftIn(unsigned int data_pin, unsigned int clock_pin, int bit_order) {
    BitOrder order = MSBFIRST;
    if (!bit_order_of(bit_order, order)) {
        CallScope scope{"shiftIn"};
        record_failure(Status::BadArgument, "shiftIn");
        return 0;
    }
    return mm::sketch::shiftIn(data_pin, clock_pin, order);
}

void shiftOut(unsigned int data_pin, unsigned int clock_pin, int bit_order, byte val) {
    BitOrder order = MSBFIRST;
    if (!bit_order_of(bit_order, order)) {
        CallScope scope{"shiftOut"};
        record_failure(Status::BadArgument, "shiftOut");
        return;
    }
    mm::sketch::shiftOut(data_pin, clock_pin, order, val);
}

}  // namespace legacy

} // namespace mm::sketch
