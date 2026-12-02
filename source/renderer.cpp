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

out vec4 FragColor;

void main() {
    vec3 N = normalize(vNormal);
    vec3 L = normalize(vec3(0.35, 0.85, 0.55));
    vec3 V = normalize(uCamPos - vWorldPos);

    float diff = max(dot(N, L), 0.0);
    float rim  = pow(1.0 - max(dot(N, V), 0.0), 2.4);

    vec3 base = uColor * (0.28 + 0.72 * diff);
    vec3 neon = uColor * (uGlow + rim * 0.95);
    vec3 col  = base + neon;

    // Subtle distance fog blending into cyberpunk midnight horizon
    float dist = clamp((-vWorldPos.z - 14.0) / 36.0, 0.0, 1.0);
    vec3 fogCol = vec3(0.03, 0.035, 0.08);
    col = mix(col, fogCol, dist * 0.85);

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

// Compact crisp 5x7 uppercase/ASCII bitmap font for ultra-fast batched cyberpunk HUD rendering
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
    nwindowSetDimensions(m_nwin, 1920, 1080);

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
    if (!eglChooseConfig(m_display, fbAttribs, &config, 1, &numConfigs) || numConfigs == 0) {
        return false;
    }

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
    // Lock VSync for smooth tear-free 60 FPS without overclock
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
    m_prog3D = linkProgram(kVert3D, kFrag3D);
    m_progCol3D = linkProgram(kVertCol3D, kFragCol3D);
    m_prog2D = linkProgram(kVert2D, kFrag2D);
    if (!m_prog3D || !m_progCol3D || !m_prog2D) return false;

    m_locMVP    = glGetUniformLocation(m_prog3D, "uMVP");
    m_locModel  = glGetUniformLocation(m_prog3D, "uModel");
    m_locColor  = glGetUniformLocation(m_prog3D, "uColor");
    m_locGlow   = glGetUniformLocation(m_prog3D, "uGlow");
    m_locAlpha  = glGetUniformLocation(m_prog3D, "uAlpha");
    m_locCamPos = glGetUniformLocation(m_prog3D, "uCamPos");

    m_locColVP  = glGetUniformLocation(m_progCol3D, "uVP");
    m_locOrtho  = glGetUniformLocation(m_prog2D, "uOrtho");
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

    // 1. Standard Cube
    {
        std::vector<Vertex3D> v;
        addBox(v, 0.28f, 0.28f, 0.28f);
        m_cubeMesh = uploadMesh(v);
    }

    // 2. Diamond Prism (45-deg rotated faceted block for diagonal accents)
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

    // 3. Wide Bar (chord/heavy beat accent)
    {
        std::vector<Vertex3D> v;
        addBox(v, 0.36f, 0.22f, 0.26f);
        m_wideBarMesh = uploadMesh(v);
    }

    // 4. Glowing Directional Cut Arrow Chevron (pointing UP by default)
    {
        std::vector<Vertex3D> v;
        glm::vec3 n(0, 0, 1);
        float z = 0.01f;
        // Upper chevron triangle
        v.push_back({{ 0.00f,  0.18f, z}, n});
        v.push_back({{-0.17f, -0.02f, z}, n});
        v.push_back({{ 0.17f, -0.02f, z}, n});
        // Inner accent bar below chevron
        v.push_back({{-0.11f, -0.07f, z}, n});
        v.push_back({{ 0.11f, -0.07f, z}, n});
        v.push_back({{ 0.11f, -0.14f, z}, n});
        v.push_back({{-0.11f, -0.07f, z}, n});
        v.push_back({{ 0.11f, -0.14f, z}, n});
        v.push_back({{-0.11f, -0.14f, z}, n});
        m_arrowMesh = uploadMesh(v);
    }

    // 5. Omni-Direction Dot (octagonal glowing core)
    {
        std::vector<Vertex3D> v;
        glm::vec3 n(0, 0, 1);
        float z = 0.01f;
        float r = 0.12f;
        for (int i = 0; i < 8; ++i) {
            float a0 = static_cast<float>(i) * (6.2831853f / 8.0f);
            float a1 = static_cast<float>(i + 1) * (6.2831853f / 8.0f);
            v.push_back({{0.0f, 0.0f, z}, n});
            v.push_back({{std::cos(a0) * r, std::sin(a0) * r, z}, n});
            v.push_back({{std::cos(a1) * r, std::sin(a1) * r, z}, n});
        }
        m_dotMesh = uploadMesh(v);
    }

    // 6. Cylinder along +Z (0..1) for saber hilts & laser blades
    {
        std::vector<Vertex3D> v;
        constexpr int segs = 12;
        for (int i = 0; i < segs; ++i) {
            float a0 = static_cast<float>(i) * (6.2831853f / segs);
            float a1 = static_cast<float>(i + 1) * (6.2831853f / segs);
            glm::vec3 n0(std::cos(a0), std::sin(a0), 0.0f);
            glm::vec3 n1(std::cos(a1), std::sin(a1), 0.0f);
            glm::vec3 p00(n0.x, n0.y, 0.0f);
            glm::vec3 p10(n1.x, n1.y, 0.0f);
            glm::vec3 p01(n0.x, n0.y, 1.0f);
            glm::vec3 p11(n1.x, n1.y, 1.0f);
            v.push_back({p00, n0}); v.push_back({p10, n1}); v.push_back({p11, n1});
            v.push_back({p00, n0}); v.push_back({p11, n1}); v.push_back({p01, n0});
        }
        m_cylinderMesh = uploadMesh(v);
    }

    // Dynamic 3D colored batch VAO
    glGenVertexArrays(1, &m_dyn3DVao);
    glGenBuffers(1, &m_dyn3DVbo);
    glBindVertexArray(m_dyn3DVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_dyn3DVbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(VertexColor3D), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(VertexColor3D), reinterpret_cast<void*>(sizeof(glm::vec3)));
    glBindVertexArray(0);

    // Dynamic 2D UI VAO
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

void Renderer::beginFrame(float timeSec, float beatEnergy) {
    bool docked = (appletGetOperationMode() == AppletOperationMode_Console);
    if (docked != m_isDocked) {
        m_isDocked = docked;
        m_width  = docked ? 1920 : 1280;
        m_height = docked ? 1080 : 720;
        nwindowSetCrop(m_nwin, 0, 0, m_width, m_height);
    }

    glViewport(0, 0, m_width, m_height);

    // Subtle beat-reactive midnight cyberpunk sky pulse
    float p = beatEnergy * 0.04f;
    glClearColor(palette::DeepBg.r + p * 0.5f, palette::DeepBg.g + p * 0.2f, palette::DeepBg.b + p, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // Subtle camera breathing
    float sway = std::sin(timeSec * 0.55f) * 0.05f;
    m_camPos = glm::vec3(sway, 1.78f, 3.25f);
    m_view = glm::lookAt(m_camPos, glm::vec3(0.0f, 1.25f, -8.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    m_proj = glm::perspective(glm::radians(58.0f), static_cast<float>(m_width) / static_cast<float>(m_height), 0.1f, 80.0f);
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

    glBindVertexArray(mesh.vao);
    glDrawArrays(GL_TRIANGLES, 0, mesh.count);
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

void Renderer::renderCyberpunkStage(float timeSec, float beatEnergy, float scrollSpeed) {
    float scrollZ = std::fmod(timeSec * scrollSpeed, 2.0f);

    // 1. Synthwave Perspective Neon Floor Grid
    m_dyn3DVerts.clear();
    glm::vec4 gridCyan(palette::Cyan, 0.34f + beatEnergy * 0.25f);
    glm::vec4 gridPurp(palette::Purple, 0.45f + beatEnergy * 0.25f);
    glm::vec4 railCyan(palette::Cyan, 0.85f);
    glm::vec4 railMag(palette::Magenta, 0.85f);

    // Longitudinal grid lines
    for (int i = -10; i <= 10; ++i) {
        float x = static_cast<float>(i) * 1.1f;
        glm::vec4 col = (std::abs(i) <= 2) ? gridCyan : gridPurp;
        m_dyn3DVerts.push_back({{x, 0.0f,  4.0f}, col});
        m_dyn3DVerts.push_back({{x, 0.0f, -52.0f}, glm::vec4(col.r, col.g, col.b, 0.0f)});
    }
    // Transverse scrolling lines
    for (int i = 0; i < 28; ++i) {
        float z = 4.0f - static_cast<float>(i) * 2.0f + scrollZ;
        float fade = std::clamp(1.0f - (-z / 50.0f), 0.05f, 1.0f);
        glm::vec4 col(palette::Purple.r, palette::Purple.g, palette::Purple.b, fade * (0.45f + beatEnergy * 0.3f));
        m_dyn3DVerts.push_back({{-11.0f, 0.0f, z}, col});
        m_dyn3DVerts.push_back({{ 11.0f, 0.0f, z}, col});
    }
    // Glowing track highway side rails
    m_dyn3DVerts.push_back({{-1.75f, 0.02f,  3.0f}, railCyan});
    m_dyn3DVerts.push_back({{-1.75f, 0.02f, -48.0f}, glm::vec4(palette::Cyan, 0.0f)});
    m_dyn3DVerts.push_back({{ 1.75f, 0.02f,  3.0f}, railMag});
    m_dyn3DVerts.push_back({{ 1.75f, 0.02f, -48.0f}, glm::vec4(palette::Magenta, 0.0f)});

    // Hit-plane neon floor marker at Z = 0
    glm::vec4 hitLine(1.0f, 1.0f, 1.0f, 0.55f + beatEnergy * 0.35f);
    m_dyn3DVerts.push_back({{-1.75f, 0.03f, 0.0f}, hitLine});
    m_dyn3DVerts.push_back({{ 1.75f, 0.03f, 0.0f}, hitLine});

    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    flushColor3D(GL_LINES);

    // 2. Cyberpunk Neon Tunnel Arches & Beat-Reactive Equalizer Towers
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 0; i < 8; ++i) {
        float z = -static_cast<float>(i) * 6.5f + std::fmod(timeSec * scrollSpeed, 6.5f) - 2.0f;
        float pulse = 0.25f + beatEnergy * 0.55f;
        glm::vec3 archCol = (i % 2 == 0) ? palette::Cyan : palette::Magenta;

        // Left & Right neon vertical pillars
        float pillarH = 3.2f + std::sin(timeSec * 3.0f + i * 0.9f) * 0.6f + beatEnergy * 1.4f;
        glm::mat4 mL = glm::translate(glm::mat4(1.0f), glm::vec3(-4.2f, pillarH * 0.5f, z));
        mL = glm::scale(mL, glm::vec3(0.32f, pillarH * 1.8f, 0.32f));
        drawMesh3D(m_cubeMesh, mL, archCol * 0.7f, pulse, 0.92f);

        glm::mat4 mR = glm::translate(glm::mat4(1.0f), glm::vec3(4.2f, pillarH * 0.5f, z));
        mR = glm::scale(mR, glm::vec3(0.32f, pillarH * 1.8f, 0.32f));
        drawMesh3D(m_cubeMesh, mR, ((i % 2 == 0) ? palette::Magenta : palette::Cyan) * 0.7f, pulse, 0.92f);

        // Overhead cyber arch beam
        glm::mat4 mTop = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 4.6f, z));
        mTop = glm::scale(mTop, glm::vec3(15.5f, 0.16f, 0.25f));
        drawMesh3D(m_cubeMesh, mTop, palette::Purple, 0.35f + beatEnergy * 0.4f, 0.85f);
    }
}

void Renderer::renderMenuShowcaseSabers(float timeSec, float beatEnergy) {
    // Dramatic crossing glowing sabers floating in the 3D menu background
    SaberPose leftS{}, rightS{};
    float bob = std::sin(timeSec * 2.2f) * 0.08f;
    float swing = std::sin(timeSec * 1.4f) * 0.12f;

    leftS.hiltPos  = glm::vec3(-1.35f, 1.05f + bob, -1.6f);
    leftS.bladeDir = glm::normalize(glm::vec3(0.72f + swing, 0.68f, -0.15f));
    leftS.tipPos   = leftS.hiltPos + leftS.bladeDir * (1.85f + beatEnergy * 0.12f);

    rightS.hiltPos  = glm::vec3(1.35f, 1.05f - bob, -1.6f);
    rightS.bladeDir = glm::normalize(glm::vec3(-0.72f - swing, 0.68f, -0.15f));
    rightS.tipPos   = rightS.hiltPos + rightS.bladeDir * (1.85f + beatEnergy * 0.12f);

    renderSaber(leftS, palette::Cyan);
    renderSaber(rightS, palette::Magenta);
}

void Renderer::renderBeatNotes(const std::vector<BeatNote>& notes, float songTime, float noteSpeed) {
    for (const auto& n : notes) {
        if (n.hit || n.missed) continue;

        float dt = n.timeSec - songTime;
        if (dt > 2.6f || dt < -0.35f) continue;

        float z = -dt * noteSpeed;
        glm::vec3 pos = noteWorldPosition(n.lane, n.row, z);

        // Smooth pop-in scale when entering from the distance
        float spawnT = std::clamp((2.6f - dt) / 0.35f, 0.0f, 1.0f);
        float scale  = 0.35f + 0.65f * spawnT;

        glm::vec3 col = (n.side == SaberSide::Left) ? palette::Cyan : palette::Magenta;
        if (n.shape == BlockShape::Mine) col = glm::vec3(1.0f, 0.25f, 0.05f);

        glm::mat4 model = glm::translate(glm::mat4(1.0f), pos);
        model = glm::scale(model, glm::vec3(scale));

        const Mesh* bodyMesh = &m_cubeMesh;
        if (n.shape == BlockShape::Diamond) bodyMesh = &m_diamondMesh;
        else if (n.shape == BlockShape::WideBar) bodyMesh = &m_wideBarMesh;

        drawMesh3D(*bodyMesh, model, col, 0.35f, 0.96f);

        // Crisp high-contrast directional arrow or omni-dot on the front face (+Z)
        if (n.shape != BlockShape::Mine) {
            glm::mat4 faceM = glm::translate(glm::mat4(1.0f), pos + glm::vec3(0.0f, 0.0f, 0.29f * scale));
            faceM = glm::rotate(faceM, glm::radians(n.angleDeg), glm::vec3(0.0f, 0.0f, 1.0f));
            faceM = glm::scale(faceM, glm::vec3(scale));

            if (n.direction == CutDirection::Any) {
                drawMesh3D(m_dotMesh, faceM, palette::White, 1.15f, 1.0f);
            } else {
                drawMesh3D(m_arrowMesh, faceM, palette::White, 1.15f, 1.0f);
            }
        }
    }
}

void Renderer::renderSaber(const SaberPose& saber, const glm::vec3& color) {
    glm::vec3 dir = saber.tipPos - saber.hiltPos;
    float len = glm::length(dir);
    if (len < 0.01f) return;
    glm::vec3 fwd = dir / len;

    // Build orthonormal basis with +Z = fwd
    glm::vec3 up = (std::fabs(fwd.y) < 0.95f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    glm::vec3 right = glm::normalize(glm::cross(up, fwd));
    glm::vec3 realUp = glm::cross(fwd, right);

    glm::mat4 basis(1.0f);
    basis[0] = glm::vec4(right, 0.0f);
    basis[1] = glm::vec4(realUp, 0.0f);
    basis[2] = glm::vec4(fwd, 0.0f);

    // 1. Metallic dark cyberpunk hilt (behind hiltPos)
    glm::mat4 hiltM = glm::translate(glm::mat4(1.0f), saber.hiltPos - fwd * 0.24f) * basis;
    hiltM = glm::scale(hiltM, glm::vec3(0.036f, 0.036f, 0.26f));
    drawMesh3D(m_cylinderMesh, hiltM, glm::vec3(0.18f, 0.20f, 0.28f), 0.12f, 1.0f);

    // 2. White-hot inner plasma core
    glm::mat4 coreM = glm::translate(glm::mat4(1.0f), saber.hiltPos) * basis;
    coreM = glm::scale(coreM, glm::vec3(0.022f, 0.022f, len));
    drawMesh3D(m_cylinderMesh, coreM, palette::White, 1.4f, 1.0f);

    // 3. Additive outer neon laser glow sheath
    glDepthMask(GL_FALSE);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glm::mat4 glowM = glm::translate(glm::mat4(1.0f), saber.hiltPos) * basis;
    glowM = glm::scale(glowM, glm::vec3(0.056f, 0.056f, len * 1.02f));
    drawMesh3D(m_cylinderMesh, glowM, color, 1.1f, 0.55f);

    // 4. Dynamic glowing motion trail ribbon
    if (saber.trail.size() >= 2) {
        m_dyn3DVerts.clear();
        for (size_t i = 0; i + 1 < saber.trail.size(); ++i) {
            float a0 = (1.0f - static_cast<float>(i) / static_cast<float>(saber.trail.size())) * 0.45f;
            float a1 = (1.0f - static_cast<float>(i + 1) / static_cast<float>(saber.trail.size())) * 0.45f;
            glm::vec4 c0(color, a0);
            glm::vec4 c1(color, a1);

            const auto& s0 = saber.trail[i];
            const auto& s1 = saber.trail[i + 1];
            m_dyn3DVerts.push_back({s0.hilt, c0 * 0.3f});
            m_dyn3DVerts.push_back({s0.tip,  c0});
            m_dyn3DVerts.push_back({s1.tip,  c1});

            m_dyn3DVerts.push_back({s0.hilt, c0 * 0.3f});
            m_dyn3DVerts.push_back({s1.tip,  c1});
            m_dyn3DVerts.push_back({s1.hilt, c1 * 0.3f});
        }
        flushColor3D(GL_TRIANGLES);
    }

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_TRUE);
}

void Renderer::renderEffects(const std::vector<SlicedHalf>& halves, const std::vector<SparkParticle>& sparks) {
    // Sliced flying block halves
    for (const auto& h : halves) {
        float t = std::clamp(h.life / h.maxLife, 0.0f, 1.0f);
        glm::mat4 m = glm::translate(glm::mat4(1.0f), h.pos);
        m = glm::rotate(m, h.rot.x, glm::vec3(1, 0, 0));
        m = glm::rotate(m, h.rot.y, glm::vec3(0, 1, 0));
        m = glm::rotate(m, h.rot.z, glm::vec3(0, 0, 1));
        m = glm::scale(m, glm::vec3(0.9f, 0.45f, 0.9f) * (0.4f + 0.6f * t));
        drawMesh3D(m_cubeMesh, m, h.color, 0.65f, t);
    }

    // Additive spark bursts
    if (!sparks.empty()) {
        m_dyn3DVerts.clear();
        for (const auto& sp : sparks) {
            float t = std::clamp(sp.life / sp.maxLife, 0.0f, 1.0f);
            glm::vec4 col(sp.color, t);
            glm::vec3 tail = sp.pos - sp.vel * 0.035f;
            m_dyn3DVerts.push_back({sp.pos,  glm::vec4(1.0f, 1.0f, 1.0f, t)});
            m_dyn3DVerts.push_back({tail,    col});
        }
        glDepthMask(GL_FALSE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        flushColor3D(GL_LINES);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_TRUE);
    }
}

void Renderer::renderCalibrationPreview(const SaberPose& leftSaber, const SaberPose& rightSaber, float progress) {
    // Draw glowing target alignment ring straight ahead at Z = -2.2
    m_dyn3DVerts.clear();
    constexpr int segs = 32;
    float r = 0.65f - progress * 0.15f;
    glm::vec3 ringCol = glm::mix(palette::Cyan, palette::NeonGreen, progress);
    for (int i = 0; i < segs; ++i) {
        float a0 = static_cast<float>(i) * (6.2831853f / segs);
        float a1 = static_cast<float>(i + 1) * (6.2831853f / segs);
        m_dyn3DVerts.push_back({{std::cos(a0) * r, 1.25f + std::sin(a0) * r, -2.0f}, glm::vec4(ringCol, 0.9f)});
        m_dyn3DVerts.push_back({{std::cos(a1) * r, 1.25f + std::sin(a1) * r, -2.0f}, glm::vec4(ringCol, 0.9f)});
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    flushColor3D(GL_LINES);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    renderSaber(leftSaber, palette::Cyan);
    renderSaber(rightSaber, palette::Magenta);
}

//-----------------------------------------------------------------------------
// 2D Cyberpunk UI Engine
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

void Renderer::pushQuad2D(float x0, float y0, float x1, float y1, const glm::vec4& cTop, const glm::vec4& cBot) {
    m_uiVerts.push_back({{x0, y0}, cTop});
    m_uiVerts.push_back({{x1, y0}, cTop});
    m_uiVerts.push_back({{x1, y1}, cBot});

    m_uiVerts.push_back({{x0, y0}, cTop});
    m_uiVerts.push_back({{x1, y1}, cBot});
    m_uiVerts.push_back({{x0, y1}, cBot});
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

void Renderer::drawRect(float x, float y, float w, float h, const glm::vec4& color) {
    pushQuad2D(x, y, x + w, y + h, color, color);
}

void Renderer::drawRectGradientV(float x, float y, float w, float h, const glm::vec4& topColor, const glm::vec4& botColor) {
    pushQuad2D(x, y, x + w, y + h, topColor, botColor);
}

void Renderer::drawNeonBorder(float x, float y, float w, float h, float t, const glm::vec4& color) {
    drawRect(x, y, w, t, color);
    drawRect(x, y + h - t, w, t, color);
    drawRect(x, y, t, h, color);
    drawRect(x + w - t, y, t, h, color);
}

void Renderer::drawNeonPanel(float x, float y, float w, float h, const glm::vec3& accentColor, float bgAlpha) {
    // Semi-dark obsidian glass fill with subtle top-to-bottom depth gradient
    glm::vec4 topBg(0.055f, 0.065f, 0.135f, bgAlpha);
    glm::vec4 botBg(0.025f, 0.030f, 0.070f, bgAlpha);
    drawRectGradientV(x, y, w, h, topBg, botBg);

    // Outer subtle neon glow + crisp border
    drawNeonBorder(x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f, 2.0f, glm::vec4(accentColor, 0.22f));
    drawNeonBorder(x, y, w, h, 2.0f, glm::vec4(accentColor, 0.85f));

    // Cyberpunk corner accent brackets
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
    drawNeonBorder(x, y, w, h, 1.5f, glm::vec4(fillColor, 0.75f));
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
                    pushQuad2D(px, py, px + scale, py + scale, color, color);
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
