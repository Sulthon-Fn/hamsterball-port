#include "render/GlApi.hpp"

#include <SDL3/SDL_video.h>

namespace hb::render {

namespace {

template <typename FnPtr>
bool load_proc(FnPtr& out, const char* name, std::string& error_out) {
    SDL_FunctionPointer proc = SDL_GL_GetProcAddress(name);
    if (proc == nullptr) {
        error_out = std::string("Missing OpenGL ES 3.0 function: ") + name;
        return false;
    }
    out = reinterpret_cast<FnPtr>(proc);
    return true;
}

}  // namespace

bool GlApi::load(std::string& error_out) {
    return load_proc(Viewport, "glViewport", error_out) &&
           load_proc(ClearColor, "glClearColor", error_out) &&
           load_proc(Clear, "glClear", error_out) &&
           load_proc(Enable, "glEnable", error_out) &&
           load_proc(Disable, "glDisable", error_out) &&
           load_proc(FrontFace, "glFrontFace", error_out) &&
           load_proc(CullFace, "glCullFace", error_out) &&
           load_proc(DepthFunc, "glDepthFunc", error_out) &&
           load_proc(DepthMask, "glDepthMask", error_out) &&
           load_proc(BlendFunc, "glBlendFunc", error_out) &&
           load_proc(PolygonOffset, "glPolygonOffset", error_out) &&
           load_proc(LineWidth, "glLineWidth", error_out) &&
           load_proc(PixelStorei, "glPixelStorei", error_out) &&
           load_proc(ReadPixels, "glReadPixels", error_out) &&
           load_proc(GetError, "glGetError", error_out) &&
           load_proc(GetString, "glGetString", error_out) &&
           load_proc(CreateShader, "glCreateShader", error_out) &&
           load_proc(ShaderSource, "glShaderSource", error_out) &&
           load_proc(CompileShader, "glCompileShader", error_out) &&
           load_proc(GetShaderiv, "glGetShaderiv", error_out) &&
           load_proc(GetShaderInfoLog, "glGetShaderInfoLog", error_out) &&
           load_proc(DeleteShader, "glDeleteShader", error_out) &&
           load_proc(CreateProgram, "glCreateProgram", error_out) &&
           load_proc(AttachShader, "glAttachShader", error_out) &&
           load_proc(LinkProgram, "glLinkProgram", error_out) &&
           load_proc(GetProgramiv, "glGetProgramiv", error_out) &&
           load_proc(GetProgramInfoLog, "glGetProgramInfoLog", error_out) &&
           load_proc(DeleteProgram, "glDeleteProgram", error_out) &&
           load_proc(UseProgram, "glUseProgram", error_out) &&
           load_proc(GetUniformLocation, "glGetUniformLocation", error_out) &&
           load_proc(Uniform1i, "glUniform1i", error_out) &&
           load_proc(Uniform1f, "glUniform1f", error_out) &&
           load_proc(Uniform3f, "glUniform3f", error_out) &&
           load_proc(Uniform4f, "glUniform4f", error_out) &&
           load_proc(UniformMatrix4fv, "glUniformMatrix4fv", error_out) &&
           load_proc(GenVertexArrays, "glGenVertexArrays", error_out) &&
           load_proc(DeleteVertexArrays, "glDeleteVertexArrays", error_out) &&
           load_proc(BindVertexArray, "glBindVertexArray", error_out) &&
           load_proc(GenBuffers, "glGenBuffers", error_out) &&
           load_proc(DeleteBuffers, "glDeleteBuffers", error_out) &&
           load_proc(BindBuffer, "glBindBuffer", error_out) &&
           load_proc(BufferData, "glBufferData", error_out) &&
           load_proc(EnableVertexAttribArray, "glEnableVertexAttribArray", error_out) &&
           load_proc(VertexAttribPointer, "glVertexAttribPointer", error_out) &&
           load_proc(DrawElements, "glDrawElements", error_out) &&
           load_proc(GenTextures, "glGenTextures", error_out) &&
           load_proc(DeleteTextures, "glDeleteTextures", error_out) &&
           load_proc(ActiveTexture, "glActiveTexture", error_out) &&
           load_proc(BindTexture, "glBindTexture", error_out) &&
           load_proc(TexImage2D, "glTexImage2D", error_out) &&
           load_proc(TexParameteri, "glTexParameteri", error_out) &&
           load_proc(GenerateMipmap, "glGenerateMipmap", error_out);
}

}  // namespace hb::render
