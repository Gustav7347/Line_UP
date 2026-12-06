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
#include "sound.h"


static void ReturnToTitle() {
    ResetAirplane();
    ResetWeather();
    ResetItems();
    ResetDayNight();
    ResetSound(); // 엔진·빗소리 끄고 다음 판에 다시 시동부터 (sound/sound.cpp)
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
    InitMap();
    InitWeather(); // 비/우박 파티클 (obstacle.cpp)
    InitItems();   // 황금 구름 + 아이템 (HUD/hud.cpp)
    InitTitle(); // 타이틀 이미지 로드
    InitSound(); // 효과음·엔진·빗소리 mp3 로드 (sound/sound.cpp)
    glfwSetKeyCallback(window, key_callback);

    double previousTime = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        double currentTime = glfwGetTime();
        float deltaTime = std::min(static_cast<float>(currentTime - previousTime), 0.05f);
        previousTime = currentTime;

        // ESC 설정 창 (HUD/hud.cpp): 마우스 처리, "메뉴 화면으로"를 눌렀으면 메뉴로, "게임 종료"면 창을 닫음
        UpdatePauseMenu(window);
        if (TakeReturnToMenuRequest()) ReturnToTitle();
        if (TakeQuitGameRequest()) { glfwSetWindowShouldClose(window, GLFW_TRUE); continue; }
        const bool paused = IsPauseMenuOpen() && !IsTitleActive();
        UpdateSound(deltaTime, !paused && glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS); // 엔진·빗소리 크기, 내구도·추락 소리

        if (IsTitleActive()) {
            if (IsPauseMenuOpen()) ClosePauseMenu();
            DrawTitle();
        }
        else if (paused) {
            DrawScene(); // 설정 창이 열려 있는 동안은 아무것도 움직이지 않음 (화면만 그대로 그리고 그 위에 창)
        }
        else if (IsBoardingActive()) {
            // 타이틀에서 Enter → 승객 탑승 연출 → 안내 문구 → 그다음부터 조종 (HUD/hud.cpp)
            // 도착 공항에서 승객이 내릴 때도 같은 연출을 씀
            UpdateBoarding(deltaTime);
            if (IsDeplaning()) { // 엔진 불·연기, 아이템 효과, 해와 달이 멈춰 보이지 않게
                UpdateWeather(deltaTime);
                UpdateItems(deltaTime);
                UpdateDayNight(deltaTime);
                UpdateSpeedEffects(deltaTime);
            }
            DrawScene();
            if (IsDeplaningFinished()) ReturnToTitle();
        }
        else if (IsAirplaneCrashing()) {
            // 내구도 0: 조종 불가, 추락하면서 GAME OVER → 잠시 뒤 메뉴로
            UpdateAirplaneCrash(deltaTime);
            UpdateWeather(deltaTime);
            UpdateItems(deltaTime);
            UpdateDayNight(deltaTime);
            UpdateSpeedEffects(deltaTime);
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
            UpdateSpeedEffects(deltaTime); // 빠를수록 바람 줄, 비행운, 넓은 화각, 떨림 (render.cpp)
            UpdateArrival(deltaTime);  // 도착 공항에 멈추면 승객이 내리기 시작 (HUD/hud.cpp)
            DrawScene();
        }

        glfwSwapBuffers(window);
    }

    ShutdownSound();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
