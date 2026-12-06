#version 460 core
// Level geometry and dynamic boxes (renderer's SceneVertex layout).
layout(location = 0) in vec3  aPos;
layout(location = 1) in vec3  aNormal;
layout(location = 2) in vec3  aColor;
layout(location = 3) in float aMat;
layout(location = 4) in vec4  aObj;   // xyz: position the surface pattern is sampled at; w: 1 = fixed to the object, 0 = fixed to the world

uniform mat4 uViewProj;
uniform mat4 uModel;        // identity, except camera space -> world for the viewmodel

out vec3     vWorld;
out vec3     vNormal;
out vec3     vColor;
out vec3     vNoise;
flat out float vLocal;
flat out int vMat;
out vec2 vUV;

void main() {
    vec4 w  = uModel * vec4(aPos, 1.0);
    vWorld  = w.xyz;
    vNormal = mat3(uModel) * aNormal;
    vColor  = aColor;
    // Level geometry samples its textures and grit from its world position. Anything that moves (a
    // vehicle, an enemy, a weapon) carries its own coordinates so the pattern stays on the surface.
    vNoise  = aObj.xyz;
    vLocal  = aObj.w;
    vMat    = int(aMat + 0.5);
    vUV     = vec2(0.0);
    gl_Position = uViewProj * w;
}
