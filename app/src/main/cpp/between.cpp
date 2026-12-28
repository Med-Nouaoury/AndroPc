#include "between.h"

#include <android/log.h>

#include <algorithm>

#include "between_shaders.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "AndroPC", __VA_ARGS__)

namespace {

constexpr const char* kCorners = R"glsl(#version 300 es
void main() {
    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0;
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)glsl";

GLuint compile(GLenum kind, const char* text) {
    GLuint shader = glCreateShader(kind);
    glShaderSource(shader, 1, &text, nullptr);
    glCompileShader(shader);
    GLint good = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &good);
    if (!good) {
        char why[500] = "";
        glGetShaderInfoLog(shader, sizeof(why), nullptr, why);
        LOG("between: %s", why);
    }
    return shader;
}

void number(GLuint program, const char* name, float value) { glUniform1f(glGetUniformLocation(program, name), value); }

}  // namespace

GLuint linkProgram(const char* fragment) {
    GLuint program = glCreateProgram(), corners = compile(GL_VERTEX_SHADER, kCorners), colors = compile(GL_FRAGMENT_SHADER, fragment);
    glAttachShader(program, corners);
    glAttachShader(program, colors);
    glLinkProgram(program);
    glDeleteShader(corners);
    glDeleteShader(colors);
    GLint good = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &good);
    if (good) return program;
    glDeleteProgram(program);
    return 0;
}

std::unique_ptr<Between> Between::create(int width, int height) {
    std::unique_ptr<Between> between(new Between(width, height));
    if (between->start()) {
        LOG("between: makes pictures of %dx%d", width, height);
        return between;
    }
    LOG("between: not possible here, error %x", glGetError());
    return nullptr;
}

bool Between::make(Drawing* drawing, int w, int h, GLenum format, GLint filter) {
    drawing->width = std::max(w, 1);
    drawing->height = std::max(h, 1);
    glGenTextures(1, &drawing->texture);
    glBindTexture(GL_TEXTURE_2D, drawing->texture);
    glTexStorage2D(GL_TEXTURE_2D, 1, format, drawing->width, drawing->height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &drawing->frame);
    glBindFramebuffer(GL_FRAMEBUFFER, drawing->frame);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, drawing->texture, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    return true;
}

bool Between::start() {
    for (auto [program, text] : {std::pair{&keeper_, kKeep}, {&smaller_, kSmaller}, {&motion_, kMotion}, {&settle_, kSettle}, {&between_, kBetween}}) {
        if (!(*program = linkProgram(text))) return false;
    }
    auto textures = [](GLuint program, std::initializer_list<const char*> names) {
        glUseProgram(program);
        int unit = 0;
        for (const char* name : names) glUniform1i(glGetUniformLocation(program, name), unit++);
    };
    textures(keeper_, {"picture", "kept"});
    textures(smaller_, {"picture"});
    textures(motion_, {"before", "after", "coarse"});
    textures(settle_, {"found"});
    textures(between_, {"before", "after", "motions", "lightBefore", "lightAfter"});
    for (int i = 0; i < 2; i++) {
        if (!make(&kept_[i], width, height, GL_RGBA8, GL_LINEAR)) return false;
        for (int level = 1; level <= kLevels; level++) {
            const Drawing& larger = level == 1 ? kept_[i] : lights_[i][level - 1];
            if (!make(&lights_[i][level], larger.width / 2, larger.height / 2, GL_R8, GL_LINEAR)) return false;
        }
    }
    if (!make(&middle_, width, height, GL_RGBA8, GL_LINEAR)) return false;
    // Cells of 32, 16 and then 8 pixels. Smaller ones took more time and were not better.
    rounds_ = {{5, 1, 4}, {4, 1, 0}, {3, 1, 0}, {2, 2, 0}, {1, 4, 0}};
    for (Round& round : rounds_) {
        int cell = round.cell << round.level;
        if (!make(&round.found, width / cell, height / cell, GL_RG16F, GL_NEAREST)) return false;
        if (!make(&round.settled, width / cell, height / cell, GL_RG16F, GL_NEAREST)) return false;
    }
    return glGetError() == GL_NO_ERROR;
}

Between::~Between() {
    auto drop = [](Drawing& drawing) {
        glDeleteFramebuffers(1, &drawing.frame);
        glDeleteTextures(1, &drawing.texture);
    };
    for (int i = 0; i < 2; i++) {
        drop(kept_[i]);
        for (Drawing& light : lights_[i]) drop(light);
    }
    drop(middle_);
    for (Round& round : rounds_) {
        drop(round.found);
        drop(round.settled);
    }
    for (GLuint program : {keeper_, smaller_, motion_, settle_, between_}) glDeleteProgram(program);
}

void Between::use(GLuint program, std::initializer_list<GLuint> textures) {
    glUseProgram(program);
    GLenum unit = GL_TEXTURE0;
    for (GLuint texture : textures) {
        glActiveTexture(unit++);
        glBindTexture(GL_TEXTURE_2D, texture);
    }
}

void Between::draw(const Drawing& to) {
    glBindFramebuffer(GL_FRAMEBUFFER, to.frame);
    // Everything is drawn anew, so the chip does not have to load what was there.
    const GLenum all = GL_COLOR_ATTACHMENT0;
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &all);
    glViewport(0, 0, to.width, to.height);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

GLuint Between::keep(GLuint picture) {
    const Drawing& before = kept_[last_];
    last_ = 1 - last_;
    count_ = std::min(count_ + 1, 2);
    use(keeper_, {picture, before.texture});
    draw(kept_[last_]);
    for (int level = 1; level <= kLevels; level++) {
        use(smaller_, {level == 1 ? kept_[last_].texture : lights_[last_][level - 1].texture});
        glUniform1i(glGetUniformLocation(smaller_, "colors"), level == 1);
        draw(lights_[last_][level]);
    }
    return kept_[last_].texture;
}

GLuint Between::halfway() {
    if (count_ < 2) return 0;
    const int before = 1 - last_, after = last_;
    const Round* coarse = nullptr;
    for (const Round& round : rounds_) {
        use(motion_, {lights_[before][round.level].texture, lights_[after][round.level].texture, coarse ? coarse->settled.texture : 0});
        number(motion_, "unit", static_cast<float>(1 << round.level));
        number(motion_, "cell", static_cast<float>(round.cell));
        number(motion_, "parent", coarse ? static_cast<float>(coarse->cell << coarse->level) : 0);
        glUniform1i(glGetUniformLocation(motion_, "reach"), round.reach);
        draw(round.found);
        use(settle_, {round.found.texture});
        draw(round.settled);
        coarse = &round;
    }
    use(between_, {kept_[before].texture, kept_[after].texture, coarse->settled.texture, lights_[before][1].texture, lights_[after][1].texture});
    number(between_, "cell", static_cast<float>(coarse->cell << coarse->level));
    draw(middle_);
    return middle_.texture;
}
