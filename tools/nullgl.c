/* A graphics chip that draws nothing and counts what it is asked: libEGL and libGLESv2 in one, for tools/play.c.
 *   LD_LIBRARY_PATH=build/nullgl build/play GAME.nds GAME.twp < script      (command `chip N`: what N frames ask of the chip, for each picture)
 * A chip that works in tiles begins a pass whenever another target is drawn to: it reads what the target held, unless that was cleared or given up, and
 * writes it out at the end, unless it is given up. "all" is a sum over everything it was sent, in order: two builds with the same one draw the same. The bytes are those of the plain formats; the chip packs some of it. */
#include <GLES3/gl32.h>
#include <EGL/egl.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { int w, h, px, n, good; } Img;              /* px: bytes a pixel, n: samples; good: holds something worth reading */
enum { MANY = 16384 };
static Img tex[MANY], rb[MANY];
static struct { Img *at[5]; } fbo[MANY];      /* colours 0 to 3, depth */
static GLuint names = 1, unit, bound[32][2], bound_rb, fb_draw, fb_read, prog;
static GLint on_buf[8];
static struct { GLuint f; int open, draws, tris, load, clear[5]; } pass;
static struct { double passes, draws, corners, programs, uniforms, binds, buf, bufs, up, ups, load, store, blits, blitpx, full, mips, states; } c;
static struct { int on, w, h; } cut;             /* the scissor */
static unsigned long long all = 1469598103934665603ull; static int row_length;
static void mix(const void *p, size_t n) { const unsigned char *q = p; for (; n >= 8; n -= 8, q += 8) { unsigned long long v; memcpy(&v, q, 8); all = (all ^ v) * 0x9E3779B97F4A7C15ull; all ^= all >> 29; } while (n--) all = (all ^ *q++) * 1099511628211ull; }
#define MIX(...) do { const double v_[] = {__VA_ARGS__}; mix(v_, sizeof v_); } while (0)
int nullgl_log; extern void nullgl_say(int pictures);
static int bytes_of(GLenum f) {
    switch (f) { case GL_RGBA32UI: return 16; case GL_RG32UI: case GL_RGBA16F: case GL_RGBA16UI: return 8; case GL_R8: case GL_RED: return 1; case GL_RG8: case GL_R16F: case GL_DEPTH_COMPONENT16: return 2; default: return 4; }
}
static void end_pass(void) {
    if (!pass.open) return;
    double st = 0;
    for (int i = 0; i < 5; i++) { const Img *m = fbo[pass.f].at[i]; if (m && m->good) st += (double)m->w * m->h * m->px * m->n; }
    c.store += st;
    if (nullgl_log) { const Img *m = fbo[pass.f].at[0] ? fbo[pass.f].at[0] : fbo[pass.f].at[4]; fprintf(stderr, "  pass: target %u, %d x %d x %d, %d draws, %d corners, reads %.2f MB, writes %.2f MB\n", pass.f, m ? m->w : 0, m ? m->h : 0, m ? m->n : 0, pass.draws, pass.tris, pass.load / 1e6, st / 1e6); }
    pass.open = 0;
}
/* what: bit by attachment that is cleared now */
static void begin(int what) {
    if (!pass.open || pass.f != fb_draw) {
        end_pass(); memset(&pass, 0, sizeof pass); pass.f = fb_draw; pass.open = 1; c.passes++;
        for (int i = 0; i < 5; i++) { Img *m = fbo[fb_draw].at[i]; if (m && m->good && !(what >> i & 1)) { double b = (double)m->w * m->h * m->px * m->n; c.load += b; pass.load += (int)b; } if (m) m->good = 1; }
    }
}
static void draw(int n, int from) { begin(0); MIX(prog, fb_draw, n, from, bound[0][0], bound[1][0], bound[2][0], bound[3][0]); pass.draws++; pass.tris += n; c.draws++; c.corners += n; const Img *m = fbo[fb_draw].at[0]; if (n == 3 && m) c.full += cut.on ? (double)cut.w * cut.h : (double)m->w * m->h; }
void nullgl_say(int p) {
    end_pass();
    if (p > 0) fprintf(stderr, "chip, a picture: %.1f passes, read back %.2f MB, written %.2f MB; %.1f blits of %.2f million pixels; %.0f draws, %.0f corners, full pictures %.2f million pixels; %.0f programs, %.0f uniforms, %.0f textures bound, %.0f states; buffers %.1f with %.0f KB, textures %.1f with %.0f KB; all %016llx\n",
        c.passes / p, c.load / p / 1e6, c.store / p / 1e6, c.blits / p, c.blitpx / p / 1e6, c.draws / p, c.corners / p, c.full / p / 1e6, c.programs / p, c.uniforms / p, c.binds / p, c.states / p, c.bufs / p, c.buf / p / 1024, c.ups / p, c.up / p / 1024, all);
    memset(&c, 0, sizeof c); all = 1469598103934665603ull;
}
static int slot(GLenum t) { return t == GL_TEXTURE_2D_MULTISAMPLE; }
void glActiveTexture(GLenum t) { unit = (t - GL_TEXTURE0) & 31; }
void glBindTexture(GLenum t, GLuint n) { bound[unit][slot(t)] = n; c.binds++; }
void glUseProgram(GLuint p) { prog = p; c.programs++; }
void glBindFramebuffer(GLenum t, GLuint f) { if (t != GL_READ_FRAMEBUFFER) fb_draw = f % MANY; if (t != GL_DRAW_FRAMEBUFFER) fb_read = f % MANY; }
void glBindRenderbuffer(GLenum t, GLuint n) { bound_rb = n; }
#define GEN(name) void name(GLsizei n, GLuint *o) { for (int i = 0; i < n; i++) o[i] = names++; if (names >= MANY) names = MANY / 2; }
GEN(glGenTextures) GEN(glGenBuffers) GEN(glGenFramebuffers) GEN(glGenRenderbuffers) GEN(glGenVertexArrays) GEN(glGenQueries)
static void image(GLenum t, GLint l, GLenum f, int w, int h, int n) { if (!l && bound[unit][slot(t)] < MANY) tex[bound[unit][slot(t)]] = (Img){w, h, bytes_of(f), n, 0}; }
static int size_of(int w, int h, GLenum f, GLenum t) { int k = f == GL_RGBA || f == GL_RGBA_INTEGER ? 4 : f == GL_RG || f == GL_RG_INTEGER ? 2 : f == GL_RGB ? 3 : 1; return t == 0x8033 || t == 0x8034 || t == 0x8363 ? w * h * 2 : w * h * k * (t == GL_UNSIGNED_INT || t == GL_FLOAT ? 4 : t == GL_UNSIGNED_SHORT || t == GL_HALF_FLOAT ? 2 : 1); }
static volatile unsigned char seen;
void glTexImage2D(GLenum t, GLint l, GLint i, GLsizei w, GLsizei h, GLint b, GLenum f, GLenum ty, const void *p) { image(t, l, (GLenum)i, w, h, 1); if (p) mix(p, size_of(w, h, f, ty)), c.up += size_of(w, h, f, ty), c.ups++; }
void glTexSubImage2D(GLenum t, GLint l, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum ty, const void *p) { const int k = size_of(1, 1, f, ty), r = row_length ? row_length : w; MIX(l, x, y, w, h); for (int i = 0; i < h; i++) mix((const char *)p + (size_t)i * r * k, (size_t)w * k); c.up += size_of(w, h, f, ty); c.ups++; }
void glTexStorage2DMultisample(GLenum t, GLsizei n, GLenum f, GLsizei w, GLsizei h, GLboolean x) { image(t, 0, f, w, h, n); }
void glTexStorage2D(GLenum t, GLsizei n, GLenum f, GLsizei w, GLsizei h) { image(t, 0, f, w, h, 1); }
void glRenderbufferStorageMultisample(GLenum t, GLsizei n, GLenum f, GLsizei w, GLsizei h) { rb[bound_rb % MANY] = (Img){w, h, bytes_of(f), n ? n : 1, 0}; }
static int spot(GLenum a) { return a >= GL_COLOR_ATTACHMENT0 && a < GL_COLOR_ATTACHMENT0 + 4 ? (int)(a - GL_COLOR_ATTACHMENT0) : 4; }
void glFramebufferTexture2D(GLenum t, GLenum a, GLenum k, GLuint n, GLint l) { fbo[fb_draw].at[spot(a)] = n ? &tex[n % MANY] : 0; }
void glFramebufferRenderbuffer(GLenum t, GLenum a, GLenum k, GLuint n) { fbo[fb_draw].at[spot(a)] = n ? &rb[n % MANY] : 0; }
void glInvalidateFramebuffer(GLenum t, GLsizei n, const GLenum *a) {
    const GLuint f = t == GL_READ_FRAMEBUFFER ? fb_read : fb_draw;
    if (pass.open && pass.f != f) end_pass();
    for (int i = 0; i < n; i++) if (fbo[f].at[spot(a[i])]) fbo[f].at[spot(a[i])]->good = 0;
}
void glClear(GLbitfield b) { begin((b & GL_COLOR_BUFFER_BIT ? 15 : 0) | (b & (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT) ? 16 : 0)); }
/* the clears of one picture's beginning are one */
static void clear_one(int i) { if (pass.open && pass.f == fb_draw && !pass.draws) { const Img *m = fbo[fb_draw].at[i]; if (m && !pass.clear[i] && pass.load) { int b = m->w * m->h * m->px * m->n; if (pass.load >= b) { pass.load -= b; c.load -= b; } } } else begin(1 << i); pass.clear[i] = 1; }
void glClearBufferfv(GLenum b, GLint i, const GLfloat *v) { clear_one(b == GL_COLOR ? i : 4); }
void glClearBufferfi(GLenum b, GLint i, GLfloat d, GLint s) { clear_one(4); }
void glClearBufferiv(GLenum b, GLint i, const GLint *v) { begin(0); }
void glDrawArrays(GLenum m, GLint f, GLsizei n) { draw(n, f); }
void glDrawElements(GLenum m, GLsizei n, GLenum t, const void *p) { draw(n, (int)(size_t)p); }
void glBlitFramebuffer(GLint a, GLint b, GLint w, GLint h, GLint e, GLint f, GLint g, GLint i, GLbitfield m, GLenum x) {
    end_pass(); c.blits++; c.blitpx += (double)(w - a) * (h - b);
    for (int k = 0; k < 5; k++) if (fbo[fb_draw].at[k] && (m & (k == 4 ? GL_DEPTH_BUFFER_BIT : GL_COLOR_BUFFER_BIT))) fbo[fb_draw].at[k]->good = 1;
    if (nullgl_log) fprintf(stderr, "  blit: %u to %u, %d x %d, %s\n", fb_read, fb_draw, w, h, m & GL_DEPTH_BUFFER_BIT ? "depth" : "colour");
}
void glBufferData(GLenum t, GLsizeiptr n, const void *p, GLenum u) { if (p) mix(p, n), c.buf += (double)n, c.bufs++; }
void glBufferSubData(GLenum t, GLintptr o, GLsizeiptr n, const void *p) { c.buf += (double)n; c.bufs++; }
void glGenerateMipmap(GLenum t) { c.mips++; }
GLuint glCreateShader(GLenum t) { return names++; }
GLuint glCreateProgram(void) { return names++; }
void glGetShaderiv(GLuint s, GLenum p, GLint *v) { *v = 1; }
void glGetProgramiv(GLuint s, GLenum p, GLint *v) { *v = 1; }
void glGetShaderInfoLog(GLuint s, GLsizei n, GLsizei *l, GLchar *o) { if (n) *o = 0; }
void glGetProgramInfoLog(GLuint s, GLsizei n, GLsizei *l, GLchar *o) { if (n) *o = 0; }
GLint glGetUniformLocation(GLuint p, const GLchar *n) { return 1; }
GLenum glGetError(void) { return 0; }
GLenum glCheckFramebufferStatus(GLenum t) { return GL_FRAMEBUFFER_COMPLETE; }
const GLubyte *glGetString(GLenum n) { return (const GLubyte *)(n == GL_VERSION ? "OpenGL ES 3.2 none" : n == GL_RENDERER ? "none" : ""); }
void glGetIntegerv(GLenum p, GLint *v) { *v = p == GL_MAJOR_VERSION ? 3 : p == GL_MINOR_VERSION ? 2 : p == GL_MAX_TEXTURE_SIZE ? 8192 : p == GL_MAX_SAMPLES ? 4 : 0; }
void glGetQueryObjectuiv(GLuint q, GLenum p, GLuint *v) { *v = p == GL_QUERY_RESULT_AVAILABLE; }
void glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum t, void *p) { end_pass(); }
void glFlush(void) {}
#define UNI(name, sum, ...) void name(GLint l, __VA_ARGS__) { c.uniforms++; MIX(l); sum; }
UNI(glUniform1f, MIX(a), GLfloat a) UNI(glUniform1i, MIX(a), GLint a) UNI(glUniform2f, MIX(a, b), GLfloat a, GLfloat b) UNI(glUniform3f, MIX(a, b, d), GLfloat a, GLfloat b, GLfloat d) UNI(glUniform4f, MIX(a, b, d, e), GLfloat a, GLfloat b, GLfloat d, GLfloat e)
UNI(glUniform4i, MIX(a, b, d, e), GLint a, GLint b, GLint d, GLint e) UNI(glUniform2i, MIX(a, b), GLint a, GLint b) UNI(glUniform1fv, mix(v, (size_t)n * 4), GLsizei n, const GLfloat *v) UNI(glUniform2fv, mix(v, (size_t)n * 8), GLsizei n, const GLfloat *v) UNI(glUniform3fv, mix(v, (size_t)n * 12), GLsizei n, const GLfloat *v) UNI(glUniform4fv, mix(v, (size_t)n * 16), GLsizei n, const GLfloat *v)
UNI(glUniform1iv, mix(v, (size_t)n * 4), GLsizei n, const GLint *v) UNI(glUniform4iv, mix(v, (size_t)n * 16), GLsizei n, const GLint *v) UNI(glUniform1ui, MIX(a), GLuint a) UNI(glUniform4ui, MIX(a, b, d, e), GLuint a, GLuint b, GLuint d, GLuint e) UNI(glUniform1uiv, mix(v, (size_t)n * 4), GLsizei n, const GLuint *v) UNI(glUniform4uiv, mix(v, (size_t)n * 16), GLsizei n, const GLuint *v) UNI(glUniformMatrix4fv, mix(v, (size_t)n * 64), GLsizei n, GLboolean t, const GLfloat *v)
void glColorMaski(GLuint i, GLboolean a, GLboolean b, GLboolean d, GLboolean e) { c.states++; MIX(i, a); }
/* the rest: what sets a state is counted, and nothing else happens */
#define ST(name, sum, ...) void name(__VA_ARGS__) { c.states++; sum; }
#define NO(name, ...) void name(__VA_ARGS__) {}
ST(glBlendFunc, MIX(a, b), GLenum a, GLenum b) ST(glColorMask, MIX(a, b, d, e), GLboolean a, GLboolean b, GLboolean d, GLboolean e) ST(glDepthFunc, MIX(a), GLenum a) ST(glDepthMask, MIX(a), GLboolean a) ST(glDisable, MIX(a); if (a == GL_SCISSOR_TEST) cut.on = 0, GLenum a) ST(glEnable, MIX(a); if (a == GL_SCISSOR_TEST) cut.on = 1, GLenum a)
ST(glStencilFunc, MIX(a, b, d), GLenum a, GLint b, GLuint d) ST(glStencilMask, MIX(a), GLuint a) ST(glStencilOp, MIX(a, b, d), GLenum a, GLenum b, GLenum d) ST(glViewport, MIX(a, b, d, e), GLint a, GLint b, GLsizei d, GLsizei e) ST(glScissor, MIX(a, b, d, e); cut.w = d; cut.h = e, GLint a, GLint b, GLsizei d, GLsizei e)
ST(glPolygonOffset, MIX(a, b), GLfloat a, GLfloat b) ST(glLineWidth, MIX(a), GLfloat a) ST(glBindBuffer, MIX(a, b), GLenum a, GLuint b) ST(glBindVertexArray, MIX(a), GLuint a)
NO(glAttachShader, GLuint a, GLuint b) NO(glBeginQuery, GLenum a, GLuint b) NO(glClearColor, GLfloat a, GLfloat b, GLfloat d, GLfloat e) NO(glClearDepthf, GLfloat a) NO(glCompileShader, GLuint a) NO(glDeleteFramebuffers, GLsizei n, const GLuint *a)
NO(glDeleteBuffers, GLsizei n, const GLuint *a) NO(glDeleteProgram, GLuint a) NO(glDeleteRenderbuffers, GLsizei n, const GLuint *a) NO(glDeleteShader, GLuint a) NO(glDeleteTextures, GLsizei n, const GLuint *a) NO(glDrawBuffers, GLsizei n, const GLenum *a)
NO(glEnableVertexAttribArray, GLuint a) NO(glDisableVertexAttribArray, GLuint a) NO(glEndQuery, GLenum a) NO(glLinkProgram, GLuint a) void glPixelStorei(GLenum a, GLint b) { if (a == GL_UNPACK_ROW_LENGTH) row_length = b; } NO(glShaderSource, GLuint s, GLsizei n, const GLchar *const *t, const GLint *l)
NO(glTexParameteri, GLenum a, GLenum b, GLint d) NO(glVertexAttribPointer, GLuint a, GLint b, GLenum d, GLboolean e, GLsizei f, const void *g) NO(glVertexAttribIPointer, GLuint a, GLint b, GLenum d, GLsizei e, const void *g) NO(glVertexAttribDivisor, GLuint a, GLuint b)
NO(glBlendFuncSeparate, GLenum a, GLenum b, GLenum d, GLenum e) NO(glReadBuffer, GLenum a) NO(glFinish, void) NO(glVertexAttrib4f, GLuint i, GLfloat a, GLfloat b, GLfloat d, GLfloat e) NO(glEGLImageTargetTexture2DOES, GLenum a, void *b)

__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *n) { return (__eglMustCastToProperFunctionPointerType)dlsym(RTLD_DEFAULT, n); }
EGLDisplay eglGetDisplay(EGLNativeDisplayType d) { return (EGLDisplay)1; }
EGLBoolean eglInitialize(EGLDisplay d, EGLint *a, EGLint *b) { if (a) *a = 1; if (b) *b = 5; return 1; }
EGLBoolean eglBindAPI(EGLenum a) { return 1; }
EGLBoolean eglChooseConfig(EGLDisplay d, const EGLint *a, EGLConfig *o, EGLint n, EGLint *got) { if (o && n) *o = (EGLConfig)1; *got = 1; return 1; }
EGLContext eglCreateContext(EGLDisplay d, EGLConfig g, EGLContext s, const EGLint *a) { return (EGLContext)1; }
EGLSurface eglCreatePbufferSurface(EGLDisplay d, EGLConfig g, const EGLint *a) { return (EGLSurface)1; }
EGLBoolean eglMakeCurrent(EGLDisplay d, EGLSurface a, EGLSurface b, EGLContext x) { return 1; }
EGLBoolean eglDestroyContext(EGLDisplay d, EGLContext x) { return 1; }
EGLBoolean eglDestroySurface(EGLDisplay d, EGLSurface x) { return 1; }
EGLBoolean eglTerminate(EGLDisplay d) { return 1; }
EGLint eglGetError(void) { return EGL_SUCCESS; }
const char *eglQueryString(EGLDisplay d, EGLint n) { return ""; }
EGLContext eglGetCurrentContext(void) { return (EGLContext)1; }
EGLBoolean eglSwapBuffers(EGLDisplay d, EGLSurface s) { return 1; }
EGLBoolean eglSwapInterval(EGLDisplay d, EGLint n) { return 1; }
