#include "camera.h"
#include "airplane.h"
#include "render.h" // 속도감 연출 세기 (GetSpeedFeel, GetBoostFeel)

#include <iostream>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>


static ViewMode viewMode = ViewMode::ThirdPerson;


static bool  isPerspective = true;  // P: 원근/직각 투영 전환 (3인칭에서만)
static float orbitAngle = 0.0f;     // ←/→: 비행기 주위 회전 (0 = 비행기 바로 뒤)
static const float DEFAULT_RADIUS = 20.0f; // 3인칭 기본 거리 (클수록 카메라가 뒤로)
static float cameraRadius = DEFAULT_RADIUS; // +/-: 비행기와의 거리
static const float ORBIT_PITCH = 15.0f; // 비행기 뒤에서 하늘과 활주로가 함께 보이는 각도
static constexpr float WORLD_VIEW_DISTANCE = 3200.0f;

static const float THIRD_PERSON_LOOK_UP = 16.0f;

// --- 1인칭: 조종석 위치 (비행기 로컬 좌표) ---
static const glm::vec3 COCKPIT_EYE = glm::vec3(0.0f, 2.1f, 6.0f);

void ToggleViewMode() {
    viewMode = (viewMode == ViewMode::FirstPerson) ? ViewMode::ThirdPerson : ViewMode::FirstPerson;
    std::cout << (viewMode == ViewMode::FirstPerson ? "[시점] 1인칭 (조종석)" : "[시점] 3인칭") << std::endl;
}

// 추락 중에는 1인칭이었어도 밖에서 떨어지는 비행기를 보여 줌
ViewMode GetViewMode() { return IsAirplaneCrashing() ? ViewMode::ThirdPerson : viewMode; }

bool CameraHandleKey(int key) {
    switch (key) {
    case GLFW_KEY_V: ToggleViewMode(); return true;
    case GLFW_KEY_P: isPerspective = !isPerspective; return true;
    case GLFW_KEY_R:
        isPerspective = true;
        orbitAngle = 0.0f;
        cameraRadius = DEFAULT_RADIUS;
        return true;
    case GLFW_KEY_EQUAL:
        cameraRadius -= 0.5f;
        if (cameraRadius < 4.0f) cameraRadius = 4.0f;
        return true;
    case GLFW_KEY_MINUS:
        cameraRadius += 0.5f;
        if (cameraRadius > 30.0f) cameraRadius = 30.0f;
        return true;
    case GLFW_KEY_LEFT:  orbitAngle -= 3.0f; return true;
    case GLFW_KEY_RIGHT: orbitAngle += 3.0f; return true;
    }
    return false;
}

static glm::mat4 GetBaseViewMatrix(ViewMode mode);

static glm::mat4 SpeedShake() {
    const float s = GetSpeedFeel();
    const float amount = glm::radians(SPEED_SHAKE_DEG * s * s + BOOST_SHAKE_DEG * GetBoostFeel());
    if (amount <= 0.0f) return glm::mat4(1.0f);
    const float t = GetSpeedShakeTime();
    const float yaw = amount * (std::sin(t * 37.0f) + 0.6f * std::sin(t * 61.0f + 1.3f)) / 1.6f;
    const float pitch = amount * (std::sin(t * 43.0f + 0.7f) + 0.6f * std::sin(t * 71.0f + 2.1f)) / 1.6f;
    return glm::rotate(glm::rotate(glm::mat4(1.0f), pitch, glm::vec3(1.0f, 0.0f, 0.0f)), yaw, glm::vec3(0.0f, 1.0f, 0.0f));
}

glm::mat4 GetViewMatrixFor(ViewMode mode) {
    return SpeedShake() * GetBaseViewMatrix(mode);
}

static glm::mat4 GetBaseViewMatrix(ViewMode mode) {
    glm::vec3 planePosition = GetAirplanePosition();
    glm::vec3 forward = GetAirplaneForward();

    if (mode == ViewMode::FirstPerson) {
        glm::vec3 up = GetAirplaneUp();
        glm::vec3 right = glm::normalize(glm::cross(up, forward));
        glm::mat4 pitchRot = glm::rotate(glm::mat4(1.0f), glm::radians(-GetAirplanePitch()), right);
        forward = glm::vec3(pitchRot * glm::vec4(forward, 0.0f));
        up = glm::vec3(pitchRot * glm::vec4(up, 0.0f));
        glm::vec3 eye = planePosition
            + right * COCKPIT_EYE.x
            + up * COCKPIT_EYE.y
            + forward * COCKPIT_EYE.z;
        return glm::lookAt(eye, eye + forward, up);
    }

    float pitch = glm::radians(ORBIT_PITCH);
    float orbit = glm::radians(orbitAngle);
    glm::vec3 up = IsAirplaneCrashing() ? glm::vec3(0.0f, 1.0f, 0.0f) : GetAirplaneUp(); // 추락 중에는 카메라가 같이 기울지 않음
    glm::vec3 right = glm::normalize(glm::cross(up, forward));
    glm::vec3 horizontal = -forward * std::cos(orbit) - right * std::sin(orbit);
    glm::vec3 offset = cameraRadius * (
        horizontal * std::cos(pitch) + up * std::sin(pitch));
    glm::vec3 eye = planePosition + offset;

    glm::vec3 lookDir = glm::normalize(planePosition - eye);
    if (isPerspective) {
        glm::vec3 lookUp = glm::normalize(up - glm::dot(up, lookDir) * lookDir); // 시선에 수직인 위쪽
        float lift = glm::radians(THIRD_PERSON_LOOK_UP);
        lookDir = std::cos(lift) * lookDir + std::sin(lift) * lookUp;
    }
    return glm::lookAt(eye, eye + lookDir, up);
}

glm::mat4 GetProjectionMatrixFor(ViewMode mode, float aspect) {
    const float widen = SPEED_FOV_DEG * GetSpeedFeel() + BOOST_FOV_DEG * GetBoostFeel();
    if (mode == ViewMode::FirstPerson)
        return glm::perspective(glm::radians(60.0f + widen), aspect, 0.05f, WORLD_VIEW_DISTANCE);

    if (isPerspective)
        return glm::perspective(glm::radians(55.0f + widen), aspect, 0.1f, WORLD_VIEW_DISTANCE);

    float s = cameraRadius * 0.4f;
    return glm::ortho(-s * aspect, s * aspect, -s, s, 0.1f, WORLD_VIEW_DISTANCE);
}

// 현재 시점 모드 기준
glm::mat4 GetViewMatrix() { return GetViewMatrixFor(GetViewMode()); }
glm::mat4 GetProjectionMatrix(float aspect) { return GetProjectionMatrixFor(GetViewMode(), aspect); }

glm::vec3 GetPlanePosition() { return GetAirplanePosition(); }
