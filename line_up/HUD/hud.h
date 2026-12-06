#pragma once
#include <GL/glew.h>
#include <glm/glm.hpp>
#include "map.h" // SkyLighting

enum class ItemType { None = 0, EyeBoost, Shield, LightningRod, RocketBooster };

inline constexpr int   INVENTORY_SLOTS = 5;
inline constexpr int   GOLDEN_CLOUD_COUNT = 60;          // 황금 구름 수 (12-06 비행 길이 3배라 20 → 60). 안개 구간 전에 2개(눈뽕·보호막 고정), 나머지는 그 뒤 ~ 도착 공항 500 앞까지 고르게 (아이템 무작위)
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
float GetElapsedPlayTime();           // 게임 진행 시간 (초, 화면 위쪽 가운데). 조종 시작부터 추락·도착까지, 메뉴로 돌아가면 0

void DrawGoldenClouds(const glm::mat4& viewProj, GLuint transformLoc); // 반투명 구름 바로 전에
void DrawHud(int width, int height, GLuint transformLoc);              // 화면을 다 그린 뒤 맨 마지막에
void DrawCockpitOverlay(int width, int height);                        // 1인칭: 조종석 계기판 + 좌우 키에 따라 돌아가는 핸들 (render.cpp DrawScene, 세상을 그린 바로 뒤)
void DrawShieldBubble(const glm::mat4& viewProj, GLuint transformLoc); // 보호막 유리 구 (반투명 구름 다음에)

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


bool IsBoardingActive();                  // 탑승 연출 중이면 true (이때는 비행기 조종·날씨 업데이트를 안 함, main.cpp)
void UpdateBoarding(float deltaTime);     // 승객 걷기, 탑승, 문구 시간 (main 루프)
glm::mat4 GetBoardingViewMatrix();        // 탑승 연출 동안 쓰는 카메라 (비행기 오른쪽 앞에서 계단 쪽을 봄, render.cpp)
void DrawPassengers(const glm::mat4& viewProj, GLuint transformLoc); // 승객 + 탑승 계단 + 열린 문 (render.cpp DrawWorld)


enum class PassengerMood { Happy, Neutral, Angry };
struct PassengerFeedback { int happy = 0, neutral = 0, angry = 0; };
PassengerFeedback GetPassengerFeedback(); // 얼굴별 승객 수 (점수용). 내리기 시작할 때 정해지고, 다음 판 탑승이 시작되면 0으로
void UpdateArrival(float deltaTime);      // 도착해서 멈췄는지 확인하고 연출 시작 (조종 중에 매 프레임, main.cpp)
bool IsDeplaning();                       // 내리는 중 (이때 IsBoardingActive도 true)
bool IsDeplaningFinished();               // 다 내리고 점수판까지 닫음


// 100점 만점 = 승객 기분 + 비행기 내구도 + 비행 시간 + 무사 도착 보너스 (아래 네 값의 합이 100)
inline constexpr int SCORE_PASSENGER = 40;        // 모두 웃으면 만점 (웃음 1, 보통 0.5, 화남 0)
inline constexpr int SCORE_AIRCRAFT = 40;         // 내구도가 가득이면 만점
inline constexpr int SCORE_TIME = 10;             // 빨리 도착할수록 높음
inline constexpr int SCORE_ARRIVAL = 10;          // 도착하면 항상
inline constexpr float SCORE_FAST_TIME = 270.0f;  // 이 시간(초) 안에 도착하면 비행 시간 만점 (최고 속도로 곧장 가면 약 4분 6초, 12-06 비행 길이 3배)
inline constexpr float SCORE_SLOW_TIME = 540.0f;  // 이 시간(초) 이상 걸리면 비행 시간 0점 (그 사이는 고르게 줄어듦)
enum class FlightGrade { F, C, B, A, S, SS, SSS }; // 49 이하 F, 50~ C, 60~ B, 70~ A, 80~ S, 88~ SS, 95~ SSS
struct FlightScore { float passenger = 0.0f, aircraft = 0.0f, time = 0.0f, total = 0.0f; FlightGrade grade = FlightGrade::F; };
FlightScore GetFlightScore();             // 마지막으로 도착했을 때의 점수 (100점 만점). 점수판에는 총점 x 1000으로 보임
void CloseScoreboard();                   // Enter: 등급까지 나온 뒤면 점수판을 닫음 (render.cpp key_callback)


struct GLFWwindow;
bool IsPauseMenuOpen();
void OpenPauseMenu();
void ClosePauseMenu();
void PauseMenuHandleKey(int key);           // 설정 창이 열려 있을 때 키 (render.cpp key_callback)
void UpdatePauseMenu(GLFWwindow* window);    // 마우스 (main 루프에서 매 프레임)
bool TakeReturnToMenuRequest();              // "메뉴 화면으로"를 눌렀으면 한 번 true (main.cpp가 메뉴로 돌아감)
bool TakeQuitGameRequest();                  // "게임 종료"를 눌렀으면 한 번 true (main.cpp가 창을 닫음)
void DrawPauseMenu(int width, int height, GLuint transformLoc); // 화면 맨 위에 (render.cpp DrawScene 끝)
