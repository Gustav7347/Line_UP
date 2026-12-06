#pragma once
#include <GL/glew.h>
#include <glm/glm.hpp>

inline constexpr float RAIN_START_Z = 6000.0f;   
inline constexpr float RAIN_END_Z = 9900.0f;       
inline constexpr float HAIL_START_Z = 9900.0f;    
inline constexpr float HAIL_END_Z = 14400.0f;     
inline constexpr float BIRD_START_Z = 15900.0f;    
inline constexpr float BIRD_END_Z = 20400.0f;    
inline constexpr float LIGHTNING_START_Z = 21900.0f;
inline constexpr float LIGHTNING_END_Z = 25500.0f;


inline constexpr float RAIN_FOG_BEFORE = 400.0f;
inline constexpr float RAIN_FOG_AFTER = 300.0f; 
inline constexpr float RAIN_FOG_DISTANCE = 200.0f; 
float GetRainFogAmount();   
glm::vec3 GetFogColor();   

void InitWeather();                  // 빗줄기/우박 VAO 생성 (InitMap 다음에 한 번)
void UpdateWeather(float deltaTime); // 파티클 이동, 생성, 충돌 (main 루프에서 매 프레임)
void ResetWeather();                 // 새 판: 떠 있는 우박·번개·새를 지우고 깜짝 새 떼 위치를 다시 정함
void DrawWeather(const glm::mat4& viewProj, GLuint transformLoc); // 불투명한 물체 다음, 구름 전에 (새 떼도 여기서 그림)
void DrawLightning(const glm::mat4& viewProj, GLuint transformLoc); // 번개 (구름 다음에, 빛이 더해지게)
void DrawEngineFire(const glm::mat4& viewProj, GLuint transformLoc); // 내구도가 줄면 엔진에 붙는 불과 연기 (구름 다음에)
float GetLightningFlash(); // 번개가 칠 때 주변이 번쩍 밝아지는 정도 (0 = 없음, 1 = 가장 밝음)
