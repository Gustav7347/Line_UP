#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MINIAUDIO_IMPLEMENTATION

#ifdef _MSC_VER
#pragma warning(push, 0)
#pragma warning(disable : 4244 4267 6011 6262 6385 6386 6387 26451 26495 26819)
#endif
#include "miniaudio.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include "sound.h"
#include "hud.h"
#include "airplane.h"
#include "obstacle.h"
#include "title.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <vector>

static const float LOOP_PAD_SECONDS = 0.25f;
static const float ENGINE_LOOP_SECONDS = 4.0f;
static const float RAIN_LOOP_SECONDS = 6.0f;
static const float BGM_LOOP_SECONDS = 80.0f / 3.0f; // 72 BPM 8마디 (bgm_loop.mp3)

static const float ENGINE_START_LENGTH = 5.0f;  // engine_start.mp3 길이 (초). 끝날 무렵 비행 엔진 소리로 넘어감
static const float ENGINE_LOOP_FADE_IN_AT = 3.3f; // 시동 소리 시작 뒤 이 시간부터 비행 엔진 소리가 커지기 시작
static const float ENGINE_SPEED_FULL_KMH = 1200.0f; // 이 속도에서 엔진 소리가 가장 높고 큼
static const float ENGINE_BOOST_FULL_KMH = 3000.0f; // 로켓 부스터: 여기까지 더 높아짐
static const float RAIN_EDGE = 150.0f;            // 비 구간 경계에서 빗소리가 커지고 작아지는 거리
static const float THUNDER_HEAR_DISTANCE = 1600.0f; // 이보다 먼 번개는 아주 작게


static ma_engine audio;
static bool ready = false;

struct Clip {
    ma_sound sound{};
    bool ok = false;
};

enum ClipId {
    LAUGH_1, LAUGH_2,
    ENGINE_START, ITEM_PICKUP,
    ITEM_EYE, ITEM_SHIELD, ITEM_ROD, ITEM_ROCKET,
    DAMAGE, CRASH_FALL, CRASH_IMPACT, THUNDER, THUNDER_2,
    MOOD_NEUTRAL_1, MOOD_NEUTRAL_2, MOOD_ANGRY,
    SCORE_TICK, SCORE_ROW, SCORE_TOTAL, SCORE_STAMP, SCORE_FANFARE_HIGH, SCORE_FANFARE_MID, SCORE_FAIL,
    CLIP_COUNT
};
static const char* const CLIP_FILES[CLIP_COUNT] = {
    "sound/passenger_laugh_1.mp3", "sound/passenger_laugh_2.mp3",
    "sound/engine_start.mp3", "sound/item_pickup.mp3",
    "sound/item_eye.mp3", "sound/item_shield.mp3", "sound/item_rod.mp3", "sound/item_rocket.mp3",
    "sound/damage.mp3", "sound/crash_fall.mp3", "sound/crash_impact.mp3", "sound/thunder.mp3", "sound/thunder_2.mp3",
    "sound/passenger_neutral_1.mp3", "sound/passenger_neutral_2.mp3", "sound/passenger_angry.mp3",
    "sound/score_tick.mp3", "sound/score_row.mp3", "sound/score_total.mp3", "sound/score_stamp.mp3",
    "sound/score_fanfare_high.mp3", "sound/score_fanfare_mid.mp3", "sound/score_fail.mp3",
};
static Clip clips[CLIP_COUNT];
static Clip engineLoop, rainLoop, bgmLoop;

// 소리 묶음: ESC 설정 창의 "배경음악" / "효과음" 크기 (0 ~ 1)
static ma_sound_group musicGroup, effectGroup;
static float musicVolume = SOUND_DEFAULT_MUSIC_VOLUME, effectVolume = SOUND_DEFAULT_EFFECT_VOLUME;

// 지금 울리고 있는 효과음 (원본 Clip을 복사해서 재생 → 같은 소리가 여러 개 겹쳐도 됨)
struct Voice {
    ma_sound* sound;
    bool stopping;
};
static std::vector<Voice> voices;

static std::mt19937 soundRandom(std::random_device{}());
static float RandomRange(float a, float b) { return std::uniform_real_distribution<float>(a, b)(soundRandom); }

// 상태
static bool engineStarted = false;   // 이번 판에 스페이스바로 시동을 걸었는지
static float engineStartTime = 0.0f; // 시동 건 뒤 지난 시간
static float engineVolume = 0.0f, enginePitch = 1.0f, rainVolume = 0.0f;
static ma_sound* engineStartVoice = nullptr;
static ma_sound* crashFallVoice = nullptr;
static bool crashSoundPlayed = false, crashImpactPlayed = false;
static int lastDurability = MAX_DURABILITY;
static float lastCrashSpeed = 0.0f, lastCrashY = 0.0f;


static bool LoadClip(Clip& clip, const char* path, ma_sound_group* group = &effectGroup) {
    // MA_SOUND_FLAG_DECODE: 처음에 전부 풀어서 메모리에 둠 (짧은 소리라 가볍고, 복사 재생이 가능해짐)
    clip.ok = ma_sound_init_from_file(&audio, path, MA_SOUND_FLAG_DECODE, group, nullptr, &clip.sound) == MA_SUCCESS;
    if (!clip.ok) std::cerr << "[sound] 파일을 못 읽음: " << path << std::endl;
    return clip.ok;
}

static void LoadLoop(Clip& clip, const char* path, float loopSeconds, ma_sound_group* group = &effectGroup) {
    if (!LoadClip(clip, path, group)) return;
    ma_uint32 sampleRate = 0;
    ma_sound_get_data_format(&clip.sound, nullptr, nullptr, &sampleRate, nullptr, 0);
    const ma_uint64 begin = static_cast<ma_uint64>(LOOP_PAD_SECONDS * sampleRate);
    const ma_uint64 end = static_cast<ma_uint64>((LOOP_PAD_SECONDS + loopSeconds) * sampleRate);
    ma_data_source_set_loop_point_in_pcm_frames(ma_sound_get_data_source(&clip.sound), begin, end);
    ma_sound_seek_to_pcm_frame(&clip.sound, begin);
    ma_sound_set_looping(&clip.sound, MA_TRUE);
    ma_sound_set_volume(&clip.sound, 0.0f);
    ma_sound_start(&clip.sound); // 늘 돌아가고, 크기만 0 ~ 1로 바꿈
}

static ma_sound* Play(ClipId id, float volume, float pitch = 1.0f, ma_uint64 delayMs = 0) {
    if (!ready || !clips[id].ok) return nullptr;
    ma_sound* sound = new ma_sound;
    if (ma_sound_init_copy(&audio, &clips[id].sound, 0, &effectGroup, sound) != MA_SUCCESS) {
        delete sound;
        return nullptr;
    }
    ma_sound_set_volume(sound, volume);
    ma_sound_set_pitch(sound, pitch);
    if (delayMs > 0) ma_sound_set_start_time_in_milliseconds(sound, ma_engine_get_time_in_milliseconds(&audio) + delayMs);
    ma_sound_start(sound);
    voices.push_back({ sound, false });
    return sound;
}

// 살짝 줄어들며 멈춤 (뚝 끊기지 않게)
static void FadeOut(ma_sound*& sound, ma_uint64 ms) {
    if (!ready || sound == nullptr) return;
    for (Voice& v : voices) {
        if (v.sound != sound) continue;
        ma_sound_set_fade_in_milliseconds(sound, -1.0f, 0.0f, ms);
        ma_sound_set_stop_time_in_milliseconds(sound, ma_engine_get_time_in_milliseconds(&audio) + ms);
        v.stopping = true;
    }
    sound = nullptr;
}

static void CleanUpVoices(bool all) {
    for (size_t i = 0; i < voices.size();) {
        ma_sound* s = voices[i].sound;
        const bool finished = ma_sound_at_end(s) || (voices[i].stopping && !ma_sound_is_playing(s));
        if (all || finished) {
            if (s == engineStartVoice) engineStartVoice = nullptr;
            if (s == crashFallVoice) crashFallVoice = nullptr;
            ma_sound_uninit(s);
            delete s;
            voices[i] = voices.back();
            voices.pop_back();
        }
        else ++i;
    }
}


void InitSound() {
    ready = ma_engine_init(nullptr, &audio) == MA_SUCCESS;
    if (!ready) {
        std::cerr << "[sound] 오디오 장치를 열지 못함 (소리 없이 진행)" << std::endl;
        return;
    }
    ma_engine_set_volume(&audio, SOUND_MASTER_VOLUME);
    ma_sound_group_init(&audio, 0, nullptr, &musicGroup);
    ma_sound_group_init(&audio, 0, nullptr, &effectGroup);
    SetMusicVolume(musicVolume);
    SetEffectVolume(effectVolume);
    for (int i = 0; i < CLIP_COUNT; ++i) LoadClip(clips[i], CLIP_FILES[i]);
    LoadLoop(engineLoop, "sound/engine_loop.mp3", ENGINE_LOOP_SECONDS);
    LoadLoop(rainLoop, "sound/rain_loop.mp3", RAIN_LOOP_SECONDS);
    // 배경음악: 타이틀·비행·도착까지 계속 반복 (크기는 ESC 설정 창의 배경음악 막대로)
    LoadLoop(bgmLoop, "sound/bgm_loop.mp3", BGM_LOOP_SECONDS, &musicGroup);
    if (bgmLoop.ok) ma_sound_set_volume(&bgmLoop.sound, SOUND_MUSIC_LEVEL);
}

void ShutdownSound() {
    if (!ready) return;
    CleanUpVoices(true);
    for (Clip& c : clips) if (c.ok) ma_sound_uninit(&c.sound);
    if (engineLoop.ok) ma_sound_uninit(&engineLoop.sound);
    if (rainLoop.ok) ma_sound_uninit(&rainLoop.sound);
    if (bgmLoop.ok) ma_sound_uninit(&bgmLoop.sound);
    ma_sound_group_uninit(&musicGroup);
    ma_sound_group_uninit(&effectGroup);
    ma_engine_uninit(&audio);
    ready = false;
}

void ResetSound() {
    if (ready) CleanUpVoices(true);
    engineStartVoice = crashFallVoice = nullptr;
    engineStarted = false;
    engineStartTime = 0.0f;
    crashSoundPlayed = crashImpactPlayed = false;
    lastDurability = MAX_DURABILITY;
    lastCrashSpeed = lastCrashY = 0.0f;
}


static float RainAmount(float z) {
    auto zone = [z](float a, float b) {
        return std::min(std::clamp((z - (a - RAIN_EDGE)) / RAIN_EDGE, 0.0f, 1.0f),
                        std::clamp(((b + RAIN_EDGE) - z) / RAIN_EDGE, 0.0f, 1.0f));
    };
    return std::max(zone(RAIN_START_Z, HAIL_END_Z), zone(LIGHTNING_START_Z, LIGHTNING_END_Z));
}

static float Approach(float current, float target, float speed, float dt) {
    return current + (target - current) * (1.0f - std::exp(-speed * dt));
}

void UpdateSound(float deltaTime, bool spaceHeld) {
    if (!ready) return;
    CleanUpVoices(false);

    const bool title = IsTitleActive();
    const bool boarding = !title && IsBoardingActive();
    const bool crashing = !title && !boarding && IsAirplaneCrashing();
    const bool flying = !title && !boarding && !crashing;

    // ----- 2. 시동: 조종이 시작된 뒤 처음 스페이스바를 누르면 -----
    if (flying && !engineStarted && spaceHeld) {
        engineStarted = true;
        engineStartTime = 0.0f;
        engineStartVoice = Play(ENGINE_START, SOUND_EFFECT_VOLUME);
    }
    if (engineStarted) engineStartTime += deltaTime;

    // ----- 3. 비행 엔진: 속도가 빠를수록 높고 크게 -----
    const float speed = GetAirplaneSpeedKmh();
    const float s = std::clamp(speed / ENGINE_SPEED_FULL_KMH, 0.0f, 1.0f);
    const float boost = std::clamp((speed - ENGINE_SPEED_FULL_KMH) / (ENGINE_BOOST_FULL_KMH - ENGINE_SPEED_FULL_KMH), 0.0f, 1.0f);
    float targetVolume = 0.0f;
    float targetPitch = 0.8f + 0.45f * s + 0.35f * boost;
    if (engineStarted && flying) {
        const float fadeIn = std::clamp((engineStartTime - ENGINE_LOOP_FADE_IN_AT) / (ENGINE_START_LENGTH - ENGINE_LOOP_FADE_IN_AT), 0.0f, 1.0f);
        targetVolume = SOUND_ENGINE_VOLUME * (0.45f + 0.55f * s) * fadeIn;
    }
    if (crashing) targetPitch *= 0.6f; // 추락: 엔진이 꺼지며 낮아짐 (크기는 0으로)
    engineVolume = Approach(engineVolume, targetVolume, crashing ? 1.5f : 3.0f, deltaTime);
    enginePitch = Approach(enginePitch, targetPitch, 2.5f, deltaTime);
    if (engineLoop.ok) {
        ma_sound_set_volume(&engineLoop.sound, engineVolume);
        ma_sound_set_pitch(&engineLoop.sound, std::max(0.3f, enginePitch));
    }
    if (!flying && engineStartVoice != nullptr) FadeOut(engineStartVoice, 500); // 시동 중에 추락·도착하면

    // ----- 8. 빗소리 -----
    const float targetRain = (flying || crashing) ? RainAmount(GetAirplanePosition().z) * SOUND_RAIN_VOLUME : 0.0f;
    rainVolume = Approach(rainVolume, targetRain, 2.0f, deltaTime);
    if (rainLoop.ok) ma_sound_set_volume(&rainLoop.sound, rainVolume);

    // ----- 6. 내구도 감소 / 7. 추락 -----
    const int durability = GetAirplaneDurability();
    if (durability < lastDurability && durability > 0 && !title && !boarding)
        Play(DAMAGE, SOUND_EFFECT_VOLUME, RandomRange(0.92f, 1.08f));
    lastDurability = durability;

    if (crashing && !crashSoundPlayed) {
        crashSoundPlayed = true;
        Play(DAMAGE, SOUND_EFFECT_VOLUME); // 마지막으로 맞은 소리
        crashFallVoice = Play(CRASH_FALL, SOUND_EFFECT_VOLUME);
    }

    bool landed = false;
    if (crashing && deltaTime > 0.0f) {
        const float ratio = lastCrashSpeed > 1.0f ? speed / lastCrashSpeed : 1.0f;
        const float y = GetAirplanePosition().y;
        landed = (ratio < 1.0f - 0.9f * deltaTime && ratio > 1.0f - 4.0f * deltaTime)
            || (GetCrashTime() > 0.3f && lastCrashSpeed <= 1.0f && std::abs(lastCrashY - y) < 0.5f * deltaTime)
            || GetCrashTime() > 8.0f;
        lastCrashY = y;
    }
    lastCrashSpeed = crashing ? speed : 0.0f;
    if (crashing && !crashImpactPlayed && landed) {
        crashImpactPlayed = true;
        FadeOut(crashFallVoice, 300);
        Play(CRASH_IMPACT, 1.0f);
    }
}


// ESC 설정 창 (HUD/hud.cpp)
void SetMusicVolume(float volume) {
    musicVolume = std::clamp(volume, 0.0f, 1.0f);
    if (ready) ma_sound_group_set_volume(&musicGroup, musicVolume * musicVolume); // 귀에 고르게 들리게 제곱
}
void SetEffectVolume(float volume) {
    effectVolume = std::clamp(volume, 0.0f, 1.0f);
    if (ready) ma_sound_group_set_volume(&effectGroup, effectVolume * effectVolume);
}
float GetMusicVolume() { return musicVolume; }
float GetEffectVolume() { return effectVolume; }


void PlayPassengerBoardSound(int passengerIndex) {
    const ClipId laughs[2] = { LAUGH_1, LAUGH_2 };
    Play(laughs[passengerIndex % 2], SOUND_VOICE_VOLUME * RandomRange(0.75f, 1.0f), RandomRange(0.96f, 1.04f));
}

void PlayPassengerMoodSound(PassengerMood mood) {
    // 기분 좋음 = 탈 때와 같은 웃음 2개 중 하나, 보통 = 2개 중 하나, 화남 = 1개
    const bool pickFirst = RandomRange(0.0f, 1.0f) < 0.5f;
    ClipId id = MOOD_ANGRY;
    if (mood == PassengerMood::Happy) id = pickFirst ? LAUGH_1 : LAUGH_2;
    else if (mood == PassengerMood::Neutral) id = pickFirst ? MOOD_NEUTRAL_1 : MOOD_NEUTRAL_2;
    Play(id, SOUND_VOICE_VOLUME * RandomRange(0.8f, 1.0f), RandomRange(0.96f, 1.04f)); // 승객마다 목소리 높이를 아주 조금씩 다르게
}

void PlayItemPickupSound() {
    Play(ITEM_PICKUP, SOUND_EFFECT_VOLUME);
}

void PlayItemUseSound(ItemType type) {
    switch (type) {
    case ItemType::EyeBoost:      Play(ITEM_EYE, SOUND_EFFECT_VOLUME); break;
    case ItemType::Shield:        Play(ITEM_SHIELD, SOUND_EFFECT_VOLUME); break;
    case ItemType::LightningRod:  Play(ITEM_ROD, SOUND_EFFECT_VOLUME); break;
    case ItemType::RocketBooster: Play(ITEM_ROCKET, SOUND_EFFECT_VOLUME); break;
    default: break;
    }
}

void PlayScoreSound(ScoreSound sound) {
    switch (sound) {
    case ScoreSound::Tick:        Play(SCORE_TICK, SOUND_SCORE_TICK_VOLUME, RandomRange(0.97f, 1.03f)); break;
    case ScoreSound::Row:         Play(SCORE_ROW, SOUND_EFFECT_VOLUME * 0.8f); break;
    case ScoreSound::Total:       Play(SCORE_TOTAL, SOUND_EFFECT_VOLUME); break;
    case ScoreSound::Stamp:       Play(SCORE_STAMP, SOUND_EFFECT_VOLUME); break;
    case ScoreSound::FanfareHigh: Play(SCORE_FANFARE_HIGH, SOUND_EFFECT_VOLUME); break;
    case ScoreSound::FanfareMid:  Play(SCORE_FANFARE_MID, SOUND_EFFECT_VOLUME); break;
    case ScoreSound::Fail:        Play(SCORE_FAIL, SOUND_EFFECT_VOLUME); break;
    }
}

void PlayThunderSound(float distance) {
    // 가까울수록 크고 바로, 멀수록 작고 조금 늦게 (빛보다 소리가 늦게 옴)
    const float farRatio = std::clamp(distance / THUNDER_HEAR_DISTANCE, 0.0f, 1.0f);
    const float volume = SOUND_EFFECT_VOLUME * (1.0f - 0.75f * farRatio);
    const ma_uint64 delayMs = static_cast<ma_uint64>(farRatio * 1200.0f);
    // 실제 녹음한 천둥 두 가지 중 하나를 골라 재생 (매번 같은 소리로 들리지 않게)
    const ClipId id = RandomRange(0.0f, 1.0f) < 0.5f ? THUNDER : THUNDER_2;
    Play(id, volume, RandomRange(0.92f, 1.05f) - 0.06f * farRatio, delayMs);
}
