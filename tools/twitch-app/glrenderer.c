/*
 * GLES2-backed SDL_Renderer implementation for the CHiQ TV build.
 *
 * The launcher keeps calling the SDL render and texture API; on the TV
 * target glshim.h routes those calls here. Rendering happens into a canvas
 * texture (FBO) in the EGL/GLES2 context owned by display.c; display.c then
 * composites that texture to the DirectFB window with its effect shader.
 *
 * Conventions:
 *  - All SDL-facing coordinates are logical; they are multiplied by the
 *    renderer scale before reaching GL (same as upstream SDL does).
 *  - Texture targets use the "v = 0 is top" convention, matching SDL
 *    surfaces, so cached panels and the canvas sample correctly.
 */
#include "glshim.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

#define GL_PI 3.14159265358979323846

typedef struct GLTex {
    GLuint tex;
    GLuint fbo;
    int w, h;
    bool target;
    Uint32 format;
    Uint8 *pix;          /* staging buffer, w*h*4 bytes RGBA, NULL for targets */
    bool dirty;
    SDL_BlendMode blend;
    Uint8 cm_r, cm_g, cm_b, am;
    SDL_ScaleMode scale_mode;
} GLTex;

typedef struct {
    float x, y, u, v, r, g, b, a;
} GLVtx;

typedef struct {
    int out_w, out_h;              /* canvas physical size */
    int logical_w, logical_h;
    float scale_x, scale_y;
    SDL_FRect viewport;            /* physical pixels, top-left origin */
    SDL_FRect clip_rect;           /* physical pixels, top-left origin */
    SDL_bool clipping;
    Uint8 dc_r, dc_g, dc_b, dc_a;
    SDL_BlendMode blend_mode;
    GLTex *target;                 /* NULL means the canvas */
    GLTex *canvas;
    /* SetRenderTarget backups */
    SDL_FRect vp_b, clip_b;
    SDL_bool clip_en_b;
    float sx_b, sy_b;
    int lw_b, lh_b;
    /* GL state */
    GLuint program;
    GLint u_res, u_yflip, u_tex, u_tint, u_use_tex;
    GLint a_pos, a_uv, a_col;
    bool ready;
} GLR;

static GLVtx *vtx_pool;
static size_t vtx_cap;

/* Scratch vertex buffer: every caller consumes its vertices synchronously
 * inside the same API call, so the pool base is always a valid destination. */
static GLVtx *vtx_reserve(size_t n) {
    if (n > vtx_cap) {
        size_t cap = vtx_cap ? vtx_cap : 4096;
        while (cap < n) cap *= 2;
        GLVtx *p = realloc(vtx_pool, cap * sizeof(GLVtx));
        if (!p) return NULL;
        vtx_pool = p;
        vtx_cap = cap;
    }
    return vtx_pool;
}

static const char *VERT_SRC =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec4 a_col;\n"
    "uniform vec2 u_res;\n"
    "uniform float u_yflip;\n"
    "varying vec2 v_uv;\n"
    "varying vec4 v_col;\n"
    "void main(){\n"
    "  vec2 p = a_pos / u_res;\n"
    "  gl_Position = vec4(p.x*2.0-1.0, u_yflip*(1.0-2.0*p.y), 0.0, 1.0);\n"
    "  v_uv = a_uv;\n"
    "  v_col = a_col;\n"
    "  gl_PointSize = 1.0;\n"
    "}\n";

static const char *FRAG_SRC =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "varying vec4 v_col;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec4 u_tint;\n"
    "uniform float u_use_tex;\n"
    "void main(){\n"
    "  vec4 c = u_use_tex > 0.5 ? texture2D(u_tex, v_uv) : vec4(1.0);\n"
    "  gl_FragColor = c * v_col * u_tint;\n"
    "}\n";

static bool compile_shader(GLenum type, const char *src, GLuint program) {
    GLuint id = glCreateShader(type);
    glShaderSource(id, 1, &src, NULL);
    glCompileShader(id);
    GLint ok = 0;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (ok) glAttachShader(program, id);
    else {
        char log[512] = {0};
        glGetShaderInfoLog(id, sizeof log, NULL, log);
        fprintf(stderr, "pso-gl shader: %s\n", log);
    }
    glDeleteShader(id);
    return ok != 0;
}

static bool make_program(GLR *g) {
    g->program = glCreateProgram();
    if (!compile_shader(GL_VERTEX_SHADER, VERT_SRC, g->program) ||
        !compile_shader(GL_FRAGMENT_SHADER, FRAG_SRC, g->program))
        return false;
    glBindAttribLocation(g->program, 0, "a_pos");
    glBindAttribLocation(g->program, 1, "a_uv");
    glBindAttribLocation(g->program, 2, "a_col");
    glLinkProgram(g->program);
    GLint linked = 0;
    glGetProgramiv(g->program, GL_LINK_STATUS, &linked);
    if (!linked) return false;
    g->u_res = glGetUniformLocation(g->program, "u_res");
    g->u_yflip = glGetUniformLocation(g->program, "u_yflip");
    g->u_tex = glGetUniformLocation(g->program, "u_tex");
    g->u_tint = glGetUniformLocation(g->program, "u_tint");
    g->u_use_tex = glGetUniformLocation(g->program, "u_use_tex");
    g->a_pos = glGetAttribLocation(g->program, "a_pos");
    g->a_uv = glGetAttribLocation(g->program, "a_uv");
    g->a_col = glGetAttribLocation(g->program, "a_col");
    glUseProgram(g->program);
    glUniform1i(g->u_tex, 0);
    return true;
}

static GLTex *tex_new(GLR *g, int w, int h, bool target, Uint32 format) {
    if (w < 1 || h < 1) return NULL;
    GLTex *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->w = w;
    t->h = h;
    t->target = target;
    t->format = format;
    t->blend = SDL_BLENDMODE_BLEND;
    t->cm_r = t->cm_g = t->cm_b = 255;
    t->am = 255;
    t->scale_mode = SDL_ScaleModeLinear;
    glGenTextures(1, &t->tex);
    glBindTexture(GL_TEXTURE_2D, t->tex);
    /* Intermediate textures (glyphs, icons) sample NEAREST: the only
       bilinear resample left is the final composite pass over the
       canvas, which avoids double-filtering blur. The canvas itself
       (target) stays LINEAR because the composite samples it. */
    GLenum filt = target ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (target) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glGenFramebuffers(1, &t->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
        GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            fprintf(stderr, "pso-gl: FBO incomplete 0x%x\n", status);
            glDeleteFramebuffers(1, &t->fbo);
            glDeleteTextures(1, &t->tex);
            free(t);
            return NULL;
        }
    } else {
        t->pix = calloc((size_t)w * h * 4, 1);
        if (!t->pix) {
            glDeleteTextures(1, &t->tex);
            free(t);
            return NULL;
        }
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    }
    (void)g;
    return t;
}

static void tex_upload(GLTex *t, int x, int y, int w, int h) {
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                    t->pix + ((size_t)y * t->w + x) * 4);
    t->dirty = false;
}

static void tex_free(GLTex *t) {
    if (!t) return;
    if (t->fbo) glDeleteFramebuffers(1, &t->fbo);
    if (t->tex) glDeleteTextures(1, &t->tex);
    free(t->pix);
    free(t);
}

/* ---- renderer state ---- */

static GLR *glr(SDL_Renderer *r) { return (GLR *)r; }

static int phys_w(const GLR *g) { return g->target ? g->target->w : g->canvas->w; }
static int phys_h(const GLR *g) { return g->target ? g->target->h : g->canvas->h; }

static void apply_viewport_clip(GLR *g) {
    /* All SDL-side targets are FBO textures with v=0 at top, so the stored
     * top-left-origin physical rects map directly onto GL window coords. */
    int w = phys_w(g), h = phys_h(g);
    SDL_FRect vp = g->viewport;
    if (vp.w <= 0 || vp.h <= 0) { vp.x = 0; vp.y = 0; vp.w = w; vp.h = h; }
    glViewport((GLint)vp.x, (GLint)vp.y, (GLsizei)vp.w, (GLsizei)vp.h);
    if (g->clipping) {
        SDL_FRect c = g->clip_rect;
        glEnable(GL_SCISSOR_TEST);
        glScissor((GLint)c.x, (GLint)c.y, (GLsizei)c.w, (GLsizei)c.h);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    (void)h;
}

static void apply_blend(SDL_BlendMode mode) {
    switch (mode) {
    case SDL_BLENDMODE_NONE:
        glDisable(GL_BLEND);
        break;
    case SDL_BLENDMODE_BLEND:
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
                            GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    case SDL_BLENDMODE_ADD:
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        break;
    case SDL_BLENDMODE_MOD:
        glEnable(GL_BLEND);
        glBlendFunc(GL_ZERO, GL_SRC_COLOR);
        break;
    case SDL_BLENDMODE_MUL:
        glEnable(GL_BLEND);
        glBlendFunc(GL_DST_COLOR, GL_ONE);
        break;
    default:
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        break;
    }
}

static void bind_target(GLR *g) {
    GLTex *t = g->target ? g->target : g->canvas;
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
}

/* Draw `count` vertices (already in physical pixels) with the shared program. */
static void draw_vertices(GLR *g, GLenum mode, const GLVtx *verts, int count,
                          bool use_tex, float tr, float tg, float tb, float ta,
                          SDL_BlendMode blend) {
    if (count <= 0) return;
    bind_target(g);
    apply_viewport_clip(g);
    apply_blend(blend);
    glUseProgram(g->program);
    glUniform2f(g->u_res, (float)phys_w(g), (float)phys_h(g));
    glUniform1f(g->u_yflip, -1.0f); /* FBO targets: v=0 is top */
    glUniform4f(g->u_tint, tr, tg, tb, ta);
    glUniform1f(g->u_use_tex, use_tex ? 1.0f : 0.0f);
    glEnableVertexAttribArray(g->a_pos);
    glEnableVertexAttribArray(g->a_uv);
    glEnableVertexAttribArray(g->a_col);
    glVertexAttribPointer(g->a_pos, 2, GL_FLOAT, GL_FALSE, sizeof(GLVtx), verts);
    glVertexAttribPointer(g->a_uv, 2, GL_FLOAT, GL_FALSE, sizeof(GLVtx), (const GLubyte *)verts + 8);
    glVertexAttribPointer(g->a_col, 4, GL_FLOAT, GL_FALSE, sizeof(GLVtx), (const GLubyte *)verts + 16);
    glDrawArrays(mode, 0, count);
    glDisableVertexAttribArray(g->a_pos);
    glDisableVertexAttribArray(g->a_uv);
    glDisableVertexAttribArray(g->a_col);
}

/* Texture binding must happen outside draw_vertices; keep a small wrapper. */
static void draw_tex(GLR *g, GLenum mode, const GLVtx *verts, int count, GLTex *tex,
                     float tr, float tg, float tb, float ta, SDL_BlendMode blend) {
    if (count <= 0) return;
    bind_target(g);
    glBindTexture(GL_TEXTURE_2D, tex ? tex->tex : 0);
    draw_vertices(g, mode, verts, count, tex != NULL, tr, tg, tb, ta, blend);
}

/* ---- vertex builders ---- */

static void push_quad(GLVtx *v, float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1) {
    v[0] = (GLVtx){x, y, u0, v0, 1, 1, 1, 1};
    v[1] = (GLVtx){x + w, y, u1, v0, 1, 1, 1, 1};
    v[2] = (GLVtx){x, y + h, u0, v1, 1, 1, 1, 1};
    v[3] = (GLVtx){x + w, y + h, u1, v1, 1, 1, 1, 1};
}

static float sx(GLR *g, float v) { return v * g->scale_x; }
static float sy(GLR *g, float v) { return v * g->scale_y; }

/* ---- lifecycle ---- */

SDL_Renderer *pso_gl_renderer_create(int width, int height) {
    GLR *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->out_w = width;
    g->out_h = height;
    g->logical_w = width;
    g->logical_h = height;
    g->scale_x = g->scale_y = 1.0f;
    g->viewport.w = width;
    g->viewport.h = height;
    g->dc_r = g->dc_g = g->dc_b = 255;
    g->dc_a = 255;
    g->blend_mode = SDL_BLENDMODE_BLEND;
    if (!make_program(g)) { free(g); return NULL; }
    g->ready = true;
    g->canvas = tex_new(g, width, height, true, SDL_PIXELFORMAT_RGBA8888);
    if (!g->canvas) { glDeleteProgram(g->program); free(g); return NULL; }
    return (SDL_Renderer *)g;
}

void pso_gl_renderer_destroy(SDL_Renderer *r) {
    GLR *g = glr(r);
    if (!g) return;
    if (g->canvas) tex_free(g->canvas);
    if (g->program) glDeleteProgram(g->program);
    free(vtx_pool);
    vtx_pool = NULL;
    vtx_cap = 0;
    free(g);
}

GLuint pso_gl_canvas_texture(SDL_Renderer *r) {
    GLR *g = glr(r);
    return g && g->canvas ? g->canvas->tex : 0;
}

/* Debug helper: read back the canvas FBO into a PPM (top-left origin,
 * rows flipped to match screen order). */
void pso_gl_dump_canvas(SDL_Renderer *r, const char *path) {
    GLR *g = glr(r);
    if (!g || !g->canvas) return;
    GLTex *c = g->canvas;
    glBindFramebuffer(GL_FRAMEBUFFER, c->fbo);
    glViewport(0, 0, c->w, c->h);
    unsigned char *px = malloc((size_t)c->w * c->h * 4);
    if (!px) { glBindFramebuffer(GL_FRAMEBUFFER, 0); return; }
    glReadPixels(0, 0, c->w, c->h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    FILE *f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", c->w, c->h);
        for (int y = c->h - 1; y >= 0; y--)
            for (int x = 0; x < c->w; x++) {
                unsigned char *p = px + ((size_t)y * c->w + x) * 4;
                fputc(p[0], f); fputc(p[1], f); fputc(p[2], f);
            }
        fclose(f);
    }
    free(px);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* ---- state API ---- */

int pso_gl_set_logical_size(SDL_Renderer *r, int w, int h) {
    GLR *g = glr(r);
    if (!w || !h) { g->logical_w = g->logical_h = 0; g->scale_x = g->scale_y = 1.0f; return 0; }
    int tw = phys_w(g), th = phys_h(g);
    float scale = fminf((float)tw / w, (float)th / h);
    /* letterbox, matching SDL default */
    g->logical_w = w;
    g->logical_h = h;
    g->scale_x = g->scale_y = scale;
    int vw = (int)floorf(w * scale), vh = (int)floorf(h * scale);
    g->viewport.x = (tw - vw) / 2.0;
    g->viewport.y = (th - vh) / 2.0;
    g->viewport.w = vw;
    g->viewport.h = vh;
    return 0;
}

void pso_gl_get_logical_size(SDL_Renderer *r, int *w, int *h) {
    GLR *g = glr(r);
    if (w) *w = g->logical_w;
    if (h) *h = g->logical_h;
}

int pso_gl_set_scale(SDL_Renderer *r, float sxv, float syv) {
    GLR *g = glr(r);
    g->scale_x = sxv;
    g->scale_y = syv;
    return 0;
}

void pso_gl_get_scale(SDL_Renderer *r, float *sxv, float *syv) {
    GLR *g = glr(r);
    if (sxv) *sxv = g->scale_x;
    if (syv) *syv = g->scale_y;
}

int pso_gl_set_viewport(SDL_Renderer *r, const SDL_Rect *rect) {
    GLR *g = glr(r);
    if (rect) {
        g->viewport.x = rect->x * g->scale_x;
        g->viewport.y = rect->y * g->scale_y;
        g->viewport.w = rect->w * g->scale_x;
        g->viewport.h = rect->h * g->scale_y;
    } else {
        g->viewport.x = g->viewport.y = 0;
        g->viewport.w = phys_w(g);
        g->viewport.h = phys_h(g);
    }
    return 0;
}

void pso_gl_get_viewport(SDL_Renderer *r, SDL_Rect *rect) {
    GLR *g = glr(r);
    if (rect) {
        rect->x = (int)floorf(g->viewport.x / g->scale_x);
        rect->y = (int)floorf(g->viewport.y / g->scale_y);
        rect->w = (int)floorf(g->viewport.w / g->scale_x);
        rect->h = (int)floorf(g->viewport.h / g->scale_y);
    }
}

int pso_gl_set_clip_rect(SDL_Renderer *r, const SDL_Rect *rect) {
    GLR *g = glr(r);
    if (rect) {
        g->clipping = SDL_TRUE;
        g->clip_rect.x = rect->x * g->scale_x;
        g->clip_rect.y = rect->y * g->scale_y;
        g->clip_rect.w = rect->w * g->scale_x;
        g->clip_rect.h = rect->h * g->scale_y;
    } else {
        g->clipping = SDL_FALSE;
    }
    return 0;
}

void pso_gl_get_clip_rect(SDL_Renderer *r, SDL_Rect *rect) {
    GLR *g = glr(r);
    if (rect) {
        rect->x = (int)floorf(g->clip_rect.x / g->scale_x);
        rect->y = (int)floorf(g->clip_rect.y / g->scale_y);
        rect->w = (int)floorf(g->clip_rect.w / g->scale_x);
        rect->h = (int)floorf(g->clip_rect.h / g->scale_y);
    }
}

SDL_bool pso_gl_is_clip_enabled(SDL_Renderer *r) { return glr(r)->clipping; }

int pso_gl_get_output_size(SDL_Renderer *r, int *w, int *h) {
    GLR *g = glr(r);
    if (w) *w = g->out_w;
    if (h) *h = g->out_h;
    return 0;
}

int pso_gl_set_draw_color(SDL_Renderer *r, Uint8 red, Uint8 green, Uint8 blue, Uint8 alpha) {
    GLR *g = glr(r);
    g->dc_r = red; g->dc_g = green; g->dc_b = blue; g->dc_a = alpha;
    return 0;
}

int pso_gl_get_draw_color(SDL_Renderer *r, Uint8 *red, Uint8 *green, Uint8 *blue, Uint8 *alpha) {
    GLR *g = glr(r);
    if (red) *red = g->dc_r;
    if (green) *green = g->dc_g;
    if (blue) *blue = g->dc_b;
    if (alpha) *alpha = g->dc_a;
    return 0;
}

int pso_gl_set_draw_blend_mode(SDL_Renderer *r, SDL_BlendMode mode) {
    glr(r)->blend_mode = mode;
    return 0;
}

int pso_gl_get_draw_blend_mode(SDL_Renderer *r, SDL_BlendMode *mode) {
    *mode = glr(r)->blend_mode;
    return 0;
}

int pso_gl_clear(SDL_Renderer *r) {
    GLR *g = glr(r);
    bind_target(g);
    apply_viewport_clip(g);
    glClearColor(g->dc_r / 255.f, g->dc_g / 255.f, g->dc_b / 255.f, g->dc_a / 255.f);
    glClear(GL_COLOR_BUFFER_BIT);
    return 0;
}

int pso_gl_present(SDL_Renderer *r) {
    (void)r;
    glFlush();
    return 0;
}

int pso_gl_flush(SDL_Renderer *r) {
    (void)r;
    glFlush();
    return 0;
}

int pso_gl_set_render_target(SDL_Renderer *r, SDL_Texture *texture) {
    GLR *g = glr(r);
    GLTex *t = (GLTex *)texture;
    if (!g->target && t) {
        g->vp_b = g->viewport; g->clip_b = g->clip_rect;
        g->clip_en_b = g->clipping;
        g->sx_b = g->scale_x; g->sy_b = g->scale_y;
        g->lw_b = g->logical_w; g->lh_b = g->logical_h;
    }
    g->target = t;
    if (t) {
        g->viewport.x = g->viewport.y = 0;
        g->viewport.w = t->w;
        g->viewport.h = t->h;
        g->clip_rect.x = g->clip_rect.y = g->clip_rect.w = g->clip_rect.h = 0;
        g->clipping = SDL_FALSE;
        g->scale_x = g->scale_y = 1.0f;
        g->logical_w = t->w;
        g->logical_h = t->h;
    } else {
        g->viewport = g->vp_b; g->clip_rect = g->clip_b;
        g->clipping = g->clip_en_b;
        g->scale_x = g->sx_b; g->scale_y = g->sy_b;
        g->logical_w = g->lw_b; g->logical_h = g->lh_b;
    }
    return 0;
}

SDL_Texture *pso_gl_get_render_target(SDL_Renderer *r) { return (SDL_Texture *)glr(r)->target; }

SDL_bool pso_gl_target_supported(SDL_Renderer *r) { (void)r; return SDL_TRUE; }

int pso_gl_get_renderer_info(SDL_Renderer *r, SDL_RendererInfo *info) {
    (void)r;
    if (!info) return -1;
    memset(info, 0, sizeof *info);
    info->name = "CHiQ GLES2";
    info->flags = SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE;
    info->num_texture_formats = 0;
    return 0;
}

void pso_gl_destroy_renderer(SDL_Renderer *r) { pso_gl_renderer_destroy(r); }

/* ---- textures ---- */

static bool format_is_rgba32(Uint32 format) {
    return format == SDL_PIXELFORMAT_RGBA32 || format == SDL_PIXELFORMAT_ABGR8888;
}

SDL_Texture *pso_gl_create_texture(SDL_Renderer *r, Uint32 format, SDL_TextureAccess access, int w, int h) {
    (void)r;
    bool target = access == SDL_TEXTUREACCESS_TARGET;
    GLTex *t = tex_new(NULL, w, h, target, format);
    if (!t) return NULL;
    return (SDL_Texture *)t;
}

static void surface_to_pix(SDL_Surface *s, Uint8 *dst) {
    /* Convert any surface to tightly packed RGBA bytes. */
    SDL_Surface *conv = NULL;
    if (s->format->format != SDL_PIXELFORMAT_RGBA32) {
        SDL_PixelFormat *fmt = SDL_AllocFormat(SDL_PIXELFORMAT_RGBA32);
        if (fmt) conv = SDL_ConvertSurface(s, fmt, 0);
        if (fmt) SDL_FreeFormat(fmt);
        if (!conv) return;
        s = conv;
    }
    if (SDL_MUSTLOCK(s)) SDL_LockSurface(s);
    Uint8 *src = s->pixels;
    for (int y = 0; y < s->h; y++) {
        memcpy(dst + (size_t)y * s->w * 4, src, (size_t)s->w * 4);
        src += s->pitch;
    }
    if (SDL_MUSTLOCK(s)) SDL_UnlockSurface(s);
    if (conv) SDL_FreeSurface(conv);
}

SDL_Texture *pso_gl_create_texture_from_surface(SDL_Renderer *r, SDL_Surface *surface) {
    (void)r;
    if (!surface) return NULL;
    GLTex *t = tex_new(NULL, surface->w, surface->h, false, surface->format->format);
    if (!t) return NULL;
    surface_to_pix(surface, t->pix);
    tex_upload(t, 0, 0, t->w, t->h);
    return (SDL_Texture *)t;
}

int pso_gl_update_texture(SDL_Texture *texture, const SDL_Rect *rect, const void *pixels, int pitch) {
    GLTex *t = (GLTex *)texture;
    if (!t || t->target || !pixels) return SDL_SetError("Invalid texture");
    if (!rect) rect = &(SDL_Rect){0, 0, t->w, t->h};
    /* Stage pixels as RGBA. Source is expected to be RGBA32-compatible
     * (bytes R,G,B,A); other formats go through a conversion surface. */
    SDL_Surface *src = SDL_CreateRGBSurfaceWithFormatFrom((void *)pixels, rect->w, rect->h,
                                                          32, pitch, SDL_PIXELFORMAT_RGBA32);
    if (!src) return -1;
    Uint8 *tmp = malloc((size_t)rect->w * rect->h * 4);
    if (!tmp) { SDL_FreeSurface(src); return -1; }
    surface_to_pix(src, tmp);
    SDL_FreeSurface(src);
    for (int y = 0; y < rect->h; y++)
        memcpy(t->pix + ((size_t)(rect->y + y) * t->w + rect->x) * 4,
               tmp + (size_t)y * rect->w * 4, (size_t)rect->w * 4);
    free(tmp);
    tex_upload(t, rect->x, rect->y, rect->w, rect->h);
    return 0;
}

int pso_gl_lock_texture(SDL_Texture *texture, const SDL_Rect *rect, void **pixels, int *pitch) {
    GLTex *t = (GLTex *)texture;
    if (!t || t->target || !pixels || !pitch) return SDL_SetError("Invalid texture");
    SDL_Rect r = {0, 0, t->w, t->h};
    if (rect) r = *rect;
    *pixels = t->pix + ((size_t)r.y * t->w + r.x) * 4;
    *pitch = t->w * 4;
    t->dirty = true;
    (void)pitch;
    return 0;
}

void pso_gl_unlock_texture(SDL_Texture *texture) {
    GLTex *t = (GLTex *)texture;
    if (t && !t->target && t->dirty) tex_upload(t, 0, 0, t->w, t->h);
}

void pso_gl_destroy_texture(SDL_Texture *texture) { tex_free((GLTex *)texture); }

int pso_gl_query_texture(SDL_Texture *texture, Uint32 *format, int *access, int *w, int *h) {
    GLTex *t = (GLTex *)texture;
    if (!t) return SDL_SetError("Invalid texture");
    if (format) *format = t->format;
    if (access) *access = t->target ? SDL_TEXTUREACCESS_TARGET : SDL_TEXTUREACCESS_STATIC;
    if (w) *w = t->w;
    if (h) *h = t->h;
    return 0;
}

int pso_gl_set_texture_color_mod(SDL_Texture *texture, Uint8 r, Uint8 g, Uint8 b) {
    GLTex *t = (GLTex *)texture;
    if (!t) return -1;
    t->cm_r = r; t->cm_g = g; t->cm_b = b;
    return 0;
}

int pso_gl_get_texture_color_mod(SDL_Texture *texture, Uint8 *r, Uint8 *g, Uint8 *b) {
    GLTex *t = (GLTex *)texture;
    if (!t) return -1;
    if (r) *r = t->cm_r;
    if (g) *g = t->cm_g;
    if (b) *b = t->cm_b;
    return 0;
}

int pso_gl_set_texture_alpha_mod(SDL_Texture *texture, Uint8 a) {
    GLTex *t = (GLTex *)texture;
    if (!t) return -1;
    t->am = a;
    return 0;
}

int pso_gl_get_texture_alpha_mod(SDL_Texture *texture, Uint8 *a) {
    GLTex *t = (GLTex *)texture;
    if (!t) return -1;
    if (a) *a = t->am;
    return 0;
}

int pso_gl_set_texture_blend_mode(SDL_Texture *texture, SDL_BlendMode mode) {
    GLTex *t = (GLTex *)texture;
    if (!t) return -1;
    t->blend = mode;
    return 0;
}

int pso_gl_get_texture_blend_mode(SDL_Texture *texture, SDL_BlendMode *mode) {
    GLTex *t = (GLTex *)texture;
    if (!t) return -1;
    *mode = t->blend;
    return 0;
}

int pso_gl_set_texture_scale_mode(SDL_Texture *texture, SDL_ScaleMode mode) {
    GLTex *t = (GLTex *)texture;
    if (!t) return -1;
    t->scale_mode = mode;
    glBindTexture(GL_TEXTURE_2D, t->tex);
    GLint filt = mode == SDL_ScaleModeNearest ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
    return 0;
}

int pso_gl_get_texture_scale_mode(SDL_Texture *texture, SDL_ScaleMode *mode) {
    GLTex *t = (GLTex *)texture;
    if (!t) return -1;
    *mode = t->scale_mode;
    return 0;
}

/* ---- drawing ---- */

static void tint_of(GLTex *t, float *tr, float *tg, float *tb, float *ta) {
    if (t) {
        *tr = t->cm_r / 255.f; *tg = t->cm_g / 255.f;
        *tb = t->cm_b / 255.f; *ta = t->am / 255.f;
    } else {
        *tr = *tg = *tb = *ta = 1.f;
    }
}

int pso_gl_copy(SDL_Renderer *r, SDL_Texture *texture, const SDL_Rect *srcrect, const SDL_Rect *dstrect) {
    GLR *g = glr(r);
    GLTex *t = (GLTex *)texture;
    if (!t) return SDL_SetError("Invalid texture");
    SDL_Rect src = {0, 0, t->w, t->h};
    if (srcrect) src = *srcrect;
    SDL_Rect dst = {0, 0, t->w, t->h};
    if (dstrect) dst = *dstrect;
    float x = sx(g, dst.x), y = sy(g, dst.y);
    float w = sx(g, dst.w), h = sy(g, dst.h);
    float u0 = (float)src.x / t->w, v0 = (float)src.y / t->h;
    float u1 = (float)(src.x + src.w) / t->w, v1 = (float)(src.y + src.h) / t->h;
    GLVtx *v = vtx_reserve(4);
    if (!v) return -1;
    push_quad(v, x, y, w, h, u0, v0, u1, v1);
    float tr, tg, tb, ta;
    tint_of(t, &tr, &tg, &tb, &ta);
    draw_tex(g, GL_TRIANGLE_STRIP, v, 4, t, tr, tg, tb, ta, t->blend);
    return 0;
}

int pso_gl_copy_ex(SDL_Renderer *r, SDL_Texture *texture, const SDL_Rect *srcrect,
                   const SDL_FRect *dstrect, double angle, const SDL_FPoint *center,
                   SDL_RendererFlip flip) {
    GLR *g = glr(r);
    GLTex *t = (GLTex *)texture;
    if (!t || !dstrect) return SDL_SetError("Invalid texture");
    float scale_x = 1.0f, scale_y = 1.0f;
    SDL_Rect src = {0, 0, t->w, t->h};
    if (srcrect) src = *srcrect;
    /* Destination in logical coords, scaled to physical. */
    float dw = dstrect->w * scale_x * g->scale_x;
    float dh = dstrect->h * scale_y * g->scale_y;
    float cx = dstrect->x * g->scale_x + (center ? center->x * g->scale_x : dw / 2.f);
    float cy = dstrect->y * g->scale_y + (center ? center->y * g->scale_y : dh / 2.f);
    double rad = angle * GL_PI / 180.0;
    double cs = cos(rad), sn = sin(rad);
    float u0 = (float)src.x / t->w, v0 = (float)src.y / t->h;
    float u1 = (float)(src.x + src.w) / t->w, v1 = (float)(src.y + src.h) / t->h;
    if (flip & SDL_FLIP_HORIZONTAL) { float tmp = u0; u0 = u1; u1 = tmp; }
    if (flip & SDL_FLIP_VERTICAL) { float tmp = v0; v0 = v1; v1 = tmp; }
    /* corners relative to center, counter-clockwise from top-left */
    float lx[4] = {-dw / 2, dw / 2, -dw / 2, dw / 2};
    float ly[4] = {-dh / 2, -dh / 2, dh / 2, dh / 2};
    float uu[4] = {u0, u1, u0, u1};
    float vv[4] = {v0, v0, v1, v1};
    GLVtx *v = vtx_reserve(4);
    if (!v) return -1;
    for (int i = 0; i < 4; i++) {
        float rx = (float)(lx[i] * cs - ly[i] * sn);
        float ry = (float)(lx[i] * sn + ly[i] * cs);
        v[i] = (GLVtx){cx + rx, cy + ry, uu[i], vv[i], 1, 1, 1, 1};
    }
    float tr, tg, tb, ta;
    tint_of(t, &tr, &tg, &tb, &ta);
    draw_tex(g, GL_TRIANGLE_STRIP, v, 4, t, tr, tg, tb, ta, t->blend);
    return 0;
}

int pso_gl_fill_rect(SDL_Renderer *r, const SDL_Rect *rect) {
    GLR *g = glr(r);
    if (!rect || rect->w <= 0 || rect->h <= 0) return 0;
    float x = sx(g, rect->x), y = sy(g, rect->y);
    float w = sx(g, rect->w), h = sy(g, rect->h);
    GLVtx *v = vtx_reserve(4);
    if (!v) return -1;
    push_quad(v, x, y, w, h, 0, 0, 0, 0);
    draw_vertices(g, GL_TRIANGLE_STRIP, v, 4, false,
                  g->dc_r / 255.f, g->dc_g / 255.f, g->dc_b / 255.f, g->dc_a / 255.f,
                  g->blend_mode);
    return 0;
}

int pso_gl_fill_rects(SDL_Renderer *r, const SDL_Rect *rects, int count) {
    GLR *g = glr(r);
    if (!rects || count <= 0) return 0;
    GLVtx *v = vtx_reserve((size_t)count * 4);
    if (!v) return -1;
    for (int i = 0; i < count; i++) {
        const SDL_Rect *rc = &rects[i];
        if (rc->w <= 0 || rc->h <= 0) continue;
        push_quad(v + i * 4, sx(g, rc->x), sy(g, rc->y), sx(g, rc->w), sy(g, rc->h), 0, 0, 0, 0);
    }
    /* TRIANGLE_STRIP per rect doesn't batch; draw each rect separately. */
    for (int i = 0; i < count; i++) {
        if (rects[i].w <= 0 || rects[i].h <= 0) continue;
        draw_vertices(g, GL_TRIANGLE_STRIP, v + i * 4, 4, false,
                      g->dc_r / 255.f, g->dc_g / 255.f, g->dc_b / 255.f, g->dc_a / 255.f,
                      g->blend_mode);
    }
    return 0;
}

static void push_point(GLVtx *v, float x, float y) {
    *v = (GLVtx){x, y, 0, 0, 1, 1, 1, 1};
}

int pso_gl_draw_point(SDL_Renderer *r, int x, int y) {
    GLR *g = glr(r);
    SDL_Point pt = {x, y};
    return pso_gl_draw_points(r, &pt, 1);
}

int pso_gl_draw_points(SDL_Renderer *r, const SDL_Point *points, int count) {
    GLR *g = glr(r);
    if (!points || count <= 0) return 0;
    GLVtx *v = vtx_reserve(count);
    if (!v) return -1;
    for (int i = 0; i < count; i++)
        push_point(v + i, sx(g, points[i].x), sy(g, points[i].y));
    draw_vertices(g, GL_POINTS, v, count, false,
                  g->dc_r / 255.f, g->dc_g / 255.f, g->dc_b / 255.f, g->dc_a / 255.f,
                  g->blend_mode);
    return 0;
}

int pso_gl_draw_line(SDL_Renderer *r, int x1, int y1, int x2, int y2) {
    SDL_Point pts[2] = {{x1, y1}, {x2, y2}};
    return pso_gl_draw_lines(r, pts, 2);
}

int pso_gl_draw_lines(SDL_Renderer *r, const SDL_Point *points, int count) {
    GLR *g = glr(r);
    if (!points || count < 2) return 0;
    GLVtx *v = vtx_reserve(count);
    if (!v) return -1;
    for (int i = 0; i < count; i++)
        push_point(v + i, sx(g, points[i].x), sy(g, points[i].y));
    draw_vertices(g, GL_LINE_STRIP, v, count, false,
                  g->dc_r / 255.f, g->dc_g / 255.f, g->dc_b / 255.f, g->dc_a / 255.f,
                  g->blend_mode);
    return 0;
}

int pso_gl_draw_rect(SDL_Renderer *r, const SDL_Rect *rect) {
    return pso_gl_draw_rects(r, rect, 1);
}

int pso_gl_draw_rects(SDL_Renderer *r, const SDL_Rect *rects, int count) {
    GLR *g = glr(r);
    if (!rects || count <= 0) return 0;
    for (int i = 0; i < count; i++) {
        const SDL_Rect *rc = &rects[i];
        if (rc->w <= 0 || rc->h <= 0) continue;
        SDL_Point pts[5] = {
            {rc->x, rc->y}, {rc->x + rc->w, rc->y},
            {rc->x + rc->w, rc->y + rc->h}, {rc->x, rc->y + rc->h},
            {rc->x, rc->y}
        };
        pso_gl_draw_lines(r, pts, 5);
    }
    return 0;
}

int pso_gl_geometry(SDL_Renderer *r, SDL_Texture *texture, const SDL_Vertex *vertices, int count,
                    const int *indices, int index_count) {
    GLR *g = glr(r);
    if (!vertices || count <= 0) return 0;
    GLTex *t = (GLTex *)texture;
    size_t nv = (size_t)(index_count > 0 ? index_count : count);
    GLVtx *v = vtx_reserve(nv);
    if (!v) return -1;
    for (int i = 0; i < nv; i++) {
        int vi = indices ? indices[i] : i;
        const SDL_Vertex *sv = &vertices[vi];
        v[i] = (GLVtx){sx(g, sv->position.x), sy(g, sv->position.y),
                       sv->tex_coord.x, sv->tex_coord.y,
                       sv->color.r / 255.f, sv->color.g / 255.f,
                       sv->color.b / 255.f, sv->color.a / 255.f};
    }
    float tr, tg, tb, ta;
    tint_of(t, &tr, &tg, &tb, &ta);
    /* per-vertex color carries the glyph color; texture mod still applies */
    draw_tex(g, GL_TRIANGLES, v, (int)nv, t, tr, tg, tb, ta,
             t ? t->blend : g->blend_mode);
    return 0;
}
