#include "renderer.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <switch.h>

namespace ss {

namespace {

constexpr float kVirtualW = 1280.0f;
constexpr float kVirtualH = 720.0f;
constexpr float kTwoPi    = 6.28318530718f;

uint32_t slotHash(int worldId, uint32_t salt = 0u) {
    uint32_t x = static_cast<uint32_t>(worldId) * 2654435761u ^ (salt * 2246822519u);
    x ^= x >> 13;
    x *= 3266489917u;
    x ^= x >> 16;
    return x;
}

const char* kVert3D = R"(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;

uniform mat4 uMVP;
uniform mat4 uModel;

out vec3 vNormal;
out vec3 vWorldPos;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(mat3(uModel) * aNormal);
    gl_Position = uMVP * vec4(aPos, 1.0);
}
)";

const char* kFrag3D = R"(
#version 330 core
in vec3 vNormal;
in vec3 vWorldPos;

uniform vec3 uColor;
uniform float uGlow;
uniform float uAlpha;
uniform vec3 uCamPos;
uniform vec3 uFogColor;

out vec4 FragColor;

void main() {
    vec3 N = normalize(vNormal);
    vec3 L = normalize(vec3(0.38, 0.88, 0.52));
    vec3 V = normalize(uCamPos - vWorldPos);

    float diff = max(dot(N, L), 0.0);
    float rim  = pow(1.0 - max(dot(N, V), 0.0), 2.3);

    vec3 base = uColor * (0.34 + 0.66 * diff);
    vec3 neon = uColor * (uGlow + rim * 0.78);
    vec3 col  = base + neon;

    float dist = clamp((-vWorldPos.z - 18.0) / 42.0, 0.0, 1.0);
    col = mix(col, uFogColor, dist * 0.92);

    FragColor = vec4(col, uAlpha);
}
)";

const char* kVertCol3D = R"(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aColor;

uniform mat4 uVP;
out vec4 vColor;

void main() {
    vColor = aColor;
    gl_Position = uVP * vec4(aPos, 1.0);
}
)";

const char* kFragCol3D = R"(
#version 330 core
in vec4 vColor;
out vec4 FragColor;

void main() {
    FragColor = vColor;
}
)";

const char* kVert2D = R"(
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aColor;

uniform mat4 uOrtho;
out vec4 vColor;

void main() {
    vColor = aColor;
    gl_Position = uOrtho * vec4(aPos, 0.0, 1.0);
}
)";

const char* kFrag2D = R"(
#version 330 core
in vec4 vColor;
out vec4 FragColor;

void main() {
    FragColor = vColor;
}
)";

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint linkProgram(const char* vs, const char* fs) {
    GLuint v = compileShader(GL_VERTEX_SHADER, vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) {
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

struct Glyph5x7 {
    uint8_t rows[7];
};

const Glyph5x7& getGlyph(char c) {
    static const Glyph5x7 kSpace = {{0,0,0,0,0,0,0}};
    static const Glyph5x7 kQmark = {{0x0E,0x11,0x01,0x06,0x04,0x00,0x04}};

    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    switch (c) {
        case 'A': { static const Glyph5x7 g={{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}}; return g; }
        case 'B': { static const Glyph5x7 g={{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}}; return g; }
        case 'C': { static const Glyph5x7 g={{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}}; return g; }
        case 'D': { static const Glyph5x7 g={{0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}}; return g; }
        case 'E': { static const Glyph5x7 g={{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}}; return g; }
        case 'F': { static const Glyph5x7 g={{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}}; return g; }
        case 'G': { static const Glyph5x7 g={{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}}; return g; }
        case 'H': { static const Glyph5x7 g={{0x11,0x11,0x11,0x1F,0x11,0x11,0x11}}; return g; }
        case 'I': { static const Glyph5x7 g={{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}}; return g; }
        case 'J': { static const Glyph5x7 g={{0x07,0x02,0x02,0x02,0x12,0x12,0x0C}}; return g; }
        case 'K': { static const Glyph5x7 g={{0x11,0x12,0x14,0x18,0x14,0x12,0x11}}; return g; }
        case 'L': { static const Glyph5x7 g={{0x10,0x10,0x10,0x10,0x10,0x10,0x1F}}; return g; }
        case 'M': { static const Glyph5x7 g={{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}}; return g; }
        case 'N': { static const Glyph5x7 g={{0x11,0x19,0x15,0x13,0x11,0x11,0x11}}; return g; }
        case 'O': { static const Glyph5x7 g={{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}}; return g; }
        case 'P': { static const Glyph5x7 g={{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}}; return g; }
        case 'Q': { static const Glyph5x7 g={{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}}; return g; }
        case 'R': { static const Glyph5x7 g={{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}}; return g; }
        case 'S': { static const Glyph5x7 g={{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}}; return g; }
        case 'T': { static const Glyph5x7 g={{0x1F,0x04,0x04,0x04,0x04,0x04,0x04}}; return g; }
        case 'U': { static const Glyph5x7 g={{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}}; return g; }
        case 'V': { static const Glyph5x7 g={{0x11,0x11,0x11,0x11,0x11,0x0A,0x04}}; return g; }
        case 'W': { static const Glyph5x7 g={{0x11,0x11,0x11,0x15,0x15,0x1B,0x11}}; return g; }
        case 'X': { static const Glyph5x7 g={{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}}; return g; }
        case 'Y': { static const Glyph5x7 g={{0x11,0x11,0x0A,0x04,0x04,0x04,0x04}}; return g; }
        case 'Z': { static const Glyph5x7 g={{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}}; return g; }
        case '0': { static const Glyph5x7 g={{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}}; return g; }
        case '1': { static const Glyph5x7 g={{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}}; return g; }
        case '2': { static const Glyph5x7 g={{0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}}; return g; }
        case '3': { static const Glyph5x7 g={{0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}}; return g; }
        case '4': { static const Glyph5x7 g={{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}}; return g; }
        case '5': { static const Glyph5x7 g={{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}}; return g; }
        case '6': { static const Glyph5x7 g={{0x0E,0x10,0x1E,0x11,0x11,0x11,0x0E}}; return g; }
        case '7': { static const Glyph5x7 g={{0x1F,0x01,0x02,0x04,0x08,0x08,0x08}}; return g; }
        case '8': { static const Glyph5x7 g={{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}}; return g; }
        case '9': { static const Glyph5x7 g={{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}}; return g; }
        case ':': { static const Glyph5x7 g={{0x00,0x04,0x04,0x00,0x04,0x04,0x00}}; return g; }
        case ';': { static const Glyph5x7 g={{0x00,0x04,0x04,0x00,0x04,0x04,0x08}}; return g; }
        case '.': { static const Glyph5x7 g={{0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}}; return g; }
        case ',': { static const Glyph5x7 g={{0x00,0x00,0x00,0x00,0x04,0x04,0x08}}; return g; }
        case '-': { static const Glyph5x7 g={{0x00,0x00,0x00,0x1F,0x00,0x00,0x00}}; return g; }
        case '+': { static const Glyph5x7 g={{0x00,0x04,0x04,0x1F,0x04,0x04,0x00}}; return g; }
        case '/': { static const Glyph5x7 g={{0x01,0x01,0x02,0x04,0x08,0x10,0x10}}; return g; }
        case '%': { static const Glyph5x7 g={{0x19,0x19,0x02,0x04,0x08,0x13,0x13}}; return g; }
        case '!': { static const Glyph5x7 g={{0x04,0x04,0x04,0x04,0x04,0x00,0x04}}; return g; }
        case '(': { static const Glyph5x7 g={{0x02,0x04,0x08,0x08,0x08,0x04,0x02}}; return g; }
        case ')': { static const Glyph5x7 g={{0x08,0x04,0x02,0x02,0x02,0x04,0x08}}; return g; }
        case '[': { static const Glyph5x7 g={{0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}}; return g; }
        case ']': { static const Glyph5x7 g={{0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}}; return g; }
        case '<': { static const Glyph5x7 g={{0x02,0x04,0x08,0x10,0x08,0x04,0x02}}; return g; }
        case '>': { static const Glyph5x7 g={{0x08,0x04,0x02,0x01,0x02,0x04,0x08}}; return g; }
        case '|': { static const Glyph5x7 g={{0x04,0x04,0x04,0x04,0x04,0x04,0x04}}; return g; }
        case '&': { static const Glyph5x7 g={{0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}}; return g; }
        case '"': { static const Glyph5x7 g={{0x0A,0x0A,0x00,0x00,0x00,0x00,0x00}}; return g; }
        case '\'':{ static const Glyph5x7 g={{0x04,0x04,0x00,0x00,0x00,0x00,0x00}}; return g; }
        case '_': { static const Glyph5x7 g={{0x00,0x00,0x00,0x00,0x00,0x00,0x1F}}; return g; }
        case ' ': return kSpace;
        default:  return kQmark;
    }
}

glm::vec3 evalQuadBezier(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, float t) {
    float u = 1.0f - t;
    return (u * u) * p0 + (2.0f * u * t) * p1 + (t * t) * p2;
}

} // namespace

Renderer::Renderer() = default;

Renderer::~Renderer() {
    shutdown();
}

glm::vec3 Renderer::noteWorldPosition(int lane, int row, float z) {
    float x = (static_cast<float>(lane) - 1.5f) * 0.78f;
    float y = 0.62f + static_cast<float>(row) * 0.68f;
    return glm::vec3(x, y, z);
}

bool Renderer::init() {
    m_nwin = nwindowGetDefault();
#ifdef __SWITCH__
    m_fbHeight = 1080;
    nwindowSetDimensions(m_nwin, 1920, 1080);
#else
    m_fbHeight = 720;
    nwindowSetDimensions(m_nwin, 1280, 720);
#endif

    m_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!m_display) return false;
    if (!eglInitialize(m_display, nullptr, nullptr)) return false;
    if (!eglBindAPI(EGL_OPENGL_API)) return false;

    static const EGLint fbAttribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_RED_SIZE,        8,
        EGL_GREEN_SIZE,      8,
        EGL_BLUE_SIZE,       8,
        EGL_ALPHA_SIZE,      8,
        EGL_DEPTH_SIZE,      24,
        EGL_STENCIL_SIZE,    8,
        EGL_NONE
    };

    EGLConfig config{};
    EGLint numConfigs = 0;
    if (!eglChooseConfig(m_display, fbAttribs, &config, 1, &numConfigs) || numConfigs == 0) return false;

    m_surface = eglCreateWindowSurface(m_display, config, m_nwin, nullptr);
    if (!m_surface) return false;

    static const EGLint ctxAttribs[] = {
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
        EGL_CONTEXT_MAJOR_VERSION, 3,
        EGL_CONTEXT_MINOR_VERSION, 3,
        EGL_NONE
    };

    m_context = eglCreateContext(m_display, config, EGL_NO_CONTEXT, ctxAttribs);
    if (!m_context) return false;

    eglMakeCurrent(m_display, m_surface, m_surface, m_context);
    eglSwapInterval(m_display, 1);

    if (!gladLoadGL()) return false;
    if (!initShaders()) return false;
    initMeshes();

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    return true;
}

void Renderer::shutdown() {
    destroyMesh(m_cubeMesh);
    destroyMesh(m_diamondMesh);
    destroyMesh(m_wideBarMesh);
    destroyMesh(m_pyramidMesh);
    destroyMesh(m_arrowMesh);
    destroyMesh(m_dotMesh);
    destroyMesh(m_cylinderMesh);

    if (m_dyn3DVbo) glDeleteBuffers(1, &m_dyn3DVbo);
    if (m_dyn3DVao) glDeleteVertexArrays(1, &m_dyn3DVao);
    if (m_uiVbo)    glDeleteBuffers(1, &m_uiVbo);
    if (m_uiVao)    glDeleteVertexArrays(1, &m_uiVao);

    if (m_prog3D)    glDeleteProgram(m_prog3D);
    if (m_progCol3D) glDeleteProgram(m_progCol3D);
    if (m_prog2D)    glDeleteProgram(m_prog2D);

    if (m_display != EGL_NO_DISPLAY) {
        eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (m_context != EGL_NO_CONTEXT) eglDestroyContext(m_display, m_context);
        if (m_surface != EGL_NO_SURFACE) eglDestroySurface(m_display, m_surface);
        eglTerminate(m_display);
    }
    m_display = EGL_NO_DISPLAY;
    m_context = EGL_NO_CONTEXT;
    m_surface = EGL_NO_SURFACE;
}

bool Renderer::initShaders() {
    m_prog3D    = linkProgram(kVert3D, kFrag3D);
    m_progCol3D = linkProgram(kVertCol3D, kFragCol3D);
    m_prog2D    = linkProgram(kVert2D, kFrag2D);
    if (!m_prog3D || !m_progCol3D || !m_prog2D) return false;

    m_locMVP      = glGetUniformLocation(m_prog3D, "uMVP");
    m_locModel    = glGetUniformLocation(m_prog3D, "uModel");
    m_locColor    = glGetUniformLocation(m_prog3D, "uColor");
    m_locGlow     = glGetUniformLocation(m_prog3D, "uGlow");
    m_locAlpha    = glGetUniformLocation(m_prog3D, "uAlpha");
    m_locCamPos   = glGetUniformLocation(m_prog3D, "uCamPos");
    m_locFogColor = glGetUniformLocation(m_prog3D, "uFogColor");

    m_locColVP = glGetUniformLocation(m_progCol3D, "uVP");
    m_locOrtho = glGetUniformLocation(m_prog2D, "uOrtho");
    return true;
}

Renderer::Mesh Renderer::uploadMesh(const std::vector<Vertex3D>& verts) {
    Mesh m{};
    m.count = static_cast<GLsizei>(verts.size());
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(Vertex3D), verts.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), reinterpret_cast<void*>(sizeof(glm::vec3)));
    glBindVertexArray(0);
    return m;
}

void Renderer::destroyMesh(Mesh& m) {
    if (m.vbo) glDeleteBuffers(1, &m.vbo);
    if (m.vao) glDeleteVertexArrays(1, &m.vao);
    m = {};
}

void Renderer::initMeshes() {
    auto addBox = [](std::vector<Vertex3D>& out, float hx, float hy, float hz) {
        struct Face { glm::vec3 n; glm::vec3 v[4]; };
        Face faces[6] = {
            {{ 0, 0, 1}, {{-hx,-hy, hz}, { hx,-hy, hz}, { hx, hy, hz}, {-hx, hy, hz}}},
            {{ 0, 0,-1}, {{ hx,-hy,-hz}, {-hx,-hy,-hz}, {-hx, hy,-hz}, { hx, hy,-hz}}},
            {{ 1, 0, 0}, {{ hx,-hy, hz}, { hx,-hy,-hz}, { hx, hy,-hz}, { hx, hy, hz}}},
            {{-1, 0, 0}, {{-hx,-hy,-hz}, {-hx,-hy, hz}, {-hx, hy, hz}, {-hx, hy,-hz}}},
            {{ 0, 1, 0}, {{-hx, hy, hz}, { hx, hy, hz}, { hx, hy,-hz}, {-hx, hy,-hz}}},
            {{ 0,-1, 0}, {{-hx,-hy,-hz}, { hx,-hy,-hz}, { hx,-hy, hz}, {-hx,-hy, hz}}}
        };
        for (const auto& f : faces) {
            out.push_back({f.v[0], f.n}); out.push_back({f.v[1], f.n}); out.push_back({f.v[2], f.n});
            out.push_back({f.v[0], f.n}); out.push_back({f.v[2], f.n}); out.push_back({f.v[3], f.n});
        }
    };

    { std::vector<Vertex3D> v; addBox(v, 0.28f, 0.28f, 0.28f); m_cubeMesh = uploadMesh(v); }

    {
        std::vector<Vertex3D> v;
        addBox(v, 0.25f, 0.25f, 0.26f);
        glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(45.0f), glm::vec3(0, 0, 1));
        for (auto& vert : v) {
            vert.pos    = glm::vec3(rot * glm::vec4(vert.pos, 1.0f));
            vert.normal = glm::normalize(glm::vec3(rot * glm::vec4(vert.normal, 0.0f)));
        }
        m_diamondMesh = uploadMesh(v);
    }

    { std::vector<Vertex3D> v; addBox(v, 0.38f, 0.20f, 0.24f); m_wideBarMesh = uploadMesh(v); }

    {
        std::vector<Vertex3D> v;
        glm::vec3 apex(0.0f, 1.0f, 0.0f);
        glm::vec3 b[4] = {{-0.5f,0,0.5f}, {0.5f,0,0.5f}, {0.5f,0,-0.5f}, {-0.5f,0,-0.5f}};
        for (int i = 0; i < 4; ++i) {
            glm::vec3 p0 = b[i], p1 = b[(i + 1) % 4];
            glm::vec3 n  = glm::normalize(glm::cross(p1 - p0, apex - p0));
            v.push_back({p0, n}); v.push_back({p1, n}); v.push_back({apex, n});
        }
        m_pyramidMesh = uploadMesh(v);
    }

    {
        std::vector<Vertex3D> v;
        glm::vec3 n(0, 0, 1);
        float z = 0.01f;
        v.push_back({{ 0.00f,  0.18f, z}, n});
        v.push_back({{-0.17f, -0.02f, z}, n});
        v.push_back({{ 0.17f, -0.02f, z}, n});
        v.push_back({{-0.11f, -0.07f, z}, n});
        v.push_back({{ 0.11f, -0.07f, z}, n});
        v.push_back({{ 0.11f, -0.14f, z}, n});
        v.push_back({{-0.11f, -0.07f, z}, n});
        v.push_back({{ 0.11f, -0.14f, z}, n});
        v.push_back({{-0.11f, -0.14f, z}, n});
        m_arrowMesh = uploadMesh(v);
    }

    {
        std::vector<Vertex3D> v;
        glm::vec3 n(0, 0, 1);
        float z = 0.01f, r = 0.12f;
        for (int i = 0; i < 8; ++i) {
            float a0 = static_cast<float>(i) * (kTwoPi / 8.0f);
            float a1 = static_cast<float>(i + 1) * (kTwoPi / 8.0f);
            v.push_back({{0, 0, z}, n});
            v.push_back({{std::cos(a0) * r, std::sin(a0) * r, z}, n});
            v.push_back({{std::cos(a1) * r, std::sin(a1) * r, z}, n});
        }
        m_dotMesh = uploadMesh(v);
    }

    {
        std::vector<Vertex3D> v;
        constexpr int segs = 12;
        for (int i = 0; i < segs; ++i) {
            float a0 = static_cast<float>(i) * (kTwoPi / segs);
            float a1 = static_cast<float>(i + 1) * (kTwoPi / segs);
            glm::vec3 n0(std::cos(a0), std::sin(a0), 0.0f);
            glm::vec3 n1(std::cos(a1), std::sin(a1), 0.0f);
            v.push_back({{n0.x,n0.y,0}, n0}); v.push_back({{n1.x,n1.y,0}, n1}); v.push_back({{n1.x,n1.y,1}, n1});
            v.push_back({{n0.x,n0.y,0}, n0}); v.push_back({{n1.x,n1.y,1}, n1}); v.push_back({{n0.x,n0.y,1}, n0});
        }
        m_cylinderMesh = uploadMesh(v);
    }

    glGenVertexArrays(1, &m_dyn3DVao);
    glGenBuffers(1, &m_dyn3DVbo);
    glBindVertexArray(m_dyn3DVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_dyn3DVbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(VertexColor3D), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(VertexColor3D), reinterpret_cast<void*>(sizeof(glm::vec3)));
    glBindVertexArray(0);

    glGenVertexArrays(1, &m_uiVao);
    glGenBuffers(1, &m_uiVbo);
    glBindVertexArray(m_uiVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_uiVbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex2D), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex2D), reinterpret_cast<void*>(sizeof(glm::vec2)));
    glBindVertexArray(0);
}

void Renderer::renderSkyBackdrop(StageTheme theme, const ThemeSpec& spec, float beatEnergy, float timeSec) {
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    m_uiVerts.clear();

    float p = beatEnergy * 0.04f;
    glm::vec4 topCol(spec.skyTop + glm::vec3(p * 0.4f, p * 0.3f, p * 0.6f), 1.0f);
    glm::vec4 horCol(spec.skyHorizon + glm::vec3(p * 0.5f, p * 0.35f, p * 0.45f), 1.0f);
    glm::vec4 groundCol(spec.isBright ? (spec.fogColor * 0.45f) : (spec.skyTop * 0.7f), 1.0f);

    pushQuad2D(0.0f, 0.0f, kVirtualW, kVirtualH * 0.58f, topCol, topCol, horCol, horCol);
    pushQuad2D(0.0f, kVirtualH * 0.58f, kVirtualW, kVirtualH, horCol, horCol, groundCol, groundCol);

    // Starfield for dark night/space themes
    if (theme == StageTheme::MidnightSakura || theme == StageTheme::CosmicNebula) {
        int starCount = (theme == StageTheme::CosmicNebula) ? 65 : 35;
        for (int s = 0; s < starCount; ++s) {
            uint32_t h1 = slotHash(s, 11);
            uint32_t h2 = slotHash(s, 29);
            float sx = static_cast<float>(h1 % 1260) + 10.0f;
            float sy = static_cast<float>(h2 % 370) + 12.0f;
            float tw = 0.45f + 0.55f * std::sin(timeSec * (1.8f + static_cast<float>(s % 5) * 0.4f) + static_cast<float>(s));
            float sz = (s % 4 == 0) ? 3.2f : 2.0f;
            glm::vec4 sc = (theme == StageTheme::CosmicNebula && s % 3 == 0)
                               ? glm::vec4(0.55f, 0.95f, 1.0f, tw * 0.85f)
                               : glm::vec4(1.0f, 0.95f, 1.0f, tw * 0.80f);
            pushQuad2D(sx, sy, sx + sz, sy + sz, sc, sc, sc, sc);
        }
    }

    // Celestial horizon orb (Sun on bright worlds, Full Moon on Midnight Sakura, Nebula Planet on Cosmic Nebula)
    if (spec.isBright || theme == StageTheme::MidnightSakura || theme == StageTheme::CosmicNebula) {
        float sx = kVirtualW * 0.5f;
        float sy = (theme == StageTheme::MidnightSakura) ? (kVirtualH * 0.30f) : (kVirtualH * 0.38f);
        float sr = (theme == StageTheme::CosmicNebula) ? (76.0f + beatEnergy * 10.0f) : (56.0f + beatEnergy * 7.0f);
        glm::vec4 coreCol = (theme == StageTheme::MidnightSakura) ? glm::vec4(1.0f, 0.88f, 0.94f, 0.72f)
                          : (theme == StageTheme::CosmicNebula)   ? glm::vec4(0.45f, 0.25f, 0.92f, 0.62f)
                                                                  : glm::vec4(1.0f, 0.94f, 0.78f, 0.58f);
        glm::vec4 rimCol(spec.skyHorizon, 0.0f);
        constexpr int segs = 24;
        for (int i = 0; i < segs; ++i) {
            float a0 = static_cast<float>(i) * (kTwoPi / segs);
            float a1 = static_cast<float>(i + 1) * (kTwoPi / segs);
            m_uiVerts.push_back({{sx, sy}, coreCol});
            m_uiVerts.push_back({{sx + std::cos(a0) * sr, sy + std::sin(a0) * sr}, rimCol});
            m_uiVerts.push_back({{sx + std::cos(a1) * sr, sy + std::sin(a1) * sr}, rimCol});
        }
    }

    flushUI();
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
}

void Renderer::beginFrame(float timeSec, float beatEnergy, StageTheme theme) {
    bool docked = (appletGetOperationMode() == AppletOperationMode_Console);
    m_isDocked  = docked;
    m_width     = docked ? 1920 : 1280;
    m_height    = docked ? 1080 : 720;

    nwindowSetCrop(m_nwin, 0, 0, m_width, m_height);
    glViewport(0, m_fbHeight - m_height, m_width, m_height);

    m_activeThemeSpec = getThemeSpec(theme);
    m_fogColor        = m_activeThemeSpec.fogColor;

    glClearColor(m_activeThemeSpec.skyTop.r, m_activeThemeSpec.skyTop.g, m_activeThemeSpec.skyTop.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    renderSkyBackdrop(theme, m_activeThemeSpec, beatEnergy, timeSec);

    float sway = std::sin(timeSec * 0.55f) * 0.04f;
    m_camPos = glm::vec3(sway, 1.78f, 3.25f);
    m_view = glm::lookAt(m_camPos, glm::vec3(0.0f, 1.25f, -8.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    m_proj = glm::perspective(glm::radians(58.0f), static_cast<float>(m_width) / static_cast<float>(m_height), 0.1f, 90.0f);
    m_vp   = m_proj * m_view;

    glEnable(GL_DEPTH_TEST);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void Renderer::endFrame() {
    eglSwapBuffers(m_display, m_surface);
}

void Renderer::drawMesh3D(const Mesh& mesh, const glm::mat4& model, const glm::vec3& color, float glow, float alpha) {
    glm::mat4 mvp = m_vp * model;
    glUseProgram(m_prog3D);
    glUniformMatrix4fv(m_locMVP, 1, GL_FALSE, glm::value_ptr(mvp));
    glUniformMatrix4fv(m_locModel, 1, GL_FALSE, glm::value_ptr(model));
    glUniform3fv(m_locColor, 1, glm::value_ptr(color));
    glUniform1f(m_locGlow, glow);
    glUniform1f(m_locAlpha, alpha);
    glUniform3fv(m_locCamPos, 1, glm::value_ptr(m_camPos));
    glUniform3fv(m_locFogColor, 1, glm::value_ptr(m_fogColor));

    glBindVertexArray(mesh.vao);
    glDrawArrays(GL_TRIANGLES, 0, mesh.count);
}

void Renderer::drawCylinderSegment(const glm::vec3& p0, const glm::vec3& p1, float radius,
                                   const glm::vec3& color, float glow, float alpha) {
    glm::vec3 dir = p1 - p0;
    float len = glm::length(dir);
    if (len < 0.001f) return;
    glm::vec3 fwd    = dir / len;
    glm::vec3 up     = (std::fabs(fwd.y) < 0.95f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    glm::vec3 right  = glm::normalize(glm::cross(up, fwd));
    glm::vec3 realUp = glm::cross(fwd, right);

    glm::mat4 basis(1.0f);
    basis[0] = glm::vec4(right, 0.0f);
    basis[1] = glm::vec4(realUp, 0.0f);
    basis[2] = glm::vec4(fwd, 0.0f);

    glm::mat4 m = glm::translate(glm::mat4(1.0f), p0) * basis;
    m = glm::scale(m, glm::vec3(radius, radius, len * 1.04f));
    drawMesh3D(m_cylinderMesh, m, color, glow, alpha);
}

void Renderer::flushColor3D(GLenum mode) {
    if (m_dyn3DVerts.empty()) return;
    glUseProgram(m_progCol3D);
    glUniformMatrix4fv(m_locColVP, 1, GL_FALSE, glm::value_ptr(m_vp));
    glBindVertexArray(m_dyn3DVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_dyn3DVbo);
    glBufferData(GL_ARRAY_BUFFER, m_dyn3DVerts.size() * sizeof(VertexColor3D), m_dyn3DVerts.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(mode, 0, static_cast<GLsizei>(m_dyn3DVerts.size()));
    m_dyn3DVerts.clear();
}

void Renderer::renderStage(float timeSec, float scrollDist, float beatEnergy, StageTheme theme) {
    const ThemeSpec spec = getThemeSpec(theme);

    // 1. Solid Ground / Highway Runway
    {
        glm::vec3 roadCol = spec.isBright ? glm::vec3(0.14f, 0.17f, 0.24f) : glm::vec3(0.03f, 0.035f, 0.075f);
        glm::mat4 roadM = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -0.05f, -24.0f));
        roadM = glm::scale(roadM, glm::vec3(6.4f, 0.10f, 110.0f));
        drawMesh3D(m_cubeMesh, roadM, roadCol, 0.02f, 0.92f);

        if (theme == StageTheme::AlpineMountains) {
            glm::mat4 g = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -0.14f, -26.0f));
            g = glm::scale(g, glm::vec3(96.0f, 0.10f, 120.0f));
            drawMesh3D(m_cubeMesh, g, glm::vec3(0.84f, 0.91f, 0.98f), 0.08f, 1.0f);
        } else if (theme == StageTheme::SunsetVillage) {
            glm::mat4 g = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -0.14f, -26.0f));
            g = glm::scale(g, glm::vec3(96.0f, 0.10f, 120.0f));
            drawMesh3D(m_cubeMesh, g, glm::vec3(0.28f, 0.36f, 0.18f), 0.04f, 1.0f);
        } else if (theme == StageTheme::EmeraldValley) {
            glm::mat4 g = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -0.14f, -26.0f));
            g = glm::scale(g, glm::vec3(96.0f, 0.10f, 120.0f));
            drawMesh3D(m_cubeMesh, g, glm::vec3(0.22f, 0.62f, 0.30f), 0.06f, 1.0f);
        } else if (theme == StageTheme::MidnightSakura) {
            glm::mat4 g = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -0.14f, -26.0f));
            g = glm::scale(g, glm::vec3(96.0f, 0.10f, 120.0f));
            drawMesh3D(m_cubeMesh, g, glm::vec3(0.08f, 0.06f, 0.14f), 0.04f, 1.0f);
        }
    }

    // 2. Seamless Continuous Perspective Track Grid (using monotonic scrollDist)
    float gridSpacing = 2.0f;
    float gridSub = scrollDist - std::floor(scrollDist / gridSpacing) * gridSpacing;
    m_dyn3DVerts.clear();
    glm::vec4 grid1(spec.gridPrimary,   spec.isBright ? 0.55f : (0.40f + beatEnergy * 0.25f));
    glm::vec4 grid2(spec.gridSecondary, spec.isBright ? 0.35f : (0.46f + beatEnergy * 0.25f));
    glm::vec4 railL(spec.leftColor,  0.94f);
    glm::vec4 railR(spec.rightColor, 0.94f);

    int maxLines = spec.isBright ? 3 : 10;
    for (int i = -maxLines; i <= maxLines; ++i) {
        float x = static_cast<float>(i) * (spec.isBright ? 0.58f : 1.1f);
        glm::vec4 col = (std::abs(i) <= 2) ? grid1 : grid2;
        m_dyn3DVerts.push_back({{x, 0.02f,  4.0f}, col});
        m_dyn3DVerts.push_back({{x, 0.02f, -58.0f}, glm::vec4(col.r, col.g, col.b, 0.0f)});
    }
    float spanX = spec.isBright ? 1.80f : 11.0f;
    for (int i = 0; i < 32; ++i) {
        float z = 4.0f - static_cast<float>(i) * gridSpacing + gridSub;
        float fade = std::clamp(1.0f - (-z / 56.0f), 0.0f, 1.0f);
        glm::vec4 col(spec.gridSecondary, fade * (spec.isBright ? 0.42f : (0.46f + beatEnergy * 0.28f)));
        m_dyn3DVerts.push_back({{-spanX, 0.02f, z}, col});
        m_dyn3DVerts.push_back({{ spanX, 0.02f, z}, col});
    }

    m_dyn3DVerts.push_back({{-1.78f, 0.03f,  3.5f}, railL});
    m_dyn3DVerts.push_back({{-1.78f, 0.03f, -54.0f}, glm::vec4(spec.leftColor, 0.0f)});
    m_dyn3DVerts.push_back({{ 1.78f, 0.03f,  3.5f}, railR});
    m_dyn3DVerts.push_back({{ 1.78f, 0.03f, -54.0f}, glm::vec4(spec.rightColor, 0.0f)});

    glm::vec4 hitLine(1.0f, 1.0f, 1.0f, 0.68f + beatEnergy * 0.28f);
    m_dyn3DVerts.push_back({{-1.78f, 0.04f, 0.0f}, hitLine});
    m_dyn3DVerts.push_back({{ 1.78f, 0.04f, 0.0f}, hitLine});

    glBlendFunc(GL_SRC_ALPHA, spec.isBright ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE);
    flushColor3D(GL_LINES);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // 3. ZERO-POP SEAMLESS WORLD PROPS across all 6 themes!
    // Each prop is bound to its persistent monotonic `worldId = baseSlot + k` so props spawn
    // far beyond fog (z = -62) and travel smoothly behind the camera (z = +5) without EVER morphing or jumping!
    constexpr float kSpacing  = 7.0f;
    constexpr int   kNumSlots = 10;
    int   baseSlot  = static_cast<int>(std::floor(scrollDist / kSpacing));
    float subOffset = scrollDist - static_cast<float>(baseSlot) * kSpacing;

    for (int k = 0; k < kNumSlots; ++k) {
        int   worldId = baseSlot + k;
        float z       = 4.5f - static_cast<float>(k) * kSpacing + subOffset;

        // Smooth distant horizon scale-in so even huge props appear completely smoothly out of fog
        float fadeIn = std::clamp((62.0f + z) / 14.0f, 0.0f, 1.0f);
        if (fadeIn <= 0.01f) continue;

        if (theme == StageTheme::CyberpunkCity) {
            float pulse = 0.25f + beatEnergy * 0.55f;
            glm::vec3 cL = (worldId % 2 == 0) ? spec.leftColor  : spec.rightColor;
            glm::vec3 cR = (worldId % 2 == 0) ? spec.rightColor : spec.leftColor;
            float h = 3.6f + static_cast<float>(slotHash(worldId, 1) % 3) * 0.65f + beatEnergy * 0.85f;

            glm::mat4 mL = glm::translate(glm::mat4(1.0f), glm::vec3(-4.2f, h * 0.5f, z));
            mL = glm::scale(mL, glm::vec3(0.32f, h * 1.8f, 0.32f));
            drawMesh3D(m_cubeMesh, mL, cL * 0.72f, pulse, 0.94f * fadeIn);

            glm::mat4 mR = glm::translate(glm::mat4(1.0f), glm::vec3(4.2f, h * 0.5f, z));
            mR = glm::scale(mR, glm::vec3(0.32f, h * 1.8f, 0.32f));
            drawMesh3D(m_cubeMesh, mR, cR * 0.72f, pulse, 0.94f * fadeIn);

            float bhL = 5.2f + static_cast<float>(slotHash(worldId, 2) % 5) * 1.8f;
            float bhR = 5.0f + static_cast<float>(slotHash(worldId, 3) % 5) * 1.8f;
            glm::mat4 bL = glm::translate(glm::mat4(1.0f), glm::vec3(-8.8f, bhL * 0.5f, z - 1.5f));
            bL = glm::scale(bL, glm::vec3(2.8f, bhL * 1.8f, 2.8f));
            drawMesh3D(m_cubeMesh, bL, glm::vec3(0.08f, 0.10f, 0.22f), 0.12f, fadeIn);

            glm::mat4 bR = glm::translate(glm::mat4(1.0f), glm::vec3(8.8f, bhR * 0.5f, z - 0.8f));
            bR = glm::scale(bR, glm::vec3(2.8f, bhR * 1.8f, 2.8f));
            drawMesh3D(m_cubeMesh, bR, glm::vec3(0.11f, 0.08f, 0.22f), 0.12f, fadeIn);

            glm::mat4 mTop = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 4.7f, z));
            mTop = glm::scale(mTop, glm::vec3(15.2f, 0.16f, 0.24f));
            drawMesh3D(m_cubeMesh, mTop, spec.accentColor, 0.35f + beatEnergy * 0.4f, 0.88f * fadeIn);

        } else if (theme == StageTheme::MidnightSakura) {
            for (int side = -1; side <= 1; side += 2) {
                uint32_t sh = slotHash(worldId, side > 0 ? 10 : 20);
                float px = static_cast<float>(side) * 5.2f;
                // Glowing crimson-lacquer pagoda / torii pillars in moonlit dark night
                glm::mat4 post = glm::translate(glm::mat4(1.0f), glm::vec3(px, 1.45f, z));
                post = glm::scale(post, glm::vec3(0.65f, 5.2f, 0.65f));
                drawMesh3D(m_cubeMesh, post, glm::vec3(0.68f, 0.12f, 0.26f), 0.25f, fadeIn);

                glm::mat4 tier1 = glm::translate(glm::mat4(1.0f), glm::vec3(px, 2.5f, z));
                tier1 = glm::scale(tier1, glm::vec3(2.8f, 0.85f, 2.8f));
                drawMesh3D(m_pyramidMesh, tier1, glm::vec3(0.14f, 0.10f, 0.26f), 0.12f, fadeIn);

                glm::mat4 tier2 = glm::translate(glm::mat4(1.0f), glm::vec3(px, 3.3f, z));
                tier2 = glm::scale(tier2, glm::vec3(2.0f, 0.9f, 2.0f));
                drawMesh3D(m_pyramidMesh, tier2, glm::vec3(0.14f, 0.10f, 0.26f), 0.12f, fadeIn);

                // Warm hanging lantern orb
                glm::mat4 lan = glm::translate(glm::mat4(1.0f), glm::vec3(px - static_cast<float>(side) * 1.25f, 2.0f, z));
                lan = glm::scale(lan, glm::vec3(0.55f, 0.72f, 0.55f));
                drawMesh3D(m_diamondMesh, lan, glm::vec3(1.0f, 0.62f, 0.30f), 0.85f + beatEnergy * 0.4f, fadeIn);

                // Illuminated floating sakura blossom clusters
                float bx = static_cast<float>(side) * (3.2f + static_cast<float>(sh % 3) * 0.5f);
                float by = 1.9f + static_cast<float>((sh >> 4) % 3) * 0.55f + std::sin(timeSec * 1.4f + static_cast<float>(worldId)) * 0.15f;
                glm::mat4 blos = glm::translate(glm::mat4(1.0f), glm::vec3(bx, by, z - 3.0f));
                blos = glm::scale(blos, glm::vec3(1.5f, 1.2f, 1.5f));
                drawMesh3D(m_diamondMesh, blos, glm::vec3(1.0f, 0.52f, 0.78f), 0.55f + beatEnergy * 0.35f, 0.90f * fadeIn);
            }

        } else if (theme == StageTheme::CosmicNebula) {
            // Deep space crystalline nebula spires, floating asteroids & glowing warp gates!
            for (int side = -1; side <= 1; side += 2) {
                uint32_t sh = slotHash(worldId, side > 0 ? 31 : 47);
                float ax = static_cast<float>(side) * (4.4f + static_cast<float>(sh % 4) * 1.4f);
                float ay = 1.2f + static_cast<float>((sh >> 3) % 5) * 0.85f + std::sin(timeSec * 1.2f + static_cast<float>(worldId)) * 0.25f;
                float sc = 1.0f + static_cast<float>((sh >> 6) % 3) * 0.55f;

                // Glowing crystal shard
                glm::mat4 cry = glm::translate(glm::mat4(1.0f), glm::vec3(ax, ay, z));
                cry = glm::rotate(cry, timeSec * 0.65f + static_cast<float>(worldId), glm::vec3(0.3f, 1.0f, 0.2f));
                cry = glm::scale(cry, glm::vec3(sc * 0.9f, sc * 2.1f, sc * 0.9f));
                glm::vec3 col = ((worldId + (side > 0 ? 1 : 0)) % 2 == 0) ? spec.leftColor : spec.rightColor;
                drawMesh3D(m_diamondMesh, cry, col, 0.55f + beatEnergy * 0.45f, 0.92f * fadeIn);

                // Distant dark metallic space asteroid
                float rx = static_cast<float>(side) * (10.5f + static_cast<float>(sh % 3) * 2.0f);
                float ry = 2.4f + static_cast<float>((sh >> 8) % 4) * 1.3f;
                glm::mat4 ast = glm::translate(glm::mat4(1.0f), glm::vec3(rx, ry, z - 2.5f));
                ast = glm::rotate(ast, timeSec * 0.35f + static_cast<float>(worldId), glm::vec3(1.0f, 0.5f, 0.4f));
                ast = glm::scale(ast, glm::vec3(2.8f, 2.2f, 2.5f));
                drawMesh3D(m_diamondMesh, ast, glm::vec3(0.22f, 0.20f, 0.36f), 0.14f, fadeIn);
            }
            // Cosmic warp ring arch every 2nd world slot
            if (worldId % 2 == 0) {
                m_dyn3DVerts.clear();
                constexpr int segs = 16;
                float rad = 4.6f + beatEnergy * 0.22f;
                glm::vec4 rCol(spec.accentColor, 0.55f * fadeIn);
                for (int s = 0; s < segs; ++s) {
                    float a0 = static_cast<float>(s) * (kTwoPi / segs);
                    float a1 = static_cast<float>(s + 1) * (kTwoPi / segs);
                    m_dyn3DVerts.push_back({{std::cos(a0) * rad, 1.9f + std::sin(a0) * rad * 0.72f, z}, rCol});
                    m_dyn3DVerts.push_back({{std::cos(a1) * rad, 1.9f + std::sin(a1) * rad * 0.72f, z}, rCol});
                }
                glBlendFunc(GL_SRC_ALPHA, GL_ONE);
                flushColor3D(GL_LINES);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            }

        } else if (theme == StageTheme::AlpineMountains) {
            for (int side = -1; side <= 1; side += 2) {
                uint32_t sh = slotHash(worldId, side > 0 ? 5 : 9);
                float mh = 7.5f + static_cast<float>(sh % 4) * 2.1f;
                float mx = static_cast<float>(side) * (10.5f + static_cast<float>((sh >> 2) % 2) * 2.2f);
                glm::mat4 baseM = glm::translate(glm::mat4(1.0f), glm::vec3(mx, -0.1f, z - 2.0f));
                baseM = glm::scale(baseM, glm::vec3(11.0f, mh, 10.0f));
                drawMesh3D(m_pyramidMesh, baseM, glm::vec3(0.36f, 0.46f, 0.58f), 0.05f, fadeIn);

                glm::mat4 capM = glm::translate(glm::mat4(1.0f), glm::vec3(mx, mh * 0.62f, z - 2.0f));
                capM = glm::scale(capM, glm::vec3(4.3f, mh * 0.40f, 4.0f));
                drawMesh3D(m_pyramidMesh, capM, glm::vec3(0.95f, 0.98f, 1.00f), 0.18f, fadeIn);

                float tx = static_cast<float>(side) * (3.9f + static_cast<float>((sh >> 4) % 2) * 1.1f);
                glm::mat4 trunk = glm::translate(glm::mat4(1.0f), glm::vec3(tx, 0.35f, z));
                trunk = glm::scale(trunk, glm::vec3(0.32f, 1.3f, 0.32f));
                drawMesh3D(m_cubeMesh, trunk, glm::vec3(0.35f, 0.22f, 0.14f), 0.02f, fadeIn);

                glm::mat4 pine = glm::translate(glm::mat4(1.0f), glm::vec3(tx, 0.65f, z));
                pine = glm::scale(pine, glm::vec3(1.55f, 2.6f + beatEnergy * 0.25f, 1.55f));
                drawMesh3D(m_pyramidMesh, pine, glm::vec3(0.10f, 0.42f, 0.28f), 0.06f, fadeIn);
            }

        } else if (theme == StageTheme::SunsetVillage) {
            for (int side = -1; side <= 1; side += 2) {
                uint32_t sh = slotHash(worldId, side > 0 ? 13 : 27);
                float hx = static_cast<float>(side) * 12.0f;
                glm::mat4 hill = glm::translate(glm::mat4(1.0f), glm::vec3(hx, -0.1f, z - 3.0f));
                hill = glm::scale(hill, glm::vec3(14.0f, 4.8f + static_cast<float>(sh % 3) * 0.8f, 12.0f));
                drawMesh3D(m_pyramidMesh, hill, glm::vec3(0.38f, 0.42f, 0.20f), 0.05f, fadeIn);

                float cx = static_cast<float>(side) * 5.0f;
                if (((worldId + (side > 0 ? 1 : 0)) & 1) == 0) {
                    glm::mat4 wall = glm::translate(glm::mat4(1.0f), glm::vec3(cx, 0.85f, z));
                    wall = glm::scale(wall, glm::vec3(3.2f, 3.0f, 3.2f));
                    drawMesh3D(m_cubeMesh, wall, glm::vec3(0.86f, 0.76f, 0.62f), 0.06f, fadeIn);

                    glm::mat4 roof = glm::translate(glm::mat4(1.0f), glm::vec3(cx, 1.65f, z));
                    roof = glm::scale(roof, glm::vec3(2.4f, 1.4f, 2.4f));
                    drawMesh3D(m_pyramidMesh, roof, glm::vec3(0.72f, 0.26f, 0.16f), 0.08f, fadeIn);

                    glm::mat4 win = glm::translate(glm::mat4(1.0f), glm::vec3(cx - static_cast<float>(side) * 0.92f, 0.92f, z));
                    win = glm::scale(win, glm::vec3(0.15f, 0.9f, 0.9f));
                    drawMesh3D(m_cubeMesh, win, glm::vec3(1.0f, 0.84f, 0.35f), 0.65f + beatEnergy * 0.35f, fadeIn);
                } else {
                    glm::mat4 trunk = glm::translate(glm::mat4(1.0f), glm::vec3(cx * 0.82f, 0.55f, z));
                    trunk = glm::scale(trunk, glm::vec3(0.45f, 2.0f, 0.45f));
                    drawMesh3D(m_cubeMesh, trunk, glm::vec3(0.40f, 0.24f, 0.14f), 0.02f, fadeIn);

                    glm::mat4 foliage = glm::translate(glm::mat4(1.0f), glm::vec3(cx * 0.82f, 1.85f, z));
                    foliage = glm::scale(foliage, glm::vec3(2.4f, 2.2f, 2.4f));
                    drawMesh3D(m_diamondMesh, foliage, glm::vec3(0.32f, 0.56f, 0.22f), 0.08f, fadeIn);
                }
            }

        } else if (theme == StageTheme::EmeraldValley) {
            for (int side = -1; side <= 1; side += 2) {
                uint32_t sh = slotHash(worldId, side > 0 ? 41 : 59);
                float hx = static_cast<float>(side) * 10.5f;
                glm::mat4 hill = glm::translate(glm::mat4(1.0f), glm::vec3(hx, -0.1f, z - 2.0f));
                hill = glm::scale(hill, glm::vec3(11.5f, 4.8f + static_cast<float>(sh % 3) * 1.1f, 10.5f));
                drawMesh3D(m_pyramidMesh, hill, glm::vec3(0.18f, 0.64f, 0.32f), 0.08f, fadeIn);

                float cx = static_cast<float>(side) * 3.8f;
                float cy = 1.6f + std::sin(timeSec * 2.2f + static_cast<float>(worldId) * 1.1f) * 0.30f + beatEnergy * 0.35f;
                glm::mat4 cry = glm::translate(glm::mat4(1.0f), glm::vec3(cx, cy, z));
                cry = glm::rotate(cry, timeSec * 1.1f + static_cast<float>(worldId), glm::vec3(0, 1, 0));
                cry = glm::scale(cry, glm::vec3(0.85f, 1.85f, 0.85f));
                drawMesh3D(m_diamondMesh, cry, glm::vec3(0.20f, 0.95f, 0.72f), 0.45f + beatEnergy * 0.4f, 0.94f * fadeIn);
            }
            uint32_t ch = slotHash(worldId, 83);
            float clx = (static_cast<float>(ch % 200) / 100.0f - 1.0f) * 12.0f;
            float cly = 6.8f + static_cast<float>((ch >> 8) % 3) * 0.9f;
            glm::mat4 cl = glm::translate(glm::mat4(1.0f), glm::vec3(clx, cly, z - 4.0f));
            cl = glm::scale(cl, glm::vec3(6.5f, 1.3f, 2.8f));
            drawMesh3D(m_cubeMesh, cl, glm::vec3(0.96f, 0.98f, 1.0f), 0.32f, 0.88f * fadeIn);
        }
    }
}

void Renderer::renderMusicVisualizer(VisualizerStyle style,
                                     const std::array<float, 16>& spectrum,
                                     const std::array<float, 32>& waveform,
                                     float timeSec, float beatEnergy, StageTheme theme) {
    if (style == VisualizerStyle::Off) return;
    const ThemeSpec spec = getThemeSpec(theme);

    if (style == VisualizerStyle::SpectrumBars) {
        for (int i = 0; i < 16; ++i) {
            float amp = std::max(0.08f, spectrum[i]);
            float z   = -3.0f - static_cast<float>(i) * 2.15f;
            float h   = 0.35f + amp * 4.8f;
            float t   = static_cast<float>(i) / 15.0f;
            glm::vec3 colL = glm::mix(spec.leftColor,  spec.accentColor, t);
            glm::vec3 colR = glm::mix(spec.rightColor, spec.accentColor, t);

            glm::mat4 mL = glm::translate(glm::mat4(1.0f), glm::vec3(-2.65f, h * 0.5f, z));
            mL = glm::scale(mL, glm::vec3(0.42f, h * 1.8f, 0.75f));
            drawMesh3D(m_cubeMesh, mL, colL, 0.55f + amp * 0.65f, 0.86f);

            glm::mat4 mR = glm::translate(glm::mat4(1.0f), glm::vec3(2.65f, h * 0.5f, z));
            mR = glm::scale(mR, glm::vec3(0.42f, h * 1.8f, 0.75f));
            drawMesh3D(m_cubeMesh, mR, colR, 0.55f + amp * 0.65f, 0.86f);
        }
    } else if (style == VisualizerStyle::PulseRings) {
        m_dyn3DVerts.clear();
        constexpr int segs = 12;
        for (int rIdx = 0; rIdx < 8; ++rIdx) {
            float amp  = spectrum[(rIdx * 2) % 16];
            float z    = -4.0f - std::fmod(static_cast<float>(rIdx) * 5.2f + timeSec * 5.5f, 41.6f);
            float rad  = 2.6f + amp * 1.6f + beatEnergy * 0.35f;
            float spin = timeSec * (rIdx % 2 == 0 ? 0.45f : -0.45f) + static_cast<float>(rIdx) * 0.3f;
            glm::vec3 c = (rIdx % 2 == 0) ? spec.leftColor : spec.rightColor;
            float fade = std::clamp(1.0f - (-z / 44.0f), 0.15f, 1.0f);
            glm::vec4 col(c, (0.45f + amp * 0.45f) * fade);

            for (int s = 0; s < segs; ++s) {
                float a0 = spin + static_cast<float>(s) * (kTwoPi / segs);
                float a1 = spin + static_cast<float>(s + 1) * (kTwoPi / segs);
                m_dyn3DVerts.push_back({{std::cos(a0) * rad, 1.65f + std::sin(a0) * rad * 0.72f, z}, col});
                m_dyn3DVerts.push_back({{std::cos(a1) * rad, 1.65f + std::sin(a1) * rad * 0.72f, z}, col});
            }
        }
        glDepthMask(GL_FALSE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        flushColor3D(GL_LINES);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_TRUE);
    } else if (style == VisualizerStyle::WaveRibbon) {
        m_dyn3DVerts.clear();
        for (int side = -1; side <= 1; side += 2) {
            glm::vec3 c = (side < 0) ? spec.leftColor : spec.rightColor;
            for (int i = 0; i < 31; ++i) {
                float z0 = -1.5f - static_cast<float>(i) * 1.15f;
                float z1 = -1.5f - static_cast<float>(i + 1) * 1.15f;
                float y0 = 2.0f + waveform[i] * 1.35f + std::sin(timeSec * 3.0f + i * 0.35f) * 0.18f;
                float y1 = 2.0f + waveform[i + 1] * 1.35f + std::sin(timeSec * 3.0f + (i + 1) * 0.35f) * 0.18f;
                float x  = static_cast<float>(side) * 2.85f;
                float a0 = 0.75f * (1.0f - static_cast<float>(i) / 31.0f);
                float a1 = 0.75f * (1.0f - static_cast<float>(i + 1) / 31.0f);
                glm::vec4 c0(c, a0), c1(c, a1);
                glm::vec4 w0(1.0f, 1.0f, 1.0f, a0 * 0.8f);
                glm::vec4 w1(1.0f, 1.0f, 1.0f, a1 * 0.8f);

                m_dyn3DVerts.push_back({{x, y0 - 0.18f, z0}, c0});
                m_dyn3DVerts.push_back({{x, y0 + 0.18f, z0}, w0});
                m_dyn3DVerts.push_back({{x, y1 + 0.18f, z1}, w1});
                m_dyn3DVerts.push_back({{x, y0 - 0.18f, z0}, c0});
                m_dyn3DVerts.push_back({{x, y1 + 0.18f, z1}, w1});
                m_dyn3DVerts.push_back({{x, y1 - 0.18f, z1}, c1});
            }
        }
        glDepthMask(GL_FALSE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        flushColor3D(GL_TRIANGLES);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_TRUE);
    } else if (style == VisualizerStyle::AuroraColumns) {
        m_dyn3DVerts.clear();
        for (int i = 0; i < 16; ++i) {
            float amp = std::max(0.12f, spectrum[i]);
            float u   = (static_cast<float>(i) / 15.0f) * 2.0f - 1.0f;
            float x0  = u * 16.0f;
            float x1  = x0 + 2.2f;
            float z   = -34.0f + std::sin(timeSec * 1.4f + i * 0.6f) * 3.5f;
            float h   = 4.5f + amp * 9.5f;
            glm::vec3 col = glm::mix(spec.leftColor, spec.rightColor, (u + 1.0f) * 0.5f);
            glm::vec4 bot(col, 0.12f + amp * 0.34f);
            glm::vec4 top(spec.accentColor, 0.0f);

            m_dyn3DVerts.push_back({{x0, 0.8f, z}, bot});
            m_dyn3DVerts.push_back({{x1, 0.8f, z}, bot});
            m_dyn3DVerts.push_back({{x1, 0.8f + h, z}, top});
            m_dyn3DVerts.push_back({{x0, 0.8f, z}, bot});
            m_dyn3DVerts.push_back({{x1, 0.8f + h, z}, top});
            m_dyn3DVerts.push_back({{x0, 0.8f + h, z}, top});
        }
        glDepthMask(GL_FALSE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        flushColor3D(GL_TRIANGLES);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_TRUE);
    }
}

void Renderer::renderSideFlash3D(float drumEnergy, float timeSec, StageTheme theme) {
    // Vivid, clearly visible yet eye-safe concert flood beams flanking left & right stage wings
    float intensity = std::clamp(drumEnergy, 0.0f, 1.0f);
    if (intensity < 0.02f) return;

    const ThemeSpec spec = getThemeSpec(theme);
    m_dyn3DVerts.clear();

    for (int i = 0; i < 4; ++i) {
        float z     = -2.2f - static_cast<float>(i) * 6.5f;
        float sway  = std::sin(timeSec * 2.6f + static_cast<float>(i) * 1.3f) * 0.55f;
        float alpha = intensity * (0.62f - static_cast<float>(i) * 0.09f);

        // Bright concert emitter base glow + sweeping sky fan beam
        glm::vec4 cL(spec.flashLeft, alpha);
        glm::vec4 cLCore(glm::mix(spec.flashLeft, palette::White, 0.45f), alpha);
        glm::vec4 cL0(spec.flashLeft, 0.0f);

        m_dyn3DVerts.push_back({{-4.4f, 0.0f, z}, cLCore});
        m_dyn3DVerts.push_back({{-2.3f, 0.0f, z}, cL});
        m_dyn3DVerts.push_back({{-0.8f + sway, 7.8f, z}, cL0});
        m_dyn3DVerts.push_back({{-4.4f, 0.0f, z}, cLCore});
        m_dyn3DVerts.push_back({{-0.8f + sway, 7.8f, z}, cL0});
        m_dyn3DVerts.push_back({{-5.8f + sway, 7.8f, z}, cL0});

        glm::vec4 cR(spec.flashRight, alpha);
        glm::vec4 cRCore(glm::mix(spec.flashRight, palette::White, 0.45f), alpha);
        glm::vec4 cR0(spec.flashRight, 0.0f);

        m_dyn3DVerts.push_back({{2.3f, 0.0f, z}, cR});
        m_dyn3DVerts.push_back({{4.4f, 0.0f, z}, cRCore});
        m_dyn3DVerts.push_back({{5.8f - sway, 7.8f, z}, cR0});
        m_dyn3DVerts.push_back({{2.3f, 0.0f, z}, cR});
        m_dyn3DVerts.push_back({{5.8f - sway, 7.8f, z}, cR0});
        m_dyn3DVerts.push_back({{0.8f - sway, 7.8f, z}, cR0});
    }

    glDepthMask(GL_FALSE);
    glBlendFunc(GL_SRC_ALPHA, spec.isBright ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE);
    flushColor3D(GL_TRIANGLES);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_TRUE);
}

void Renderer::renderMenuShowcaseSabers(float timeSec, float beatEnergy, StageTheme theme) {
    const ThemeSpec spec = getThemeSpec(theme);
    SaberPose leftS{}, rightS{};
    float bob   = std::sin(timeSec * 2.2f) * 0.08f;
    float swing = std::sin(timeSec * 1.4f) * 0.12f;

    leftS.hiltPos       = glm::vec3(-1.35f, 1.05f + bob, -1.6f);
    leftS.bladeDir      = glm::normalize(glm::vec3(0.72f + swing, 0.68f, -0.15f));
    leftS.tipPos        = leftS.hiltPos + leftS.bladeDir * (1.95f + beatEnergy * 0.12f);
    leftS.flexTipPos    = leftS.tipPos + glm::vec3(std::cos(timeSec * 2.8f) * 0.07f, 0.04f, 0.0f);
    leftS.midControlPos = leftS.hiltPos + leftS.bladeDir * 1.00f;

    rightS.hiltPos       = glm::vec3(1.35f, 1.05f - bob, -1.6f);
    rightS.bladeDir      = glm::normalize(glm::vec3(-0.72f - swing, 0.68f, -0.15f));
    rightS.tipPos        = rightS.hiltPos + rightS.bladeDir * (1.95f + beatEnergy * 0.12f);
    rightS.flexTipPos    = rightS.tipPos + glm::vec3(-std::cos(timeSec * 2.8f) * 0.07f, 0.04f, 0.0f);
    rightS.midControlPos = rightS.hiltPos + rightS.bladeDir * 1.00f;

    renderSaber(leftS,  spec.leftColor);
    renderSaber(rightS, spec.rightColor);
}

void Renderer::renderBeatNotes(const std::vector<BeatNote>& notes, float songTime, float noteSpeed,
                               StageTheme theme, PlayStyle playStyle) {
    const ThemeSpec spec = getThemeSpec(theme);

    for (const auto& n : notes) {
        if (n.hit || n.missed) continue;

        float dt = n.timeSec - songTime;
        if (dt > 2.6f || dt < -0.35f) continue;

        float z = -dt * noteSpeed;
        glm::vec3 pos = noteWorldPosition(n.lane, n.row, z);

        float spawnT = std::clamp((2.6f - dt) / 0.35f, 0.0f, 1.0f);
        float scale  = 0.35f + 0.65f * spawnT;

        glm::vec3 col = (n.side == SaberSide::Left) ? spec.leftColor : spec.rightColor;
        if (playStyle == PlayStyle::HandModeBeta) {
            if (n.isDualHandTarget) {
                col = palette::FluxViolet;
            } else if (n.shape == BlockShape::WideBar) {
                col = palette::ElectricYel;
            }
        }
        if (n.shape == BlockShape::Mine) col = glm::vec3(0.22f, 0.10f, 0.12f);

        glm::mat4 model = glm::translate(glm::mat4(1.0f), pos);
        if (playStyle == PlayStyle::HandModeBeta && n.shape == BlockShape::WideBar) {
            // Elongated glowing Flux Rod meant to be sliced by the Flux Tether between both hands
            model = glm::scale(model, glm::vec3(scale * 1.55f, scale * 0.55f, scale * 0.85f));
        } else {
            model = glm::scale(model, glm::vec3(scale));
        }

        const Mesh* bodyMesh = &m_cubeMesh;
        if (n.shape == BlockShape::Diamond || (playStyle == PlayStyle::HandModeBeta && n.isDualHandTarget))
            bodyMesh = &m_diamondMesh;
        else if (n.shape == BlockShape::WideBar)
            bodyMesh = &m_wideBarMesh;

        if (spec.isBright && n.shape != BlockShape::Mine) {
            glm::mat4 rimM = glm::translate(glm::mat4(1.0f), pos + glm::vec3(0.0f, 0.0f, -0.055f * scale));
            if (playStyle == PlayStyle::HandModeBeta && n.shape == BlockShape::WideBar) {
                rimM = glm::scale(rimM, glm::vec3(scale * 1.62f, scale * 0.62f, scale * 0.78f));
            } else {
                rimM = glm::scale(rimM, glm::vec3(scale * 1.07f, scale * 1.07f, scale * 0.86f));
            }
            drawMesh3D(*bodyMesh, rimM, glm::vec3(0.08f, 0.10f, 0.16f), 0.02f, 0.96f);
        }

        drawMesh3D(*bodyMesh, model, col, spec.isBright ? 0.24f : 0.40f, 0.98f);

        if (n.shape == BlockShape::Mine) {
            glm::mat4 coreM = glm::translate(glm::mat4(1.0f), pos + glm::vec3(0.0f, 0.0f, 0.29f * scale));
            coreM = glm::scale(coreM, glm::vec3(scale * 1.1f));
            drawMesh3D(m_dotMesh, coreM, glm::vec3(1.0f, 0.22f, 0.08f), 1.3f, 1.0f);
        } else if (playStyle == PlayStyle::HandModeBeta) {
            // Hand Mode (Beta): clean punch dot emblem (or twin horizontal bars on Flux Rod)
            glm::mat4 faceM = glm::translate(glm::mat4(1.0f), pos + glm::vec3(0.0f, 0.0f, 0.295f * scale));
            faceM = glm::scale(faceM, glm::vec3(scale * (n.isDualHandTarget ? 1.45f : 1.15f)));
            drawMesh3D(m_dotMesh, faceM, palette::White, 1.35f, 1.0f);
        } else {
            glm::mat4 faceM = glm::translate(glm::mat4(1.0f), pos + glm::vec3(0.0f, 0.0f, 0.295f * scale));
            faceM = glm::rotate(faceM, glm::radians(n.angleDeg), glm::vec3(0.0f, 0.0f, 1.0f));
            faceM = glm::scale(faceM, glm::vec3(scale));

            if (n.direction == CutDirection::Any) {
                drawMesh3D(m_dotMesh, faceM, palette::White, 1.25f, 1.0f);
            } else {
                drawMesh3D(m_arrowMesh, faceM, palette::White, 1.25f, 1.0f);
            }
        }
    }
}

void Renderer::renderSaber(const SaberPose& saber, const glm::vec3& color) {
    glm::vec3 p0 = saber.hiltPos;
    glm::vec3 p1 = saber.midControlPos;
    glm::vec3 p2 = saber.flexTipPos;

    glm::vec3 baseDir = p1 - p0;
    float baseLen = glm::length(baseDir);
    if (baseLen < 0.01f) return;
    glm::vec3 fwd = baseDir / baseLen;

    // Sleeker, thinner, realistic VR-scale hilt & blade proportions!
    drawCylinderSegment(p0 - fwd * 0.24f, p0 + fwd * 0.02f, 0.026f, glm::vec3(0.20f, 0.23f, 0.30f), 0.16f, 1.0f);
    drawCylinderSegment(p0 - fwd * 0.025f, p0 + fwd * 0.03f, 0.032f, color, 0.95f, 1.0f);

    constexpr int kSegs = 8;
    glm::vec3 pts[kSegs + 1];
    for (int i = 0; i <= kSegs; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSegs);
        pts[i] = evalQuadBezier(p0, p1, p2, t);
    }

    // Thinner, crisp razor-sharp white-hot inner plasma core
    for (int i = 0; i < kSegs; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSegs);
        float r = (i == kSegs - 1) ? 0.010f : (0.0145f - t * 0.0028f);
        drawCylinderSegment(pts[i], pts[i + 1], r, palette::White, 1.65f, 1.0f);
    }

    // Thinner sleek outer neon plasma sheath
    glDepthMask(GL_FALSE);
    if (m_activeThemeSpec.isBright) {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        for (int i = 0; i < kSegs; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kSegs);
            float r = (i == kSegs - 1) ? 0.026f : (0.036f - t * 0.006f);
            drawCylinderSegment(pts[i], pts[i + 1], r, color, 0.90f, 0.72f);
        }
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    } else {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        for (int i = 0; i < kSegs; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kSegs);
            float r = (i == kSegs - 1) ? 0.025f : (0.035f - t * 0.006f);
            drawCylinderSegment(pts[i], pts[i + 1], r, color, 1.35f, 0.60f);
        }
    }

    // Bold dual-layer afterimage swing trail
    if (saber.trail.size() >= 2) {
        float speedBoost = std::clamp(0.65f + saber.swingSpeed * 0.14f, 0.65f, 1.25f);
        m_dyn3DVerts.clear();
        const size_t n = saber.trail.size();

        for (size_t i = 0; i + 1 < n; ++i) {
            float u0 = 1.0f - static_cast<float>(i) / static_cast<float>(n - 1);
            float u1 = 1.0f - static_cast<float>(i + 1) / static_cast<float>(n - 1);
            float a0 = std::min(0.84f, (u0 * u0) * 0.78f * speedBoost);
            float a1 = std::min(0.84f, (u1 * u1) * 0.78f * speedBoost);

            const auto& s0 = saber.trail[i];
            const auto& s1 = saber.trail[i + 1];

            glm::vec4 hilt0(color, a0 * 0.25f), hilt1(color, a1 * 0.25f);
            glm::vec4 mid0(color,  a0 * 0.72f), mid1(color,  a1 * 0.72f);
            glm::vec4 tip0(glm::mix(color, palette::White, 0.35f), a0);
            glm::vec4 tip1(glm::mix(color, palette::White, 0.35f), a1);

            m_dyn3DVerts.push_back({s0.hilt, hilt0});
            m_dyn3DVerts.push_back({s0.mid,  mid0});
            m_dyn3DVerts.push_back({s1.mid,  mid1});
            m_dyn3DVerts.push_back({s0.hilt, hilt0});
            m_dyn3DVerts.push_back({s1.mid,  mid1});
            m_dyn3DVerts.push_back({s1.hilt, hilt1});

            m_dyn3DVerts.push_back({s0.mid, mid0});
            m_dyn3DVerts.push_back({s0.tip, tip0});
            m_dyn3DVerts.push_back({s1.tip, tip1});
            m_dyn3DVerts.push_back({s0.mid, mid0});
            m_dyn3DVerts.push_back({s1.tip, tip1});
            m_dyn3DVerts.push_back({s1.mid, mid1});

            glm::vec3 innerTip0 = glm::mix(s0.mid, s0.tip, 0.68f);
            glm::vec3 innerTip1 = glm::mix(s1.mid, s1.tip, 0.68f);
            glm::vec4 hot0(1.0f, 1.0f, 1.0f, a0 * 0.64f);
            glm::vec4 hot1(1.0f, 1.0f, 1.0f, a1 * 0.64f);
            glm::vec4 hotIn0(color, a0 * 0.15f), hotIn1(color, a1 * 0.15f);

            m_dyn3DVerts.push_back({innerTip0, hotIn0});
            m_dyn3DVerts.push_back({s0.tip,    hot0});
            m_dyn3DVerts.push_back({s1.tip,    hot1});
            m_dyn3DVerts.push_back({innerTip0, hotIn0});
            m_dyn3DVerts.push_back({s1.tip,    hot1});
            m_dyn3DVerts.push_back({innerTip1, hotIn1});
        }
        flushColor3D(GL_TRIANGLES);
    }

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_TRUE);
}

void Renderer::renderHandModeHandsAndTether(const SaberPose& leftPose, const SaberPose& rightPose,
                                            bool joltActive, float timeSec, StageTheme theme) {
    const ThemeSpec spec = getThemeSpec(theme);
    glm::vec3 cL = joltActive ? palette::ElectricYel : spec.leftColor;
    glm::vec3 cR = joltActive ? palette::ElectricYel : spec.rightColor;
    float pulse = 0.88f + 0.12f * std::sin(timeSec * 12.0f);

    // 1. Sleek Futuristic Cyber Gauntlets / Holographic Energy Fists (Hand Mode Beta)
    auto drawCyberHand = [&](const SaberPose& pose, const glm::vec3& col, float sideSign) {
        // Sculpted dark armored inner glove core (compact, ergonomic VR scale)
        glm::mat4 palm = glm::translate(glm::mat4(1.0f), pose.handPos);
        palm = glm::scale(palm, glm::vec3(0.40f, 0.34f, 0.48f));
        drawMesh3D(m_cubeMesh, palm, glm::vec3(0.11f, 0.13f, 0.20f), 0.22f, 0.96f);

        // Glowing faceted holographic knuckle shield on front face
        glm::mat4 shield = glm::translate(glm::mat4(1.0f), pose.handPos + glm::vec3(0.0f, 0.03f, -0.15f));
        shield = glm::scale(shield, glm::vec3(0.46f, 0.30f, 0.24f));
        drawMesh3D(m_diamondMesh, shield, col, (joltActive ? 1.50f : 1.05f) * pulse, 0.94f);

        // Four sleek cyber-knuckle energy accents across the top ridge
        for (int k = 0; k < 4; ++k) {
            float kx = (-0.09f + static_cast<float>(k) * 0.06f);
            glm::mat4 kn = glm::translate(glm::mat4(1.0f), pose.handPos + glm::vec3(kx, 0.11f, -0.10f));
            kn = glm::scale(kn, glm::vec3(0.08f, 0.07f, 0.12f));
            drawMesh3D(m_cubeMesh, kn, palette::White, 1.35f, 0.95f);
        }

        // Inner-palm glowing Flux Tether emitter core
        glm::vec3 emitterPos = pose.handPos + glm::vec3(-sideSign * 0.12f, 0.0f, -0.02f);
        glm::mat4 orb = glm::translate(glm::mat4(1.0f), emitterPos);
        orb = glm::scale(orb, glm::vec3(0.16f * pulse));
        drawMesh3D(m_diamondMesh, orb, palette::White, 1.65f, 1.0f);

        // Sleek floating neon wrist ring cuff behind palm
        glm::mat4 cuff = glm::translate(glm::mat4(1.0f), pose.handPos + glm::vec3(sideSign * 0.02f, -0.04f, 0.22f));
        cuff = glm::scale(cuff, glm::vec3(0.32f, 0.24f, 0.16f));
        drawMesh3D(m_cubeMesh, cuff, col, 0.85f, 0.90f);

        // Luminous fist punch afterimage trail
        if (pose.trail.size() >= 2) {
            m_dyn3DVerts.clear();
            const size_t n = pose.trail.size();
            for (size_t i = 0; i + 1 < n; ++i) {
                float u0 = 1.0f - static_cast<float>(i) / static_cast<float>(n - 1);
                float u1 = 1.0f - static_cast<float>(i + 1) / static_cast<float>(n - 1);
                glm::vec4 t0(col, u0 * u0 * 0.62f);
                glm::vec4 t1(col, u1 * u1 * 0.62f);
                glm::vec3 o(0.0f, 0.10f, 0.0f);
                m_dyn3DVerts.push_back({pose.trail[i].hand - o,     t0});
                m_dyn3DVerts.push_back({pose.trail[i].hand + o,     t0});
                m_dyn3DVerts.push_back({pose.trail[i + 1].hand + o, t1});
                m_dyn3DVerts.push_back({pose.trail[i].hand - o,     t0});
                m_dyn3DVerts.push_back({pose.trail[i + 1].hand + o, t1});
                m_dyn3DVerts.push_back({pose.trail[i + 1].hand - o, t1});
            }
            glDepthMask(GL_FALSE);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            flushColor3D(GL_TRIANGLES);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_TRUE);
        }
    };

    drawCyberHand(leftPose,  cL, -1.0f);
    drawCyberHand(rightPose, cR,  1.0f);

    // 2. Crackling Luminous FLUX TETHER Energy Beam stretched between Left & Right Palm Emitters!
    glm::vec3 emitL = leftPose.handPos  + glm::vec3( 0.12f, 0.0f, -0.02f);
    glm::vec3 emitR = rightPose.handPos + glm::vec3(-0.12f, 0.0f, -0.02f);

    constexpr int kArcSegs = 12;
    glm::vec3 arcPts[kArcSegs + 1];
    for (int i = 0; i <= kArcSegs; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kArcSegs);
        glm::vec3 base = glm::mix(emitL, emitR, t);
        float amp = std::sin(t * 3.14159f) * (joltActive ? 0.065f : 0.032f);
        float jx = std::sin(timeSec * 30.0f + static_cast<float>(i) * 2.4f) * amp;
        float jy = std::cos(timeSec * 36.0f + static_cast<float>(i) * 1.9f) * amp;
        arcPts[i] = base + glm::vec3(jx, jy, 0.0f);
    }

    // Razor-thin white-hot lightning filament + vibrant glowing plasma aura sheath
    for (int i = 0; i < kArcSegs; ++i) {
        float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(kArcSegs);
        glm::vec3 segCol = joltActive ? palette::ElectricYel : glm::mix(cL, cR, t);
        drawCylinderSegment(arcPts[i], arcPts[i + 1], joltActive ? 0.010f : 0.0065f, palette::White, 1.70f, 1.0f);

        glDepthMask(GL_FALSE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        drawCylinderSegment(arcPts[i], arcPts[i + 1], joltActive ? 0.036f : 0.026f, segCol, 1.40f, 0.72f);
        drawCylinderSegment(arcPts[i], arcPts[i + 1], joltActive ? 0.060f : 0.044f, palette::FluxViolet, 1.10f, 0.28f);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_TRUE);
    }
}

void Renderer::renderEffects(const std::vector<SlicedHalf>& halves, const std::vector<SparkParticle>& sparks) {
    for (const auto& h : halves) {
        float t = std::clamp(h.life / h.maxLife, 0.0f, 1.0f);
        glm::mat4 m = glm::translate(glm::mat4(1.0f), h.pos);
        m = glm::rotate(m, h.rot.x, glm::vec3(1, 0, 0));
        m = glm::rotate(m, h.rot.y, glm::vec3(0, 1, 0));
        m = glm::rotate(m, h.rot.z, glm::vec3(0, 0, 1));
        m = glm::scale(m, glm::vec3(0.9f, 0.45f, 0.9f) * (0.4f + 0.6f * t));
        drawMesh3D(m_cubeMesh, m, h.color, 0.65f, t);
    }

    if (!sparks.empty()) {
        m_dyn3DVerts.clear();
        for (const auto& sp : sparks) {
            float t = std::clamp(sp.life / sp.maxLife, 0.0f, 1.0f);
            glm::vec4 col(sp.color, t);
            glm::vec3 tail = sp.pos - sp.vel * 0.038f;
            m_dyn3DVerts.push_back({sp.pos, glm::vec4(1.0f, 1.0f, 1.0f, t)});
            m_dyn3DVerts.push_back({tail,   col});
        }
        glDepthMask(GL_FALSE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        flushColor3D(GL_LINES);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_TRUE);
    }
}

void Renderer::renderCalibrationPreview(const SaberPose& leftSaber, const SaberPose& rightSaber,
                                        float progress, StageTheme theme) {
    const ThemeSpec spec = getThemeSpec(theme);
    m_dyn3DVerts.clear();
    constexpr int segs = 32;
    float r = 0.65f - progress * 0.15f;
    glm::vec3 ringCol = glm::mix(spec.leftColor, palette::NeonGreen, progress);
    for (int i = 0; i < segs; ++i) {
        float a0 = static_cast<float>(i) * (kTwoPi / segs);
        float a1 = static_cast<float>(i + 1) * (kTwoPi / segs);
        m_dyn3DVerts.push_back({{std::cos(a0) * r, 1.25f + std::sin(a0) * r, -2.0f}, glm::vec4(ringCol, 0.92f)});
        m_dyn3DVerts.push_back({{std::cos(a1) * r, 1.25f + std::sin(a1) * r, -2.0f}, glm::vec4(ringCol, 0.92f)});
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    flushColor3D(GL_LINES);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    renderSaber(leftSaber,  spec.leftColor);
    renderSaber(rightSaber, spec.rightColor);
}

//-----------------------------------------------------------------------------
// 2D UI Engine
//-----------------------------------------------------------------------------

void Renderer::beginUI() {
    glDisable(GL_DEPTH_TEST);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    m_uiVerts.clear();
}

void Renderer::endUI() {
    flushUI();
    glEnable(GL_DEPTH_TEST);
}

void Renderer::pushQuad2D(float x0, float y0, float x1, float y1,
                          const glm::vec4& cTL, const glm::vec4& cTR,
                          const glm::vec4& cBR, const glm::vec4& cBL) {
    m_uiVerts.push_back({{x0, y0}, cTL});
    m_uiVerts.push_back({{x1, y0}, cTR});
    m_uiVerts.push_back({{x1, y1}, cBR});

    m_uiVerts.push_back({{x0, y0}, cTL});
    m_uiVerts.push_back({{x1, y1}, cBR});
    m_uiVerts.push_back({{x0, y1}, cBL});
}

void Renderer::flushUI() {
    if (m_uiVerts.empty()) return;
    glm::mat4 ortho = glm::ortho(0.0f, kVirtualW, kVirtualH, 0.0f, -1.0f, 1.0f);
    glUseProgram(m_prog2D);
    glUniformMatrix4fv(m_locOrtho, 1, GL_FALSE, glm::value_ptr(ortho));
    glBindVertexArray(m_uiVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_uiVbo);
    glBufferData(GL_ARRAY_BUFFER, m_uiVerts.size() * sizeof(Vertex2D), m_uiVerts.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_uiVerts.size()));
    m_uiVerts.clear();
}

void Renderer::drawSideFlashOverlay(float drumEnergy, StageTheme theme) {
    // Much brighter, unmistakable drum-synced side concert glow + vertical neon edge bars
    // while tapering smoothly to 0 before the center playfield so eyes stay completely comfortable!
    float e = std::clamp(drumEnergy, 0.0f, 1.0f);
    if (e < 0.02f) return;

    const ThemeSpec spec = getThemeSpec(theme);
    float outerAlpha = std::min(0.54f, 0.08f + e * 0.48f);
    float w          = 160.0f + e * 115.0f;

    // Left edge wide feathered concert wash + crisp neon rim strip
    glm::vec4 lEdge(spec.flashLeft, outerAlpha);
    glm::vec4 lZero(spec.flashLeft, 0.0f);
    drawRectGradientH(0.0f, 0.0f, w, kVirtualH, lEdge, lZero);
    drawRect(0.0f, 0.0f, 8.0f + e * 10.0f, kVirtualH, glm::vec4(glm::mix(spec.flashLeft, palette::White, 0.5f), std::min(0.85f, e * 0.90f)));

    // Right edge wide feathered concert wash + crisp neon rim strip
    glm::vec4 rEdge(spec.flashRight, outerAlpha);
    glm::vec4 rZero(spec.flashRight, 0.0f);
    drawRectGradientH(kVirtualW - w, 0.0f, w, kVirtualH, rZero, rEdge);
    float rw = 8.0f + e * 10.0f;
    drawRect(kVirtualW - rw, 0.0f, rw, kVirtualH, glm::vec4(glm::mix(spec.flashRight, palette::White, 0.5f), std::min(0.85f, e * 0.90f)));
}

void Renderer::drawJoyConStrapDiagram(float cx, float cy, float timeSec) {
    // Crisp Nintendo-style visual diagram of Left & Right Joy-Cons with wrist straps & tightener lock
    float pulse = 0.72f + 0.28f * std::sin(timeSec * 5.0f);

    auto drawOne = [&](float x, const glm::vec3& col, bool isLeft) {
        // Joy-Con shell
        drawRect(x - 26.0f, cy - 58.0f, 52.0f, 112.0f, glm::vec4(col, 0.92f));
        drawNeonBorder(x - 26.0f, cy - 58.0f, 52.0f, 112.0f, 2.0f, glm::vec4(palette::White, 0.85f));
        // Dark strap rail attached to inner side
        float rx = isLeft ? (x + 26.0f) : (x - 36.0f);
        drawRect(rx, cy - 52.0f, 10.0f, 100.0f, glm::vec4(0.14f, 0.16f, 0.22f, 1.0f));
        // Stick + button hints
        drawRect(x - 9.0f, cy - 36.0f, 18.0f, 18.0f, glm::vec4(0.10f, 0.12f, 0.18f, 1.0f));
        drawRect(x - 6.0f, cy + 4.0f, 12.0f, 12.0f, glm::vec4(0.10f, 0.12f, 0.18f, 1.0f));
        // Wrist strap cord loop below Joy-Con (highlighted glowing electric yellow/green)
        glm::vec4 cordCol(palette::ElectricYel, pulse);
        drawRect(x - 3.0f, cy + 54.0f, 6.0f, 26.0f, cordCol);
        // Strap lock slider bead
        drawRect(x - 10.0f, cy + 72.0f, 20.0f, 10.0f, glm::vec4(palette::NeonGreen, 1.0f));
        // Loop oval
        drawNeonBorder(x - 22.0f, cy + 82.0f, 44.0f, 34.0f, 3.5f, cordCol);
    };

    drawOne(cx - 115.0f, palette::Cyan, true);
    drawOne(cx + 115.0f, palette::Magenta, false);
}

void Renderer::drawRect(float x, float y, float w, float h, const glm::vec4& color) {
    pushQuad2D(x, y, x + w, y + h, color, color, color, color);
}

void Renderer::drawRectGradientV(float x, float y, float w, float h, const glm::vec4& topColor, const glm::vec4& botColor) {
    pushQuad2D(x, y, x + w, y + h, topColor, topColor, botColor, botColor);
}

void Renderer::drawRectGradientH(float x, float y, float w, float h, const glm::vec4& leftColor, const glm::vec4& rightColor) {
    pushQuad2D(x, y, x + w, y + h, leftColor, rightColor, rightColor, leftColor);
}

void Renderer::drawNeonBorder(float x, float y, float w, float h, float t, const glm::vec4& color) {
    drawRect(x, y, w, t, color);
    drawRect(x, y + h - t, w, t, color);
    drawRect(x, y, t, h, color);
    drawRect(x + w - t, y, t, h, color);
}

void Renderer::drawNeonPanel(float x, float y, float w, float h, const glm::vec3& accentColor, float bgAlpha) {
    glm::vec4 topBg(m_activeThemeSpec.panelTopBg, bgAlpha);
    glm::vec4 botBg(m_activeThemeSpec.panelBotBg, bgAlpha);
    drawRectGradientV(x, y, w, h, topBg, botBg);

    drawNeonBorder(x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f, 2.0f, glm::vec4(accentColor, 0.24f));
    drawNeonBorder(x, y, w, h, 2.0f, glm::vec4(accentColor, 0.88f));

    float b = 14.0f;
    glm::vec4 hi(accentColor, 1.0f);
    drawRect(x, y, b, 3.0f, hi);
    drawRect(x, y, 3.0f, b, hi);
    drawRect(x + w - b, y + h - 3.0f, b, 3.0f, hi);
    drawRect(x + w - 3.0f, y + h - b, 3.0f, b, hi);
}

void Renderer::drawProgressBar(float x, float y, float w, float h, float ratio, const glm::vec3& fillColor) {
    ratio = std::clamp(ratio, 0.0f, 1.0f);
    drawRect(x, y, w, h, glm::vec4(0.08f, 0.09f, 0.16f, 0.9f));
    if (ratio > 0.001f) {
        drawRectGradientV(x + 2.0f, y + 2.0f, (w - 4.0f) * ratio, h - 4.0f,
                          glm::vec4(fillColor, 1.0f), glm::vec4(fillColor * 0.55f, 1.0f));
    }
    drawNeonBorder(x, y, w, h, 1.5f, glm::vec4(fillColor, 0.78f));
}

float Renderer::measureTextWidth(float scale, const std::string& text) const {
    if (text.empty()) return 0.0f;
    return static_cast<float>(text.size()) * (6.0f * scale) - scale;
}

void Renderer::drawText(float x, float y, float scale, const std::string& text, const glm::vec4& color, bool glow) {
    float curX = x;
    if (glow) {
        glm::vec4 glowCol(color.r, color.g, color.b, color.a * 0.30f);
        drawText(x - scale * 0.5f, y + scale * 0.5f, scale, text, glowCol, false);
        drawText(x + scale * 0.5f, y - scale * 0.5f, scale, text, glowCol, false);
    }

    for (char c : text) {
        const Glyph5x7& g = getGlyph(c);
        for (int row = 0; row < 7; ++row) {
            uint8_t bits = g.rows[row];
            if (!bits) continue;
            for (int col = 0; col < 5; ++col) {
                if (bits & (1 << (4 - col))) {
                    float px = curX + static_cast<float>(col) * scale;
                    float py = y + static_cast<float>(row) * scale;
                    pushQuad2D(px, py, px + scale, py + scale, color, color, color, color);
                }
            }
        }
        curX += 6.0f * scale;
    }
}

void Renderer::drawTextCentered(float cx, float y, float scale, const std::string& text, const glm::vec4& color, bool glow) {
    float w = measureTextWidth(scale, text);
    drawText(cx - w * 0.5f, y, scale, text, color, glow);
}

} // namespace ss
