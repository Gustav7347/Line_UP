#pragma once
#include <GL/glew.h>
#include <GL/glfw3.h>
#include <glm/glm.hpp>

// 셰이더, 카메라, 장면 그리기 담당
void InitShader();                 // glsl 파일 읽어서 셰이더 프로그램 생성
void DrawScene();                  // 매 프레임 장면 그리기
void key_callback(GLFWwindow* window, int key, int scancode, int action, int mods);
void DrawWorld(const glm::mat4& viewProj, GLuint transformLoc, bool showSky = true);


inline constexpr float SPEED_FEEL_START_KMH = 400.0f;  // 이 속도부터 연출이 시작됨
inline constexpr float SPEED_FEEL_FULL_KMH = 1200.0f;  // 이 속도에서 연출이 가장 셈 (부스터 제외)
inline constexpr float BOOST_FEEL_FULL_KMH = 3000.0f;  // 이 속도에서 부스터 연출이 가장 셈
inline constexpr float SPEED_FOV_DEG = 10.0f;          // 시야각이 넓어지는 정도 (도). 넓을수록 빨라 보임
inline constexpr float BOOST_FOV_DEG = 8.0f;           // 부스터 때 더 넓어지는 정도 (도)
inline constexpr float SPEED_SHAKE_DEG = 0.12f;        // 화면 떨림 크기 (도). 0이면 떨림 없음
inline constexpr float BOOST_SHAKE_DEG = 0.25f;        // 부스터 때 더해지는 떨림 (도)
inline constexpr int   SPEED_LINE_COUNT = 70;          // 화면 가장자리로 스쳐 지나가는 바람 줄 수
inline constexpr float SPEED_LINE_ALPHA = 0.5f;        // 바람 줄 밝기 (0 ~ 1)
inline constexpr float VAPOR_TRAIL_ALPHA = 0.6f;       // 날개 끝 하얀 비행운 진하기 (0이면 없음)
inline constexpr float VAPOR_TRAIL_TIME = 1.2f;        // 비행운이 남는 시간 (초) = 길이

void UpdateSpeedEffects(float deltaTime); // 비행 중·추락 중에 매 프레임 (main.cpp)
float GetSpeedFeel();                     // 0 ~ 1 (부드럽게 바뀜)
float GetBoostFeel();                     // 0 ~ 1
float GetSpeedShakeTime();                // 떨림 계산용 시간
