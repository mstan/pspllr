// SPDX-License-Identifier: GPL-3.0-only
// GLEW expects linkable GL 1.x entry points. On Switch these are loaded by glad.
#include <glad/glad.h>

#undef glBindTexture
void glBindTexture(GLenum target, GLuint texture) { glad_glBindTexture(target, texture); }
#undef glClear
void glClear(GLbitfield mask) { glad_glClear(mask); }
#undef glClearColor
void glClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) { glad_glClearColor(red, green, blue, alpha); }
#undef glClearDepth
void glClearDepth(GLdouble depth) { glad_glClearDepth(depth); }
#undef glClearStencil
void glClearStencil(GLint s) { glad_glClearStencil(s); }
#undef glColorMask
void glColorMask(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha) { glad_glColorMask(red, green, blue, alpha); }
#undef glCullFace
void glCullFace(GLenum mode) { glad_glCullFace(mode); }
#undef glDeleteTextures
void glDeleteTextures(GLsizei n, const GLuint *textures) { glad_glDeleteTextures(n, textures); }
#undef glDepthFunc
void glDepthFunc(GLenum func) { glad_glDepthFunc(func); }
#undef glDepthMask
void glDepthMask(GLboolean flag) { glad_glDepthMask(flag); }
#undef glDepthRange
void glDepthRange(GLdouble n, GLdouble f) { glad_glDepthRange(n, f); }
#undef glDisable
void glDisable(GLenum cap) { glad_glDisable(cap); }
#undef glDrawArrays
void glDrawArrays(GLenum mode, GLint first, GLsizei count) { glad_glDrawArrays(mode, first, count); }
#undef glDrawElements
void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices) { glad_glDrawElements(mode, count, type, indices); }
#undef glEnable
void glEnable(GLenum cap) { glad_glEnable(cap); }
#undef glFrontFace
void glFrontFace(GLenum mode) { glad_glFrontFace(mode); }
#undef glGenTextures
void glGenTextures(GLsizei n, GLuint *textures) { glad_glGenTextures(n, textures); }
#undef glGetError
GLenum glGetError(void) { return glad_glGetError(); }
#undef glGetFloatv
void glGetFloatv(GLenum pname, GLfloat *data) { glad_glGetFloatv(pname, data); }
#undef glGetIntegerv
void glGetIntegerv(GLenum pname, GLint *data) { glad_glGetIntegerv(pname, data); }
#undef glGetString
const GLubyte * glGetString(GLenum name) { return glad_glGetString(name); }
#undef glGetTexImage
void glGetTexImage(GLenum target, GLint level, GLenum format, GLenum type, void *pixels) { glad_glGetTexImage(target, level, format, type, pixels); }
#undef glGetTexLevelParameteriv
void glGetTexLevelParameteriv(GLenum target, GLint level, GLenum pname, GLint *params) { glad_glGetTexLevelParameteriv(target, level, pname, params); }
#undef glLogicOp
void glLogicOp(GLenum opcode) { glad_glLogicOp(opcode); }
#undef glPixelStorei
void glPixelStorei(GLenum pname, GLint param) { glad_glPixelStorei(pname, param); }
#undef glReadBuffer
void glReadBuffer(GLenum src) { glad_glReadBuffer(src); }
#undef glReadPixels
void glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void *pixels) { glad_glReadPixels(x, y, width, height, format, type, pixels); }
#undef glScissor
void glScissor(GLint x, GLint y, GLsizei width, GLsizei height) { glad_glScissor(x, y, width, height); }
#undef glStencilFunc
void glStencilFunc(GLenum func, GLint ref, GLuint mask) { glad_glStencilFunc(func, ref, mask); }
#undef glStencilMask
void glStencilMask(GLuint mask) { glad_glStencilMask(mask); }
#undef glStencilOp
void glStencilOp(GLenum fail, GLenum zfail, GLenum zpass) { glad_glStencilOp(fail, zfail, zpass); }
#undef glTexImage2D
void glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels) { glad_glTexImage2D(target, level, internalformat, width, height, border, format, type, pixels); }
#undef glTexParameterf
void glTexParameterf(GLenum target, GLenum pname, GLfloat param) { glad_glTexParameterf(target, pname, param); }
#undef glTexParameteri
void glTexParameteri(GLenum target, GLenum pname, GLint param) { glad_glTexParameteri(target, pname, param); }
#undef glTexSubImage2D
void glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void *pixels) { glad_glTexSubImage2D(target, level, xoffset, yoffset, width, height, format, type, pixels); }
#undef glViewport
void glViewport(GLint x, GLint y, GLsizei width, GLsizei height) { glad_glViewport(x, y, width, height); }
