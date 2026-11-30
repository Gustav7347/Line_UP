#pragma once
#include <GL/glew.h>
#include <glm/glm.hpp>

inline constexpr float GROUND_Y = 0.0f;
inline constexpr float FLIGHT_HALF_WIDTH = 500.0f;
inline constexpr float RUNWAY_START_Z = 0.0f;
inline constexpr float DESTINATION_Z = 2000.0f;

inline const glm::vec3 CLOUD_REGION_MIN(-FLIGHT_HALF_WIDTH, 100.0f, RUNWAY_START_Z);
// 구름은 도착 공항(z = 6000)까지 깔아 둠
inline constexpr float CLOUD_END_Z = 6000.0f;
inline const glm::vec3 CLOUD_REGION_MAX(FLIGHT_HALF_WIDTH, 200.0f, CLOUD_END_Z);
inline constexpr float SKY_R = 0.5f, SKY_G = 0.7f, SKY_B = 0.9f;

// ===== 해와 달 (낮/밤 주기) =====
// 해와 달은 비행기를 중심으로 한 원 위에서 서로 정반대 자리에 붙어 같이 돈다.
// 해가 뜨면 달이 지고, 해가 지면 달이 뜸. 한 바퀴(해 뜸 → 해 짐 → 달 뜸 → 달 짐) = DAY_NIGHT_PERIOD초
inline constexpr float DAY_NIGHT_PERIOD = 60.0f;   // 게임 안에서 한 바퀴 도는 시간 (초): 낮 30초 + 밤 30초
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
    glm::vec3 skyColor;     // 배경(하늘) 색
};

void UpdateDayNight(float deltaTime); // 시간 진행 (main 루프에서 매 프레임)
SkyLighting GetSkyLighting();
glm::vec3 GetSunDirection();          // 비행기 → 해 방향 (달은 그 반대)

void InitMap();
void DrawMap(const glm::mat4& viewProj, GLuint transformLoc);
void DrawSky(const glm::mat4& viewProj, GLuint transformLoc);    // 해와 달 (가장 먼저)
void DrawClouds(const glm::mat4& viewProj, GLuint transformLoc); // 반투명 구름 (가장 마지막)
