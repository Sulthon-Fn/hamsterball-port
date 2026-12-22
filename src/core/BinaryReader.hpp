#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>

namespace hb::core {

/**
 * ARM64-safe, little-endian, bounds-checked binary stream reader.
 *
 * Original Hamsterball binary assets (.MESHWORLD, .MESH, etc.) were authored
 * for 32-bit x86 little-endian Windows. To guarantee portability and memory
 * safety on 64-bit Desktop and Android ARM64:
 *   - Never reads directly into C++ structs via fread/memcpy/reinterpret_cast.
 *   - Decodes little-endian scalars byte-by-byte (zero unaligned memory loads).
 *   - Uses explicit fixed-width types (int32_t, uint32_t, IEEE-754 float/double).
 *   - Performs overflow-safe bounds checks (`count <= remaining()`) before every read.
 */
class BinaryReader {
public:
    static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559,
                  "BinaryReader requires 32-bit IEEE-754 float");
    static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559,
                  "BinaryReader requires 64-bit IEEE-754 double");

    explicit BinaryReader(std::span<const uint8_t> data) noexcept
        : data_(data), pos_(0) {}

    BinaryReader(const uint8_t* ptr, size_t size) noexcept
        : data_(ptr, ptr != nullptr ? size : 0), pos_(0) {}

    [[nodiscard]] size_t tell() const noexcept { return pos_; }
    [[nodiscard]] size_t size() const noexcept { return data_.size(); }
    [[nodiscard]] size_t remaining() const noexcept { return data_.size() - pos_; }
    [[nodiscard]] bool eof() const noexcept { return pos_ == data_.size(); }
    [[nodiscard]] bool has_error() const noexcept { return error_msg_ != nullptr; }

    [[nodiscard]] std::string last_error() const {
        if (error_msg_ == nullptr) {
            return {};
        }
        return std::string(error_msg_) + " at offset " + std::to_string(error_offset_) +
               " (size=" + std::to_string(data_.size()) + ")";
    }

    [[nodiscard]] bool can_read(size_t byte_count) const noexcept {
        return byte_count <= remaining();
    }

    [[nodiscard]] bool seek(size_t offset) noexcept {
        if (offset > data_.size()) {
            set_error("seek out of bounds");
            return false;
        }
        pos_ = offset;
        return true;
    }

    [[nodiscard]] bool skip(size_t byte_count) noexcept {
        if (!can_read(byte_count)) {
            set_error("skip out of bounds");
            return false;
        }
        pos_ += byte_count;
        return true;
    }

    [[nodiscard]] bool read_u8(uint8_t& out) noexcept {
        if (!can_read(1)) {
            set_error("read_u8 out of bounds");
            return false;
        }
        out = data_[pos_];
        pos_ += 1;
        return true;
    }

    [[nodiscard]] bool read_i8(int8_t& out) noexcept {
        uint8_t raw = 0;
        if (!read_u8(raw)) {
            return false;
        }
        out = std::bit_cast<int8_t>(raw);
        return true;
    }

    [[nodiscard]] bool read_u16(uint16_t& out) noexcept {
        if (!can_read(2)) {
            set_error("read_u16 out of bounds");
            return false;
        }
        out = static_cast<uint16_t>(
            static_cast<uint16_t>(data_[pos_]) |
            static_cast<uint16_t>(static_cast<uint16_t>(data_[pos_ + 1]) << 8U));
        pos_ += 2;
        return true;
    }

    [[nodiscard]] bool read_i16(int16_t& out) noexcept {
        uint16_t raw = 0;
        if (!read_u16(raw)) {
            return false;
        }
        out = std::bit_cast<int16_t>(raw);
        return true;
    }

    [[nodiscard]] bool read_u32(uint32_t& out) noexcept {
        if (!can_read(4)) {
            set_error("read_u32 out of bounds");
            return false;
        }
        out = static_cast<uint32_t>(data_[pos_]) |
              (static_cast<uint32_t>(data_[pos_ + 1]) << 8U) |
              (static_cast<uint32_t>(data_[pos_ + 2]) << 16U) |
              (static_cast<uint32_t>(data_[pos_ + 3]) << 24U);
        pos_ += 4;
        return true;
    }

    [[nodiscard]] bool read_i32(int32_t& out) noexcept {
        uint32_t raw = 0;
        if (!read_u32(raw)) {
            return false;
        }
        out = std::bit_cast<int32_t>(raw);
        return true;
    }

    [[nodiscard]] bool read_u64(uint64_t& out) noexcept {
        if (!can_read(8)) {
            set_error("read_u64 out of bounds");
            return false;
        }
        out = static_cast<uint64_t>(data_[pos_]) |
              (static_cast<uint64_t>(data_[pos_ + 1]) << 8U) |
              (static_cast<uint64_t>(data_[pos_ + 2]) << 16U) |
              (static_cast<uint64_t>(data_[pos_ + 3]) << 24U) |
              (static_cast<uint64_t>(data_[pos_ + 4]) << 32U) |
              (static_cast<uint64_t>(data_[pos_ + 5]) << 40U) |
              (static_cast<uint64_t>(data_[pos_ + 6]) << 48U) |
              (static_cast<uint64_t>(data_[pos_ + 7]) << 56U);
        pos_ += 8;
        return true;
    }

    [[nodiscard]] bool read_i64(int64_t& out) noexcept {
        uint64_t raw = 0;
        if (!read_u64(raw)) {
            return false;
        }
        out = std::bit_cast<int64_t>(raw);
        return true;
    }

    [[nodiscard]] bool read_f32(float& out) noexcept {
        uint32_t bits = 0;
        if (!read_u32(bits)) {
            return false;
        }
        out = std::bit_cast<float>(bits);
        return true;
    }

    [[nodiscard]] bool read_f64(double& out) noexcept {
        uint64_t bits = 0;
        if (!read_u64(bits)) {
            return false;
        }
        out = std::bit_cast<double>(bits);
        return true;
    }

    [[nodiscard]] bool read_bytes(std::span<uint8_t> dst) noexcept {
        if (!can_read(dst.size())) {
            set_error("read_bytes out of bounds");
            return false;
        }
        if (!dst.empty()) {
            std::memcpy(dst.data(), data_.data() + pos_, dst.size());
            pos_ += dst.size();
        }
        return true;
    }

    /**
     * Reads a Hamsterball length-prefixed NUL-terminated string:
     *   [int32_t length (including trailing NUL, >= 1)] [uint8_t bytes[length]]
     */
    [[nodiscard]] bool read_length_prefixed_string(std::string& out,
                                                   size_t max_len = 65536) {
        int32_t raw_len = 0;
        if (!read_i32(raw_len)) {
            return false;
        }
        if (raw_len <= 0) {
            set_error("invalid string length (<= 0)");
            return false;
        }
        const auto len = static_cast<size_t>(raw_len);
        if (len > max_len) {
            set_error("string length exceeds max_len limit");
            return false;
        }
        if (!can_read(len)) {
            set_error("string payload out of bounds");
            return false;
        }

        size_t effective_len = len;
        while (effective_len > 0 && data_[pos_ + effective_len - 1] == 0) {
            --effective_len;
        }

        out.resize(effective_len);
        for (size_t i = 0; i < effective_len; ++i) {
            out[i] = static_cast<char>(data_[pos_ + i]);
        }
        pos_ += len;
        return true;
    }

private:
    void set_error(const char* msg) noexcept {
        if (error_msg_ == nullptr) {
            error_msg_ = msg;
            error_offset_ = pos_;
        }
    }

    std::span<const uint8_t> data_;
    size_t pos_;
    const char* error_msg_ = nullptr;
    size_t error_offset_ = 0;
};

}  // namespace hb::core
