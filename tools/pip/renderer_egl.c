/* GLES2 renderer for application-owned I420 frames. */
#define _POSIX_C_SOURCE 200809L
#include "pip.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char vertex_shader[] =
    "attribute vec2 a_position;\n"
    "attribute vec2 a_texcoord;\n"
    "varying vec2 v_texcoord;\n"
    "void main() { gl_Position = vec4(a_position, 0.0, 1.0); v_texcoord = a_texcoord; }\n";

/* Conversion coefficients are set only when matrix/range changes. */
static const char fragment_shader[] =
    "precision mediump float;\n"
    "varying vec2 v_texcoord;\n"
    "uniform sampler2D u_y; uniform sampler2D u_u; uniform sampler2D u_v;\n"
    "uniform float u_y_offset; uniform float u_y_scale; uniform float u_c_scale;\n"
    "uniform float u_r_cr; uniform float u_g_cb; uniform float u_g_cr; uniform float u_b_cb;\n"
    "void main() {\n"
    "  float y = (texture2D(u_y, v_texcoord).r - u_y_offset) * u_y_scale;\n"
    "  float cb = (texture2D(u_u, v_texcoord).r - 0.5019607843) * u_c_scale;\n"
    "  float cr = (texture2D(u_v, v_texcoord).r - 0.5019607843) * u_c_scale;\n"
    "  gl_FragColor = vec4(y + u_r_cr * cr, y + u_g_cb * cb + u_g_cr * cr, y + u_b_cb * cb, 1.0);\n"
    "}\n";

static double monotonic_seconds(void)
{
    struct timespec time;

    if (clock_gettime(CLOCK_MONOTONIC, &time))
        return 0.0;
    return (double)time.tv_sec + (double)time.tv_nsec / 1000000000.0;
}

static int egl_error(const char *operation)
{
    fprintf(stderr, "pip[ERROR]: %s: EGL error 0x%04x\n", operation, eglGetError());
    return PIP_ERR_STATE;
}

static GLuint compile_shader(GLenum type, const char *source)
{
    GLint success;
    GLuint shader = glCreateShader(type);

    if (!shader)
        return 0;
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        char log[256];
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        fprintf(stderr, "pip[ERROR]: shader compile: %s\n", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static GLuint build_program(void)
{
    GLuint vertex = compile_shader(GL_VERTEX_SHADER, vertex_shader);
    GLuint fragment = compile_shader(GL_FRAGMENT_SHADER, fragment_shader);
    GLuint program;
    GLint success;

    if (!vertex || !fragment) {
        glDeleteShader(vertex);
        glDeleteShader(fragment);
        return 0;
    }
    program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glBindAttribLocation(program, 0, "a_position");
    glBindAttribLocation(program, 1, "a_texcoord");
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        char log[256];
        glGetProgramInfoLog(program, sizeof(log), NULL, log);
        fprintf(stderr, "pip[ERROR]: shader link: %s\n", log);
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

static void set_texture(GLuint texture, unsigned unit)
{
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static int ensure_packed(uint8_t **packed, size_t *capacity, size_t bytes)
{
    uint8_t *new_buffer;

    if (bytes <= *capacity)
        return PIP_OK;
    new_buffer = realloc(*packed, bytes);
    if (!new_buffer)
        return PIP_ERR_IO;
    *packed = new_buffer;
    *capacity = bytes;
    return PIP_OK;
}

static int upload_plane(GLuint texture, unsigned unit, const uint8_t *data,
                        unsigned width, unsigned height, unsigned pitch,
                        uint8_t **packed, size_t *packed_capacity,
                        int allocate_texture)
{
    size_t bytes;
    unsigned row;

    if (!data || !width || !height || pitch < width || width > SIZE_MAX / height)
        return PIP_ERR_ARGUMENT;
    bytes = (size_t)width * height;
    if (pitch != width) {
        if (ensure_packed(packed, packed_capacity, bytes) != PIP_OK)
            return PIP_ERR_IO;
        for (row = 0; row < height; row++)
            memcpy(*packed + (size_t)row * width, data + (size_t)row * pitch, width);
        data = *packed;
    }
    set_texture(texture, unit);
    if (allocate_texture)
        glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, (GLsizei)width, (GLsizei)height,
                     0, GL_LUMINANCE, GL_UNSIGNED_BYTE, NULL);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)width, (GLsizei)height,
                    GL_LUMINANCE, GL_UNSIGNED_BYTE, data);
    return glGetError() == GL_NO_ERROR ? PIP_OK : PIP_ERR_STATE;
}

static void cache_uniforms(struct pip_renderer *renderer)
{
    renderer->uniform_y = glGetUniformLocation(renderer->gl_program, "u_y");
    renderer->uniform_u = glGetUniformLocation(renderer->gl_program, "u_u");
    renderer->uniform_v = glGetUniformLocation(renderer->gl_program, "u_v");
    renderer->uniform_y_offset = glGetUniformLocation(renderer->gl_program, "u_y_offset");
    renderer->uniform_y_scale = glGetUniformLocation(renderer->gl_program, "u_y_scale");
    renderer->uniform_c_scale = glGetUniformLocation(renderer->gl_program, "u_c_scale");
    renderer->uniform_r_cr = glGetUniformLocation(renderer->gl_program, "u_r_cr");
    renderer->uniform_g_cb = glGetUniformLocation(renderer->gl_program, "u_g_cb");
    renderer->uniform_g_cr = glGetUniformLocation(renderer->gl_program, "u_g_cr");
    renderer->uniform_b_cb = glGetUniformLocation(renderer->gl_program, "u_b_cb");
}

static void set_colour_conversion(struct pip_renderer *renderer,
                                  enum pip_yuv_matrix matrix,
                                  enum pip_yuv_range range)
{
    float r_cr;
    float g_cb;
    float g_cr;
    float b_cb;
    float y_offset = 0.0f;
    float y_scale = 1.0f;
    float c_scale = 1.0f;

    if (renderer->colour_valid && renderer->cached_matrix == matrix &&
        renderer->cached_range == range)
        return;
    if (matrix == PIP_YUV_BT709) {
        r_cr = 1.5748f; g_cb = -0.1873f; g_cr = -0.4681f; b_cb = 1.8556f;
    } else {
        r_cr = 1.4020f; g_cb = -0.3441f; g_cr = -0.7141f; b_cb = 1.7720f;
    }
    if (range == PIP_YUV_LIMITED_RANGE) {
        y_offset = 16.0f / 255.0f;
        y_scale = 255.0f / 219.0f;
        c_scale = 255.0f / 224.0f;
    }
    glUniform1f(renderer->uniform_y_offset, y_offset);
    glUniform1f(renderer->uniform_y_scale, y_scale);
    glUniform1f(renderer->uniform_c_scale, c_scale);
    glUniform1f(renderer->uniform_r_cr, r_cr);
    glUniform1f(renderer->uniform_g_cb, g_cb);
    glUniform1f(renderer->uniform_g_cr, g_cr);
    glUniform1f(renderer->uniform_b_cb, b_cb);
    renderer->cached_matrix = matrix;
    renderer->cached_range = range;
    renderer->colour_valid = 1;
}

static void set_aspect_viewport(const struct pip_renderer *renderer,
                                const struct pip_i420_frame *frame)
{
    unsigned viewport_width = (unsigned)renderer->width;
    unsigned viewport_height = (unsigned)renderer->height;
    unsigned x = 0;
    unsigned y = 0;

    if ((uint64_t)viewport_width * frame->height > (uint64_t)viewport_height * frame->width) {
        viewport_width = (unsigned)((uint64_t)viewport_height * frame->width / frame->height);
        x = ((unsigned)renderer->width - viewport_width) / 2;
    } else {
        viewport_height = (unsigned)((uint64_t)viewport_width * frame->height / frame->width);
        y = ((unsigned)renderer->height - viewport_height) / 2;
    }
    /* A fullscreen-covering quad overwrites every pixel: the clear is a wasted
       full-framebuffer write (8 MB at 1080p) and measurably starves the GPU.
       Keep it only when letterbox bars remain visible. */
    if (x || y || viewport_width != (unsigned)renderer->width ||
        viewport_height != (unsigned)renderer->height) {
        glViewport(0, 0, renderer->width, renderer->height);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glViewport((GLint)x, (GLint)y, (GLsizei)viewport_width, (GLsizei)viewport_height);
}

int pip_renderer_egl_open(struct pip_renderer *renderer)
{
    EGLNativeDisplayType displays[5];
    EGLNativeWindowType windows[4];
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    EGLConfig config;
    EGLint count;
    EGLint major;
    EGLint minor;
    EGLint attributes[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE,
        EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8, EGL_NONE };
    EGLint attributes565[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE,
        EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 5, EGL_GREEN_SIZE, 6, EGL_BLUE_SIZE, 5,
        EGL_ALPHA_SIZE, 0, EGL_NONE };
    EGLint context_attributes[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    int index;

    if (!renderer || !renderer->directfb || !renderer->surface)
        return PIP_ERR_STATE;
    displays[0] = (EGLNativeDisplayType)renderer->directfb;
    displays[1] = (EGLNativeDisplayType)renderer->layer;
    displays[2] = (EGLNativeDisplayType)renderer->window;
    displays[3] = (EGLNativeDisplayType)renderer->surface;
    displays[4] = (EGLNativeDisplayType)NULL;
    for (index = 0; index < 5 && display == EGL_NO_DISPLAY; index++) {
        display = eglGetDisplay(displays[index]);
        if (display != EGL_NO_DISPLAY && !eglInitialize(display, &major, &minor)) {
            eglTerminate(display);
            display = EGL_NO_DISPLAY;
        }
    }
    if (display == EGL_NO_DISPLAY) return egl_error("eglGetDisplay/eglInitialize");
    if (!eglChooseConfig(display, getenv("PIP_RGB565") ? attributes565 : attributes, &config, 1, &count) || count != 1) goto failed;
    windows[0] = (EGLNativeWindowType)renderer->surface;
    windows[1] = (EGLNativeWindowType)renderer->window;
    windows[2] = (EGLNativeWindowType)renderer->directfb;
    windows[3] = (EGLNativeWindowType)NULL;
    for (index = 0; index < 4 && surface == EGL_NO_SURFACE; index++)
        surface = eglCreateWindowSurface(display, config, windows[index], NULL);
    if (surface == EGL_NO_SURFACE) goto failed;
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attributes);
    if (context == EGL_NO_CONTEXT || !eglMakeCurrent(display, surface, surface, context)) goto failed;
    renderer->gl_program = build_program();
    if (!renderer->gl_program) goto failed;
    glGenTextures(2, renderer->gl_texture_y);
    glGenTextures(2, renderer->gl_texture_u);
    glGenTextures(2, renderer->gl_texture_v);
    if (!renderer->gl_texture_y[0] || !renderer->gl_texture_y[1] ||
        !renderer->gl_texture_u[0] || !renderer->gl_texture_u[1] ||
        !renderer->gl_texture_v[0] || !renderer->gl_texture_v[1]) goto failed;
    renderer->egl_display = display;
    renderer->egl_surface = surface;
    renderer->egl_context = context;
    glUseProgram(renderer->gl_program);
    cache_uniforms(renderer);
    glUniform1i(renderer->uniform_y, 0);
    glUniform1i(renderer->uniform_u, 1);
    glUniform1i(renderer->uniform_v, 2);
    pip_logf("INFO", "GLES2 I420 renderer initialised (EGL %d.%d)", major, minor);
    return PIP_OK;
failed:
    egl_error("GLES2 renderer setup");
    if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
    if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
    if (display != EGL_NO_DISPLAY) eglTerminate(display);
    return PIP_ERR_STATE;
}

int pip_renderer_draw_i420(struct pip_renderer *renderer, const struct pip_i420_frame *frame)
{
    static const GLfloat vertices[] = {
        /* I420 rows are top-to-bottom; GLES texture coordinates are bottom-up. */
        -1.0f, -1.0f, 0.0f, 1.0f, 1.0f, -1.0f, 1.0f, 1.0f,
        -1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f,
    };
    int resized;
    int allocate;
    int result;
    double start;

    if (!renderer || !frame || !renderer->egl_display || !renderer->gl_program ||
        !frame->y || !frame->u || !frame->v || !frame->width || !frame->height ||
        (frame->width & 1) || (frame->height & 1) || frame->y_pitch < frame->width ||
        frame->chroma_pitch < frame->width / 2 || frame->matrix > PIP_YUV_BT709 ||
        frame->range > PIP_YUV_LIMITED_RANGE) return PIP_ERR_ARGUMENT;
    memset(&renderer->last_stats, 0, sizeof(renderer->last_stats));
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    resized = renderer->texture_width != frame->width || renderer->texture_height != frame->height;
    if (resized)
        renderer->texture_sets_valid = 0;
    if (!resized && getenv("PIP_SKIP_UPLOAD")) {
        start = monotonic_seconds();
        goto draw;
    }
    start = monotonic_seconds();
    renderer->texture_set ^= 1;
    allocate = !(renderer->texture_sets_valid & (1u << renderer->texture_set));
    result = upload_plane(renderer->gl_texture_y[renderer->texture_set], 0, frame->y, frame->width, frame->height,
                          frame->y_pitch, &renderer->pack_y, &renderer->pack_y_bytes, allocate);
    if (result != PIP_OK) return result;
    result = upload_plane(renderer->gl_texture_u[renderer->texture_set], 1, frame->u, frame->width / 2, frame->height / 2,
                          frame->chroma_pitch, &renderer->pack_u, &renderer->pack_u_bytes, allocate);
    if (result != PIP_OK) return result;
    result = upload_plane(renderer->gl_texture_v[renderer->texture_set], 2, frame->v, frame->width / 2, frame->height / 2,
                          frame->chroma_pitch, &renderer->pack_v, &renderer->pack_v_bytes, allocate);
    if (result != PIP_OK) return result;
    renderer->texture_sets_valid |= 1u << renderer->texture_set;
    if (result != PIP_OK) return result;
    renderer->last_stats.upload_seconds = monotonic_seconds() - start;
    renderer->last_stats.staging_bytes = renderer->pack_y_bytes + renderer->pack_u_bytes + renderer->pack_v_bytes;
    renderer->texture_width = frame->width;
    renderer->texture_height = frame->height;
draw:
    start = monotonic_seconds();
    glUseProgram(renderer->gl_program);
    set_colour_conversion(renderer, frame->matrix, frame->range);
    set_aspect_viewport(renderer, frame);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), vertices);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), vertices + 2);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (renderer->finish_each_frame)
        glFinish();
    if (glGetError() != GL_NO_ERROR) return PIP_ERR_STATE;
    renderer->last_stats.render_seconds = monotonic_seconds() - start;
    start = monotonic_seconds();
    if (!eglSwapBuffers(renderer->egl_display, renderer->egl_surface)) return egl_error("eglSwapBuffers");
    renderer->last_stats.swap_seconds = monotonic_seconds() - start;
    return PIP_OK;
}

void pip_renderer_egl_close(struct pip_renderer *renderer)
{
    EGLDisplay display;

    if (!renderer) return;
    if (renderer->egl_display) {
        display = renderer->egl_display;
        eglMakeCurrent(display, renderer->egl_surface, renderer->egl_surface, renderer->egl_context);
        glDeleteTextures(2, renderer->gl_texture_y);
        glDeleteTextures(2, renderer->gl_texture_u);
        glDeleteTextures(2, renderer->gl_texture_v);
        if (renderer->gl_program) glDeleteProgram(renderer->gl_program);
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(display, renderer->egl_context);
        eglDestroySurface(display, renderer->egl_surface);
        eglTerminate(display);
    }
    free(renderer->pack_y); free(renderer->pack_u); free(renderer->pack_v);
    renderer->egl_display = NULL; renderer->egl_surface = NULL; renderer->egl_context = NULL;
    renderer->gl_program = 0;
    renderer->gl_texture_y[0] = renderer->gl_texture_y[1] = 0;
    renderer->gl_texture_u[0] = renderer->gl_texture_u[1] = 0;
    renderer->gl_texture_v[0] = renderer->gl_texture_v[1] = 0;
    renderer->pack_y = NULL; renderer->pack_u = NULL; renderer->pack_v = NULL;
    renderer->pack_y_bytes = 0; renderer->pack_u_bytes = 0; renderer->pack_v_bytes = 0;
}

/* Host-only pbuffer test: repeated updates, padded planes, and both conversions. */
int pip_renderer_egl_offline_self_test(void)
{
    static const uint8_t y[] = {64, 64, 7, 64, 64, 7};
    static const uint8_t u[] = {128, 7};
    static const uint8_t v[] = {128, 7};
    static const uint8_t orientation_y[] = {64, 64, 200, 200};
    static const uint8_t orientation_uv[] = {128};
    EGLint config_attributes[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
        EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE };
    EGLint pbuffer_attributes[] = { EGL_WIDTH, 4, EGL_HEIGHT, 4, EGL_NONE };
    EGLint context_attributes[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    EGLConfig config;
    EGLint count;
    struct pip_renderer renderer;
    struct pip_i420_frame frame;
    uint8_t rgba[4] = {0, 0, 0, 0};
    uint8_t top[4] = {0, 0, 0, 0};
    uint8_t bottom[4] = {0, 0, 0, 0};
    int result = PIP_ERR_STATE;

    memset(&renderer, 0, sizeof(renderer));
    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL)) return PIP_ERR_UNAVAILABLE;
    if (!eglChooseConfig(display, config_attributes, &config, 1, &count) || count != 1) goto done;
    surface = eglCreatePbufferSurface(display, config, pbuffer_attributes);
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attributes);
    if (surface == EGL_NO_SURFACE || context == EGL_NO_CONTEXT || !eglMakeCurrent(display, surface, surface, context)) goto done;
    renderer.egl_display = display; renderer.egl_surface = surface; renderer.egl_context = context;
    renderer.width = 4; renderer.height = 4; renderer.gl_program = build_program();
    if (!renderer.gl_program) goto done;
    glGenTextures(2, renderer.gl_texture_y); glGenTextures(2, renderer.gl_texture_u); glGenTextures(2, renderer.gl_texture_v);
    glUseProgram(renderer.gl_program); cache_uniforms(&renderer);
    glUniform1i(renderer.uniform_y, 0); glUniform1i(renderer.uniform_u, 1); glUniform1i(renderer.uniform_v, 2);
    memset(&frame, 0, sizeof(frame));
    frame.y = y; frame.u = u; frame.v = v; frame.width = 2; frame.height = 2;
    frame.y_pitch = 3; frame.chroma_pitch = 2; frame.matrix = PIP_YUV_BT601; frame.range = PIP_YUV_FULL_RANGE;
    if (pip_renderer_draw_i420(&renderer, &frame) != PIP_OK) goto done;
    frame.matrix = PIP_YUV_BT709; frame.range = PIP_YUV_LIMITED_RANGE;
    if (pip_renderer_draw_i420(&renderer, &frame) != PIP_OK) goto done;
    glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    if (glGetError() == GL_NO_ERROR && rgba[0] >= 54 && rgba[0] <= 61 &&
        rgba[1] >= 54 && rgba[1] <= 61 && rgba[2] >= 54 && rgba[2] <= 61) result = PIP_OK;
    frame.y = orientation_y; frame.u = orientation_uv; frame.v = orientation_uv;
    frame.y_pitch = 2; frame.chroma_pitch = 1; frame.matrix = PIP_YUV_BT601;
    frame.range = PIP_YUV_FULL_RANGE;
    if (result != PIP_OK || pip_renderer_draw_i420(&renderer, &frame) != PIP_OK) goto done;
    glReadPixels(1, 3, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, top);
    glReadPixels(1, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, bottom);
    if (glGetError() == GL_NO_ERROR && top[0] >= 58 && top[0] <= 70 &&
        top[1] >= 58 && top[1] <= 70 && top[2] >= 58 && top[2] <= 70 &&
        bottom[0] >= 190 && bottom[0] <= 210 && bottom[1] >= 190 && bottom[1] <= 210 &&
        bottom[2] >= 190 && bottom[2] <= 210) result = PIP_OK;
    else result = PIP_ERR_STATE;
done:
    pip_renderer_egl_close(&renderer);
    return result;
}
