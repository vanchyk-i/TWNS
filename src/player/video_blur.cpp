#include "player/video_blur.hpp"

#include <borealis.hpp>
#include <glad/glad.h>

#include <algorithm>
#include <cmath>

namespace twns::video_blur {
namespace {

constexpr int SHRINK = 4;      // the blur works on a picture this many times smaller
constexpr int MAX_TAPS = 24;   // samples to each side of a pixel, at most
constexpr float REACH = 2.5f;  // the blur ends this many sigmas away

// A rectangle in clip space; `at` goes over it from 0 to 1.
const char* VERTEX = R"(#version 150 core
uniform vec4 place;
out vec2 at;
void main() {
    at = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    gl_Position = vec4(place.xy + at * place.zw, 0.0, 1.0);
}
)";

// Four smooth samples cover 4x4 pixels exactly.
const char* SHRINK_FRAGMENT = R"(#version 150 core
uniform sampler2D picture;
uniform vec2 part;   // how much of the texture is in use
uniform vec2 pixel;  // one pixel of the texture
in vec2 at;
out vec4 color;
vec3 take(vec2 by) { return texture(picture, clamp(at * part + by * pixel, 0.5 * pixel, part - 0.5 * pixel)).rgb; }
void main() {
    color = vec4((take(vec2(-1, -1)) + take(vec2(1, -1)) + take(vec2(-1, 1)) + take(vec2(1, 1))) * 0.25, 1.0);
}
)";

// One direction of a Gaussian blur.
const char* BLUR_FRAGMENT = R"(#version 150 core
uniform sampler2D picture;
uniform vec2 part;
uniform vec2 pixel;
uniform vec2 direction;
uniform float sigma;
uniform int taps;
in vec2 at;
out vec4 color;
vec3 take(float by) {
    return texture(picture, clamp(at * part + direction * by * pixel, 0.5 * pixel, part - 0.5 * pixel)).rgb;
}
void main() {
    vec3 sum = take(0.0);
    float weights = 1.0;
    for (int i = 1; i <= taps; i++) {
        float w = exp(-0.5 * float(i * i) / (sigma * sigma));
        sum += (take(float(i)) + take(-float(i))) * w;
        weights += 2.0 * w;
    }
    color = vec4(sum / weights, 1.0);
}
)";

// Back on the screen, with the chat's round corners.
const char* SHOW_FRAGMENT = R"(#version 150 core
uniform sampler2D picture;
uniform vec2 part;
uniform vec2 pixel;
uniform vec2 size;     // of the area, pixels of the window
uniform vec4 corners;  // top left, top right, bottom right, bottom left
in vec2 at;
out vec4 color;
void main() {
    vec2 p = (at - 0.5) * size;  // y goes up
    float r = p.x < 0.0 ? (p.y > 0.0 ? corners.x : corners.w) : (p.y > 0.0 ? corners.y : corners.z);
    vec2 q = abs(p) - size * 0.5 + r;
    float away = min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
    color = vec4(texture(picture, clamp(at * part, 0.5 * pixel, part - 0.5 * pixel)).rgb, clamp(0.5 - away, 0.0, 1.0));
}
)";

struct Program {
    GLuint id = 0;
    GLint at(const char* uniform) const { return glGetUniformLocation(id, uniform); }
};

struct Target {
    GLuint texture = 0, framebuffer = 0;
    int width = 0, height = 0;  // never shrinks: the chat grows and shrinks while it is moved
};

Program shrink, blur, show;
Target copy, small, turned;
GLuint vertexArray = 0;
bool failed = false;

GLuint shader(GLenum kind, const char* source) {
    GLuint id = glCreateShader(kind);
    glShaderSource(id, 1, &source, nullptr);
    glCompileShader(id);
    GLint ok = 0;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (ok) return id;
    char text[512] = "";
    glGetShaderInfoLog(id, sizeof(text), nullptr, text);
    brls::Logger::warning("chat blur: a shader was refused: {}", text);
    glDeleteShader(id);
    return 0;
}

bool make(Program& program, const char* fragment) {
    GLuint v = shader(GL_VERTEX_SHADER, VERTEX), f = shader(GL_FRAGMENT_SHADER, fragment);
    GLint ok = 0;
    if (v && f) {
        program.id = glCreateProgram();
        glAttachShader(program.id, v);
        glAttachShader(program.id, f);
        glBindFragDataLocation(program.id, 0, "color");
        glLinkProgram(program.id);
        glGetProgramiv(program.id, GL_LINK_STATUS, &ok);
        if (!ok) brls::Logger::warning("chat blur: a program was not linked");
    }
    if (v) glDeleteShader(v);
    if (f) glDeleteShader(f);
    return ok;
}

bool fit(Target& target, int width, int height) {
    if (target.texture && target.width >= width && target.height >= height) return true;
    target.width = std::max(target.width, width);
    target.height = std::max(target.height, height);
    if (!target.texture) glGenTextures(1, &target.texture);
    if (!target.framebuffer) glGenFramebuffers(1, &target.framebuffer);
    glBindTexture(GL_TEXTURE_2D, target.texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, target.width, target.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.texture, 0);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

/// Starts a pass that reads the first width x height pixels of `from`.
void read(const Program& program, const Target& from, int width, int height) {
    glUseProgram(program.id);
    glBindTexture(GL_TEXTURE_2D, from.texture);
    glUniform1i(program.at("picture"), 0);
    glUniform2f(program.at("part"), (float)width / from.width, (float)height / from.height);
    glUniform2f(program.at("pixel"), 1.0f / from.width, 1.0f / from.height);
}

void fill(const Program& program, float x, float y, float width, float height) {
    glUniform4f(program.at("place"), x, y, width, height);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

}  // namespace

void draw(const Area& area) {
    if (failed || area.sigma <= 0) return;
    const int windowW = (int)brls::Application::windowWidth, windowH = (int)brls::Application::windowHeight;
    const int x0 = std::clamp((int)std::floor(area.x), 0, windowW), x1 = std::clamp((int)std::ceil(area.x + area.width), 0, windowW);
    // OpenGL counts rows from the bottom.
    const int y0 = std::clamp((int)std::floor(windowH - area.y - area.height), 0, windowH);
    const int y1 = std::clamp((int)std::ceil(windowH - area.y), 0, windowH);
    const int w = x1 - x0, h = y1 - y0;
    if (w < SHRINK || h < SHRINK) return;
    const int sw = (w + SHRINK - 1) / SHRINK, sh = (h + SHRINK - 1) / SHRINK;

    GLint screen = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &screen);
    glActiveTexture(GL_TEXTURE0);
    if (!vertexArray) {
        glGenVertexArrays(1, &vertexArray);
        failed = !make(shrink, SHRINK_FRAGMENT) || !make(blur, BLUR_FRAGMENT) || !make(show, SHOW_FRAGMENT);
    }
    failed = failed || !fit(copy, w, h) || !fit(small, sw, sh) || !fit(turned, sw, sh);
    if (failed) {
        brls::Logger::warning("chat blur: not possible here, the background stays plain");
    } else {
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glBindVertexArray(vertexArray);

        glBindFramebuffer(GL_READ_FRAMEBUFFER, screen);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, copy.framebuffer);
        glBlitFramebuffer(x0, y0, x1, y1, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);

        glViewport(0, 0, sw, sh);
        glBindFramebuffer(GL_FRAMEBUFFER, small.framebuffer);
        read(shrink, copy, w, h);
        fill(shrink, -1, -1, 2, 2);

        const float sigma = area.sigma / SHRINK;
        const int taps = std::clamp((int)std::ceil(sigma * REACH), 1, MAX_TAPS);
        const Target* passes[][2] = {{&small, &turned}, {&turned, &small}};
        for (int i = 0; i < 2; i++) {
            glBindFramebuffer(GL_FRAMEBUFFER, passes[i][1]->framebuffer);
            read(blur, *passes[i][0], sw, sh);
            glUniform2f(blur.at("direction"), i == 0, i == 1);
            glUniform1f(blur.at("sigma"), sigma);
            glUniform1i(blur.at("taps"), taps);
            fill(blur, -1, -1, 2, 2);
        }

        glBindFramebuffer(GL_FRAMEBUFFER, screen);
        glViewport(0, 0, windowW, windowH);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        read(show, small, sw, sh);
        glUniform2f(show.at("size"), (float)w, (float)h);
        glUniform4f(show.at("corners"), area.radius[0], area.radius[1], area.radius[2], area.radius[3]);
        fill(show, 2.0f * x0 / windowW - 1, 2.0f * y0 / windowH - 1, 2.0f * w / windowW, 2.0f * h / windowH);
        glDisable(GL_BLEND);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, screen);
    glViewport(0, 0, windowW, windowH);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glUseProgram(0);
}

void release() {
    for (Target* target : {&copy, &small, &turned}) {
        if (target->texture) glDeleteTextures(1, &target->texture);
        if (target->framebuffer) glDeleteFramebuffers(1, &target->framebuffer);
        *target = {};
    }
}

}  // namespace twns::video_blur
