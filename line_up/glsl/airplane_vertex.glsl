#version 330 core
layout (location = 0) in vec3 vPosition; // 정점 위치 (Attribute Index 0)
layout (location = 1) in vec4 vColor;    // 정점 색상 (Attribute Index 1). rgb만 주면 a = 1 (불투명)
layout (location = 2) in vec3 vNormal;   // 정점 법선 (Attribute Index 2). 배열이 없으면 (0,0,0) = 조명 없음

out vec4 out_Color;
out vec3 out_Normal;      // 월드 좌표계 법선
out vec4 out_ShadowCoord; // 그림자 맵에서의 위치 (빛에서 본 좌표)
out vec3 out_WorldPos;    // 월드 좌표 위치 (헤드라이트 거리/각도 계산용)

uniform mat4 transform;    // viewProj * model (기존과 같음)
uniform mat4 viewProjInv;  // inverse(viewProj): transform에서 model만 다시 꺼내기 위해 사용
uniform mat4 shadowMatrix; // bias * lightViewProj * inverse(viewProj): 화면 좌표 → 그림자 맵 좌표

void main()
{
    gl_Position = transform * vec4(vPosition, 1.0);
    out_Color = vColor;

    // model = inverse(viewProj) * (viewProj * model)
    // 늘이거나 줄인 상자도 법선이 틀어지지 않게 역전치 행렬을 곱함
    mat4 model4 = viewProjInv * transform;
    mat3 model = mat3(model4);
    out_WorldPos = (model4 * vec4(vPosition, 1.0)).xyz;
    out_Normal = transpose(inverse(model)) * vNormal;
    if (dot(vNormal, vNormal) < 1e-6) out_Normal = vec3(0.0); // 법선 없는 정점(선, 해, 달)은 조명 없음

    // 같은 점을 빛(해/달)에서 본 위치. 그림자 맵의 깊이와 비교해서 그림자인지 판단
    out_ShadowCoord = shadowMatrix * gl_Position;
}
