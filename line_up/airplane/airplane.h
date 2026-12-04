#pragma once
#include <GL/glew.h>
#include <glm/glm.hpp>

// 비행기 관련 함수
void InitAirplane();                                            // VAO/VBO 생성
void DrawAirplane(const glm::mat4& viewProj, GLuint transformLoc); // 그리기
void UpdateAirplane(float deltaTime, bool ascend, bool descend,
    bool turnLeft, bool turnRight, bool rollLeft, bool rollRight,
    bool accelerate, bool brake);
glm::vec3 GetAirplanePosition();
glm::vec3 GetAirplaneForward();
glm::vec3 GetAirplaneUp();
float GetAirplanePitch(); // W/S 기울기 (도, + = 기수 들림)

// ===== 계기판용 단위 (HUD 오른쪽 가운데 속도·고도) =====
// 비행기 모델 길이 15 = 실제 여객기(A320 정도) 37.5 m → 게임 1칸 = 2.5 m
inline constexpr float METERS_PER_UNIT = 2.5f;
inline constexpr float TAKEOFF_SPEED_KMH = 400.0f; // 이 속도(km/h) 이상이어야 땅에서 떠오를 수 있음
// 고도는 하늘 구역이 낮아서(구름 높이 y 약 150) 따로 늘려서 계산: 구름 가운데 높이 y 150 = 11,500 ft
// → 구름 사이를 날면(y 130 ~ 170) 실제 여객기처럼 10,000 ~ 13,000 ft로 표시됨
inline constexpr float FEET_PER_UNIT = 11500.0f / 150.0f;
float GetAirplaneSpeedKmh();     // 지금 속도 (km/h, 로켓 부스터 포함)
float GetAirplaneAltitudeFeet(); // 땅(활주로)에서의 높이 (ft)
bool IsAirplaneOnGround();       // 바퀴가 땅에 닿아 있으면 true

// ===== 내구도와 추락 =====
// 우박·새·낙뢰에 맞으면 내구도가 줄고 (HUD/hud.cpp OnAirplaneHit), 0이 되면 조종이 안 되고 추락함
inline constexpr int MAX_DURABILITY = 10; // durability_sheet.png의 칸 수와 같음
int GetAirplaneDurability();
void DamageAirplane(int amount);
bool IsAirplaneCrashing();                // 내구도가 0이 되어 추락 중이거나 땅에 부딪힌 뒤
void UpdateAirplaneCrash(float deltaTime); // 추락 중에는 UpdateAirplane 대신 호출
float GetCrashTime();                     // 추락을 시작한 뒤 지난 시간 (초)
bool IsCrashFinished();                   // 땅에 떨어지고 잠시 지남 → 메뉴 화면으로 돌아갈 때
void ResetAirplane();                     // 출발 공항 활주로에서 새로 시작
