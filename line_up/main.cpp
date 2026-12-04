#include <GL/glew.h>
#include <GL/glfw3.h>
#include <algorithm>

#include "render.h"
#include "airplane.h"
#include "map.h"
#include "title.h"
#include "airport.h"
#include "obstacle.h"
#include "hud.h"

// 추락한 뒤: 모든 것을 처음 상태로 되돌리고 타이틀(메뉴) 화면으로
static void ReturnToTitle() {
    ResetAirplane();
    ResetWeather();
    ResetItems();
    ResetDayNight();
    ShowTitle();
}

int main() {
    if (!glfwInit()) return -1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    // 각자 모니터 해상도에 맞춰 전체화면으로 생성
    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = glfwGetVideoMode(monitor);
    glfwWindowHint(GLFW_RED_BITS, mode->redBits);
    glfwWindowHint(GLFW_GREEN_BITS, mode->greenBits);
    glfwWindowHint(GLFW_BLUE_BITS, mode->blueBits);
    glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
    glfwWindowHint(GLFW_STENCIL_BITS, 8); // 원형 미니맵에 스텐실 버퍼 사용

    GLFWwindow* window = glfwCreateWindow(mode->width, mode->height, "Line UP!", monitor, nullptr);
    if (!window) { glfwTerminate(); return -1; }

    glfwMakeContextCurrent(window);
    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) return -1;

    InitShader();
    InitAirplane();
    InitAirport();  // 출발 공항 VAO 생성
    InitAxis();
    InitMap();
    InitWeather(); // 비/우박 파티클 (obstacle.cpp)
    InitItems();   // 황금 구름 + 아이템 (HUD/hud.cpp)
    InitTitle(); // 타이틀 이미지 로드
    glfwSetKeyCallback(window, key_callback);

    double previousTime = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        double currentTime = glfwGetTime();
        float deltaTime = std::min(static_cast<float>(currentTime - previousTime), 0.05f);
        previousTime = currentTime;

        if (IsTitleActive()) {
            DrawTitle();
        }
        else if (IsBoardingActive()) {
            // 타이틀에서 Enter → 승객 탑승 연출 → 안내 문구 → 그다음부터 조종 (HUD/hud.cpp)
            UpdateBoarding(deltaTime);
            DrawScene();
        }
        else if (IsAirplaneCrashing()) {
            // 내구도 0: 조종 불가, 추락하면서 GAME OVER → 잠시 뒤 메뉴로
            UpdateAirplaneCrash(deltaTime);
            UpdateWeather(deltaTime);
            UpdateItems(deltaTime);
            UpdateDayNight(deltaTime);
            DrawScene();
            if (IsCrashFinished()) ReturnToTitle();
        }
        else {
            UpdateAirplane(deltaTime,
                glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_Q) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS);
            UpdateWeather(deltaTime);  // 비 구간, 우박 낙하·충돌 (obstacle.cpp)
            UpdateItems(deltaTime);    // 황금 구름 통과 → 아이템 획득, 아이템 효과 남은 시간 (HUD/hud.cpp)
            UpdateDayNight(deltaTime); // 해와 달 공전 (map.cpp, DAY_NIGHT_PERIOD초에 한 바퀴)
            DrawScene();
        }

        glfwSwapBuffers(window);
    }

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
