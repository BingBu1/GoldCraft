#version 450
layout(location = 0) in vec4 surfaceColor;
layout(location = 1) in vec2 surfaceUv;
layout(location = 2) flat in vec4 materialRect;
layout(location = 3) in vec2 surfaceLightUv;
layout(location = 0) out vec4 pixel;
layout(set = 0, binding = 0) uniform sampler2D materials;
layout(set = 0, binding = 1) uniform sampler2D lighting;

void main() {
    if (materialRect.z == 0) {
        pixel = surfaceColor;
        return;
    }
    vec2 gradientX = dFdx(surfaceUv);
    vec2 gradientY = dFdy(surfaceUv);
    vec2 pixelSize = 1.0 / vec2(textureSize(materials, 0));
    vec2 gradientScale = materialRect.zw * pixelSize;
    vec4 base = textureGrad(materials, (materialRect.xy + fract(surfaceUv) * materialRect.zw) * pixelSize,
                            gradientX * gradientScale, gradientY * gradientScale);
    if (base.a < 0.5) discard;
    vec3 light = texture(lighting, surfaceLightUv / vec2(textureSize(lighting, 0))).rgb;
    pixel = vec4(base.rgb * light, 1);
}
