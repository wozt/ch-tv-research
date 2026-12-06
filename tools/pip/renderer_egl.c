/* GLES2 renderer for application-owned I420 frames. */
#include "pip.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char vertex_shader[] =
    "attribute vec2 a_position;\n"
    "attribute vec2 a_texcoord;\n"
    "varying vec2 v_texcoord;\n"
    "void main() { gl_Position = vec4(a_position, 0.0, 1.0); v_texcoord = a_texcoord; }\n";

/* Conversion coefficients are set per frame to match pip_yuv_to_rgb_ex(). */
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

static int upload_plane(GLuint texture, unsigned unit, const uint8_t *data,
                        unsigned width, unsigned height, unsigned pitch)
{
    uint8_t *packed = NULL;
    unsigned row;

    if (!data || !width || !height || pitch < width)
        return PIP_ERR_ARGUMENT;
    if (pitch != width) {
        packed = malloc((size_t)width * height);
        if (!packed)
            return PIP_ERR_IO;
        for (row = 0; row < height; row++)
            memcpy(packed + (size_t)row * width, data + (size_t)row * pitch, width);
        data = packed;
    }
    set_texture(texture, unit);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, (GLsizei)width, (GLsizei)height,
                 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, data);
    free(packed);
    return glGetError() == GL_NO_ERROR ? PIP_OK : PIP_ERR_STATE;
}

static void set_colour_conversion(GLuint program, enum pip_yuv_matrix matrix,
                                  enum pip_yuv_range range)
{
    float r_cr;
    float g_cb;
    float g_cr;
    float b_cb;
    float y_offset = 0.0f;
    float y_scale = 1.0f;
    float c_scale = 1.0f;

    if (matrix == PIP_YUV_BT709) {
        r_cr = 1.5748f;
        g_cb = -0.1873f;
        g_cr = -0.4681f;
        b_cb = 1.8556f;
    } else {
        r_cr = 1.4020f;
        g_cb = -0.3441f;
        g_cr = -0.7141f;
        b_cb = 1.7720f;
    }
    if (range == PIP_YUV_LIMITED_RANGE) {
        y_offset = 16.0f / 255.0f;
        y_scale = 255.0f / 219.0f;
        c_scale = 255.0f / 224.0f;
    }
    glUniform1f(glGetUniformLocation(program, "u_y_offset"), y_offset);
    glUniform1f(glGetUniformLocation(program, "u_y_scale"), y_scale);
    glUniform1f(glGetUniformLocation(program, "u_c_scale"), c_scale);
    glUniform1f(glGetUniformLocation(program, "u_r_cr"), r_cr);
    glUniform1f(glGetUniformLocation(program, "u_g_cb"), g_cb);
    glUniform1f(glGetUniformLocation(program, "u_g_cr"), g_cr);
    glUniform1f(glGetUniformLocation(program, "u_b_cb"), b_cb);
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
    EGLint attributes[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                            EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
    EGLint context_attributes[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    int index;

    if (!renderer || !renderer->directfb || !renderer->surface)
        return PIP_ERR_STATE;
    displays[0] = (EGLNativeDisplayType)renderer->directfb;
    displays[1] = (EGLNativeDisplayType)renderer->layer;
    displays[2] = (EGLNativeDisplayType)renderer->window;
    displays[3] = (EGLNativeDisplayType)renderer->surface;
    displays[4] = (EGLNativeDisplayType)NULL;
    /* This order is the locally validated DirectFB/Mali candidate sequence. */
    for (index = 0; index < 5 && display == EGL_NO_DISPLAY; index++) {
        display = eglGetDisplay(displays[index]);
        if (display != EGL_NO_DISPLAY && !eglInitialize(display, &major, &minor)) {
            eglTerminate(display);
            display = EGL_NO_DISPLAY;
        }
    }
    if (display == EGL_NO_DISPLAY)
        return egl_error("eglGetDisplay/eglInitialize");
    if (!eglChooseConfig(display, attributes, &config, 1, &count) || count != 1)
        goto failed;
    windows[0] = (EGLNativeWindowType)renderer->surface;
    windows[1] = (EGLNativeWindowType)renderer->window;
    windows[2] = (EGLNativeWindowType)renderer->directfb;
    windows[3] = (EGLNativeWindowType)NULL;
    for (index = 0; index < 4 && surface == EGL_NO_SURFACE; index++)
        surface = eglCreateWindowSurface(display, config, windows[index], NULL);
    if (surface == EGL_NO_SURFACE)
        goto failed;
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attributes);
    if (context == EGL_NO_CONTEXT || !eglMakeCurrent(display, surface, surface, context))
        goto failed;
    renderer->gl_program = build_program();
    if (!renderer->gl_program)
        goto failed;
    glGenTextures(1, &renderer->gl_texture_y);
    glGenTextures(1, &renderer->gl_texture_u);
    glGenTextures(1, &renderer->gl_texture_v);
    if (!renderer->gl_texture_y || !renderer->gl_texture_u || !renderer->gl_texture_v)
        goto failed;
    renderer->egl_display = display;
    renderer->egl_surface = surface;
    renderer->egl_context = context;
    pip_logf("INFO", "GLES2 I420 renderer initialised (EGL %d.%d)", major, minor);
    return PIP_OK;

failed:
    egl_error("GLES2 renderer setup");
    if (context != EGL_NO_CONTEXT)
        eglDestroyContext(display, context);
    if (surface != EGL_NO_SURFACE)
        eglDestroySurface(display, surface);
    if (display != EGL_NO_DISPLAY)
        eglTerminate(display);
    return PIP_ERR_STATE;
}

int pip_renderer_draw_i420(struct pip_renderer *renderer,
                           const struct pip_i420_frame *frame)
{
    static const GLfloat vertices[] = {
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
    };
    int result;

    if (!renderer || !frame || !renderer->egl_display || !renderer->gl_program ||
        !frame->width || !frame->height || (frame->width & 1) || (frame->height & 1) ||
        frame->matrix > PIP_YUV_BT709 || frame->range > PIP_YUV_LIMITED_RANGE)
        return PIP_ERR_ARGUMENT;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    result = upload_plane(renderer->gl_texture_y, 0, frame->y, frame->width,
                          frame->height, frame->y_pitch);
    if (result != PIP_OK)
        return result;
    result = upload_plane(renderer->gl_texture_u, 1, frame->u, frame->width / 2,
                          frame->height / 2, frame->chroma_pitch);
    if (result != PIP_OK)
        return result;
    result = upload_plane(renderer->gl_texture_v, 2, frame->v, frame->width / 2,
                          frame->height / 2, frame->chroma_pitch);
    if (result != PIP_OK)
        return result;
    glUseProgram(renderer->gl_program);
    glUniform1i(glGetUniformLocation(renderer->gl_program, "u_y"), 0);
    glUniform1i(glGetUniformLocation(renderer->gl_program, "u_u"), 1);
    glUniform1i(glGetUniformLocation(renderer->gl_program, "u_v"), 2);
    set_colour_conversion(renderer->gl_program, frame->matrix, frame->range);
    glViewport(0, 0, renderer->width, renderer->height);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), vertices);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), vertices + 2);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (glGetError() != GL_NO_ERROR)
        return PIP_ERR_STATE;
    return eglSwapBuffers(renderer->egl_display, renderer->egl_surface) ? PIP_OK :
        egl_error("eglSwapBuffers");
}

void pip_renderer_egl_close(struct pip_renderer *renderer)
{
    EGLDisplay display;

    if (!renderer || !renderer->egl_display)
        return;
    display = renderer->egl_display;
    eglMakeCurrent(display, renderer->egl_surface, renderer->egl_surface,
                   renderer->egl_context);
    /* The objects must be deleted while their context is current. */
    if (renderer->gl_texture_y) glDeleteTextures(1, &renderer->gl_texture_y);
    if (renderer->gl_texture_u) glDeleteTextures(1, &renderer->gl_texture_u);
    if (renderer->gl_texture_v) glDeleteTextures(1, &renderer->gl_texture_v);
    if (renderer->gl_program) glDeleteProgram(renderer->gl_program);
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, renderer->egl_context);
    eglDestroySurface(display, renderer->egl_surface);
    eglTerminate(display);
    renderer->egl_display = NULL;
    renderer->egl_surface = NULL;
    renderer->egl_context = NULL;
    renderer->gl_program = 0;
    renderer->gl_texture_y = 0;
    renderer->gl_texture_u = 0;
    renderer->gl_texture_v = 0;
}

/* Host-only pbuffer test using the same shaders and plane upload path. */
int pip_renderer_egl_offline_self_test(void)
{
    static const GLfloat vertices[] = {
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
    };
    /* Deliberately padded pitches exercise the controlled packing path. */
    static const uint8_t y[] = {64, 64, 7, 64, 64, 7};
    static const uint8_t u[] = {128, 7};
    static const uint8_t v[] = {128, 7};
    EGLint config_attributes[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                                   EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                                   EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                                   EGL_BLUE_SIZE, 8, EGL_NONE };
    EGLint pbuffer_attributes[] = { EGL_WIDTH, 2, EGL_HEIGHT, 2, EGL_NONE };
    EGLint context_attributes[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    EGLConfig config;
    EGLint count;
    GLuint program = 0;
    GLuint textures[3] = {0, 0, 0};
    uint8_t rgba[4] = {0, 0, 0, 0};
    int result = PIP_ERR_STATE;

    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL)) {
        result = PIP_ERR_UNAVAILABLE;
        goto done;
    }
    if (!eglChooseConfig(display, config_attributes, &config, 1, &count) || count != 1)
        goto done;
    surface = eglCreatePbufferSurface(display, config, pbuffer_attributes);
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attributes);
    if (surface == EGL_NO_SURFACE || context == EGL_NO_CONTEXT ||
        !eglMakeCurrent(display, surface, surface, context))
        goto done;
    program = build_program();
    if (!program)
        goto done;
    glGenTextures(3, textures);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (upload_plane(textures[0], 0, y, 2, 2, 3) != PIP_OK ||
        upload_plane(textures[1], 1, u, 1, 1, 2) != PIP_OK ||
        upload_plane(textures[2], 2, v, 1, 1, 2) != PIP_OK)
        goto done;
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "u_y"), 0);
    glUniform1i(glGetUniformLocation(program, "u_u"), 1);
    glUniform1i(glGetUniformLocation(program, "u_v"), 2);
    set_colour_conversion(program, PIP_YUV_BT601, PIP_YUV_FULL_RANGE);
    glViewport(0, 0, 2, 2);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), vertices);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), vertices + 2);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    if (glGetError() == GL_NO_ERROR && rgba[0] >= 62 && rgba[0] <= 66 &&
        rgba[1] >= 62 && rgba[1] <= 66 && rgba[2] >= 62 && rgba[2] <= 66)
        result = PIP_OK;

done:
    /* GL objects are valid only while this context is current. */
    if (textures[0] || textures[1] || textures[2]) glDeleteTextures(3, textures);
    if (program) glDeleteProgram(program);
    if (display != EGL_NO_DISPLAY)
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
    if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
    if (display != EGL_NO_DISPLAY) eglTerminate(display);
    return result;
}
