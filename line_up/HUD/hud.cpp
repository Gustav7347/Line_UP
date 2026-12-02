#include "hud.h"
#include "hud_font.h"   // 화면 글자용 비트맵 글꼴 (한글 포함, tools/make_hud_font.py로 생성)
#include "airplane.h"
#include "obstacle.h" // 안개가 시작되는 위치 (RAIN_START_Z - RAIN_FOG_BEFORE)
#include "airport.h"  // 도착 공항 위치 (황금 구름을 도착 공항 앞까지 깔기)

#include <algorithm>
#include <cmath>
#include <cstddef>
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

void OnHailHitAirplane() {
    // 내구도는 아직 없음. 내구도가 생기면 보호막이 꺼져 있을 때만 내구도를 줄이면 됨
    if (IsShieldActive()) ++shieldBlockedCount;
}

void UseItemSlot(int slot) {
    if (slot < 0 || slot >= INVENTORY_SLOTS) return;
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

static void InitGoldenClouds() {
    // 매 판(실행할 때마다) 다른 배치. 가로·높이는 비행 범위 안 무작위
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

// ==================== 매 프레임 ====================
void InitItems() {
    InitGoldenClouds();
}

void UpdateItems(float deltaTime) {
    const glm::vec3 plane = GetAirplanePosition();
    for (GoldenCloud& cloud : goldenClouds)
        if (!cloud.collected && PlaneInsideGoldenCloud(cloud, plane)) PickUpItem(cloud);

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

    // --- 왼쪽 위: 인벤토리 1~5칸 + 사용 중인 효과 ---
    std::vector<std::pair<std::u32string, glm::vec4>> lines;
    lines.push_back({ U"아이템 (1~5키로 사용)", gold });
    for (int i = 0; i < INVENTORY_SLOTS; ++i)
        lines.push_back({ U"[" + std::u32string(1, U'1' + i) + U"] " + ItemName(inventory[i]),
            inventory[i] == ItemType::None ? gray : white });
    std::vector<std::pair<std::u32string, glm::vec4>> active;
    if (IsEyeBoostActive())     active.push_back({ ItemName(ItemType::EyeBoost) + U" " + Seconds(eyeBoostTime) + U" (안개·밤에도 잘 보임)", green });
    if (IsShieldActive())       active.push_back({ ItemName(ItemType::Shield) + U" " + Seconds(shieldTime) + U" (우박 " + Number(shieldBlockedCount) + U"개 막음)", green });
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

    // 화면 픽셀 좌표 (왼쪽 위 0,0) 그대로 그림. 깊이 검사 없이 맨 위에 덮음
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
    glBindVertexArray(textVAO);
    glBindBuffer(GL_ARRAY_BUFFER, textVBO);
    if (changed)
        glBufferData(GL_ARRAY_BUFFER, textVertices.size() * sizeof(HudVertex), textVertices.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)textVertices.size());
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}
