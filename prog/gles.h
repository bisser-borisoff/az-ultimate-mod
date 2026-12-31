/* SPDX-License-Identifier: GPL-3.0-only
 * The few EGL and OpenGL ES calls used, taken from the deck's own Mali driver at run time. */
#ifndef GP_GLES_H
#define GP_GLES_H
#include <stddef.h>
#include <stdint.h>
typedef unsigned GLuint, GLenum, GLbitfield; typedef int GLint, GLsizei; typedef float GLfloat; typedef unsigned char GLboolean; typedef char GLchar;
#define EGL_FUNCS(X) \
 X(void *, eglGetDisplay, (void *)) X(unsigned, eglInitialize, (void *, int *, int *)) X(unsigned, eglBindAPI, (unsigned)) \
 X(unsigned, eglGetConfigs, (void *, void **, int, int *)) X(unsigned, eglChooseConfig, (void *, const int *, void **, int, int *)) \
 X(unsigned, eglGetConfigAttrib, (void *, void *, int, int *)) X(void *, eglCreateContext, (void *, void *, void *, const int *)) \
 X(void *, eglCreateWindowSurface, (void *, void *, unsigned long, const int *)) X(unsigned, eglMakeCurrent, (void *, void *, void *, void *)) \
 X(unsigned, eglSwapInterval, (void *, int)) X(unsigned, eglSwapBuffers, (void *, void *)) X(int, eglGetError, (void)) \
 X(const char *, eglQueryString, (void *, int))
#define GL_FUNCS(X) \
 X(const unsigned char *, glGetString, (GLenum)) X(GLenum, glGetError, (void)) X(void, glViewport, (GLint, GLint, GLsizei, GLsizei)) \
 X(void, glClear, (GLbitfield)) X(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat)) X(void, glEnable, (GLenum)) X(void, glDisable, (GLenum)) \
 X(void, glBlendFunc, (GLenum, GLenum)) X(GLuint, glCreateShader, (GLenum)) X(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *)) \
 X(void, glCompileShader, (GLuint)) X(void, glGetShaderiv, (GLuint, GLenum, GLint *)) X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
 X(GLuint, glCreateProgram, (void)) X(void, glAttachShader, (GLuint, GLuint)) X(void, glLinkProgram, (GLuint)) X(void, glGetProgramiv, (GLuint, GLenum, GLint *)) \
 X(void, glUseProgram, (GLuint)) X(GLint, glGetUniformLocation, (GLuint, const GLchar *)) X(void, glBindAttribLocation, (GLuint, GLuint, const GLchar *)) \
 X(void, glUniform1i, (GLint, GLint)) X(void, glUniform1f, (GLint, GLfloat)) X(void, glUniform2f, (GLint, GLfloat, GLfloat)) \
 X(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) X(void, glGenTextures, (GLsizei, GLuint *)) X(void, glDeleteTextures, (GLsizei, const GLuint *)) \
 X(void, glBindTexture, (GLenum, GLuint)) X(void, glTexParameteri, (GLenum, GLenum, GLint)) X(void, glPixelStorei, (GLenum, GLint)) \
 X(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) X(void, glGenFramebuffers, (GLsizei, GLuint *)) \
 X(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
 X(void, glBindFramebuffer, (GLenum, GLuint)) X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
 X(GLenum, glCheckFramebufferStatus, (GLenum)) X(void, glGenBuffers, (GLsizei, GLuint *)) X(void, glBindBuffer, (GLenum, GLuint)) \
 X(void, glBufferData, (GLenum, ptrdiff_t, const void *, GLenum)) X(void, glEnableVertexAttribArray, (GLuint)) X(void, glDisableVertexAttribArray, (GLuint)) \
 X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) X(void, glDrawArrays, (GLenum, GLint, GLsizei)) X(void, glDrawArraysInstanced, (GLenum, GLint, GLsizei, GLsizei)) X(void, glVertexAttribDivisor, (GLuint, GLuint)) X(void, glGenVertexArrays, (GLsizei, GLuint *)) X(void, glBindVertexArray, (GLuint)) X(void, glFinish, (void)) X(void, glFlush, (void)) \
 X(void, glActiveTexture, (GLenum)) X(void, glScissor, (GLint, GLint, GLsizei, GLsizei)) X(void, glUniform2i, (GLint, GLint, GLint)) X(void *, glFenceSync, (GLenum, GLbitfield)) X(GLenum, glClientWaitSync, (void *, GLbitfield, uint64_t)) X(void, glDeleteSync, (void *))
#define X(r, n, a) static r (*n) a;
EGL_FUNCS(X) GL_FUNCS(X)
#undef X
#endif
