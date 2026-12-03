#pragma once

#include "input.hpp"
#include "types.hpp"

#include <EGL/egl.h>
#include <array>
#include <glad/glad.h>
#include <string>
#include <vector>

namespace ss {

struct SlicedHalf {
    glm::vec3 pos;
    glm::vec3 vel;
    glm::vec3 rot;
    glm::vec3 rotVel;
    glm::vec3 color;
    float     life    = 0.0f;
    float     maxLife = 0.7f;
};

struct SparkParticle {
    glm::vec3 pos;
    glm::vec3 vel;
    glm::vec3 color;
    float     size    = 0.06f;
    float     life    = 0.0f;
    float     maxLife = 0.45f;
};

struct FloatingPopup {
    std::string text;
    glm::vec3   color;
    glm::vec2   screenPos;
    float       life    = 0.0f;
    float       maxLife = 0.65f;
};

class Renderer {
public:
    Renderer();
    ~Renderer();

    bool init();
    void shutdown();

    void beginFrame(float timeSec, float beatEnergy, StageTheme theme);
    void endFrame();

    // Seamless scrollDist-driven 3D stage for all 6 themes (3 Dark + 3 Bright)
    void renderStage(float timeSec, float scrollDist, float beatEnergy, StageTheme theme);
    void renderMusicVisualizer(VisualizerStyle style,
                               const std::array<float, 16>& spectrum,
                               const std::array<float, 32>& waveform,
                               float timeSec, float beatEnergy, StageTheme theme);
    void renderSideFlash3D(float drumEnergy, float timeSec, StageTheme theme);
    void renderMenuShowcaseSabers(float timeSec, float beatEnergy, StageTheme theme);
    void renderBeatNotes(const std::vector<BeatNote>& notes, float songTime, float noteSpeed,
                         StageTheme theme, PlayStyle playStyle);
    void renderSaber(const SaberPose& saber, const glm::vec3& color);
    void renderHandModeHandsAndTether(const SaberPose& leftPose, const SaberPose& rightPose,
                                      bool joltActive, float timeSec, StageTheme theme);
    void renderEffects(const std::vector<SlicedHalf>& halves, const std::vector<SparkParticle>& sparks);
    void renderCalibrationPreview(const SaberPose& leftSaber, const SaberPose& rightSaber,
                                  float progress, StageTheme theme);

    // 2D UI Engine (Virtual 1280x720 coordinate system)
    void beginUI();
    void endUI();

    void drawSideFlashOverlay(float drumEnergy, StageTheme theme);
    void drawJoyConStrapDiagram(float cx, float cy, float timeSec);
    void drawRect(float x, float y, float w, float h, const glm::vec4& color);
    void drawRectGradientV(float x, float y, float w, float h, const glm::vec4& topColor, const glm::vec4& botColor);
    void drawRectGradientH(float x, float y, float w, float h, const glm::vec4& leftColor, const glm::vec4& rightColor);
    void drawNeonPanel(float x, float y, float w, float h, const glm::vec3& accentColor, float bgAlpha = 0.84f);
    void drawNeonBorder(float x, float y, float w, float h, float thickness, const glm::vec4& color);
    void drawProgressBar(float x, float y, float w, float h, float ratio, const glm::vec3& fillColor);
    void drawText(float x, float y, float scale, const std::string& text, const glm::vec4& color, bool glow = false);
    void drawTextCentered(float cx, float y, float scale, const std::string& text, const glm::vec4& color, bool glow = false);
    float measureTextWidth(float scale, const std::string& text) const;

    int getWidth() const { return m_width; }
    int getHeight() const { return m_height; }

    static glm::vec3 noteWorldPosition(int lane, int row, float z);

private:
    struct Mesh {
        GLuint  vao   = 0;
        GLuint  vbo   = 0;
        GLsizei count = 0;
    };

    struct Vertex3D {
        glm::vec3 pos;
        glm::vec3 normal;
    };

    struct VertexColor3D {
        glm::vec3 pos;
        glm::vec4 color;
    };

    struct Vertex2D {
        glm::vec2 pos;
        glm::vec4 color;
    };

    bool initShaders();
    void initMeshes();
    void destroyMesh(Mesh& m);
    Mesh uploadMesh(const std::vector<Vertex3D>& verts);

    void renderSkyBackdrop(StageTheme theme, const ThemeSpec& spec, float beatEnergy, float timeSec);
    void drawMesh3D(const Mesh& mesh, const glm::mat4& model, const glm::vec3& color, float glow, float alpha);
    void drawCylinderSegment(const glm::vec3& p0, const glm::vec3& p1, float radius, const glm::vec3& color, float glow, float alpha);
    void flushColor3D(GLenum mode);
    void pushQuad2D(float x0, float y0, float x1, float y1, const glm::vec4& cTL, const glm::vec4& cTR, const glm::vec4& cBR, const glm::vec4& cBL);
    void flushUI();

    EGLDisplay m_display = EGL_NO_DISPLAY;
    EGLContext m_context = EGL_NO_CONTEXT;
    EGLSurface m_surface = EGL_NO_SURFACE;
    NWindow*   m_nwin    = nullptr;

    int  m_width    = 1280;
    int  m_height   = 720;
    int  m_fbHeight = 1080;
    bool m_isDocked = false;

    glm::vec3 m_fogColor{0.05f, 0.035f, 0.11f};
    ThemeSpec m_activeThemeSpec = getThemeSpec(StageTheme::CyberpunkCity);

    GLuint m_prog3D = 0;
    GLint  m_locMVP = -1;
    GLint  m_locModel = -1;
    GLint  m_locColor = -1;
    GLint  m_locGlow = -1;
    GLint  m_locAlpha = -1;
    GLint  m_locCamPos = -1;
    GLint  m_locFogColor = -1;

    GLuint m_progCol3D = 0;
    GLint  m_locColVP = -1;

    GLuint m_prog2D = 0;
    GLint  m_locOrtho = -1;

    glm::mat4 m_view{1.0f};
    glm::mat4 m_proj{1.0f};
    glm::mat4 m_vp{1.0f};
    glm::vec3 m_camPos{0.0f, 1.78f, 3.25f};

    Mesh m_cubeMesh;
    Mesh m_diamondMesh;
    Mesh m_wideBarMesh;
    Mesh m_pyramidMesh;
    Mesh m_arrowMesh;
    Mesh m_dotMesh;
    Mesh m_cylinderMesh;

    GLuint m_dyn3DVao = 0;
    GLuint m_dyn3DVbo = 0;
    std::vector<VertexColor3D> m_dyn3DVerts;

    GLuint m_uiVao = 0;
    GLuint m_uiVbo = 0;
    std::vector<Vertex2D> m_uiVerts;
};

} // namespace ss
