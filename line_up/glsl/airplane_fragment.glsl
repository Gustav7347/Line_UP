#version 330 core
in vec4 out_Color;
in vec3 out_Normal;
in vec4 out_ShadowCoord;
out vec4 FragColor;

uniform vec3 lightDir;    // 물체에서 지금 떠 있는 광원(해 또는 달) 쪽 방향 (정규화됨)
uniform vec3 lightColor;  // 광원 빛 (해: 밝은 햇빛 / 노을: 주황 / 달: 약한 푸른빛)
uniform vec3 ambientUp;   // 위를 보는 면의 주변광 (낮엔 밝고 밤엔 어두움)
uniform vec3 ambientDown; // 아래를 보는 면의 주변광

uniform sampler2DShadow shadowMap; // 빛에서 본 깊이 (그림자 맵)
uniform bool useShadow;            // 그림자 맵을 만드는 중에는 false

// 0 = 빛을 받음, 1 = 완전히 그림자
float ShadowAmount(float slope)
{
    vec3 p = out_ShadowCoord.xyz / out_ShadowCoord.w;
    // 그림자 맵 범위 밖은 그림자 없음
    if (p.x <= 0.0 || p.x >= 1.0 || p.y <= 0.0 || p.y >= 1.0 || p.z >= 1.0) return 0.0;

    // 비스듬히 빛을 받는 면일수록 자기 그림자 줄무늬(shadow acne)가 생기기 쉬워서 bias를 키움
    float bias = mix(0.0004, 0.0025, slope);
    vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0));
    float lit = 0.0;
    // 주변 3x3을 같이 봐서 그림자 경계를 부드럽게 (PCF)
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
            lit += texture(shadowMap, vec3(p.xy + vec2(x, y) * texel, p.z - bias));
    return 1.0 - lit / 9.0;
}

void main()
{
    vec3 base = out_Color.rgb;

    // 법선이 없으면 (좌표축, 경계선, 해, 달, 테두리) 원래 색 그대로
    if (dot(out_Normal, out_Normal) < 1e-6) {
        FragColor = out_Color;
        return;
    }

    vec3 n = normalize(out_Normal);

    // 주변광: 위를 보는 면은 하늘빛, 아래를 보는 면은 조금 어둡게
    float up = n.y * 0.5 + 0.5;
    vec3 ambient = mix(ambientDown, ambientUp, up);

    // 난반사: 광원을 정면으로 볼수록 밝음
    float ndotl = dot(n, lightDir);
    float diffuse = max(ndotl, 0.0);

    // 그림자 안이면 직접 오는 빛(난반사)을 막고 주변광도 조금 줄임
    // → 해가 낮게 깔려 난반사가 약해지는 해 질 녘에도 길게 늘어진 그림자가 잘 보임
    //   빛이 약한 달밤에는 그림자도 옅어지고, 해/달이 지평선에 닿으면 그림자가 사라짐
    float shadow = 0.0;
    if (useShadow && ndotl > 0.0)
        shadow = ShadowAmount(1.0 - clamp(ndotl, 0.0, 1.0));
    float lightStrength = clamp(max(lightColor.r, max(lightColor.g, lightColor.b)), 0.0, 1.0);
    ambient *= 1.0 - 0.4 * shadow * lightStrength;
    diffuse *= 1.0 - shadow;

    vec3 color = base * (ambient + lightColor * diffuse * 0.6);
    FragColor = vec4(min(color, vec3(1.0)), out_Color.a);
}
