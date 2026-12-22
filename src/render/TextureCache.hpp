#pragma once

#include "render/GlApi.hpp"

#include <cstddef>
#include <string>
#include <unordered_map>

namespace hb::render {

struct TextureEntry {
    GLuint id = 0;
    int width = 0;
    int height = 0;
    bool has_alpha = false;
};

/**
 * Cross-platform OpenGL ES 3.0 texture cache supporting .jpg, .png, and .bmp
 * via SDL_LoadFile + stb_image (case-insensitive filename resolution for Linux/Android).
 */
class TextureCache {
public:
    bool init(const GlApi& gl, const std::string& textures_dir);
    void shutdown();

    [[nodiscard]] GLuint get_or_load(const std::string& bare_filename);
    [[nodiscard]] GLuint white_texture() const { return white_tex_; }
    [[nodiscard]] size_t loaded_count() const { return cache_.size(); }
    [[nodiscard]] size_t missing_count() const { return missing_count_; }

private:
    void build_directory_index();
    [[nodiscard]] GLuint create_rgba_texture(int width, int height, const unsigned char* rgba);

    const GlApi* gl_ = nullptr;
    std::string textures_dir_;
    GLuint white_tex_ = 0;
    size_t missing_count_ = 0;
    std::unordered_map<std::string, std::string> dir_index_;
    std::unordered_map<std::string, TextureEntry> cache_;
};

}  // namespace hb::render
