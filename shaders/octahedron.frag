#version 450 core

layout(location = 0) in vec3 world_position;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec2 fragment_uv;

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

layout(set = 1, binding = 1) uniform sampler2D albedo_texture;

struct PointLight {
    vec4 position;
    vec4 color;
};

struct SpotLight {
    vec4 position;
    vec4 color;
    vec4 direction;
    vec4 angles;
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

vec3 blinnPhong(
    vec3 N,
    vec3 L,
    vec3 V,
    vec3 light_energy,
    vec3 albedo
) {
    float diffuse_factor = max(dot(N, L), 0.0);

    if (diffuse_factor <= 0.0) {
        return vec3(0.0);
    }

    vec3 H = safeNormalize(L + V);

    float specular_factor = pow(
        max(dot(N, H), 0.0),
        model_uniforms.specular_shininess.w
    );

    vec3 diffuse =
        albedo * diffuse_factor;

    vec3 specular =
        model_uniforms.specular_shininess.rgb * specular_factor;

    return
        (diffuse + specular) *
        diffuse_factor *
        light_energy;
}

void main() {
    vec3 albedo = texture(albedo_texture, fragment_uv).rgb;
    vec3 N = safeNormalize(world_normal);

    vec3 V = safeNormalize(
        scene_uniforms.camera_position.xyz - world_position
    );

    vec3 directional_L =
        safeNormalize(-scene_uniforms.light_direction.xyz);

    vec3 direct_light = blinnPhong(
        N,
        directional_L,
        V,
        scene_uniforms.light_color.rgb,
        albedo
    );

    for (uint i = 0; i < scene_uniforms.light_counts.x; ++i) {
        vec3 to_light =
            point_lights[i].position.xyz - world_position;

        float distance_squared =
            dot(to_light, to_light);

        vec3 L = safeNormalize(to_light);

        float attenuation =
            1.0 / max(distance_squared, 0.000001);

        vec3 light_energy =
            point_lights[i].color.rgb *
            point_lights[i].color.w *
            attenuation;

        direct_light += blinnPhong(
            N,
            L,
            V,
            light_energy,
            albedo
        );
    }

    for (uint i = 0; i < scene_uniforms.light_counts.y; ++i) {
        SpotLight light = spot_lights[i];

        vec3 to_light = light.position.xyz - world_position;
        float distance_squared = dot(to_light, to_light);
        vec3 L = safeNormalize(to_light);
        vec3 axis = safeNormalize(light.direction.xyz);
        float theta = dot(axis, -L);
        float inner_cos = cos(radians(light.angles.x));
        float outer_cos = cos(radians(light.angles.y));

        float cone_factor;
        if (inner_cos > outer_cos) {
            cone_factor = clamp(
                (theta - outer_cos) / (inner_cos - outer_cos),
                0.0, 1.0
            );
        } else {
            cone_factor = theta >= outer_cos ? 1.0 : 0.0;
        }

        float attenuation = 1.0 / max(distance_squared, 0.000001);
        vec3 light_energy = light.color.rgb * light.color.w *
                            attenuation * cone_factor;

        direct_light += blinnPhong(N, L, V, light_energy, albedo);
    }

    vec3 ambient_light =
        albedo *
        scene_uniforms.ambient.rgb;

    out_color = vec4(
        ambient_light + direct_light,
        1.0
    );
}
