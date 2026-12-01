#include "airplane.h"
#include "hud.h" // 로켓 부스터 아이템 속도 배율
#include "airport.h" // DrawAirlinerModel
#include "map.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp> // glm::quat, glm::slerp, glm::angleAxis, glm::mat4_cast
#include <glm/gtc/type_ptr.hpp>

// 이 파일 안에서만 쓰는 변수 (static)
static GLuint cubeVAO, cubeVBO[2]; // 0: 위치, 1: 색상
// 직육면체 크기 (가로 X, 높이 Y, 깊이 Z)
static const glm::vec3 BOX_SIZE(2.0f, 1.0f, 3.0f);
// [테스트용] 구름 높이(구름 구역 y 100~200의 가운데 = 150)에서 시작. 원래대로: GROUND_Y + BOX_SIZE.y * 0.5f
static glm::vec3 airplanePosition(0.0f, (CLOUD_REGION_MIN.y + CLOUD_REGION_MAX.y) * 0.5f, RUNWAY_START_Z + 3.0f);
static float headingAngle = 0.0f;
static float rollAngle = 0.0f;
static float pitchAngle = 0.0f; // W/S: 기수 들기(+) / 숙이기(-), 보이는 기울기만

// --- 쿼터니언 회전 ---
// headingAngle / rollAngle / pitchAngle은 "키 입력으로 정한 목표 자세"이고,
// 실제로 화면에 보이는 자세는 아래 쿼터니언이 목표 쪽으로 slerp(구면 선형 보간)하며 따라감.
// 그래서 키를 누르면 서서히 돌기 시작하고, 떼면 바로 멈추지 않고 부드럽게 멈춤.
static glm::quat bodyRotation(1.0f, 0.0f, 0.0f, 0.0f);  // 방향(Y축) + 롤(Z축). 이동 방향·카메라 up 기준
static glm::quat pitchRotation(1.0f, 0.0f, 0.0f, 0.0f); // W/S 기울기(X축). 보이는 기울기만
static bool engineStarted = false;

// 비행기 모델 길이 (기수~꼬리, 날개 폭도 같음). 공항에 서 있는 여객기는 30
static const float PLANE_LENGTH = 15.0f;
static const float FLIGHT_SPEED = 3.0f;
static float flightSpeed = 0.0f;

static const float MAX_FLIGHT_SPEED = 80.0f;
static const float ACCELERATION = 20.0f;
static const float BRAKE_DECELERATION = 35.0f;
// Ctrl(브레이크)로 줄일 수 있는 최저 속도. 하늘에서 완전히 멈추지 않게 함
static const float MIN_BRAKE_SPEED = 20.0f;
// 목적지 공항(DEST_AIRPORT_POS, airport.h) 이 거리 앞부터는 브레이크로 완전히 멈출 수 있음
static const float STOP_ZONE_BEFORE_DEST = 300.0f;
static const float TURN_SPEED = 45.0f;  // A/D 기수 방향 회전 속도 (도/초). 예전 90
static const float ROLL_SPEED = 90.0f;  // Q/E 좌우 기울기(롤) 속도 (도/초). 예전 180
static const float ALTITUDE_SPEED = 15.0f; // 최대로 기울었을 때(MAX_PITCH)의 상승·하강 속도 (초당 높이). 예전 3
static const float MAX_PITCH = 30.0f;   // W/S를 누르고 있을 때 최대 기울기 (도). 위·아래 같음
// 목표 자세를 따라가는 빠르기 (1/초). 클수록 빠르게 따라가고, 작을수록 더 부드럽고 묵직함
// 2.5이면 약 1.2초 만에 목표의 95%까지 따라감 (A/D 방향 회전, Q/E 롤)
static const float ROTATION_SMOOTHNESS = 2.5f;
// W/S 기울기만 따로 더 천천히 따라감: 1.5이면 약 2초 만에 목표의 95%까지 기울어짐 (돌아올 때도 같음)
static const float PITCH_SMOOTHNESS = 1.5f;

// 단위 육면체 (-0.5 ~ 0.5), 면당 삼각형 2개 = 6정점, 총 36정점
static const float cubeVertices[] = {
    // Front (+Z)
    -0.5f, -0.5f,  0.5f,  0.5f, -0.5f,  0.5f,  0.5f,  0.5f,  0.5f,
     0.5f,  0.5f,  0.5f, -0.5f,  0.5f,  0.5f, -0.5f, -0.5f,  0.5f,
     // Back (-Z)
     -0.5f, -0.5f, -0.5f, -0.5f,  0.5f, -0.5f,  0.5f,  0.5f, -0.5f,
      0.5f,  0.5f, -0.5f,  0.5f, -0.5f, -0.5f, -0.5f, -0.5f, -0.5f,
      // Top (+Y)
      -0.5f,  0.5f, -0.5f, -0.5f,  0.5f,  0.5f,  0.5f,  0.5f,  0.5f,
       0.5f,  0.5f,  0.5f,  0.5f,  0.5f, -0.5f, -0.5f,  0.5f, -0.5f,
       // Bottom (-Y)
       -0.5f, -0.5f, -0.5f,  0.5f, -0.5f, -0.5f,  0.5f, -0.5f,  0.5f,
        0.5f, -0.5f,  0.5f, -0.5f, -0.5f,  0.5f, -0.5f, -0.5f, -0.5f,
        // Right (+X)
         0.5f, -0.5f, -0.5f,  0.5f,  0.5f, -0.5f,  0.5f,  0.5f,  0.5f,
         0.5f,  0.5f,  0.5f,  0.5f, -0.5f,  0.5f,  0.5f, -0.5f, -0.5f,
         // Left (-X)
         -0.5f, -0.5f, -0.5f, -0.5f, -0.5f,  0.5f, -0.5f,  0.5f,  0.5f,
         -0.5f,  0.5f,  0.5f, -0.5f,  0.5f, -0.5f, -0.5f, -0.5f, -0.5f
};

// 조명이 없으므로 면마다 색을 다르게 해서 입체감이 보이도록 함
static const glm::vec3 faceColors[6] = {
    glm::vec3(0.9f, 0.3f, 0.3f), // Front  - 빨강
    glm::vec3(0.6f, 0.2f, 0.2f), // Back   - 어두운 빨강
    glm::vec3(0.3f, 0.8f, 0.3f), // Top    - 초록
    glm::vec3(0.2f, 0.5f, 0.2f), // Bottom - 어두운 초록
    glm::vec3(0.3f, 0.4f, 0.9f), // Right  - 파랑
    glm::vec3(0.2f, 0.25f, 0.6f) // Left   - 어두운 파랑
};

void InitAirplane() {
    // 정점 색상 데이터 (면마다 6정점 같은 색)
    float colors[36 * 3];
    for (int f = 0; f < 6; ++f) {
        for (int v = 0; v < 6; ++v) {
            int idx = (f * 6 + v) * 3;
            colors[idx + 0] = faceColors[f].r;
            colors[idx + 1] = faceColors[f].g;
            colors[idx + 2] = faceColors[f].b;
        }
    }

    glGenVertexArrays(1, &cubeVAO);
    glBindVertexArray(cubeVAO);
    glGenBuffers(2, cubeVBO);

    glBindBuffer(GL_ARRAY_BUFFER, cubeVBO[0]);
    glBufferData(GL_ARRAY_BUFFER, sizeof(cubeVertices), cubeVertices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, (void*)0);
    glEnableVertexAttribArray(0);

    glBindBuffer(GL_ARRAY_BUFFER, cubeVBO[1]);
    glBufferData(GL_ARRAY_BUFFER, sizeof(colors), colors, GL_STATIC_DRAW);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 0, (void*)0);
    glEnableVertexAttribArray(1);
}

// 키 입력으로 정한 각도(목표)를 쿼터니언으로 만듦: 방향(Y축) 다음에 롤(비행기 앞축 Z)
static glm::quat TargetBodyRotation() {
    glm::quat heading = glm::angleAxis(glm::radians(headingAngle), glm::vec3(0.0f, 1.0f, 0.0f));
    glm::quat roll = glm::angleAxis(glm::radians(rollAngle), glm::vec3(0.0f, 0.0f, 1.0f));
    return glm::normalize(heading * roll);
}

// X축 기준 기울기: 앞쪽이 +Z라서 기수를 들려면 -각도로 회전
static glm::quat TargetPitchRotation(float pitchDegrees) {
    return glm::angleAxis(glm::radians(-pitchDegrees), glm::vec3(1.0f, 0.0f, 0.0f));
}

void DrawAirplane(const glm::mat4& viewProj, GLuint transformLoc) {
    glm::mat4 model = glm::translate(glm::mat4(1.0f), airplanePosition);
    // 쿼터니언 두 개를 곱해서(방향·롤 다음에 기울기) 회전 행렬 하나로 바꿈
    model = model * glm::mat4_cast(bodyRotation * pitchRotation);
    glm::mat4 mvp = viewProj * model;
    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(mvp));

    // 직육면체 대신 공항에 서 있는 여객기와 같은 모양으로 그림 (airport.cpp)
    // 바퀴 바닥 = 기존 직육면체 바닥(-BOX_SIZE.y / 2) 이라서 활주로 위에 그대로 서 있음
    model = glm::translate(model, glm::vec3(0.0f, -BOX_SIZE.y * 0.5f, 0.0f));
    DrawAirlinerModel(viewProj * model, transformLoc, PLANE_LENGTH);
}

void UpdateAirplane(float deltaTime, bool ascend, bool descend,
    bool turnLeft, bool turnRight, bool rollLeft, bool rollRight,
    bool accelerate, bool brake) {
    headingAngle += (static_cast<int>(turnLeft) - static_cast<int>(turnRight)) * TURN_SPEED * deltaTime;
    rollAngle += (static_cast<int>(rollRight) - static_cast<int>(rollLeft)) * ROLL_SPEED * deltaTime;

    headingAngle = std::remainder(headingAngle, 360.0f);
    rollAngle = std::remainder(rollAngle, 360.0f);

    // 현재 자세 -> 목표 자세로 slerp. t = 1 - e^(-k*dt) 라서 프레임 속도가 달라도 같은 빠르기로 따라감
    // 쿼터니언 slerp는 항상 가까운 쪽으로 돌고(예: 롤 179도 -> -179도도 2도만 회전), 짐벌 락이 없음
    const float t = 1.0f - std::exp(-ROTATION_SMOOTHNESS * deltaTime);
    bodyRotation = glm::normalize(glm::slerp(bodyRotation, TargetBodyRotation(), t));

    // W: 기수를 들고, S: 기수를 숙이고, 손을 떼면 다시 수평으로 부드럽게 돌아옴
    float targetPitch = (static_cast<int>(ascend) - static_cast<int>(descend)) * MAX_PITCH;
    const float pitchT = 1.0f - std::exp(-PITCH_SMOOTHNESS * deltaTime);
    pitchRotation = glm::normalize(glm::slerp(pitchRotation, TargetPitchRotation(targetPitch), pitchT));
    // 카메라(1인칭)가 쓰는 기울기 각도: X축 회전 쿼터니언 (x = sin(a/2), w = cos(a/2)) 에서 다시 꺼냄
    pitchAngle = -glm::degrees(2.0f * std::atan2(pitchRotation.x, pitchRotation.w));

    if (brake) {
        // 목적지 근처에서만 0까지 감속. 그 밖에서는 MIN_BRAKE_SPEED 아래로 안 내려감
        // (이륙 전처럼 이미 그보다 느리면 지금 속도보다 빨라지지는 않음)
        const bool nearDestination = airplanePosition.z >= DEST_AIRPORT_POS.z - STOP_ZONE_BEFORE_DEST;
        const float minSpeed = nearDestination ? 0.0f : std::min(MIN_BRAKE_SPEED, flightSpeed);
        flightSpeed = std::max(minSpeed, flightSpeed - BRAKE_DECELERATION * deltaTime);
    }
    else if (accelerate) flightSpeed = std::min(MAX_FLIGHT_SPEED, flightSpeed + ACCELERATION * deltaTime);

    // 회전한 직육면체의 월드 축 기준 반폭과 반높이
    glm::mat4 rotation = glm::mat4_cast(bodyRotation);
    glm::vec3 halfSize = BOX_SIZE * 0.5f;
    glm::vec3 extent = glm::abs(glm::vec3(rotation[0])) * halfSize.x
        + glm::abs(glm::vec3(rotation[1])) * halfSize.y
        + glm::abs(glm::vec3(rotation[2])) * halfSize.z;
    const float minX = -FLIGHT_HALF_WIDTH + extent.x;
    const float maxX = FLIGHT_HALF_WIDTH - extent.x;
    airplanePosition.x = std::clamp(airplanePosition.x, minX, maxX);

    glm::vec3 travel = GetAirplaneForward() * flightSpeed * GetRocketSpeedMultiplier() * deltaTime; // 로켓 부스터 사용 중이면 빨라짐 (HUD/hud.cpp)
    const float nextX = airplanePosition.x + travel.x;
    if ((travel.x > 0.0f && nextX >= maxX) || (travel.x < 0.0f && nextX <= minX)) {
        const float wallX = travel.x > 0.0f ? maxX : minX;
        travel *= (wallX - airplanePosition.x) / travel.x;
        flightSpeed = 0.0f;
    }
    airplanePosition += travel;
    airplanePosition.x = std::clamp(airplanePosition.x, minX, maxX);
    // 기울어진 만큼 오르내림: 기수가 많이 들릴수록(최대 MAX_PITCH) 점점 빨리 상승, 숙일수록 빨리 하강
    // 기울기가 천천히 커지니까 상승·하강 속도도 천천히 빨라지고, 키를 떼면 수평으로 돌아오며 서서히 멈춤
    const float climb = (pitchAngle / MAX_PITCH) * ALTITUDE_SPEED * deltaTime;
    airplanePosition.y = std::max(GROUND_Y + extent.y, airplanePosition.y + climb);
}

glm::vec3 GetAirplanePosition() {
    return airplanePosition;
}

glm::vec3 GetAirplaneForward() {
    // 지금 보이는 자세(쿼터니언)의 기수 방향을 수평면에 눕힌 것 = 이동 방향 (기울기는 이동에 영향 없음)
    glm::vec3 nose = bodyRotation * glm::vec3(0.0f, 0.0f, 1.0f);
    nose.y = 0.0f;
    if (glm::dot(nose, nose) < 1e-6f) return glm::vec3(0.0f, 0.0f, 1.0f);
    return glm::normalize(nose);
}

float GetAirplanePitch() {
    return pitchAngle;
}

glm::vec3 GetAirplaneUp() {
    // 쿼터니언으로 비행기 위쪽(0,1,0)을 회전 -> 카메라가 롤을 부드럽게 따라감
    return glm::normalize(bodyRotation * glm::vec3(0.0f, 1.0f, 0.0f));
}
