#version 450 core

layout(location = 0) in vec3 world_position;
layout(location = 1) in vec3 world_normal;

layout(location = 0) out vec4 out_color;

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

vec3 safeNormalize(vec3 value) {
    float length_squared = dot(value, value);

    return value * inversesqrt(
        max(length_squared, 0.000001)
    );
}

void main() {
    vec3 N = safeNormalize(world_normal);

    // Меняем направление лучей на направление к свету.
    vec3 L = safeNormalize(-u.light_direction.xyz);

    vec3 V = safeNormalize(
        u.camera_position.xyz - world_position
    );

    vec3 H = safeNormalize(L + V);

    float diffuse_factor = max(dot(N, L), 0.0);

    float specular_factor = 0.0;

    if (diffuse_factor > 0.0) {
        specular_factor = pow(
            max(dot(N, H), 0.0),
            u.specular_shininess.w
        );
    }

    vec3 diffuse =
        u.albedo.rgb * diffuse_factor;

    vec3 specular =
        u.specular_shininess.rgb * specular_factor;

    vec3 direct_light =
        (diffuse + specular) *
        diffuse_factor *
        u.light_color.rgb;

    vec3 ambient_light =
        u.albedo.rgb * u.ambient.rgb;

    out_color = vec4(
        ambient_light + direct_light,
        1.0
    );
}