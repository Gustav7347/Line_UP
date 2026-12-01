#version 330 core
// 화면 전체를 덮는 삼각형 1개 (정점 버퍼 없이 gl_VertexID로 위치를 만듦)
// 각 화면 점에서 카메라가 바라보는 방향을 구해 큐브맵을 그 방향으로 읽음

out vec3 viewRay; // 이 화면 점으로 뻗는 시선 방향 (월드 좌표)

uniform mat4 viewProjInv; // inverse(projection * view)

void main()
{
    vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    gl_Position = vec4(p, 0.0, 1.0);

    // 화면 점을 가까운 면(z=-1)과 먼 면(z=1)으로 되돌려서 두 점을 잇는 방향 = 시선
    vec4 nearPoint = viewProjInv * vec4(p, -1.0, 1.0);
    vec4 farPoint = viewProjInv * vec4(p, 1.0, 1.0);
    viewRay = farPoint.xyz / farPoint.w - nearPoint.xyz / nearPoint.w;
}
