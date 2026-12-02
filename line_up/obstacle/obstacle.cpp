#include "obstacle.h"
#include "airplane.h"
#include "map.h"
#include "hud.h"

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
static const int   RAIN_DROP_COUNT = 9000;                         // 비행기 주변 상자 안 빗방울 수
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
static const float HAIL_START_SPEED = 30.0f;                        // 처음 낙하 속도
static const float HAIL_GRAVITY = 30.0f;                            // 낙하 가속도
static const float HAIL_MAX_SPEED = 80.0f;                          // 최대 낙하 속도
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

void InitWeather() {
    // 비 구간(+앞뒤 여유) 구름 중 가장 높은 구름 꼭대기까지만 비가 보이게 (구름 높이가 제각각이라 map.cpp에서 계산)
    rainCeiling = GetHighestCloudTop(RAIN_START_Z - 200.0f, RAIN_END_Z + 200.0f);
    stormRainCeiling = GetHighestCloudTop(LIGHTNING_START_Z - 200.0f, LIGHTNING_END_Z + 200.0f); // 낙뢰 구간에도 비 (안개는 없음)
    InitHailMesh();
    InitRain();
    InitLightning();
    particles.reserve(MAX_PARTICLES);
}

// ==================== 비 ====================
static glm::vec3 RainBoxCenter() {
    return GetAirplanePosition() + GetAirplaneForward() * RAIN_BOX_AHEAD;
}

static bool firstRainFrame = true;

static void UpdateRain(float dt) {
    const glm::vec3 center = RainBoxCenter();
    if (firstRainFrame) {
        for (glm::vec3& d : rainDrops) d += center;
        firstRainFrame = false;
    }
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

// 월드 → 비행기 모델 좌표 (airplane.cpp DrawAirplane과 같은 변환의 역)
static glm::mat4 WorldToPlaneModel() {
    const glm::vec3 forward = GetAirplaneForward();
    const glm::vec3 up = GetAirplaneUp();
    const glm::vec3 right = glm::normalize(glm::cross(up, forward));
    glm::mat4 model = glm::translate(glm::mat4(1.0f), GetAirplanePosition());
    model = model * glm::mat4(glm::vec4(right, 0.0f), glm::vec4(up, 0.0f), glm::vec4(forward, 0.0f), glm::vec4(0, 0, 0, 1));
    model = glm::rotate(model, glm::radians(-GetAirplanePitch()), glm::vec3(1.0f, 0.0f, 0.0f)); // 기수 들림 = -X 회전
    model = glm::translate(model, glm::vec3(0.0f, -0.5f, 0.0f)); // DrawAirplane의 -BOX_SIZE.y * 0.5
    model = glm::scale(model, glm::vec3(MODEL_SCALE));
    return glm::inverse(model);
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

            // 비행기와 충돌 검사: 이번 프레임 이동을 3번 나눠서 봄 (빨라도 얇은 날개를 뚫고 지나가지 않게)
            const float radius = (p.scale.x + p.scale.y + p.scale.z) / 3.0f / MODEL_SCALE;
            for (int s = 1; s <= 3 && keep; ++s) {
                const float t = s / 3.0f;
                // 비행기도 이번 프레임에 움직였으므로, 비행기 기준 상대 위치로 비교
                const glm::vec3 world = glm::mix(before, p.position, t) + planeMove * (1.0f - t);
                const glm::vec3 local = glm::vec3(toModel * glm::vec4(world, 1.0f));
                glm::vec3 normal;
                if (HitsPlane(local, radius, normal)) {
                    const glm::vec3 worldNormal = glm::normalize(glm::vec3(glm::transpose(toModel) * glm::vec4(normal, 0.0f)));
                    Particle hit = p;
                    hit.position = world - planeMove * (1.0f - t);
                    Shatter(hit, worldNormal, born);
                    OnHailHitAirplane(); // 보호막 아이템 사용 중이면 막은 우박 수를 셈 (HUD/hud.cpp)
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
    bolts.push_back(std::move(bolt));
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
            if (!visible.empty()) Strike(*visible[static_cast<size_t>(Rand(0.0f, 0.999f) * visible.size())]);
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

// ==================== 비 구간 안개 ====================
float GetRainFogAmount() {
    const float z = GetAirplanePosition().z;
    const float in = glm::smoothstep(RAIN_START_Z - RAIN_FOG_BEFORE, RAIN_START_Z, z);  // 들어가기 전부터 점점 짙게
    const float out = 1.0f - glm::smoothstep(RAIN_END_Z, RAIN_END_Z + RAIN_FOG_AFTER, z); // 지나가면 점점 걷힘
    return in * out * GetItemFogScale(); // 눈뽕 아이템 사용 중이면 안개가 옅어짐 (HUD/hud.cpp)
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
    lastPlanePos = plane;
}

// ==================== 그리기 ====================
static void DrawRain(const glm::mat4& viewProj, GLuint transformLoc) {
    // 빗줄기 = 가늘고 긴 사각형(삼각형 2개). 선(GL_LINES)은 항상 1픽셀이라 잘 안 보여서 굵기가 있는 띠로 그림
    // 비행기가 빠르게 지나가므로 "비행기에서 본 상대 속도" 방향으로 늘여서 그림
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
        // 비 구간 또는 낙뢰 구간 안, 땅 위, 그 구간 구름 꼭대기 아래에만
        const bool inRain = d.z >= RAIN_START_Z && d.z < RAIN_END_Z;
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

void DrawWeather(const glm::mat4& viewProj, GLuint transformLoc) {
    glBindVertexArray(hailVAO);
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

    // 3) 비 (반투명 선)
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
        for (const BoltSegment& seg : bolt.segments) {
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
            const glm::vec3 c = side * coreHalf, g = side * coreHalf * 8.0f;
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
}
