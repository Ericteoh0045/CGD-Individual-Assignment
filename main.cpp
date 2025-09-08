// CGD6214 – Simple Solar System (GLFW + GLEW + GLM)
// Core: Sun + 5 planets + 2 moons, hierarchy, transforms, perspective camera,
//       Phong lighting, smooth animation.
// Advanced: (1) time control (pause, speed +/-), (2) flat vs. Phong shading toggle.
// No textures. Portable file I/O (ifstream). MSVC-safe GL log buffers.
// Controls:
//   Space = Pause/Resume | +/- = Speed +/- | F = Flat<->Phong
//   Arrows = Orbit/Tilt camera (modes 1 & 2 only) | Q/E & Mouse Wheel = Zoom
//   1 = System (free-look) | 2 = System (fixed orbital cam) | 3 = Close-up planetary view (cycle)
//   Esc = Quit

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <vector>
#include <string>
#include <iostream>
#include <fstream>
#include <sstream>
#include <cmath>

// ---------------- Window ----------------
static const int WIN_W = 1300;
static const int WIN_H = 800;

// ---------------- Shader utils ----------------
static GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0; glGetShaderiv(s, GL_INFO_LOG_LENGTH, &len);
        std::vector<GLchar> log(len > 1 ? len : 1);
        GLsizei written = 0;
        glGetShaderInfoLog(s, (GLsizei)log.size(), &written, log.data());
        std::cerr << "Shader compile error:\n" << log.data() << "\n";
        std::exit(1);
    }
    return s;
}
static GLuint linkProgram(const char* vsSrc, const char* fsSrc) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
    GLuint p = glCreateProgram();
    glAttachShader(p, vs); glAttachShader(p, fs); glLinkProgram(p);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0; glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
        std::vector<GLchar> log(len > 1 ? len : 1);
        GLsizei written = 0;
        glGetProgramInfoLog(p, (GLsizei)log.size(), &written, log.data());
        std::cerr << "Program link error:\n" << log.data() << "\n";
        std::exit(1);
    }
    glDeleteShader(vs); glDeleteShader(fs);
    return p;
}
static std::string loadTextFile(const char* path) {
    std::ifstream f(path, std::ios::in | std::ios::binary);
    if (!f) { std::cerr << "Failed to open " << path << "\n"; std::exit(1); }
    std::ostringstream ss; ss << f.rdbuf();
    return ss.str();
}

// ---------------- Sphere mesh ----------------
struct Mesh {
    GLuint vao = 0, vbo = 0, ebo = 0;
    GLsizei indexCount = 0;
};
static Mesh makeSphere(int stacks = 24, int slices = 36) {
    std::vector<float> verts; verts.reserve((stacks + 1) * (slices + 1) * 6);
    std::vector<unsigned int> idx; idx.reserve(stacks * slices * 6);

    for (int i = 0; i <= stacks; ++i) {
        float t = (float)i / stacks;
        float phi = t * glm::pi<float>();
        float y = std::cos(phi);
        float r = std::sin(phi);
        for (int j = 0; j <= slices; ++j) {
            float s = (float)j / slices;
            float th = s * glm::two_pi<float>();
            float x = r * std::cos(th);
            float z = r * std::sin(th);
            // pos
            verts.push_back(x); verts.push_back(y); verts.push_back(z);
            // normal (unit sphere)
            verts.push_back(x); verts.push_back(y); verts.push_back(z);
        }
    }
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            int a = i * (slices + 1) + j;
            int b = a + (slices + 1);
            idx.push_back(a);   idx.push_back(b);   idx.push_back(a + 1);
            idx.push_back(a + 1); idx.push_back(b);   idx.push_back(b + 1);
        }
    }

    Mesh m;
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glGenBuffers(1, &m.ebo);

    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * sizeof(unsigned int), idx.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0); // position
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1); // normal
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)(3 * sizeof(float)));

    glBindVertexArray(0);
    m.indexCount = (GLsizei)idx.size();
    return m;
}

// ---------------- Orbit ring (unit circle in XZ) ----------------
struct Ring { GLuint vao = 0, vbo = 0; GLsizei count = 0; };
static Ring makeUnitRing(int segments = 256) {
    std::vector<float> verts; // pos(3) + normal(3)
    verts.reserve(segments * 6);
    for (int i = 0; i < segments; ++i) {
        float a = (float)i / segments * glm::two_pi<float>();
        float x = std::cos(a), z = std::sin(a);
        verts.push_back(x); verts.push_back(0.0f); verts.push_back(z);
        verts.push_back(0.0f); verts.push_back(1.0f); verts.push_back(0.0f);
    }
    Ring r;
    glGenVertexArrays(1, &r.vao);
    glGenBuffers(1, &r.vbo);
    glBindVertexArray(r.vao);
    glBindBuffer(GL_ARRAY_BUFFER, r.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)(3 * sizeof(float)));
    glBindVertexArray(0);
    r.count = (GLsizei)segments;
    return r;
}

// ---------------- Scene types ----------------
struct Material {
    glm::vec3 ambient, diffuse, specular;
    float shininess;
};
struct Body {
    float orbitRadius;   // from parent
    float orbitSpeed;    // rad/s
    float selfRotate;    // rad/s
    float scale;         // radius
    Material mat;
    std::vector<Body> children;
};

// ---------------- Camera ----------------
struct Camera {
    float yaw = 0.0f;
    float pitch = 0.3f;
    float dist = 20.0f;
    int   mode = 1; // 1=system (free), 2=system (orbital), 3=close-up cycle
} cam;

// ---------------- Globals ----------------
static float timeScale = 1.0f;
static bool  paused = false;
static bool  usePhong = true;
static float camOrbitSpeed = 0.25f; // mode 2 auto-spin

// Close-up cycle state for key '3'
static bool  cycleMode = false;
static int   camCycleIdx = 0; // 0=Mercury, 1=Venus, 2=Earth, 3=Mars, 4=Jupiter

// Focus points (computed each frame)
static glm::vec3 focusSystem(0, 0, 0);
static glm::vec3 focusMercury(0), focusVenus(0), focusEarth(0), focusMars(0), focusJupiter(0);

// ---------------- Input ----------------
static void keyCB(GLFWwindow* win, int key, int, int action, int) {
    if (action != GLFW_PRESS && action != GLFW_REPEAT) return;

    if (key == GLFW_KEY_ESCAPE) { glfwSetWindowShouldClose(win, 1); return; }
    if (key == GLFW_KEY_SPACE) { paused = !paused; return; }
    if (key == GLFW_KEY_EQUAL) { timeScale *= 1.2f; return; }
    if (key == GLFW_KEY_MINUS) { timeScale /= 1.2f; return; }
    if (key == GLFW_KEY_F) { usePhong = !usePhong; return; }

    // Zoom keys (always allowed)
    if (key == GLFW_KEY_Q) { cam.dist -= 0.5f; if (cam.dist < 2.0f) cam.dist = 2.0f; return; }
    if (key == GLFW_KEY_E) { cam.dist += 0.5f; if (cam.dist > 50.0f) cam.dist = 50.0f; return; }

    // Arrow look only when NOT in close-up mode (to keep planet locked at center)
    if (cam.mode != 3) {
        if (key == GLFW_KEY_LEFT)  cam.yaw -= 0.05f;
        if (key == GLFW_KEY_RIGHT) cam.yaw += 0.05f;
        if (key == GLFW_KEY_UP)    cam.pitch = glm::clamp(cam.pitch + 0.03f, -1.2f, 1.2f);
        if (key == GLFW_KEY_DOWN)  cam.pitch = glm::clamp(cam.pitch - 0.03f, -1.2f, 1.2f);
    }

    if (key == GLFW_KEY_1) { cam.mode = 1; cycleMode = false; }
    if (key == GLFW_KEY_2) { cam.mode = 2; cycleMode = false; }
    if (key == GLFW_KEY_3) {
        cam.mode = 3;
        if (!cycleMode) { cycleMode = true; camCycleIdx = 0; }           // first press -> Mercury
        else { camCycleIdx = (camCycleIdx + 1) % 5; }         // cycle planets
    }
}

// Mouse scroll zoom
static void scrollCB(GLFWwindow* win, double, double yoffset) {
    cam.dist -= (float)yoffset * 0.5f;
    if (cam.dist < 2.0f) cam.dist = 2.0f;
    if (cam.dist > 50.0f) cam.dist = 50.0f;
}

// ---------------- Uniform helpers ----------------
static void setMat4(GLuint p, const char* n, const glm::mat4& M) {
    glUniformMatrix4fv(glGetUniformLocation(p, n), 1, GL_FALSE, glm::value_ptr(M));
}
static void setVec3(GLuint p, const char* n, const glm::vec3& v) {
    glUniform3fv(glGetUniformLocation(p, n), 1, glm::value_ptr(v));
}
static void setFloat(GLuint p, const char* n, float x) {
    glUniform1f(glGetUniformLocation(p, n), x);
}

// ---------------- Draw hierarchy ----------------
static void drawBody(const Body& b, const Mesh& sphere, GLuint prog,
    const glm::mat4& parent, float t, const glm::vec3& sunPos)
{
    glm::mat4 M = parent;
    M = glm::rotate(M, b.orbitSpeed * t, glm::vec3(0, 1, 0));  // orbit
    M = glm::translate(M, glm::vec3(b.orbitRadius, 0, 0));     // radius
    glm::mat4 selfR = glm::rotate(glm::mat4(1.f), b.selfRotate * t, glm::vec3(0, 1, 0));
    glm::mat4 S = glm::scale(glm::mat4(1.f), glm::vec3(b.scale));
    glm::mat4 model = M * selfR * S;

    setVec3(prog, "mat.ambient", b.mat.ambient);
    setVec3(prog, "mat.diffuse", b.mat.diffuse);
    setVec3(prog, "mat.specular", b.mat.specular);
    setFloat(prog, "mat.shininess", b.mat.shininess);
    setMat4(prog, "uModel", model);

    glm::vec3 worldCenter = glm::vec3(M * glm::vec4(0, 0, 0, 1));
    glm::vec3 L = glm::normalize(sunPos - worldCenter);
    setVec3(prog, "light.direction", -L);
    setVec3(prog, "light.color", glm::vec3(1.0f, 0.95f, 0.8f));

    glBindVertexArray(sphere.vao);
    glDrawElements(GL_TRIANGLES, sphere.indexCount, GL_UNSIGNED_INT, 0);

    for (const auto& c : b.children) {
        drawBody(c, sphere, prog, M, t, sunPos);
    }
}

// ---------------- Build scene ----------------
static Body makeSolarSystem() {
    auto matC = [](glm::vec3 color, float shiny) {
        Material m;
        m.ambient = color * 0.15f;
        m.diffuse = color;
        m.specular = glm::vec3(0.8f);
        m.shininess = shiny;
        return m;
        };

    Body sun; sun.orbitRadius = 0; sun.orbitSpeed = 0; sun.selfRotate = 0.3f; sun.scale = 2.0f;
    sun.mat = matC(glm::vec3(1.0f, 0.9f, 0.3f), 64.0f);

    Body mercury{ 3.5f, 1.8f,  3.0f, 0.40f, matC(glm::vec3(0.6f,0.6f,0.6f), 16.0f), {} };
    Body venus{ 5.0f, 1.2f, -2.5f, 0.60f, matC(glm::vec3(0.9f,0.8f,0.5f), 32.0f), {} }; // retrograde spin
    Body earth{ 7.0f, 1.0f,  3.0f, 0.65f, matC(glm::vec3(0.4f,0.6f,1.0f), 32.0f), {} };
    Body mars{ 9.0f, 0.8f,  2.0f, 0.50f, matC(glm::vec3(0.9f,0.3f,0.2f), 16.0f), {} };
    Body jupiter{ 12.0f, 0.5f,  2.0f, 1.20f, matC(glm::vec3(0.9f,0.8f,0.6f), 64.0f), {} };

    Body moon{ 1.2f, 3.5f, 2.0f, 0.20f, matC(glm::vec3(0.8f,0.8f,0.8f), 8.0f), {} };
    earth.children.push_back(moon);

    Body io{ 1.8f, 2.2f, 2.0f, 0.25f, matC(glm::vec3(0.9f,0.85f,0.4f), 16.0f), {} };
    jupiter.children.push_back(io);

    sun.children = { mercury, venus, earth, mars, jupiter };
    return sun;
}

// ---------------- Main ----------------
int main() {
    if (!glfwInit()) { std::cerr << "glfwInit failed\n"; return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif

    GLFWwindow* win = glfwCreateWindow(WIN_W, WIN_H, "CGD6214 – Easy Solar System", nullptr, nullptr);
    if (!win) { std::cerr << "CreateWindow failed\n"; glfwTerminate(); return 1; }
    glfwMakeContextCurrent(win);
    glfwSetKeyCallback(win, keyCB);
    glfwSetScrollCallback(win, scrollCB);
    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) { std::cerr << "glewInit failed\n"; return 1; }

    glEnable(GL_DEPTH_TEST);
    // glLineWidth(1.5f); // optional thicker orbit rings

    // Load shaders
    std::string vsPhong = loadTextFile("shaders/phong.vert");
    std::string fsPhong = loadTextFile("shaders/phong.frag");
    std::string vsFlat = loadTextFile("shaders/flat.vert");
    std::string fsFlat = loadTextFile("shaders/flat.frag");
    GLuint progPhong = linkProgram(vsPhong.c_str(), fsPhong.c_str());
    GLuint progFlat = linkProgram(vsFlat.c_str(), fsFlat.c_str());

    Mesh sphere = makeSphere(32, 48);
    Ring ring = makeUnitRing(256);
    Body sun = makeSolarSystem();

    double prev = glfwGetTime();
    float simTime = 0.0f;

    while (!glfwWindowShouldClose(win)) {
        double now = glfwGetTime();
        float dt = float(now - prev); prev = now;
        if (!paused) simTime += dt * timeScale;

        glViewport(0, 0, WIN_W, WIN_H);
        glClearColor(0.02f, 0.02f, 0.06f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // --- update planet world positions for focusing ---
        auto posOnOrbit = [&](int i, float t) {
            const Body& b = sun.children[i];
            float ang = b.orbitSpeed * t;
            return glm::vec3(b.orbitRadius * std::cos(ang), 0.0f, b.orbitRadius * std::sin(ang));
            };
        focusMercury = posOnOrbit(0, simTime);
        focusVenus = posOnOrbit(1, simTime);
        focusEarth = posOnOrbit(2, simTime);
        focusMars = posOnOrbit(3, simTime);
        focusJupiter = posOnOrbit(4, simTime);

        // --- choose camera target ---
        glm::vec3 target;
        if (cam.mode == 1) {
            target = focusSystem; // free-look
        }
        else if (cam.mode == 2) {
            target = focusSystem; // fixed orbital showcase
            cam.yaw += camOrbitSpeed * dt;
            cam.pitch = 0.30f;
            cam.dist = 22.0f;
        }
        else { // cam.mode == 3 -> close-up planetary view (cycle with '3')
            // which planet to focus?
            switch (camCycleIdx) {
            case 0: target = focusMercury;  break;
            case 1: target = focusVenus;    break;
            case 2: target = focusEarth;    break;
            case 3: target = focusMars;     break;
            default: target = focusJupiter; break;
            }
            // keep camera steady (no auto yaw), planet stays centered
            cam.pitch = 0.25f;
            // distance scaled by planet size, clamped to a pleasant range
            float s = sun.children[camCycleIdx].scale;
            float desired = s * 6.0f;
            cam.dist = glm::clamp(desired, 3.0f, 10.0f);
        }

        // build camera position from (yaw, pitch, dist)
        float x = cam.dist * std::cos(cam.pitch) * std::cos(cam.yaw);
        float y = cam.dist * std::sin(cam.pitch);
        float z = cam.dist * std::cos(cam.pitch) * std::sin(cam.yaw);
        glm::vec3 eye = target + glm::vec3(x, y, z);

        glm::mat4 V = glm::lookAt(eye, target, glm::vec3(0, 1, 0));
        glm::mat4 P = glm::perspective(glm::radians(50.0f), float(WIN_W) / WIN_H, 0.1f, 100.0f);

        GLuint prog = usePhong ? progPhong : progFlat;
        glUseProgram(prog);
        setMat4(prog, "uView", V);
        setMat4(prog, "uProj", P);
        setVec3(prog, "viewPos", eye);

        // --- draw orbit rings around the Sun ---
        {
            glBindVertexArray(ring.vao);
            setVec3(prog, "mat.ambient", glm::vec3(0.25f));
            setVec3(prog, "mat.diffuse", glm::vec3(0.6f));
            setVec3(prog, "mat.specular", glm::vec3(0.0f));
            setFloat(prog, "mat.shininess", 1.0f);
            setVec3(prog, "light.color", glm::vec3(1.0f));
            for (int i = 0; i < 5; ++i) {
                float r = sun.children[i].orbitRadius;
                glm::mat4 M = glm::scale(glm::mat4(1.f), glm::vec3(r));
                setMat4(prog, "uModel", M);
                glDrawArrays(GL_LINE_LOOP, 0, ring.count);
            }
            glBindVertexArray(0);
        }

        // --- draw sun ---
        {
            glm::mat4 M = glm::rotate(glm::mat4(1.f), sun.selfRotate * simTime, glm::vec3(0, 1, 0));
            M = glm::scale(M, glm::vec3(sun.scale));
            setMat4(prog, "uModel", M);
            setVec3(prog, "mat.ambient", sun.mat.ambient);
            setVec3(prog, "mat.diffuse", sun.mat.diffuse);
            setVec3(prog, "mat.specular", sun.mat.specular);
            setFloat(prog, "mat.shininess", sun.mat.shininess);
            setVec3(prog, "light.direction", glm::vec3(-0.2f, -0.5f, -0.3f));
            setVec3(prog, "light.color", glm::vec3(1.0f, 0.95f, 0.8f));
            glBindVertexArray(sphere.vao);
            glDrawElements(GL_TRIANGLES, sphere.indexCount, GL_UNSIGNED_INT, 0);
        }

        // --- draw planets + moons ---
        drawBody(sun, sphere, prog, glm::mat4(1.f), simTime, glm::vec3(0, 0, 0));

        glfwSwapBuffers(win);
        glfwPollEvents();
    }

    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}
