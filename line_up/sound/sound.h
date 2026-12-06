#pragma once

enum class ItemType;
enum class PassengerMood;


inline constexpr float SOUND_MASTER_VOLUME = 0.9f;  // 전체
inline constexpr float SOUND_ENGINE_VOLUME = 0.55f; // 비행 엔진 (최고 속도일 때)
inline constexpr float SOUND_RAIN_VOLUME = 0.6f;    // 빗소리 (비 구간 한가운데)
inline constexpr float SOUND_EFFECT_VOLUME = 0.9f;  // 나머지 효과음
inline constexpr float SOUND_VOICE_VOLUME = 0.8f;   // 승객 목소리
inline constexpr float SOUND_SCORE_TICK_VOLUME = 0.35f; // 점수판 숫자 올라가는 똑똑 소리 (자주 나서 작게)
inline constexpr float SOUND_MUSIC_LEVEL = 0.6f;    // 배경음악 자체 크기 (설정 창 막대와 곱해짐)
inline constexpr float SOUND_DEFAULT_MUSIC_VOLUME = 0.6f;  // ESC 설정 창 배경음악 막대 처음 값 (0 ~ 1)
inline constexpr float SOUND_DEFAULT_EFFECT_VOLUME = 1.0f; // ESC 설정 창 효과음 막대 처음 값 (0 ~ 1, 엔진·빗소리 포함)

void InitSound();                               // 창을 만든 뒤 한 번 (main.cpp). 실패해도 게임은 소리 없이 그대로 됨
void ShutdownSound();                           // 프로그램 끝날 때
void UpdateSound(float deltaTime, bool spaceHeld); // 매 프레임 (main.cpp): 엔진·빗소리 크기, 내구도·추락 확인
void ResetSound();                              // 메뉴로 돌아갈 때: 소리 끄고 다음 판 준비 (main.cpp ReturnToTitle)

void PlayPassengerBoardSound(int passengerIndex);  // 승객이 문으로 들어갈 때 (HUD/hud.cpp UpdateBoarding)
void PlayPassengerMoodSound(PassengerMood mood);   // 승객이 문에서 나올 때 (HUD/hud.cpp UpdateBoarding)
void PlayItemPickupSound();                        // 황금 구름에서 아이템을 얻었을 때 (HUD/hud.cpp PickUpItem)
void PlayItemUseSound(ItemType type);              // 아이템을 썼을 때 (HUD/hud.cpp UseItemSlot)
void PlayThunderSound(float distance);


enum class ScoreSound { Tick, Row, Total, Stamp, FanfareHigh, FanfareMid, Fail };
void PlayScoreSound(ScoreSound sound);

// ESC 설정 창 (HUD/hud.cpp): 0 ~ 1
void SetMusicVolume(float volume);   // 배경음악
void SetEffectVolume(float volume);  // 효과음 (엔진·빗소리·천둥·승객 소리 등 나머지 전부)
float GetMusicVolume();
float GetEffectVolume();             // 번개가 쳤을 때, 비행기와의 거리 (obstacle.cpp UpdateLightning)
