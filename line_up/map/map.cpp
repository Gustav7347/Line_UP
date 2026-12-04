#include "map.h"
#include "airplane.h"
#include "obstacle.h" // 우박 구간 (HAIL_START_Z ~ HAIL_END_Z), 낙뢰 구간 (LIGHTNING_START_Z ~ LIGHTNING_END_Z)
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <random>
#include <vector>
#include <fstream>
#include <iostream>
#include <string>
#include "stb_image.h" // 스카이박스 이미지 로드 (구현부는 title.cpp에 있음)

struct MapVertex {
    glm::vec3 position;
    glm::vec4 color;  // a = 불투명도 (구름만 1보다 작음)
    glm::vec3 normal; // (0,0,0)이면 조명 없이 원래 색 (선, 해)
};

// 구름 하나 = 뭉게 덩어리 4개. VBO 안에서 이어진 구간과 중심, 불투명도
struct Cloud {
    GLint first;
    GLsizei count;
    glm::vec3 center;
};

static GLuint mapVAO, mapVBO;
static GLsizei triangleVertexCount, wallVertexCount;
static GLint sunFirst, moonFirst;
static GLsizei sunVertexCount, moonVertexCount;
static std::vector<Cloud> clouds;
static std::vector<CloudPuff> darkCloudPuffs; // 먹구름 덩어리들 (우박 생성 위치)
static std::vector<CloudPuff> lightningCloudPuffs; // 낙뢰 구간 먹구름 덩어리들 (번개 시작 위치)
static std::vector<glm::vec2> cloudTops;      // 구름마다 (중심 z, 꼭대기 높이)
static const glm::vec3 UP(0.0f, 1.0f, 0.0f);
static const glm::vec3 NO_NORMAL(0.0f);

static void AddStrip(std::vector<MapVertex>& vertices, float minX, float maxX,
    float minZ, float maxZ, float y, const glm::vec3& color) {
    const glm::vec4 c(color, 1.0f);
    const MapVertex a{ { minX, y, minZ }, c, UP };
    const MapVertex b{ { minX, y, maxZ }, c, UP };
    const MapVertex c2{ { maxX, y, maxZ }, c, UP };
    const MapVertex d{ { maxX, y, minZ }, c, UP };
    vertices.insert(vertices.end(), { a, b, c2, a, c2, d });
}

// ===== 해와 달 모양 =====
// 원점에 XY 평면으로 만들어 두고, 그릴 때 궤도 위치로 옮기면서 비행기 쪽을 보게 돌림.
// 해/달 자체는 빛을 내는 물체라서 조명을 받지 않음 (법선 0).
// 바깥 테두리는 알파 0으로 퍼지게 해서 하늘색이 바뀌어도 자연스럽게 섞임.
static void AddGlowDisc(std::vector<MapVertex>& vertices, float coreRadius, float glowRadius,
    const glm::vec4& centerColor, const glm::vec4& rimColor, const glm::vec4& glowColor) {
    constexpr int segments = 48;
    const glm::vec4 clearGlow(glm::vec3(glowColor), 0.0f);
    for (int i = 0; i < segments; ++i) {
        const float a = glm::two_pi<float>() * i / segments;
        const float b = glm::two_pi<float>() * (i + 1) / segments;
        const glm::vec3 dirA(std::cos(a), std::sin(a), 0.0f);
        const glm::vec3 dirB(std::cos(b), std::sin(b), 0.0f);
        const MapVertex innerA{ dirA * coreRadius, rimColor, NO_NORMAL };
        const MapVertex innerB{ dirB * coreRadius, rimColor, NO_NORMAL };
        const MapVertex glowA{ dirA * (coreRadius * 1.08f), glowColor, NO_NORMAL };
        const MapVertex glowB{ dirB * (coreRadius * 1.08f), glowColor, NO_NORMAL };
        const MapVertex outerA{ dirA * glowRadius, clearGlow, NO_NORMAL };
        const MapVertex outerB{ dirB * glowRadius, clearGlow, NO_NORMAL };
        vertices.insert(vertices.end(), {
            { glm::vec3(0.0f), centerColor, NO_NORMAL }, innerA, innerB,
            innerA, glowA, innerB, innerB, glowA, glowB,
            glowA, outerA, glowB, glowB, outerA, outerB
            });
    }
}

// 달 표면의 어두운 무늬 (원판보다 살짝 앞에 그림)
static void AddMoonSpot(std::vector<MapVertex>& vertices, glm::vec2 center, float radius) {
    constexpr int segments = 20;
    const glm::vec4 spotColor(0.70f, 0.72f, 0.76f, 1.0f);
    const glm::vec3 c(center, -0.5f); // -Z = 비행기 쪽 앞면
    for (int i = 0; i < segments; ++i) {
        const float a = glm::two_pi<float>() * i / segments;
        const float b = glm::two_pi<float>() * (i + 1) / segments;
        vertices.insert(vertices.end(), {
            { c, spotColor, NO_NORMAL },
            { c + glm::vec3(std::cos(a), std::sin(a), 0.0f) * radius, spotColor, NO_NORMAL },
            { c + glm::vec3(std::cos(b), std::sin(b), 0.0f) * radius, spotColor, NO_NORMAL }
            });
    }
}

static void AddSunAndMoon(std::vector<MapVertex>& vertices) {
    sunFirst = static_cast<GLint>(vertices.size());
    AddGlowDisc(vertices, 150.0f, 420.0f,
        { 1.0f, 0.97f, 0.75f, 1.0f }, { 1.0f, 0.85f, 0.42f, 1.0f }, { 1.0f, 0.80f, 0.40f, 0.75f });
    sunVertexCount = static_cast<GLsizei>(vertices.size()) - sunFirst;

    moonFirst = static_cast<GLint>(vertices.size());
    AddGlowDisc(vertices, 110.0f, 260.0f,
        { 0.93f, 0.94f, 0.97f, 1.0f }, { 0.86f, 0.88f, 0.93f, 1.0f }, { 0.70f, 0.76f, 0.95f, 0.35f });
    AddMoonSpot(vertices, { -35.0f, 25.0f }, 26.0f);
    AddMoonSpot(vertices, { 30.0f, -20.0f }, 20.0f);
    AddMoonSpot(vertices, { 10.0f, 45.0f }, 13.0f);
    moonVertexCount = static_cast<GLsizei>(vertices.size()) - moonFirst;
}

// ===== 낮/밤 주기 =====
static float dayPhase = START_PHASE; // 0~1: 한 바퀴 중 지금 위치 (0 = 해가 동쪽 지평선)

void UpdateDayNight(float deltaTime) {
    dayPhase = std::fmod(dayPhase + deltaTime / DAY_NIGHT_PERIOD, 1.0f);
}

void ResetDayNight() { dayPhase = START_PHASE; }

// 궤도: 동쪽(+X)에서 떠서 목적지(+Z) 쪽 하늘을 지나 서쪽(-X)으로 짐
glm::vec3 GetSunDirection() {
    const float angle = glm::two_pi<float>() * dayPhase;
    const float tilt = glm::radians(ORBIT_TILT_DEG);
    const glm::vec3 overhead(0.0f, std::cos(tilt), std::sin(tilt)); // 해가 가장 높을 때 방향
    return glm::normalize(std::cos(angle) * glm::vec3(1.0f, 0.0f, 0.0f) + std::sin(angle) * overhead);
}

SkyLighting GetSkyLighting() {
    const glm::vec3 sunDir = GetSunDirection();
    const glm::vec3 moonDir = -sunDir;
    const float sunHeight = sunDir.y; // 지평선 위 높이 (-0.5 ~ 0.5, 기울기 60도일 때)

    SkyLighting sky;
    // 낮 정도: 해가 지평선 조금 아래 ~ 꽤 위에 있을 때 사이에서 부드럽게 0 → 1
    const float day = glm::smoothstep(-0.12f, 0.18f, sunHeight);
    // 노을 정도: 해가 지평선 근처일 때 가장 큼
    const float dusk = std::exp(-(sunHeight * sunHeight) / (0.12f * 0.12f));

    if (sunHeight > 0.0f) {
        // 해가 떠 있으면 햇빛. 낮을수록 주황빛이 되고, 지평선에 닿으면 0으로 꺼짐 → 그림자가 길어지면서 옅어짐
        sky.lightDir = sunDir;
        const glm::vec3 color = glm::mix(SUNSET_LIGHT_COLOR, SUN_LIGHT_COLOR, glm::smoothstep(0.0f, 0.25f, sunHeight));
        sky.lightColor = color * glm::smoothstep(0.0f, 0.08f, sunHeight);
    }
    else {
        // 해가 지면 반대편의 달빛 (약하게)
        sky.lightDir = moonDir;
        sky.lightColor = MOON_LIGHT_COLOR * glm::smoothstep(0.0f, 0.08f, moonDir.y);
    }

    // 주변광: 낮에는 기존 값, 밤에는 어둡고 푸르게
    sky.ambientUp = glm::mix(glm::vec3(0.16f, 0.18f, 0.28f), glm::vec3(0.72f, 0.75f, 0.80f), day);
    sky.ambientDown = glm::mix(glm::vec3(0.08f, 0.09f, 0.15f), glm::vec3(0.50f, 0.50f, 0.55f), day);

    // 하늘색: 밤(남색) ↔ 낮(하늘색), 해가 지평선 근처면 노을색을 섞음
    const glm::vec3 daySky(SKY_R, SKY_G, SKY_B);
    const glm::vec3 nightSky(0.03f, 0.04f, 0.12f);
    const glm::vec3 duskSky(0.93f, 0.52f, 0.34f);
    sky.skyColor = glm::mix(glm::mix(nightSky, daySky, day), duskSky, dusk * 0.7f);
    sky.dayAmount = day;
    sky.duskAmount = dusk;
    return sky;
}

// 타원체 뭉게 덩어리. 밝고 어두운 면은 셰이더의 햇빛 조명이 계산함
// 하얀 구름 / 먹구름 색
static const glm::vec3 WHITE_CLOUD_COLOR(1.0f, 0.99f, 0.96f);
static const glm::vec3 DARK_CLOUD_COLOR(0.30f, 0.31f, 0.35f);
static const glm::vec3 STORM_CLOUD_COLOR(0.24f, 0.25f, 0.31f); // 낙뢰 구간 먹구름 (조금 더 어둡고 푸르스름)
static const float DARK_CLOUD_MIN_ALPHA = 0.75f; // 먹구름은 하얀 구름보다 짙게 (불투명도 0.75 이상)

static void AddCloudPuff(std::vector<MapVertex>& vertices, const glm::vec3& center,
    const glm::vec3& size, float alpha, const glm::vec3& color) {
    constexpr int rings = 8;
    constexpr int sectors = 12;
    const glm::vec4 white(color, alpha);
    auto vertex = [&](int ring, int sector) {
        const float latitude = glm::pi<float>() * ring / rings;
        const float longitude = glm::two_pi<float>() * sector / sectors;
        const glm::vec3 direction(std::sin(latitude) * std::cos(longitude),
            std::cos(latitude), std::sin(latitude) * std::sin(longitude));
        // 타원체 법선 = 방향 / 크기 (정규화는 셰이더에서)
        return MapVertex{ center + direction * size, white, direction / size };
        };
    for (int ring = 0; ring < rings; ++ring) {
        for (int sector = 0; sector < sectors; ++sector) {
            const MapVertex a = vertex(ring, sector);
            const MapVertex b = vertex(ring + 1, sector);
            const MapVertex c = vertex(ring + 1, sector + 1);
            const MapVertex d = vertex(ring, sector + 1);
            vertices.insert(vertices.end(), { a, b, c, a, c, d });
        }
    }
}

// ===== 구름 모양: 구름마다 모양 종류, 덩어리 수·크기·배치, 방향, 크기가 전부 다름 =====
// 뭉게구름(위로 봉긋), 넓게 퍼진 층구름, 높이 솟은 탑 구름, 길게 늘어진 구름, 작은 조각들이 모인 구름
enum class CloudShape { Cumulus, Flat, Tower, Stretched, Scattered, Count };

static std::vector<CloudPuff> MakeCloudShape(const glm::vec3& center, std::mt19937& random) {
    auto rand = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(random); };
    const CloudShape shape = static_cast<CloudShape>(random() % static_cast<unsigned>(CloudShape::Count));
    const float scale = rand(0.65f, 1.35f);      // 구름 전체 크기
    const float turn = rand(0.0f, glm::two_pi<float>()); // 위에서 봤을 때 돌린 방향
    const float c = std::cos(turn), sn = std::sin(turn);
    std::vector<CloudPuff> local; // 구름 중심 기준 (돌리기 전)
    switch (shape) {
    case CloudShape::Cumulus: { // 납작한 바닥 + 위로 봉긋한 덩어리들
        local.push_back({ glm::vec3(0.0f), glm::vec3(rand(40, 52), rand(14, 18), rand(30, 38)) });
        const int bumps = 3 + static_cast<int>(random() % 3);
        for (int i = 0; i < bumps; ++i) {
            const float a = glm::two_pi<float>() * i / bumps + rand(-0.4f, 0.4f);
            const float r = rand(12, 30);
            local.push_back({ glm::vec3(std::cos(a) * r, rand(6, 16), std::sin(a) * r * 0.7f),
                glm::vec3(rand(18, 28), rand(14, 22), rand(16, 24)) });
        }
        local.push_back({ glm::vec3(rand(-8, 8), rand(16, 24), rand(-6, 6)), glm::vec3(rand(16, 22), rand(14, 20), rand(14, 20)) }); // 꼭대기
        break;
    }
    case CloudShape::Flat: { // 얇고 넓게 퍼진 구름
        const int n = 4 + static_cast<int>(random() % 3);
        for (int i = 0; i < n; ++i)
            local.push_back({ glm::vec3(rand(-55, 55), rand(-3, 3), rand(-40, 40)),
                glm::vec3(rand(30, 48), rand(8, 12), rand(24, 38)) });
        break;
    }
    case CloudShape::Tower: { // 아래는 넓고 위로 높이 솟음
        local.push_back({ glm::vec3(0.0f, -6.0f, 0.0f), glm::vec3(rand(34, 44), rand(12, 16), rand(28, 36)) });
        const int levels = 3 + static_cast<int>(random() % 2);
        for (int i = 1; i <= levels; ++i) {
            const float k = 1.0f - 0.16f * i;
            local.push_back({ glm::vec3(rand(-8, 8), 12.0f * i, rand(-6, 6)),
                glm::vec3(rand(26, 34) * k, rand(17, 22), rand(24, 30) * k) }); // 위아래 덩어리가 많이 겹쳐서 한 덩어리처럼
        }
        local.push_back({ glm::vec3(rand(-10, 10), 12.0f * levels + 6.0f, 0.0f), glm::vec3(rand(22, 28), rand(12, 15), rand(18, 22)) }); // 꼭대기
        break;
    }
    case CloudShape::Stretched: { // 한쪽으로 길게 늘어진 구름
        const int n = 5 + static_cast<int>(random() % 3);
        const float len = rand(110, 160);
        for (int i = 0; i < n; ++i) {
            const float t = (i + 0.5f) / n - 0.5f;
            const float fat = 1.0f - std::abs(t) * 1.1f; // 가운데가 두껍고 양 끝은 가늘게
            local.push_back({ glm::vec3(t * len, rand(-3, 5) + 6.0f * fat, rand(-8, 8)),
                glm::vec3(rand(22, 30), rand(9, 15) * (0.6f + fat), rand(16, 22) * (0.6f + fat)) });
        }
        break;
    }
    default: { // 작은 조각 여러 개가 흩어진 구름
        const int n = 5 + static_cast<int>(random() % 4);
        for (int i = 0; i < n; ++i)
            local.push_back({ glm::vec3(rand(-60, 60), rand(-10, 12), rand(-45, 45)),
                glm::vec3(rand(12, 22), rand(8, 14), rand(10, 18)) });
        break;
    }
    }
    std::vector<CloudPuff> puffs;
    for (const CloudPuff& p : local) {
        const glm::vec3 o = p.center * scale;
        // y축으로 돌림. 덩어리(타원체)는 축이 고정이라 반지름 X/Z를 각도에 맞게 섞어서 비슷하게 맞춤
        const float c2 = c * c, s2 = sn * sn;
        const glm::vec3 size(std::sqrt(p.size.x * p.size.x * c2 + p.size.z * p.size.z * s2), p.size.y,
            std::sqrt(p.size.x * p.size.x * s2 + p.size.z * p.size.z * c2));
        puffs.push_back({ center + glm::vec3(o.x * c - o.z * sn, o.y, o.x * sn + o.z * c), size * scale });
    }
    return puffs;
}

static void AddClouds(std::vector<MapVertex>& vertices) {
    const glm::vec3 margin(90.0f, 26.0f, 140.0f);
    const glm::vec3 low = CLOUD_REGION_MIN + margin;
    const glm::vec3 high = CLOUD_REGION_MAX - margin;
    // 매 판(실행할 때마다) 구름 배치가 달라지도록 시드를 무작위로
    std::mt19937 random(std::random_device{}());
    std::uniform_real_distribution<float> fraction(0.15f, 0.85f);

    // z = 9800까지 58줄 x 5칸 = 구름 290개 (z 8500까지 50줄일 때와 같은 촘촘함). rows, cols만 바꾸면 수 조절
    constexpr int rows = 58;
    constexpr int cols = 5;

    // 불투명도: 0.1 ~ 0.9를 구름 수만큼 서로 다른 값으로 나눈 뒤 섞음 → 구름마다 전부 다름
    std::vector<float> alphas(rows * cols);
    for (int i = 0; i < rows * cols; ++i)
        alphas[i] = 0.1f + 0.8f * i / (rows * cols - 1);
    std::shuffle(alphas.begin(), alphas.end(), random);

    // 높이: CLOUD_LOWEST_Y ~ CLOUD_HIGHEST_Y를 구름 수만큼 서로 다른 값으로 나눈 뒤 섞음 → 구름마다 높낮이가 전부 다름
    // (높이는 따로 섞어서 줄마다 고르게 퍼지게 함)
    std::vector<float> heights(rows * cols);
    for (int i = 0; i < rows * cols; ++i)
        heights[i] = CLOUD_LOWEST_Y + (CLOUD_HIGHEST_Y - CLOUD_LOWEST_Y) * i / (rows * cols - 1);
    std::mt19937 heightRandom(std::random_device{}());
    std::shuffle(heights.begin(), heights.end(), heightRandom);

    // 구역마다 중심 위치를 조금씩 바꾸고 시작할 때 한 번만 만든다.
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            const glm::vec3 factor((col + fraction(random)) / cols, fraction(random),
                (row + fraction(random)) / rows);
            glm::vec3 center = glm::mix(low, high, factor);
            center.y = heights[row * cols + col];
            float alpha = alphas[row * cols + col];
            // 우박 구간(z 2600 ~ 4000)과 낙뢰 구간(z 4500 ~ 5500)의 구름은 먹구름으로 (obstacle.h)
            const bool hailCloud = center.z >= HAIL_START_Z && center.z < HAIL_END_Z;
            const bool stormCloud = center.z >= LIGHTNING_START_Z && center.z < LIGHTNING_END_Z;
            const bool dark = hailCloud || stormCloud;
            const glm::vec3 color = stormCloud ? STORM_CLOUD_COLOR : (hailCloud ? DARK_CLOUD_COLOR : WHITE_CLOUD_COLOR);
            if (dark) alpha = DARK_CLOUD_MIN_ALPHA + (1.0f - DARK_CLOUD_MIN_ALPHA) * alpha;
            const GLint first = static_cast<GLint>(vertices.size());
            const std::vector<CloudPuff> puffs = MakeCloudShape(center, random); // 구름마다 다른 모양
            for (const CloudPuff& puff : puffs) {
                AddCloudPuff(vertices, puff.center, puff.size, alpha, color);
                if (hailCloud) darkCloudPuffs.push_back(puff);
                if (stormCloud) lightningCloudPuffs.push_back(puff);
            }
            float top = center.y;
            for (const CloudPuff& puff : puffs) top = std::max(top, puff.center.y + puff.size.y);
            cloudTops.push_back({ center.z, top });
            clouds.push_back({ first, static_cast<GLsizei>(vertices.size()) - first, center });
        }
    }
}

const std::vector<CloudPuff>& GetDarkCloudPuffs() {
    return darkCloudPuffs;
}

const std::vector<CloudPuff>& GetLightningCloudPuffs() {
    return lightningCloudPuffs;
}

float GetHighestCloudTop(float minZ, float maxZ) {
    float highest = -1.0f;
    for (const glm::vec2& cloud : cloudTops)
        if (cloud.x >= minZ && cloud.x <= maxZ) highest = std::max(highest, cloud.y);
    return highest < 0.0f ? CLOUD_HIGHEST_Y : highest; // 그 구간에 구름이 없으면 가장 높은 구름 높이
}

// ===== 스카이박스 =====
// 낮 하늘(새털구름)과 밤 하늘(별, 은하수) 큐브맵 두 개를 GetSkyLighting()의 dayAmount 비율로 섞어서 그림.
// → 낮에는 밝은 하늘, 해가 지면 점점 어두워지면서 별이 떠오름. 노을 때는 지평선 쪽에 노을색을 섞음.
// 이미지: skybox/day_px.jpg ... night_nz.jpg (2048 x 2048, 면 12장). 실행 폴더(line_up/) 기준 경로
static GLuint skyboxProgram = 0, skyboxVAO = 0;
static GLuint dayCubemap = 0, nightCubemap = 0;
static const GLint SKYBOX_DAY_UNIT = 2;   // 0번은 타이틀, 1번은 그림자 맵이 사용
static const GLint SKYBOX_NIGHT_UNIT = 3;

static std::string ReadTextFile(const char* path) {
    std::ifstream file(path);
    if (!file.is_open()) {
        std::cerr << "셰이더 파일을 열 수 없음: " << path << std::endl;
        return "";
    }
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

static GLuint CompileShader(GLenum type, const char* path) {
    const std::string source = ReadTextFile(path);
    const char* src = source.c_str();
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::cerr << path << " 컴파일 오류:\n" << log << std::endl;
    }
    return shader;
}

// 면 순서: +X, -X, +Y(위), -Y(아래), +Z(목적지 쪽), -Z
static GLuint LoadCubemap(const char* prefix) {
    static const char* faces[6] = { "px", "nx", "py", "ny", "pz", "nz" };
    GLuint texture;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_CUBE_MAP, texture);
    stbi_set_flip_vertically_on_load(false); // 큐브맵은 이미지 위쪽 행이 그대로 위쪽
    for (int i = 0; i < 6; ++i) {
        const std::string path = std::string("skybox/") + prefix + "_" + faces[i] + ".jpg";
        int w, h, ch;
        unsigned char* data = stbi_load(path.c_str(), &w, &h, &ch, 3);
        if (!data) {
            std::cerr << "스카이박스 이미지를 열 수 없음: " << path << " (" << stbi_failure_reason() << ")" << std::endl;
            continue;
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, GL_RGB8, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, data);
        stbi_image_free(data);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP); // 멀리서 별이 지글거리지 않게
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    return texture;
}

static void InitSkybox() {
    GLuint v = CompileShader(GL_VERTEX_SHADER, "glsl/skybox_vertex.glsl");
    GLuint f = CompileShader(GL_FRAGMENT_SHADER, "glsl/skybox_fragment.glsl");
    skyboxProgram = glCreateProgram();
    glAttachShader(skyboxProgram, v);
    glAttachShader(skyboxProgram, f);
    glLinkProgram(skyboxProgram);
    glDeleteShader(v);
    glDeleteShader(f);

    dayCubemap = LoadCubemap("day");
    nightCubemap = LoadCubemap("night");
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS); // 면과 면 사이 이음새가 안 보이게

    GLint previous;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    glUseProgram(skyboxProgram);
    glUniform1i(glGetUniformLocation(skyboxProgram, "daySky"), SKYBOX_DAY_UNIT);
    glUniform1i(glGetUniformLocation(skyboxProgram, "nightSky"), SKYBOX_NIGHT_UNIT);
    glUseProgram(previous);

    // 화면 전체를 덮는 삼각형 1개. 정점 위치는 셰이더가 gl_VertexID로 만들어서 버퍼가 필요 없음
    glGenVertexArrays(1, &skyboxVAO);
}

void DrawSkybox(const glm::mat4& viewProj) {
    if (skyboxProgram == 0) return;
    const SkyLighting sky = GetSkyLighting();
    // 화면의 점 → 그 방향으로 뻗는 시선을 구하려고 viewProj의 역행렬을 넘김 (정밀도 때문에 double로 계산)
    const glm::mat4 viewProjInv = glm::mat4(glm::inverse(glm::dmat4(viewProj)));

    GLint previous;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    glUseProgram(skyboxProgram);
    glUniformMatrix4fv(glGetUniformLocation(skyboxProgram, "viewProjInv"), 1, GL_FALSE, glm::value_ptr(viewProjInv));
    glUniform1f(glGetUniformLocation(skyboxProgram, "dayAmount"), sky.dayAmount);
    glUniform1f(glGetUniformLocation(skyboxProgram, "duskAmount"), sky.duskAmount);
    glUniform3fv(glGetUniformLocation(skyboxProgram, "sunDir"), 1, glm::value_ptr(GetSunDirection()));
    glUniform1f(glGetUniformLocation(skyboxProgram, "fogAmount"), GetRainFogAmount()); // 비 구간 안개 (obstacle.cpp)
    glUniform3fv(glGetUniformLocation(skyboxProgram, "fogColor"), 1, glm::value_ptr(GetFogColor()));

    glActiveTexture(GL_TEXTURE0 + SKYBOX_DAY_UNIT);
    glBindTexture(GL_TEXTURE_CUBE_MAP, dayCubemap);
    glActiveTexture(GL_TEXTURE0 + SKYBOX_NIGHT_UNIT);
    glBindTexture(GL_TEXTURE_CUBE_MAP, nightCubemap);
    glActiveTexture(GL_TEXTURE0);

    // 가장 먼 배경이라 깊이는 쓰지도 비교하지도 않음 → 이후에 그리는 모든 물체가 앞에 보임
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glBindVertexArray(skyboxVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);

    glUseProgram(previous); // 원래 셰이더로 되돌림
}

void InitMap() {
    std::vector<MapVertex> vertices;
    constexpr float runwayHalfWidth = 14.0f;
    constexpr float markingY = GROUND_Y + 0.04f;
    const glm::vec3 asphalt(0.20f, 0.22f, 0.25f);
    const glm::vec3 white(0.95f, 0.95f, 0.93f);
    const glm::vec3 destination(0.95f, 0.68f, 0.18f);

    AddStrip(vertices, -runwayHalfWidth, runwayHalfWidth, RUNWAY_START_Z, DESTINATION_Z, GROUND_Y, asphalt);
    AddStrip(vertices, -13.0f, -12.5f, RUNWAY_START_Z, DESTINATION_Z, markingY, white);
    AddStrip(vertices, 12.5f, 13.0f, RUNWAY_START_Z, DESTINATION_Z, markingY, white);
    for (float z = RUNWAY_START_Z + 8.0f; z < DESTINATION_Z - 24.0f; z += 20.0f) {
        AddStrip(vertices, -0.35f, 0.35f, z, z + 8.0f, markingY, white);
    }
    AddStrip(vertices, -12.0f, 12.0f, DESTINATION_Z - 24.0f, DESTINATION_Z, markingY, destination);
    triangleVertexCount = static_cast<GLsizei>(vertices.size());

    // 비행 범위의 좌우 경계를 활주로 구간에 선으로 표시한다.
    const glm::vec4 wallColor(0.72f, 0.37f, 0.16f, 1.0f);
    constexpr float wallGuideHeight = 240.0f;
    for (float x : {-FLIGHT_HALF_WIDTH, FLIGHT_HALF_WIDTH}) {
        for (float y : {0.0f, 80.0f, 160.0f, wallGuideHeight}) {
            vertices.push_back({ { x, y, RUNWAY_START_Z }, wallColor, NO_NORMAL });
            vertices.push_back({ { x, y, DESTINATION_Z }, wallColor, NO_NORMAL });
        }
        for (float z = RUNWAY_START_Z; z <= DESTINATION_Z; z += 100.0f) {
            vertices.push_back({ { x, GROUND_Y, z }, wallColor, NO_NORMAL });
            vertices.push_back({ { x, wallGuideHeight, z }, wallColor, NO_NORMAL });
        }
    }
    wallVertexCount = static_cast<GLsizei>(vertices.size()) - triangleVertexCount;
    AddSunAndMoon(vertices);
    AddClouds(vertices);

    glGenVertexArrays(1, &mapVAO);
    glBindVertexArray(mapVAO);
    glGenBuffers(1, &mapVBO);
    glBindBuffer(GL_ARRAY_BUFFER, mapVBO);
    glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(MapVertex), vertices.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MapVertex), reinterpret_cast<const void*>(offsetof(MapVertex, position)));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(MapVertex), reinterpret_cast<const void*>(offsetof(MapVertex, color)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(MapVertex), reinterpret_cast<const void*>(offsetof(MapVertex, normal)));
    glEnableVertexAttribArray(2);

    InitSkybox(); // 낮/밤 하늘 큐브맵 (이미지 12장 로드)
}

void DrawMap(const glm::mat4& viewProj, GLuint transformLoc) {
    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj));
    glBindVertexArray(mapVAO);
    glDrawArrays(GL_TRIANGLES, 0, triangleVertexCount);
    glDrawArrays(GL_LINES, triangleVertexCount, wallVertexCount);
}

// 해와 달: 비행기를 중심으로 ORBIT_RADIUS만큼 떨어진 곳에, 원판이 비행기 쪽을 보게 그림
static void DrawSkyBody(const glm::mat4& viewProj, GLuint transformLoc,
    const glm::vec3& center, const glm::vec3& direction, GLint first, GLsizei count) {
    if (direction.y < -0.08f) return; // 지평선 아래로 완전히 내려가면 그리지 않음
    const glm::vec3 position = center + direction * ORBIT_RADIUS;
    // lookAt의 역행렬 = 원점에서 position으로 옮기고 -Z가 center를 보게 하는 모델 행렬
    const glm::mat4 model = glm::inverse(glm::lookAt(position, center, glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::mat4 mvp = viewProj * model;
    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(mvp));
    glDrawArrays(GL_TRIANGLES, first, count);
}

void DrawSky(const glm::mat4& viewProj, GLuint transformLoc) {
    glBindVertexArray(mapVAO);
    const glm::vec3 center = GetAirplanePosition();
    const glm::vec3 sunDir = GetSunDirection();

    // 빛 번짐(가장자리 알파 0)이 하늘색과 섞이도록 블렌딩. 깊이는 쓰지 않아 뒤의 물체를 가리지 않음
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    // 해/달은 카메라 시야 거리(far)보다 멀리 있어도 잘리지 않게 깊이를 far 위치(1.0)로 고정 (GL 3.2 이상)
    // 고정된 깊이 1.0이 지운 깊이 1.0과 같아도 그려지도록 LEQUAL
    glEnable(GL_DEPTH_CLAMP);
    glDepthFunc(GL_LEQUAL);
    DrawSkyBody(viewProj, transformLoc, center, sunDir, sunFirst, sunVertexCount);
    DrawSkyBody(viewProj, transformLoc, center, -sunDir, moonFirst, moonVertexCount);
    glDisable(GL_DEPTH_CLAMP);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

// 반투명 구름: 불투명한 물체를 다 그린 뒤 마지막에 그려야 뒤의 물체가 비쳐 보임
void DrawClouds(const glm::mat4& viewProj, GLuint transformLoc) {
    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj));
    glBindVertexArray(mapVAO);

    // 먼 구름부터 그려야 앞 구름 너머로 뒤 구름이 제대로 비침 (클립 좌표 z = 카메라에서의 깊이)
    std::vector<std::pair<float, const Cloud*>> order;
    order.reserve(clouds.size());
    for (const Cloud& cloud : clouds)
        order.push_back({ (viewProj * glm::vec4(cloud.center, 1.0f)).z, &cloud });
    std::sort(order.begin(), order.end(),
        [](const auto& a, const auto& b) { return a.first > b.first; });

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (const auto& item : order) {
        const Cloud& cloud = *item.second;
        // 1) 깊이만 기록: 구름 하나 안에서 덩어리끼리 겹친 곳이 여러 번 섞여 진해지지 않게
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glDrawArrays(GL_TRIANGLES, cloud.first, cloud.count);
        // 2) 가장 앞면만 한 번 색을 섞어서 그림 → 구름마다 정해진 불투명도 그대로
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        glDrawArrays(GL_TRIANGLES, cloud.first, cloud.count);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
    }
    glDisable(GL_BLEND);
}
