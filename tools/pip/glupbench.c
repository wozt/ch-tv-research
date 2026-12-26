/* GLES texture-upload cost benchmark: measures glTexSubImage2D+glFinish
   per format and size on the target driver. Diagnostic tool only. */
#define _POSIX_C_SOURCE 200809L
#include "pip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <GLES2/gl2.h>

struct bench_case {
    const char *name;
    GLint internal_format;
    GLenum format;
    unsigned width;
    unsigned height;
    unsigned bytes_per_pixel;
};

static double monotonic_seconds(void)
{
    struct timespec time;

    clock_gettime(CLOCK_MONOTONIC, &time);
    return (double)time.tv_sec + (double)time.tv_nsec / 1000000000.0;
}

int main(int argc, char **argv)
{
    static const struct bench_case cases[] = {
        { "LUMINANCE 1920x1080", GL_LUMINANCE, GL_LUMINANCE, 1920, 1080, 1 },
        { "LUMINANCE 1280x720 ", GL_LUMINANCE, GL_LUMINANCE, 1280, 720, 1 },
        { "RGBA      1920x1080", GL_RGBA, GL_RGBA, 1920, 1080, 4 },
        { "RGBA      960x540  ", GL_RGBA, GL_RGBA, 960, 540, 4 },
        { "RGB       1920x1080", GL_RGB, GL_RGB, 1920, 1080, 3 },
        { "ALPHA     1920x1080", GL_ALPHA, GL_ALPHA, 1920, 1080, 1 },
    };
    struct pip_renderer renderer;
    struct pip_config config;
    unsigned iterations = 30;
    int result;

    setbuf(stdout, NULL);
    pip_config_defaults(&config);
    config.x = 0;
    config.y = 0;
    config.width = 64;
    config.height = 64;
    config.opacity = 0;
    if (argc > 1)
        iterations = (unsigned)strtoul(argv[1], NULL, 10);
    if (!iterations)
        iterations = 30;

    memset(&renderer, 0, sizeof(renderer));
    result = pip_renderer_open(&renderer, &config);
    if (result == PIP_OK)
        result = pip_renderer_egl_open(&renderer);
    if (result != PIP_OK) {
        fprintf(stderr, "glupbench: renderer init failed\n");
        return 1;
    }

    printf("glupbench iterations=%u\n", iterations);
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const struct bench_case *bc = &cases[c];
        size_t bytes = (size_t)bc->width * bc->height * bc->bytes_per_pixel;
        uint8_t *data = malloc(bytes);
        GLuint texture = 0;
        double total = 0.0, worst = 0.0, best = 1e9;

        if (!data)
            continue;
        memset(data, 0x5a, bytes);
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, bc->internal_format, (GLsizei)bc->width,
                     (GLsizei)bc->height, 0, bc->format, GL_UNSIGNED_BYTE, NULL);
        glFinish();

        /* Sampled variant: actually draw the texture into a tiny FBO before
           finishing, so the driver cannot defer whatever makes it sampleable. */
        GLuint fbo = 0, rb = 0;
        glGenFramebuffers(1, &fbo);
        glGenRenderbuffers(1, &rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGB565, 64, 64);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        for (unsigned i = 0; i < iterations + 2; i++) {
            double start = monotonic_seconds();
            double elapsed;

            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)bc->width,
                            (GLsizei)bc->height, bc->format, GL_UNSIGNED_BYTE, data);
            glFinish();
            elapsed = monotonic_seconds() - start;
            if (i >= 2) {
                total += elapsed;
                if (elapsed > worst) worst = elapsed;
                if (elapsed < best) best = elapsed;
            }
        }
        printf("%s bytes=%zu mean=%.2fms min=%.2fms max=%.2fms -> %.1fMB/s err=0x%x\n",
               bc->name, bytes, total / iterations * 1000.0, best * 1000.0, worst * 1000.0,
               bytes / (total / iterations) / 1048576.0, glGetError());
        glDeleteTextures(1, &texture);
        free(data);
    }

    pip_renderer_egl_close(&renderer);
    pip_renderer_close(&renderer);
    return 0;
}
