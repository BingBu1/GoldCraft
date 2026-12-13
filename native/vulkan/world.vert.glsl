#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec4 color;
layout(location = 0) out vec4 surfaceColor;
layout(push_constant) uniform Camera {
    mat4 clipFromWorld;
} camera;

void main() {
    gl_Position = camera.clipFromWorld * vec4(position, 1);
    surfaceColor = color;
}
