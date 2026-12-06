#pragma once
#include <GL/glew.h>
#include <glm/glm.hpp>

const glm::vec3 START_AIRPORT_POS = glm::vec3(0.0f, -0.5f, -48.0f);


const glm::vec3 DEST_AIRPORT_POS = glm::vec3(0.0f, 0.0f, 29400.0f);

void InitAirport();                                                // VAO/VBO 생성
void DrawAirport(const glm::mat4& viewProj, GLuint transformLoc);  // 출발 + 목적지 공항 그리기

void DrawDestinationGuides(const glm::mat4& viewProj, GLuint transformLoc);

void DrawAirlinerModel(const glm::mat4& mvp, GLuint transformLoc, float length);
