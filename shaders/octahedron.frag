#version 450 core

layout(location = 0) in vec3 world_position;
layout(location = 1) in vec3 world_normal;

layout(location = 0) out vec4 out_color;

layout(std140, set = 0, binding = 0) uniform SceneUniforms {
    mat4 view_projection;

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

struct PointLight {
    vec4 position;
    vec4 color;
};

struct SpotLight {
    vec4 position;
    vec4 color;
    vec4 direction_angle;
};

layout(std430, set = 0, binding = 1) readonly buffer PointLights {
    PointLight point_lights[];
};

layout(std430, set = 0, binding = 2) readonly buffer SpotLights {
    SpotLight spot_lights[];
};

vec3 safeNormalize(vec3 value) {
    float length_squared = dot(value, value);

    return value * inversesqrt(
        max(length_squared, 0.000001)
    );
}

void main() {
    vec3 N = safeNormalize(world_normal);

    // Меняем направление лучей на направление к свету.
    vec3 L = safeNormalize(-scene_uniforms.light_direction.xyz);

    vec3 V = safeNormalize(
        scene_uniforms.camera_position.xyz - world_position
    );

    vec3 H = safeNormalize(L + V);

    float diffuse_factor = max(dot(N, L), 0.0);

    float specular_factor = 0.0;

    if (diffuse_factor > 0.0) {
        specular_factor = pow(
            max(dot(N, H), 0.0),
            model_uniforms.specular_shininess.w
        );
    }

    vec3 diffuse =
        model_uniforms.albedo.rgb * diffuse_factor;

    vec3 specular =
        model_uniforms.specular_shininess.rgb * specular_factor;

    vec3 direct_light =
        (diffuse + specular) *
        diffuse_factor *
        scene_uniforms.light_color.rgb;

    vec3 ambient_light =
        model_uniforms.albedo.rgb * scene_uniforms.ambient.rgb;

    out_color = vec4(
        ambient_light + direct_light,
        1.0
    );
}
