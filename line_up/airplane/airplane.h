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


inline constexpr float METERS_PER_UNIT = 2.5f;
inline constexpr float TAKEOFF_SPEED_KMH = 400.0f; // 이 속도(km/h) 이상이어야 땅에서 떠오를 수 있음
inline constexpr float FEET_PER_UNIT = 11500.0f / 150.0f;
float GetAirplaneSpeedKmh();     // 지금 속도 (km/h, 로켓 부스터 포함)
float GetAirplaneAltitudeFeet(); // 땅(활주로)에서의 높이 (ft)
bool IsAirplaneOnGround();       // 바퀴가 땅에 닿아 있으면 true


inline constexpr int MAX_DURABILITY = 10; // durability_sheet.png의 칸 수와 같음
int GetAirplaneDurability();
void DamageAirplane(int amount);
bool IsAirplaneCrashing();                // 내구도가 0이 되어 추락 중이거나 땅에 부딪힌 뒤
void UpdateAirplaneCrash(float deltaTime); // 추락 중에는 UpdateAirplane 대신 호출
float GetCrashTime();                     // 추락을 시작한 뒤 지난 시간 (초)
bool IsCrashFinished();                   // 땅에 떨어지고 잠시 지남 → 메뉴 화면으로 돌아갈 때
void ResetAirplane();                     // 출발 공항 활주로에서 새로 시작
