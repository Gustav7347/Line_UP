#pragma once
#include <GL/glew.h>
#include <glm/glm.hpp>
#include "map.h" // SkyLighting

// ===== 황금 구름 + 아이템 + 화면 글자(HUD) =====
// 맵 곳곳에 떠 있는 노란 황금 구름을 비행기가 통과하면 아이템 4종 중 하나를 무작위로 얻음.
// 얻은 아이템은 인벤토리 1~5칸에 들어가고, 키보드 1~5를 누르면 그 칸의 아이템을 사용.
// 황금 구름에서 아이템을 얻으면 왼쪽 위(인벤토리 아래)에 아이템 이미지와 "아이템 획득!" 문구가 잠깐 뜸 (hud.cpp ICON_*)
//
//  눈뽕        : 일정 시간 동안 안개 속에서도 맵이 보임 (GetItemFogScale, obstacle.cpp GetRainFogAmount에서 곱함)
//                밤에는 맵이 낮처럼 아주 밝게 보임 (ApplyEyeBoostLighting, render.cpp DrawScene). 낮(안개 밖)에는 변화 없음
//  보호막      : 일정 시간 동안 우박이나 새에 맞아도 내구도가 줄지 않음 (막은 수를 표시)
//                사용 중에는 비행기 전체가 반투명한 유리 구슬에 둘러싸여 보임 (DrawShieldBubble)
//  피뢰침      : 일정 시간 동안 날개 양 끝에 피뢰침이 생기고, 낙뢰 구간 번개가 피뢰침으로 쳐서 피해 없음 (obstacle.cpp IsLightningRodActive)
//  로켓 부스터 : 일정 시간 동안 비행기가 매우 빨라짐 (GetRocketSpeedMultiplier)

enum class ItemType { None = 0, EyeBoost, Shield, LightningRod, RocketBooster };

inline constexpr int   INVENTORY_SLOTS = 5;
inline constexpr int   GOLDEN_CLOUD_COUNT = 20;          // 황금 구름 수 (예전 12). 안개 구간 전에 2개(눈뽕·보호막 고정), 나머지는 그 뒤 ~ 도착 공항 500 앞까지 고르게 (아이템 무작위)
inline constexpr float EYE_BOOST_DURATION = 15.0f;       // 눈뽕 지속 시간 (초)
inline constexpr float EYE_BOOST_FOG_SCALE = 0.05f;      // 눈뽕 사용 중 안개 짙기 배율 (0 = 안개 없음, 1 = 그대로). 거의 다 걷힘
inline constexpr float SHIELD_DURATION = 10.0f;          // 보호막 지속 시간 (초)
inline constexpr float SHIELD_BUBBLE_RADIUS = 10.5f;     // 보호막 유리 구 반지름 (비행기 길이·날개 폭 15를 다 감쌈)
inline constexpr float LIGHTNING_ROD_DURATION = 15.0f;   // 피뢰침 지속 시간 (초)
inline constexpr float ROCKET_BOOST_DURATION = 5.0f;     // 로켓 부스터 지속 시간 (초)
inline constexpr float ROCKET_BOOST_MULTIPLIER = 2.5f;   // 로켓 부스터 사용 중 속도 배율

void InitItems();                     // 황금 구름 VAO, 글자 VAO 생성 (InitMap 다음에 한 번)
void UpdateItems(float deltaTime);    // 황금 구름 통과 검사, 아이템 남은 시간 (main 루프에서 매 프레임)
void UseItemSlot(int slot);           // 인벤토리 slot(0~4)의 아이템 사용 (1~5키)

void DrawGoldenClouds(const glm::mat4& viewProj, GLuint transformLoc); // 반투명 구름 바로 전에
void DrawHud(int width, int height, GLuint transformLoc);              // 화면을 다 그린 뒤 맨 마지막에
void DrawShieldBubble(const glm::mat4& viewProj, GLuint transformLoc); // 보호막 유리 구 (반투명 구름 다음에)

// 지금 켜져 있는 아이템 효과 (다른 파일에서 읽기만)
bool IsEyeBoostActive();
bool IsShieldActive();
bool IsLightningRodActive();          // 낙뢰 구간이 생기면 여기서 확인해서 낙뢰를 무시하면 됨
bool IsRocketBoostActive();
float GetItemFogScale();              // 안개에 곱할 값 (평소 1, 눈뽕 사용 중 EYE_BOOST_FOG_SCALE)
SkyLighting ApplyEyeBoostLighting(SkyLighting sky); // 눈뽕 사용 중 밤이면 주변광·달빛을 낮처럼 밝게 (낮에는 그대로 돌려줌)
float GetRocketSpeedMultiplier();     // 비행 속도에 곱할 값 (평소 1, 부스터 사용 중 ROCKET_BOOST_MULTIPLIER)

// 비행기가 맞았을 때 (obstacle.cpp에서 호출): 아이템으로 막지 못하면 내구도가 줄어듦
enum class AirplaneHit { Hail, Bird, Lightning };
inline constexpr int HAIL_DAMAGE = 1, BIRD_DAMAGE = 1, LIGHTNING_DAMAGE = 2; // 줄어드는 내구도 칸 수 (전체 10칸)
inline constexpr float HIT_COOLDOWN = 0.5f; // 같은 것에 연달아 맞아도 이 시간(초) 안에는 한 번만 줄어듦
void OnAirplaneHit(AirplaneHit hit);
void ResetItems();                    // 새 판: 인벤토리·효과·황금 구름·탑승 연출을 처음 상태로

// ===== 탑승 연출: 타이틀에서 Enter를 누른 뒤, 게임이 시작되기 전 =====
// 승객들이 줄지어 걸어와 계단을 올라 비행기 앞문으로 탐. 탈 때까지 머리 위에 웃는 얼굴 말풍선.
// 모두 타면 "안전하게 목적지까지 도착하십시오!" 문구가 뜬 뒤 게임(조종)이 시작됨
bool IsBoardingActive();                  // 탑승 연출 중이면 true (이때는 비행기 조종·날씨 업데이트를 안 함, main.cpp)
void UpdateBoarding(float deltaTime);     // 승객 걷기, 탑승, 문구 시간 (main 루프)
glm::mat4 GetBoardingViewMatrix();        // 탑승 연출 동안 쓰는 카메라 (비행기 오른쪽 앞에서 계단 쪽을 봄, render.cpp)
void DrawPassengers(const glm::mat4& viewProj, GLuint transformLoc); // 승객 + 탑승 계단 + 열린 문 (render.cpp DrawWorld)
