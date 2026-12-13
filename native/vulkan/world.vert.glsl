#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec4 color;
layout(location = 2) in vec2 baseUv;
layout(location = 3) in vec4 baseRect;
layout(location = 4) in vec2 lightUv;
layout(location = 0) out vec4 surfaceColor;
layout(location = 1) out vec2 surfaceUv;
layout(location = 2) flat out vec4 materialRect;
layout(location = 3) out vec2 surfaceLightUv;
layout(push_constant) uniform Camera {
    mat4 clipFromWorld;
} camera;

void main() {
    gl_Position = camera.clipFromWorld * vec4(position, 1);
    surfaceColor = color;
    surfaceUv = baseUv;
    materialRect = baseRect;
    surfaceLightUv = lightUv;
}
