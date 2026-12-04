#include "hud.h"
#include "hud_font.h"   // 화면 글자용 비트맵 글꼴 (한글 포함, tools/make_hud_font.py로 생성)
#include "airplane.h"
#include "camera.h"   // 1인칭이면 오른쪽 아래 미니 화면을 피해서 내구도 바를 그림
#include "obstacle.h" // 안개가 시작되는 위치 (RAIN_START_Z - RAIN_FOG_BEFORE)
#include "stb_image.h" // 내구도 이미지 로드 (구현부는 title.cpp에 있음)
#include "airport.h"  // 도착 공항 위치 (황금 구름을 도착 공항 앞까지 깔기)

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

// 이 파일의 한글 글자(U"...")가 깨지지 않으려면 "UTF-8 (BOM 있음)"으로 저장돼 있어야 함.
// (BOM이 없으면 Visual Studio가 CP949로 읽어서 글자 코드가 달라짐 → 아래에서 컴파일 오류로 알려 줌)
static_assert(U"한"[0] == 0xD55C, "HUD/hud.cpp를 UTF-8 (BOM 있음) 인코딩으로 저장해 주세요 (파일 > 다른 이름으로 저장 > 인코딩하여 저장)");

// 셰이더 정점 형식 (map.cpp와 같음): 위치, 색(a = 불투명도), 법선((0,0,0)이면 조명 없이 색 그대로)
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

// ==================== 아이템 이름 (이미지 넣기 전 테스트용 글자) ====================
static std::u32string ItemName(ItemType type) {
    switch (type) {
    case ItemType::EyeBoost:      return U"눈뽕";
    case ItemType::Shield:        return U"보호막";
    case ItemType::LightningRod:  return U"피뢰침";
    case ItemType::RocketBooster: return U"로켓 부스터";
    default:                      return U"-";
    }
}

// ==================== 상태 ====================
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

// 눈뽕 야간 시야: 밤일수록(dayAmount가 0에 가까울수록) 주변광과 달빛을 밝은 값 쪽으로 끌어올림
// → 땅, 공항, 구름, 비행기가 낮처럼 환하게 보임. 낮에는 night = 0이라 아무 변화 없음
// (하늘 배경인 스카이박스는 그대로 별이 뜬 밤하늘)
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
    if (IsAirplaneCrashing()) return;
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
}

// ==================== 황금 구름 ====================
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
static const float PICKUP_MARGIN = 5.0f; // 구름 가장자리에서 이만큼 밖까지 닿아도 통과로 침 (비행기 크기)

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

    // 1) 안개 구간에 들어가기 전에 눈뽕 1개, 보호막 1개를 반드시 얻을 수 있게:
    //    안개 시작(z 1600) 전에 황금 구름 2개를 두고, 두 구름의 아이템을 눈뽕·보호막으로 고정 (순서는 무작위)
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
    // 모양은 하나만 만들어 두고 위치만 옮겨서 그림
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

// 비행기가 황금 구름 덩어리(타원체) 안에 들어왔는지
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
        // 인벤토리가 가득 차면 구름은 그대로 남겨 둠 (아이템을 쓰고 다시 지나가면 얻을 수 있음)
        if (messageTime <= 0.0f) ShowMessage(U"인벤토리가 가득 참 (1~5키로 사용)");
        return;
    }
    std::uniform_int_distribution<int> pick(1, 4); // ItemType 1 ~ 4 중 하나
    const ItemType type = cloud.fixedItem != ItemType::None ? cloud.fixedItem : static_cast<ItemType>(pick(itemRandom));
    inventory[empty] = type;
    cloud.collected = true;
    // 왼쪽 위에 아이템 이미지와 획득 문구 표시 (DrawHud)
    pickupItem = type;
    pickupSlot = empty;
    pickupTime = PICKUP_DURATION;
}

void DrawGoldenClouds(const glm::mat4& viewProj, GLuint transformLoc) {
    if (goldVAO == 0) return;
    glBindVertexArray(goldVAO);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (const GoldenCloud& cloud : goldenClouds) {
        if (cloud.collected) continue;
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

// ==================== 보호막 유리 구 ====================
// 비행기를 중심으로 한 구. 유리처럼 보이게:
//  - 정면(구 가운데)은 거의 투명하고 가장자리로 갈수록 진해짐 (프레넬 효과: 유리를 비스듬히 보면 더 많이 반사됨)
//  - 왼쪽 위에 하얀 반짝임 (반사광)
//  - 안쪽 면(뒤쪽 벽)을 먼저, 바깥 면(앞쪽 벽)을 나중에 그려서 두께 있는 유리 구슬처럼
// 렉 방지: 색은 "카메라가 +Z 쪽에서 본다"고 가정하고 처음 한 번만 계산해 VBO에 넣어 둠.
//          그릴 때는 구의 +Z가 카메라를 향하도록 돌리기만 함 (매 프레임 정점 계산·업로드 없음)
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

// ==================== 탑승 연출 (타이틀 Enter 다음, 게임 시작 전) ====================
// 비행기(활주로 위, 기수 +Z)의 오른쪽(+X, 터미널 쪽) 앞문에 탑승 계단을 대고,
// 승객들이 +X 쪽에서 한 줄로 걸어와 계단을 올라 문으로 들어감. 들어간 승객은 안 보임.
// 크기: 게임 1칸 = 2.5 m (airplane.h METERS_PER_UNIT) → 사람 키 약 1.7 m = 0.68칸
static const int   PASSENGER_COUNT = 10;
static const float PASSENGER_SPACING = 0.95f;   // 줄 선 간격 (칸)
static const float PASSENGER_FIRST_X = 4.2f;    // 맨 앞 승객이 처음 서 있는 x (계단 아래 = DOOR_STAIR_BOTTOM_X 조금 바깥)
static const float PASSENGER_WALK_SPEED = 1.15f; // 걷는 속도 (칸/초, 약 2.9 m/s)
static const float BOARDING_DONE_MESSAGE_TIME = 3.0f; // 모두 탄 뒤 안내 문구를 보여 주는 시간 (초)
// 문, 계단 위치 (비행기 기준 좌표: 비행기 중심 x, 바닥 y, z = 비행기 z + DOOR_LOCAL_Z)
// 비행기 모델(길이 15)의 동체 옆면 x = 0.875, 바닥 0.6 ~ 지붕 2.35
static const float DOOR_LOCAL_Z = 4.5f;         // 앞문 (기수 쪽)
static const float DOOR_SIDE_X = 0.88f;         // 동체 오른쪽 면
static const float DOOR_SILL_Y = 0.85f;         // 문턱 높이 (= 계단 꼭대기)
static const float DOOR_HEIGHT = 0.95f;
static const float DOOR_WIDTH = 0.45f;
static const float STAIR_TOP_X = 1.05f;         // 계단 꼭대기 발판 끝
static const float STAIR_BOTTOM_X = 3.05f;      // 계단이 땅에 닿는 곳
static const int   STAIR_STEPS = 6;

enum class BoardingPhase { Walking, Message, Done };
static BoardingPhase boardingPhase = BoardingPhase::Walking;
static float boardingTime = 0.0f;   // 걷기 시작한 뒤 지난 시간
static float boardingMessageTime = 0.0f; // 안내 문구 남은 시간
static glm::mat4 boardingViewProj(1.0f); // 말풍선 위치 계산용 (DrawPassengers에서 저장)
static glm::vec3 boardingOrigin(0.0f);   // 연출 시작 때 비행기 위치 (바닥 기준)

struct Passenger {
    glm::vec4 shirt, pants, skin, hair;
    float height;  // 키 배율
    float phase;   // 걸음 위상 시작값
};
static std::vector<Passenger> passengers;
static GLuint passengerVAO = 0, passengerVBO = 0;

bool IsBoardingActive() { return boardingPhase != BoardingPhase::Done; }

// 승객 i의 x (비행기 중심 기준). DOOR_SIDE_X보다 작아지면 탑승 완료
static float PassengerX(int i) {
    return PASSENGER_FIRST_X + i * PASSENGER_SPACING - PASSENGER_WALK_SPEED * boardingTime;
}
static bool PassengerBoarded(int i) { return PassengerX(i) <= DOOR_SIDE_X + 0.05f; }

// 발 높이: 땅 → 계단(계단 한 칸씩 올라감) → 문턱
static float PassengerFootY(float x) {
    if (x >= STAIR_BOTTOM_X) return 0.0f;
    if (x <= STAIR_TOP_X) return DOOR_SILL_Y;
    const float k = (STAIR_BOTTOM_X - x) / (STAIR_BOTTOM_X - STAIR_TOP_X); // 0 → 1
    const float step = std::floor(k * STAIR_STEPS + 0.5f) / STAIR_STEPS;  // 계단 한 칸 높이씩
    return DOOR_SILL_Y * glm::mix(k, step, 0.6f);
}

static glm::vec3 PassengerFeet(int i) {
    const float x = PassengerX(i);
    return boardingOrigin + glm::vec3(x, PassengerFootY(x), DOOR_LOCAL_Z);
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
        passengers.push_back(p);
    }
}

void UpdateBoarding(float deltaTime) {
    if (boardingPhase == BoardingPhase::Done) return;
    if (boardingTime == 0.0f) { // 처음 한 번: 비행기가 서 있는 곳 기준으로 계단·줄 위치를 정함
        boardingOrigin = GetAirplanePosition();
        boardingOrigin.y = GROUND_Y;
    }
    boardingTime += deltaTime;
    if (boardingPhase == BoardingPhase::Walking) {
        if (PassengerBoarded(PASSENGER_COUNT - 1)) { // 마지막 승객까지 탑승
            boardingPhase = BoardingPhase::Message;
            boardingMessageTime = BOARDING_DONE_MESSAGE_TIME;
        }
    }
    else {
        boardingMessageTime -= deltaTime;
        if (boardingMessageTime <= 0.0f) boardingPhase = BoardingPhase::Done; // 게임 시작
    }
}

// 비행기 오른쪽 앞에서 계단과 줄 선 승객을 바라봄 (비행기 앞부분도 보이게)
glm::mat4 GetBoardingViewMatrix() {
    const glm::vec3 base = boardingTime > 0.0f ? boardingOrigin : glm::vec3(GetAirplanePosition().x, GROUND_Y, GetAirplanePosition().z);
    const glm::vec3 target = base + glm::vec3(3.2f, 0.9f, DOOR_LOCAL_Z - 0.6f);
    const glm::vec3 eye = base + glm::vec3(9.5f, 3.0f, DOOR_LOCAL_Z + 9.0f);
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
    const glm::vec3 base = boardingTime > 0.0f ? boardingOrigin : glm::vec3(GetAirplanePosition().x, GROUND_Y, GetAirplanePosition().z);
    glBindVertexArray(passengerVAO);
    const glm::mat4 world(1.0f);

    // --- 열린 앞문 (동체 옆면의 어두운 구멍) ---
    const glm::vec3 door = base + glm::vec3(DOOR_SIDE_X, DOOR_SILL_Y + DOOR_HEIGHT * 0.5f, DOOR_LOCAL_Z);
    DrawPassengerBox(viewProj, transformLoc, world, door, glm::vec3(0.04f, DOOR_HEIGHT, DOOR_WIDTH), glm::vec4(0.12f, 0.12f, 0.15f, 1.0f));

    // --- 탑승 계단 (흰 계단 + 회색 난간, 아래에 받침 차) ---
    const glm::vec4 stairColor(0.92f, 0.92f, 0.90f, 1.0f), railColor(0.55f, 0.57f, 0.60f, 1.0f), truckColor(0.95f, 0.75f, 0.15f, 1.0f);
    const float run = (STAIR_BOTTOM_X - STAIR_TOP_X) / STAIR_STEPS;
    for (int s = 0; s < STAIR_STEPS; ++s) {
        const float top = DOOR_SILL_Y * (STAIR_STEPS - s) / STAIR_STEPS;        // 이 계단 윗면 높이
        const float x = STAIR_TOP_X + run * (s + 0.5f);
        DrawPassengerBox(viewProj, transformLoc, world, base + glm::vec3(x, top - 0.03f, DOOR_LOCAL_Z), glm::vec3(run, 0.06f, 0.6f), stairColor);
    }
    DrawPassengerBox(viewProj, transformLoc, world, base + glm::vec3((DOOR_SIDE_X + STAIR_TOP_X) * 0.5f + 0.02f, DOOR_SILL_Y - 0.03f, DOOR_LOCAL_Z),
        glm::vec3(STAIR_TOP_X - DOOR_SIDE_X + 0.04f, 0.06f, 0.6f), stairColor); // 꼭대기 발판
    {   // 양옆 비스듬한 난간
        const glm::vec3 lo(STAIR_BOTTOM_X, 0.45f, 0.0f), hi(STAIR_TOP_X, DOOR_SILL_Y + 0.45f, 0.0f);
        const float len = glm::length(hi - lo);
        const float angle = std::atan2(hi.y - lo.y, hi.x - lo.x);
        for (int side = -1; side <= 1; side += 2) {
            glm::mat4 rail = glm::translate(world, base + (lo + hi) * 0.5f + glm::vec3(0.0f, 0.0f, DOOR_LOCAL_Z + side * 0.3f));
            rail = glm::rotate(rail, angle, glm::vec3(0.0f, 0.0f, 1.0f));
            DrawPassengerBox(viewProj, transformLoc, rail, glm::vec3(0.0f), glm::vec3(len, 0.04f, 0.04f), railColor);
            for (int k = 0; k <= 2; ++k) { // 난간 기둥
                const glm::vec3 p = glm::mix(lo, hi, k / 2.0f);
                const float footY = PassengerFootY(p.x);
                DrawPassengerBox(viewProj, transformLoc, world, base + glm::vec3(p.x, (footY + p.y) * 0.5f, DOOR_LOCAL_Z + side * 0.3f),
                    glm::vec3(0.04f, p.y - footY, 0.04f), railColor);
            }
        }
        // 계단 아래 노란 받침 (계단 차)
        DrawPassengerBox(viewProj, transformLoc, world, base + glm::vec3((STAIR_TOP_X + STAIR_BOTTOM_X) * 0.5f + 0.3f, 0.12f, DOOR_LOCAL_Z),
            glm::vec3(STAIR_BOTTOM_X - STAIR_TOP_X + 0.6f, 0.24f, 0.7f), truckColor);
    }

    // --- 승객: 다리 2, 몸통, 팔 2, 머리, 머리카락. -X 쪽(비행기 문)을 보고 걸음 ---
    for (int i = 0; i < PASSENGER_COUNT; ++i) {
        if (PassengerBoarded(i)) continue;
        const Passenger& p = passengers[i];
        const float x = PassengerX(i);
        const glm::vec3 feet = base + glm::vec3(x, PassengerFootY(x), DOOR_LOCAL_Z);
        const float walk = p.phase + (PASSENGER_FIRST_X + i * PASSENGER_SPACING - x) * 9.0f; // 걸은 거리만큼 다리를 흔듦
        const float swing = 0.6f * std::sin(walk);
        const float h = p.height;
        glm::mat4 body = glm::translate(world, feet + glm::vec3(0.0f, 0.015f * std::abs(std::sin(walk)), 0.0f));
        body = glm::rotate(body, -glm::half_pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f)); // 모델 +Z(앞) → 월드 -X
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

// ==================== 매 프레임 ====================
void InitItems() {
    InitGoldenClouds();
}

void ResetItems() {
    for (ItemType& item : inventory) item = ItemType::None;
    eyeBoostTime = shieldTime = lightningRodTime = rocketBoostTime = 0.0f;
    eyeBoostBlend = rocketBoostBlend = shieldBlend = 0.0f;
    messageTime = pickupTime = 0.0f;
    for (float& c : hitCooldown) c = 0.0f;
    PlaceGoldenClouds();
    boardingPhase = BoardingPhase::Walking; // 메뉴에서 다시 시작하면 승객 탑승부터
    boardingTime = boardingMessageTime = 0.0f;
}

void UpdateItems(float deltaTime) {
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

    // 켜고 끌 때 약 0.5초 동안 서서히 바뀜
    const float t = 1.0f - std::exp(-6.0f * deltaTime);
    eyeBoostBlend += ((IsEyeBoostActive() ? 1.0f : 0.0f) - eyeBoostBlend) * t;
    rocketBoostBlend += ((IsRocketBoostActive() ? 1.0f : 0.0f) - rocketBoostBlend) * t;
    shieldBlend += ((IsShieldActive() ? 1.0f : 0.0f) - shieldBlend) * t;
}

// ==================== 화면 글자 (HUD) ====================
// 글자 한 개 = 비트맵(가로 8 또는 16, 세로 16 픽셀). 칠해진 픽셀을 가로로 이어서 사각형으로 그림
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

// (x, y) = 글자 왼쪽 위 (화면 픽셀, 위가 0). 읽기 쉽게 오른쪽 아래로 검은 그림자를 먼저 깔고 그림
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

// ==================== 아이템 이미지 (16 x 16 픽셀 그림) ====================
// 글자 하나가 픽셀 하나. '.' = 투명, 나머지 글자는 IconColor()의 색
static const char* const ICON_EYE[16] = { // 눈뽕: 반짝이는 눈
    "................",
    ".......Y........",
    "..Y....Y....Y...",
    "...Y.......Y....",
    "................",
    "....OOOOOOOO....",
    "..OOWWWWWWWWOO..",
    ".OWWWWBBBBWWWWO.",
    "OWWWWBBKKBBWWWWO",
    "OWWWWBBKKBBWWWWO",
    ".OWWWWBBBBWWWWO.",
    "..OOWWWWWWWWOO..",
    "....OOOOOOOO....",
    "...Y.......Y....",
    "..Y....Y....Y...",
    ".......Y........",
};
static const char* const ICON_SHIELD[16] = { // 보호막: 파란 방패
    "................",
    "..OOOOOOOOOOOO..",
    "..OLLBBBBBBBBO..",
    "..OLBBBBBBBBBO..",
    "..OLBBBBWWBBBO..",
    "..OLBBBBWWBBBO..",
    "..OBBBWWWWWWBO..",
    "..OBBBWWWWWWBO..",
    "..OBBBBBWWBBBO..",
    "..OBBBBBWWBBBO..",
    "...OBBBBBBBBO...",
    "...OBBBBBBBBO...",
    "....OBBBBBBO....",
    ".....OBBBBO.....",
    "......OBBO......",
    ".......OO.......",
};
static const char* const ICON_ROD[16] = { // 피뢰침: 구리 공 + 막대 + 번개
    ".......CC.......",
    "......CHCC......",
    "......CCCC......",
    ".......CC.......",
    ".......SS.....Y.",
    ".......SS....YY.",
    ".......SS...YY..",
    ".......SS..YYYY.",
    ".......SS....YY.",
    ".......SS...YY..",
    ".......SS...Y...",
    ".......SS.......",
    ".......SS.......",
    ".....DDDDDD.....",
    "....DDDDDDDD....",
    "................",
};
static const char* const ICON_ROCKET[16] = { // 로켓 부스터: 불꽃을 뿜는 로켓
    ".......RR.......",
    "......RRRR......",
    "......WWWW......",
    ".....WWWWWW.....",
    ".....WWBBWW.....",
    ".....WBLBBW.....",
    ".....WWBBWW.....",
    ".....WWWWWW.....",
    ".....WWWWWW.....",
    "....RWWWWWWR....",
    "...RRWWWWWWRR...",
    "...RR.WWWW.RR...",
    ".......FF.......",
    "......FYYF......",
    ".......YY.......",
    ".......Y........",
};

static glm::vec4 IconColor(char c) {
    switch (c) {
    case 'Y': return { 1.00f, 0.90f, 0.25f, 1.0f }; // 노랑 (빛, 번개, 불꽃 끝)
    case 'O': return { 0.10f, 0.12f, 0.20f, 1.0f }; // 진한 테두리
    case 'W': return { 0.96f, 0.97f, 1.00f, 1.0f }; // 흰색
    case 'B': return { 0.20f, 0.50f, 0.95f, 1.0f }; // 파랑
    case 'L': return { 0.62f, 0.85f, 1.00f, 1.0f }; // 밝은 하늘색 (반사광)
    case 'K': return { 0.05f, 0.05f, 0.08f, 1.0f }; // 검정 (눈동자)
    case 'C': return { 0.90f, 0.55f, 0.20f, 1.0f }; // 구리색
    case 'H': return { 1.00f, 0.85f, 0.60f, 1.0f }; // 구리 반짝임
    case 'S': return { 0.72f, 0.74f, 0.78f, 1.0f }; // 은색 막대
    case 'D': return { 0.40f, 0.42f, 0.48f, 1.0f }; // 어두운 회색 받침
    case 'R': return { 0.90f, 0.18f, 0.15f, 1.0f }; // 빨강
    case 'F': return { 1.00f, 0.45f, 0.10f, 1.0f }; // 주황 불꽃
    default:  return { 0.0f, 0.0f, 0.0f, 0.0f };
    }
}

static const char* const* ItemIcon(ItemType type) {
    switch (type) {
    case ItemType::EyeBoost:      return ICON_EYE;
    case ItemType::Shield:        return ICON_SHIELD;
    case ItemType::LightningRod:  return ICON_ROD;
    case ItemType::RocketBooster: return ICON_ROCKET;
    default:                      return nullptr;
    }
}

// (x, y) = 그림 왼쪽 위, pixel = 그림 한 픽셀의 화면 크기
static void AddIcon(float x, float y, ItemType type, float pixel, float alpha) {
    const char* const* icon = ItemIcon(type);
    if (!icon) return;
    for (int row = 0; row < 16; ++row)
        for (int col = 0; col < 16; ++col) {
            glm::vec4 c = IconColor(icon[row][col]);
            if (c.a <= 0.0f) continue;
            c.a *= alpha;
            AddRect(x + col * pixel, y + row * pixel, x + (col + 1) * pixel, y + (row + 1) * pixel, c);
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

// ==================== 탑승 연출 화면 글자: 말풍선 + 웃는 얼굴, 안내 문구 ====================
// 웃는 얼굴 10 x 9 픽셀 ('o' 테두리, 'y' 노랑, 'b' 눈·입, '.' 투명)
static const char* const SMILEY[9] = {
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

// 말풍선 (아래 가운데 꼬리 끝 = (tipX, tipY)), p = 픽셀 하나 크기
static void AddSpeechBubble(float tipX, float tipY, float p, float alpha) {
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
    // 웃는 얼굴
    const float fx = x0 + 2 * p, fy = y0 + 2 * p;
    for (int row = 0; row < 9; ++row)
        for (int col = 0; col < 10; ++col) {
            const char c = SMILEY[row][col];
            if (c == '.') continue;
            const glm::vec4 color = c == 'o' ? glm::vec4(0.85f, 0.55f, 0.05f, alpha)
                : c == 'b' ? glm::vec4(0.20f, 0.12f, 0.05f, alpha) : glm::vec4(1.0f, 0.85f, 0.15f, alpha);
            AddRect(fx + col * p, fy + row * p, fx + (col + 1) * p, fy + (row + 1) * p, color);
        }
}

static void AddBoardingOverlay(int width, int height, float scale) {
    // 승객마다 머리 위에 말풍선 (탑승하면 사라짐)
    for (int i = PASSENGER_COUNT - 1; i >= 0; --i) { // 먼 승객부터 → 가까운 말풍선이 위에
        if (boardingPhase != BoardingPhase::Walking || PassengerBoarded(i)) continue;
        const glm::vec3 head = PassengerFeet(i) + glm::vec3(0.0f, 0.82f * passengers[i].height, 0.0f);
        const glm::vec4 clip = boardingViewProj * glm::vec4(head, 1.0f);
        if (clip.w <= 0.0f) continue;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if (std::abs(ndc.x) > 1.2f || std::abs(ndc.y) > 1.2f) continue;
        const float sx = (ndc.x * 0.5f + 0.5f) * width, sy = (0.5f - ndc.y * 0.5f) * height;
        const float p = std::floor(glm::clamp(36.0f / clip.w, 1.0f, 2.5f) * scale); // 멀면 작게
        const float bob = std::sin(boardingTime * 4.0f + i * 1.3f) * 2.0f * scale;   // 살짝 둥실둥실
        AddSpeechBubble(sx, sy + bob, std::max(1.0f, p), 1.0f);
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

// ==================== 계기판: 오른쪽 가운데 속도(km/h)·고도(ft) ====================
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
static std::vector<HudVertex> overlayVertices, gaugeVertices;
static GLuint overlayVAO = 0, overlayVBO = 0, gaugeVAO = 0, gaugeVBO = 0;

// ==================== 내구도 바 (화면 아래쪽에 길게) ====================
// durability_sheet.png (512 x 1056): 세로로 11장. 맨 위 = 10칸 가득, 한 장 내려갈 때마다 한 칸씩 줄어 맨 아래 = 0칸
static const char* const DURABILITY_IMAGE = "durability_sheet.png";
static const int DURABILITY_FRAMES = MAX_DURABILITY + 1;
static GLuint durabilityProgram = 0, durabilityVAO = 0, durabilityTexture = 0;
static const float BAR_SRC_W = 512.0f, BAR_SRC_H = 96.0f; // 그림 한 장의 크기 (픽셀)

static void InitDurabilityBar() {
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
out vec4 FragColor;
void main() { FragColor = texture(uTex, vUV); }
)";
    durabilityProgram = glCreateProgram();
    const GLenum types[2] = { GL_VERTEX_SHADER, GL_FRAGMENT_SHADER };
    const char* sources[2] = { vs, fs };
    for (int i = 0; i < 2; ++i) {
        const GLuint shader = glCreateShader(types[i]);
        glShaderSource(shader, 1, &sources[i], nullptr);
        glCompileShader(shader);
        glAttachShader(durabilityProgram, shader);
        glDeleteShader(shader);
    }
    glLinkProgram(durabilityProgram);
    glGenVertexArrays(1, &durabilityVAO); // 정점은 셰이더가 gl_VertexID로 만들어서 버퍼가 필요 없음

    int w = 0, h = 0, ch = 0;
    stbi_set_flip_vertically_on_load(false);
    unsigned char* data = stbi_load(DURABILITY_IMAGE, &w, &h, &ch, 4);
    if (!data) {
        std::cerr << DURABILITY_IMAGE << ": " << stbi_failure_reason() << std::endl;
        return;
    }
    glGenTextures(1, &durabilityTexture);
    glBindTexture(GL_TEXTURE_2D, durabilityTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    stbi_image_free(data);
}

static void DrawDurabilityBar(int width, int height, float scale) {
    GLint previous = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    glActiveTexture(GL_TEXTURE0);
    if (durabilityProgram == 0) InitDurabilityBar();
    if (durabilityTexture == 0) return; // 이미지를 못 읽음

    // 화면 아래쪽 왼쪽 끝 ~ 오른쪽 끝. 1인칭에서는 오른쪽 아래 미니 화면(viewport.cpp, 화면의 30%) 앞까지만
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
    glUseProgram(durabilityProgram);
    const GLint rectLoc = glGetUniformLocation(durabilityProgram, "uRect"), uvLoc = glGetUniformLocation(durabilityProgram, "uUV");
    glUniform1i(glGetUniformLocation(durabilityProgram, "uTex"), 0);
    glBindTexture(GL_TEXTURE_2D, durabilityTexture);
    glBindVertexArray(durabilityVAO);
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

    // --- 왼쪽 위: 인벤토리 1~5칸 + 사용 중인 효과 ---
    std::vector<std::pair<std::u32string, glm::vec4>> lines;
    lines.push_back({ U"아이템 (1~5키로 사용)", gold });
    for (int i = 0; i < INVENTORY_SLOTS; ++i)
        lines.push_back({ U"[" + std::u32string(1, U'1' + i) + U"] " + ItemName(inventory[i]),
            inventory[i] == ItemType::None ? gray : white });
    std::vector<std::pair<std::u32string, glm::vec4>> active;
    if (IsEyeBoostActive())     active.push_back({ ItemName(ItemType::EyeBoost) + U" " + Seconds(eyeBoostTime) + U" (안개·밤에도 잘 보임)", green });
    if (IsShieldActive())       active.push_back({ ItemName(ItemType::Shield) + U" " + Seconds(shieldTime) + U" (충돌 " + Number(shieldBlockedCount) + U"번 막음)", green });
    if (IsLightningRodActive()) active.push_back({ ItemName(ItemType::LightningRod) + U" " + Seconds(lightningRodTime) + U" (낙뢰 피함)", green });
    if (IsRocketBoostActive())  active.push_back({ ItemName(ItemType::RocketBooster) + U" " + Seconds(rocketBoostTime) + U" (속도 " + OneDecimal(ROCKET_BOOST_MULTIPLIER) + U"배)", green });
    if (!active.empty()) {
        lines.push_back({ U"", white });
        lines.push_back({ U"사용 중", gold });
        lines.insert(lines.end(), active.begin(), active.end());
    }

    // 렉 방지: 보여 줄 내용(글자, 알림 투명도, 화면 크기)이 지난 프레임과 같으면 정점을 다시 만들지 않고 그대로 그림
    //          (남은 시간은 0.1초 단위라 1초에 10번 정도만 다시 만듦)
    static std::u32string lastKey;
    std::u32string key = Number(width) + U"x" + Number(height) + U"|" + messageText + U"|"
        + Number(messageTime > 0.0f ? (int)(std::min(1.0f, messageTime / 0.5f) * 20.0f) : -1);
    for (const auto& l : lines) key += U"|" + l.first;
    // 획득 카드는 나타나고 사라질 때 움직이므로 1/60초 단위로 다시 만듦 (보이는 3초 동안만)
    key += U"|" + Number(pickupTime > 0.0f ? (int)(pickupTime * 60.0f) : -1);
    const bool changed = key != lastKey;
    lastKey = key;
    if (changed) {
        textVertices.clear();
        // 반투명 검은 판 (글자가 하늘·구름 위에서도 잘 보이게)
        float panelW = 0.0f;
        for (const auto& l : lines) panelW = std::max(panelW, TextWidth(l.first, scale));
        AddRect(left - 8 * scale, top - 6 * scale, left + panelW + 8 * scale, top + line * lines.size() + 4 * scale,
            glm::vec4(0.0f, 0.0f, 0.0f, 0.45f));
        for (size_t i = 0; i < lines.size(); ++i)
            AddText(left, top + line * i, lines[i].first, lines[i].second, scale);

        // --- 왼쪽 위(인벤토리 아래): 아이템 획득 카드 = 아이템 이미지 + "아이템 획득!" ---
        //     처음 0.25초 동안 왼쪽에서 미끄러져 들어오고, 마지막 0.5초 동안 흐려지며 사라짐
        if (pickupTime > 0.0f && pickupItem != ItemType::None) {
            const float shown = PICKUP_DURATION - pickupTime;
            const float slide = 1.0f - glm::smoothstep(0.0f, 0.25f, shown);
            const float alpha = std::min(1.0f, pickupTime / 0.5f);
            const float pixel = 3.0f * scale;            // 이미지 한 픽셀 = 3배 (16 x 16 → 48 x 48)
            const float iconSize = 16.0f * pixel;
            const float big = scale * 1.5f;
            const std::u32string title = U"아이템 획득!";
            const std::u32string detail = ItemName(pickupItem) + U" (" + std::u32string(1, U'1' + pickupSlot) + U"번 칸, " + std::u32string(1, U'1' + pickupSlot) + U"키로 사용)";
            const float textW = std::max(TextWidth(title, big), TextWidth(detail, scale));
            const float cardW = 8 * scale + iconSize + 10 * scale + textW + 10 * scale;
            const float cardH = iconSize + 12 * scale;
            const float x = left - 8 * scale - slide * (cardW + left);
            const float y = top + line * lines.size() + 12 * scale;
            AddRect(x - 2 * scale, y - 2 * scale, x + cardW + 2 * scale, y + cardH + 2 * scale, glm::vec4(1.0f, 0.82f, 0.2f, 0.9f * alpha)); // 금색 테두리
            AddRect(x, y, x + cardW, y + cardH, glm::vec4(0.05f, 0.06f, 0.10f, 0.85f * alpha));
            AddIcon(x + 8 * scale, y + 6 * scale, pickupItem, pixel, alpha);
            const float tx = x + 8 * scale + iconSize + 10 * scale;
            AddText(tx, y + 8 * scale, title, glm::vec4(1.0f, 0.88f, 0.3f, alpha), big);
            AddText(tx, y + 8 * scale + 26 * scale, detail, glm::vec4(1.0f, 1.0f, 1.0f, alpha), scale);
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

    beginDraw();
    DrawHudVertices(textVAO, textVBO, textVertices, changed);
    DrawHudVertices(gaugeVAO, gaugeVBO, gaugeVertices, gaugeChanged);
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
