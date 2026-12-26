#version 330
in vec2 fragTexCoord;
out vec4 finalColor;

uniform sampler2D srcTex;
uniform vec2 srcSize;
// 3x3 homogeneous grid nodes, row-major: j = v row (0 top .. 2 bottom),
// i = u col (0 left .. 2 right). Each is (lambda*x, lambda*y, lambda).
uniform vec3 gridP[9];

vec3 lagrange3(float t) {
    // Nodes at t = 0, 0.5, 1
    return vec3(
        2.0*(t - 0.5)*(t - 1.0),
        4.0*t*(1.0 - t),
        2.0*t*(t - 0.5)
    );
}

void main() {
    vec2 uvNorm = fragTexCoord;
    vec3 lu = lagrange3(uvNorm.x);
    vec3 lv = lagrange3(uvNorm.y);

    vec3 S = vec3(0.0);
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++)
            S += gridP[j*3 + i] * lu[i] * lv[j];

    if (abs(S.z) < 0.00001) {
        finalColor = vec4(0.0);
        return;
    }
    vec2 srcPx = S.xy / S.z;
    if (srcPx.x < 0.0 || srcPx.x > srcSize.x ||
        srcPx.y < 0.0 || srcPx.y > srcSize.y) {
        finalColor = vec4(0.0);
        return;
    }
    vec2 uv = srcPx / srcSize;
    uv.y = 1.0 - uv.y;
    finalColor = texture(srcTex, uv);
}
