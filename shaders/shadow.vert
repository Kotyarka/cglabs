#version 450 // ЛР4: используем GLSL 4.50 для нового vertex-only шейдера построения карты глубины.
layout(location = 0) in vec3 in_position; // ЛР4: принимаем только локальную позицию вершины из location 0; нормали, UV и цвет теневому проходу не нужны.
layout(std140, set = 0, binding = 0) uniform ShadowUniforms { // ЛР4: отдельный UBO света в set 0, binding 0 соответствует shadow.uniforms и shadow.descriptor_set на CPU.
    mat4 shadow_projection; // ЛР4: матрица projection * view направленного света преобразует мировые координаты в clip-пространство карты.
} shadow_uniforms; // ЛР4: именуем блок shadow_uniforms; он содержит только одну матрицу, без остальных полей основной сцены.
layout(std140, set = 1, binding = 0) uniform ModelUniforms { // ЛР4: переиспользуем динамический UBO модели в set 1, binding 0; CPU выбирает объект через dynamic_offset.
    mat4 model; // ЛР4: model — первое поле существующего ModelUniforms; остальные поля материала в этом проходе не читаются.
} model_uniforms; // ЛР4: завершаем минимальное представление UBO модели, сохраняя смещение матрицы 0 как на CPU.
void main() { // ЛР4: начинаем единственную shader-функцию depth-only pipeline, без вычисления выходного цвета.
    gl_Position = shadow_uniforms.shadow_projection * // ЛР4: после получения мировой позиции применяем матрицу света; gl_Position задаёт координаты растеризации карты.
                  model_uniforms.model * vec4(in_position, 1.0); // ЛР4: сначала model преобразует локальную позицию в мировую; w = 1 включает перенос модели.
} // ЛР4: завершаем шейдер; rasterization и depth test сохранят ближайшую глубину в attachment без fragment shader.
