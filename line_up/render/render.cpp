#include "render.h"
#include "airplane.h"
#include "map.h"
#include "camera.h"
#include "viewport.h"
#include "title.h"
#include "airport.h"

#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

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

    switch (key) {
    case GLFW_KEY_ESCAPE: glfwSetWindowShouldClose(window, GLFW_TRUE); break;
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

    // --- 반투명 구름: 불투명한 것을 다 그린 뒤 마지막에 (map.cpp) ---
    if (showSky) DrawClouds(viewProj, transformLoc);
}

void DrawScene() {
    glUseProgram(shaderProgramID);
    GLuint transformLoc = glGetUniformLocation(shaderProgramID, "transform");
    glEnable(GL_DEPTH_TEST);

    // --- 낮/밤: 지금 떠 있는 해 또는 달의 방향, 빛 세기, 주변광 (map.cpp) ---
    SkyLighting sky = GetSkyLighting();
    glUniform3fv(glGetUniformLocation(shaderProgramID, "lightDir"), 1, glm::value_ptr(sky.lightDir));
    glUniform3fv(glGetUniformLocation(shaderProgramID, "lightColor"), 1, glm::value_ptr(sky.lightColor));
    glUniform3fv(glGetUniformLocation(shaderProgramID, "ambientUp"), 1, glm::value_ptr(sky.ambientUp));
    glUniform3fv(glGetUniformLocation(shaderProgramID, "ambientDown"), 1, glm::value_ptr(sky.ambientDown));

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
    DrawWorld(viewProj, transformLoc);

    // --- 1인칭일 때만: 오른쪽 아래 미니 뷰포트에 3인칭 시점 (viewport.cpp) ---
    if (GetViewMode() == ViewMode::FirstPerson)
        DrawThirdPersonViewport(width, height, transformLoc);

    // --- 항상: 오른쪽 위 원형 미니맵 (viewport.cpp) ---
    DrawMinimap(width, height, transformLoc);
}
