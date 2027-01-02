#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace k1 {

// KOTOR I (English PC). Disk offsets and references stay 16/32-bit on x64.
// Access is by physical row, not by the optional text displayed as its label.
class TwoDA {
public:
    explicit TwoDA(const std::vector<std::uint8_t>& data);
    std::size_t rows() const noexcept { return labels_.size(); }
    std::size_t columns() const noexcept { return columns_.size(); }
    bool has(std::string column) const;
    const std::string& label(std::size_t row) const;
    const std::string& get(std::size_t row, std::string column) const;
    int integer(std::size_t row, std::string column, int fallback = -1) const;

private:
    std::map<std::string, std::size_t> columns_;
    std::vector<std::string> labels_;
    std::vector<std::uint16_t> cells_;
    std::vector<std::string> values_;
};

// Read-only installation index. One object per PC game root. Only requested
// BIFs are opened so a partial installation can be used to test a subsystem.
// Override loose files supersede packaged resources. TLK text is UTF-8.
class Resources {
public:
    explicit Resources(const std::filesystem::path& root);
    const std::filesystem::path& root() const noexcept { return root_; }
    std::string sound(std::uint32_t strref) const;
    std::vector<std::string> names(std::uint16_t type) const;
    bool has(std::string resref, std::uint16_t type) const;
    std::size_t count() const noexcept { return index_.size(); } // KEY entries
    std::vector<std::uint8_t> read(std::string resref, std::uint16_t type) const;
    TwoDA table(std::string resref) const;
    std::string text(std::uint32_t strref) const;

private:
    struct ScriptCache;
    std::shared_ptr<ScriptCache> scripts_;
    struct Archive {
        std::string name;
        std::uint32_t size;
    };
    std::filesystem::path root_;
    std::vector<Archive> archives_;
    std::map<std::pair<std::string, std::uint16_t>, std::uint32_t> index_;
    std::map<std::string, std::filesystem::path> data_, overrides_;
    std::vector<std::uint8_t> dialog_;
    std::uint32_t strings_ = 0, textOffset_ = 0;
};

} // namespace k1
