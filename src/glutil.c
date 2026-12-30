/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "glutil.h"
#include <stdio.h>

static GLuint shader(GLenum stage, const char *common, const char *body)
{
    const char *source[] = {"#version 330 core\n", common, body};
    GLuint id = glCreateShader(stage);
    glShaderSource(id, 3, source, NULL);
    glCompileShader(id);
    GLint ok;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (ok)
        return id;
    char log[2048];
    glGetShaderInfoLog(id, sizeof log, NULL, log);
    fprintf(stderr, "Shader: %s\n", log);
    glDeleteShader(id);
    return 0;
}

GLuint gl_program(const char *common, const char *vertex, const char *fragment)
{
    GLuint v = shader(GL_VERTEX_SHADER, common, vertex);
    GLuint f = shader(GL_FRAGMENT_SHADER, common, fragment);
    if (!v || !f)
        return 0;
    GLuint program = glCreateProgram();
    glAttachShader(program, v);
    glAttachShader(program, f);
    glLinkProgram(program);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (ok)
        return program;
    char log[2048];
    glGetProgramInfoLog(program, sizeof log, NULL, log);
    fprintf(stderr, "Shader: %s\n", log);
    glDeleteProgram(program);
    return 0;
}

GLuint gl_table(GLenum target)
{
    GLuint id;
    glGenTextures(1, &id);
    glBindTexture(target, id);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return id;
}
