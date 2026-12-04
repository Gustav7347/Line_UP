#include "obstacle.h"
#include "airplane.h"
#include "map.h"
#include "hud.h"
#include "airport.h" // 도착 공항 위치 (깜짝 새 떼를 공항 앞까지만)

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <vector>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

// ==================== 조절용 값 ====================
// --- 비 ---
static const int   RAIN_DROP_COUNT = 4000;                         // 비행기 주변 상자 안 빗방울 수 (렉 때문에 9000 → 4000)
static const glm::vec3 RAIN_BOX_HALF(140.0f, 90.0f, 170.0f);        // 비행기 주변 빗방울 상자 (반 크기)
static const float RAIN_BOX_AHEAD = 110.0f;                         // 상자 중심을 비행기 앞쪽으로 이만큼
static const glm::vec3 RAIN_VELOCITY(6.0f, -110.0f, 0.0f);          // 빗방울 낙하 속도 (살짝 옆바람)
static const float RAIN_STREAK_TIME = 0.035f;                       // 빗줄기 길이 = 상대 속도 * 이 시간
static const float RAIN_WIDTH_PER_DISTANCE = 0.0022f;                // 빗줄기 굵기 = 카메라까지 거리 * 이 값 (화면에서 약 2~3픽셀)
static const float RAIN_MIN_WIDTH = 0.04f;                          // 아주 가까운 빗줄기의 최소 굵기

// --- 우박 ---
static const float HAIL_PER_CLOUD_RATE = 12.0f;                      // 먹구름 하나가 초당 떨어뜨리는 우박 수 (클수록 피하기 어려움)
static const float HAIL_ACTIVE_BEFORE = 900.0f;                     // 비행기가 우박 구간 이만큼 앞에 오면 우박이 내리기 시작
static const float HAIL_ACTIVE_AFTER = 200.0f;                      // 우박 구간을 이만큼 지나면 더 만들지 않음
static const float HAIL_START_SPEED = 60.0f;                        // 처음 낙하 속도 (예전 30)
static const float HAIL_GRAVITY = 60.0f;                            // 낙하 가속도 (예전 30)
static const float HAIL_MAX_SPEED = 150.0f;                         // 최대 낙하 속도 (예전 80)
static const float HAIL_MIN_RADIUS = 0.45f, HAIL_MAX_RADIUS = 1.2f; // 우박 반지름 범위 (비행기 길이 15). 하나하나 전부 다른 크기
static const int   MAX_PARTICLES = 4000;

// --- 번개 (낙뢰 구간) ---
static const float LIGHTNING_ACTIVE_BEFORE = 700.0f;  // 낙뢰 구간 이만큼 앞에서부터 번개가 보이기 시작
static const float LIGHTNING_ACTIVE_AFTER = 100.0f;   // 낙뢰 구간을 이만큼 지나면 더 치지 않음
static const float LIGHTNING_MIN_GAP = 0.35f, LIGHTNING_MAX_GAP = 1.3f; // 번개와 다음 번개 사이 시간 (초)
static const float LIGHTNING_VIEW_BEHIND = 150.0f;    // 비행기 뒤로 이 거리 ~
static const float LIGHTNING_VIEW_AHEAD = 1000.0f;    // 앞으로 이 거리 안의 먹구름에서만 침 (보이는 곳에서)
static const float LIGHTNING_LIFE = 0.6f;             // 번개 하나가 보이는 시간 (초)
static const float LIGHTNING_GROUND_CHANCE = 0.75f;   // 땅까지 내리치는 비율 (나머지는 공중에서 갈라지다 끝남)
static const int   MAX_BOLTS = 5;
static const int   MAX_BOLT_SEGMENTS = 220;           // 번개 하나의 최대 선분 수 (줄기 64 + 가지)
static const glm::vec3 LIGHTNING_CORE_COLOR(0.92f, 0.95f, 1.0f);  // 번개 심 (거의 흰색)
static const glm::vec3 LIGHTNING_GLOW_COLOR(0.45f, 0.55f, 1.0f);  // 번개 둘레 빛 (푸른 보라)

// --- 피뢰침 (피뢰침 아이템 사용 중, HUD/hud.cpp IsLightningRodActive) ---
// 날개 양 끝 위에 작은 막대를 세우고, 낙뢰 구간의 번개 일부가 이 피뢰침으로 내리침
static const float ROD_STRIKE_CHANCE = 0.6f;                   // 피뢰침이 있을 때 번개가 피뢰침으로 칠 확률
static const glm::vec3 ROD_BASE_MODEL(14.4f, 2.5f, -1.0f);     // 오른쪽 날개 끝 윗면 (여객기 모델 좌표, 왼쪽은 x 반대)
static const float ROD_HEIGHT_MODEL = 4.0f;                    // 막대 높이 (모델 좌표, 실제로는 절반 = 2)
static const float ROD_RADIUS_MODEL = 0.14f;                   // 막대 반지름
static const float ROD_TIP_RADIUS_MODEL = 0.32f;               // 꼭대기 공 반지름
static const glm::vec4 ROD_COLOR(0.72f, 0.70f, 0.66f, 1.0f);   // 은색 막대
static const glm::vec4 ROD_TIP_COLOR(0.95f, 0.72f, 0.30f, 1.0f); // 구리색 꼭대기

// --- 비행기가 번개에 맞음 (피뢰침이 없을 때) ---
static const float PLANE_STRIKE_CHANCE = 0.12f;                // 낙뢰 구간 안에서 번개 하나가 비행기로 칠 확률
static const float LIGHTNING_HIT_DISTANCE = 5.0f;              // 다른 곳으로 친 번개도 이 거리 안을 지나가면 맞은 것
static const int   HULL_STRIKE = 2;                            // Bolt::rodSide 값: 피뢰침이 아니라 비행기 몸통으로 친 번개

// --- 새와 부딪힐 때 ---
static const float BIRD_HIT_RADIUS = 1.0f;                     // 새 몸통 반지름 (새 크기 1배 기준)
static const int   BIRD_FEATHER_COUNT = 12;                    // 부딪힌 곳에 흩날리는 깃털 조각 수

// --- 부딪혀서 깨질 때 ---
static const float HALF_LIFE_TIME = 0.9f;   // 반쪽 두 개가 사라질 때까지 (초)
static const float SPLIT_SPEED = 16.0f;     // 반쪽이 서로 벌어지는 속도
static const int   SHARD_COUNT = 10;        // 같이 튀는 작은 얼음 조각 수
static const float CARRY_RATIO = 0.8f;      // 깨진 조각이 비행기 속도를 얼마나 이어받는지
static const float AIR_DRAG = 1.6f;         // 조각이 공기 저항으로 느려지는 정도 (1/초)

static const glm::vec4 HAIL_COLOR(0.86f, 0.92f, 0.98f, 1.0f);       // 얼음색

// ==================== 파티클 ====================
enum class ParticleType { Stone, Half, Shard };

struct Particle {
    ParticleType type;
    glm::vec3 position;
    glm::vec3 velocity;
    glm::vec3 scale;     // 반지름 (축마다 살짝 달라서 울퉁불퉁)
    glm::quat rotation;
    glm::vec3 spinAxis;
    float spinSpeed;     // 라디안/초
    float life;          // 남은 시간 (Half, Shard만)
    float maxLife;
};

static std::vector<Particle> particles;
static std::mt19937 rng(2025);
static float spawnCarry = 0.0f; // 이번 프레임에 다 못 만든 소수점 개수
static unsigned int hailIndex = 0; // 지금까지 만든 우박 수 (크기를 전부 다르게 정할 때 사용)
static glm::vec3 lastPlanePos(0.0f);
static glm::vec3 planeVelocity(0.0f);
static bool hasLastPlanePos = false;

static float Rand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
static glm::vec3 RandUnit() {
    const float z = Rand(-1.0f, 1.0f);
    const float a = Rand(0.0f, glm::two_pi<float>());
    const float r = std::sqrt(1.0f - z * z);
    return glm::vec3(r * std::cos(a), z, r * std::sin(a));
}
// +Y 방향을 dir 방향으로 돌리는 회전
static glm::quat RotateUpTo(const glm::vec3& dir) {
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float c = glm::clamp(glm::dot(up, dir), -1.0f, 1.0f);
    glm::vec3 axis = glm::cross(up, dir);
    if (glm::dot(axis, axis) < 1e-8f) axis = glm::vec3(1.0f, 0.0f, 0.0f); // 정반대(또는 같은) 방향
    return glm::angleAxis(std::acos(c), glm::normalize(axis));
}
static glm::quat RandRotation() {
    return glm::angleAxis(Rand(0.0f, glm::two_pi<float>()), RandUnit());
}

// ==================== 메시 ====================
struct WeatherVertex {
    glm::vec3 position;
    glm::vec3 normal;
};
struct RainVertex {
    glm::vec3 position;
    glm::vec4 color;
};

static GLuint hailVAO, hailVBO;
static GLint sphereFirst, halfFirst;
static GLsizei sphereCount, halfCount;
static GLint cylinderFirst;   // 피뢰침 막대 (반지름 1, 높이 0 ~ 1 원기둥 옆면)
static GLsizei cylinderCount;
static GLuint rainVAO, rainVBO;
static std::vector<glm::vec3> rainDrops;
static std::vector<RainVertex> rainVertices;
static float rainCeiling = CLOUD_HIGHEST_Y; // 빗줄기가 보이는 가장 높은 곳 (InitWeather에서 구름 높이로 정함)
static float stormRainCeiling = CLOUD_HIGHEST_Y; // 낙뢰 구간 비가 보이는 가장 높은 곳

// 반지름 1 구 (위도 lat0 ~ lat1 부분만). 우박 = 전체, 반쪽 = 위 절반
static void AddSphere(std::vector<WeatherVertex>& v, int rings, int sectors, float maxLatitude) {
    auto point = [&](int ring, int sector) {
        const float lat = maxLatitude * ring / rings;
        const float lon = glm::two_pi<float>() * sector / sectors;
        const glm::vec3 d(std::sin(lat) * std::cos(lon), std::cos(lat), std::sin(lat) * std::sin(lon));
        return WeatherVertex{ d, d };
        };
    for (int ring = 0; ring < rings; ++ring)
        for (int sector = 0; sector < sectors; ++sector) {
            const WeatherVertex a = point(ring, sector), b = point(ring + 1, sector);
            const WeatherVertex c = point(ring + 1, sector + 1), d = point(ring, sector + 1);
            v.insert(v.end(), { a, b, c, a, c, d });
        }
}

static void InitHailMesh() {
    std::vector<WeatherVertex> v;
    sphereFirst = 0;
    AddSphere(v, 6, 8, glm::pi<float>());
    sphereCount = static_cast<GLsizei>(v.size());

    // 반쪽: 위쪽 반구 + 잘린 면(y = 0, 아래를 보는 원판)
    halfFirst = static_cast<GLint>(v.size());
    AddSphere(v, 3, 8, glm::half_pi<float>());
    const glm::vec3 down(0.0f, -1.0f, 0.0f);
    for (int i = 0; i < 8; ++i) {
        const float a = glm::two_pi<float>() * i / 8, b = glm::two_pi<float>() * (i + 1) / 8;
        v.insert(v.end(), {
            { glm::vec3(0.0f), down },
            { glm::vec3(std::cos(b), 0.0f, std::sin(b)), down },
            { glm::vec3(std::cos(a), 0.0f, std::sin(a)), down }
            });
    }
    halfCount = static_cast<GLsizei>(v.size()) - halfFirst;

    // 피뢰침 막대: 원기둥 옆면 (위아래 뚜껑은 공과 날개에 가려짐)
    cylinderFirst = static_cast<GLint>(v.size());
    for (int i = 0; i < 8; ++i) {
        const float a = glm::two_pi<float>() * i / 8, b = glm::two_pi<float>() * (i + 1) / 8;
        const glm::vec3 na(std::cos(a), 0.0f, std::sin(a)), nb(std::cos(b), 0.0f, std::sin(b));
        const WeatherVertex a0{ na, na }, b0{ nb, nb };
        const WeatherVertex a1{ na + glm::vec3(0, 1, 0), na }, b1{ nb + glm::vec3(0, 1, 0), nb };
        v.insert(v.end(), { a0, a1, b1, a0, b1, b0 });
    }
    cylinderCount = static_cast<GLsizei>(v.size()) - cylinderFirst;

    glGenVertexArrays(1, &hailVAO);
    glBindVertexArray(hailVAO);
    glGenBuffers(1, &hailVBO);
    glBindBuffer(GL_ARRAY_BUFFER, hailVBO);
    glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(WeatherVertex), v.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(WeatherVertex), reinterpret_cast<const void*>(offsetof(WeatherVertex, position)));
    glEnableVertexAttribArray(0);
    glDisableVertexAttribArray(1); // 색은 파티클마다 glVertexAttrib4f로 (투명도 포함)
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(WeatherVertex), reinterpret_cast<const void*>(offsetof(WeatherVertex, normal)));
    glEnableVertexAttribArray(2);
}

static void InitRain() {
    rainDrops.resize(RAIN_DROP_COUNT);
    for (glm::vec3& d : rainDrops)
        d = glm::vec3(Rand(-1.0f, 1.0f), Rand(-1.0f, 1.0f), Rand(-1.0f, 1.0f)) * RAIN_BOX_HALF; // 상자 기준, 첫 프레임에 월드로 옮김
    rainVertices.reserve(RAIN_DROP_COUNT * 6);

    glGenVertexArrays(1, &rainVAO);
    glBindVertexArray(rainVAO);
    glGenBuffers(1, &rainVBO);
    glBindBuffer(GL_ARRAY_BUFFER, rainVBO);
    glBufferData(GL_ARRAY_BUFFER, RAIN_DROP_COUNT * 6 * sizeof(RainVertex), nullptr, GL_DYNAMIC_DRAW); // 빗줄기 하나 = 삼각형 2개
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(RainVertex), reinterpret_cast<const void*>(offsetof(RainVertex, position)));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(RainVertex), reinterpret_cast<const void*>(offsetof(RainVertex, color)));
    glEnableVertexAttribArray(1);
    glDisableVertexAttribArray(2); // 법선 없음 → 조명 없이 정한 색 그대로 (InitShader의 (0,0,0))
}

static void InitLightning(); // 번개 VAO (아래 번개 부분)
static void InitBirdMesh();  // 새 VAO (아래 새 떼 부분)

void InitWeather() {
    // 비 구간(+앞뒤 여유) 구름 중 가장 높은 구름 꼭대기까지만 비가 보이게 (구름 높이가 제각각이라 map.cpp에서 계산)
    rainCeiling = GetHighestCloudTop(RAIN_START_Z - 200.0f, HAIL_END_Z + 200.0f); // 비 구간 + 우박 구간
    stormRainCeiling = GetHighestCloudTop(LIGHTNING_START_Z - 200.0f, LIGHTNING_END_Z + 200.0f); // 낙뢰 구간에도 비 (안개도 낌)
    InitHailMesh();
    InitRain();
    InitLightning();
    InitBirdMesh();
    particles.reserve(MAX_PARTICLES);
}

// ==================== 비 ====================
static glm::vec3 RainBoxCenter() {
    return GetAirplanePosition() + GetAirplaneForward() * RAIN_BOX_AHEAD;
}

static bool firstRainFrame = true;

// 빗방울 상자가 비 구간이나 낙뢰 구간에 걸쳐 있는지 (아니면 빗방울 계산을 아예 건너뜀 → 렉 줄이기)
static bool RainBoxNearRain(const glm::vec3& center) {
    const float lo = center.z - RAIN_BOX_HALF.z, hi = center.z + RAIN_BOX_HALF.z;
    return (hi >= RAIN_START_Z && lo < HAIL_END_Z) || (hi >= LIGHTNING_START_Z && lo < LIGHTNING_END_Z);
}

static void UpdateRain(float dt) {
    const glm::vec3 center = RainBoxCenter();
    if (firstRainFrame) {
        for (glm::vec3& d : rainDrops) d += center;
        firstRainFrame = false;
    }
    if (!RainBoxNearRain(center)) return; // 비 안 오는 곳: 다시 들어오면 상자 밖 빗방울은 아래에서 반대편으로 옮겨짐
    const glm::vec3 size = RAIN_BOX_HALF * 2.0f;
    for (glm::vec3& d : rainDrops) {
        d += RAIN_VELOCITY * dt;
        // 상자 밖으로 나간 빗방울은 반대편으로 옮김 → 비행기 주변에 항상 같은 양
        glm::vec3 rel = d - center;
        for (int i = 0; i < 3; ++i) {
            if (rel[i] < -RAIN_BOX_HALF[i]) rel[i] += size[i] * std::ceil((-RAIN_BOX_HALF[i] - rel[i]) / size[i]);
            if (rel[i] > RAIN_BOX_HALF[i])  rel[i] -= size[i] * std::ceil((rel[i] - RAIN_BOX_HALF[i]) / size[i]);
        }
        d = center + rel;
    }
}

// ==================== 우박 ====================
// n번째 우박의 크기: 황금비 수열(n * 0.618...의 소수 부분)은 같은 값이 다시 나오지 않고
// 범위 안에 고르게 퍼짐 → 우박마다 크기가 전부 다름. 작은 우박이 더 많도록 제곱해서 씀
static float HailRadius(unsigned int n) {
    const double golden = 0.6180339887498949;
    const float f = static_cast<float>(std::fmod(0.31 + n * golden, 1.0));
    return HAIL_MIN_RADIUS + (HAIL_MAX_RADIUS - HAIL_MIN_RADIUS) * f * f;
}

// 먹구름 덩어리(타원체) 안의 아무 점
static glm::vec3 RandomPointInPuff(const CloudPuff& puff) {
    glm::vec3 p;
    do {
        p = glm::vec3(Rand(-1.0f, 1.0f), Rand(-1.0f, 1.0f), Rand(-1.0f, 1.0f));
    } while (glm::dot(p, p) > 1.0f);
    return puff.center + p * puff.size * 0.85f; // 가장자리보다 살짝 안쪽
}

// 우박은 먹구름(map.cpp, z 2000 ~ 3000) 안에서 생겨서 아래로 떨어짐
static void SpawnHail(float dt) {
    const std::vector<CloudPuff>& puffs = GetDarkCloudPuffs();
    const float planeZ = GetAirplanePosition().z;
    if (puffs.empty() || planeZ < HAIL_START_Z - HAIL_ACTIVE_BEFORE || planeZ > HAIL_END_Z + HAIL_ACTIVE_AFTER) {
        spawnCarry = 0.0f;
        return;
    }

    // 먹구름 하나 = 덩어리 4개. 덩어리는 위에서 본 넓이에 비례해서 고름 (큰 덩어리에서 더 많이 떨어짐)
    float totalArea = 0.0f;
    for (const CloudPuff& puff : puffs) totalArea += puff.size.x * puff.size.z;
    const float cloudCount = puffs.size() / 4.0f;

    spawnCarry += HAIL_PER_CLOUD_RATE * cloudCount * dt;
    while (spawnCarry >= 1.0f && particles.size() < MAX_PARTICLES) {
        spawnCarry -= 1.0f;
        float pick = Rand(0.0f, totalArea);
        const CloudPuff* chosen = &puffs.back();
        for (const CloudPuff& puff : puffs) {
            pick -= puff.size.x * puff.size.z;
            if (pick <= 0.0f) { chosen = &puff; break; }
        }

        Particle p;
        p.type = ParticleType::Stone;
        p.position = RandomPointInPuff(*chosen);
        p.position.x = glm::clamp(p.position.x, -FLIGHT_HALF_WIDTH, FLIGHT_HALF_WIDTH);
        p.velocity = glm::vec3(0.0f, -HAIL_START_SPEED, 0.0f);
        const float r = HailRadius(hailIndex++);
        p.scale = r * glm::vec3(Rand(0.85f, 1.1f), Rand(0.85f, 1.1f), Rand(0.85f, 1.1f)); // 살짝 울퉁불퉁
        p.rotation = RandRotation();
        p.spinAxis = RandUnit();
        p.spinSpeed = Rand(1.0f, 4.0f);
        p.life = p.maxLife = 0.0f;
        particles.push_back(p);
    }
    spawnCarry = std::fmod(spawnCarry, 1.0f);
}

// --- 비행기 충돌 모양: 여객기 모델(airport.cpp airliner, 길이 30 기준)의 큰 부품 상자들 ---
struct PartBox { glm::vec3 bottom, size; };
static const PartBox PLANE_PARTS[] = {
    { { 0.0f, 1.2f, -1.0f },{ 3.5f, 3.5f, 28.0f } },  // 동체
    { { 0.0f, 1.6f, 14.0f },{ 2.8f, 2.6f, 2.0f } },   // 기수
    { { 0.0f, 2.0f, -1.0f },{ 30.0f, 0.5f, 6.0f } },  // 주 날개
    { { -6.5f, 0.6f, 1.5f },{ 1.6f, 1.6f, 4.0f } },   // 왼쪽 엔진
    { { 6.5f, 0.6f, 1.5f },{ 1.6f, 1.6f, 4.0f } },   // 오른쪽 엔진
    { { 0.0f, 4.7f, -12.5f },{ 0.5f, 6.0f, 4.0f } },   // 수직 꼬리날개
    { { 0.0f, 3.7f, -12.5f },{ 11.0f, 0.4f, 3.0f } },  // 수평 꼬리날개
};
static const float MODEL_SCALE = 15.0f / 30.0f; // airplane.cpp PLANE_LENGTH 15 / 모델 원래 길이 30

// 비행기 모델 좌표 → 월드 (airplane.cpp DrawAirplane과 같은 변환)
static glm::mat4 PlaneModelToWorld() {
    const glm::vec3 forward = GetAirplaneForward();
    const glm::vec3 up = GetAirplaneUp();
    const glm::vec3 right = glm::normalize(glm::cross(up, forward));
    glm::mat4 model = glm::translate(glm::mat4(1.0f), GetAirplanePosition());
    model = model * glm::mat4(glm::vec4(right, 0.0f), glm::vec4(up, 0.0f), glm::vec4(forward, 0.0f), glm::vec4(0, 0, 0, 1));
    model = glm::rotate(model, glm::radians(-GetAirplanePitch()), glm::vec3(1.0f, 0.0f, 0.0f)); // 기수 들림 = -X 회전
    model = glm::translate(model, glm::vec3(0.0f, -0.5f, 0.0f)); // DrawAirplane의 -BOX_SIZE.y * 0.5
    model = glm::scale(model, glm::vec3(MODEL_SCALE));
    return model;
}

// 월드 → 비행기 모델 좌표
static glm::mat4 WorldToPlaneModel() {
    return glm::inverse(PlaneModelToWorld());
}

// 피뢰침 꼭대기(공 가운데) 월드 위치. side = -1 왼쪽 날개, +1 오른쪽 날개
static glm::vec3 RodTipWorld(int side) {
    const glm::vec3 local(ROD_BASE_MODEL.x * side, ROD_BASE_MODEL.y + ROD_HEIGHT_MODEL, ROD_BASE_MODEL.z);
    return glm::vec3(PlaneModelToWorld() * glm::vec4(local, 1.0f));
}

// 비행기로 치는 번개의 끝: 피뢰침 꼭대기 또는 (피뢰침이 없으면) 동체 윗면
static glm::vec3 StrikePointWorld(int side) {
    if (side != HULL_STRIKE) return RodTipWorld(side);
    return glm::vec3(PlaneModelToWorld() * glm::vec4(0.0f, 4.7f, 2.0f, 1.0f));
}

// 구(모델 좌표)가 상자 하나라도 닿으면 충돌. 닿은 면의 바깥 방향(모델 좌표)도 돌려줌
static bool HitsPlane(const glm::vec3& p, float radius, glm::vec3& outNormal) {
    for (const PartBox& b : PLANE_PARTS) {
        const glm::vec3 center = b.bottom + glm::vec3(0.0f, b.size.y * 0.5f, 0.0f);
        const glm::vec3 half = b.size * 0.5f;
        const glm::vec3 closest = glm::clamp(p, center - half, center + half);
        const glm::vec3 diff = p - closest;
        if (glm::dot(diff, diff) <= radius * radius) {
            outNormal = glm::dot(diff, diff) > 1e-6f ? glm::normalize(diff) : glm::vec3(0.0f, 1.0f, 0.0f);
            return true;
        }
    }
    return false;
}

// 우박이 비행기에 맞음 → 반쪽 두 개가 서로 반대로 벌어지고, 작은 얼음 조각이 튐
static void Shatter(const Particle& stone, const glm::vec3& hitNormal, std::vector<Particle>& out) {
    const float r = (stone.scale.x + stone.scale.y + stone.scale.z) / 3.0f;
    const glm::vec3 carried = planeVelocity * CARRY_RATIO;
    // 쪼개지는 방향: 부딪힌 면과 나란한 방향 중 하나 (면에서 튀어나오며 양옆으로 갈라짐)
    glm::vec3 splitAxis = glm::cross(hitNormal, RandUnit());
    if (glm::dot(splitAxis, splitAxis) < 1e-4f) splitAxis = glm::cross(hitNormal, glm::vec3(1, 0, 0));
    splitAxis = glm::normalize(splitAxis);
    const glm::vec3 bounce = hitNormal * Rand(4.0f, 8.0f);

    for (int side = -1; side <= 1; side += 2) {
        Particle h;
        h.type = ParticleType::Half;
        const glm::vec3 dir = splitAxis * static_cast<float>(side);
        h.position = stone.position + dir * (r * 0.3f);
        h.velocity = carried + bounce + dir * SPLIT_SPEED * Rand(0.8f, 1.2f);
        h.scale = stone.scale;
        // 반구의 잘린 면(-Y)이 서로 마주 보게: 반구의 +Y를 벌어지는 방향으로 돌림
        h.rotation = RotateUpTo(dir);
        h.spinAxis = glm::normalize(glm::cross(dir, hitNormal) + RandUnit() * 0.3f);
        h.spinSpeed = Rand(6.0f, 11.0f);
        h.life = h.maxLife = HALF_LIFE_TIME;
        out.push_back(h);
    }
    for (int i = 0; i < SHARD_COUNT; ++i) {
        Particle s;
        s.type = ParticleType::Shard;
        s.position = stone.position;
        s.velocity = carried + hitNormal * Rand(2.0f, 10.0f) + RandUnit() * Rand(8.0f, 20.0f);
        s.scale = glm::vec3(r * Rand(0.12f, 0.25f));
        s.rotation = RandRotation();
        s.spinAxis = RandUnit();
        s.spinSpeed = Rand(5.0f, 15.0f);
        s.life = s.maxLife = Rand(0.4f, 0.75f);
        out.push_back(s);
    }
}

static void UpdateHail(float dt, const glm::vec3& prevPlane, const glm::vec3& plane) {
    SpawnHail(dt);

    const glm::mat4 toModel = WorldToPlaneModel();
    const glm::vec3 planeMove = plane - prevPlane;
    std::vector<Particle> born;
    size_t alive = 0;
    for (size_t i = 0; i < particles.size(); ++i) {
        Particle p = particles[i];
        bool keep = true;
        if (p.type == ParticleType::Stone) {
            const glm::vec3 before = p.position;
            p.velocity.y = std::max(-HAIL_MAX_SPEED, p.velocity.y - HAIL_GRAVITY * dt);
            p.position += p.velocity * dt;

            // 비행기와 충돌 검사: 이번 프레임 이동을 5번 나눠서 봄 (빨라도 얇은 날개를 뚫고 지나가지 않게)
            const float radius = (p.scale.x + p.scale.y + p.scale.z) / 3.0f / MODEL_SCALE;
            for (int s = 1; s <= 5 && keep; ++s) {
                const float t = s / 5.0f;
                // 비행기도 이번 프레임에 움직였으므로, 비행기 기준 상대 위치로 비교
                const glm::vec3 world = glm::mix(before, p.position, t) + planeMove * (1.0f - t);
                const glm::vec3 local = glm::vec3(toModel * glm::vec4(world, 1.0f));
                glm::vec3 normal;
                if (HitsPlane(local, radius, normal)) {
                    const glm::vec3 worldNormal = glm::normalize(glm::vec3(glm::transpose(toModel) * glm::vec4(normal, 0.0f)));
                    Particle hit = p;
                    hit.position = world - planeMove * (1.0f - t);
                    Shatter(hit, worldNormal, born);
                    OnAirplaneHit(AirplaneHit::Hail); // 내구도 감소, 보호막 중이면 막음 (HUD/hud.cpp)
                    keep = false;
                }
            }
            // 안 맞은 우박은 바닥에 닿으면 사라짐
            if (keep && p.position.y - p.scale.y <= GROUND_Y) keep = false;
        }
        else {
            // 깨진 조각: 중력 + 공기 저항으로 느려지면서 흩어지다가 수명이 다하면 사라짐
            p.velocity.y -= HAIL_GRAVITY * dt;
            p.velocity *= std::exp(-AIR_DRAG * dt);
            p.position += p.velocity * dt;
            p.life -= dt;
            if (p.life <= 0.0f || p.position.y <= GROUND_Y) keep = false;
        }
        p.rotation = glm::normalize(glm::angleAxis(p.spinSpeed * dt, p.spinAxis) * p.rotation);
        if (keep) particles[alive++] = p;
    }
    particles.resize(alive);
    for (const Particle& p : born)
        if (particles.size() < MAX_PARTICLES) particles.push_back(p);
}

// ==================== 번개 (낙뢰 구간) ====================
// 낙뢰 구간 먹구름(map.cpp GetLightningCloudPuffs) 아래에서 지그재그 번개가 땅으로 내리침.
// 모양은 칠 때 한 번만 만들고(중간점 흔들기), 매 프레임은 밝기만 바뀜 → 번쩍 / 잠깐 꺼짐 / 다시 번쩍 / 서서히 사라짐
struct BoltSegment {
    glm::vec3 a, b;
    float width;      // 심의 굵기
    float brightness; // 줄기 1, 가지는 더 어둡게
};
struct Bolt {
    std::vector<BoltSegment> segments;
    glm::vec3 origin; // 구름 밑 시작점
    float age;
    int rodSide;      // 0 = 땅/공중으로, -1/+1 = 왼쪽/오른쪽 피뢰침으로, HULL_STRIKE = 비행기 몸통으로 (비행기를 따라 끝이 움직임)
    glm::vec3 end;    // 칠 때의 끝점 (피뢰침 번개는 그릴 때 지금 피뢰침 위치로 옮김)
};
static std::vector<Bolt> bolts;
static float nextStrikeTime = 0.0f;
static float lightningFlash = 0.0f;
static GLuint lightningVAO, lightningVBO;
static std::vector<RainVertex> lightningVertices;

// 선분 a → b를 지그재그로: 가운데 점을 옆으로 흔들고 양쪽 반을 다시 나누기를 depth번 반복
static void AddJagged(std::vector<BoltSegment>& out, const glm::vec3& a, const glm::vec3& b,
    int depth, float width, float brightness, float roughness) {
    if (depth == 0 || out.size() >= MAX_BOLT_SEGMENTS) {
        out.push_back({ a, b, width, brightness });
        return;
    }
    const glm::vec3 dir = b - a;
    const float length = glm::length(dir);
    // dir에 수직인 아무 방향으로 흔듦
    glm::vec3 side = glm::cross(dir, RandUnit());
    if (glm::dot(side, side) < 1e-6f) side = glm::cross(dir, glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::vec3 mid = (a + b) * 0.5f + glm::normalize(side) * length * roughness * Rand(-1.0f, 1.0f);
    AddJagged(out, a, mid, depth - 1, width, brightness, roughness);
    AddJagged(out, mid, b, depth - 1, width, brightness, roughness);
}

static void Strike(const CloudPuff& puff) {
    Bolt bolt;
    bolt.age = 0.0f;
    bolt.rodSide = 0;
    // 구름 덩어리 아래쪽 안에서 시작 (구름에 가려진 채로 나오게)
    bolt.origin = puff.center + glm::vec3(Rand(-0.5f, 0.5f) * puff.size.x, -puff.size.y * 0.5f, Rand(-0.5f, 0.5f) * puff.size.z);
    const float height = bolt.origin.y - GROUND_Y;
    glm::vec3 end = bolt.origin + glm::vec3(Rand(-0.35f, 0.35f) * height, 0.0f, Rand(-0.35f, 0.35f) * height);
    if (Rand(0.0f, 1.0f) < LIGHTNING_GROUND_CHANCE) end.y = GROUND_Y;                       // 땅까지
    else end.y = std::max(GROUND_Y + 15.0f, bolt.origin.y - Rand(0.35f, 0.6f) * height); // 공중에서 끝남

    // 줄기: 64개 선분
    bolt.segments.reserve(MAX_BOLT_SEGMENTS);
    AddJagged(bolt.segments, bolt.origin, end, 6, 0.55f, 1.0f, 0.16f);
    const size_t trunkCount = bolt.segments.size();

    // 가지: 줄기 위쪽 70% 중 몇 곳에서 옆아래로 갈라짐 (가늘고 어둡게)
    const int branchCount = 3 + static_cast<int>(Rand(0.0f, 3.0f));
    for (int i = 0; i < branchCount; ++i) {
        const size_t at = static_cast<size_t>(Rand(0.05f, 0.7f) * trunkCount);
        const glm::vec3 start = bolt.segments[at].a;
        const float remain = start.y - end.y;
        if (remain < 10.0f) continue;
        const float len = remain * Rand(0.25f, 0.55f);
        const float angle = Rand(0.0f, glm::two_pi<float>());
        const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(angle) * Rand(0.5f, 1.1f), -1.0f, std::sin(angle) * Rand(0.5f, 1.1f)));
        AddJagged(bolt.segments, start, start + dir * len, 4, 0.28f, 0.55f, 0.2f);
    }
    bolt.end = end;
    bolts.push_back(std::move(bolt));
}

// 비행기로 치는 번개: 비행기 위쪽(조금 앞)의 먹구름 중 가장 가까운 구름에서 피뢰침 꼭대기(side = -1, +1)나 몸통(HULL_STRIKE)으로
// 알맞은 구름이 없으면 false (그럼 평소처럼 아무 데나 침)
static bool StrikePlane(const std::vector<CloudPuff>& puffs, int side) {
    const glm::vec3 tip = StrikePointWorld(side);
    const CloudPuff* best = nullptr;
    float bestDistance = 1e9f;
    for (const CloudPuff& puff : puffs) {
        const float bottom = puff.center.y - puff.size.y * 0.5f;
        if (bottom < tip.y + 30.0f) continue;                                    // 피뢰침보다 충분히 위에 있는 구름만
        if (puff.center.z < tip.z + 40.0f || puff.center.z > tip.z + 450.0f) continue; // 비행기 앞쪽 (화면에 보이게)
        const float d = glm::length(glm::vec2(puff.center.x - tip.x, puff.center.z - tip.z));
        if (d > (bottom - tip.y) * 2.5f) continue; // 너무 옆으로 누운 번개가 되지 않게 (위쪽에 있는 구름만)
        if (d < bestDistance) { bestDistance = d; best = &puff; }
    }
    if (!best) return false;

    Bolt bolt;
    bolt.age = 0.0f;
    bolt.rodSide = side;
    bolt.origin = best->center + glm::vec3(Rand(-0.3f, 0.3f) * best->size.x, -best->size.y * 0.5f, Rand(-0.3f, 0.3f) * best->size.z);
    bolt.end = tip;
    bolt.segments.reserve(MAX_BOLT_SEGMENTS);
    AddJagged(bolt.segments, bolt.origin, tip, 6, 0.4f, 1.0f, 0.13f);
    const size_t trunkCount = bolt.segments.size();
    // 짧은 가지 1~2개 (공중에서 끝남)
    const int branchCount = 1 + static_cast<int>(Rand(0.0f, 2.0f));
    for (int i = 0; i < branchCount; ++i) {
        const glm::vec3 start = bolt.segments[static_cast<size_t>(Rand(0.1f, 0.6f) * trunkCount)].a;
        const float angle = Rand(0.0f, glm::two_pi<float>());
        const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(angle), -1.2f, std::sin(angle)));
        AddJagged(bolt.segments, start, start + dir * (start.y - tip.y) * Rand(0.2f, 0.4f), 4, 0.28f, 0.55f, 0.2f);
    }
    bolts.push_back(std::move(bolt));
    return true;
}

// 번개 줄기나 가지가 비행기 바로 옆을 지나가는지
static bool BoltTouchesPlane(const Bolt& bolt, const glm::vec3& plane) {
    for (const BoltSegment& s : bolt.segments) {
        const glm::vec3 d = s.b - s.a;
        const float t = glm::clamp(glm::dot(plane - s.a, d) / std::max(glm::dot(d, d), 1e-6f), 0.0f, 1.0f);
        if (glm::length(s.a + d * t - plane) <= LIGHTNING_HIT_DISTANCE) return true;
    }
    return false;
}

// 시간에 따른 밝기: 번쩍(1) → 잠깐 어두움 → 다시 번쩍 → 서서히 꺼짐
static float BoltIntensity(float t) {
    if (t < 0.06f) return 1.0f;
    if (t < 0.11f) return 0.25f;
    if (t < 0.17f) return 0.9f;
    if (t < 0.22f) return 0.2f;
    const float k = 1.0f - (t - 0.22f) / (LIGHTNING_LIFE - 0.22f);
    return 0.75f * std::max(k, 0.0f) * std::max(k, 0.0f);
}

static void InitLightning() {
    lightningVertices.reserve(MAX_BOLTS * MAX_BOLT_SEGMENTS * 18);
    glGenVertexArrays(1, &lightningVAO);
    glBindVertexArray(lightningVAO);
    glGenBuffers(1, &lightningVBO);
    glBindBuffer(GL_ARRAY_BUFFER, lightningVBO);
    glBufferData(GL_ARRAY_BUFFER, MAX_BOLTS * MAX_BOLT_SEGMENTS * 18 * sizeof(RainVertex), nullptr, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(RainVertex), reinterpret_cast<const void*>(offsetof(RainVertex, position)));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(RainVertex), reinterpret_cast<const void*>(offsetof(RainVertex, color)));
    glEnableVertexAttribArray(1);
    glDisableVertexAttribArray(2); // 법선 없음 → 조명 없이 정한 색 그대로
}

static void UpdateLightning(float dt) {
    // 지난 번개 나이 먹기, 다 된 것 지우기
    for (Bolt& b : bolts) b.age += dt;
    bolts.erase(std::remove_if(bolts.begin(), bolts.end(), [](const Bolt& b) { return b.age >= LIGHTNING_LIFE; }), bolts.end());

    const glm::vec3 plane = GetAirplanePosition();
    const std::vector<CloudPuff>& puffs = GetLightningCloudPuffs();
    const bool active = !puffs.empty() && plane.z >= LIGHTNING_START_Z - LIGHTNING_ACTIVE_BEFORE && plane.z <= LIGHTNING_END_Z + LIGHTNING_ACTIVE_AFTER;
    if (active) {
        nextStrikeTime -= dt;
        if (nextStrikeTime <= 0.0f && static_cast<int>(bolts.size()) < MAX_BOLTS) {
            nextStrikeTime = Rand(LIGHTNING_MIN_GAP, LIGHTNING_MAX_GAP);
            // 비행기 앞쪽(보이는 곳)의 먹구름 중 하나에서 침
            std::vector<const CloudPuff*> visible;
            for (const CloudPuff& puff : puffs)
                if (puff.center.z > plane.z - LIGHTNING_VIEW_BEHIND && puff.center.z < plane.z + LIGHTNING_VIEW_AHEAD)
                    visible.push_back(&puff);
            // 피뢰침 아이템 사용 중이면 번개 일부가 날개 끝 피뢰침으로 침 (HUD/hud.cpp)
            // 없으면 낙뢰 구간 안에서 가끔 비행기 몸통으로 침 → 내구도 감소
            bool toPlane = false;
            if (IsLightningRodActive())
                toPlane = Rand(0.0f, 1.0f) < ROD_STRIKE_CHANCE && StrikePlane(puffs, Rand(0.0f, 1.0f) < 0.5f ? -1 : 1);
            else if (plane.z >= LIGHTNING_START_Z && plane.z <= LIGHTNING_END_Z && Rand(0.0f, 1.0f) < PLANE_STRIKE_CHANCE) {
                toPlane = StrikePlane(puffs, HULL_STRIKE);
                if (toPlane) OnAirplaneHit(AirplaneHit::Lightning);
            }
            if (!toPlane && !visible.empty()) {
                Strike(*visible[static_cast<size_t>(Rand(0.0f, 0.999f) * visible.size())]);
                if (BoltTouchesPlane(bolts.back(), plane)) OnAirplaneHit(AirplaneHit::Lightning);
            }
        }
    }

    // 주변이 번쩍 밝아지는 정도: 가까운 번개일수록 큼
    lightningFlash = 0.0f;
    for (const Bolt& b : bolts) {
        const float distance = glm::length(b.origin - plane);
        const float closeness = glm::clamp(1.0f - distance / 1400.0f, 0.25f, 1.0f);
        lightningFlash = std::max(lightningFlash, BoltIntensity(b.age) * closeness);
    }
}

float GetLightningFlash() {
    return lightningFlash;
}

// ==================== 새 떼 (우박 구간과 낙뢰 구간 사이) ====================
// 비행기 앞쪽 멀리서 새 떼(V자 대형)가 생겨서 비행기 쪽으로 덮쳐 옴.
// 새는 생길 때 "그 순간 비행기가 있던 곳"을 바라보고, 그 방향으로 일직선으로만 날아감 (비행기를 따라오지 않음)
// 모델: 몸통(위는 갈색, 배는 밝은 색) + 머리 + 눈 + 주황 부리 + 꽁지깃 + 날개(안쪽·바깥쪽 두 마디, 끝에 칼깃)
//       날개는 어깨에서 위아래로 퍼덕이고, 바깥쪽 마디는 조금 늦게 더 크게 꺾여서 실제 새처럼 휘어짐
static const float BIRD_ACTIVE_BEFORE = 500.0f;   // 새 떼 구간 이만큼 앞에서부터 새 떼가 날아오기 시작
static const float BIRD_ACTIVE_END_MARGIN = 300.0f; // 새 떼 구간 끝 이만큼 앞까지만 새 떼를 만듦
static const float BIRD_MIN_GAP = 0.7f, BIRD_MAX_GAP = 1.5f; // 새 떼와 다음 새 떼 사이 시간 (초). 예전 1.4 ~ 2.8
static const float BIRD_SPAWN_AHEAD_MIN = 480.0f, BIRD_SPAWN_AHEAD_MAX = 680.0f; // 비행기 앞 이 거리에서 생김
static const float BIRD_SPAWN_SIDE = 160.0f;      // 좌우로 이만큼까지 흩어져서 생김
static const float BIRD_SPAWN_BELOW = 50.0f, BIRD_SPAWN_ABOVE = 70.0f; // 비행기보다 아래 ~ 위
static const float BIRD_MIN_Y = 40.0f;            // 땅에 너무 붙지 않게
static const float BIRD_MIN_SPEED = 70.0f, BIRD_MAX_SPEED = 90.0f; // 새가 날아오는 속도
static const int   BIRD_FLOCK_MIN = 6, BIRD_FLOCK_MAX = 14; // 한 떼의 새 수. 예전 5 ~ 11
static const float BIRD_SPACING_BACK = 11.0f;     // V자 대형: 한 줄 뒤로 갈 때마다 뒤로 (새가 커져서 5 → 11)
static const float BIRD_SPACING_SIDE = 10.0f;     // V자 대형: 한 줄 뒤로 갈 때마다 옆으로 (4.5 → 10)
static const float BIRD_LIFE = 14.0f;             // 이 시간이 지나면 사라짐
static const float BIRD_REMOVE_BEHIND = 200.0f;   // 비행기 뒤로 이만큼 지나가면 사라짐
static const int   MAX_BIRDS = 220; // 예전 110
static const float BIRD_SCALE = 1.4f;             // 새 크기 (모델 날개 길이 약 6.8 → 약 9.5, 비행기 날개 폭 15). 예전 0.6은 너무 작아서 잘 안 보임
static const float BIRD_FLAP_ANGLE = 32.0f;       // 날갯짓 크기 (도)
static const float BIRD_MIN_FLAP = 12.0f, BIRD_MAX_FLAP = 17.0f; // 날갯짓 빠르기 (라디안/초, 약 2~2.7번/초)
// --- 깜짝 새 떼: 새 떼 구간이 아닌 곳에서도 한 판에 몇 번, 갑자기 가까이에서 나타남 ---
static const int   SURPRISE_FLOCK_COUNT = 2;              // 한 판에 깜짝 새 떼 수 (위치는 실행할 때마다 무작위)
static const float SURPRISE_FIRST_Z = 700.0f;             // 출발 공항 바로 위는 빼고 이 z부터
static const float SURPRISE_BEFORE_DEST = 700.0f;         // 도착 공항 이만큼 앞까지
static const float SURPRISE_ZONE_MARGIN = 400.0f;         // 새 떼 구간 앞뒤 이만큼은 빼고 (원래 새 떼와 안 겹치게)
static const float SURPRISE_AHEAD_MIN = 260.0f, SURPRISE_AHEAD_MAX = 360.0f; // 평소보다 가까이에서 나타남
static const int   SURPRISE_EXTRA_BIRDS = 4;              // 평소 떼보다 새가 더 많음

struct BirdVertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec4 color;
};

struct Bird {
    glm::vec3 position;
    glm::vec3 velocity;   // 생길 때 정한 뒤로 바뀌지 않음 (일직선)
    glm::mat4 orientation; // 새 모델의 +Z(머리)가 velocity 방향
    float scale;
    float flapSpeed;
    float flapPhase;
    float age;
};

static std::vector<Bird> birds;
static float nextFlockTime = 0.0f;
static std::vector<float> surpriseFlockZ; // 깜짝 새 떼가 나타날 z (비행기가 이 z를 지나면 생김, 작은 것부터)
static GLuint birdVAO, birdVBO;
static GLint birdBodyFirst, birdInnerFirst, birdOuterFirst;
static GLsizei birdBodyCount, birdInnerCount, birdOuterCount;

static const glm::vec4 BIRD_BACK_COLOR(0.30f, 0.25f, 0.20f, 1.0f);   // 등, 날개 윗면 (갈색)
static const glm::vec4 BIRD_BELLY_COLOR(0.80f, 0.77f, 0.70f, 1.0f);  // 배, 날개 아랫면 (밝은 베이지)
static const glm::vec4 BIRD_HEAD_COLOR(0.22f, 0.20f, 0.18f, 1.0f);   // 머리 (진한 갈색)
static const glm::vec4 BIRD_TIP_COLOR(0.10f, 0.09f, 0.09f, 1.0f);    // 칼깃 끝 (거의 검정)
static const glm::vec4 BIRD_BEAK_COLOR(0.95f, 0.62f, 0.15f, 1.0f);   // 부리 (주황)
static const glm::vec4 BIRD_EYE_COLOR(0.03f, 0.03f, 0.03f, 1.0f);    // 눈

// 타원체 (center, 반지름 radius). 색은 법선이 위를 볼수록 topColor, 아래를 볼수록 bottomColor
static void AddBirdEllipsoid(std::vector<BirdVertex>& v, const glm::vec3& center, const glm::vec3& radius,
    const glm::vec4& topColor, const glm::vec4& bottomColor, int rings, int sectors) {
    auto point = [&](int ring, int sector) {
        const float lat = glm::pi<float>() * ring / rings;
        const float lon = glm::two_pi<float>() * sector / sectors;
        // 축이 Z(앞뒤)인 타원체: 링은 앞뒤 방향으로 나눔
        const glm::vec3 d(std::sin(lat) * std::cos(lon), std::sin(lat) * std::sin(lon), std::cos(lat));
        const glm::vec3 n = glm::normalize(d / radius);
        const float t = glm::smoothstep(-0.35f, 0.35f, n.y);
        return BirdVertex{ center + d * radius, n, glm::mix(bottomColor, topColor, t) };
        };
    for (int ring = 0; ring < rings; ++ring)
        for (int sector = 0; sector < sectors; ++sector) {
            const BirdVertex a = point(ring, sector), b = point(ring + 1, sector);
            const BirdVertex c = point(ring + 1, sector + 1), d = point(ring, sector + 1);
            v.insert(v.end(), { a, b, c, a, c, d });
        }
}

static void AddBirdTriangle(std::vector<BirdVertex>& v, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec4& color) {
    const glm::vec3 n = glm::normalize(glm::cross(b - a, c - a));
    v.insert(v.end(), { { a, n, color }, { b, n, color }, { c, n, color } });
}

// 납작한 판(날개, 꽁지): 윗면(법선 위) + 아랫면(법선 아래), 두께 thickness.
// outline = XZ 평면 위 외곽선 점들, fan = 부채꼴로 나눌 가운데 점. 색은 점마다 (윗면 색, 아랫면 색)
static void AddBirdPlate(std::vector<BirdVertex>& v, const std::vector<glm::vec2>& outline, const glm::vec2& fan,
    const std::vector<glm::vec4>& topColors, const std::vector<glm::vec4>& bottomColors, float thickness, float centerLift) {
    const glm::vec3 up(0.0f, 1.0f, 0.0f), down(0.0f, -1.0f, 0.0f);
    const float h = thickness * 0.5f;
    const glm::vec4 topCenter = topColors[0], bottomCenter = bottomColors[0];
    const size_t n = outline.size();
    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        const glm::vec3 c(fan.x, centerLift, fan.y);
        const glm::vec3 a(outline[i].x, 0.0f, outline[i].y), b(outline[j].x, 0.0f, outline[j].y);
        // 윗면 (가운데가 살짝 솟은 날개 단면 느낌)
        v.insert(v.end(), { { c + up * h, up, topCenter }, { a + up * h, up, topColors[i] }, { b + up * h, up, topColors[j] } });
        // 아랫면
        v.insert(v.end(), { { c + down * h, down, bottomCenter }, { b + down * h, down, bottomColors[j] }, { a + down * h, down, bottomColors[i] } });
    }
}

static void PlaceSurpriseFlocks();

static void InitBirdMesh() {
    std::vector<BirdVertex> v;
    // --- 몸통 + 머리 + 부리 + 눈 + 꽁지 (한 번에 그림). 모델 좌표: +Z = 머리 쪽, +Y = 위, 길이 약 3.3 ---
    birdBodyFirst = 0;
    AddBirdEllipsoid(v, glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.36f, 0.33f, 1.0f), BIRD_BACK_COLOR, BIRD_BELLY_COLOR, 8, 10);   // 몸통
    AddBirdEllipsoid(v, glm::vec3(0.0f, 0.10f, 0.85f), glm::vec3(0.22f, 0.22f, 0.30f), BIRD_HEAD_COLOR, BIRD_BELLY_COLOR, 6, 8); // 목
    AddBirdEllipsoid(v, glm::vec3(0.0f, 0.20f, 1.12f), glm::vec3(0.25f, 0.24f, 0.29f), BIRD_HEAD_COLOR, BIRD_HEAD_COLOR, 6, 8);  // 머리
    for (int side = -1; side <= 1; side += 2)  // 눈 (머리 양옆)
        AddBirdEllipsoid(v, glm::vec3(0.17f * side, 0.29f, 1.22f), glm::vec3(0.06f), BIRD_EYE_COLOR, BIRD_EYE_COLOR, 3, 5);
    {   // 부리: 앞으로 뾰족한 사각뿔 (위아래가 살짝 납작)
        const glm::vec3 tip(0.0f, 0.12f, 1.85f);
        const glm::vec3 b0(-0.09f, 0.22f, 1.36f), b1(0.09f, 0.22f, 1.36f), b2(0.09f, 0.08f, 1.36f), b3(-0.09f, 0.08f, 1.36f);
        AddBirdTriangle(v, b0, b1, tip, BIRD_BEAK_COLOR);
        AddBirdTriangle(v, b1, b2, tip, BIRD_BEAK_COLOR * glm::vec4(0.85f, 0.85f, 0.85f, 1.0f));
        AddBirdTriangle(v, b2, b3, tip, BIRD_BEAK_COLOR * glm::vec4(0.75f, 0.75f, 0.75f, 1.0f));
        AddBirdTriangle(v, b3, b0, tip, BIRD_BEAK_COLOR * glm::vec4(0.85f, 0.85f, 0.85f, 1.0f));
    }
    {   // 꽁지깃: 뒤로 퍼지는 부채꼴 (끝이 살짝 갈라짐)
        const std::vector<glm::vec2> tail = {
            { 0.20f, -0.75f }, { 0.48f, -1.55f }, { 0.22f, -1.48f }, { 0.0f, -1.62f },
            { -0.22f, -1.48f }, { -0.48f, -1.55f }, { -0.20f, -0.75f } };
        std::vector<glm::vec4> top, bottom;
        for (const glm::vec2& p : tail) {
            const float k = glm::smoothstep(-0.8f, -1.55f, p.y); // 끝으로 갈수록 진하게
            top.push_back(glm::mix(BIRD_BACK_COLOR, BIRD_TIP_COLOR, k));
            bottom.push_back(glm::mix(BIRD_BELLY_COLOR, BIRD_BACK_COLOR, k));
        }
        const size_t first = v.size();
        AddBirdPlate(v, tail, glm::vec2(0.0f, -0.95f), top, bottom, 0.06f, 0.0f);
        for (size_t i = first; i < v.size(); ++i) v[i].position.y += 0.05f; // 몸통 뒤쪽 위에 붙임
    }
    birdBodyCount = static_cast<GLsizei>(v.size());

    // --- 안쪽 날개 (오른쪽, 어깨 = 원점에서 +X로 1.45). 왼쪽은 X를 뒤집어서 그림 ---
    birdInnerFirst = static_cast<GLint>(v.size());
    {
        const std::vector<glm::vec2> inner = {
            { 0.0f, 0.42f }, { 0.75f, 0.47f }, { 1.45f, 0.40f },      // 앞쪽 가장자리 (살짝 둥글게)
            { 1.45f, -0.48f }, { 1.05f, -0.58f }, { 0.55f, -0.62f }, { 0.0f, -0.55f } }; // 뒤쪽 가장자리 (깃털)
        std::vector<glm::vec4> top(inner.size(), BIRD_BACK_COLOR), bottom(inner.size(), BIRD_BELLY_COLOR);
        top[4] = top[5] = BIRD_BACK_COLOR * glm::vec4(0.8f, 0.8f, 0.8f, 1.0f); // 뒤쪽 깃털은 조금 진하게
        AddBirdPlate(v, inner, glm::vec2(0.7f, -0.05f), top, bottom, 0.14f, 0.05f);
    }
    birdInnerCount = static_cast<GLsizei>(v.size()) - birdInnerFirst;

    // --- 바깥쪽 날개 (팔꿈치 = 원점에서 +X로, 끝이 뒤로 젖혀지고 칼깃이 손가락처럼 갈라짐) ---
    birdOuterFirst = static_cast<GLint>(v.size());
    {
        const std::vector<glm::vec2> outer = {
            { 0.0f, 0.40f }, { 0.65f, 0.32f }, { 1.30f, 0.08f }, { 1.85f, -0.32f }, // 앞쪽 가장자리 → 날개 끝
            { 1.50f, -0.36f }, { 1.62f, -0.66f },  // 칼깃 1
            { 1.22f, -0.50f }, { 1.30f, -0.82f },  // 칼깃 2
            { 0.92f, -0.56f }, { 0.92f, -0.84f },  // 칼깃 3
            { 0.55f, -0.58f }, { 0.0f, -0.48f } };
        std::vector<glm::vec4> top, bottom;
        for (const glm::vec2& p : outer) {
            const float k = glm::smoothstep(0.7f, 1.6f, glm::length(p)); // 끝으로 갈수록 검게
            top.push_back(glm::mix(BIRD_BACK_COLOR, BIRD_TIP_COLOR, k));
            bottom.push_back(glm::mix(BIRD_BELLY_COLOR, BIRD_TIP_COLOR, k * 0.8f));
        }
        AddBirdPlate(v, outer, glm::vec2(0.55f, -0.05f), top, bottom, 0.10f, 0.03f);
    }
    birdOuterCount = static_cast<GLsizei>(v.size()) - birdOuterFirst;

    glGenVertexArrays(1, &birdVAO);
    glBindVertexArray(birdVAO);
    glGenBuffers(1, &birdVBO);
    glBindBuffer(GL_ARRAY_BUFFER, birdVBO);
    glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(BirdVertex), v.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(BirdVertex), reinterpret_cast<const void*>(offsetof(BirdVertex, position)));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(BirdVertex), reinterpret_cast<const void*>(offsetof(BirdVertex, color)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(BirdVertex), reinterpret_cast<const void*>(offsetof(BirdVertex, normal)));
    glEnableVertexAttribArray(2);
    birds.reserve(MAX_BIRDS);
    PlaceSurpriseFlocks();
}

// 깜짝 새 떼 위치: 새 떼 구간(앞뒤 여유 포함)을 뺀 하늘 구간에서 무작위 (판마다 다름)
static void PlaceSurpriseFlocks() {
    surpriseFlockZ.clear();
    std::mt19937 surpriseRandom(std::random_device{}());
    const float zoneLo = BIRD_START_Z - SURPRISE_ZONE_MARGIN, zoneHi = BIRD_END_Z + SURPRISE_ZONE_MARGIN;
    const float lastZ = DEST_AIRPORT_POS.z - SURPRISE_BEFORE_DEST;
    const float total = (zoneLo - SURPRISE_FIRST_Z) + (lastZ - zoneHi); // 고를 수 있는 길이
    for (int i = 0; i < SURPRISE_FLOCK_COUNT; ++i) {
        // 고를 수 있는 길이를 개수만큼 나눈 칸마다 하나씩 → 너무 붙어서 나오지 않게
        const float u = (i + std::uniform_real_distribution<float>(0.1f, 0.9f)(surpriseRandom)) / SURPRISE_FLOCK_COUNT * total;
        const float z = u < zoneLo - SURPRISE_FIRST_Z ? SURPRISE_FIRST_Z + u : zoneHi + (u - (zoneLo - SURPRISE_FIRST_Z));
        surpriseFlockZ.push_back(z);
    }
    std::sort(surpriseFlockZ.begin(), surpriseFlockZ.end());
}

// 새 떼 하나 만들기: 비행기 앞쪽 멀리에 V자 대형으로. 방향 = 지금 비행기가 있는 곳 (이후로는 안 바뀜)
static void SpawnFlock(const glm::vec3& plane, float aheadMin, float aheadMax, int extraBirds) {
    glm::vec3 center = plane + GetAirplaneForward() * Rand(aheadMin, aheadMax);
    center.x += Rand(-BIRD_SPAWN_SIDE, BIRD_SPAWN_SIDE);
    center.y += Rand(-BIRD_SPAWN_BELOW, BIRD_SPAWN_ABOVE);
    center.x = glm::clamp(center.x, -FLIGHT_HALF_WIDTH, FLIGHT_HALF_WIDTH);
    center.y = std::max(center.y, BIRD_MIN_Y);

    const glm::vec3 dir = glm::normalize(plane - center); // 처음 날아올 때 비행기가 있던 쪽
    const float speed = Rand(BIRD_MIN_SPEED, BIRD_MAX_SPEED);
    // 새의 방향 (+Z = 앞, +X = 옆, +Y = 위)
    const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
    glm::vec3 side = glm::cross(worldUp, dir);
    side = glm::dot(side, side) < 1e-6f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::normalize(side);
    const glm::vec3 up = glm::cross(dir, side);
    glm::mat4 orientation(1.0f);
    orientation[0] = glm::vec4(side, 0.0f);
    orientation[1] = glm::vec4(up, 0.0f);
    orientation[2] = glm::vec4(dir, 0.0f);

    const int count = static_cast<int>(Rand(static_cast<float>(BIRD_FLOCK_MIN), BIRD_FLOCK_MAX + 0.999f)) + extraBirds;
    for (int i = 0; i < count && static_cast<int>(birds.size()) < MAX_BIRDS; ++i) {
        // V자: 0번이 맨 앞, 1·2번이 그 뒤 양옆, 3·4번이 그 뒤 ...
        const int rank = (i + 1) / 2;
        const float lr = (i % 2 == 1) ? 1.0f : -1.0f;
        glm::vec3 offset = side * (lr * rank * BIRD_SPACING_SIDE) - dir * (rank * BIRD_SPACING_BACK);
        offset += side * Rand(-2.0f, 2.0f) + up * Rand(-2.5f, 2.5f) - dir * Rand(-2.0f, 2.0f); // 줄이 너무 반듯하지 않게
        Bird b;
        b.position = center + offset;
        b.velocity = dir * speed * Rand(0.98f, 1.02f);
        b.orientation = orientation;
        b.scale = BIRD_SCALE * Rand(0.85f, 1.15f);
        b.flapSpeed = Rand(BIRD_MIN_FLAP, BIRD_MAX_FLAP);
        b.flapPhase = Rand(0.0f, glm::two_pi<float>());
        b.age = 0.0f;
        birds.push_back(b);
    }
}

// 새가 비행기에 부딪혔는지: 이번 프레임의 비행기 기준 상대 이동을 8번 나눠서 봄 (서로 빨라서 뚫고 지나가지 않게)
static bool BirdHitsPlane(const Bird& b, const glm::mat4& toModel, const glm::vec3& planeMove, float dt) {
    const float radius = BIRD_HIT_RADIUS * b.scale / MODEL_SCALE;
    for (int s = 1; s <= 8; ++s) {
        const float back = 1.0f - s / 8.0f; // 이번 프레임 끝에서 얼마나 거슬러 올라간 순간인지
        const glm::vec3 world = b.position - b.velocity * (dt * back) + planeMove * back;
        glm::vec3 normal;
        if (HitsPlane(glm::vec3(toModel * glm::vec4(world, 1.0f)), radius, normal)) return true;
    }
    return false;
}

// 부딪힌 새가 있던 곳에 흩날리는 하얀 깃털 조각 (우박 조각과 같은 파티클)
static void AddFeathers(const Bird& b) {
    for (int i = 0; i < BIRD_FEATHER_COUNT && particles.size() < MAX_PARTICLES; ++i) {
        Particle p;
        p.type = ParticleType::Shard;
        p.position = b.position;
        p.velocity = planeVelocity * CARRY_RATIO + RandUnit() * Rand(6.0f, 16.0f);
        p.scale = glm::vec3(0.35f, 0.04f, 0.12f) * Rand(0.8f, 1.5f); // 납작하고 길쭉하게
        p.rotation = RandRotation();
        p.spinAxis = RandUnit();
        p.spinSpeed = Rand(4.0f, 10.0f);
        p.life = p.maxLife = Rand(0.6f, 1.1f);
        particles.push_back(p);
    }
}

static void UpdateBirds(float dt, const glm::vec3& prevPlane) {
    const glm::vec3 plane = GetAirplanePosition();
    const glm::vec3 forward = GetAirplaneForward();
    const glm::mat4 toModel = WorldToPlaneModel();
    for (Bird& b : birds) {
        b.position += b.velocity * dt; // 일직선
        b.flapPhase += b.flapSpeed * dt;
        b.age += dt;
        if (glm::length(b.position - plane) < 40.0f && BirdHitsPlane(b, toModel, plane - prevPlane, dt)) {
            AddFeathers(b);
            OnAirplaneHit(AirplaneHit::Bird); // 내구도 감소 (HUD/hud.cpp)
            b.age = BIRD_LIFE;                // 부딪힌 새는 바로 아래에서 지워짐
        }
    }
    birds.erase(std::remove_if(birds.begin(), birds.end(), [&](const Bird& b) {
        return b.age >= BIRD_LIFE || glm::dot(b.position - plane, forward) < -BIRD_REMOVE_BEHIND;
        }), birds.end());

    // 깜짝 새 떼: 정해 둔 z를 지나는 순간 가까이에서 한 떼
    while (!surpriseFlockZ.empty() && plane.z >= surpriseFlockZ.front()) {
        surpriseFlockZ.erase(surpriseFlockZ.begin());
        SpawnFlock(plane, SURPRISE_AHEAD_MIN, SURPRISE_AHEAD_MAX, SURPRISE_EXTRA_BIRDS);
    }

    const bool active = plane.z >= BIRD_START_Z - BIRD_ACTIVE_BEFORE && plane.z <= BIRD_END_Z - BIRD_ACTIVE_END_MARGIN;
    if (!active) return;
    nextFlockTime -= dt;
    if (nextFlockTime <= 0.0f) {
        nextFlockTime = Rand(BIRD_MIN_GAP, BIRD_MAX_GAP);
        SpawnFlock(plane, BIRD_SPAWN_AHEAD_MIN, BIRD_SPAWN_AHEAD_MAX, 0);
    }
}

static void DrawBirds(const glm::mat4& viewProj, GLuint transformLoc) {
    if (birds.empty()) return;
    glBindVertexArray(birdVAO);
    const float flapMax = glm::radians(BIRD_FLAP_ANGLE);
    for (const Bird& b : birds) {
        const float flap = std::sin(b.flapPhase);
        // 날개를 내릴 때 몸이 살짝 올라감
        const glm::vec3 bob = glm::vec3(b.orientation[1]) * (-0.12f * flap * b.scale);
        glm::mat4 model = glm::translate(glm::mat4(1.0f), b.position + bob) * b.orientation;
        model = glm::scale(model, glm::vec3(b.scale));
        const glm::mat4 bodyMVP = viewProj * model;
        glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(bodyMVP));
        glDrawArrays(GL_TRIANGLES, birdBodyFirst, birdBodyCount);

        // 어깨 각도: 위로 살짝 든 상태(+6도)를 가운데로 위아래 퍼덕임
        // 바깥쪽 마디는 조금 늦게(위상 0.6) 따라오며 더 크게 꺾임 → 날개가 채찍처럼 휘어짐
        const float shoulder = glm::radians(6.0f) + flapMax * flap;
        const float elbow = 0.55f * flapMax * std::sin(b.flapPhase - 0.6f);
        for (int side = -1; side <= 1; side += 2) {
            const float s = static_cast<float>(side);
            glm::mat4 wing = glm::translate(model, glm::vec3(0.28f * s, 0.12f, 0.15f));
            wing = glm::rotate(wing, shoulder * s, glm::vec3(0.0f, 0.0f, 1.0f));
            glm::mat4 outer = glm::translate(wing, glm::vec3(1.42f * s, 0.0f, 0.0f));
            outer = glm::rotate(outer, elbow * s, glm::vec3(0.0f, 0.0f, 1.0f));
            if (side < 0) { // 왼쪽 = X 뒤집기
                wing = glm::scale(wing, glm::vec3(-1.0f, 1.0f, 1.0f));
                outer = glm::scale(outer, glm::vec3(-1.0f, 1.0f, 1.0f));
            }
            glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj * wing));
            glDrawArrays(GL_TRIANGLES, birdInnerFirst, birdInnerCount);
            glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj * outer));
            glDrawArrays(GL_TRIANGLES, birdOuterFirst, birdOuterCount);
        }
    }
}

// ==================== 비 구간 안개 ====================
// 비가 오는 구간 [startZ, endZ]의 안개: 들어가기 전부터 점점 짙어지고, 지나가면 점점 걷힘
static float ZoneFog(float z, float startZ, float endZ) {
    const float in = glm::smoothstep(startZ - RAIN_FOG_BEFORE, startZ, z);
    const float out = 1.0f - glm::smoothstep(endZ, endZ + RAIN_FOG_AFTER, z);
    return in * out;
}

// 비가 오는 곳(비 구간, 우박 구간, 낙뢰 구간)에는 전부 안개
float GetRainFogAmount() {
    const float z = GetAirplanePosition().z;
    const float fog = std::max(ZoneFog(z, RAIN_START_Z, HAIL_END_Z), ZoneFog(z, LIGHTNING_START_Z, LIGHTNING_END_Z)); // 비+우박 구간, 낙뢰 구간
    return fog * GetItemFogScale(); // 눈뽕 아이템 사용 중이면 안개가 옅어짐 (HUD/hud.cpp)
}

glm::vec3 GetFogColor() {
    const SkyLighting sky = GetSkyLighting();
    const glm::vec3 dayFog(0.64f, 0.68f, 0.72f);   // 비 오는 낮의 회색 안개
    const glm::vec3 nightFog(0.05f, 0.06f, 0.09f); // 밤 안개
    return glm::mix(nightFog, dayFog, sky.dayAmount);
}

void UpdateWeather(float deltaTime) {
    const glm::vec3 plane = GetAirplanePosition();
    if (!hasLastPlanePos) { lastPlanePos = plane; hasLastPlanePos = true; }
    if (deltaTime > 0.0f) planeVelocity = (plane - lastPlanePos) / deltaTime;

    UpdateRain(deltaTime);
    UpdateHail(deltaTime, lastPlanePos, plane);
    UpdateLightning(deltaTime);
    UpdateBirds(deltaTime, lastPlanePos);
    lastPlanePos = plane;
}

void ResetWeather() {
    particles.clear();
    bolts.clear();
    birds.clear();
    spawnCarry = nextStrikeTime = nextFlockTime = lightningFlash = 0.0f;
    planeVelocity = glm::vec3(0.0f);
    hasLastPlanePos = false; // 비행기가 출발 공항으로 순간 이동하므로
    PlaceSurpriseFlocks();
}

// ==================== 그리기 ====================
static void DrawRain(const glm::mat4& viewProj, GLuint transformLoc) {
    // 빗줄기 = 가늘고 긴 사각형(삼각형 2개). 선(GL_LINES)은 항상 1픽셀이라 잘 안 보여서 굵기가 있는 띠로 그림
    // 비행기가 빠르게 지나가므로 "비행기에서 본 상대 속도" 방향으로 늘여서 그림
    if (!RainBoxNearRain(RainBoxCenter())) return;
    const glm::vec3 streak = (RAIN_VELOCITY - planeVelocity) * RAIN_STREAK_TIME;
    const glm::vec3 streakDir = glm::length(streak) > 1e-4f ? glm::normalize(streak) : glm::vec3(0.0f, -1.0f, 0.0f);
    // 카메라 위치 = 화면 가운데의 가장 가까운 점 (viewProj 역행렬로 되돌림)
    const glm::vec4 nearCenter = glm::inverse(viewProj) * glm::vec4(0.0f, 0.0f, -1.0f, 1.0f);
    const glm::vec3 camera = glm::vec3(nearCenter) / nearCenter.w;
    // 밝기는 하늘 주변광을 따라감 (밤에는 어두운 빗줄기)
    const glm::vec3 tint = glm::min(GetSkyLighting().ambientUp * 1.15f + glm::vec3(0.05f), glm::vec3(1.0f));
    const glm::vec4 head(tint * glm::vec3(0.80f, 0.85f, 0.95f), 0.65f);
    const glm::vec4 tail(glm::vec3(head), 0.0f);

    rainVertices.clear();
    for (const glm::vec3& d : rainDrops) {
        // 비 구간·우박 구간 또는 낙뢰 구간 안, 땅 위, 그 구간 구름 꼭대기 아래에만
        const bool inRain = d.z >= RAIN_START_Z && d.z < HAIL_END_Z; // 비 구간 + 우박 구간
        const bool inStorm = d.z >= LIGHTNING_START_Z && d.z < LIGHTNING_END_Z;
        if (!inRain && !inStorm) continue;
        if (d.y <= GROUND_Y || d.y > (inRain ? rainCeiling : stormRainCeiling)) continue;
        // 띠의 옆 방향 = 빗줄기 방향과 카메라 쪽 방향에 모두 수직 → 항상 카메라를 향한 넓은 면이 보임
        const glm::vec3 toCamera = camera - d;
        const float distance = glm::length(toCamera);
        glm::vec3 side = glm::cross(streakDir, toCamera);
        if (glm::dot(side, side) < 1e-8f) continue;
        const float halfWidth = 0.5f * std::max(RAIN_MIN_WIDTH, distance * RAIN_WIDTH_PER_DISTANCE);
        side = glm::normalize(side) * halfWidth;
        const glm::vec3 t = d - streak;
        const RainVertex a{ t - side, tail }, b{ t + side, tail }, c{ d + side, head }, e{ d - side, head };
        rainVertices.insert(rainVertices.end(), { a, b, c, a, c, e });
    }
    if (rainVertices.empty()) return;

    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj));
    glBindVertexArray(rainVAO);
    glBindBuffer(GL_ARRAY_BUFFER, rainVBO);
    glBufferSubData(GL_ARRAY_BUFFER, 0, rainVertices.size() * sizeof(RainVertex), rainVertices.data());

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(rainVertices.size()));
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

static void DrawParticle(const glm::mat4& viewProj, GLuint transformLoc, const Particle& p, float alpha, float shrink) {
    glm::mat4 model = glm::translate(glm::mat4(1.0f), p.position) * glm::mat4_cast(p.rotation);
    model = glm::scale(model, p.scale * shrink);
    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj * model));
    glVertexAttrib4f(1, HAIL_COLOR.r, HAIL_COLOR.g, HAIL_COLOR.b, alpha);
    if (p.type == ParticleType::Half) glDrawArrays(GL_TRIANGLES, halfFirst, halfCount);
    else glDrawArrays(GL_TRIANGLES, sphereFirst, sphereCount);
}

// 피뢰침 아이템 사용 중: 날개 양 끝에 은색 막대 + 구리색 공
static void DrawLightningRods(const glm::mat4& viewProj, GLuint transformLoc) {
    if (!IsLightningRodActive()) return;
    const glm::mat4 plane = PlaneModelToWorld();
    for (int side = -1; side <= 1; side += 2) {
        const glm::vec3 base(ROD_BASE_MODEL.x * side, ROD_BASE_MODEL.y, ROD_BASE_MODEL.z);
        glm::mat4 rod = glm::translate(plane, base);
        rod = glm::scale(rod, glm::vec3(ROD_RADIUS_MODEL, ROD_HEIGHT_MODEL, ROD_RADIUS_MODEL));
        glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj * rod));
        glVertexAttrib4f(1, ROD_COLOR.r, ROD_COLOR.g, ROD_COLOR.b, ROD_COLOR.a);
        glDrawArrays(GL_TRIANGLES, cylinderFirst, cylinderCount);

        glm::mat4 tip = glm::translate(plane, base + glm::vec3(0.0f, ROD_HEIGHT_MODEL, 0.0f));
        tip = glm::scale(tip, glm::vec3(ROD_TIP_RADIUS_MODEL));
        glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj * tip));
        glVertexAttrib4f(1, ROD_TIP_COLOR.r, ROD_TIP_COLOR.g, ROD_TIP_COLOR.b, ROD_TIP_COLOR.a);
        glDrawArrays(GL_TRIANGLES, sphereFirst, sphereCount);
    }
}

void DrawWeather(const glm::mat4& viewProj, GLuint transformLoc) {
    glBindVertexArray(hailVAO);
    DrawLightningRods(viewProj, transformLoc);
    // 1) 떨어지는 우박 (불투명)
    for (const Particle& p : particles)
        if (p.type == ParticleType::Stone) DrawParticle(viewProj, transformLoc, p, 1.0f, 1.0f);

    // 2) 깨진 조각: 수명 후반에 점점 투명해지고 작아지며 사라짐
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    for (const Particle& p : particles) {
        if (p.type == ParticleType::Stone) continue;
        const float k = glm::clamp(p.life / p.maxLife, 0.0f, 1.0f); // 1 → 0
        const float alpha = glm::smoothstep(0.0f, 0.6f, k);
        DrawParticle(viewProj, transformLoc, p, alpha, 0.6f + 0.4f * k);
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glVertexAttrib4f(1, 1.0f, 1.0f, 1.0f, 1.0f);

    // 3) 새 떼 (불투명, 정점마다 색)
    DrawBirds(viewProj, transformLoc);

    // 4) 비 (반투명 선)
    DrawRain(viewProj, transformLoc);
}

// 번개 그리기: 선분마다 카메라를 향한 띠 (가운데 밝은 심 + 양옆으로 퍼지는 푸른 빛)
// 빛이 더해지는(가산) 블렌딩이라 겹칠수록 밝음. 구름 다음에 그려서 구름에 가려진 부분은 안 보임
void DrawLightning(const glm::mat4& viewProj, GLuint transformLoc) {
    if (bolts.empty()) return;
    const glm::vec4 nearCenter = glm::inverse(viewProj) * glm::vec4(0.0f, 0.0f, -1.0f, 1.0f);
    const glm::vec3 camera = glm::vec3(nearCenter) / nearCenter.w;

    lightningVertices.clear();
    for (const Bolt& bolt : bolts) {
        const float intensity = BoltIntensity(bolt.age);
        if (intensity <= 0.0f) continue;
        // 피뢰침 번개: 비행기가 움직인 만큼 끝을 지금 피뢰침 위치로 옮김 (구름 쪽은 그대로, 아래로 갈수록 많이)
        const glm::vec3 shift = bolt.rodSide != 0 ? StrikePointWorld(bolt.rodSide) - bolt.end : glm::vec3(0.0f);
        const float span = std::max(bolt.origin.y - bolt.end.y, 1.0f);
        auto follow = [&](const glm::vec3& p) {
            return p + shift * glm::clamp((bolt.origin.y - p.y) / span, 0.0f, 1.0f);
        };
        for (const BoltSegment& original : bolt.segments) {
            BoltSegment seg = original;
            if (bolt.rodSide != 0) { seg.a = follow(seg.a); seg.b = follow(seg.b); }
            const float alpha = intensity * seg.brightness;
            const glm::vec4 core(LIGHTNING_CORE_COLOR, alpha);
            const glm::vec4 glowIn(LIGHTNING_GLOW_COLOR, alpha * 0.7f);
            const glm::vec4 glowOut(LIGHTNING_GLOW_COLOR, 0.0f);
            const glm::vec3 mid = (seg.a + seg.b) * 0.5f;
            const glm::vec3 toCamera = camera - mid;
            glm::vec3 side = glm::cross(seg.b - seg.a, toCamera);
            if (glm::dot(side, side) < 1e-8f) continue;
            side = glm::normalize(side);
            // 멀리 있어도 화면에서 너무 가늘어지지 않게 거리에 비례해 굵게
            const float coreHalf = std::max(seg.width, glm::length(toCamera) * 0.0011f * seg.width / 0.55f);
            // 둘레 빛은 선분 길이에 맞춰 제한 (가까이서 보면 짧은 선분마다 빛이 부채꼴로 튀어나와 보이지 않게)
            const float glowHalf = std::min(coreHalf * 8.0f, std::max(coreHalf * 2.0f, glm::length(seg.b - seg.a) * 0.45f));
            const glm::vec3 c = side * coreHalf, g = side * glowHalf;
            const RainVertex aOutL{ seg.a - g, glowOut }, aInL{ seg.a - c, core }, aInR{ seg.a + c, core }, aOutR{ seg.a + g, glowOut };
            const RainVertex bOutL{ seg.b - g, glowOut }, bInL{ seg.b - c, core }, bInR{ seg.b + c, core }, bOutR{ seg.b + g, glowOut };
            // 왼쪽 빛, 심, 오른쪽 빛 = 사각형 3개 (빛은 심 쪽에서 glowIn으로 시작해야 부드러움)
            const RainVertex aGlowL{ seg.a - c, glowIn }, bGlowL{ seg.b - c, glowIn };
            const RainVertex aGlowR{ seg.a + c, glowIn }, bGlowR{ seg.b + c, glowIn };
            lightningVertices.insert(lightningVertices.end(), {
                aOutL, bOutL, bGlowL, aOutL, bGlowL, aGlowL,
                aInL, bInL, bInR, aInL, bInR, aInR,
                aGlowR, bGlowR, bOutR, aGlowR, bOutR, aOutR });
        }
    }
    if (lightningVertices.empty()) return;
    const size_t maxVertices = static_cast<size_t>(MAX_BOLTS) * MAX_BOLT_SEGMENTS * 18;
    if (lightningVertices.size() > maxVertices) lightningVertices.resize(maxVertices);

    GLint program = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    const GLint fogAdditiveLoc = glGetUniformLocation(program, "fogAdditive");
    glUniform1i(fogAdditiveLoc, GL_TRUE); // 안개 속에서는 빛이 옅어지기만
    // 번개는 아주 밝아서 안개를 뚫고 보이게: 번개를 그릴 때만 안개를 옅게
    const GLint fogAmountLoc = glGetUniformLocation(program, "fogAmount");
    glUniform1f(fogAmountLoc, GetRainFogAmount() * 0.35f);

    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj));
    glBindVertexArray(lightningVAO);
    glBindBuffer(GL_ARRAY_BUFFER, lightningVBO);
    glBufferSubData(GL_ARRAY_BUFFER, 0, lightningVertices.size() * sizeof(RainVertex), lightningVertices.data());

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE); // 가산: 빛이 더해짐
    glDepthMask(GL_FALSE);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(lightningVertices.size()));
    glDepthMask(GL_TRUE);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
    glUniform1i(fogAdditiveLoc, GL_FALSE);
    glUniform1f(fogAmountLoc, GetRainFogAmount());
}
