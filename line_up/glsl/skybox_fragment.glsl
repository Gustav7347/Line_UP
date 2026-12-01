#version 330 core
in vec3 viewRay;
out vec4 FragColor;

uniform samplerCube daySky;   // 낮 하늘 (파란 하늘 + 옅은 새털구름)
uniform samplerCube nightSky; // 밤 하늘 (별 + 은하수)
uniform float dayAmount;      // 0 = 밤, 1 = 낮 (map.cpp GetSkyLighting)
uniform float duskAmount;     // 해가 지평선 근처일수록 1 (노을)
uniform vec3 sunDir;          // 비행기 → 해 방향
uniform float fogAmount;      // 비 구간 안개 (1이면 하늘도 안개 색으로 가득)
uniform vec3 fogColor;

void main()
{
    vec3 dir = normalize(viewRay);
    vec3 dayColor = texture(daySky, dir).rgb;
    vec3 nightColor = texture(nightSky, dir).rgb;

    // 낮 ↔ 밤: 해가 지면 낮 하늘이 어두워지면서 밤 하늘(별)이 점점 드러남
    vec3 color = mix(nightColor, dayColor, dayAmount);

    // 노을: 지평선 근처, 특히 해가 있는 쪽 하늘을 주황빛으로 물들임
    vec2 flatDir = dir.xz;
    vec2 flatSun = sunDir.xz;
    float sunSide = 0.5;
    if (dot(flatDir, flatDir) > 1e-6 && dot(flatSun, flatSun) > 1e-6)
        sunSide = 0.5 + 0.5 * dot(normalize(flatDir), normalize(flatSun));
    float horizon = 1.0 - smoothstep(0.0, 0.55, abs(dir.y));
    float glow = duskAmount * (0.25 + 0.75 * horizon) * (0.3 + 0.7 * sunSide);
    vec3 duskColor = vec3(0.93, 0.52, 0.34) * (0.45 + 0.55 * sunSide);
    color = mix(color, duskColor, glow * 0.75);

    // 안개 속에서는 하늘도 안개에 가려짐
    color = mix(color, fogColor, fogAmount);

    FragColor = vec4(color, 1.0);
}
