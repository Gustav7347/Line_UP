#include "render.h"
#include "airplane.h"
#include "map.h"
#include "camera.h"
#include "viewport.h"
#include "title.h"
#include "airport.h"
#include "obstacle.h"
#include "hud.h"

#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/constants.hpp>
#include <cstddef>

// 이 파일 안에서만 쓰는 변수 (static)
static GLuint shaderProgramID;
static GLuint axisVAO, axisVBO[2]; // 좌표축용
static int axisVertexCount = 0;

// ===== 그림자 맵 =====
// 해(또는 달)에서 장면을 한 번 내려다보며 깊이만 기록해 두고,
// 화면을 그릴 때 그 깊이보다 뒤에 있는 점 = 빛이 가려진 점 = 그림자로 판단
static const int   SHADOW_MAP_SIZE = 4096;   // 그림자 맵 해상도
static const float SHADOW_HALF_SIZE = 300.0f; // 비행기 주변 이 범위(가로세로 600)에 그림자를 그림
static const float SHADOW_LIGHT_DISTANCE = 800.0f;
static GLuint shadowFBO = 0, shadowTexture = 0;
static glm::mat4 lightViewProj(1.0f);      // 이번 프레임의 빛 시점 (DrawWorld에서 사용)
static const GLint SHADOW_TEXTURE_UNIT = 1; // 타이틀이 0번을 쓰므로 1번 사용

static void InitShadowMap() {
    glGenTextures(1, &shadowTexture);
    glBindTexture(GL_TEXTURE_2D, shadowTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, SHADOW_MAP_SIZE, SHADOW_MAP_SIZE, 0,
        GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // sampler2DShadow: 깊이 비교를 하드웨어가 해 줌 (LINEAR면 경계도 살짝 부드러워짐)
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);

    glGenFramebuffers(1, &shadowFBO);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFBO);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTexture, 0);
    glDrawBuffer(GL_NONE); // 색은 필요 없고 깊이만
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        std::cerr << "그림자 맵 프레임버퍼 생성 실패" << std::endl;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

// ===== 헤드라이트 (밤에만) =====
// 자동차 전조등처럼 비행기 기수에서 앞쪽으로 원뿔 모양 빛(스포트라이트)을 비춤.
//  1) 셰이더 조명: 빛 원뿔 안에 있는 구름, 땅, 공항이 밝아짐 (airplane_fragment.glsl)
//  2) 빛줄기: 기수에서 뻗어 나가는 반투명 원뿔을 더해서(가산 블렌딩) 빛이 나오는 게 보이게
// 비행기 위치/방향은 airplane.cpp에서 읽기만 함
static const glm::vec3 HEADLIGHT_LOCAL(0.0f, 0.8f, 7.9f);       // 비행기 기준 전조등 위치 (기수 끝 바로 앞)
static const float HEADLIGHT_DOWN_DEG = 6.0f;                    // 자동차처럼 살짝 아래를 비춤
static const float HEADLIGHT_INNER_DEG = 10.0f;                  // 이 각도 안은 가장 밝음
static const float HEADLIGHT_OUTER_DEG = 20.0f;                  // 이 각도 밖은 빛 없음
static const float HEADLIGHT_RANGE = 700.0f;                     // 빛이 닿는 거리
static const glm::vec3 HEADLIGHT_COLOR(1.0f, 0.95f, 0.82f);      // 따뜻한 흰빛
static const float BEAM_LENGTH = 260.0f;                         // 보이는 빛줄기 길이
static GLuint beamVAO = 0, beamVBO = 0;
static GLsizei beamVertexCount = 0;
static float headlightStrength = 0.0f;                           // 0 = 꺼짐(낮), 1 = 켜짐(밤)
static glm::vec3 headlightPos(0.0f), headlightDir(0.0f, 0.0f, 1.0f);

// 지금 비행기 자세 기준 전조등 위치/방향 (카메라 1인칭 계산과 같은 방식: 방향 + 롤 + 기울기)
// W/S로 기수를 들거나 숙이면(GetAirplanePitch) 빛도 같이 위/아래를 비춤
static void UpdateHeadlight(float dayAmount) {
    glm::vec3 forward = GetAirplaneForward();
    glm::vec3 up = GetAirplaneUp();
    glm::vec3 right = glm::normalize(glm::cross(up, forward)); // camera.cpp 1인칭과 같은 축 (부호가 반대면 기울기가 거꾸로 됨)
    up = glm::normalize(glm::cross(forward, right));
    glm::mat3 pitch = glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(-GetAirplanePitch()), right));
    forward = pitch * forward;
    up = pitch * up;

    headlightPos = GetAirplanePosition() + right * HEADLIGHT_LOCAL.x + up * HEADLIGHT_LOCAL.y + forward * HEADLIGHT_LOCAL.z;
    const float down = glm::radians(HEADLIGHT_DOWN_DEG);
    headlightDir = glm::normalize(forward * std::cos(down) - up * std::sin(down));
    // 해가 지기 시작하면 서서히 켜지고, 해가 뜨면 서서히 꺼짐
    headlightStrength = 1.0f - glm::smoothstep(0.15f, 0.6f, dayAmount);

    glUniform3fv(glGetUniformLocation(shaderProgramID, "headlightPos"), 1, glm::value_ptr(headlightPos));
    glUniform3fv(glGetUniformLocation(shaderProgramID, "headlightDir"), 1, glm::value_ptr(headlightDir));
    glUniform3fv(glGetUniformLocation(shaderProgramID, "headlightColor"), 1, glm::value_ptr(HEADLIGHT_COLOR * headlightStrength));
    glUniform1f(glGetUniformLocation(shaderProgramID, "headlightCosInner"), std::cos(glm::radians(HEADLIGHT_INNER_DEG)));
    glUniform1f(glGetUniformLocation(shaderProgramID, "headlightCosOuter"), std::cos(glm::radians(HEADLIGHT_OUTER_DEG)));
    glUniform1f(glGetUniformLocation(shaderProgramID, "headlightRange"), HEADLIGHT_RANGE);
}

// 빛줄기 원뿔: 꼭짓점 = 원점, +Z 방향으로 길이 1, 끝 반지름 1 (그릴 때 늘림)
// 크기가 다른 원뿔 6겹을 겹쳐서 가운데가 더 밝고 가장자리는 옅게. 끝으로 갈수록 어두워짐(= 투명)
static void InitHeadlightBeam() {
    struct BeamVertex { glm::vec3 position; glm::vec4 color; };
    std::vector<BeamVertex> vertices;
    const int segments = 32, slices = 8;
    const int layers = 6;                 // 겹 수가 많을수록 가장자리 경계가 부드러움
    for (int layer = 0; layer < layers; ++layer) {
        const float radius = 0.2f + 0.8f * layer / (layers - 1); // 0.2 ~ 1.0
        const float alpha = 0.045f;
        for (int k = 0; k < slices; ++k) {
            float z0 = (float)k / slices, z1 = (float)(k + 1) / slices;
            glm::vec4 c0(HEADLIGHT_COLOR * (alpha * (1.0f - z0) * (1.0f - z0)), 1.0f); // 밝기를 미리 곱해 둠
            glm::vec4 c1(HEADLIGHT_COLOR * (alpha * (1.0f - z1) * (1.0f - z1)), 1.0f);
            for (int i = 0; i < segments; ++i) {
                float a = glm::two_pi<float>() * i / segments, b = glm::two_pi<float>() * (i + 1) / segments;
                glm::vec3 da(std::cos(a) * radius, std::sin(a) * radius, 1.0f);
                glm::vec3 db(std::cos(b) * radius, std::sin(b) * radius, 1.0f);
                BeamVertex p0{ da * z0, c0 }, p1{ db * z0, c0 }, p2{ db * z1, c1 }, p3{ da * z1, c1 };
                vertices.insert(vertices.end(), { p0, p1, p2, p0, p2, p3 });
            }
        }
    }
    beamVertexCount = (GLsizei)vertices.size();
    glGenVertexArrays(1, &beamVAO);
    glBindVertexArray(beamVAO);
    glGenBuffers(1, &beamVBO);
    glBindBuffer(GL_ARRAY_BUFFER, beamVBO);
    glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(BeamVertex), vertices.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(BeamVertex), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(BeamVertex), (void*)offsetof(BeamVertex, color));
    glEnableVertexAttribArray(1);
    // 법선(2번)은 배열 없음 → (0,0,0) = 조명 없이 색 그대로
}

static void DrawHeadlightBeam(const glm::mat4& viewProj, GLuint transformLoc) {
    if (headlightStrength <= 0.01f) return; // 낮에는 안 그림
    if (beamVAO == 0) InitHeadlightBeam();

    // 원뿔을 전조등 위치로 옮기고 +Z를 빛 방향으로 돌린 뒤, 길이와 끝 반지름에 맞게 늘림
    glm::vec3 helperUp = std::abs(headlightDir.y) > 0.99f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
    glm::mat4 model = glm::inverse(glm::lookAt(headlightPos, headlightPos - headlightDir, helperUp));
    float endRadius = BEAM_LENGTH * std::tan(glm::radians(HEADLIGHT_OUTER_DEG)) * 0.8f;
    model = glm::scale(model, glm::vec3(endRadius, endRadius, BEAM_LENGTH));

    // 빛의 세기(밤일수록 1)만큼 밝기 조절: 색에 곱하도록 상수 블렌딩
    glEnable(GL_BLEND);
    glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE); // 빛은 더해지기만 함 (가산 블렌딩)
    glBlendColor(0.0f, 0.0f, 0.0f, headlightStrength);
    glDepthMask(GL_FALSE);                  // 반투명 빛이라 깊이는 안 씀 (구름·땅 뒤에서는 가려짐)
    glm::mat4 mvp = viewProj * model;
    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(mvp));
    glUniform1i(glGetUniformLocation(shaderProgramID, "fogAdditive"), GL_TRUE); // 안개 속에서는 빛줄기가 옅어짐
    glBindVertexArray(beamVAO);
    glDrawArrays(GL_TRIANGLES, 0, beamVertexCount);
    glUniform1i(glGetUniformLocation(shaderProgramID, "fogAdditive"), GL_FALSE);
    glDepthMask(GL_TRUE);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
}

// 좌표축 길이 (원점에서 양쪽으로)
static const float AXIS_LEN = 5.0f;

// 카메라 관련 변수/계산은 camera.cpp로 이동

// 셰이더
static std::string filetobuf(const char* file) {
    std::ifstream shaderFile(file);
    if (!shaderFile.is_open()) {
        std::cerr << "셰이더 파일을 열 수 없음: " << file << std::endl;
        return "";
    }
    return std::string((std::istreambuf_iterator<char>(shaderFile)), std::istreambuf_iterator<char>());
}

void InitShader() {
    std::string vStr = filetobuf("glsl/airplane_vertex.glsl");
    std::string fStr = filetobuf("glsl/airplane_fragment.glsl");
    const char* vSrc = vStr.c_str();
    const char* fSrc = fStr.c_str();

    GLuint vShader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vShader, 1, &vSrc, NULL);
    glCompileShader(vShader);

    GLuint fShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fShader, 1, &fSrc, NULL);
    glCompileShader(fShader);

    shaderProgramID = glCreateProgram();
    glAttachShader(shaderProgramID, vShader);
    glAttachShader(shaderProgramID, fShader);
    glLinkProgram(shaderProgramID);

    glDeleteShader(vShader);
    glDeleteShader(fShader);

    // 해/달 방향과 빛 세기는 매 프레임 바뀌므로 DrawScene에서 넘김
    glUseProgram(shaderProgramID);
    glUniform1i(glGetUniformLocation(shaderProgramID, "shadowMap"), SHADOW_TEXTURE_UNIT);
    InitShadowMap();
    // 법선 배열이 없는 물체(좌표축, 뷰포트 테두리 등)는 법선 (0,0,0) → 조명 없이 원래 색
    glVertexAttrib3f(2, 0.0f, 0.0f, 0.0f);
}

// 좌표축
// 선분 하나(정점 2개)를 버퍼에 추가
static void addLine(std::vector<float>& pos, std::vector<float>& col,
    glm::vec3 a, glm::vec3 b, glm::vec3 c) {
    pos.insert(pos.end(), { a.x, a.y, a.z, b.x, b.y, b.z });
    col.insert(col.end(), { c.r, c.g, c.b, c.r, c.g, c.b });
}

// 축 하나 생성
//  - 양(+)의 방향: 밝은 색 실선 + 끝에 화살촉
//  - 음(-)의 방향: 어두운 색 점선
static void buildAxis(std::vector<float>& pos, std::vector<float>& col,
    glm::vec3 dir, glm::vec3 side, glm::vec3 color) {
    glm::vec3 bright = color;
    glm::vec3 dark = color * 0.35f;

    // + 방향 실선
    addLine(pos, col, glm::vec3(0.0f), dir * AXIS_LEN, bright);

    // + 끝 화살촉 (두 방향으로 V자 2쌍 → 어느 각도에서 봐도 보이게)
    glm::vec3 tip = dir * AXIS_LEN;
    glm::vec3 back = dir * (AXIS_LEN - 0.4f);
    glm::vec3 side2 = glm::cross(dir, side);
    addLine(pos, col, tip, back + side * 0.2f, bright);
    addLine(pos, col, tip, back - side * 0.2f, bright);
    addLine(pos, col, tip, back + side2 * 0.2f, bright);
    addLine(pos, col, tip, back - side2 * 0.2f, bright);

    // - 방향 점선 (0.2 그리고 0.15 띄우기)
    for (float t = 0.0f; t < AXIS_LEN; t += 0.35f) {
        float t2 = t + 0.2f;
        if (t2 > AXIS_LEN) t2 = AXIS_LEN;
        addLine(pos, col, -dir * t, -dir * t2, dark);
    }
}

void InitAxis() {
    std::vector<float> pos, col;
    buildAxis(pos, col, glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), glm::vec3(1.0f, 0.0f, 0.0f)); // X: 빨강
    buildAxis(pos, col, glm::vec3(0, 1, 0), glm::vec3(1, 0, 0), glm::vec3(0.0f, 1.0f, 0.0f)); // Y: 초록
    buildAxis(pos, col, glm::vec3(0, 0, 1), glm::vec3(1, 0, 0), glm::vec3(0.0f, 0.0f, 1.0f)); // Z: 파랑
    axisVertexCount = (int)(pos.size() / 3);

    glGenVertexArrays(1, &axisVAO);
    glBindVertexArray(axisVAO);
    glGenBuffers(2, axisVBO);

    glBindBuffer(GL_ARRAY_BUFFER, axisVBO[0]);
    glBufferData(GL_ARRAY_BUFFER, pos.size() * sizeof(float), pos.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, (void*)0);
    glEnableVertexAttribArray(0);

    glBindBuffer(GL_ARRAY_BUFFER, axisVBO[1]);
    glBufferData(GL_ARRAY_BUFFER, col.size() * sizeof(float), col.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 0, (void*)0);
    glEnableVertexAttribArray(1);
}

// 키 입력
void key_callback(GLFWwindow* window, int key, int scancode, int action, int mods) {
    if (action != GLFW_PRESS && action != GLFW_REPEAT) return;

    // 타이틀 화면일 때는 타이틀이 키를 처리 (Enter: 시작, Q: 종료)
    if (IsTitleActive()) {
        if (action == GLFW_PRESS) TitleHandleKey(window, key);
        return;
    }

    if (IsBoardingActive() && key != GLFW_KEY_ESCAPE) return; // 탑승 연출 중에는 Esc(종료)만

    switch (key) {
    case GLFW_KEY_ESCAPE: glfwSetWindowShouldClose(window, GLFW_TRUE); break;
    case GLFW_KEY_1: case GLFW_KEY_2: case GLFW_KEY_3: case GLFW_KEY_4: case GLFW_KEY_5:
        if (action == GLFW_PRESS) UseItemSlot(key - GLFW_KEY_1); // 인벤토리 1~5칸 아이템 사용 (HUD/hud.cpp)
        break;
    default: CameraHandleKey(key); break;
    }
}

// 장면 그리기

// 좌표축 + 공항 + 비행기를 주어진 카메라로 그림
// 주어진 카메라로 맵, 좌표축, 비행기를 그림
// 그림자를 만드는 물체(공항 건물, 비행기, 활주로)만 빛 시점으로 깊이를 기록
static void RenderShadowMap(const SkyLighting& sky, GLuint transformLoc) {
    // 비행기 바로 아래 땅을 중심으로, 앞쪽(진행 방향)을 조금 더 넓게 덮음
    glm::vec3 forward = GetAirplaneForward();
    forward.y = 0.0f;
    if (glm::length(forward) > 1e-3f) forward = glm::normalize(forward);
    glm::vec3 planePos = GetAirplanePosition();
    glm::vec3 center(planePos.x, GROUND_Y, planePos.z);
    center += forward * (SHADOW_HALF_SIZE * 0.4f);

    glm::mat4 lightView = glm::lookAt(center + sky.lightDir * SHADOW_LIGHT_DISTANCE, center, glm::vec3(0.0f, 1.0f, 0.0f));
    glm::mat4 lightProj = glm::ortho(-SHADOW_HALF_SIZE, SHADOW_HALF_SIZE, -SHADOW_HALF_SIZE, SHADOW_HALF_SIZE,
        1.0f, SHADOW_LIGHT_DISTANCE * 2.0f);
    lightViewProj = lightProj * lightView;

    GLint oldViewport[4];
    glGetIntegerv(GL_VIEWPORT, oldViewport);

    // 그림자 맵을 그리는 동안 그림자 맵을 읽으면 안 되므로 텍스처를 떼어 둠
    glActiveTexture(GL_TEXTURE0 + SHADOW_TEXTURE_UNIT);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(glGetUniformLocation(shaderProgramID, "useShadow"), GL_FALSE);
    glUniform1f(glGetUniformLocation(shaderProgramID, "fogAmount"), 0.0f); // 그림자 맵에는 안개 없음

    glBindFramebuffer(GL_FRAMEBUFFER, shadowFBO);
    glViewport(0, 0, SHADOW_MAP_SIZE, SHADOW_MAP_SIZE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_POLYGON_OFFSET_FILL); // 자기 그림자 줄무늬 방지용으로 깊이를 살짝 뒤로
    glPolygonOffset(2.0f, 4.0f);

    glm::mat4 viewProjInv = glm::inverse(lightViewProj);
    glUniformMatrix4fv(glGetUniformLocation(shaderProgramID, "viewProjInv"), 1, GL_FALSE, glm::value_ptr(viewProjInv));
    DrawMap(lightViewProj, transformLoc);
    DrawAirport(lightViewProj, transformLoc);
    DrawAirplane(lightViewProj, transformLoc);

    glDisable(GL_POLYGON_OFFSET_FILL);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(oldViewport[0], oldViewport[1], oldViewport[2], oldViewport[3]);

    glActiveTexture(GL_TEXTURE0 + SHADOW_TEXTURE_UNIT);
    glBindTexture(GL_TEXTURE_2D, shadowTexture);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(glGetUniformLocation(shaderProgramID, "useShadow"), GL_TRUE);
}

void DrawWorld(const glm::mat4& viewProj, GLuint transformLoc, bool showSky) {
    // 셰이더가 transform에서 모델 행렬을 꺼내 법선을 월드 좌표로 바꿀 때 사용
    // 원근 투영의 역행렬은 float로 계산하면 오차가 커서 double로 계산 (그림자 위치가 흔들리지 않게)
    glm::dmat4 viewProjInvD = glm::inverse(glm::dmat4(viewProj));
    glm::mat4 viewProjInv = glm::mat4(viewProjInvD);
    glUniformMatrix4fv(glGetUniformLocation(shaderProgramID, "viewProjInv"), 1, GL_FALSE, glm::value_ptr(viewProjInv));

    // 화면 좌표 → 그림자 맵 좌표 (-1~1을 0~1로 바꾸는 bias 포함)
    const glm::dmat4 bias = glm::translate(glm::dmat4(1.0), glm::dvec3(0.5)) * glm::scale(glm::dmat4(1.0), glm::dvec3(0.5));
    glm::mat4 shadowMatrix = glm::mat4(bias * glm::dmat4(lightViewProj) * viewProjInvD);
    glUniformMatrix4fv(glGetUniformLocation(shaderProgramID, "shadowMatrix"), 1, GL_FALSE, glm::value_ptr(shadowMatrix));

    // 안개: 카메라에서 멀수록 안개 색에 가려짐. 원형 미니맵(showSky = false)에는 안개 없음
    const glm::dvec4 nearCenter = viewProjInvD * glm::dvec4(0.0, 0.0, -1.0, 1.0); // 카메라 위치 (화면 가운데의 가장 가까운 점)
    const glm::vec3 cameraPos = glm::vec3(glm::dvec3(nearCenter) / nearCenter.w);
    glUniform3fv(glGetUniformLocation(shaderProgramID, "cameraPos"), 1, glm::value_ptr(cameraPos));
    glUniform1f(glGetUniformLocation(shaderProgramID, "fogAmount"), showSky ? GetRainFogAmount() : 0.0f);
    glUniform3fv(glGetUniformLocation(shaderProgramID, "fogColor"), 1, glm::value_ptr(GetFogColor()));
    glUniform1f(glGetUniformLocation(shaderProgramID, "fogDistance"), RAIN_FOG_DISTANCE);

    if (showSky) DrawSkybox(viewProj);            // 스카이박스: 낮 하늘 / 밤 별하늘 (map.cpp)
    if (showSky) DrawSky(viewProj, transformLoc); // 해와 달
    DrawMap(viewProj, transformLoc);
    // --- 좌표축 (모델 변환 없음) ---
    glUniformMatrix4fv(transformLoc, 1, GL_FALSE, glm::value_ptr(viewProj));
    glBindVertexArray(axisVAO);
    glDrawArrays(GL_LINES, 0, axisVertexCount);

    // --- 출발 공항 (airport.cpp) ---
    DrawAirport(viewProj, transformLoc);

    // --- 비행기(직육면체) ---
    DrawAirplane(viewProj, transformLoc);

    // --- 탑승 연출 중: 탑승 계단, 열린 문, 줄지어 타는 승객 (HUD/hud.cpp). 미니맵에는 안 그림 ---
    if (showSky) DrawPassengers(viewProj, transformLoc);

    // --- 도착 공항 안내: 떠 있는 화살표 + 초록 접근등 빛 (airport.cpp). 구름 너머로도 흐리게 보이게 구름 전에. 미니맵에는 안 그림 ---
    if (showSky) DrawDestinationGuides(viewProj, transformLoc);

    // --- 비와 우박 파티클 (obstacle.cpp). 미니맵(showSky = false)에는 안 그림 ---
    if (showSky) DrawWeather(viewProj, transformLoc);

    // --- 노란 황금 구름 (통과하면 아이템 획득, HUD/hud.cpp). 미니맵에도 보임 ---
    DrawGoldenClouds(viewProj, transformLoc);

    // --- 반투명 구름: 불투명한 것을 다 그린 뒤 마지막에 (map.cpp) ---
    //     오른쪽 위 원형 미니맵(showSky = false)에도 그림 → 구름 위를 지나갈 때 아래 구름이 보임
    DrawClouds(viewProj, transformLoc);

    // --- 낙뢰 구간 번개 (obstacle.cpp). 구름 다음에 그려서 구름 속 부분은 가려짐. 미니맵에는 안 그림 ---
    if (showSky) DrawLightning(viewProj, transformLoc);

    // --- 보호막 아이템 사용 중: 비행기를 감싸는 반투명 유리 구 (HUD/hud.cpp) ---
    DrawShieldBubble(viewProj, transformLoc);

    // --- 밤: 기수에서 앞으로 뻗는 헤드라이트 빛줄기 (구름 위에 더해짐) ---
    //     미니맵에도 그림 (위에서 보면 앞쪽으로 뻗는 빛 모양)
    DrawHeadlightBeam(viewProj, transformLoc);

    // 이후에 그리는 테두리/미니맵 원 등에는 안개가 끼지 않게 끔
    glUniform1f(glGetUniformLocation(shaderProgramID, "fogAmount"), 0.0f);
}

void DrawScene() {
    glUseProgram(shaderProgramID);
    GLuint transformLoc = glGetUniformLocation(shaderProgramID, "transform");
    glEnable(GL_DEPTH_TEST);

    // --- 낮/밤: 지금 떠 있는 해 또는 달의 방향, 빛 세기, 주변광 (map.cpp) ---
    SkyLighting sky = ApplyEyeBoostLighting(GetSkyLighting()); // 눈뽕 아이템 사용 중이면 밤에도 밝게 (HUD/hud.cpp)
    // 번개가 치는 순간 주변(구름, 땅, 비행기)이 푸르스름하게 번쩍 밝아짐 (obstacle.cpp)
    const float flash = GetLightningFlash();
    if (flash > 0.0f) {
        const glm::vec3 flashColor(0.55f, 0.60f, 0.85f);
        sky.ambientUp += flashColor * flash * 0.9f;
        sky.ambientDown += flashColor * flash * 0.6f;
        sky.skyColor = glm::mix(sky.skyColor, flashColor, flash * 0.5f);
    }
    glUniform3fv(glGetUniformLocation(shaderProgramID, "lightDir"), 1, glm::value_ptr(sky.lightDir));
    glUniform3fv(glGetUniformLocation(shaderProgramID, "lightColor"), 1, glm::value_ptr(sky.lightColor));
    glUniform3fv(glGetUniformLocation(shaderProgramID, "ambientUp"), 1, glm::value_ptr(sky.ambientUp));
    glUniform3fv(glGetUniformLocation(shaderProgramID, "ambientDown"), 1, glm::value_ptr(sky.ambientDown));

    // --- 헤드라이트: 밤이 되면 켜짐 ---
    UpdateHeadlight(sky.dayAmount);

    // --- 그림자 맵: 해/달에서 본 깊이를 먼저 기록 ---
    RenderShadowMap(sky, transformLoc);

    glClearColor(sky.skyColor.r, sky.skyColor.g, sky.skyColor.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // --- 메인 화면: 비행기 위치/방향 기준으로 1인칭 또는 3인칭 (V키로 전환) ---
    int width, height;
    glfwGetFramebufferSize(glfwGetCurrentContext(), &width, &height);
    if (width <= 0 || height <= 0) return; // 최소화 상태
    float aspect = (float)width / (float)height;
    glViewport(0, 0, width, height);
    glm::mat4 viewProj = GetProjectionMatrix(aspect) * GetViewMatrix();
    // 탑승 연출 중에는 비행기 오른쪽 앞에서 계단과 승객을 보는 카메라 (HUD/hud.cpp)
    if (IsBoardingActive())
        viewProj = glm::perspective(glm::radians(50.0f), aspect, 0.1f, 3200.0f) * GetBoardingViewMatrix();
    DrawWorld(viewProj, transformLoc);

    // --- 1인칭일 때만: 오른쪽 아래 미니 뷰포트에 3인칭 시점 (viewport.cpp). 탑승 연출 중에는 안 그림 ---
    if (GetViewMode() == ViewMode::FirstPerson && !IsBoardingActive())
        DrawThirdPersonViewport(width, height, transformLoc);

    // --- 항상: 오른쪽 위 원형 미니맵 (viewport.cpp) ---
    DrawMinimap(width, height, transformLoc);

    // --- 맨 위: 인벤토리·아이템 효과 글자 (HUD/hud.cpp) ---
    DrawHud(width, height, transformLoc);
}
