#pragma once

#ifndef SDL_USE_BUILTIN_OPENGL_DEFINITIONS
#define SDL_USE_BUILTIN_OPENGL_DEFINITIONS 1
#endif
#include <SDL3/SDL_opengles2.h>

#include <string>

namespace hb::render {

using PfnGenVertexArrays = void(GL_APIENTRY*)(GLsizei n, GLuint* arrays);
using PfnDeleteVertexArrays = void(GL_APIENTRY*)(GLsizei n, const GLuint* arrays);
using PfnBindVertexArray = void(GL_APIENTRY*)(GLuint array);

/**
 * GPU-agnostic OpenGL ES 3.0 function table loaded via SDL_GL_GetProcAddress.
 * Identical across Desktop EGL/Mesa and Android ARM64 NDK.
 */
struct GlApi {
    // State & framebuffer
    decltype(&glViewport) Viewport = nullptr;
    decltype(&glClearColor) ClearColor = nullptr;
    decltype(&glClear) Clear = nullptr;
    decltype(&glEnable) Enable = nullptr;
    decltype(&glDisable) Disable = nullptr;
    decltype(&glFrontFace) FrontFace = nullptr;
    decltype(&glCullFace) CullFace = nullptr;
    decltype(&glDepthFunc) DepthFunc = nullptr;
    decltype(&glDepthMask) DepthMask = nullptr;
    decltype(&glBlendFunc) BlendFunc = nullptr;
    decltype(&glPolygonOffset) PolygonOffset = nullptr;
    decltype(&glLineWidth) LineWidth = nullptr;
    decltype(&glPixelStorei) PixelStorei = nullptr;
    decltype(&glReadPixels) ReadPixels = nullptr;
    decltype(&glGetError) GetError = nullptr;
    decltype(&glGetString) GetString = nullptr;

    // Shaders & programs
    decltype(&glCreateShader) CreateShader = nullptr;
    decltype(&glShaderSource) ShaderSource = nullptr;
    decltype(&glCompileShader) CompileShader = nullptr;
    decltype(&glGetShaderiv) GetShaderiv = nullptr;
    decltype(&glGetShaderInfoLog) GetShaderInfoLog = nullptr;
    decltype(&glDeleteShader) DeleteShader = nullptr;
    decltype(&glCreateProgram) CreateProgram = nullptr;
    decltype(&glAttachShader) AttachShader = nullptr;
    decltype(&glLinkProgram) LinkProgram = nullptr;
    decltype(&glGetProgramiv) GetProgramiv = nullptr;
    decltype(&glGetProgramInfoLog) GetProgramInfoLog = nullptr;
    decltype(&glDeleteProgram) DeleteProgram = nullptr;
    decltype(&glUseProgram) UseProgram = nullptr;
    decltype(&glGetUniformLocation) GetUniformLocation = nullptr;
    decltype(&glUniform1i) Uniform1i = nullptr;
    decltype(&glUniform1f) Uniform1f = nullptr;
    decltype(&glUniform3f) Uniform3f = nullptr;
    decltype(&glUniform4f) Uniform4f = nullptr;
    decltype(&glUniformMatrix4fv) UniformMatrix4fv = nullptr;

    // Buffers & VAOs (GLES 3.0 core)
    PfnGenVertexArrays GenVertexArrays = nullptr;
    PfnDeleteVertexArrays DeleteVertexArrays = nullptr;
    PfnBindVertexArray BindVertexArray = nullptr;
    decltype(&glGenBuffers) GenBuffers = nullptr;
    decltype(&glDeleteBuffers) DeleteBuffers = nullptr;
    decltype(&glBindBuffer) BindBuffer = nullptr;
    decltype(&glBufferData) BufferData = nullptr;
    decltype(&glEnableVertexAttribArray) EnableVertexAttribArray = nullptr;
    decltype(&glVertexAttribPointer) VertexAttribPointer = nullptr;
    decltype(&glDrawElements) DrawElements = nullptr;

    // Textures
    decltype(&glGenTextures) GenTextures = nullptr;
    decltype(&glDeleteTextures) DeleteTextures = nullptr;
    decltype(&glActiveTexture) ActiveTexture = nullptr;
    decltype(&glBindTexture) BindTexture = nullptr;
    decltype(&glTexImage2D) TexImage2D = nullptr;
    decltype(&glTexParameteri) TexParameteri = nullptr;
    decltype(&glGenerateMipmap) GenerateMipmap = nullptr;

    [[nodiscard]] bool load(std::string& error_out);
};

}  // namespace hb::render
