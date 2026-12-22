#version 450 core

layout(location = 0) in vec3 world_position;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec2 fragment_uv;
layout(location = 3) in vec4 shadow_position; // ЛР4: принимаем интерполированную clip-позицию света из location 3 вершинного шейдера для определения тени.

layout(location = 0) out vec4 out_color;

layout(std140, set = 0, binding = 0) uniform SceneUniforms {
    mat4 view_projection;
    mat4 shadow_projection; // ЛР4: сохраняем совпадение std140-блока с CPU и vertex shader; сама матрица применяется в вершинной стадии.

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
layout(set = 0, binding = 3) uniform sampler2DShadow shadow_texture; // ЛР4: set 0, binding 3 ссылается на depth map и сравнивающий sampler; texture() возвращает видимость по LESS.

layout(push_constant) uniform SamplingPushConstants {
    float time;
    uint enabled;
} sampling;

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

vec3 sampleAlbedo() {
    // The decorative tree uses a solid material instead of an image. // ЛР4: декоративная ёлка использует постоянное альбедо материала вместо PNG; следующий режим отделяет её от волн и обычной текстуры.
    if (sampling.enabled == 2u) { // ЛР4: значение enabled = 2 теперь обозначает сплошной материал, который CPU задаёт кроне и стволу.
        return model_uniforms.albedo.rgb; // ЛР4: берём RGB из ModelUniforms текущей модели: зелёный для кроны и коричневый для ствола.
    } // ЛР4: завершаем ранний возврат сплошного цвета; остальные объекты используют прежние текстурные ветви.
    if (sampling.enabled == 0u) {
        return texture(albedo_texture, fragment_uv).rgb;
    }

    float t = sampling.time;
    vec2 uv1 = fragment_uv + vec2(
        0.04 * sin(fragment_uv.y * 12.0 + t),
        0.03 * sin(fragment_uv.x * 12.0 + t * 0.8)
    );
    vec2 uv2 = fragment_uv * 1.5 + vec2(
        0.03 * sin(fragment_uv.y * 9.0 - t * 0.7) - t * 0.025,
        0.03 * sin(fragment_uv.x * 9.0 - t) + t * 0.015
    );

    vec3 first = texture(albedo_texture, uv1).rgb;
    vec3 second = texture(albedo_texture, uv2).rgb;
    vec3 blended = mix(first, second, 0.5);

    vec3 tint = vec3(0.85) + 0.15 * sin(
        vec3(t * 0.7) + vec3(0.0, 2.1, 4.2)
    );
    return blended * tint;
}

float sunVisibility() { // ЛР4: вычисляем видимость только направленного источника по карте, записанной в первом проходе кадра.
    vec3 projected = shadow_position.xyz / shadow_position.w; // ЛР4: выполняем перспективное деление clip-позиции света, получая NDC; у используемой ортографической проекции w равен 1.
    vec2 uv = projected.xy * 0.5 + 0.5; // ЛР4: переводим XY из диапазона NDC [−1, 1] в UV карты [0, 1]; глубина Vulkan уже находится в [0, 1].
    if (projected.z <= 0.0 || projected.z >= 1.0 || // ЛР4: проверяем выход глубины за рабочий интервал карты; такие фрагменты не должны получать ложные тени.
        any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) { // ЛР4: также проверяем выход любой UV-компоненты за карту, чтобы не переносить тени за охваченную светом область.
        return 1.0; // ЛР4: вне области карты возвращаем полную видимость солнца; отсутствие данных трактуется как отсутствие тени.
    } // ЛР4: завершаем обработку фрагментов за пределами объёма света; далее координаты пригодны для сравнения.
    return texture(shadow_texture, vec3(uv, projected.z)); // ЛР4: передаём UV и reference depth в sampler2DShadow; LESS сравнивает глубину с картой, LINEAR может дать промежуточную видимость.
} // ЛР4: завершаем вычисление видимости; результат затем масштабирует только солнечное прямое освещение.

void main() {
    vec3 albedo = sampleAlbedo();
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
    ) * sunVisibility(); // ЛР4: умножаем вклад направленного света на видимость; ambient, point lights и spot lights этой картой не затеняются.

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
