#if defined(_WIN32) && !defined(NOMINMAX)
#define NOMINMAX
#endif

#include <SFML/OpenGL.hpp>
#include <SFML/Window.hpp>

#include <algorithm>
#include <cstdio>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#define LAB_GL_CALL APIENTRY
#else
#define LAB_GL_CALL
#endif

namespace
{
// OpenGL 1.1 headers on Windows do not declare these newer enums.
constexpr GLenum vertexShaderType = 0x8B31;   // GL_VERTEX_SHADER
constexpr GLenum fragmentShaderType = 0x8B30; // GL_FRAGMENT_SHADER
constexpr GLenum compileStatus = 0x8B81;      // GL_COMPILE_STATUS
constexpr GLenum linkStatus = 0x8B82;         // GL_LINK_STATUS
constexpr GLenum infoLogLength = 0x8B84;      // GL_INFO_LOG_LENGTH
constexpr GLenum arrayBuffer = 0x8892;        // GL_ARRAY_BUFFER
constexpr GLenum staticDraw = 0x88E4;         // GL_STATIC_DRAW

constexpr char vertexSource[] = R"glsl(#version 330 core
in vec2 aPosition;

void main()
{
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)glsl";

constexpr char fragmentSource[] = R"glsl(#version 330 core
out vec4 fragmentColor;

void main()
{
    fragmentColor = vec4(0.0, 1.0, 0.0, 1.0);
}
)glsl";

constexpr GLfloat vertices[][2] = {
    {-1.0f, -1.0f},
    { 1.0f, -1.0f},
    { 0.0f,  1.0f},
};

bool reportGlErrors(const char* operation) noexcept
{
    bool failed = false;
    for (GLenum error = glGetError(); error != GL_NO_ERROR; error = glGetError())
    {
        std::fprintf(stderr, "%s: OpenGL error 0x%04X\n", operation, error);
        failed = true;
    }
    return failed;
}

void checkGl(const char* operation)
{
    if (reportGlErrors(operation))
        throw std::runtime_error(operation);
}

sf::GlFunctionPointer getOpenGlFunction(const char* name)
{
    const auto address = sf::Context::getFunction(name);
    if (!address)
        throw std::runtime_error(name);
    return address;
}

#define LOAD_GL(name, result, parameters)                     \
    using name##Function = result (LAB_GL_CALL*) parameters;  \
    name##Function name = reinterpret_cast<name##Function>(getOpenGlFunction(#name))

struct OpenGlFunctions
{
    LOAD_GL(glCreateShader, GLuint, (GLenum));
    LOAD_GL(glShaderSource, void, (GLuint, GLsizei, const char* const*, const GLint*));
    LOAD_GL(glCompileShader, void, (GLuint));
    LOAD_GL(glGetShaderiv, void, (GLuint, GLenum, GLint*));
    LOAD_GL(glGetShaderInfoLog, void, (GLuint, GLsizei, GLsizei*, char*));
    LOAD_GL(glDeleteShader, void, (GLuint));

    LOAD_GL(glCreateProgram, GLuint, ());
    LOAD_GL(glAttachShader, void, (GLuint, GLuint));
    LOAD_GL(glLinkProgram, void, (GLuint));
    LOAD_GL(glGetProgramiv, void, (GLuint, GLenum, GLint*));
    LOAD_GL(glGetProgramInfoLog, void, (GLuint, GLsizei, GLsizei*, char*));
    LOAD_GL(glUseProgram, void, (GLuint));
    LOAD_GL(glDeleteProgram, void, (GLuint));
    LOAD_GL(glGetAttribLocation, GLint, (GLuint, const char*));

    LOAD_GL(glGenVertexArrays, void, (GLsizei, GLuint*));
    LOAD_GL(glBindVertexArray, void, (GLuint));
    LOAD_GL(glDeleteVertexArrays, void, (GLsizei, const GLuint*));
    LOAD_GL(glGenBuffers, void, (GLsizei, GLuint*));
    LOAD_GL(glBindBuffer, void, (GLenum, GLuint));
    LOAD_GL(glBufferData, void, (GLenum, std::ptrdiff_t, const void*, GLenum));
    LOAD_GL(glDeleteBuffers, void, (GLsizei, const GLuint*));
    LOAD_GL(glEnableVertexAttribArray, void, (GLuint));
    LOAD_GL(glVertexAttribPointer, void, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void*));
};

#undef LOAD_GL
#undef LAB_GL_CALL

struct TriangleResources
{
    const OpenGlFunctions& gl;
    GLuint vertexShader = 0;
    GLuint fragmentShader = 0;
    GLuint program = 0;
    GLuint vao = 0;
    GLuint vbo = 0;

    ~TriangleResources()
    {
        if (vao)
        {
            gl.glDeleteVertexArrays(1, &vao);
            reportGlErrors("glDeleteVertexArrays");
        }
        if (vbo)
        {
            gl.glDeleteBuffers(1, &vbo);
            reportGlErrors("glDeleteBuffers");
        }
        if (program)
        {
            gl.glUseProgram(0);
            reportGlErrors("glUseProgram(0)");
            gl.glDeleteProgram(program);
            reportGlErrors("glDeleteProgram");
        }
        if (fragmentShader)
        {
            gl.glDeleteShader(fragmentShader);
            reportGlErrors("glDeleteShader(fragment)");
        }
        if (vertexShader)
        {
            gl.glDeleteShader(vertexShader);
            reportGlErrors("glDeleteShader(vertex)");
        }
    }
};

void compileShader(const OpenGlFunctions& gl, GLuint& shader, GLenum type,
                   const char* source, const char* stage)
{
    shader = gl.glCreateShader(type);
    checkGl("glCreateShader");
    if (!shader)
        throw std::runtime_error("glCreateShader returned 0");

    gl.glShaderSource(shader, 1, &source, nullptr);
    checkGl("glShaderSource");
    gl.glCompileShader(shader);
    checkGl("glCompileShader");

    GLint compiled = GL_FALSE;
    gl.glGetShaderiv(shader, compileStatus, &compiled);
    checkGl("glGetShaderiv(GL_COMPILE_STATUS)");
    GLint length = 0;
    gl.glGetShaderiv(shader, infoLogLength, &length);
    checkGl("glGetShaderiv(GL_INFO_LOG_LENGTH)");
    if (length > 1)
    {
        std::vector<char> log(length);
        gl.glGetShaderInfoLog(shader, length, nullptr, log.data());
        checkGl("glGetShaderInfoLog");
        std::cerr << stage << " shader: " << log.data() << '\n';
    }
    if (compiled != GL_TRUE)
        throw std::runtime_error(stage);
}

void initializeTriangle(TriangleResources& triangle)
{
    const auto& gl = triangle.gl;
    compileShader(gl, triangle.vertexShader, vertexShaderType, vertexSource, "Vertex shader compilation");
    compileShader(gl, triangle.fragmentShader, fragmentShaderType, fragmentSource, "Fragment shader compilation");

    triangle.program = gl.glCreateProgram();
    checkGl("glCreateProgram");
    if (!triangle.program)
        throw std::runtime_error("glCreateProgram returned 0");

    gl.glAttachShader(triangle.program, triangle.vertexShader);
    checkGl("glAttachShader(vertex)");
    gl.glAttachShader(triangle.program, triangle.fragmentShader);
    checkGl("glAttachShader(fragment)");
    gl.glLinkProgram(triangle.program);
    checkGl("glLinkProgram");

    GLint linked = GL_FALSE;
    gl.glGetProgramiv(triangle.program, linkStatus, &linked);
    checkGl("glGetProgramiv(GL_LINK_STATUS)");
    GLint length = 0;
    gl.glGetProgramiv(triangle.program, infoLogLength, &length);
    checkGl("glGetProgramiv(GL_INFO_LOG_LENGTH)");
    if (length > 1)
    {
        std::vector<char> log(length);
        gl.glGetProgramInfoLog(triangle.program, length, nullptr, log.data());
        checkGl("glGetProgramInfoLog");
        std::cerr << "Program link: " << log.data() << '\n';
    }
    if (linked != GL_TRUE)
        throw std::runtime_error("Shader program link failed");

    const GLint position = gl.glGetAttribLocation(triangle.program, "aPosition");
    checkGl("glGetAttribLocation");
    if (position == -1)
        throw std::runtime_error("Shader attribute aPosition was not found");

    gl.glGenVertexArrays(1, &triangle.vao);
    checkGl("glGenVertexArrays");
    gl.glBindVertexArray(triangle.vao);
    checkGl("glBindVertexArray");
    gl.glGenBuffers(1, &triangle.vbo);
    checkGl("glGenBuffers");
    gl.glBindBuffer(arrayBuffer, triangle.vbo);
    checkGl("glBindBuffer");
    gl.glBufferData(arrayBuffer, sizeof(vertices), vertices, staticDraw);
    checkGl("glBufferData");

    const auto positionIndex = static_cast<GLuint>(position);
    gl.glEnableVertexAttribArray(positionIndex);
    checkGl("glEnableVertexAttribArray");
    gl.glVertexAttribPointer(positionIndex, 2, GL_FLOAT, GL_FALSE, sizeof(vertices[0]), nullptr);
    checkGl("glVertexAttribPointer");
    gl.glBindBuffer(arrayBuffer, 0);
    checkGl("glBindBuffer(0)");
}

void updateViewport(sf::Vector2u size)
{
    const auto side = std::min(size.x, size.y);
    glViewport((size.x - side) / 2, (size.y - side) / 2, side, side);
    checkGl("glViewport");
}
} // namespace

int main()
{
    try
    {
        sf::ContextSettings settings;
        settings.majorVersion = 3;
        settings.minorVersion = 3;
        settings.attributeFlags = sf::ContextSettings::Core;
        sf::Window window(sf::VideoMode({640, 640}), "Lab 10 - Green Triangle",
                          sf::Style::Default, sf::State::Windowed, settings);
        if (!window.isOpen() || !window.setActive())
            throw std::runtime_error("Could not activate the OpenGL window");

        const auto actual = window.getSettings();
        if (actual.majorVersion < 3 || (actual.majorVersion == 3 && actual.minorVersion < 3))
            throw std::runtime_error("OpenGL 3.3 or newer is required");
        window.setFramerateLimit(60);

        const OpenGlFunctions gl;
        TriangleResources triangle{gl};
        initializeTriangle(triangle);
        updateViewport(window.getSize());

        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        checkGl("glClearColor");
        gl.glUseProgram(triangle.program);
        checkGl("glUseProgram");

        // Keep the context alive until TriangleResources releases its objects.
        while (true)
        {
            while (const auto event = window.pollEvent())
            {
                if (event->is<sf::Event::Closed>())
                    return EXIT_SUCCESS;
                if (const auto* key = event->getIf<sf::Event::KeyPressed>();
                    key && key->code == sf::Keyboard::Key::Escape)
                    return EXIT_SUCCESS;
                if (const auto* resized = event->getIf<sf::Event::Resized>())
                    updateViewport(resized->size);
            }

            glClear(GL_COLOR_BUFFER_BIT);
            checkGl("glClear");
            glDrawArrays(GL_TRIANGLES, 0, 3);
            checkGl("glDrawArrays");
            window.display();
        }
    }
    catch (const std::exception& error)
    {
        std::cerr << "GreenTriangle: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
