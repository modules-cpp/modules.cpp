// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstdint>
#include <span>
#include <string_view>

module basic.files;

// The bodies live here. The resource delegates to mm.fs; the line discipline
// (\n boundary, max length) is basic.files' own layer.

namespace basic::files {

namespace {

// Maps an mm.fs status onto the basic outcome vocabulary.
basic::Status map_status(mm::fs::Status status) {
    switch (status) {
        case mm::fs::Status::Ok: return basic::success();
        case mm::fs::Status::BadArgument: return basic::Status(basic::StatusCode::invalid_argument);
        case mm::fs::Status::Unsupported: return basic::Status(basic::StatusCode::unsupported);
        case mm::fs::Status::NotFound: return basic::Status(basic::StatusCode::not_found);
        case mm::fs::Status::Exists: return basic::Status(basic::StatusCode::already_exists);
        case mm::fs::Status::NotDirectory:
            return basic::Status(basic::StatusCode::invalid_argument);
        case mm::fs::Status::IsDirectory:
            return basic::Status(basic::StatusCode::invalid_argument);
        case mm::fs::Status::NotEmpty: return basic::Status(basic::StatusCode::busy);
        case mm::fs::Status::NoSpace: return basic::Status(basic::StatusCode::capacity);
        case mm::fs::Status::ReadOnly: return basic::Status(basic::StatusCode::permission);
        case mm::fs::Status::NameTooLong:
            return basic::Status(basic::StatusCode::range);
        case mm::fs::Status::TooMany: return basic::Status(basic::StatusCode::busy);
        case mm::fs::Status::Busy: return basic::Status(basic::StatusCode::busy);
        case mm::fs::Status::CrossVolume: return basic::Status(basic::StatusCode::permission);
        case mm::fs::Status::Corrupt:
            return basic::Status(basic::StatusCode::io_error);
        case mm::fs::Status::Timeout: return basic::Status(basic::StatusCode::timeout);
        case mm::fs::Status::TransportError:
            return basic::Status(basic::StatusCode::io_error);
    }
    return basic::Status(basic::StatusCode::io_error);
}

// A bounded path check: non-empty, and at most files_max_path_length.
bool path_is_valid(std::string_view path) {
    return !path.empty() &&
           static_cast<int>(path.size()) <= files_max_path_length;
}

}  // namespace

bool File::is_open() const {
    return impl_.is_open();
}

basic::Status File::read_line(basic::String& out) {
    if (!impl_.is_open()) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    out = "";
    // one byte at a time, so a line never consumes the bytes past its \n
    while (true) {
        std::byte buf[1];
        std::size_t count = 0;
        const auto status = impl_.read(buf, count);
        if (!map_status(status).ok()) {
            return map_status(status);
        }
        if (count == 0) {
            // end of file: the line is complete (partial or not)
            return basic::success();
        }
        const char c = static_cast<char>(buf[0]);
        if (c == '\n') {
            return basic::success();
        }
        if (!out.append(c).ok()) {
            return basic::Status(basic::StatusCode::capacity);
        }
        if (out.length() >= files_max_line_length) {
            return basic::Status(basic::StatusCode::capacity);
        }
    }
}

basic::Status File::write_line(const basic::String& text) {
    if (!impl_.is_open()) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    if (text.length() > files_max_line_length) {
        return basic::Status(basic::StatusCode::capacity);
    }
    // the whole line plus the \n boundary
    std::byte buf[files_max_line_length + 1];
    for (int i = 0; i < text.length(); ++i) {
        buf[i] = static_cast<std::byte>(text.data()[i]);
    }
    buf[text.length()] = static_cast<std::byte>('\n');
    const auto text_span = std::span<const std::byte>(buf, static_cast<std::size_t>(text.length() + 1));
    std::size_t written = 0;
    const auto status = impl_.write(text_span, written);
    if (!map_status(status).ok()) {
        return map_status(status);
    }
    if (written != static_cast<std::size_t>(text.length() + 1)) {
        return basic::Status(basic::StatusCode::capacity);
    }
    return basic::success();
}

basic::Status File::read_byte(char& c) {
    if (!impl_.is_open()) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    std::byte buf[1];
    std::size_t count = 0;
    const auto status = impl_.read(buf, count);
    if (!map_status(status).ok()) {
        return map_status(status);
    }
    if (count != 1) {
        return basic::Status(basic::StatusCode::end_of_input);
    }
    c = static_cast<char>(buf[0]);
    return basic::success();
}

basic::Status File::write_byte(char c) {
    if (!impl_.is_open()) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    const std::byte buf[1] = {static_cast<std::byte>(c)};
    std::size_t written = 0;
    const auto status = impl_.write(buf, written);
    if (!map_status(status).ok()) {
        return map_status(status);
    }
    if (written != 1) {
        return basic::Status(basic::StatusCode::capacity);
    }
    return basic::success();
}

basic::Status File::close() {
    if (!impl_.is_open()) {
        return basic::success();
    }
    const auto status = impl_.close();
    return map_status(status);
}

basic::Status open(std::string_view path, File& out) {
    if (!path_is_valid(path)) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    const auto status = mm::fs::open(path, mm::fs::Access::ReadWrite,
                                     mm::fs::Disposition::OpenExisting, out.impl_);
    if (!map_status(status).ok()) {
        return map_status(status);
    }
    return basic::success();
}

basic::Status create(std::string_view path, File& out) {
    if (!path_is_valid(path)) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    const auto status = mm::fs::open(path, mm::fs::Access::ReadWrite,
                                     mm::fs::Disposition::CreateNew, out.impl_);
    if (!map_status(status).ok()) {
        return map_status(status);
    }
    return basic::success();
}

basic::Status remove(std::string_view path) {
    if (!path_is_valid(path)) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    const auto status = mm::fs::remove(path);
    return map_status(status);
}

bool exists(std::string_view path) {
    if (!path_is_valid(path)) {
        return false;
    }
    mm::fs::Stat stat{};
    const auto status = mm::fs::stat(path, stat);
    return map_status(status).ok();
}

}  // namespace basic::files
