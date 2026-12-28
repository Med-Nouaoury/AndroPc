// Makes the picture halfway between two pictures of a game, so that movement looks as smooth as with twice as many.
// All of it belongs to the OpenGL ES context that was current when it was made.
#pragma once

#include <GLES3/gl31.h>

#include <memory>
#include <vector>

class Between {
public:
    // Null when this phone cannot do it.
    static std::unique_ptr<Between> create(int width, int height);
    ~Between();

    // Remembers the game's next picture. The texture stays as it is until two more were kept.
    GLuint keep(GLuint picture);
    // After a break, so that nothing is made from pictures that do not belong together.
    void forget() { count_ = 0; }
    // The one halfway between the last two, or 0 when only one was kept.
    GLuint halfway();

    const int width, height;

private:
    struct Drawing { GLuint texture = 0, frame = 0; int width = 0, height = 0; };
    // One round of looking for motion, in pictures that were made half as large "level" times.
    struct Round { int level, cell, reach; Drawing found, settled; };

    Between(int w, int h) : width(w), height(h) {}
    bool start();
    bool make(Drawing* drawing, int w, int h, GLenum format, GLint filter);
    void draw(const Drawing& to);
    void use(GLuint program, std::initializer_list<GLuint> textures);

    static constexpr int kLevels = 5;
    GLuint keeper_ = 0, smaller_ = 0, motion_ = 0, settle_ = 0, between_ = 0;
    Drawing kept_[2], lights_[2][kLevels + 1], middle_;  // lights_[..][0] is not used
    std::vector<Round> rounds_;
    int last_ = 0, count_ = 0;
};

// A program that covers the whole picture with one triangle, or 0.
GLuint linkProgram(const char* fragment);
