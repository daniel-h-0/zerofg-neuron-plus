// Host-only compute probe for verify_controller.py. The input is a table
// of 32 floats per case. Return the four history channels and shown luma.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    std::ifstream shader(argv[1]), data(argv[2], std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(shader)), {});
    const std::vector<char> input((std::istreambuf_iterator<char>(data)), {});
    const size_t count = input.size() / (32 * sizeof(float));
    if (!count || count > 65535 || input.size() != count * 32 * sizeof(float) || text.empty()) return 2;
    auto devices = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT");
    auto display = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDeviceEXT gpu[16];
    EGLint n = 0;
    if (!devices || !display || !devices(16, gpu, &n)) return 3;
    bool active = false;
    for (int i = 0; !active && i < n; ++i) {
        EGLDisplay d = display(EGL_PLATFORM_DEVICE_EXT, gpu[i], nullptr);
        if (!eglInitialize(d, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_API)) continue;
        const EGLint attrs[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5, EGL_NONE};
        EGLContext ctx = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attrs);
        active = ctx && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx);
    }
    if (!active) return 3;
    std::fprintf(stderr, "GL compute on %s\n", glGetString(GL_RENDERER));
    const char *src = text.c_str();
    GLuint program = glCreateShaderProgramv(GL_COMPUTE_SHADER, 1, &src);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096]{};
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        std::fprintf(stderr, "%s\n", log);
        return 4;
    }
    GLuint buf[2];
    glCreateBuffers(2, buf);
    std::vector<float> answer(count * 5);
    glNamedBufferStorage(buf[0], input.size(), input.data(), 0);
    glNamedBufferStorage(buf[1], answer.size() * sizeof(float), nullptr, 0);
    for (int k = 0; k < 2; ++k) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, k, buf[k]);
    glUseProgram(program);
    glDispatchCompute(count, 1, 1);
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    glGetNamedBufferSubData(buf[1], 0, answer.size() * sizeof(float), answer.data());
    if (glGetError() != GL_NO_ERROR) return 5;
    return std::fwrite(answer.data(), sizeof(float), answer.size(), stdout) == answer.size() ? 0 : 6;
}
