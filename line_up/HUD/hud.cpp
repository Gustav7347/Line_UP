#include "hud.h"
#include "hud_font.h"
#include "airplane.h"
#include "camera.h"
#include "obstacle.h"
#include "stb_image.h"
#include "airport.h"
#include "sound.h"
#include <GL/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <random>
#include <string>
#include <vector>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

static_assert(U"한"[0] == 0xD55C, "HUD/hud.cpp를 UTF-8 (BOM 있음) 인코딩으로 저장해 주세요 (파일 > 다른 이름으로 저장 > 인코딩하여 저장)");


struct HudVertex {
    glm::vec3 position;
    glm::vec4 color;
    glm::vec3 normal;
};

static void SetupVertexLayout() {
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(HudVertex), (void*)offsetof(HudVertex, position));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(HudVertex), (void*)offsetof(HudVertex, color));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(HudVertex), (void*)offsetof(HudVertex, normal));
    glEnableVertexAttribArray(2);
}


static std::u32string ItemName(ItemType type) {
    switch (type) {
    case ItemType::EyeBoost:      return U"눈뽕";
    case ItemType::Shield:        return U"보호막";
    case ItemType::LightningRod:  return U"피뢰침";
    case ItemType::RocketBooster: return U"로켓 부스터";
    default:                      return U"-";
    }
}


static ItemType inventory[INVENTORY_SLOTS] = {};
static float eyeBoostTime = 0.0f;      // 남은 시간 (초). 0이면 꺼짐
static float shieldTime = 0.0f;
static float lightningRodTime = 0.0f;
static float rocketBoostTime = 0.0f;
static float eyeBoostBlend = 0.0f;     // 0 → 1: 안개가 갑자기 바뀌지 않게 서서히 켜지고 꺼짐
static float rocketBoostBlend = 0.0f;  // 0 → 1: 속도도 서서히
static float shieldBlend = 0.0f;       // 0 → 1: 보호막 유리 구가 서서히 나타나고 사라짐
static int shieldBlockedCount = 0;     // 이번 보호막이 막은 우박 수

static std::u32string messageText;     // 화면 위쪽 가운데 알림 (획득, 사용, 가득 참)
static float messageTime = 0.0f;
static const float MESSAGE_DURATION = 2.5f;

static std::mt19937 itemRandom(std::random_device{}());

// 황금 구름에서 아이템을 얻으면 왼쪽 위(인벤토리 아래)에 아이템 이미지 + 획득 문구 카드가 잠깐 뜸
static ItemType pickupItem = ItemType::None;
static int pickupSlot = 0;
static float pickupTime = 0.0f;           // 남은 시간 (초)
static const float PICKUP_DURATION = 3.0f; // 카드가 보이는 시간

// 아이템을 쓰면 그 칸의 이미지가 화면 가운데 위로 날아가 커졌다가 번쩍이며 사라짐
static ItemType usedItem = ItemType::None;
static int usedSlot = 0;
static float useTime = 0.0f;                 // 쓴 뒤 지난 시간 (초)
static const float USE_DURATION = 1.3f;

static void ShowMessage(const std::u32string& text) {
    messageText = text;
    messageTime = MESSAGE_DURATION;
}

bool IsEyeBoostActive() { return eyeBoostTime > 0.0f; }
bool IsShieldActive() { return shieldTime > 0.0f; }
bool IsLightningRodActive() { return lightningRodTime > 0.0f; }
bool IsRocketBoostActive() { return rocketBoostTime > 0.0f; }
float GetItemFogScale() { return glm::mix(1.0f, EYE_BOOST_FOG_SCALE, eyeBoostBlend); }
float GetRocketSpeedMultiplier() { return glm::mix(1.0f, ROCKET_BOOST_MULTIPLIER, rocketBoostBlend); }


SkyLighting ApplyEyeBoostLighting(SkyLighting sky) {
    const float night = eyeBoostBlend * (1.0f - sky.dayAmount);
    if (night <= 0.0f) return sky;
    sky.ambientUp = glm::mix(sky.ambientUp, glm::vec3(0.90f, 0.93f, 0.97f), night);
    sky.ambientDown = glm::mix(sky.ambientDown, glm::vec3(0.65f, 0.67f, 0.72f), night);
    sky.lightColor = glm::mix(sky.lightColor, glm::max(sky.lightColor, glm::vec3(0.55f, 0.58f, 0.62f)), night);
    return sky;
}

static float hitCooldown[3] = {}; // AirplaneHit 종류별로 다시 맞을 수 있을 때까지 남은 시간

void OnAirplaneHit(AirplaneHit hit) {
    if (IsAirplaneCrashing() || IsBoardingActive()) return; // 도착해서 승객이 내리는 동안에도 안 맞음
    if (hit == AirplaneHit::Lightning) {
        if (IsLightningRodActive()) return;                       // 피뢰침이 낙뢰를 막음
    }
    else if (IsShieldActive()) { ++shieldBlockedCount; return; } // 보호막이 우박과 새를 막음

    float& cooldown = hitCooldown[static_cast<int>(hit)];
    if (cooldown > 0.0f) return;
    cooldown = HIT_COOLDOWN;
    switch (hit) {
    case AirplaneHit::Hail:      DamageAirplane(HAIL_DAMAGE);      ShowMessage(U"우박에 맞음!"); break;
    case AirplaneHit::Bird:      DamageAirplane(BIRD_DAMAGE);      ShowMessage(U"새와 충돌!"); break;
    case AirplaneHit::Lightning: DamageAirplane(LIGHTNING_DAMAGE); ShowMessage(U"낙뢰에 맞음!"); break;
    }
}

void UseItemSlot(int slot) {
    if (slot < 0 || slot >= INVENTORY_SLOTS || IsAirplaneCrashing()) return;
    const ItemType type = inventory[slot];
    if (type == ItemType::None) {
        ShowMessage(std::u32string(1, U'1' + slot) + U"번 칸이 비어 있음");
        return;
    }
    inventory[slot] = ItemType::None;
    // 이미 켜져 있는 효과를 또 쓰면 시간이 처음부터 다시 시작
    switch (type) {
    case ItemType::EyeBoost:      eyeBoostTime = EYE_BOOST_DURATION; break;
    case ItemType::Shield:        shieldTime = SHIELD_DURATION; shieldBlockedCount = 0; break;
    case ItemType::LightningRod:  lightningRodTime = LIGHTNING_ROD_DURATION; break;
    case ItemType::RocketBooster: rocketBoostTime = ROCKET_BOOST_DURATION; break;
    default: break;
    }
    ShowMessage(ItemName(type) + U" 사용!");
    PlayItemUseSound(type);
    usedItem = type;
    usedSlot = slot;
    useTime = 0.0f;
}


// 하얀 구름보다 작은 노란 뭉게구름. 조명 대신 위쪽이 밝게 색을 미리 칠해 둬서 밤에도 빛나 보임
struct GoldenPuff { glm::vec3 offset; glm::vec3 size; };
static const GoldenPuff GOLDEN_PUFFS[4] = {
    { { 0.0f, 0.0f, 0.0f },   { 22.0f, 11.0f, 17.0f } },
    { { -17.0f, -3.0f, 3.0f }, { 15.0f, 8.0f, 12.0f } },
    { { 16.0f, -2.0f, 4.0f },  { 14.0f, 8.0f, 12.0f } },
    { { 4.0f, 5.0f, -6.0f },   { 13.0f, 9.0f, 11.0f } },
};
static const glm::vec3 GOLD_COLOR(1.0f, 0.80f, 0.12f);
static const float GOLD_ALPHA = 0.85f;
static const float PICKUP_MARGIN = 5.0f;
static const float GOLDEN_CLOUD_RADIUS = 45.0f; // GOLDEN_PUFFS 4개를 모두 감싸는 구 (시야 검사용) // 구름 가장자리에서 이만큼 밖까지 닿아도 통과로 침 (비행기 크기)

struct GoldenCloud {
    glm::vec3 center;
    bool collected;
    ItemType fixedItem; // None이면 통과할 때 무작위, 아니면 항상 이 아이템
};
static std::vector<GoldenCloud> goldenClouds;
static GLuint goldVAO = 0, goldVBO = 0;
static GLsizei goldVertexCount = 0;

static void AddGoldPuff(std::vector<HudVertex>& vertices, const glm::vec3& center, const glm::vec3& size) {
    constexpr int rings = 8, sectors = 12;
    auto vertex = [&](int ring, int sector) {
        const float latitude = glm::pi<float>() * ring / rings;
        const float longitude = glm::two_pi<float>() * sector / sectors;
        const glm::vec3 d(std::sin(latitude) * std::cos(longitude), std::cos(latitude), std::sin(latitude) * std::sin(longitude));
        const float shade = 0.72f + 0.28f * (d.y * 0.5f + 0.5f); // 위는 밝은 금색, 아래는 진한 금색
        return HudVertex{ center + d * size, glm::vec4(GOLD_COLOR * shade, GOLD_ALPHA), glm::vec3(0.0f) };
        };
    for (int ring = 0; ring < rings; ++ring)
        for (int sector = 0; sector < sectors; ++sector) {
            const HudVertex a = vertex(ring, sector), b = vertex(ring + 1, sector);
            const HudVertex c = vertex(ring + 1, sector + 1), d = vertex(ring, sector + 1);
            vertices.insert(vertices.end(), { a, b, c, a, c, d });
        }
}

static void PlaceGoldenClouds() {
    goldenClouds.clear();
    // 매 판 다른 배치. 가로·높이는 비행 범위 안 무작위
    std::mt19937 random(std::random_device{}());
    std::uniform_real_distribution<float> jitterZ(-150.0f, 150.0f), randomX(-320.0f, 320.0f), randomY(105.0f, 215.0f);


    const float fogStartZ = RAIN_START_Z - RAIN_FOG_BEFORE;
    ItemType guaranteed[2] = { ItemType::EyeBoost, ItemType::Shield };
    if (random() % 2) std::swap(guaranteed[0], guaranteed[1]);
    std::uniform_real_distribution<float> firstZ(350.0f, 650.0f), secondZ(800.0f, fogStartZ - 150.0f);
    goldenClouds.push_back({ glm::vec3(randomX(random), randomY(random), firstZ(random)), false, guaranteed[0] });
    goldenClouds.push_back({ glm::vec3(randomX(random), randomY(random), secondZ(random)), false, guaranteed[1] });

    // 2) 나머지는 안개 구간부터 도착 공항 500 앞까지 고르게 나누고 앞뒤로 흔듦. 아이템은 통과할 때 무작위
    const int rest = GOLDEN_CLOUD_COUNT - 2;
    const float restStart = fogStartZ + 150.0f, restEnd = DEST_AIRPORT_POS.z - 500.0f;
    for (int i = 0; i < rest; ++i) {
        const float z = restStart + (restEnd - restStart) * i / std::max(1, rest - 1) + jitterZ(random);
        goldenClouds.push_back({ glm::vec3(randomX(random), randomY(random), z), false, ItemType::None });
    }
}

static void InitGoldenClouds() {
    PlaceGoldenClouds();

    std::vector<HudVertex> vertices;
    for (const GoldenPuff& puff : GOLDEN_PUFFS) AddGoldPuff(vertices, puff.offset, puff.size);
    goldVertexCount = (GLsizei)vertices.size();
    glGenVertexArrays(1, &goldVAO);
    glBindVertexArray(goldVAO);
    glGenBuffers(1, &goldVBO);
    glBindBuffer(GL_ARRAY_BUFFER, goldVBO);
    glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(HudVertex), vertices.data(), GL_STATIC_DRAW);
    SetupVertexLayout();
}


static bool PlaneInsideGoldenCloud(const GoldenCloud& cloud, const glm::vec3& plane) {
    for (const GoldenPuff& puff : GOLDEN_PUFFS) {
        const glm::vec3 local = (plane - (cloud.center + puff.offset)) / (puff.size + glm::vec3(PICKUP_MARGIN));
        if (glm::dot(local, local) <= 1.0f) return true;
    }
    return false;
}

static void PickUpItem(GoldenCloud& cloud) {
    int empty = -1;
    for (int i = 0; i < INVENTORY_SLOTS && empty < 0; ++i)
        if (inventory[i] == ItemType::None) empty = i;
    if (empty < 0) {
        if (messageTime <= 0.0f) ShowMessage(U"인벤토리가 가득 참 (1~5키로 사용)");
        return;
    }
    std::uniform_int_distribution<int> pick(1, 4); // ItemType 1 ~ 4 중 하나
    const ItemType type = cloud.fixedItem != ItemType::None ? cloud.fixedItem : static_cast<ItemType>(pick(itemRandom));
    inventory[empty] = type;
    cloud.collected = true;
    pickupItem = type;
    pickupSlot = empty;
    pickupTime = PICKUP_DURATION;
    PlayItemPickupSound();
}

void DrawGoldenClouds(const glm::mat4& viewProj, GLuint transformLoc) {
    if (goldVAO == 0) return;
    glBindVertexArray(goldVAO);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (const GoldenCloud& cloud : goldenClouds) {
        if (cloud.collected) continue;
        if (!SphereInView(viewProj, cloud.center, GOLDEN_CLOUD_RADIUS)) continue; // 화면 밖 황금 구름은 건너뜀
        const glm::mat4 mvp = viewProj * glm::translate(glm::mat4(1.0f), cloud.center);
        glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(mvp));
        // map.cpp 구름과 같은 방법: 깊이만 먼저 기록 → 가장 앞면만 한 번 섞어서 그림 (덩어리 겹친 곳이 진해지지 않게)
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glDrawArrays(GL_TRIANGLES, 0, goldVertexCount);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        glDrawArrays(GL_TRIANGLES, 0, goldVertexCount);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
    }
    glDisable(GL_BLEND);
}


static const int BUBBLE_RINGS = 24, BUBBLE_SECTORS = 36;
static const glm::vec3 GLASS_COLOR(0.62f, 0.86f, 1.0f); // 살짝 푸른 유리
static GLuint bubbleVAO = 0, bubbleVBO = 0;
static GLsizei bubbleVertexCount = 0;

static void InitShieldBubble() {
    const glm::vec3 sparkDir = glm::normalize(glm::vec3(-0.45f, 0.55f, 0.7f)); // 반짝임 위치 (카메라 쪽에서 왼쪽 위)
    auto vertex = [&](int ring, int sector) {
        const float latitude = glm::pi<float>() * ring / BUBBLE_RINGS;
        const float longitude = glm::two_pi<float>() * sector / BUBBLE_SECTORS;
        const glm::vec3 n(std::sin(latitude) * std::cos(longitude), std::cos(latitude), std::sin(latitude) * std::sin(longitude));
        const float facing = std::abs(n.z);                                   // 1 = 정면(카메라 쪽), 0 = 가장자리
        const float rim = std::pow(1.0f - facing, 3.0f);                      // 가장자리일수록 1
        const float spark = std::pow(std::max(glm::dot(n, sparkDir), 0.0f), 80.0f);
        const glm::vec3 color = glm::mix(GLASS_COLOR, glm::vec3(1.0f), std::min(1.0f, rim * 0.5f + spark));
        const float alpha = std::min(0.07f + 0.55f * rim + 0.7f * spark, 0.95f);
        return HudVertex{ n, glm::vec4(color, alpha), glm::vec3(0.0f) };     // 반지름 1 (그릴 때 늘림)
        };
    std::vector<HudVertex> vertices;
    for (int ring = 0; ring < BUBBLE_RINGS; ++ring)
        for (int sector = 0; sector < BUBBLE_SECTORS; ++sector) {
            const HudVertex a = vertex(ring, sector), b = vertex(ring + 1, sector);
            const HudVertex c = vertex(ring + 1, sector + 1), d = vertex(ring, sector + 1);
            vertices.insert(vertices.end(), { a, c, b, a, d, c }); // 바깥에서 볼 때 반시계 = 앞면
        }
    bubbleVertexCount = (GLsizei)vertices.size();
    glGenVertexArrays(1, &bubbleVAO);
    glBindVertexArray(bubbleVAO);
    glGenBuffers(1, &bubbleVBO);
    glBindBuffer(GL_ARRAY_BUFFER, bubbleVBO);
    glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(HudVertex), vertices.data(), GL_STATIC_DRAW);
    SetupVertexLayout();
}

void DrawShieldBubble(const glm::mat4& viewProj, GLuint transformLoc) {
    if (shieldBlend <= 0.01f) return;
    if (bubbleVAO == 0) InitShieldBubble();

    // 카메라 위치 = 화면 가운데 가장 가까운 점 (render.cpp DrawWorld와 같은 방법)
    const glm::dmat4 inv = glm::inverse(glm::dmat4(viewProj));
    const glm::dvec4 nearCenter = inv * glm::dvec4(0.0, 0.0, -1.0, 1.0);
    const glm::vec3 cameraPos = glm::vec3(glm::dvec3(nearCenter) / nearCenter.w);
    const glm::vec3 center = GetAirplanePosition();

    // 구의 +Z(정면)를 카메라 쪽으로 돌림. 카메라가 구 안(1인칭)이면 비행기 앞쪽으로
    glm::vec3 toCamera = cameraPos - center;
    toCamera = glm::length(toCamera) > 1e-3f ? glm::normalize(toCamera) : GetAirplaneForward();
    const glm::vec3 helperUp = std::abs(toCamera.y) > 0.99f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
    const glm::mat4 rotation = glm::inverse(glm::lookAt(glm::vec3(0.0f), -toCamera, helperUp)); // -Z → -toCamera, 즉 +Z → 카메라
    // 켜질 때 비행기에서부터 부풀어 오르고, 꺼질 때 작아지며 사라짐
    const float radius = SHIELD_BUBBLE_RADIUS * glm::smoothstep(0.0f, 1.0f, shieldBlend);
    const glm::mat4 mvp = viewProj * glm::translate(glm::mat4(1.0f), center) * rotation * glm::scale(glm::mat4(1.0f), glm::vec3(radius));

    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(mvp));
    glBindVertexArray(bubbleVAO);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE); // 반투명이라 깊이는 안 씀 (구 안의 비행기가 그대로 보이게)
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);  // 1) 안쪽 면 (구의 뒤쪽 벽, 1인칭이면 조종석 주위 벽)
    glDrawArrays(GL_TRIANGLES, 0, bubbleVertexCount);
    glCullFace(GL_BACK);   // 2) 바깥 면 (구의 앞쪽 벽)
    glDrawArrays(GL_TRIANGLES, 0, bubbleVertexCount);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

static const int   PASSENGER_COUNT = 10;
static const float PASSENGER_SPACING = 0.95f;   // 줄 선 간격 (칸)
static const float PASSENGER_FIRST_X = 4.2f;    // 맨 앞 승객이 처음 서 있는 x (계단 아래 = DOOR_STAIR_BOTTOM_X 조금 바깥)
static const float PASSENGER_WALK_SPEED = 1.15f; // 걷는 속도 (칸/초, 약 2.9 m/s)
static const float BOARDING_DONE_MESSAGE_TIME = 3.0f; // 모두 탄 뒤 안내 문구를 보여 주는 시간 (초)
static const float DOOR_LOCAL_Z = 4.5f;         // 앞문 (기수 쪽)
static const float DOOR_SIDE_X = 0.88f;         // 동체 오른쪽 면
static const float DOOR_SILL_Y = 0.85f;         // 문턱 높이 (= 계단 꼭대기)
static const float DOOR_HEIGHT = 0.95f;
static const float DOOR_WIDTH = 0.45f;
static const float STAIR_TOP_X = 1.05f;         // 계단 꼭대기 발판 끝
static const float STAIR_BOTTOM_X = 3.05f;      // 계단이 땅에 닿는 곳
static const int   STAIR_STEPS = 6;

enum class BoardingPhase { Walking, Message, Score, Done }; // 타기: Walking → Message → Done, 내리기: Walking → Score
static BoardingPhase boardingPhase = BoardingPhase::Walking;
static float boardingTime = 0.0f;   // 걷기 시작한 뒤 지난 시간
static float boardingMessageTime = 0.0f; // 안내 문구 남은 시간
static glm::mat4 boardingViewProj(1.0f); // 말풍선 위치 계산용 (DrawPassengers에서 저장)
static glm::mat4 boardingFrame(1.0f);    // 연출 시작 때 비행기 바닥 위치 + 방향 (계단, 승객, 카메라가 이 좌표 기준)
static bool deplaning = false;           // false = 출발 공항에서 타는 중, true = 도착 공항에서 내리는 중
static float arrivedTime = 0.0f;         // 도착 공항에 멈춰 서 있은 시간
static const float ARRIVAL_STOP_TIME = 1.0f; // 이만큼(초) 멈춰 있으면 승객이 내리기 시작

struct Passenger {
    glm::vec4 shirt, pants, skin, hair;
    float height;  // 키 배율
    float phase;   // 걸음 위상 시작값
    PassengerMood mood; // 도착해서 내릴 때의 기분 (DecidePassengerMoods)
};
static std::vector<Passenger> passengers;
static GLuint passengerVAO = 0, passengerVBO = 0;

bool IsBoardingActive() { return boardingPhase != BoardingPhase::Done; }

// 승객 i의 x (비행기 중심 기준). DOOR_SIDE_X보다 작으면 비행기 안
static float PassengerX(int i) {
    if (deplaning) return DOOR_SIDE_X - i * PASSENGER_SPACING + PASSENGER_WALK_SPEED * boardingTime;
    return PASSENGER_FIRST_X + i * PASSENGER_SPACING - PASSENGER_WALK_SPEED * boardingTime;
}
static bool PassengerInside(int i) { return PassengerX(i) <= DOOR_SIDE_X + 0.05f; }

// 발 높이: 지금 밟는 계단 윗면. 다음 칸이 발끝에 닿기 전에 발을 다 올려서 계단에 다리가 파묻히지 않음
static const float STAIR_RUN = (STAIR_BOTTOM_X - STAIR_TOP_X) / STAIR_STEPS; // 계단 한 칸 폭
static float PassengerFootY(float x) {
    const float w = (STAIR_BOTTOM_X - x) / STAIR_RUN + 0.36f; // 올라온 칸 수 + 발끝 여유
    const float n = std::floor(w);
    const float level = n + 1.0f + glm::smoothstep(0.6f, 1.0f, w - n);
    return DOOR_SILL_Y * glm::clamp(level / STAIR_STEPS, 0.0f, 1.0f);
}

static glm::mat4 BoardingFrame() {
    if (boardingTime > 0.0f) return boardingFrame;
    const glm::vec3 p = GetAirplanePosition(), forward = GetAirplaneForward(), up(0.0f, 1.0f, 0.0f);
    return glm::mat4(glm::vec4(glm::cross(up, forward), 0.0f), glm::vec4(up, 0.0f), glm::vec4(forward, 0.0f), glm::vec4(p.x, GROUND_Y, p.z, 1.0f));
}

static glm::vec3 PassengerFeet(int i) {
    const float x = PassengerX(i);
    return glm::vec3(BoardingFrame() * glm::vec4(x, PassengerFootY(x), DOOR_LOCAL_Z, 1.0f));
}

// 법선 있는 단위 정육면체 (-0.5 ~ 0.5). 색은 그릴 때 glVertexAttrib4f로
static void InitPassengerMesh() {
    std::vector<HudVertex> v;
    const glm::vec3 normals[6] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
    for (const glm::vec3& n : normals) {
        const glm::vec3 a = glm::abs(n).x > 0.5f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
        const glm::vec3 b = glm::cross(n, a);
        const glm::vec3 c = n * 0.5f;
        const glm::vec3 p0 = c - a * 0.5f - b * 0.5f, p1 = c + a * 0.5f - b * 0.5f;
        const glm::vec3 p2 = c + a * 0.5f + b * 0.5f, p3 = c - a * 0.5f + b * 0.5f;
        const glm::vec4 white(1.0f);
        v.insert(v.end(), { {p0, white, n}, {p1, white, n}, {p2, white, n}, {p0, white, n}, {p2, white, n}, {p3, white, n} });
    }
    glGenVertexArrays(1, &passengerVAO);
    glBindVertexArray(passengerVAO);
    glGenBuffers(1, &passengerVBO);
    glBindBuffer(GL_ARRAY_BUFFER, passengerVBO);
    glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(HudVertex), v.data(), GL_STATIC_DRAW);
    SetupVertexLayout();
    glDisableVertexAttribArray(1); // 색은 부분마다 glVertexAttrib4f

    // 승객마다 옷·머리·피부색, 키를 다르게
    const glm::vec4 shirts[] = { {0.85f,0.25f,0.25f,1}, {0.25f,0.45f,0.85f,1}, {0.95f,0.80f,0.25f,1}, {0.30f,0.70f,0.40f,1},
        {0.95f,0.95f,0.95f,1}, {0.60f,0.35f,0.75f,1}, {0.95f,0.55f,0.20f,1}, {0.20f,0.65f,0.75f,1} };
    const glm::vec4 pants[] = { {0.15f,0.18f,0.30f,1}, {0.25f,0.25f,0.27f,1}, {0.45f,0.35f,0.25f,1}, {0.10f,0.10f,0.12f,1} };
    const glm::vec4 skins[] = { {0.98f,0.82f,0.68f,1}, {0.90f,0.70f,0.55f,1}, {0.72f,0.52f,0.38f,1} };
    const glm::vec4 hairs[] = { {0.10f,0.08f,0.07f,1}, {0.35f,0.22f,0.12f,1}, {0.75f,0.60f,0.35f,1}, {0.55f,0.55f,0.55f,1} };
    std::uniform_real_distribution<float> u(0.0f, 1.0f);
    for (int i = 0; i < PASSENGER_COUNT; ++i) {
        Passenger p;
        p.shirt = shirts[itemRandom() % 8];
        p.pants = pants[itemRandom() % 4];
        p.skin = skins[itemRandom() % 3];
        p.hair = hairs[itemRandom() % 4];
        p.height = 0.9f + 0.2f * u(itemRandom);
        p.phase = u(itemRandom) * glm::two_pi<float>();
        p.mood = PassengerMood::Happy;
        passengers.push_back(p);
    }
}

static void DecidePassengerMoods() {
    const float condition = static_cast<float>(GetAirplaneDurability()) / MAX_DURABILITY;
    std::vector<int> order(passengers.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    std::shuffle(order.begin(), order.end(), itemRandom);
    for (size_t i = 0; i < order.size(); ++i) {
        const float tolerance = ((i + 0.5f) / order.size() - 0.5f) * 0.7f; // 약 -0.3 (까다로움) ~ +0.3 (너그러움)
        const float score = condition + tolerance;
        passengers[order[i]].mood = score > 0.65f ? PassengerMood::Happy : score > 0.40f ? PassengerMood::Neutral : PassengerMood::Angry;
    }
}

static PassengerFeedback passengerFeedback;
PassengerFeedback GetPassengerFeedback() { return passengerFeedback; }


static FlightScore flightScore;
static float scoreTime = 0.0f;    // 점수판이 나온 뒤 지난 시간 (음수면 아직 안 나옴)
static bool scoreClosed = false;  // 점수판에서 Enter를 누름
static const float SCORE_WAIT = 1.5f;   // 마지막 승객이 내려온 뒤 점수판이 나올 때까지

static const float SCORE_ROW_START = 0.7f, SCORE_ROW_STEP = 0.7f, SCORE_ROW_COUNT = 0.6f; // 세 줄이 차례로 올라감
static const float SCORE_TOTAL_START = 3.3f, SCORE_TOTAL_COUNT = 2.4f; // 총점이 0에서 올라가다 점점 느려지며 멈춤
static const float SCORE_STAMP_START = 6.2f, SCORE_STAMP_FALL = 0.22f; // 등급이 날아와 박힘
static const float SCORE_HIT = SCORE_STAMP_START + SCORE_STAMP_FALL;   // 박히는 순간
static const float SCORE_END = SCORE_HIT + 1.0f;                       // 움직임이 다 끝남. 이때부터 Enter

FlightScore GetFlightScore() { return flightScore; }

static void DecideFlightScore() {
    const float mood = (passengerFeedback.happy + 0.5f * passengerFeedback.neutral) / PASSENGER_COUNT;
    const float condition = static_cast<float>(GetAirplaneDurability()) / MAX_DURABILITY;
    const float speed = glm::clamp((SCORE_SLOW_TIME - GetElapsedPlayTime()) / (SCORE_SLOW_TIME - SCORE_FAST_TIME), 0.0f, 1.0f);
    flightScore.passenger = SCORE_PASSENGER * mood;
    flightScore.aircraft = SCORE_AIRCRAFT * condition;
    flightScore.time = SCORE_TIME * speed;
    flightScore.total = flightScore.passenger + flightScore.aircraft + flightScore.time + SCORE_ARRIVAL;
    const int t = (int)std::lround(flightScore.total); // 등급은 반올림한 점수로
    flightScore.grade = t >= 95 ? FlightGrade::SSS : t >= 88 ? FlightGrade::SS : t >= 80 ? FlightGrade::S
        : t >= 70 ? FlightGrade::A : t >= 60 ? FlightGrade::B : t >= 50 ? FlightGrade::C : FlightGrade::F;
}


static const float SCORE_TICK_INTERVAL = 0.06f; // 세 줄 숫자가 올라가는 동안 똑똑 간격 (초)
static const int   SCORE_TOTAL_TICKS = 28;      // 총점이 올라가는 동안 똑똑 수 (점점 느려지는 숫자에 맞춰 간격도 벌어짐)
static void UpdateScoreSounds(float before, float after) {
    auto crossed = [&](float at) { return before < at && after >= at; };
    for (int i = 0; i < 3; ++i) { // 세 줄: 올라가는 동안 똑똑, 다 올라가면 딩
        const float start = SCORE_ROW_START + SCORE_ROW_STEP * i, end = start + SCORE_ROW_COUNT;
        if (after > start && before < end) {
            const int a = (int)std::floor((std::max(before, start) - start) / SCORE_TICK_INTERVAL);
            const int b = (int)std::floor((std::min(after, end) - start) / SCORE_TICK_INTERVAL);
            if (b > a || crossed(start)) PlayScoreSound(ScoreSound::Tick);
        }
        if (crossed(end)) PlayScoreSound(ScoreSound::Row);
    }
    const auto totalShown = [](float t) { // DrawScoreNumbers 총점과 같은 감속 곡선 (0 ~ 1)
        const float p = glm::clamp((t - SCORE_TOTAL_START) / SCORE_TOTAL_COUNT, 0.0f, 1.0f);
        return 1.0f - (1.0f - p) * (1.0f - p);
    };
    const float totalEnd = SCORE_TOTAL_START + SCORE_TOTAL_COUNT;
    if (after > SCORE_TOTAL_START && before < totalEnd
        && (int)std::floor(totalShown(after) * SCORE_TOTAL_TICKS) > (int)std::floor(totalShown(before) * SCORE_TOTAL_TICKS))
        PlayScoreSound(ScoreSound::Tick);
    if (crossed(totalEnd)) PlayScoreSound(ScoreSound::Total);
    if (crossed(SCORE_HIT)) { // 등급 도장이 박히는 순간: 쾅 + 등급에 따라 팡파레 / 아쉬운 소리
        PlayScoreSound(ScoreSound::Stamp);
        const FlightGrade g = flightScore.grade;
        PlayScoreSound(g >= FlightGrade::S ? ScoreSound::FanfareHigh : g == FlightGrade::F ? ScoreSound::Fail : ScoreSound::FanfareMid);
    }
}

void CloseScoreboard() {
    if (boardingPhase == BoardingPhase::Score && scoreTime >= SCORE_END) scoreClosed = true;
}

void UpdateArrival(float deltaTime) {
    const glm::vec3 p = GetAirplanePosition() - DEST_AIRPORT_POS;
    const bool atAirport = p.z > -300.0f && p.z < 550.0f && std::abs(p.x) < 350.0f; // 브레이크로 멈출 수 있는 곳 ~ 공항 잔디 끝
    const bool standing = GetAirplaneSpeedKmh() < 1.0f && GetAirplaneAltitudeFeet() < 5.0f
        && GetAirplaneUp().y > 0.999f && std::abs(GetAirplanePitch()) < 1.0f;
    arrivedTime = atAirport && standing ? arrivedTime + deltaTime : 0.0f;
    if (arrivedTime < ARRIVAL_STOP_TIME) return;

    arrivedTime = 0.0f;
    deplaning = true;
    boardingPhase = BoardingPhase::Walking;
    boardingTime = 0.0f;
    DecidePassengerMoods();
    passengerFeedback = PassengerFeedback();
    for (const Passenger& passenger : passengers) {
        if (passenger.mood == PassengerMood::Happy) ++passengerFeedback.happy;
        else if (passenger.mood == PassengerMood::Neutral) ++passengerFeedback.neutral;
        else ++passengerFeedback.angry;
    }
    DecideFlightScore();
}

bool IsDeplaning() { return deplaning; }
bool IsDeplaningFinished() { return scoreClosed; }

void UpdateBoarding(float deltaTime) {
    if (boardingPhase == BoardingPhase::Done) return;
    if (boardingTime == 0.0f) { // 처음 한 번: 비행기가 서 있는 곳 기준으로 계단·줄 위치를 정함
        boardingFrame = BoardingFrame();
        if (!deplaning) passengerFeedback = PassengerFeedback(); // 새 판
    }
    // 소리: 탈 때는 문으로 들어가는 순간 웃음소리, 내릴 때는 문에서 나오는 순간 기분별 소리 (sound/sound.cpp)
    bool wasInside[PASSENGER_COUNT];
    for (int i = 0; i < PASSENGER_COUNT; ++i) wasInside[i] = PassengerInside(i);
    boardingTime += deltaTime;
    if (boardingPhase == BoardingPhase::Walking) {
        for (int i = 0; i < PASSENGER_COUNT; ++i) {
            if (!deplaning && !wasInside[i] && PassengerInside(i)) PlayPassengerBoardSound(i);
            if (deplaning && wasInside[i] && !PassengerInside(i) && i < static_cast<int>(passengers.size())) PlayPassengerMoodSound(passengers[i].mood);
        }
        // 타기: 마지막 승객까지 탑승 / 내리기: 마지막 승객까지 계단을 다 내려옴
        if (deplaning ? PassengerX(PASSENGER_COUNT - 1) >= PASSENGER_FIRST_X : PassengerInside(PASSENGER_COUNT - 1)) {
            boardingPhase = deplaning ? BoardingPhase::Score : BoardingPhase::Message;
            boardingMessageTime = BOARDING_DONE_MESSAGE_TIME;
            scoreTime = -SCORE_WAIT;
        }
    }
    else if (boardingPhase == BoardingPhase::Score) {
        const float before = scoreTime;
        scoreTime += deltaTime; // Enter로 닫으면 main.cpp가 IsDeplaningFinished를 보고 메뉴로 돌아감
        UpdateScoreSounds(before, scoreTime);
    }
    else {
        boardingMessageTime = std::max(0.0f, boardingMessageTime - deltaTime);
        if (boardingMessageTime <= 0.0f) boardingPhase = BoardingPhase::Done; // 게임 시작
    }
}

// 비행기 오른쪽 앞에서 계단과 줄 선 승객을 바라봄 (비행기 앞부분도 보이게)
glm::mat4 GetBoardingViewMatrix() {
    const glm::mat4 frame = BoardingFrame();
    const glm::vec3 target(frame * glm::vec4(3.2f, 0.9f, DOOR_LOCAL_Z - 0.6f, 1.0f));
    const glm::vec3 eye(frame * glm::vec4(9.5f, 3.0f, DOOR_LOCAL_Z + 9.0f, 1.0f));
    return glm::lookAt(eye, target, glm::vec3(0.0f, 1.0f, 0.0f));
}

// 상자 하나 (center = 가운데, size = 크기)
static void DrawPassengerBox(const glm::mat4& viewProj, GLuint transformLoc, const glm::mat4& parent,
    const glm::vec3& center, const glm::vec3& size, const glm::vec4& color) {
    const glm::mat4 m = glm::scale(glm::translate(parent, center), size);
    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj * m));
    glVertexAttrib4f(1, color.r, color.g, color.b, color.a);
    glDrawArrays(GL_TRIANGLES, 0, 36);
}

void DrawPassengers(const glm::mat4& viewProj, GLuint transformLoc) {
    if (boardingPhase == BoardingPhase::Done) return;
    if (passengerVAO == 0) InitPassengerMesh();
    boardingViewProj = viewProj;
    glBindVertexArray(passengerVAO);
    const glm::mat4 world = BoardingFrame(); // 아래 좌표는 모두 비행기 기준


    const glm::vec3 door = glm::vec3(DOOR_SIDE_X, DOOR_SILL_Y + DOOR_HEIGHT * 0.5f, DOOR_LOCAL_Z);
    glDepthFunc(GL_ALWAYS); // 먼 도착 공항에서는 좌표 오차 때문에 동체에 가려지므로 동체 위에 덮어 그림 (카메라와 문 사이에 다른 물체 없음)
    DrawPassengerBox(viewProj, transformLoc, world, door, glm::vec3(0.04f, DOOR_HEIGHT, DOOR_WIDTH), glm::vec4(0.12f, 0.12f, 0.15f, 1.0f));
    glDepthFunc(GL_LESS);

    // --- 탑승 계단 (흰 계단 + 회색 난간, 아래에 받침 차) ---
    const glm::vec4 stairColor(0.92f, 0.92f, 0.90f, 1.0f), railColor(0.55f, 0.57f, 0.60f, 1.0f), truckColor(0.95f, 0.75f, 0.15f, 1.0f);
    for (int s = 0; s < STAIR_STEPS; ++s) {
        const float top = DOOR_SILL_Y * (STAIR_STEPS - s) / STAIR_STEPS;        // 이 계단 윗면 높이
        const float x = STAIR_TOP_X + STAIR_RUN * (s + 0.5f);
        DrawPassengerBox(viewProj, transformLoc, world, glm::vec3(x, top - 0.03f, DOOR_LOCAL_Z), glm::vec3(STAIR_RUN, 0.06f, 0.6f), stairColor);
    }
    DrawPassengerBox(viewProj, transformLoc, world, glm::vec3((DOOR_SIDE_X + STAIR_TOP_X) * 0.5f + 0.02f, DOOR_SILL_Y - 0.03f, DOOR_LOCAL_Z),
        glm::vec3(STAIR_TOP_X - DOOR_SIDE_X + 0.04f, 0.06f, 0.6f), stairColor); // 꼭대기 발판
    {   // 양옆 비스듬한 난간
        const glm::vec3 lo(STAIR_BOTTOM_X, 0.45f, 0.0f), hi(STAIR_TOP_X, DOOR_SILL_Y + 0.45f, 0.0f);
        const float len = glm::length(hi - lo);
        const float angle = std::atan2(hi.y - lo.y, hi.x - lo.x);
        for (int side = -1; side <= 1; side += 2) {
            glm::mat4 rail = glm::translate(world, (lo + hi) * 0.5f + glm::vec3(0.0f, 0.0f, DOOR_LOCAL_Z + side * 0.3f));
            rail = glm::rotate(rail, angle, glm::vec3(0.0f, 0.0f, 1.0f));
            DrawPassengerBox(viewProj, transformLoc, rail, glm::vec3(0.0f), glm::vec3(len, 0.04f, 0.04f), railColor);
            for (int k = 0; k <= 2; ++k) { // 난간 기둥
                const glm::vec3 p = glm::mix(lo, hi, k / 2.0f);
                const float footY = DOOR_SILL_Y * k / 2.0f;
                DrawPassengerBox(viewProj, transformLoc, world, glm::vec3(p.x, (footY + p.y) * 0.5f, DOOR_LOCAL_Z + side * 0.3f),
                    glm::vec3(0.04f, p.y - footY, 0.04f), railColor);
            }
        }
        // 계단 아래 노란 받침 (계단 차): 맨 아래 칸은 받침보다 낮으므로 그 앞까지만, 윗면이 계단보다 낮게
        const float truckLength = STAIR_RUN * (STAIR_STEPS - 1);
        DrawPassengerBox(viewProj, transformLoc, world, glm::vec3(STAIR_TOP_X + truckLength * 0.5f, 0.1f, DOOR_LOCAL_Z),
            glm::vec3(truckLength, 0.2f, 0.7f), truckColor);
    }


    for (int i = 0; i < PASSENGER_COUNT; ++i) {
        if (PassengerInside(i)) continue;
        const Passenger& p = passengers[i];
        const float x = PassengerX(i);
        const glm::vec3 feet = glm::vec3(x, PassengerFootY(x), DOOR_LOCAL_Z);
        const float walk = p.phase + (PASSENGER_FIRST_X + i * PASSENGER_SPACING - x) * 9.0f; // 걸은 거리만큼 다리를 흔듦
        const bool onStairs = x > STAIR_TOP_X && x < STAIR_BOTTOM_X + STAIR_RUN;
        const float swing = (onStairs ? 0.25f : 0.6f) * std::sin(walk); // 계단에서는 보폭을 줄여 다음 칸에 안 파묻히게
        const float h = p.height;
        glm::mat4 body = glm::translate(world, feet + glm::vec3(0.0f, 0.015f * std::abs(std::sin(walk)), 0.0f));
        body = glm::rotate(body, deplaning ? glm::half_pi<float>() : -glm::half_pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f)); // 모델 +Z(앞) → 걷는 방향
        body = glm::scale(body, glm::vec3(h));
        const float legH = 0.32f, torsoH = 0.25f, headS = 0.12f;
        for (int side = -1; side <= 1; side += 2) {
            // 다리: 엉덩이에서 앞뒤로 흔들림
            glm::mat4 leg = glm::translate(body, glm::vec3(0.045f * side, legH, 0.0f));
            leg = glm::rotate(leg, swing * side, glm::vec3(1.0f, 0.0f, 0.0f));
            DrawPassengerBox(viewProj, transformLoc, leg, glm::vec3(0.0f, -legH * 0.5f, 0.0f), glm::vec3(0.075f, legH, 0.08f), p.pants);
            // 팔: 어깨에서 다리와 반대로
            glm::mat4 arm = glm::translate(body, glm::vec3(0.115f * side, legH + torsoH - 0.02f, 0.0f));
            arm = glm::rotate(arm, -swing * side * 0.8f, glm::vec3(1.0f, 0.0f, 0.0f));
            DrawPassengerBox(viewProj, transformLoc, arm, glm::vec3(0.0f, -0.11f, 0.0f), glm::vec3(0.05f, 0.22f, 0.06f), p.shirt * glm::vec4(0.85f, 0.85f, 0.85f, 1.0f));
            DrawPassengerBox(viewProj, transformLoc, arm, glm::vec3(0.0f, -0.24f, 0.0f), glm::vec3(0.045f, 0.05f, 0.05f), p.skin); // 손
        }
        DrawPassengerBox(viewProj, transformLoc, body, glm::vec3(0.0f, legH + torsoH * 0.5f, 0.0f), glm::vec3(0.18f, torsoH, 0.11f), p.shirt);
        DrawPassengerBox(viewProj, transformLoc, body, glm::vec3(0.0f, legH + torsoH + 0.02f, 0.0f), glm::vec3(0.05f, 0.04f, 0.05f), p.skin); // 목
        DrawPassengerBox(viewProj, transformLoc, body, glm::vec3(0.0f, legH + torsoH + 0.04f + headS * 0.5f, 0.0f), glm::vec3(headS), p.skin);
        DrawPassengerBox(viewProj, transformLoc, body, glm::vec3(0.0f, legH + torsoH + 0.04f + headS * 0.92f, -0.01f), glm::vec3(headS + 0.01f, 0.04f, headS + 0.01f), p.hair);
        // 등에 멘 가방 (승객 절반)
        if (i % 2 == 0)
            DrawPassengerBox(viewProj, transformLoc, body, glm::vec3(0.0f, legH + torsoH * 0.55f, -0.09f), glm::vec3(0.14f, 0.16f, 0.07f), glm::vec4(0.25f, 0.22f, 0.20f, 1.0f));
    }
    glVertexAttrib4f(1, 1.0f, 1.0f, 1.0f, 1.0f);
}


static void InitScoreImages();
void InitItems() {
    InitGoldenClouds();
    InitScoreImages();
}

static float playTime = 0.0f; // 조종을 시작한 뒤 지난 시간 (초)
float GetElapsedPlayTime() { return playTime; }

void ResetItems() {
    playTime = 0.0f;
    for (ItemType& item : inventory) item = ItemType::None;
    eyeBoostTime = shieldTime = lightningRodTime = rocketBoostTime = 0.0f;
    eyeBoostBlend = rocketBoostBlend = shieldBlend = 0.0f;
    messageTime = pickupTime = 0.0f;
    usedItem = ItemType::None;
    for (float& c : hitCooldown) c = 0.0f;
    PlaceGoldenClouds();
    boardingPhase = BoardingPhase::Walking; // 메뉴에서 다시 시작하면 승객 탑승부터
    boardingTime = boardingMessageTime = arrivedTime = 0.0f;
    deplaning = scoreClosed = false;
}

void UpdateItems(float deltaTime) {
    if (!IsAirplaneCrashing() && !IsBoardingActive()) playTime += deltaTime; // 추락 중, 승객이 내리는 중에는 멈춤
    const glm::vec3 plane = GetAirplanePosition();
    for (float& c : hitCooldown) c = std::max(0.0f, c - deltaTime);
    for (GoldenCloud& cloud : goldenClouds)
        if (!IsAirplaneCrashing() && !cloud.collected && PlaneInsideGoldenCloud(cloud, plane)) PickUpItem(cloud);

    eyeBoostTime = std::max(0.0f, eyeBoostTime - deltaTime);
    shieldTime = std::max(0.0f, shieldTime - deltaTime);
    lightningRodTime = std::max(0.0f, lightningRodTime - deltaTime);
    rocketBoostTime = std::max(0.0f, rocketBoostTime - deltaTime);
    messageTime = std::max(0.0f, messageTime - deltaTime);
    pickupTime = std::max(0.0f, pickupTime - deltaTime);
    useTime += deltaTime;

    // 켜고 끌 때 약 0.5초 동안 서서히 바뀜
    const float t = 1.0f - std::exp(-6.0f * deltaTime);
    eyeBoostBlend += ((IsEyeBoostActive() ? 1.0f : 0.0f) - eyeBoostBlend) * t;
    rocketBoostBlend += ((IsRocketBoostActive() ? 1.0f : 0.0f) - rocketBoostBlend) * t;
    shieldBlend += ((IsShieldActive() ? 1.0f : 0.0f) - shieldBlend) * t;
}


static GLuint textVAO = 0, textVBO = 0;
static std::vector<HudVertex> textVertices;

static const HudGlyph* FindGlyph(char32_t code) {
    // HUD_GLYPHS는 글자 코드 순서로 정렬돼 있으므로 이분 탐색
    const HudGlyph* begin = std::begin(HUD_GLYPHS);
    const HudGlyph* end = std::end(HUD_GLYPHS);
    const HudGlyph* found = std::lower_bound(begin, end, code,
        [](const HudGlyph& g, char32_t c) { return g.code < c; });
    if (found != end && found->code == code) return found;
    return code == U'?' ? nullptr : FindGlyph(U'?'); // 글꼴에 없는 글자는 ?로
}

static void AddRect(float x0, float y0, float x1, float y1, const glm::vec4& color) {
    const glm::vec3 n(0.0f);
    HudVertex a{ {x0, y0, 0}, color, n }, b{ {x1, y0, 0}, color, n }, c{ {x1, y1, 0}, color, n }, d{ {x0, y1, 0}, color, n };
    textVertices.insert(textVertices.end(), { a, b, c, a, c, d });
}

static float TextWidth(const std::u32string& text, float scale) {
    float w = 0.0f;
    for (char32_t ch : text) {
        const HudGlyph* g = FindGlyph(ch);
        w += (g ? g->width : 8) * scale;
    }
    return w;
}


static void AddText(float x, float y, const std::u32string& text, const glm::vec4& color, float scale) {
    for (int pass = 0; pass < 2; ++pass) {
        const float offset = pass == 0 ? scale : 0.0f;
        const glm::vec4 c = pass == 0 ? glm::vec4(0.0f, 0.0f, 0.0f, color.a * 0.8f) : color;
        float penX = x + offset;
        for (char32_t ch : text) {
            const HudGlyph* g = FindGlyph(ch);
            if (!g) { penX += 8 * scale; continue; }
            for (int row = 0; row < 16; ++row) {
                const unsigned bits = g->rows[row];
                int col = 0;
                while (col < g->width) {
                    if (!(bits & (1u << (g->width - 1 - col)))) { ++col; continue; }
                    int end = col;
                    while (end < g->width && (bits & (1u << (g->width - 1 - end)))) ++end;
                    AddRect(penX + col * scale, y + offset + row * scale,
                        penX + end * scale, y + offset + (row + 1) * scale, c);
                    col = end;
                }
            }
            penX += g->width * scale;
        }
    }
}

// 소수 한 자리 글자로 (12.3)
static std::u32string OneDecimal(float value) {
    const int tenths = (int)std::ceil(value * 10.0f - 0.001f);
    const std::string n = std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
    return std::u32string(n.begin(), n.end());
}

static std::u32string Seconds(float s) { return OneDecimal(s) + U"초"; }

static std::u32string Number(int value) {
    const std::string n = std::to_string(value);
    return std::u32string(n.begin(), n.end());
}


static const char* const FACE_HAPPY[9] = {
    "..oooooo..",
    ".oyyyyyyo.",
    "oyybyybyyo",
    "oyybyybyyo",
    "oyyyyyyyyo",
    "oybyyyybyo",
    "oyybbbbyyo",
    ".oyyyyyyo.",
    "..oooooo..",
};
static const char* const FACE_NEUTRAL[9] = { // 웃음과 화남의 사이: 일자 입
    "..oooooo..",
    ".oyyyyyyo.",
    "oyybyybyyo",
    "oyybyybyyo",
    "oyyyyyyyyo",
    "oyyyyyyyyo",
    "oyybbbbyyo",
    ".oyyyyyyo.",
    "..oooooo..",
};
static const char* const FACE_ANGRY[9] = { // 치켜뜬 눈썹, 처진 입
    "..oooooo..",
    ".oyyyyyyo.",
    "oybyyyybyo",
    "oyybyybyyo",
    "oyybyybyyo",
    "oyyyyyyyyo",
    "oyybbbbyyo",
    ".obyyyybo.",
    "..oooooo..",
};


static void AddSpeechBubble(float tipX, float tipY, float p, float alpha, PassengerMood mood) {
    const glm::vec4 outline(0.15f, 0.15f, 0.18f, alpha), fill(1.0f, 1.0f, 1.0f, 0.95f * alpha);
    const float w = 14.0f * p, h = 13.0f * p;  // 풍선 몸통 크기
    const float x0 = std::floor(tipX - w * 0.5f), y1 = std::floor(tipY - 3.0f * p), y0 = y1 - h;
    // 테두리 (모서리를 한 픽셀씩 깎아서 둥글게)
    AddRect(x0 + p, y0, x0 + w - p, y1, outline);
    AddRect(x0, y0 + p, x0 + w, y1 - p, outline);
    AddRect(x0 + 2 * p, y0 + p, x0 + w - 2 * p, y1 - p, fill);
    AddRect(x0 + p, y0 + 2 * p, x0 + w - p, y1 - 2 * p, fill);
    // 꼬리 (아래로 뾰족)
    const float cx = x0 + w * 0.5f;
    AddRect(cx - 2 * p, y1 - p, cx + 1 * p, y1 + p, outline);
    AddRect(cx - 1 * p, y1 - p, cx + 0 * p, y1, fill);
    AddRect(cx - 1 * p, y1 + p, cx + 0 * p, y1 + 2 * p, outline);
    // 얼굴: 웃음 = 노랑, 보통 = 옅은 주황, 화남 = 빨강
    const char* const* face = mood == PassengerMood::Happy ? FACE_HAPPY : mood == PassengerMood::Neutral ? FACE_NEUTRAL : FACE_ANGRY;
    const glm::vec4 skin = mood == PassengerMood::Happy ? glm::vec4(1.0f, 0.85f, 0.15f, alpha)
        : mood == PassengerMood::Neutral ? glm::vec4(1.0f, 0.70f, 0.35f, alpha) : glm::vec4(0.95f, 0.30f, 0.22f, alpha);
    const glm::vec4 rim = mood == PassengerMood::Angry ? glm::vec4(0.55f, 0.08f, 0.05f, alpha) : glm::vec4(0.85f, 0.55f, 0.05f, alpha);
    const float fx = x0 + 2 * p, fy = y0 + 2 * p;
    for (int row = 0; row < 9; ++row)
        for (int col = 0; col < 10; ++col) {
            const char c = face[row][col];
            if (c == '.') continue;
            const glm::vec4 color = c == 'o' ? rim
                : c == 'b' ? glm::vec4(0.20f, 0.12f, 0.05f, alpha) : skin;
            AddRect(fx + col * p, fy + row * p, fx + (col + 1) * p, fy + (row + 1) * p, color);
        }
}

static void AddBoardingOverlay(int width, int height, float scale) {
    for (int i = PASSENGER_COUNT - 1; i >= 0; --i) {
        if (PassengerInside(i)) continue;
        const glm::vec3 head = PassengerFeet(i) + glm::vec3(0.0f, 0.82f * passengers[i].height, 0.0f);
        const glm::vec4 clip = boardingViewProj * glm::vec4(head, 1.0f);
        if (clip.w <= 0.0f) continue;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if (std::abs(ndc.x) > 1.2f || std::abs(ndc.y) > 1.2f) continue;
        const float sx = (ndc.x * 0.5f + 0.5f) * width, sy = (0.5f - ndc.y * 0.5f) * height;
        const float p = std::floor(glm::clamp(36.0f / clip.w, 1.0f, 2.5f) * scale); // 멀면 작게
        const float bob = std::sin(boardingTime * 4.0f + i * 1.3f) * 2.0f * scale;   // 살짝 둥실둥실
        AddSpeechBubble(sx, sy + bob, std::max(1.0f, p), 1.0f, deplaning ? passengers[i].mood : PassengerMood::Happy);
    }
    // 모두 타면 가운데에 안내 문구 (0.4초 동안 나타나고, 마지막 0.6초 동안 사라짐)
    if (boardingPhase == BoardingPhase::Message) {
        const float shown = BOARDING_DONE_MESSAGE_TIME - boardingMessageTime;
        const float alpha = std::min(glm::smoothstep(0.0f, 0.4f, shown), std::min(1.0f, boardingMessageTime / 0.6f));
        const std::u32string text = U"안전하게 목적지까지 도착하십시오!";
        const float big = scale * 2.0f;
        const float w = TextWidth(text, big);
        const float x = std::floor((width - w) * 0.5f), y = std::floor(height * 0.42f);
        AddRect(x - 16 * scale, y - 12 * scale, x + w + 16 * scale, y + 16 * big + 12 * scale, glm::vec4(0.0f, 0.0f, 0.0f, 0.5f * alpha));
        AddText(x, y, text, glm::vec4(1.0f, 0.88f, 0.3f, alpha), big);
    }
}


static std::u32string WithCommas(int value) { // 12345 → 12,345
    std::string n = std::to_string(std::abs(value));
    for (int i = (int)n.size() - 3; i > 0; i -= 3) n.insert((size_t)i, ",");
    if (value < 0) n = "-" + n;
    return std::u32string(n.begin(), n.end());
}

static void AddGauges(int width, int height, float scale, int speedKmh, int altitudeFt, bool showTakeoffHint) {
    const glm::vec4 label(0.75f, 0.85f, 1.0f, 1.0f), value(1.0f, 1.0f, 1.0f, 1.0f);
    const float big = scale * 1.5f;
    const std::u32string speed = WithCommas(speedKmh) + U" km/h";
    const std::u32string altitude = WithCommas(altitudeFt) + U" ft";
    const std::u32string hint = Number((int)TAKEOFF_SPEED_KMH) + U" km/h 이상에서 이륙";
    float w = std::max(TextWidth(speed, big), TextWidth(altitude, big));
    if (showTakeoffHint) w = std::max(w, TextWidth(hint, scale));
    w = std::max(w, 110.0f * scale); // 숫자가 바뀌어도 판 크기가 덜 흔들리게
    const float lineSmall = 18.0f * scale, lineBig = 30.0f * scale;
    const float h = (lineSmall + lineBig) * 2.0f + (showTakeoffHint ? lineSmall + 4 * scale : 0.0f);
    const float right = width - 16.0f * scale;
    const float x = right - w, y = std::floor(height * 0.5f - h * 0.5f);
    AddRect(x - 10 * scale, y - 8 * scale, right + 10 * scale, y + h + 6 * scale, glm::vec4(0.0f, 0.0f, 0.0f, 0.45f));
    float penY = y;
    AddText(x, penY, U"속도", label, scale);                       penY += lineSmall;
    AddText(right - TextWidth(speed, big), penY, speed, value, big);   penY += lineBig;
    AddText(x, penY, U"고도", label, scale);                       penY += lineSmall;
    AddText(right - TextWidth(altitude, big), penY, altitude, value, big); penY += lineBig;
    if (showTakeoffHint) AddText(x, penY + 4 * scale, hint, glm::vec4(1.0f, 0.75f, 0.3f, 1.0f), scale);
}


static std::u32string ClockText(int seconds) { // 83 → 01:23
    const std::u32string minutes = Number(seconds / 60), rest = Number(seconds % 60);
    return (minutes.size() < 2 ? U"0" : U"") + minutes + U":" + (rest.size() < 2 ? U"0" : U"") + rest;
}

static void AddPlayTime(int width, float scale, int seconds) {
    const std::u32string text = ClockText(seconds);
    const float big = scale * 2.0f;
    const float w = TextWidth(text, big);
    const float x = std::floor((width - w) * 0.5f), y = 12.0f * scale;
    AddRect(x - 12 * scale, y - 6 * scale, x + w + 12 * scale, y + 16 * big + 4 * scale, glm::vec4(0.0f, 0.0f, 0.0f, 0.45f));
    AddText(x, y, text, glm::vec4(1.0f, 1.0f, 1.0f, 1.0f), big);
}

// 정점 묶음 하나를 화면 픽셀 좌표로 그림 (changed일 때만 GPU에 다시 올림)
static void DrawHudVertices(GLuint& vao, GLuint& vbo, const std::vector<HudVertex>& vertices, bool changed) {
    if (vao == 0) {
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        SetupVertexLayout();
    }
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    if (changed)
        glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(HudVertex), vertices.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)vertices.size());
}

// 탑승 연출 글자, 계기판 글자는 인벤토리 글자와 따로 모아서 따로 그림 (자주 바뀌는 것만 다시 만들게)
static std::vector<HudVertex> overlayVertices, gaugeVertices, timeVertices;
static GLuint overlayVAO = 0, overlayVBO = 0, gaugeVAO = 0, gaugeVBO = 0, timeVAO = 0, timeVBO = 0;


static GLuint imageProgram = 0, imageVAO = 0;

static void InitImageProgram() {
    const char* vs = R"(
#version 330 core
uniform vec4 uRect;  // NDC 왼쪽, 위, 너비, 높이
uniform vec4 uUV;    // u 시작, v 시작, u 너비, v 높이
out vec2 vUV;
void main() {
    vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1); // 사각형 모서리 (띠 모양 삼각형 2개)
    gl_Position = vec4(uRect.x + c.x * uRect.z, uRect.y - c.y * uRect.w, 0.0, 1.0);
    vUV = uUV.xy + c * uUV.zw;
}
)";
    const char* fs = R"(
#version 330 core
in vec2 vUV;
uniform sampler2D uTex;
uniform float uAlpha;
out vec4 FragColor;
void main() { FragColor = texture(uTex, vUV) * vec4(1.0, 1.0, 1.0, uAlpha); }
)";
    imageProgram = glCreateProgram();
    const GLenum types[2] = { GL_VERTEX_SHADER, GL_FRAGMENT_SHADER };
    const char* sources[2] = { vs, fs };
    for (int i = 0; i < 2; ++i) {
        const GLuint shader = glCreateShader(types[i]);
        glShaderSource(shader, 1, &sources[i], nullptr);
        glCompileShader(shader);
        glAttachShader(imageProgram, shader);
        glDeleteShader(shader);
    }
    glLinkProgram(imageProgram);
    glGenVertexArrays(1, &imageVAO); // 정점은 셰이더가 gl_VertexID로 만들어서 버퍼가 필요 없음
}

// 실패하면 0
static GLuint LoadHudImage(const char* path) {
    int w = 0, h = 0, ch = 0;
    stbi_set_flip_vertically_on_load(false);
    unsigned char* data = stbi_load(path, &w, &h, &ch, 4);
    if (!data) {
        std::cerr << path << ": " << stbi_failure_reason() << std::endl;
        return 0;
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    stbi_image_free(data);
    return texture;
}


static void DrawHudImage(GLuint texture, float x, float y, float w, float h, float alpha, int width, int height,
    const glm::vec4& uv = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f)) { // uv = 그림에서 쓸 부분 (왼쪽, 위, 너비, 높이)
    if (texture == 0) return;
    GLint previous = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    if (imageProgram == 0) InitImageProgram();
    glUseProgram(imageProgram);
    glUniform4f(glGetUniformLocation(imageProgram, "uRect"), x / width * 2.0f - 1.0f, 1.0f - y / height * 2.0f, w / width * 2.0f, h / height * 2.0f);
    glUniform4f(glGetUniformLocation(imageProgram, "uUV"), uv.x, uv.y, uv.z, uv.w);
    glUniform1i(glGetUniformLocation(imageProgram, "uTex"), 0);
    glUniform1f(glGetUniformLocation(imageProgram, "uAlpha"), alpha);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glBindVertexArray(imageVAO);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(previous);
}



static const char* const COCKPIT_IMAGE = "cockpit_overlay.png";
static const char* const YOKE_IMAGE = "yoke_sheet.png";
static const int   YOKE_FRAMES = 11;
static const float COCKPIT_REF_W = 1920.0f, COCKPIT_REF_H = 1080.0f;     // 계기판 그림 크기 (배치 기준)
static const float YOKE_SIZE = 380.0f;                                   // 핸들 프레임을 그릴 크기 (1920 x 1080 기준)
static const glm::vec2 YOKE_CENTERS[2] = { { 330.0f, 960.0f }, { 1590.0f, 960.0f } }; // 기장석, 부기장석
static const float YOKE_TURN_SPEED = 4.0f;   // 핸들이 끝까지 돌아가는 빠르기 (1초에 4 = 약 0.25초)
static const float YOKE_RETURN_SPEED = 3.0f; // 키를 떼면 가운데로 돌아오는 빠르기
static GLuint cockpitTexture = 0, yokeTexture = 0;
static bool cockpitImagesLoaded = false;
static float yokeTurn = 0.0f;                // -1 (왼쪽 끝) ~ 0 (가운데) ~ +1 (오른쪽 끝)
static double yokeLastTime = -1.0;

static void UpdateYoke() {
    const double now = glfwGetTime();
    const float dt = yokeLastTime < 0.0 ? 0.0f : std::min(static_cast<float>(now - yokeLastTime), 0.05f);
    yokeLastTime = now;
    if (IsPauseMenuOpen()) return; // ESC 설정 창이 열려 있으면 그대로 멈춤
    GLFWwindow* window = glfwGetCurrentContext();
    auto down = [&](int key) { return window && glfwGetKey(window, key) == GLFW_PRESS; };
    float target = 0.0f;
    if (!IsAirplaneCrashing()) // 추락 중에는 조종이 안 되므로 핸들도 가운데로
        target = static_cast<float>((down(GLFW_KEY_D) || down(GLFW_KEY_E)) - (down(GLFW_KEY_A) || down(GLFW_KEY_Q)));
    const float speed = target == 0.0f ? YOKE_RETURN_SPEED : YOKE_TURN_SPEED;
    const float step = speed * dt;
    yokeTurn = std::abs(target - yokeTurn) <= step ? target : yokeTurn + std::copysign(step, target - yokeTurn);
}

void DrawCockpitOverlay(int width, int height) {
    if (width <= 0 || height <= 0) return;
    if (!cockpitImagesLoaded) {
        cockpitTexture = LoadHudImage(COCKPIT_IMAGE);
        yokeTexture = LoadHudImage(YOKE_IMAGE);
        cockpitImagesLoaded = true;
    }
    UpdateYoke();
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    // 1) 계기판: 화면 전체에 늘려서
    DrawHudImage(cockpitTexture, 0.0f, 0.0f, (float)width, (float)height, 1.0f, width, height);
    // 2) 핸들 두 개: 계기판 위에. 지금 각도에 가장 가까운 프레임
    const int frame = std::clamp(static_cast<int>(std::lround(yokeTurn * (YOKE_FRAMES / 2))) + YOKE_FRAMES / 2, 0, YOKE_FRAMES - 1);
    const glm::vec4 uv(static_cast<float>(frame) / YOKE_FRAMES, 0.0f, 1.0f / YOKE_FRAMES, 1.0f);
    const float sx = width / COCKPIT_REF_W, sy = height / COCKPIT_REF_H;
    const float size = YOKE_SIZE * sy; // 정사각형 유지 (화면 높이 기준)
    for (const glm::vec2& c : YOKE_CENTERS)
        DrawHudImage(yokeTexture, c.x * sx - size * 0.5f, c.y * sy - size * 0.5f, size, size, 1.0f, width, height, uv);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}


static const char* const DURABILITY_IMAGE = "durability_sheet.png";
static const int DURABILITY_FRAMES = MAX_DURABILITY + 1;
static GLuint durabilityTexture = 0;
static const float BAR_SRC_W = 512.0f, BAR_SRC_H = 96.0f; // 그림 한 장의 크기 (픽셀)

static void DrawDurabilityBar(int width, int height, float scale) {
    GLint previous = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    glActiveTexture(GL_TEXTURE0);
    static bool loaded = false;
    if (!loaded) durabilityTexture = LoadHudImage(DURABILITY_IMAGE);
    loaded = true;
    if (durabilityTexture == 0) return; // 이미지를 못 읽음
    if (imageProgram == 0) InitImageProgram();


    const float h = 40.0f * scale, pixel = h / BAR_SRC_H; // pixel = 그림 한 픽셀의 화면 크기
    const float x0 = 12.0f * scale, y = height - 4.0f * scale - h;
    const float x1 = GetViewMode() == ViewMode::FirstPerson ? width * 0.65f : width - 12.0f * scale;

    // 비행기 아이콘, 칸 구분선, 오른쪽 테두리는 원래 비율 그대로 두고 칸 안쪽 10곳만 가로로 늘림
    // keep = 안 늘리는 부분 (그림 픽셀), 그 사이가 늘어나는 칸 안쪽
    struct Span { float from, to; };
    Span keep[MAX_DURABILITY + 1];
    keep[0] = { 0.0f, 90.0f }; // 아이콘
    for (int k = 1; k < MAX_DURABILITY; ++k) {
        const float line = 86.2f + 41.35f * k; // k번째 칸 구분선 가운데
        keep[k] = { line - 4.0f, line + 4.0f };
    }
    keep[MAX_DURABILITY] = { 496.0f, BAR_SRC_W }; // 오른쪽 테두리
    float kept = 0.0f;
    for (const Span& s : keep) kept += s.to - s.from;
    const float stretch = (x1 - x0 - kept * pixel) / (BAR_SRC_W - kept); // 칸 안쪽 그림 한 픽셀의 화면 너비

    const int frame = MAX_DURABILITY - GetAirplaneDurability();
    glUseProgram(imageProgram);
    const GLint rectLoc = glGetUniformLocation(imageProgram, "uRect"), uvLoc = glGetUniformLocation(imageProgram, "uUV");
    glUniform1i(glGetUniformLocation(imageProgram, "uTex"), 0);
    glUniform1f(glGetUniformLocation(imageProgram, "uAlpha"), 1.0f);
    glBindTexture(GL_TEXTURE_2D, durabilityTexture);
    glBindVertexArray(imageVAO);
    float penX = x0;
    auto drawSpan = [&](float from, float to, float unit) {
        const float w = (to - from) * unit;
        glUniform4f(rectLoc, penX / width * 2.0f - 1.0f, 1.0f - y / height * 2.0f, w / width * 2.0f, h / height * 2.0f);
        glUniform4f(uvLoc, from / BAR_SRC_W, (float)frame / DURABILITY_FRAMES, (to - from) / BAR_SRC_W, 1.0f / DURABILITY_FRAMES);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        penX += w;
    };
    for (int k = 0; k <= MAX_DURABILITY; ++k) {
        if (k > 0) drawSpan(keep[k - 1].to, keep[k].from, stretch);
        drawSpan(keep[k].from, keep[k].to, pixel);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(previous);
}

// 추락 중: 화면이 점점 어두워지고 가운데에 GAME OVER
static void AddGameOver(int width, int height, float scale) {
    const float t = GetCrashTime();
    AddRect(0.0f, 0.0f, (float)width, (float)height, glm::vec4(0.0f, 0.0f, 0.0f, 0.6f * glm::smoothstep(0.5f, 5.0f, t)));
    const float alpha = glm::smoothstep(0.3f, 1.2f, t);
    const std::u32string title = U"GAME OVER", detail = U"잠시 후 메뉴 화면으로 돌아갑니다";
    const float big = scale * 6.0f, small = scale * 1.5f;
    const float y = std::floor(height * 0.3f);
    AddText(std::floor((width - TextWidth(title, big)) * 0.5f), y, title, glm::vec4(0.95f, 0.15f, 0.12f, alpha), big);
    AddText(std::floor((width - TextWidth(detail, small)) * 0.5f), y + 17.0f * big, detail, glm::vec4(1.0f, 1.0f, 1.0f, alpha), small);
}


static const char* const GRADE_IMAGES[] = { "grade_F.png", "grade_C.png", "grade_B.png", "grade_A.png", "grade_S.png", "grade_SS.png", "grade_SSS.png" }; // FlightGrade 순서
static GLuint scoreboardTexture = 0, digitTexture = 0, gradeTextures[std::size(GRADE_IMAGES)] = {};
static const float BOARD_W = 1024.0f, BOARD_H = 640.0f;
static const float DIGIT_W = 76.0f, DIGIT_H = 128.0f; // score_digits.png 한 칸의 크기 (숫자 10개와 : , 가 가로로 12칸)
static const glm::vec2 BADGE_CENTER(825.0f, 275.0f); // 점수판 그림의 빈 원 가운데
static const float BADGE_SIZE = 230.0f;              // 박힌 등급 그림의 크기 (점수판 그림 픽셀)
static const float BADGE_RADIUS = BADGE_SIZE * 0.3f; // 그 안에 있는 둥근 계기판의 반지름
static std::vector<HudVertex> scoreBack, scoreText, scoreEffect; // 점수판 뒤 / 점수판 위 / 등급 위
static GLuint scoreVAO[3] = {}, scoreVBO[3] = {};


static GLuint itemTextures[5] = {}; // ItemType 순서 (0 = None은 비어 있음)

static GLuint ItemTexture(ItemType type) { return itemTextures[(int)type]; }

// 이미지는 글자 정점을 다 그린 뒤에 따로 그리므로, 그릴 위치만 모아 둠
struct HudIcon { ItemType type; float x, y, size, alpha; };
static std::vector<HudIcon> hudIcons;
static void AddItemIcon(ItemType type, float x, float y, float size, float alpha) {
    if (type != ItemType::None && alpha > 0.0f) hudIcons.push_back({ type, x, y, size, alpha });
}
static void DrawItemIcons(const std::vector<HudIcon>& icons, int width, int height) {
    for (const HudIcon& icon : icons)
        DrawHudImage(ItemTexture(icon.type), icon.x, icon.y, icon.size, icon.size, icon.alpha, width, height);
}

static void InitScoreImages() {
    const char* const itemImages[] = { "item_eye.png", "item_shield.png", "item_rod.png", "item_rocket.png" }; // 눈뽕, 보호막, 피뢰침, 로켓 부스터
    for (int i = 0; i < 4; ++i) itemTextures[i + 1] = LoadHudImage(itemImages[i]);
    scoreboardTexture = LoadHudImage("scoreboard.png");
    digitTexture = LoadHudImage("score_digits.png");
    for (size_t i = 0; i < std::size(GRADE_IMAGES); ++i) gradeTextures[i] = LoadHudImage(GRADE_IMAGES[i]);
}

static void AddTriangle(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c, const glm::vec4& ca, const glm::vec4& cb, const glm::vec4& cc) {
    textVertices.push_back({ glm::vec3(a, 0.0f), ca, glm::vec3(0.0f) });
    textVertices.push_back({ glm::vec3(b, 0.0f), cb, glm::vec3(0.0f) });
    textVertices.push_back({ glm::vec3(c, 0.0f), cc, glm::vec3(0.0f) });
}

// a에서 b까지 선 (두께가 from → to로 바뀜)
static void AddLine(const glm::vec2& a, const glm::vec2& b, float from, float to, const glm::vec4& color) {
    const glm::vec2 d = glm::normalize(b - a), side(-d.y, d.x);
    AddTriangle(a + side * from, a - side * from, b - side * to, color, color, color);
    AddTriangle(a + side * from, b - side * to, b + side * to, color, color, color);
}

// 안쪽 반지름 r0 ~ 바깥 반지름 r1 고리 (불투명도가 a0 → a1로 바뀜)
static void AddRing(const glm::vec2& center, float r0, float r1, const glm::vec3& color, float a0, float a1) {
    const int n = 48;
    const glm::vec4 c0(color, a0), c1(color, a1);
    for (int i = 0; i < n; ++i) {
        const float s = glm::two_pi<float>() * i / n, e = glm::two_pi<float>() * (i + 1) / n;
        const glm::vec2 ds(std::cos(s), std::sin(s)), de(std::cos(e), std::sin(e));
        AddTriangle(center + ds * r0, center + ds * r1, center + de * r1, c0, c1, c1);
        AddTriangle(center + ds * r0, center + de * r1, center + de * r0, c0, c1, c0);
    }
}

// 초록 숫자를 (right, centerY)에 오른쪽 맞춤으로 그림. digit = 숫자 높이 (화면 픽셀)
static void DrawScoreNumber(const std::u32string& text, float right, float centerY, float digit, int width, int height) {
    const float h = digit * DIGIT_H / 91.0f, w = h * DIGIT_W / DIGIT_H; // 칸 128픽셀 가운데 숫자는 91픽셀
    const std::u32string order = U"0123456789:,";                       // score_digits.png의 칸 순서
    float x = right - w * text.size();
    for (char32_t c : text) {
        DrawHudImage(digitTexture, x, centerY - h * 53.0f / DIGIT_H, w, h, 1.0f, width, height,
            glm::vec4((float)order.find(c) / order.size(), 0.0f, 1.0f / order.size(), 1.0f));
        x += w;
    }
}

// 점수판의 숫자들. (x, y) = 점수판 왼쪽 위, k = 점수판 그림 한 픽셀의 화면 크기
static void DrawScoreNumbers(float x, float y, float k, float t, int width, int height) {
    for (int i = 0; i < 3; ++i) { // 비행 시간, 승객 기분(1000점 만점), 내구도(1000점 만점)
        const float p = glm::clamp((t - SCORE_ROW_START - SCORE_ROW_STEP * i) / SCORE_ROW_COUNT, 0.0f, 1.0f);
        if (p <= 0.0f) return;
        const float share = i == 1 ? flightScore.passenger / SCORE_PASSENGER : flightScore.aircraft / SCORE_AIRCRAFT;
        const std::u32string text = i == 0 ? ClockText((int)(GetElapsedPlayTime() * p)) : WithCommas((int)std::lround(1000.0f * share * p));
        DrawScoreNumber(text, x + 613.0f * k, y + (180.0f + 95.0f * i) * k, 32.0f * k, width, height);
    }
    if (t < SCORE_TOTAL_START) return;
    // 총점(100,000점 만점 = 100점): 0에서 올라가다가 점점 느려지며 멈춤
    const float p = std::min(1.0f, (t - SCORE_TOTAL_START) / SCORE_TOTAL_COUNT);
    DrawScoreNumber(WithCommas((int)std::lround(1000.0f * flightScore.total * (1.0f - (1.0f - p) * (1.0f - p)))), x + 942.0f * k, y + 514.0f * k, 58.0f * k, width, height);
}

// 등급이 박힌 자리: 눌린 그림자와 사방으로 갈라진 금. 잠시 뒤 사라짐 (등급 그림 아래에 그림)
static void AddScoreDent(const glm::vec2& center, float k, float since) {
    const float grow = std::min(1.0f, since / 0.08f);
    const float fade = 1.0f - glm::smoothstep(0.5f, 1.0f, since); // 마지막에는 깨끗한 점수판으로
    AddRing(center, BADGE_RADIUS * 0.8f * k, BADGE_RADIUS * 1.22f * k, glm::vec3(0.0f), 0.9f * fade, 0.0f);
    for (int i = 0; i < 13; ++i) {
        float angle = glm::two_pi<float>() * (i + 0.35f * std::sin(i * 5.1f)) / 13.0f;
        const float length = (34.0f + 22.0f * std::sin(i * 2.7f)) * grow;
        glm::vec2 from = center + BADGE_RADIUS * 0.95f * k * glm::vec2(std::cos(angle), std::sin(angle));
        for (int s = 0; s < 3; ++s) { // 꺾이며 점점 가늘어짐
            angle += 0.45f * std::sin(i * 3.3f + s * 2.4f);
            const glm::vec2 to = from + length / 2.2f * k * glm::vec2(std::cos(angle), std::sin(angle));
            const float a = (2.4f - 0.8f * s) * k, b = (1.6f - 0.8f * s) * k;
            AddLine(from + k, to + k, a, b, glm::vec4(0.55f, 0.70f, 0.90f, 0.55f * fade)); // 금 가장자리에 비친 빛
            AddLine(from, to, a, b, glm::vec4(0.0f, 0.0f, 0.02f, fade));
            from = to;
        }
    }
}

// 박히는 순간의 번쩍임, 퍼지는 고리, 튀는 조각
static void AddScoreImpact(const glm::vec2& center, float k, float since) {
    const float flash = 1.0f - since / 0.18f, fade = 1.0f - since / 0.55f;
    if (flash > 0.0f) AddRing(center, 0.0f, BADGE_RADIUS * 1.5f * k, glm::vec3(1.0f, 0.97f, 0.85f), 0.9f * flash, 0.0f);
    if (fade <= 0.0f) return;
    const float r = BADGE_RADIUS + 170.0f * (1.0f - fade * fade);
    AddRing(center, (r - 14.0f * fade) * k, r * k, glm::vec3(1.0f, 0.92f, 0.65f), 0.0f, 0.8f * fade);
    for (int i = 0; i < 22; ++i) {
        const float angle = i * 2.39996f;
        const glm::vec2 d(std::cos(angle), std::sin(angle));
        const float distance = BADGE_RADIUS + (110.0f + 80.0f * std::sin(i * 4.7f)) * (1.0f - fade * fade);
        const glm::vec2 at = center + (d * distance + glm::vec2(0.0f, 160.0f * since * since)) * k;
        AddLine(at, at + d * (12.0f * fade + 1.0f) * k, 2.5f * fade * k, 0.5f * k, glm::vec4(1.0f, 0.85f, 0.45f, fade));
    }
}

// beginDraw(글자 셰이더)를 부른 뒤에 호출
static void DrawScoreboard(int width, int height, float scale) {
    const float t = std::min(scoreTime, SCORE_END); // 움직임이 끝나면 정점을 다시 만들지 않음
    const float since = t - SCORE_HIT;              // 등급이 박힌 뒤 지난 시간
    const float k = std::min(width * 0.9f / BOARD_W, height * 0.82f / BOARD_H);
    const float w = BOARD_W * k, h = BOARD_H * k;
    const float arrive = 1.0f - std::min(1.0f, t / 0.45f); // 위에서 내려옴
    const float restY = std::floor((height - h) * 0.4f);
    float x = std::floor((width - w) * 0.5f), y = restY - arrive * arrive * (restY + h);
    if (since >= 0.0f && since < 0.45f) { // 박힐 때 점수판이 흔들림
        const float amount = 16.0f * k * (1.0f - since / 0.45f) * (1.0f - since / 0.45f);
        x += std::round(amount * std::sin(since * 85.0f));
        y += std::round(amount * std::cos(since * 110.0f));
    }
    const glm::vec2 center = glm::vec2(x, y) + BADGE_CENTER * k;

    static glm::vec3 lastKey(-1.0f);
    const glm::vec3 key(width, height, t);
    const bool changed = key != lastKey;
    lastKey = key;
    if (changed) {
        std::swap(textVertices, scoreBack);
        textVertices.clear();
        if (arrive > 0.0f) AddBoardingOverlay(width, height, scale);
        AddRect(0.0f, 0.0f, (float)width, (float)height, glm::vec4(0.0f, 0.0f, 0.0f, 0.55f * (1.0f - arrive)));
        // 점수판 그림의 모눈 줄은 반투명이라, 뒤에 하늘색을 깔아서 어디서나 고르게 보이게 함
        const glm::vec4 skyTop(0.21f, 0.38f, 0.66f, 1.0f), skyBottom(0.68f, 0.81f, 0.92f, 1.0f);
        const glm::vec2 a = glm::vec2(x, y) + glm::vec2(20.0f, 60.0f) * k, b = glm::vec2(x, y) + glm::vec2(1004.0f, 620.0f) * k;
        AddTriangle(a, { b.x, a.y }, b, skyTop, skyTop, skyBottom);
        AddTriangle(a, b, { a.x, b.y }, skyTop, skyBottom, skyBottom);
        std::swap(textVertices, scoreBack);

        std::swap(textVertices, scoreText);
        textVertices.clear();
        if (since >= 0.0f) AddScoreDent(center, k, since);
        if (t >= SCORE_END) {
            const std::u32string text = U"Enter를 누르면 메뉴 화면으로 돌아갑니다";
            const float s = std::max(1.0f, std::floor(scale * 1.5f));
            AddText(std::floor((width - TextWidth(text, s)) * 0.5f), std::floor((restY + h + height) * 0.5f - 8.0f * s), text, glm::vec4(1.0f), s);
        }
        std::swap(textVertices, scoreText);

        std::swap(textVertices, scoreEffect);
        textVertices.clear();
        if (since >= 0.0f) AddScoreImpact(center, k, since);
        std::swap(textVertices, scoreEffect);
    }

    DrawHudVertices(scoreVAO[0], scoreVBO[0], scoreBack, changed);
    DrawHudImage(scoreboardTexture, x, y, w, h, 1.0f, width, height);
    DrawScoreNumbers(x, y, k, t, width, height);
    DrawHudVertices(scoreVAO[1], scoreVBO[1], scoreText, changed);
    if (t >= SCORE_STAMP_START) {
        const float fall = std::min(1.0f, (t - SCORE_STAMP_START) / SCORE_STAMP_FALL);
        // 크게 떠 있다가 내리꽂히고, 눌렸다가 살짝 튕기며 자리를 잡음
        const float zoom = since < 0.0f ? glm::mix(3.6f, 0.85f, fall * fall) : 1.0f - 0.15f * std::exp(-9.0f * since) * std::cos(32.0f * since);
        const float size = BADGE_SIZE * k * zoom;
        DrawHudImage(gradeTextures[(int)flightScore.grade], center.x - size * 0.5f, center.y - size * 0.5f, size, size, std::min(1.0f, fall * 1.5f), width, height);
    }
    DrawHudVertices(scoreVAO[2], scoreVBO[2], scoreEffect, changed);
}


void DrawHud(int width, int height, GLuint transformLoc) {
    if (width <= 0 || height <= 0) return;
    if (textVAO == 0) {
        glGenVertexArrays(1, &textVAO);
        glBindVertexArray(textVAO);
        glGenBuffers(1, &textVBO);
        glBindBuffer(GL_ARRAY_BUFFER, textVBO);
        SetupVertexLayout();
    }

    // 글자 크기: 화면 높이 600픽셀마다 1배 (1080p에서 2배 → 한 줄 32픽셀)
    const float scale = std::max(1.0f, std::floor(height / 540.0f));
    const float line = 18.0f * scale;
    const float left = 16.0f * scale, top = 12.0f * scale;
    const glm::vec4 white(1.0f, 1.0f, 1.0f, 1.0f);
    const glm::vec4 gray(0.75f, 0.75f, 0.75f, 1.0f);
    const glm::vec4 gold(1.0f, 0.85f, 0.25f, 1.0f);
    const glm::vec4 green(0.55f, 1.0f, 0.55f, 1.0f);

    // 화면 픽셀 좌표 (왼쪽 위 0,0) 그대로 그림. 깊이 검사 없이 맨 위에 덮음
    const glm::mat4 ortho = glm::ortho(0.0f, (float)width, (float)height, 0.0f, -1.0f, 1.0f);
    auto beginDraw = [&]() {
        GLint program = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glUniformMatrix4fv(glGetUniformLocation(program, "viewProjInv"), 1, GL_FALSE, glm::value_ptr(glm::inverse(ortho)));
        glUniform1f(glGetUniformLocation(program, "fogAmount"), 0.0f);
        glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(ortho));
        glViewport(0, 0, width, height);
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    };
    auto endDraw = []() {
        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
    };

    // --- 탑승 연출 중: 인벤토리·계기판 대신 승객 말풍선과 안내 문구만 (승객이 움직이므로 매 프레임 다시 만듦) ---
    if (boardingPhase == BoardingPhase::Score && scoreTime >= 0.0f) {
        beginDraw();
        DrawScoreboard(width, height, scale);
        endDraw();
        return;
    }
    if (IsBoardingActive()) {
        std::swap(textVertices, overlayVertices); // AddRect/AddText가 textVertices에 쌓으므로 잠깐 바꿔 씀
        textVertices.clear();
        AddBoardingOverlay(width, height, scale);
        std::swap(textVertices, overlayVertices);
        beginDraw();
        DrawHudVertices(overlayVAO, overlayVBO, overlayVertices, true);
        endDraw();
        return;
    }

    // --- 왼쪽 위: 인벤토리 1~5칸 (아이템 이미지 + 이름) + 사용 중인 효과 (이미지 + 남은 시간 고리) ---
    struct HudLine { std::u32string text; glm::vec4 color; ItemType icon; float remain; }; // remain = 남은 시간 비율 (사용 중인 효과만)
    const std::u32string iconGap = U"   "; // 이미지가 들어갈 자리 (글자 3칸)
    std::vector<HudLine> lines;
    lines.push_back({ U"아이템 (1~5키로 사용)", gold, ItemType::None, -1.0f });
    for (int i = 0; i < INVENTORY_SLOTS; ++i) {
        const std::u32string slotText = U"[" + std::u32string(1, U'1' + i) + U"] ";
        if (inventory[i] == ItemType::None) lines.push_back({ slotText + U"-", gray, ItemType::None, -1.0f });
        else lines.push_back({ slotText + iconGap + ItemName(inventory[i]), white, inventory[i], -1.0f });
    }
    std::vector<HudLine> active;
    if (IsEyeBoostActive())     active.push_back({ iconGap + ItemName(ItemType::EyeBoost) + U" " + Seconds(eyeBoostTime) + U" (안개·밤에도 잘 보임)", green, ItemType::EyeBoost, eyeBoostTime / EYE_BOOST_DURATION });
    if (IsShieldActive())       active.push_back({ iconGap + ItemName(ItemType::Shield) + U" " + Seconds(shieldTime) + U" (충돌 " + Number(shieldBlockedCount) + U"번 막음)", green, ItemType::Shield, shieldTime / SHIELD_DURATION });
    if (IsLightningRodActive()) active.push_back({ iconGap + ItemName(ItemType::LightningRod) + U" " + Seconds(lightningRodTime) + U" (낙뢰 피함)", green, ItemType::LightningRod, lightningRodTime / LIGHTNING_ROD_DURATION });
    if (IsRocketBoostActive())  active.push_back({ iconGap + ItemName(ItemType::RocketBooster) + U" " + Seconds(rocketBoostTime) + U" (속도 " + OneDecimal(ROCKET_BOOST_MULTIPLIER) + U"배)", green, ItemType::RocketBooster, rocketBoostTime / ROCKET_BOOST_DURATION });
    if (!active.empty()) {
        lines.push_back({ U"", white, ItemType::None, -1.0f });
        lines.push_back({ U"사용 중", gold, ItemType::None, -1.0f });
        lines.insert(lines.end(), active.begin(), active.end());
    }

    // 렉 방지: 보여 줄 내용(글자, 알림 투명도, 화면 크기)이 지난 프레임과 같으면 정점을 다시 만들지 않고 그대로 그림
    //          (남은 시간은 0.1초 단위라 1초에 10번 정도만 다시 만듦)
    static std::u32string lastKey;
    std::u32string key = Number(width) + U"x" + Number(height) + U"|" + messageText + U"|"
        + Number(messageTime > 0.0f ? (int)(std::min(1.0f, messageTime / 0.5f) * 20.0f) : -1);
    for (const auto& l : lines) key += U"|" + l.text;
    // 획득 카드는 나타나고 사라질 때 움직이므로 1/60초 단위로 다시 만듦 (보이는 3초 동안만)
    key += U"|" + Number(pickupTime > 0.0f ? (int)(pickupTime * 60.0f) : -1);
    const bool changed = key != lastKey;
    lastKey = key;
    // 이미지 위에 덮는 반짝임 (획득 카드)
    static std::vector<HudVertex> glintVertices;
    static GLuint glintVAO = 0, glintVBO = 0;
    // 인벤토리 칸의 이미지 위치 (아이템을 쓰면 여기서 날아감)
    const float iconSize = 18.0f * scale;
    auto slotIconPos = [&](int slot) { return glm::vec2(left + TextWidth(U"[1] ", scale) + 2.0f * scale, top + line * (slot + 1) - 1.0f * scale); };
    if (changed) {
        textVertices.clear();
        hudIcons.clear();
        glintVertices.clear();
        // 반투명 검은 판 (글자가 하늘·구름 위에서도 잘 보이게)
        float panelW = 0.0f;
        for (const auto& l : lines) panelW = std::max(panelW, TextWidth(l.text, scale));
        AddRect(left - 8 * scale, top - 6 * scale, left + panelW + 8 * scale, top + line * lines.size() + 4 * scale,
            glm::vec4(0.0f, 0.0f, 0.0f, 0.45f));
        for (size_t i = 0; i < lines.size(); ++i) {
            const HudLine& l = lines[i];
            AddText(left, top + line * i, l.text, l.color, scale);
            if (l.icon == ItemType::None) continue;
            if (l.remain < 0.0f) { // 인벤토리 칸
                const glm::vec2 p = slotIconPos((int)i - 1);
                AddItemIcon(l.icon, p.x, p.y, iconSize, 1.0f);
                continue;
            }
            // 사용 중인 효과: 이미지 둘레에 남은 시간만큼 초록 고리 (12시 방향부터 시계 방향으로 줄어듦)
            const glm::vec2 c(left + 9.0f * scale, top + line * i + 8.0f * scale);
            const float r0 = 9.0f * scale, r1 = 10.5f * scale;
            AddRing(c, r0, r1, glm::vec3(0.0f), 0.6f, 0.6f);
            const int n = 32;
            const int filled = (int)std::ceil(n * glm::clamp(l.remain, 0.0f, 1.0f));
            for (int s = 0; s < filled; ++s) {
                const float a0 = -glm::half_pi<float>() + glm::two_pi<float>() * s / n;
                const float a1 = -glm::half_pi<float>() + glm::two_pi<float>() * std::min((float)(s + 1), n * l.remain) / n;
                const glm::vec2 d0(std::cos(a0), std::sin(a0)), d1(std::cos(a1), std::sin(a1));
                const glm::vec4 g(0.45f, 1.0f, 0.55f, 1.0f);
                AddTriangle(c + d0 * r0, c + d0 * r1, c + d1 * r1, g, g, g);
                AddTriangle(c + d0 * r0, c + d1 * r1, c + d1 * r0, g, g, g);
            }
            AddItemIcon(l.icon, c.x - 8.0f * scale, c.y - 8.0f * scale, 16.0f * scale, 1.0f);
        }

        // --- 왼쪽 위(인벤토리 아래): 아이템 획득 카드 = 아이템 이미지 + "아이템 획득!" ---
        //     카드는 0.25초 동안 왼쪽에서 미끄러져 들어오고, 이미지는 통통 튀며 커진 뒤 빛이 한 번 스치고 지나감
        //     마지막 0.5초 동안 흐려지며 사라짐
        if (pickupTime > 0.0f && pickupItem != ItemType::None) {
            const float shown = PICKUP_DURATION - pickupTime;
            const float slide = 1.0f - glm::smoothstep(0.0f, 0.25f, shown);
            const float alpha = std::min(1.0f, pickupTime / 0.5f);
            const float cardIcon = 52.0f * scale;
            const float big = scale * 1.5f;
            const std::u32string title = U"아이템 획득!";
            const std::u32string detail = ItemName(pickupItem) + U" (" + std::u32string(1, U'1' + pickupSlot) + U"번 칸, " + std::u32string(1, U'1' + pickupSlot) + U"키로 사용)";
            const float textW = std::max(TextWidth(title, big), TextWidth(detail, scale));
            const float cardW = 8 * scale + cardIcon + 10 * scale + textW + 10 * scale;
            const float cardH = cardIcon + 12 * scale;
            const float x = left - 8 * scale - slide * (cardW + left);
            const float y = top + line * lines.size() + 12 * scale;
            AddRect(x - 2 * scale, y - 2 * scale, x + cardW + 2 * scale, y + cardH + 2 * scale, glm::vec4(1.0f, 0.82f, 0.2f, 0.9f * alpha)); // 금색 테두리
            AddRect(x, y, x + cardW, y + cardH, glm::vec4(0.05f, 0.06f, 0.10f, 0.85f * alpha));
            // 통통: 0.15초부터 0.45초 동안 0 → 1.25 → 1 (뒤로 살짝 넘쳤다 돌아오는 곡선)
            const float p = glm::clamp((shown - 0.15f) / 0.3f, 0.0f, 1.0f), q = p - 1.0f;
            const float pop = 1.0f + 2.7f * q * q * q + 1.7f * q * q;
            const glm::vec2 center(x + 8 * scale + cardIcon * 0.5f, y + 6 * scale + cardIcon * 0.5f);
            const float size = cardIcon * pop;
            // 뒤에 은은한 금빛
            AddRing(center, 0.0f, cardIcon * 0.75f, glm::vec3(1.0f, 0.85f, 0.35f), 0.45f * alpha * p, 0.0f);
            AddItemIcon(pickupItem, center.x - size * 0.5f, center.y - size * 0.5f, size, alpha);
            // 반짝임: 이미지 오른쪽 위에서 십자 빛이 커졌다 작아짐
            const float glint = std::sin(glm::pi<float>() * glm::clamp((shown - 0.45f) / 0.5f, 0.0f, 1.0f));
            if (glint > 0.0f) {
                std::swap(textVertices, glintVertices);
                const glm::vec2 g = center + glm::vec2(0.28f, -0.28f) * cardIcon;
                const glm::vec4 white4(1.0f, 1.0f, 0.95f, alpha * glint);
                const float arm = 16.0f * scale * glint;
                AddLine(g - glm::vec2(arm, 0.0f), g, 0.3f * scale, 2.2f * scale * glint, white4);
                AddLine(g + glm::vec2(arm, 0.0f), g, 0.3f * scale, 2.2f * scale * glint, white4);
                AddLine(g - glm::vec2(0.0f, arm), g, 0.3f * scale, 2.2f * scale * glint, white4);
                AddLine(g + glm::vec2(0.0f, arm), g, 0.3f * scale, 2.2f * scale * glint, white4);
                AddRing(g, 0.0f, 6.0f * scale * glint, glm::vec3(1.0f, 1.0f, 0.9f), alpha * glint, 0.0f);
                std::swap(textVertices, glintVertices);
            }
            const float tx = x + 8 * scale + cardIcon + 10 * scale;
            AddText(tx, y + 10 * scale, title, glm::vec4(1.0f, 0.88f, 0.3f, alpha), big);
            AddText(tx, y + 10 * scale + 26 * scale, detail, glm::vec4(1.0f, 1.0f, 1.0f, alpha), scale);
        }

        // --- 위쪽 가운데: 알림 (마지막 0.5초 동안 흐려지며 사라짐) ---
        if (messageTime > 0.0f && !messageText.empty()) {
            const float big = scale * 1.5f;
            const float alpha = std::min(1.0f, messageTime / 0.5f);
            const float w = TextWidth(messageText, big);
            const float x = std::floor((width - w) * 0.5f), y = std::floor(height * 0.18f);
            AddRect(x - 10 * big, y - 6 * big, x + w + 10 * big, y + 20 * big, glm::vec4(0.0f, 0.0f, 0.0f, 0.45f * alpha));
            AddText(x, y, messageText, glm::vec4(1.0f, 0.88f, 0.3f, alpha), big);
        }
    } // if (changed)

    // --- 아이템 사용: 인벤토리 칸의 이미지가 화면 가운데 위로 날아가며 커지고, 번쩍인 뒤 위로 떠오르며 사라짐 (매 프레임) ---
    static std::vector<HudIcon> useIcons;
    static std::vector<HudVertex> useVertices;
    static GLuint useVAO = 0, useVBO = 0;
    useIcons.clear();
    useVertices.clear();
    if (usedItem != ItemType::None && useTime < USE_DURATION) {
        const float fly = glm::smoothstep(0.0f, 0.3f, useTime);            // 칸 → 가운데
        const float since = useTime - 0.3f;                                 // 도착한 뒤 지난 시간
        const float fade = 1.0f - glm::smoothstep(USE_DURATION - 0.4f, USE_DURATION, useTime);
        const float target = 100.0f * scale;
        const glm::vec2 from = slotIconPos(usedSlot) + iconSize * 0.5f;
        const glm::vec2 to(width * 0.5f, height * 0.37f - 20.0f * scale * (1.0f - fade));
        const glm::vec2 center = glm::mix(from, to, fly);
        // 도착하면 1.2배로 커졌다가 돌아옴
        const float bounce = since > 0.0f ? 1.0f + 0.2f * std::exp(-8.0f * since) * std::cos(14.0f * since) : 1.0f;
        const float size = glm::mix(iconSize, target, fly) * bounce;
        std::swap(textVertices, useVertices);
        if (since > 0.0f) { // 번쩍임과 퍼지는 빛 고리
            const float flash = std::max(0.0f, 1.0f - since / 0.25f), ring = std::min(1.0f, since / 0.6f);
            AddRing(center, 0.0f, target * 0.9f, glm::vec3(1.0f, 0.95f, 0.75f), 0.7f * flash, 0.0f);
            const float r = target * (0.55f + 0.6f * ring);
            AddRing(center, r - 6.0f * scale * (1.0f - ring), r, glm::vec3(1.0f, 0.88f, 0.45f), 0.0f, 0.9f * (1.0f - ring));
        }
        std::swap(textVertices, useVertices);
        useIcons.push_back({ usedItem, center.x - size * 0.5f, center.y - size * 0.5f, size, fade });
    }

    // --- 오른쪽 가운데: 계기판 (속도 km/h, 고도 ft). 숫자가 바뀔 때만 다시 만듦 ---
    const int speedKmh = (int)std::lround(GetAirplaneSpeedKmh());
    const int altitudeFt = (int)std::lround(GetAirplaneAltitudeFeet() / 10.0f) * 10; // 10 ft 단위
    const bool takeoffHint = !IsAirplaneCrashing() && IsAirplaneOnGround() && GetAirplaneSpeedKmh() < TAKEOFF_SPEED_KMH;
    static std::u32string lastGaugeKey;
    const std::u32string gaugeKey = Number(width) + U"x" + Number(height) + U"|" + Number(speedKmh) + U"|" + Number(altitudeFt) + (takeoffHint ? U"|h" : U"");
    const bool gaugeChanged = gaugeKey != lastGaugeKey;
    lastGaugeKey = gaugeKey;
    if (gaugeChanged) {
        std::swap(textVertices, gaugeVertices);
        textVertices.clear();
        AddGauges(width, height, scale, speedKmh, altitudeFt, takeoffHint);
        std::swap(textVertices, gaugeVertices);
    }

    // --- 위쪽 가운데: 게임 진행 시간. 초가 바뀔 때만 (1초에 한 번) 다시 만듦 ---
    const int seconds = (int)playTime;
    static glm::ivec3 lastTimeKey(-1);
    const glm::ivec3 timeKey(width, height, seconds);
    const bool timeChanged = timeKey != lastTimeKey;
    lastTimeKey = timeKey;
    if (timeChanged) {
        std::swap(textVertices, timeVertices);
        textVertices.clear();
        AddPlayTime(width, scale, seconds);
        std::swap(textVertices, timeVertices);
    }

    beginDraw();
    DrawHudVertices(textVAO, textVBO, textVertices, changed);
    DrawHudVertices(gaugeVAO, gaugeVBO, gaugeVertices, gaugeChanged);
    DrawHudVertices(timeVAO, timeVBO, timeVertices, timeChanged);
    DrawItemIcons(hudIcons, width, height);
    DrawHudVertices(glintVAO, glintVBO, glintVertices, changed);
    DrawItemIcons(useIcons, width, height);
    DrawHudVertices(useVAO, useVBO, useVertices, true);
    DrawDurabilityBar(width, height, scale);
    if (IsAirplaneCrashing()) {
        std::swap(textVertices, overlayVertices);
        textVertices.clear();
        AddGameOver(width, height, scale);
        std::swap(textVertices, overlayVertices);
        DrawHudVertices(overlayVAO, overlayVBO, overlayVertices, true);
    }
    endDraw();
}

static const char* const PAUSE_IMAGES[6] = {
    "pause_panel.png", "pause_slider_track.png", "pause_slider_fill.png",
    "pause_slider_knob.png", "pause_button.png", "pause_button_on.png",
};
enum PauseImage { PAUSE_PANEL, PAUSE_TRACK, PAUSE_FILL, PAUSE_KNOB, PAUSE_BUTTON, PAUSE_BUTTON_ON };
static GLuint pauseTextures[6] = {};
static bool pauseImagesLoaded = false;


static const float PAUSE_PANEL_W = 1000.0f, PAUSE_PANEL_H = 720.0f;
static const float PAUSE_ROW_Y[2] = { 0.335f * 720.0f, 0.475f * 720.0f }; // 배경음악, 효과음 줄 가운데
static const float PAUSE_LABEL_X = 170.0f;                     // 줄 이름 글자 왼쪽
static const float PAUSE_TRACK_X = 380.0f, PAUSE_TRACK_W = 440.0f, PAUSE_TRACK_H = 41.0f; // 막대 (그림 600 x 56을 줄여서)
static const float PAUSE_FILL_BEGIN = 14.0f / 600.0f, PAUSE_FILL_RANGE = 572.0f / 600.0f; // 막대 그림 안에서 채움이 시작하는 곳, 길이
static const float PAUSE_KNOB_W = 40.0f, PAUSE_KNOB_H = 56.0f;
static const float PAUSE_PERCENT_X = 870.0f;                   // 몇 % 글자 가운데
static const int   PAUSE_BUTTON_COUNT = 3;
static const float PAUSE_BUTTON_Y[PAUSE_BUTTON_COUNT] = { 0.600f * 720.0f, 0.715f * 720.0f, 0.830f * 720.0f }; // 계속하기, 메뉴 화면으로, 게임 종료
static const float PAUSE_BUTTON_W = 420.0f, PAUSE_BUTTON_H = 70.0f;
static const float PAUSE_VOLUME_STEP = 0.1f;                   // ←→ 한 번에 바뀌는 크기

enum PauseItem { PAUSE_MUSIC, PAUSE_EFFECT, PAUSE_RESUME, PAUSE_TO_MENU, PAUSE_QUIT, PAUSE_ITEM_COUNT };
static bool pauseOpen = false;
static int pauseSelected = PAUSE_RESUME;
static bool returnToMenuRequested = false;
static bool quitGameRequested = false;
static int pauseDragging = -1;              // 마우스로 끌고 있는 막대 (-1 = 없음)
static bool pauseMouseWasDown = false;
static double pauseLastMouseX = -1.0, pauseLastMouseY = -1.0;
static std::vector<HudVertex> pauseBackVertices, pauseTextVertices;
static GLuint pauseBackVAO = 0, pauseBackVBO = 0, pauseTextVAO = 0, pauseTextVBO = 0;

bool IsPauseMenuOpen() { return pauseOpen; }
void OpenPauseMenu() {
    pauseOpen = true;
    pauseSelected = PAUSE_RESUME;
    pauseDragging = -1;
    pauseLastMouseX = pauseLastMouseY = -1.0;
}
void ClosePauseMenu() { pauseOpen = false; pauseDragging = -1; }
bool TakeReturnToMenuRequest() {
    const bool requested = returnToMenuRequested;
    returnToMenuRequested = false;
    return requested;
}
bool TakeQuitGameRequest() {
    const bool requested = quitGameRequested;
    quitGameRequested = false;
    return requested;
}

// 화면 크기에 맞춘 창 위치: 창 그림 1픽셀 = 화면 k픽셀
struct PauseLayout { float x, y, k; };
static PauseLayout GetPauseLayout(int width, int height) {
    const float h = std::min(height * 0.72f, width * 0.72f * PAUSE_PANEL_H / PAUSE_PANEL_W);
    const float k = h / PAUSE_PANEL_H;
    return { (width - PAUSE_PANEL_W * k) * 0.5f, (height - h) * 0.5f, k };
}

static float PauseVolume(int item) { return item == PAUSE_MUSIC ? GetMusicVolume() : GetEffectVolume(); }
static void SetPauseVolume(int item, float v) {
    v = std::round(std::clamp(v, 0.0f, 1.0f) * 100.0f) / 100.0f; // 1% 단위
    if (item == PAUSE_MUSIC) SetMusicVolume(v); else SetEffectVolume(v);
}

static void PressPauseItem(int item) {
    if (item == PAUSE_RESUME) ClosePauseMenu();
    else if (item == PAUSE_TO_MENU) { ClosePauseMenu(); returnToMenuRequested = true; } // main.cpp가 메뉴 화면으로
    else if (item == PAUSE_QUIT) { ClosePauseMenu(); quitGameRequested = true; }         // main.cpp가 창을 닫음 (게임 종료)
}

void PauseMenuHandleKey(int key) {
    switch (key) {
    case GLFW_KEY_UP: case GLFW_KEY_W:
        pauseSelected = (pauseSelected + PAUSE_ITEM_COUNT - 1) % PAUSE_ITEM_COUNT; break;
    case GLFW_KEY_DOWN: case GLFW_KEY_S:
        pauseSelected = (pauseSelected + 1) % PAUSE_ITEM_COUNT; break;
    case GLFW_KEY_LEFT: case GLFW_KEY_A: case GLFW_KEY_RIGHT: case GLFW_KEY_D:
        if (pauseSelected == PAUSE_MUSIC || pauseSelected == PAUSE_EFFECT) {
            const float step = (key == GLFW_KEY_LEFT || key == GLFW_KEY_A) ? -PAUSE_VOLUME_STEP : PAUSE_VOLUME_STEP;
            SetPauseVolume(pauseSelected, PauseVolume(pauseSelected) + step);
        }
        break;
    case GLFW_KEY_ENTER: case GLFW_KEY_KP_ENTER: case GLFW_KEY_SPACE:
        PressPauseItem(pauseSelected); break;
    default: break;
    }
}

// 마우스: 매 프레임 (main.cpp). 움직였을 때만 가리킨 항목을 고름 (키보드로 고른 것을 덮어쓰지 않게)
void UpdatePauseMenu(GLFWwindow* window) {
    if (!pauseOpen) { pauseMouseWasDown = false; return; }
    int fbW = 0, fbH = 0, winW = 0, winH = 0;
    glfwGetFramebufferSize(window, &fbW, &fbH);
    glfwGetWindowSize(window, &winW, &winH);
    if (fbW <= 0 || fbH <= 0 || winW <= 0 || winH <= 0) return;
    double cx = 0.0, cy = 0.0;
    glfwGetCursorPos(window, &cx, &cy);
    const float mx = static_cast<float>(cx * fbW / winW), my = static_cast<float>(cy * fbH / winH);
    const bool down = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    const bool pressed = down && !pauseMouseWasDown;
    pauseMouseWasDown = down;
    const bool moved = cx != pauseLastMouseX || cy != pauseLastMouseY;
    pauseLastMouseX = cx;
    pauseLastMouseY = cy;

    const PauseLayout L = GetPauseLayout(fbW, fbH);
    const float trackX0 = L.x + PAUSE_TRACK_X * L.k, trackW = PAUSE_TRACK_W * L.k;
    auto sliderValue = [&](float x) {
        return (x - (trackX0 + trackW * PAUSE_FILL_BEGIN)) / (trackW * PAUSE_FILL_RANGE);
    };
    int hover = -1;
    for (int i = 0; i < 2; ++i) { // 막대 줄 (이름 글자부터 막대 끝까지)
        const float rowY = L.y + PAUSE_ROW_Y[i] * L.k;
        if (std::abs(my - rowY) < 34.0f * L.k && mx > L.x + 60.0f * L.k && mx < trackX0 + trackW + 20.0f * L.k) hover = i;
    }
    for (int i = 0; i < PAUSE_BUTTON_COUNT; ++i) {
        const float bx = L.x + (PAUSE_PANEL_W * 0.5f) * L.k, by = L.y + PAUSE_BUTTON_Y[i] * L.k;
        if (std::abs(mx - bx) < PAUSE_BUTTON_W * 0.5f * L.k && std::abs(my - by) < PAUSE_BUTTON_H * 0.5f * L.k) hover = PAUSE_RESUME + i;
    }
    if (moved && hover >= 0 && pauseDragging < 0) pauseSelected = hover;

    if (pressed && hover >= 0) {
        pauseSelected = hover;
        if (hover == PAUSE_MUSIC || hover == PAUSE_EFFECT) {
            if (mx >= trackX0 - 20.0f * L.k) pauseDragging = hover; // 막대를 누르면 그 자리로
        }
        else PressPauseItem(hover);
    }
    if (!down) pauseDragging = -1;
    if (pauseDragging >= 0) SetPauseVolume(pauseDragging, sliderValue(mx));
}

static void DrawPauseText(float centerX, float centerY, const std::u32string& text, const glm::vec4& color, float textScale) {
    AddText(centerX - TextWidth(text, textScale) * 0.5f, centerY - 8.0f * textScale, text, color, textScale);
}

void DrawPauseMenu(int width, int height, GLuint transformLoc) {
    if (!pauseOpen || width <= 0 || height <= 0) return;
    if (!pauseImagesLoaded) {
        for (int i = 0; i < 6; ++i) pauseTextures[i] = LoadHudImage(PAUSE_IMAGES[i]);
        pauseImagesLoaded = true;
    }
    const PauseLayout L = GetPauseLayout(width, height);
    const float k = L.k;
    const glm::vec4 white(0.92f, 0.95f, 1.0f, 1.0f), amber(1.0f, 0.82f, 0.45f, 1.0f), dim(0.70f, 0.76f, 0.86f, 1.0f);
    const float textScale = std::max(1.0f, 30.0f * k / 16.0f); // 글자 높이 약 30 (창 그림 기준)

    // 화면 픽셀 좌표로 그리기 (DrawHud와 같은 준비)
    const glm::mat4 ortho = glm::ortho(0.0f, (float)width, (float)height, 0.0f, -1.0f, 1.0f);
    GLint program = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glUniformMatrix4fv(glGetUniformLocation(program, "viewProjInv"), 1, GL_FALSE, glm::value_ptr(glm::inverse(ortho)));
    glUniform1f(glGetUniformLocation(program, "fogAmount"), 0.0f);
    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(ortho));
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // 1) 뒤 화면을 어둡게 + 고른 막대 줄 뒤에 은은한 빛
    std::swap(textVertices, pauseBackVertices);
    textVertices.clear();
    AddRect(0.0f, 0.0f, (float)width, (float)height, glm::vec4(0.0f, 0.02f, 0.06f, 0.6f));
    std::swap(textVertices, pauseBackVertices);
    DrawHudVertices(pauseBackVAO, pauseBackVBO, pauseBackVertices, true);

    // 2) 창 그림
    DrawHudImage(pauseTextures[PAUSE_PANEL], L.x, L.y, PAUSE_PANEL_W * k, PAUSE_PANEL_H * k, 1.0f, width, height);
    if (pauseSelected == PAUSE_MUSIC || pauseSelected == PAUSE_EFFECT) {
        std::swap(textVertices, pauseBackVertices);
        textVertices.clear();
        const float rowY = L.y + PAUSE_ROW_Y[pauseSelected] * k;
        AddRect(L.x + 140.0f * k, rowY - 30.0f * k, L.x + 920.0f * k, rowY + 30.0f * k, glm::vec4(1.0f, 0.70f, 0.18f, 0.10f));
        AddRect(L.x + 140.0f * k, rowY + 28.0f * k, L.x + 920.0f * k, rowY + 30.0f * k, glm::vec4(1.0f, 0.70f, 0.18f, 0.55f));
        std::swap(textVertices, pauseBackVertices);
        DrawHudVertices(pauseBackVAO, pauseBackVBO, pauseBackVertices, true);
    }

    // 3) 막대 2개 + 버튼 3개
    for (int i = 0; i < 2; ++i) {
        const float rowY = L.y + PAUSE_ROW_Y[i] * k;
        const float x0 = L.x + PAUSE_TRACK_X * k, w = PAUSE_TRACK_W * k, h = PAUSE_TRACK_H * k;
        const float fill = PAUSE_FILL_BEGIN + PAUSE_FILL_RANGE * PauseVolume(i); // 그림 너비 중 채울 비율
        DrawHudImage(pauseTextures[PAUSE_TRACK], x0, rowY - h * 0.5f, w, h, 1.0f, width, height);
        DrawHudImage(pauseTextures[PAUSE_FILL], x0, rowY - h * 0.5f, w * fill, h, 1.0f, width, height, glm::vec4(0.0f, 0.0f, fill, 1.0f));
        DrawHudImage(pauseTextures[PAUSE_KNOB], x0 + w * fill - PAUSE_KNOB_W * 0.5f * k, rowY - PAUSE_KNOB_H * 0.5f * k,
            PAUSE_KNOB_W * k, PAUSE_KNOB_H * k, 1.0f, width, height);
    }
    for (int i = 0; i < PAUSE_BUTTON_COUNT; ++i) {
        const bool on = pauseSelected == PAUSE_RESUME + i;
        const float bx = L.x + (PAUSE_PANEL_W - PAUSE_BUTTON_W) * 0.5f * k, by = L.y + PAUSE_BUTTON_Y[i] * k - PAUSE_BUTTON_H * 0.5f * k;
        DrawHudImage(pauseTextures[on ? PAUSE_BUTTON_ON : PAUSE_BUTTON], bx, by, PAUSE_BUTTON_W * k, PAUSE_BUTTON_H * k, 1.0f, width, height);
    }

    // 4) 글자 (그림 위에)
    std::swap(textVertices, pauseTextVertices);
    textVertices.clear();
    const std::u32string labels[2] = { U"배경음악", U"효과음" };
    for (int i = 0; i < 2; ++i) {
        const float rowY = L.y + PAUSE_ROW_Y[i] * k;
        AddText(L.x + PAUSE_LABEL_X * k, rowY - 8.0f * textScale, labels[i], pauseSelected == i ? amber : white, textScale);
        DrawPauseText(L.x + PAUSE_PERCENT_X * k, rowY, Number((int)std::lround(PauseVolume(i) * 100.0f)) + U"%", amber, textScale);
    }
    const std::u32string buttons[PAUSE_BUTTON_COUNT] = { U"계속하기", U"메뉴 화면으로", U"게임 종료" };
    for (int i = 0; i < PAUSE_BUTTON_COUNT; ++i)
        DrawPauseText(L.x + PAUSE_PANEL_W * 0.5f * k + 12.0f * k, L.y + PAUSE_BUTTON_Y[i] * k, buttons[i],
            pauseSelected == PAUSE_RESUME + i ? glm::vec4(1.0f, 0.95f, 0.85f, 1.0f) : white, textScale);
    const float hintScale = std::max(1.0f, textScale * 0.6f);
    DrawPauseText(width * 0.5f, L.y + PAUSE_PANEL_H * k + 24.0f * k,
        U"↑↓ 고르기   ←→ 소리 크기   Enter 누르기   ESC 닫기   (마우스도 됨)", dim, hintScale);
    std::swap(textVertices, pauseTextVertices);
    DrawHudVertices(pauseTextVAO, pauseTextVBO, pauseTextVertices, true);

    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}
