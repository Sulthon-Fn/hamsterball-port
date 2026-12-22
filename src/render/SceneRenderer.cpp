#include "render/SceneRenderer.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_surface.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#if defined(HAMSTERBALL_HAS_LIBPNG)
#include <png.h>
#endif

namespace hb::render {

namespace {

constexpr const char* kVertexShaderSrc = R"GLSL(#version 300 es
precision highp float;

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;

uniform mat4 uViewProj;
uniform mat4 uModel;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;

void main() {
    vec4 worldPos = uModel * vec4(aPos, 1.0);
    vWorldPos = worldPos.xyz;
    vNormal = normalize(mat3(uModel) * aNormal);
    vUV = aUV;
    gl_Position = uViewProj * worldPos;
}
)GLSL";

constexpr const char* kFragmentShaderSrc = R"GLSL(#version 300 es
precision highp float;

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;

uniform vec3 uCameraPos;
uniform vec3 uLightDir;
uniform vec3 uLightColor;
uniform vec3 uSceneAmbient;

uniform vec4 uMatAmbient;
uniform vec4 uMatDiffuse;
uniform vec4 uMatSpecular;
uniform vec4 uMatEmissive;
uniform float uMatPower;
uniform int uHasTexture;
uniform int uAlphaTest;
uniform float uAlphaMult;
uniform float uGlassFresnel;
uniform int uShaderMode;  // 0=TexturedLit, 1=Normals, 2=UVs, 3=SolidWire
uniform vec4 uWireColor;
uniform sampler2D uTex;

out vec4 FragColor;

void main() {
    if (uShaderMode == 3) {
        FragColor = uWireColor;
        return;
    }

    vec3 N = normalize(vNormal);
    if (uShaderMode == 1) {
        FragColor = vec4(N * 0.5 + 0.5, 1.0);
        return;
    }

    if (uShaderMode == 2) {
        vec2 uv = fract(vUV);
        vec2 grid = floor(vUV * 4.0);
        float chk = mod(grid.x + grid.y, 2.0);
        vec3 col = mix(vec3(uv.x, uv.y, 0.25), vec3(uv.x, uv.y, 0.75), chk * 0.45);
        FragColor = vec4(col, 1.0);
        return;
    }

    vec4 texColor = (uHasTexture != 0) ? texture(uTex, vUV) : vec4(1.0);
    float alpha = uMatDiffuse.a * texColor.a * uAlphaMult;
    if (uAlphaTest != 0 && alpha < 0.05) {
        discard;
    }

    vec3 L = normalize(uLightDir);
    float ndotl = max(dot(N, L), 0.0);

    vec3 baseAmb = max(uMatAmbient.rgb, vec3(0.30));
    vec3 baseDiff = (length(uMatDiffuse.rgb) < 0.01) ? vec3(1.0) : uMatDiffuse.rgb;

    vec3 ambientTerm = baseAmb * max(uSceneAmbient, vec3(0.28));
    vec3 diffuseTerm = baseDiff * uLightColor * ndotl;
    vec3 lit = clamp(uMatEmissive.rgb + ambientTerm + diffuseTerm, 0.0, 1.0);
    vec3 finalRgb = lit * texColor.rgb;

    if (uGlassFresnel > 0.0) {
        vec3 V = normalize(uCameraPos - vWorldPos);
        vec3 H = normalize(L + V);
        float fresnel = pow(1.0 - max(abs(dot(N, V)), 0.0), 2.4);
        float spec = pow(max(dot(N, H), 0.0), max(uMatPower, 28.0));
        finalRgb += vec3(0.85, 0.94, 1.0) * (fresnel * 0.42 + spec * 0.65) * uGlassFresnel;
        alpha = clamp(alpha + fresnel * 0.32 * uGlassFresnel + spec * 0.35 * uGlassFresnel, 0.0, 0.92);
    }

    FragColor = vec4(clamp(finalRgb, 0.0, 1.0), clamp(alpha, 0.0, 1.0));
}
)GLSL";

GLuint compile_shader(const GlApi& gl, GLenum type, const char* src, std::string& error_out) {
    const GLuint shader = gl.CreateShader(type);
    if (shader == 0) {
        error_out = "glCreateShader failed";
        return 0;
    }
    gl.ShaderSource(shader, 1, &src, nullptr);
    gl.CompileShader(shader);

    GLint compiled = GL_FALSE;
    gl.GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        GLint log_len = 0;
        gl.GetShaderiv(shader, GL_INFO_LOG_LENGTH, &log_len);
        std::string log(static_cast<size_t>(std::max(log_len, 1)), '\0');
        gl.GetShaderInfoLog(shader, log_len, nullptr, log.data());
        gl.DeleteShader(shader);
        error_out = std::string("Shader compile error: ") + log;
        return 0;
    }
    return shader;
}

}  // namespace

bool SceneRenderer::init(const std::string& textures_dir, std::string& error_out) {
    if (!gl_.load(error_out)) {
        return false;
    }

    const auto* version_str = reinterpret_cast<const char*>(gl_.GetString(GL_VERSION));
    const auto* renderer_str = reinterpret_cast<const char*>(gl_.GetString(GL_RENDERER));
    SDL_Log("[SceneRenderer] GL_VERSION  : %s", version_str ? version_str : "unknown");
    SDL_Log("[SceneRenderer] GL_RENDERER : %s", renderer_str ? renderer_str : "unknown");

    if (!compile_program(error_out)) {
        return false;
    }
    if (!textures_.init(gl_, textures_dir)) {
        error_out = "Failed to initialize TextureCache";
        return false;
    }

    initialized_ = true;
    return true;
}

void SceneRenderer::shutdown() {
    if (!initialized_) {
        return;
    }
    clear_world();
    textures_.shutdown();
    if (program_ != 0) {
        gl_.DeleteProgram(program_);
        program_ = 0;
    }
    initialized_ = false;
}

bool SceneRenderer::compile_program(std::string& error_out) {
    const GLuint vs = compile_shader(gl_, GL_VERTEX_SHADER, kVertexShaderSrc, error_out);
    if (vs == 0) {
        return false;
    }
    const GLuint fs = compile_shader(gl_, GL_FRAGMENT_SHADER, kFragmentShaderSrc, error_out);
    if (fs == 0) {
        gl_.DeleteShader(vs);
        return false;
    }

    program_ = gl_.CreateProgram();
    gl_.AttachShader(program_, vs);
    gl_.AttachShader(program_, fs);
    gl_.LinkProgram(program_);
    gl_.DeleteShader(vs);
    gl_.DeleteShader(fs);

    GLint linked = GL_FALSE;
    gl_.GetProgramiv(program_, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint log_len = 0;
        gl_.GetProgramiv(program_, GL_INFO_LOG_LENGTH, &log_len);
        std::string log(static_cast<size_t>(std::max(log_len, 1)), '\0');
        gl_.GetProgramInfoLog(program_, log_len, nullptr, log.data());
        gl_.DeleteProgram(program_);
        program_ = 0;
        error_out = std::string("Shader link error: ") + log;
        return false;
    }

    uniforms_.uViewProj = gl_.GetUniformLocation(program_, "uViewProj");
    uniforms_.uModel = gl_.GetUniformLocation(program_, "uModel");
    uniforms_.uCameraPos = gl_.GetUniformLocation(program_, "uCameraPos");
    uniforms_.uLightDir = gl_.GetUniformLocation(program_, "uLightDir");
    uniforms_.uLightColor = gl_.GetUniformLocation(program_, "uLightColor");
    uniforms_.uSceneAmbient = gl_.GetUniformLocation(program_, "uSceneAmbient");
    uniforms_.uMatAmbient = gl_.GetUniformLocation(program_, "uMatAmbient");
    uniforms_.uMatDiffuse = gl_.GetUniformLocation(program_, "uMatDiffuse");
    uniforms_.uMatSpecular = gl_.GetUniformLocation(program_, "uMatSpecular");
    uniforms_.uMatEmissive = gl_.GetUniformLocation(program_, "uMatEmissive");
    uniforms_.uMatPower = gl_.GetUniformLocation(program_, "uMatPower");
    uniforms_.uHasTexture = gl_.GetUniformLocation(program_, "uHasTexture");
    uniforms_.uAlphaTest = gl_.GetUniformLocation(program_, "uAlphaTest");
    uniforms_.uAlphaMult = gl_.GetUniformLocation(program_, "uAlphaMult");
    uniforms_.uGlassFresnel = gl_.GetUniformLocation(program_, "uGlassFresnel");
    uniforms_.uShaderMode = gl_.GetUniformLocation(program_, "uShaderMode");
    uniforms_.uWireColor = gl_.GetUniformLocation(program_, "uWireColor");
    uniforms_.uTex = gl_.GetUniformLocation(program_, "uTex");
    return true;
}

void SceneRenderer::clear_world() {
    if (!initialized_) {
        return;
    }
    for (DrawBatch& b : batches_) {
        if (b.tri_ebo != 0) {
            gl_.DeleteBuffers(1, &b.tri_ebo);
        }
        if (b.line_ebo != 0) {
            gl_.DeleteBuffers(1, &b.line_ebo);
        }
    }
    batches_.clear();
    if (world_vbo_ != 0) {
        gl_.DeleteBuffers(1, &world_vbo_);
        world_vbo_ = 0;
    }
    if (world_vao_ != 0) {
        gl_.DeleteVertexArrays(1, &world_vao_);
        world_vao_ = 0;
    }
}

bool SceneRenderer::upload_world(const hb::core::MeshWorld& world, std::string& error_out) {
    if (!initialized_) {
        error_out = "SceneRenderer not initialized";
        return false;
    }
    clear_world();

    background_color_ = world.background_color;
    ambient_color_ = world.ambient_color;
    if (!world.lights.empty()) {
        const auto& l = world.lights.front();
        const hb::math::Vec3 pos(l.position);
        const hb::math::Vec3 lookat(l.lookat);
        light_dir_ = (pos - lookat).normalized({0.45f, 0.78f, -0.43f});
        light_color_ = l.color;
    }

    if (world.vertices.empty()) {
        error_out = "MeshWorld has 0 vertices";
        return false;
    }

    gl_.GenVertexArrays(1, &world_vao_);
    gl_.BindVertexArray(world_vao_);

    gl_.GenBuffers(1, &world_vbo_);
    gl_.BindBuffer(GL_ARRAY_BUFFER, world_vbo_);
    gl_.BufferData(GL_ARRAY_BUFFER,
                   static_cast<GLsizeiptr>(world.vertices.size() * sizeof(hb::core::MeshVertex)),
                   world.vertices.data(),
                   GL_STATIC_DRAW);

    constexpr GLsizei stride = static_cast<GLsizei>(sizeof(hb::core::MeshVertex));
    gl_.EnableVertexAttribArray(0);
    gl_.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride,
                            reinterpret_cast<const void*>(offsetof(hb::core::MeshVertex, x)));
    gl_.EnableVertexAttribArray(1);
    gl_.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                            reinterpret_cast<const void*>(offsetof(hb::core::MeshVertex, nx)));
    gl_.EnableVertexAttribArray(2);
    gl_.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
                            reinterpret_cast<const void*>(offsetof(hb::core::MeshVertex, u)));

    batches_.reserve(world.geoms.size());
    for (const auto& geom : world.geoms) {
        if (geom.indices.empty()) {
            continue;
        }
        DrawBatch batch;
        batch.material = geom.material;
        batch.is_alpha_test = geom.flags.is_alpha_test;
        if (geom.flags.no_render) {
            batch.bucket = PassBucket::Trigger;
        } else if (geom.flags.is_decal) {
            batch.bucket = PassBucket::Decal;
        } else if (geom.flags.is_translucent || geom.flags.is_alpha_test ||
                   geom.material.diffuse.a < 0.99f) {
            batch.bucket = PassBucket::Translucent;
        } else {
            batch.bucket = PassBucket::Opaque;
        }

        batch.texture_id = (geom.material.has_texture && !geom.material.texture_filename.empty())
                               ? textures_.get_or_load(geom.material.texture_filename)
                               : textures_.white_texture();

        gl_.GenBuffers(1, &batch.tri_ebo);
        gl_.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, batch.tri_ebo);
        gl_.BufferData(GL_ELEMENT_ARRAY_BUFFER,
                       static_cast<GLsizeiptr>(geom.indices.size() * sizeof(uint32_t)),
                       geom.indices.data(),
                       GL_STATIC_DRAW);
        batch.tri_index_count = static_cast<GLsizei>(geom.indices.size());

        std::vector<uint32_t> line_indices;
        line_indices.reserve(geom.indices.size() * 2);
        for (size_t i = 0; i + 2 < geom.indices.size(); i += 3) {
            const uint32_t i0 = geom.indices[i];
            const uint32_t i1 = geom.indices[i + 1];
            const uint32_t i2 = geom.indices[i + 2];
            line_indices.push_back(i0);
            line_indices.push_back(i1);
            line_indices.push_back(i1);
            line_indices.push_back(i2);
            line_indices.push_back(i2);
            line_indices.push_back(i0);
        }
        gl_.GenBuffers(1, &batch.line_ebo);
        gl_.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, batch.line_ebo);
        gl_.BufferData(GL_ELEMENT_ARRAY_BUFFER,
                       static_cast<GLsizeiptr>(line_indices.size() * sizeof(uint32_t)),
                       line_indices.data(),
                       GL_STATIC_DRAW);
        batch.line_index_count = static_cast<GLsizei>(line_indices.size());

        batches_.push_back(std::move(batch));
    }

    gl_.BindVertexArray(0);
    gl_.BindBuffer(GL_ARRAY_BUFFER, 0);
    gl_.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    return true;
}

bool SceneRenderer::upload_mesh_model(const hb::core::MeshModel& model,
                                      GpuMeshModel& out_gpu,
                                      std::string& error_out) {
    if (!initialized_) {
        error_out = "SceneRenderer not initialized";
        return false;
    }
    destroy_mesh_model(out_gpu);

    constexpr GLsizei stride = static_cast<GLsizei>(sizeof(hb::core::MeshVertex));
    for (const auto& obj : model.objects) {
        if (obj.vertices.empty() || obj.indices.empty()) {
            continue;
        }
        GpuMeshSubObject sub;
        sub.material = obj.material;
        sub.texture_id = (obj.material.has_texture && !obj.material.texture_filename.empty())
                             ? textures_.get_or_load(obj.material.texture_filename)
                             : textures_.white_texture();

        gl_.GenVertexArrays(1, &sub.vao);
        gl_.BindVertexArray(sub.vao);

        gl_.GenBuffers(1, &sub.vbo);
        gl_.BindBuffer(GL_ARRAY_BUFFER, sub.vbo);
        gl_.BufferData(GL_ARRAY_BUFFER,
                       static_cast<GLsizeiptr>(obj.vertices.size() * sizeof(hb::core::MeshVertex)),
                       obj.vertices.data(),
                       GL_STATIC_DRAW);

        gl_.GenBuffers(1, &sub.ebo);
        gl_.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, sub.ebo);
        gl_.BufferData(GL_ELEMENT_ARRAY_BUFFER,
                       static_cast<GLsizeiptr>(obj.indices.size() * sizeof(uint32_t)),
                       obj.indices.data(),
                       GL_STATIC_DRAW);
        sub.index_count = static_cast<GLsizei>(obj.indices.size());

        gl_.EnableVertexAttribArray(0);
        gl_.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride,
                                reinterpret_cast<const void*>(offsetof(hb::core::MeshVertex, x)));
        gl_.EnableVertexAttribArray(1);
        gl_.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                                reinterpret_cast<const void*>(offsetof(hb::core::MeshVertex, nx)));
        gl_.EnableVertexAttribArray(2);
        gl_.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
                                reinterpret_cast<const void*>(offsetof(hb::core::MeshVertex, u)));

        gl_.BindVertexArray(0);
        out_gpu.sub_objects.push_back(sub);
    }

    gl_.BindBuffer(GL_ARRAY_BUFFER, 0);
    gl_.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    return !out_gpu.sub_objects.empty();
}

void SceneRenderer::destroy_mesh_model(GpuMeshModel& gpu) {
    if (!initialized_) {
        gpu.sub_objects.clear();
        return;
    }
    for (auto& sub : gpu.sub_objects) {
        if (sub.ebo != 0) {
            gl_.DeleteBuffers(1, &sub.ebo);
        }
        if (sub.vbo != 0) {
            gl_.DeleteBuffers(1, &sub.vbo);
        }
        if (sub.vao != 0) {
            gl_.DeleteVertexArrays(1, &sub.vao);
        }
    }
    gpu.sub_objects.clear();
}

void SceneRenderer::draw_world_batch(const DrawBatch& batch, int shader_mode) const {
    const auto& m = batch.material;
    gl_.Uniform4f(uniforms_.uMatAmbient, m.ambient.r, m.ambient.g, m.ambient.b, m.ambient.a);
    gl_.Uniform4f(uniforms_.uMatDiffuse, m.diffuse.r, m.diffuse.g, m.diffuse.b, m.diffuse.a);
    gl_.Uniform4f(uniforms_.uMatSpecular, m.specular.r, m.specular.g, m.specular.b, m.specular.a);
    gl_.Uniform4f(uniforms_.uMatEmissive, m.emissive.r, m.emissive.g, m.emissive.b, m.emissive.a);
    gl_.Uniform1f(uniforms_.uMatPower, m.power);
    gl_.Uniform1i(uniforms_.uHasTexture, m.has_texture ? 1 : 0);
    gl_.Uniform1i(uniforms_.uAlphaTest, batch.is_alpha_test ? 1 : 0);
    gl_.Uniform1f(uniforms_.uAlphaMult, 1.0f);
    gl_.Uniform1f(uniforms_.uGlassFresnel, 0.0f);
    gl_.Uniform1i(uniforms_.uShaderMode, shader_mode);

    gl_.ActiveTexture(GL_TEXTURE0);
    gl_.BindTexture(GL_TEXTURE_2D, batch.texture_id);

    gl_.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, batch.tri_ebo);
    gl_.DrawElements(GL_TRIANGLES, batch.tri_index_count, GL_UNSIGNED_INT, nullptr);
}

void SceneRenderer::draw_world_wireframe(const DrawBatch& batch,
                                         float r, float g, float b, float a) const {
    gl_.Uniform1i(uniforms_.uShaderMode, 3);
    gl_.Uniform4f(uniforms_.uWireColor, r, g, b, a);
    gl_.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, batch.line_ebo);
    gl_.DrawElements(GL_LINES, batch.line_index_count, GL_UNSIGNED_INT, nullptr);
}

void SceneRenderer::draw_mesh_instance(const MeshInstance& inst, int shader_mode) const {
    if (inst.model == nullptr || !inst.model->valid()) {
        return;
    }

    gl_.UniformMatrix4fv(uniforms_.uModel, 1, GL_FALSE, inst.model_matrix.m.data());
    gl_.Uniform1f(uniforms_.uAlphaMult, inst.alpha_multiplier);
    gl_.Uniform1f(uniforms_.uGlassFresnel, inst.translucent_glass ? 1.0f : 0.0f);
    gl_.Uniform1i(uniforms_.uAlphaTest, 0);
    gl_.Uniform1i(uniforms_.uShaderMode, shader_mode);

    for (const auto& sub : inst.model->sub_objects) {
        const auto& m = sub.material;
        gl_.Uniform4f(uniforms_.uMatAmbient, m.ambient.r, m.ambient.g, m.ambient.b, m.ambient.a);
        gl_.Uniform4f(uniforms_.uMatDiffuse, m.diffuse.r, m.diffuse.g, m.diffuse.b, m.diffuse.a);
        gl_.Uniform4f(uniforms_.uMatSpecular, m.specular.r, m.specular.g, m.specular.b, m.specular.a);
        gl_.Uniform4f(uniforms_.uMatEmissive, m.emissive.r, m.emissive.g, m.emissive.b, m.emissive.a);
        gl_.Uniform1f(uniforms_.uMatPower, m.power);
        gl_.Uniform1i(uniforms_.uHasTexture, m.has_texture ? 1 : 0);

        gl_.ActiveTexture(GL_TEXTURE0);
        gl_.BindTexture(GL_TEXTURE_2D, sub.texture_id);

        gl_.BindVertexArray(sub.vao);
        gl_.DrawElements(GL_TRIANGLES, sub.index_count, GL_UNSIGNED_INT, nullptr);
    }
}

void SceneRenderer::render(const CameraView& camera,
                           int viewport_w,
                           int viewport_h,
                           const std::vector<MeshInstance>& instances,
                           const RenderSettings& settings) const {
    if (!initialized_ || viewport_w <= 0 || viewport_h <= 0) {
        return;
    }

    gl_.Viewport(0, 0, viewport_w, viewport_h);
    gl_.ClearColor(background_color_.r, background_color_.g, background_color_.b, 1.0f);
    gl_.DepthMask(GL_TRUE);
    gl_.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    gl_.Enable(GL_DEPTH_TEST);
    gl_.DepthFunc(GL_LEQUAL);

    const GLenum front_face = settings.mirror_mode ? GL_CCW : GL_CW;
    if (settings.backface_culling) {
        gl_.Enable(GL_CULL_FACE);
        gl_.FrontFace(front_face);
        gl_.CullFace(GL_BACK);
    } else {
        gl_.Disable(GL_CULL_FACE);
    }

    const hb::math::Mat4 identity = hb::math::Mat4::identity();
    gl_.UseProgram(program_);
    gl_.UniformMatrix4fv(uniforms_.uViewProj, 1, GL_FALSE, camera.view_proj.m.data());
    gl_.UniformMatrix4fv(uniforms_.uModel, 1, GL_FALSE, identity.m.data());
    gl_.Uniform3f(uniforms_.uCameraPos, camera.camera_pos.x, camera.camera_pos.y, camera.camera_pos.z);
    gl_.Uniform3f(uniforms_.uLightDir, light_dir_.x, light_dir_.y, light_dir_.z);
    gl_.Uniform3f(uniforms_.uLightColor, light_color_.r, light_color_.g, light_color_.b);
    gl_.Uniform3f(uniforms_.uSceneAmbient, ambient_color_.r, ambient_color_.g, ambient_color_.b);
    gl_.Uniform1i(uniforms_.uTex, 0);

    const bool draw_filled = (settings.mode != RenderMode::WireframeOnly);
    const int fill_shader_mode = (settings.mode == RenderMode::Normals) ? 1
                                 : (settings.mode == RenderMode::UVs)   ? 2
                                                                        : 0;

    if (draw_filled && world_vao_ != 0) {
        gl_.BindVertexArray(world_vao_);

        // Pass 1: Opaque .MESHWORLD geometry
        gl_.Disable(GL_BLEND);
        gl_.DepthMask(GL_TRUE);
        gl_.Disable(GL_POLYGON_OFFSET_FILL);
        for (const DrawBatch& b : batches_) {
            if (b.bucket == PassBucket::Opaque) {
                draw_world_batch(b, fill_shader_mode);
            }
        }

        // Pass 2: Decals (T: prefix — depth bias prevents z-fighting on floor)
        gl_.Enable(GL_BLEND);
        gl_.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl_.DepthMask(GL_FALSE);
        gl_.Enable(GL_POLYGON_OFFSET_FILL);
        gl_.PolygonOffset(-2.0f, -2.0f);
        for (const DrawBatch& b : batches_) {
            if (b.bucket == PassBucket::Decal) {
                draw_world_batch(b, fill_shader_mode);
            }
        }
        gl_.Disable(GL_POLYGON_OFFSET_FILL);
        gl_.DepthMask(GL_TRUE);
    }

    // Pass 3: Opaque .MESH actors (e.g. Hamster-Waiting.MESH inside the ball)
    if (draw_filled) {
        gl_.Disable(GL_BLEND);
        gl_.DepthMask(GL_TRUE);
        if (settings.backface_culling) {
            gl_.Enable(GL_CULL_FACE);
            gl_.FrontFace(front_face);
            gl_.CullFace(GL_BACK);
        }
        for (const auto& inst : instances) {
            if (!inst.translucent_glass && inst.alpha_multiplier >= 0.99f) {
                draw_mesh_instance(inst, fill_shader_mode);
            }
        }
    }

    // Pass 4: Translucent .MESHWORLD geoms (O:, N:GLASS)
    if (draw_filled && world_vao_ != 0) {
        gl_.BindVertexArray(world_vao_);
        gl_.UniformMatrix4fv(uniforms_.uModel, 1, GL_FALSE, identity.m.data());
        gl_.Enable(GL_BLEND);
        gl_.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl_.DepthMask(GL_FALSE);
        for (const DrawBatch& b : batches_) {
            if (b.bucket == PassBucket::Translucent) {
                draw_world_batch(b, fill_shader_mode);
            }
        }
    }

    // Pass 5: Translucent .MESH actors (Sphere.MESH glass shell — back faces then front faces)
    if (draw_filled) {
        gl_.Enable(GL_BLEND);
        gl_.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl_.DepthMask(GL_FALSE);
        for (const auto& inst : instances) {
            if (inst.translucent_glass || inst.alpha_multiplier < 0.99f) {
                if (settings.backface_culling) {
                    gl_.Enable(GL_CULL_FACE);
                    gl_.FrontFace(front_face);
                    gl_.CullFace(GL_FRONT);  // Inner back half of transparent sphere
                    draw_mesh_instance(inst, fill_shader_mode);
                    gl_.CullFace(GL_BACK);   // Outer front half of transparent sphere
                    draw_mesh_instance(inst, fill_shader_mode);
                } else {
                    draw_mesh_instance(inst, fill_shader_mode);
                }
            }
        }
        gl_.DepthMask(GL_TRUE);
    }

    // Optional wireframe / trigger overlays
    if (world_vao_ != 0 &&
        (settings.mode == RenderMode::WireframeOnly ||
         settings.mode == RenderMode::TexturedWireframe ||
         settings.show_triggers)) {
        gl_.BindVertexArray(world_vao_);
        gl_.UniformMatrix4fv(uniforms_.uModel, 1, GL_FALSE, identity.m.data());
        gl_.Enable(GL_BLEND);
        gl_.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl_.LineWidth(1.0f);

        if (settings.mode == RenderMode::WireframeOnly ||
            settings.mode == RenderMode::TexturedWireframe) {
            gl_.DepthMask(settings.mode == RenderMode::WireframeOnly ? GL_TRUE : GL_FALSE);
            for (const DrawBatch& b : batches_) {
                if (b.bucket == PassBucket::Opaque) {
                    draw_world_wireframe(b, 0.08f, 0.12f, 0.16f, 0.75f);
                } else if (b.bucket == PassBucket::Decal) {
                    draw_world_wireframe(b, 1.00f, 0.85f, 0.10f, 0.85f);
                }
            }
        }

        if (settings.show_triggers) {
            gl_.Disable(GL_CULL_FACE);
            gl_.DepthMask(GL_FALSE);
            for (const DrawBatch& b : batches_) {
                if (b.bucket == PassBucket::Trigger) {
                    draw_world_wireframe(b, 1.0f, 0.25f, 0.10f, 0.75f);
                }
            }
        }
        gl_.DepthMask(GL_TRUE);
    }

    gl_.BindVertexArray(0);
    gl_.UseProgram(0);
}

bool SceneRenderer::save_framebuffer_bmp(int viewport_w,
                                         int viewport_h,
                                         const std::string& out_path,
                                         std::string& error_out) const {
    if (!initialized_ || viewport_w <= 0 || viewport_h <= 0) {
        error_out = "Invalid renderer state or viewport for screenshot";
        return false;
    }

    const size_t stride = static_cast<size_t>(viewport_w) * 4U;
    std::vector<uint8_t> raw(stride * static_cast<size_t>(viewport_h));
    gl_.PixelStorei(GL_PACK_ALIGNMENT, 1);
    gl_.ReadPixels(0, 0, viewport_w, viewport_h, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());

    std::vector<uint8_t> flipped(raw.size());
    for (int y = 0; y < viewport_h; ++y) {
        const size_t src_row = static_cast<size_t>(viewport_h - 1 - y) * stride;
        const size_t dst_row = static_cast<size_t>(y) * stride;
        std::memcpy(flipped.data() + dst_row, raw.data() + src_row, stride);
    }

    SDL_Surface* surface = SDL_CreateSurfaceFrom(
        viewport_w, viewport_h, SDL_PIXELFORMAT_RGBA32,
        flipped.data(), static_cast<int>(stride));
    if (surface == nullptr) {
        error_out = std::string("SDL_CreateSurfaceFrom failed: ") + SDL_GetError();
        return false;
    }

    const bool saved = SDL_SaveBMP(surface, out_path.c_str());
    SDL_DestroySurface(surface);
    if (!saved) {
        error_out = std::string("SDL_SaveBMP failed: ") + SDL_GetError();
        return false;
    }
    return true;
}

bool SceneRenderer::save_framebuffer_png(int viewport_w,
                                         int viewport_h,
                                         const std::string& out_path,
                                         std::string& error_out) const {
#if defined(HAMSTERBALL_HAS_LIBPNG)
    if (!initialized_ || viewport_w <= 0 || viewport_h <= 0) {
        error_out = "Invalid renderer state or viewport for PNG export";
        return false;
    }

    const size_t stride = static_cast<size_t>(viewport_w) * 4U;
    std::vector<uint8_t> raw(stride * static_cast<size_t>(viewport_h));
    gl_.PixelStorei(GL_PACK_ALIGNMENT, 1);
    gl_.ReadPixels(0, 0, viewport_w, viewport_h, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());

    FILE* fp = std::fopen(out_path.c_str(), "wb");
    if (fp == nullptr) {
        error_out = "Failed to open output PNG: " + out_path;
        return false;
    }

    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (png == nullptr) {
        std::fclose(fp);
        error_out = "png_create_write_struct failed";
        return false;
    }
    png_infop info = png_create_info_struct(png);
    if (info == nullptr) {
        png_destroy_write_struct(&png, nullptr);
        std::fclose(fp);
        error_out = "png_create_info_struct failed";
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        std::fclose(fp);
        error_out = "libpng write error";
        return false;
    }

    png_init_io(png, fp);
    png_set_IHDR(png, info,
                 static_cast<png_uint_32>(viewport_w),
                 static_cast<png_uint_32>(viewport_h),
                 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);

    std::vector<png_bytep> rows(static_cast<size_t>(viewport_h));
    for (int y = 0; y < viewport_h; ++y) {
        rows[static_cast<size_t>(y)] =
            raw.data() + static_cast<size_t>(viewport_h - 1 - y) * stride;
    }
    png_write_image(png, rows.data());
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    std::fclose(fp);
    return true;
#else
    return save_framebuffer_bmp(viewport_w, viewport_h, out_path, error_out);
#endif
}

}  // namespace hb::render
