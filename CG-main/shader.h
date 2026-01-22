#pragma once

#include <string>
#include <glad/glad.h>
#include <GLFW/glfw3.h>

class Shader {
public:
    Shader();
    ~Shader();

    bool LoadFromString(const std::string& vertexSource, const std::string& fragmentSource);
    bool LoadFromFile(const std::string& vertexPath, const std::string& fragmentPath);
    void Use();
    void SetUniform(const std::string& name, float value);
    void SetUniform(const std::string& name, int value);
    void SetUniform(const std::string& name, const float* matrix);
    void SetUniform2f(const std::string& name, float v0, float v1);
    GLuint GetProgram() const { return program; }

private:
    GLuint program;
    bool CompileShader(GLuint shader, const std::string& source);
    bool LinkProgram(GLuint vertexShader, GLuint fragmentShader);
    std::string ReadFile(const std::string& filepath);
};

