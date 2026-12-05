// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>
#include <system_error>

export module mm.fs.directory;

import mm.fs;

export namespace mm::fs::directory {

// What only the platform knows, supplied by the provider that attaches a
// volume. status_of is required; metadata is optional.
struct Host {
    // The Status a std::filesystem or stream error maps to. errno values
    // reach it in std::generic_category.
    Status (*status_of)(std::error_code error) = nullptr;
    // Completes stat for the entry at full, whose status is found: sets
    // modified, seconds since 1970-01-01 UTC, and read_only, from the host's
    // own metadata. kind and size are already set. Without it modified is 0
    // and only a read-only volume reads as read_only.
    void (*metadata)(const std::filesystem::path& full, const std::filesystem::file_status& found,
                     Stat& stat) = nullptr;
};

// Whether offset can be passed to a seek whose position type holds at most
// max. Checked before any narrowing conversion: a C stream positions with
// long, which is 32 bits on some targets, and std::filebuf with
// std::streamoff.
[[nodiscard]] bool offset_fits(std::uint64_t offset, std::uint64_t max);

// A directory of the platform's file system as an mm.fs volume, through the
// C++ standard library alone: std::filesystem, with its std::error_code
// overloads, for the tree; a C stream from fopen's exclusive "w+bx" for a
// CreateNew handle; std::filebuf for every other handle.
//
// It keeps mm.fs's Volume rules that the host would not: a file open for
// writing cannot be opened again, removed, or renamed, and rename never
// replaces a target. With contain_symlinks, an entry whose links resolve
// outside the root is absent. sync hands the bytes to the host; the standard
// library has no fsync. A seek beyond the position type's range is
// BadArgument and leaves the position where it was.
//
// 32 files and 8 directories may be open at once.
class DirectoryVolume final : public Volume {
public:
    [[nodiscard]] bool in_use() const { return in_use_; }
    // Attaches root, an existing directory. NotFound or NotDirectory for a
    // root that is not one; BadArgument without host.status_of.
    [[nodiscard]] Status attach(const std::filesystem::path& root, bool read_only,
                                bool contain_symlinks, const Host& host);
    // Closes every open file and directory and frees the volume.
    void detach();

    [[nodiscard]] Status open(std::string_view path, Access access, Disposition disposition,
                              Handle& handle) override;
    [[nodiscard]] Status read(Handle handle, std::span<std::byte> into,
                              std::size_t& count) override;
    [[nodiscard]] Status write(Handle handle, std::span<const std::byte> from,
                               std::size_t& count) override;
    [[nodiscard]] Status seek(Handle handle, std::uint64_t offset) override;
    [[nodiscard]] Status tell(Handle handle, std::uint64_t& offset) override;
    [[nodiscard]] Status truncate(Handle handle) override;
    [[nodiscard]] Status sync(Handle handle) override;
    [[nodiscard]] Status file_stat(Handle handle, Stat& stat) override;
    [[nodiscard]] Status close(Handle handle) override;

    [[nodiscard]] Status open_directory(std::string_view path, Handle& handle) override;
    [[nodiscard]] Status next(Handle handle, std::span<char> name, std::size_t& length,
                              Stat& stat, bool& done) override;
    [[nodiscard]] Status close_directory(Handle handle) override;

    [[nodiscard]] Status stat(std::string_view path, Stat& stat) override;
    [[nodiscard]] Status make_directory(std::string_view path) override;
    [[nodiscard]] Status remove(std::string_view path) override;
    [[nodiscard]] Status rename(std::string_view from, std::string_view to) override;
    [[nodiscard]] Status space(Space& space) override;
    [[nodiscard]] Status flush() override;

private:
    struct FileSlot {
        bool used = false;
        std::filebuf buffer;
        // A CreateNew handle keeps the std::FILE* of its exclusive open
        // instead of buffer, so the file it created is the file it refers
        // to. Null for every other handle.
        std::FILE* stream = nullptr;
        std::filesystem::path path;
        Access access = Access::Read;
        bool writing = false;    // the last transfer was a write
    };
    struct DirectorySlot {
        bool used = false;
        std::filesystem::path path;
        std::filesystem::directory_iterator iterator;
    };

    [[nodiscard]] Status status_of(std::error_code error) const;
    [[nodiscard]] Status last_error() const;
    [[nodiscard]] Status exists(const std::filesystem::path& full,
                                std::filesystem::file_status& found) const;
    [[nodiscard]] Status parent_is_directory(const std::filesystem::path& full) const;
    [[nodiscard]] Status locate(std::string_view relative, std::filesystem::path& full) const;
    [[nodiscard]] Status describe(const std::filesystem::path& full, Stat& stat) const;
    [[nodiscard]] bool open_on(const std::filesystem::path& full, bool writers_only) const;
    [[nodiscard]] bool open_beneath(const std::filesystem::path& full) const;
    [[nodiscard]] FileSlot* file(Handle handle);
    // Flushes a slot's buffered writes, whichever stream it holds.
    [[nodiscard]] static bool synced(FileSlot& slot);

    Host host_;
    std::filesystem::path root_;
    bool read_only_ = false;
    bool contain_symlinks_ = true;
    bool in_use_ = false;
    std::array<FileSlot, 32> files_;
    std::array<DirectorySlot, 8> directories_;
};

}  // namespace mm::fs::directory
