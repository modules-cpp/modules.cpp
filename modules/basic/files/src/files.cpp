// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

module basic.files;

// The bodies live here. The resource delegates to mm.fs; the line discipline
// (\n boundary, max length) is basic.files' own layer.

namespace basic {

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
            return basic::Status(basic::StatusCode::invalid_argument);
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

// A bounded path check (spec 22.3): an empty path, a path longer than
// max_path_length, or a path containing a zero code unit is invalid_argument.
basic::Status validate_path(std::string_view path) {
    if (path.empty()) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    if (static_cast<int>(path.size()) > basic::files::max_path_length) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    for (const char c : path) {
        if (c == '\0') {
            return basic::Status(basic::StatusCode::invalid_argument);
        }
    }
    return basic::success();
}

// The handles open through basic.files, against max_open (spec 22.3).
int open_handles = 0;

}  // namespace

File::~File() {
    if (impl_.is_open()) {
        static_cast<void>(impl_.close());
        --open_handles;
    }
}

bool File::is_open() const {
    return impl_.is_open();
}

basic::Status File::read_line(basic::String& out) {
    if (!impl_.is_open()) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    // Spec 22.4: the argument is left unchanged on any failure, so the line
    // is built in a local and assigned only on success.
    basic::String line;
    // Remember the position at the start of the line, so an overlong line can
    // be put back (spec 25.4).  A volume that cannot report the position
    // cannot honor that contract: it is recorded and the rollback reports the
    // honest status on the overlong path, while a well-behaved line still
    // reads.
    std::uint64_t line_start = 0;
    const auto tell_status = impl_.tell(line_start);
    const bool have_start = map_status(tell_status).ok();
    const auto tell_failure = map_status(tell_status);

    // A line past max_line_length (or past the String) puts the position
    // back and reports capacity; a position that could not be reported
    // cannot be put back, so its failure is reported instead.
    const auto overlong = [&]() -> basic::Status {
        if (!have_start) {
            return tell_failure;
        }
        const auto seek_status = impl_.seek(line_start);
        if (!map_status(seek_status).ok()) {
            return map_status(seek_status);
        }
        return basic::Status(basic::StatusCode::capacity);
    };
    const auto take = [&](char c) -> bool {
        return line.append(c).ok() && line.length() <= basic::files::max_line_length;
    };
    // A \r is held until the next byte decides it: dropped before \n (spec
    // 18.4 / 22.4), content otherwise.  Holding it means a full-length line
    // ending in \r\n is not refused for the \r.
    bool pending_cr = false;

    while (true) {
        std::byte buf[1];
        std::size_t count = 0;
        const auto status = impl_.read(buf, count);
        if (!map_status(status).ok()) {
            return map_status(status);
        }
        if (count == 0) {
            // end of file: the line is complete (partial or not)
            if (pending_cr && !take('\r')) {
                return overlong();
            }
            if (line.is_empty() && !pending_cr) {
                // end of file before any bytes (spec 22.3)
                return basic::Status(basic::StatusCode::end_of_input);
            }
            out = line;
            return basic::success();
        }
        const char c = static_cast<char>(buf[0]);
        if (c == '\n') {
            out = line;
            return basic::success();
        }
        if (pending_cr) {
            pending_cr = false;
            if (!take('\r')) {
                return overlong();
            }
        }
        if (c == '\r') {
            pending_cr = true;
            continue;
        }
        if (!take(c)) {
            return overlong();
        }
    }
}

basic::Status File::write_line(const basic::String& text) {
    if (!impl_.is_open()) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    // Spec 22.4: a line may not hold the boundary, and may not end in a \r
    // that read_line would strip.
    for (int i = 0; i < text.length(); ++i) {
        if (basic::detail::data(text)[i] == '\n') {
            return basic::Status(basic::StatusCode::invalid_argument);
        }
    }
    if (text.length() > 0 && basic::detail::data(text)[text.length() - 1] == '\r') {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    if (text.length() > basic::files::max_line_length) {
        return basic::Status(basic::StatusCode::capacity);
    }
    // the whole line plus the \n boundary
    std::byte buf[basic::files::max_line_length + 1];
    for (int i = 0; i < text.length(); ++i) {
        buf[i] = static_cast<std::byte>(basic::detail::data(text)[i]);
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

basic::Status File::read_byte(basic::byte& c) {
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
    c = static_cast<basic::byte>(buf[0]);
    return basic::success();
}

basic::Status File::write_byte(basic::byte c) {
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
    if (!impl_.is_open()) {
        --open_handles;
    }
    return map_status(status);
}

}  // namespace basic

namespace basic::files {

basic::Status open(const basic::String& path, basic::File& out) {
    // Spec 22.3: a handle that is already open is busy and left unchanged.
    if (out.impl_.is_open()) {
        return basic::Status(basic::StatusCode::busy);
    }
    const auto path_view = std::string_view(basic::detail::data(path), static_cast<std::size_t>(path.length()));
    const auto path_status = basic::validate_path(path_view);
    if (!path_status.ok()) {
        return path_status;
    }
    if (basic::open_handles >= max_open) {
        return basic::Status(basic::StatusCode::busy);
    }
    // Spec 22.3 steps 5 and 6, decided from a lookup before the volume's own
    // read-only check: a directory is invalid_argument, and a missing path is
    // not_found even on a read-only volume.
    mm::fs::Stat stat{};
    const auto looked_up = mm::fs::stat(path_view, stat);
    if (looked_up != mm::fs::Status::Ok) {
        return map_status(looked_up);
    }
    if (stat.kind == mm::fs::Kind::Directory) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    const auto status = mm::fs::open(path_view, mm::fs::Access::ReadWrite,
                                     mm::fs::Disposition::OpenExisting, out.impl_);
    if (!map_status(status).ok()) {
        return map_status(status);
    }
    ++basic::open_handles;
    return basic::success();
}

basic::Status create(const basic::String& path, basic::File& out) {
    // Spec 22.3: a handle that is already open is busy and left unchanged.
    if (out.impl_.is_open()) {
        return basic::Status(basic::StatusCode::busy);
    }
    const auto path_view = std::string_view(basic::detail::data(path), static_cast<std::size_t>(path.length()));
    const auto path_status = basic::validate_path(path_view);
    if (!path_status.ok()) {
        return path_status;
    }
    if (basic::open_handles >= max_open) {
        return basic::Status(basic::StatusCode::busy);
    }
    // Spec 22.3 steps 5 and 6, decided from a lookup before the volume's own
    // read-only check: a directory is invalid_argument, and an existing path
    // is already_exists even on a read-only volume.
    mm::fs::Stat stat{};
    const auto looked_up = mm::fs::stat(path_view, stat);
    if (looked_up == mm::fs::Status::Ok) {
        if (stat.kind == mm::fs::Kind::Directory) {
            return basic::Status(basic::StatusCode::invalid_argument);
        }
        return basic::Status(basic::StatusCode::already_exists);
    }
    if (looked_up != mm::fs::Status::NotFound) {
        return map_status(looked_up);
    }
    const auto status = mm::fs::open(path_view, mm::fs::Access::ReadWrite,
                                     mm::fs::Disposition::CreateNew, out.impl_);
    if (!map_status(status).ok()) {
        return map_status(status);
    }
    ++basic::open_handles;
    return basic::success();
}

basic::Status remove(const basic::String& path) {
    const auto path_view = std::string_view(basic::detail::data(path), static_cast<std::size_t>(path.length()));
    const auto path_status = basic::validate_path(path_view);
    if (!path_status.ok()) {
        return path_status;
    }
    // Spec 22.3: remove removes only a regular file; a directory is
    // invalid_argument, whatever the volume would allow.  A lookup that
    // fails is reported, never followed by a removal.  mm.fs's remove also
    // takes an empty directory, so this check relies on the exclusive access
    // that spec 24.4 requires a target supplying basic.files to enforce: no
    // other process can replace the path between the lookup and the removal.
    mm::fs::Stat stat{};
    const auto looked_up = map_status(mm::fs::stat(path_view, stat));
    if (!looked_up.ok()) {
        return looked_up;
    }
    if (stat.kind == mm::fs::Kind::Directory) {
        return basic::Status(basic::StatusCode::invalid_argument);
    }
    const auto status = mm::fs::remove(path_view);
    return map_status(status);
}

bool exists(const basic::String& path) {
    const auto path_view = std::string_view(basic::detail::data(path), static_cast<std::size_t>(path.length()));
    const auto path_status = basic::validate_path(path_view);
    if (!path_status.ok()) {
        return false;
    }
    mm::fs::Stat stat{};
    const auto status = mm::fs::stat(path_view, stat);
    return map_status(status).ok();
}

}  // namespace basic::files
