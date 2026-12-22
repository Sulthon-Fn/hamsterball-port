#include "render/TextureCache.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cctype>
#include <filesystem>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "third_party/stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace hb::render {

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string extract_basename(const std::string& path) {
    const size_t pos = path.find_last_of("/\\");
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

}  // namespace

bool TextureCache::init(const GlApi& gl, const std::string& textures_dir) {
    gl_ = &gl;
    textures_dir_ = textures_dir;
    missing_count_ = 0;

    // Match Direct3D 8 top-left UV origin (row 0 = top, SPEC_M1.md §2.3).
    stbi_set_flip_vertically_on_load(0);

    build_directory_index();

    const unsigned char white_pixel[4] = {255, 255, 255, 255};
    white_tex_ = create_rgba_texture(1, 1, white_pixel);
    return white_tex_ != 0;
}

void TextureCache::shutdown() {
    if (gl_ != nullptr) {
        for (const auto& [key, entry] : cache_) {
            if (entry.id != 0 && entry.id != white_tex_) {
                gl_->DeleteTextures(1, &entry.id);
            }
        }
        if (white_tex_ != 0) {
            gl_->DeleteTextures(1, &white_tex_);
            white_tex_ = 0;
        }
    }
    cache_.clear();
    dir_index_.clear();
    gl_ = nullptr;
}

void TextureCache::build_directory_index() {
    dir_index_.clear();
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root(textures_dir_);
    if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) {
        return;
    }
    for (const auto& entry : fs::directory_iterator(root, ec)) {
        if (entry.is_regular_file(ec)) {
            const std::string fname = entry.path().filename().string();
            dir_index_[to_lower(fname)] = entry.path().string();
        }
    }
}

GLuint TextureCache::create_rgba_texture(int width, int height, const unsigned char* rgba) {
    if (gl_ == nullptr || width <= 0 || height <= 0 || rgba == nullptr) {
        return 0;
    }

    GLuint tex_id = 0;
    gl_->GenTextures(1, &tex_id);
    if (tex_id == 0) {
        return 0;
    }

    gl_->BindTexture(GL_TEXTURE_2D, tex_id);
    gl_->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl_->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                    GL_RGBA, GL_UNSIGNED_BYTE, rgba);

    gl_->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    gl_->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    gl_->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    if (width > 1 || height > 1) {
        gl_->GenerateMipmap(GL_TEXTURE_2D);
        gl_->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    } else {
        gl_->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    }

    gl_->BindTexture(GL_TEXTURE_2D, 0);
    return tex_id;
}

GLuint TextureCache::get_or_load(const std::string& bare_filename) {
    if (gl_ == nullptr || bare_filename.empty()) {
        return white_tex_;
    }

    const std::string base = extract_basename(bare_filename);
    const std::string key = to_lower(base);

    if (const auto it = cache_.find(key); it != cache_.end()) {
        return it->second.id;
    }

    std::string resolved_path;
    if (const auto idx_it = dir_index_.find(key); idx_it != dir_index_.end()) {
        resolved_path = idx_it->second;
    } else if (!textures_dir_.empty()) {
        resolved_path = textures_dir_ + "/" + base;
    } else {
        resolved_path = base;
    }

    size_t file_size = 0;
    void* raw = SDL_LoadFile(resolved_path.c_str(), &file_size);
    if (raw == nullptr || file_size == 0) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "[TextureCache] Failed to load '%s' (resolved '%s'): %s",
                    bare_filename.c_str(), resolved_path.c_str(), SDL_GetError());
        if (raw != nullptr) {
            SDL_free(raw);
        }
        ++missing_count_;
        cache_[key] = TextureEntry{white_tex_, 1, 1, false};
        return white_tex_;
    }

    // stb_image natively supports JPEG (.jpg), PNG (.png), and BMP (.bmp).
    int w = 0;
    int h = 0;
    int channels = 0;
    unsigned char* pixels = stbi_load_from_memory(
        static_cast<const stbi_uc*>(raw), static_cast<int>(file_size), &w, &h, &channels, 4);
    SDL_free(raw);

    if (pixels == nullptr) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "[TextureCache] stb_image decode failed for '%s': %s",
                    resolved_path.c_str(), stbi_failure_reason());
        ++missing_count_;
        cache_[key] = TextureEntry{white_tex_, 1, 1, false};
        return white_tex_;
    }

    const GLuint tex_id = create_rgba_texture(w, h, pixels);
    stbi_image_free(pixels);

    if (tex_id == 0) {
        ++missing_count_;
        cache_[key] = TextureEntry{white_tex_, 1, 1, false};
        return white_tex_;
    }

    cache_[key] = TextureEntry{tex_id, w, h, channels == 4};
    return tex_id;
}

}  // namespace hb::render
