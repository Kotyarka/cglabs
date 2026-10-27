#version 450 core

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;

layout(location = 0) out vec3 world_position;
layout(location = 1) out vec3 world_normal;

layout(std140, set = 0, binding = 0) uniform GlobalUniforms {
    mat4 model;
    mat4 view_projection;

    vec4 camera_position;
    vec4 light_direction;
    vec4 light_color;
    vec4 ambient;
    vec4 albedo;
    vec4 specular_shininess;
} u;

void main() {
    vec4 position = u.model * vec4(in_position, 1.0);

    world_position = position.xyz;

    mat3 normal_matrix = transpose(inverse(mat3(u.model)));
    world_normal = normal_matrix * in_normal;

    gl_Position = u.view_projection * position;
}