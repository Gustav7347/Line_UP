#pragma once
#include <GL/glew.h>
#include <glm/glm.hpp>
#include <vector>

inline constexpr float GROUND_Y = 0.0f;
inline constexpr float FLIGHT_HALF_WIDTH = 500.0f;
inline constexpr float RUNWAY_START_Z = 0.0f;
inline constexpr float DESTINATION_Z = 2000.0f;

inline const glm::vec3 CLOUD_REGION_MIN(-FLIGHT_HALF_WIDTH, 100.0f, RUNWAY_START_Z);
// 구름은 도착 공항(z = 9800, airport.h DEST_AIRPORT_POS)까지 깔아 둠
inline constexpr float CLOUD_END_Z = 9800.0f;
inline const glm::vec3 CLOUD_REGION_MAX(FLIGHT_HALF_WIDTH, 200.0f, CLOUD_END_Z);
// 구름 높이: 구름(250개)의 중심 높이를 이 범위 안에서 전부 다른 값으로 정함 (map.cpp AddClouds)
inline constexpr float CLOUD_LOWEST_Y = 85.0f;
inline constexpr float CLOUD_HIGHEST_Y = 280.0f;
inline constexpr float SKY_R = 0.5f, SKY_G = 0.7f, SKY_B = 0.9f;

// ===== 해와 달 (낮/밤 주기) =====
// 해와 달은 비행기를 중심으로 한 원 위에서 서로 정반대 자리에 붙어 같이 돈다.
// 해가 뜨면 달이 지고, 해가 지면 달이 뜸. 한 바퀴(해 뜸 → 해 짐 → 달 뜸 → 달 짐) = DAY_NIGHT_PERIOD초
inline constexpr float DAY_NIGHT_PERIOD = 90.0f;   // 게임 안에서 한 바퀴 도는 시간 (초): 낮 45초 + 밤 45초 (1분 30초)
inline constexpr float ORBIT_RADIUS = 2500.0f;     // 해/달까지 거리 (카메라 far 3200 안쪽)
inline constexpr float ORBIT_TILT_DEG = 66.0f;     // 궤도를 목적지(+Z) 쪽으로 눕혀서 앞쪽 하늘로 지나가게 (가장 높을 때 약 24도)
inline constexpr float START_PHASE = 1.0f / 12.0f; // 게임 시작 시각: 해가 막 떠서 30도쯤 올라온 아침

inline const glm::vec3 SUN_LIGHT_COLOR(1.0f, 0.95f, 0.82f);    // 한낮 햇빛 색
inline const glm::vec3 SUNSET_LIGHT_COLOR(1.0f, 0.55f, 0.30f); // 해 질 녘 햇빛 색 (주황)
inline const glm::vec3 MOON_LIGHT_COLOR(0.30f, 0.36f, 0.55f);  // 달빛: 햇빛보다 훨씬 약한 푸른빛

// 매 프레임 조명 상태 (셰이더 uniform으로 넘김)
struct SkyLighting {
    glm::vec3 lightDir;     // 물체 → 지금 떠 있는 광원(해 또는 달) 방향
    glm::vec3 lightColor;   // 그 광원의 빛 (세기 포함, 지평선 근처에서는 0에 가까움)
    glm::vec3 ambientUp;    // 위를 보는 면의 주변광
    glm::vec3 ambientDown;  // 아래를 보는 면의 주변광
    glm::vec3 skyColor;     // 배경(하늘) 색 (미니맵 배경)
    float dayAmount;        // 0 = 밤, 1 = 낮 (스카이박스에서 낮/밤 하늘을 섞는 비율)
    float duskAmount;       // 해가 지평선 근처일수록 1 (노을)
};

void UpdateDayNight(float deltaTime); // 시간 진행 (main 루프에서 매 프레임)
void ResetDayNight();                 // 시작 시각(아침)으로 되돌림
SkyLighting GetSkyLighting();
glm::vec3 GetSunDirection();          // 비행기 → 해 방향 (달은 그 반대)

// 먹구름 덩어리 하나 (타원체). 우박 구간 먹구름: 우박이 이 안에서 생겨서 떨어짐 (obstacle.cpp)
struct CloudPuff {
    glm::vec3 center;
    glm::vec3 size; // 반지름 (X, Y, Z)
};
const std::vector<CloudPuff>& GetDarkCloudPuffs();
// 낙뢰 구간 먹구름 덩어리. 번개가 이 구름 아래에서 내리침 (obstacle.cpp)
const std::vector<CloudPuff>& GetLightningCloudPuffs();
// z가 minZ ~ maxZ인 구름들 중 가장 높은 구름 꼭대기 높이 (비가 이 아래로만 내림, obstacle.cpp)
float GetHighestCloudTop(float minZ, float maxZ);

void InitMap();
void DrawMap(const glm::mat4& viewProj, GLuint transformLoc);
void DrawSkybox(const glm::mat4& viewProj);                      // 스카이박스 하늘 (맨 처음, 해와 달보다 먼저)
void DrawSky(const glm::mat4& viewProj, GLuint transformLoc);    // 해와 달 (스카이박스 다음)
void DrawClouds(const glm::mat4& viewProj, GLuint transformLoc); // 반투명 구름 (가장 마지막)
