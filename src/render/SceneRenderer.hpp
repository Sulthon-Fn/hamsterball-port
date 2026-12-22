#pragma once

#include "core/MeshLoader.hpp"
#include "core/MeshWorldLoader.hpp"
#include "math/MathTypes.hpp"
#include "render/GlApi.hpp"
#include "render/TextureCache.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace hb::render {

enum class RenderMode : uint8_t {
    TexturedLit = 0,
    TexturedWireframe = 1,
    WireframeOnly = 2,
    Normals = 3,
    UVs = 4,
};

struct RenderSettings {
    RenderMode mode = RenderMode::TexturedLit;
    bool backface_culling = true;
    bool show_triggers = false;
    bool mirror_mode = false;
};

struct CameraView {
    hb::math::Mat4 view_proj = hb::math::Mat4::identity();
    hb::math::Vec3 camera_pos{0.0f, 0.0f, 0.0f};
};

struct GpuMeshSubObject {
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ebo = 0;
    GLsizei index_count = 0;
    GLuint texture_id = 0;
    hb::core::Material material{};
};

/** GPU-uploaded dynamic .MESH asset (Sphere.MESH, Hamster-Waiting.MESH, Hamster-Trot1..3, etc.). */
struct GpuMeshModel {
    std::vector<GpuMeshSubObject> sub_objects;
    [[nodiscard]] bool valid() const { return !sub_objects.empty(); }
};

/** Dynamic .MESH draw instance queued for the current frame. */
struct MeshInstance {
    const GpuMeshModel* model = nullptr;
    hb::math::Mat4 model_matrix = hb::math::Mat4::identity();
    /** Multiplies material/texture alpha (e.g. 0.45 for translucent Sphere.MESH, or ball.alpha fade-in). */
    float alpha_multiplier = 1.0f;
    /** Enables translucent glass pass (depth write OFF, back-then-front faces, subtle Fresnel rim). */
    bool translucent_glass = false;
};

/**
 * OpenGL ES 3.0 renderer for .MESHWORLD levels and dynamic .MESH models
 * (Sphere.MESH translucent shell + Hamster-Waiting/Trot.MESH inside).
 */
class SceneRenderer {
public:
    bool init(const std::string& textures_dir, std::string& error_out);
    void shutdown();

    bool upload_world(const hb::core::MeshWorld& world, std::string& error_out);
    void clear_world();

    [[nodiscard]] bool upload_mesh_model(const hb::core::MeshModel& model,
                                         GpuMeshModel& out_gpu,
                                         std::string& error_out);
    void destroy_mesh_model(GpuMeshModel& gpu);

    void render(const CameraView& camera,
                int viewport_w,
                int viewport_h,
                const std::vector<MeshInstance>& instances,
                const RenderSettings& settings = {}) const;

    /** Saves current GL framebuffer (vertically flipped) to PNG (via libpng) or BMP. */
    [[nodiscard]] bool save_framebuffer_png(int viewport_w,
                                            int viewport_h,
                                            const std::string& out_path,
                                            std::string& error_out) const;

    [[nodiscard]] bool save_framebuffer_bmp(int viewport_w,
                                            int viewport_h,
                                            const std::string& out_path,
                                            std::string& error_out) const;

    [[nodiscard]] const TextureCache& textures() const { return textures_; }
    [[nodiscard]] size_t world_batch_count() const { return batches_.size(); }

private:
    enum class PassBucket : uint8_t {
        Opaque,
        Translucent,
        Decal,
        Trigger,
    };

    struct DrawBatch {
        GLuint tri_ebo = 0;
        GLuint line_ebo = 0;
        GLsizei tri_index_count = 0;
        GLsizei line_index_count = 0;
        GLuint texture_id = 0;
        hb::core::Material material{};
        PassBucket bucket = PassBucket::Opaque;
        bool is_alpha_test = false;
    };

    struct UniformLocations {
        GLint uViewProj = -1;
        GLint uModel = -1;
        GLint uCameraPos = -1;
        GLint uLightDir = -1;
        GLint uLightColor = -1;
        GLint uSceneAmbient = -1;
        GLint uMatAmbient = -1;
        GLint uMatDiffuse = -1;
        GLint uMatSpecular = -1;
        GLint uMatEmissive = -1;
        GLint uMatPower = -1;
        GLint uHasTexture = -1;
        GLint uAlphaTest = -1;
        GLint uAlphaMult = -1;
        GLint uGlassFresnel = -1;
        GLint uShaderMode = -1;
        GLint uWireColor = -1;
        GLint uTex = -1;
    };

    bool compile_program(std::string& error_out);
    void draw_world_batch(const DrawBatch& batch, int shader_mode) const;
    void draw_world_wireframe(const DrawBatch& batch, float r, float g, float b, float a) const;
    void draw_mesh_instance(const MeshInstance& inst, int shader_mode) const;

    GlApi gl_{};
    TextureCache textures_{};
    GLuint program_ = 0;
    UniformLocations uniforms_{};

    GLuint world_vao_ = 0;
    GLuint world_vbo_ = 0;
    std::vector<DrawBatch> batches_;

    hb::core::ColorRGB background_color_{0.53f, 0.72f, 0.94f};
    hb::core::ColorRGB ambient_color_{0.45f, 0.45f, 0.45f};
    hb::math::Vec3 light_dir_{0.45f, 0.78f, -0.43f};
    hb::core::ColorRGB light_color_{1.0f, 1.0f, 1.0f};
    bool initialized_ = false;
};

}  // namespace hb::render
