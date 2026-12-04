#pragma once
#include <GL/glew.h>
#include <glm/glm.hpp>

// ===== 날씨 장애물: 비 구간 + 먹구름/우박 구간 + 새 떼 구간 + 낙뢰 구간 =====
// z    0 ~ 2000 : 출발 공항 → 하얀 구름 (안개는 z 1600부터 짙어지기 시작)
// z 2000 ~ 3300 : 비가 내림 (빗줄기만, 충돌 없음). 안개
// z 3300 ~ 4800 : 구름이 먹구름으로 바뀌고 (map.cpp) 우박이 쏟아짐. 비와 안개도 계속
//                 우박은 먹구름 안에서 생겨 떨어지고, 비행기에 맞으면 두 조각으로 갈라지며 퍼지다가 사라짐
//                 안 맞은 우박은 바닥까지 떨어진 뒤 사라짐
// z 4800 ~ 5300 : 평범한 하얀 구름 (쉬어 가는 구간)
// z 5300 ~ 6800 : 새 떼 구간. 앞쪽에서 새 떼가 날아와 비행기 쪽으로 덮침
//                 새는 날아오기 시작할 때 비행기가 있던 곳을 바라보고 일직선으로 날아감 (따라오지 않음)
// z 6800 ~ 7300 : 평범한 하얀 구름
// z 7300 ~ 8500 : 낙뢰 구간. 구름이 먹구름으로 바뀌고 (map.cpp) 구름에서 번개가 아래로 내리침
//                 비도 내리고 안개도 낌 (비 구간과 같은 안개)
// z 8500 ~ 9800 : 하얀 구름 → 도착 공항 (airport.h DEST_AIRPORT_POS z = 9800)
inline constexpr float RAIN_START_Z = 2000.0f;
inline constexpr float RAIN_END_Z = 3300.0f;
inline constexpr float HAIL_START_Z = 3300.0f;
inline constexpr float HAIL_END_Z = 4800.0f;
inline constexpr float BIRD_START_Z = 5300.0f;
inline constexpr float BIRD_END_Z = 6800.0f;
inline constexpr float LIGHTNING_START_Z = 7300.0f; // 예전 6200
inline constexpr float LIGHTNING_END_Z = 8500.0f;   // 예전 7400

// ===== 비 오는 곳 안개 (비 구간, 우박 구간, 낙뢰 구간) =====
// 비 오는 구간에 들어가기 RAIN_FOG_BEFORE 앞부터 안개가 점점 짙어져서, 구간 안에서는 안개가 가득 참.
// 구간을 지나면 RAIN_FOG_AFTER 동안 다시 걷힘
inline constexpr float RAIN_FOG_BEFORE = 400.0f; // 예전 250
inline constexpr float RAIN_FOG_AFTER = 300.0f;  // 예전 200
inline constexpr float RAIN_FOG_DISTANCE = 200.0f; // 이 거리에서 물체가 약 63% 안개에 가려짐 (작을수록 짙은 안개). 예전 160
float GetRainFogAmount();   // 0 = 안개 없음, 1 = 가득 (비행기 위치 기준)
glm::vec3 GetFogColor();    // 안개 색 (낮에는 밝은 회색, 밤에는 어두운 남회색)

void InitWeather();                  // 빗줄기/우박 VAO 생성 (InitMap 다음에 한 번)
void UpdateWeather(float deltaTime); // 파티클 이동, 생성, 충돌 (main 루프에서 매 프레임)
void ResetWeather();                 // 새 판: 떠 있는 우박·번개·새를 지우고 깜짝 새 떼 위치를 다시 정함
void DrawWeather(const glm::mat4& viewProj, GLuint transformLoc); // 불투명한 물체 다음, 구름 전에 (새 떼도 여기서 그림)
void DrawLightning(const glm::mat4& viewProj, GLuint transformLoc); // 번개 (구름 다음에, 빛이 더해지게)
float GetLightningFlash(); // 번개가 칠 때 주변이 번쩍 밝아지는 정도 (0 = 없음, 1 = 가장 밝음)
