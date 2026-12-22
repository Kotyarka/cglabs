#version 450 core

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;

layout(location = 0) out vec3 world_position;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec2 fragment_uv;
layout(location = 3) out vec4 shadow_position; // ЛР4: передаём во фрагментный шейдер позицию в clip-пространстве света до деления на w; location совпадает на обеих стадиях.

layout(std140, set = 0, binding = 0) uniform SceneUniforms {
    mat4 view_projection;
    mat4 shadow_projection; // ЛР4: добавляем матрицу света в то же место std140-блока, что в SceneUniforms CPU и fragment shader.

    vec4 camera_position;
    vec4 light_direction;
    vec4 light_color;
    vec4 ambient;

    uvec4 light_counts;
} scene_uniforms;

layout(std140, set = 1, binding = 0) uniform ModelUniforms {
    mat4 model;

    vec4 albedo;
    vec4 specular_shininess;
} model_uniforms;

void main() {
    vec4 position = model_uniforms.model * vec4(in_position, 1.0);
    fragment_uv = in_uv;
    world_position = position.xyz;
    shadow_position = scene_uniforms.shadow_projection * position; // ЛР4: преобразуем уже мировую позицию матрицей projection * view света для последующего поиска фрагмента на карте глубины.

    mat3 normal_matrix = transpose(inverse(mat3(model_uniforms.model)));
    world_normal = normal_matrix * in_normal;

    gl_Position = scene_uniforms.view_projection * position;
}
