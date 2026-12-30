/* gl_ext.h — OpenGL для plat_gl.c / main_sdl.c на Linux і Windows.
 * opengl32.dll у Windows експортує лише GL 1.1; функції FBO (GL 3.0 / ARB_framebuffer_object) беруться під час
 * виконання (plat_gl_load_ext через SDL_GL_GetProcAddress після створення контексту). На Linux — прототипи libGL. */
#ifndef HM_GL_EXT_H
#define HM_GL_EXT_H

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#define HM_GLEXT_LIST(X) \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) \
    X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers) \
    X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) \
    X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, glFramebufferRenderbuffer) \
    X(PFNGLGENRENDERBUFFERSPROC, glGenRenderbuffers) \
    X(PFNGLBINDRENDERBUFFERPROC, glBindRenderbuffer) \
    X(PFNGLRENDERBUFFERSTORAGEPROC, glRenderbufferStorage) \
    X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer)
#define HM_GLEXT_DECL(t, n) extern t hm_##n;
HM_GLEXT_LIST(HM_GLEXT_DECL)
#undef HM_GLEXT_DECL
#define glGenFramebuffers hm_glGenFramebuffers
#define glDeleteFramebuffers hm_glDeleteFramebuffers
#define glBindFramebuffer hm_glBindFramebuffer
#define glFramebufferTexture2D hm_glFramebufferTexture2D
#define glFramebufferRenderbuffer hm_glFramebufferRenderbuffer
#define glGenRenderbuffers hm_glGenRenderbuffers
#define glBindRenderbuffer hm_glBindRenderbuffer
#define glRenderbufferStorage hm_glRenderbufferStorage
#define glBlitFramebuffer hm_glBlitFramebuffer
#else
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#endif

/* Після створення контексту GL. 0 — немає FBO (поверхні гри неможливі). На Linux — завжди 1. */
int plat_gl_load_ext(void *(*getproc)(const char *name));

#endif
