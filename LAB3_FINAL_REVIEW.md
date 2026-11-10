# Итоговая лабораторная № 3: что требовалось и как изменён код

Документ охватывает **базовое задание, дополнительный пункт 1 и дополнительный пункт 2 с волнами**. Specular- и emissive-текстуры из пункта 3 не реализованы. Освещение, камера и модели предыдущей лабораторной сохранены; ниже объясняются изменения для текстурирования, а не повторяется вся лабораторная № 2.

В каждом пункте одинаковая структура: **что было с реальным кодом → что требует задание и почему → используемые понятия → все связанные изменения с кодом и результатом**.

## Как читать сравнения

- `0d9c739` — сохранённый в Git код лабораторной № 2. Он используется как проверяемая исходная точка; не все прежние незакоммиченные правки можно восстановить из Git, поэтому документ не выдаёт их за точное состояние этого коммита.
- `d0cb29d` — подключение LodePNG.
- `fddfc3a` — завершённая база лабораторной № 3.
- `bb540c8` — первый дополнительный пункт.
- **Текущий файл** — итоговый код с волнами, включая пока не закоммиченные изменения второго дополнительного пункта.

У старых фрагментов указаны коммит, файл и строки соответствующей версии. У итоговых — ссылка на текущий файл и актуальные номера строк. Исторический фрагмент можно проверить командой `git show КОММИТ:ПУТЬ`. Номера строк разных версий нельзя смешивать.

Если раньше функциональности не было, приведён ближайший реальный контекст и прямо указано отсутствие старой реализации. Вымышленные старые функции и условный код вместо истории не используются.

## Исходные материалы

- [Лабораторная № 3: текстурирование](Lab%20%233%20Texture%20mapping.pdf): страница 1 — общие условия; страница 2 — dynamic UBO, staging и начало базы; страница 3 — продолжение базы и дополнительные пункты.
- [Лекция 5: текстуры и сэмплирование](CG%20Lecture%20%235%20Textures%20and%20Sampling.pptx): координаты, интерполяция и фильтрация.
- [Лекция 5.2: реализация текстур](CG%20Lecture%20%235.2%20Textures%20and%20Sampling.pptx): изображения, sampler, staging, барьеры, дескрипторы и texture().
- [Лекция 6: dynamic UBO и push-константы](CG%20Lecture%20%236%20Dynamic%20UBOs%20and%20Push%20constants.pptx): слайды 2–11 — UBO, 13–15 — геометрия GPU, 16–18 — push-константы.

Раздел оценивания PDF содержит неоднозначность: там упомянуты «первые три дополнительных задания» для «4», но пункт 3 отдельно помечен «на оценку 5». Документ фиксирует выполненные требования и не делает вывода об оценке за их сочетание.

## Содержание изменений

1. Подключение загрузчика PNG и получение пикселей
2. Текстурные координаты: структура вершины, расчёт и передача в шейдеры
3. Создание изображения и выделение памяти GPU
4. Представление изображения и правила сэмплирования
5. Однократные команды загрузки и ожидание завершения
6. Загрузка пикселей: staging, два барьера и копирование
7. Перенос вершин и индексов в device-local буферы
8. Один динамический UBO: хранение, выравнивание и выделение
9. Дескрипторы базы: dynamic UBO и изображение в одном наборе
10. Обновление общего UBO каждый кадр
11. Выбор участка UBO при рисовании
12. Замена сплошного альбедо текстурным во всём освещении и интерфейсе
13. Дополнительный пункт 1: коллекция ресурсов и загрузка всех PNG
14. Дополнительный пункт 1: пул, выделение и запись наборов для всех текстур
15. Дополнительный пункт 1: состояние объекта, интерфейс и привязка при рисовании
16. Дополнительный пункт 2: блок push-констант и его описание конвейеру
17. Дополнительный пункт 2: время, переключатель и передача перед каждым draw
18. Дополнительный пункт 2: обе формулы волновых UV
19. Дополнительный пункт 2: две выборки, смешивание, модуляция и возврат в освещение
20. Пути ресурсов, копирование файлов и воспроизводимая сборка
21. Освобождение ресурсов с учётом всех замен

## 1. Подключение загрузчика PNG и получение пикселей

### Что было

В лабораторной № 2 изображений не было: цвет поверхности поступал из uniform-структуры. Это видно по источнику diffuse, а в сборке были подключены исходники интерфейса без PNG-декодера.

**Источник кода:** Git `0d9c739:shaders/octahedron.frag`, строки 73–77.

```glsl
    vec3 diffuse =
        model_uniforms.albedo.rgb * diffuse_factor;

    vec3 specular =
        model_uniforms.specular_shininess.rgb * specular_factor;
```

**Источник кода:** Git `0d9c739:CMakeLists.txt`, строки 73–81.

```cmake
target_sources(${PROJECT_NAME} PRIVATE
	${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
	${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
	${imgui_SOURCE_DIR}/imgui.cpp
	${imgui_SOURCE_DIR}/imgui_draw.cpp
	${imgui_SOURCE_DIR}/imgui_tables.cpp
	${imgui_SOURCE_DIR}/imgui_widgets.cpp
	${imgui_SOURCE_DIR}/imgui_demo.cpp
)
```



### Что нужно сделать и почему

[Задание, страница 1](Lab%20%233%20Texture%20mapping.pdf#page=1): изображения нужно читать из файловой системы с помощью сторонней библиотеки. PNG сжат, поэтому его байты нельзя сразу использовать как массив цветов. [Лекция 5.2, слайд 4](CG%20Lecture%20%235.2%20Textures%20and%20Sampling.pptx) предлагает LodePNG.

### Что должно быть использовано: определения

- **PNG** — формат хранения сжатого изображения в файле
- **Декодирование** — преобразование файла в массив пикселей и размеры изображения
- **LodePNG** — использованная библиотека декодирования PNG
- **FetchContent** — механизм CMake для получения исходников зависимостей
- **RGBA8** — четыре канала по 8 бит: R, G, B и альфа

### Что было сделано

Изменения выполнены в двух местах.

**1. Подключение в CMake:** объявлен источник, зависимость добавлена в MakeAvailable, её `.cpp` добавлен к сборке, папка заголовков — в поиск include.

**Источник кода:** [CMakeLists.txt](CMakeLists.txt), строки 72–94.

```cmake
FetchContent_Declare(
	lodepng
	GIT_REPOSITORY https://github.com/lvandeve/lodepng.git
	GIT_TAG master
)

find_package(Vulkan REQUIRED)

set(GLFW_LIBRARY_TYPE STATIC)
set(GLFW_BUILD_EXAMPLES OFF)
set(GLFW_BUILD_TESTS OFF)
set(GLFW_BUILD_DOCS OFF)

FetchContent_MakeAvailable(
	glfw
	vk-bootstrap
	VulkanMemoryAllocator
	imgui
	lodepng
)

target_sources(${PROJECT_NAME} PRIVATE ${lodepng_SOURCE_DIR}/lodepng.cpp)
target_include_directories(${PROJECT_NAME} PRIVATE ${lodepng_SOURCE_DIR})
```

**2. Использование в C++:** подключён заголовок и выполняется декодирование по переданному пути.

**Источник кода:** [source/application.cpp](source/application.cpp), строки 16–18.

```cpp
#include "lodepng.h"

#include <functional>
```

**Источник кода:** [source/application.cpp](source/application.cpp), строки 445–465.

```cpp
bool createAlbedoTexture(Texture& texture, const std::filesystem::path& texture_path) {
    auto& context = graphics::internal::context;

    std::vector<unsigned char> pixels;
    unsigned width = 0;
    unsigned height = 0;

    if (texture_path.empty()) return false;
    const unsigned error = lodepng::decode(
        pixels,
        width,
        height,
        texture_path.string()
    );

    if (error != 0) {
        std::cerr << "PNG error: "
                  << lodepng_error_text(error) << '\n';
        return false;
    }

```

Результат — `pixels`, `width`, `height`. Ошибка декодирования выводится и прерывает загрузку. Это ещё данные CPU, поэтому дальше нужны изображение GPU и копирование. Выбор PNG и способ подключения через FetchContent — решения реализации; задание разрешает и другие форматы и библиотеки.


## 2. Текстурные координаты: структура вершины, расчёт и передача в шейдеры

### Что было

Вершины содержали только позицию и нормаль. Внутри цикла инициализации заполнялись только эти данные.

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 25–28.

```cpp
struct Vertex {
    float position[3];
    float normal[3];
};
```

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 421–424.

```cpp
        vertices[i].normal[0] = normal.x;
        vertices[i].normal[1] = normal.y;
        vertices[i].normal[2] = normal.z;
    }
```

**Источник кода:** Git `0d9c739:shaders/octahedron.vert`, строки 1–7.

```glsl
#version 450 core

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;

layout(location = 0) out vec3 world_position;
layout(location = 1) out vec3 world_normal;
```



### Что нужно сделать и почему

[Задание, страница 1](Lab%20%233%20Texture%20mapping.pdf#page=1): добавить текстурные координаты помимо позиции и нормали. Позиция в пространстве модели сама по себе не определяет, какой участок изображения читать. Теория отображения и интерполяции: [лекция 5, слайды 9–16](CG%20Lecture%20%235%20Textures%20and%20Sampling.pptx).

### Что должно быть использовано: определения

- **UV** — две координаты точки изображения: U и V
- **Вершинный атрибут** — поле данных вершины, описанное для входа GPU
- **location** — номер входа или выхода шейдера
- **offsetof** — байтовое смещение поля внутри C++-структуры
- **Интерполяция** — вычисление данных для фрагментов внутри треугольника по значениям его вершин

### Что было сделано

**1. Добавлено поле UV:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 29–33.

```cpp
struct Vertex {
    float position[3];
    float normal[3];
    float uv[2];
};
```

**2. В существующем цикле вычисляются UV:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 821–822.

```cpp
        vertices[i].uv[0] = (positions[i][0] + 1.0f) * 0.5f;
        vertices[i].uv[1] = (positions[i][2] + 1.0f) * 0.5f;
```

Использована проекция `u = (x + 1) / 2`, `v = (z + 1) / 2`: `x = positions[i][0]`, `z = positions[i][2]`, результаты — `uv[0]` и `uv[1]`. Диапазон [−1; 1] переводится в [0; 1]. Это выбранный простой способ для данного октаэдра, а не требование конкретной развёртки. Шесть вершин сохранены; верх и низ используют одинаковое отображение.

**3. Добавлен входной атрибут:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1204–1210.

```cpp
        {
            .location = 2,
            .binding = 0,
            .format = VK_FORMAT_R32G32_SFLOAT,
            .offset = offsetof(Vertex, uv),
        },
    };
```

Поле читается как два float; stride уже задан через `sizeof(Vertex)` и автоматически учитывает UV.

**4. UV передаются между стадиями:**

**Источник кода:** [shaders/octahedron.vert](shaders/octahedron.vert), строки 3–9.

```glsl
layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;

layout(location = 0) out vec3 world_position;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec2 fragment_uv;
```

**Источник кода:** [shaders/octahedron.vert](shaders/octahedron.vert), строки 29–32.

```glsl
void main() {
    vec4 position = model_uniforms.model * vec4(in_position, 1.0);
    fragment_uv = in_uv;
    world_position = position.xyz;
```

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 3–5.

```glsl
layout(location = 0) in vec3 world_position;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec2 fragment_uv;
```

GPU интерполирует `fragment_uv`. Поэтому каждый фрагмент получает своё место чтения текстуры без ручного расчёта UV для всех экранных пикселей.


## 3. Создание изображения и выделение памяти GPU

### Что было

В состоянии лабораторной № 2 были буферы геометрии и uniform-данных, но не было `VkImage` для альбедо. Ниже показан реальный старый блок ресурсов; это контекст отсутствующей текстуры, а не старый вариант функции её создания.

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 75–88.

```cpp
VkBuffer vk_vertex_buffer{};
VmaAllocation vk_vertex_buffer_allocation{};
Vertex* vk_vertex_buffer_memory{};
VkBuffer vk_index_buffer{};
VmaAllocation vk_index_buffer_allocation{};
uint32_t* vk_index_buffer_memory{};
struct Buffer {
    VkBuffer handle{};
    VmaAllocation allocation{};
    void* memory{};
};

Buffer scene_buffer;
Buffer model_buffers[2];
```



### Что нужно сделать и почему

[Задание, страница 1](Lab%20%233%20Texture%20mapping.pdf#page=1): создать текстуры из загруженных изображений. Одного `std::vector` с пикселями недостаточно: шейдер должен читать ресурс Vulkan. [Лекция 5.2, слайды 5–7](CG%20Lecture%20%235.2%20Textures%20and%20Sampling.pptx).

### Что должно быть использовано: определения

- **VkImage** — ресурс Vulkan для хранения изображения
- **VmaAllocation** — описатель выделенного участка памяти в Vulkan Memory Allocator
- **DEVICE_LOCAL** — свойство памяти, предназначенной для эффективного использования устройством; на встроенном GPU она может быть общей с CPU
- **UNORM** — представление целых каналов как чисел от 0 до 1 при чтении
- **Mip-уровень** — версия изображения с определённым разрешением

### Что было сделано

**1. Добавлены поля ресурса в `Texture`:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 97–106.

```cpp
struct Texture {
    std::string name;
    VkImage image{};
    VmaAllocation allocation{};
    VkImageView view{};
    VkSampler sampler{};
    VkDescriptorSet descriptor_set{};
};

std::vector<Texture> textures;
```

В промежуточной базе эти поля были отдельными глобальными переменными. Коллекция — последующее расширение первого дополнительного пункта, подробно разобранное ниже.

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 87–90.

```cpp
VkImage albedo_image{};
VmaAllocation albedo_allocation{};
VkImageView albedo_view{};
VkSampler albedo_sampler{};
```

**2. Описано двумерное изображение с одним уровнем и слоем; память выделяется через VMA:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 467–498.

```cpp

    const VkImageCreateInfo image_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = {width, height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage =
            VK_IMAGE_USAGE_TRANSFER_DST_BIT |
            VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };

    const VmaAllocationCreateInfo allocation_info{
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        .requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
    };

    if (vmaCreateImage(
            context.allocator,
            &image_info,
            &allocation_info,
            &texture.image,
            &texture.allocation,
            nullptr
        ) != VK_SUCCESS) {
        return false;
    }
```

`extent` берётся из результата декодирования, формат — RGBA8. `TRANSFER_DST` разрешает загрузку, `SAMPLED` — чтение текстуры шейдером. `UNDEFINED` означает, что прежнее содержимое не используется. Результат — выделенное изображение; пиксели в него ещё не скопированы.


## 4. Представление изображения и правила сэмплирования

### Что было

В старом шейдере альбедо читалось напрямую из uniform-структуры, поэтому view и sampler для альбедо отсутствовали.

**Источник кода:** Git `0d9c739:shaders/octahedron.frag`, строки 73–77.

```glsl
    vec3 diffuse =
        model_uniforms.albedo.rgb * diffuse_factor;

    vec3 specular =
        model_uniforms.specular_shininess.rgb * specular_factor;
```



### Что нужно сделать и почему

[Базовое задание, страницы 2–3](Lab%20%233%20Texture%20mapping.pdf#page=2): привязать кортеж изображение–сэмплер. Изображение хранит данные, но отдельно нужно описать доступ к нему и получение цвета между текселями. [Лекция 5.2, слайды 8–10](CG%20Lecture%20%235.2%20Textures%20and%20Sampling.pptx).

### Что должно быть использовано: определения

- **VkImageView** — представление выбранных уровней, слоёв и аспектов изображения
- **VkSampler** — настройки фильтрации и адресации без хранения самих пикселей
- **Тексель** — элемент изображения текстуры
- **LINEAR** — линейная фильтрация; внутри двумерного mip-уровня смешиваются соседние тексели
- **REPEAT** — повторение изображения при выходе UV за [0; 1]

### Что было сделано

**1. Создано цветное двумерное представление:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 500–519.

```cpp
    VkImageViewCreateInfo view_info{
        VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO
    };

    view_info.image = texture.image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    view_info.subresourceRange.aspectMask =
        VK_IMAGE_ASPECT_COLOR_BIT;
    view_info.subresourceRange.levelCount = 1;
    view_info.subresourceRange.layerCount = 1;

    if (vkCreateImageView(
            context.device,
            &view_info,
            nullptr,
            &texture.view
        ) != VK_SUCCESS) {
        return false;
    }
```

**2. Создан sampler:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 521–541.

```cpp
    VkSamplerCreateInfo sampler_info{
        VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO
    };

    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.minLod = 0.0f;
    sampler_info.maxLod = 0.0f;

    if (vkCreateSampler(
            context.device,
            &sampler_info,
            nullptr,
            &texture.sampler
        ) != VK_SUCCESS) {
        return false;
    }
```

Формат view совпадает с форматом изображения. View адресует один mip-уровень и один слой. В sampler включены LINEAR и REPEAT, minLod и maxLod равны нулю: дополнительных mip-уровней в реализации нет. Эти объекты затем записываются в дескриптор.


## 5. Однократные команды загрузки и ожидание завершения

### Что было

Данные геометрии раньше записывались CPU прямо в отображённый буфер, без отдельной команды переноса. Функции `uploadOnce` не было.

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 442–449.

```cpp
    if (vmaMapMemory(context.allocator, vk_vertex_buffer_allocation,
                     (void**)&vk_vertex_buffer_memory) != VK_SUCCESS) {
        std::cerr << "Failed to map vertex buffer memory\n";
        shutdown();
        return false;
    }
    memcpy(vk_vertex_buffer_memory, vertices, sizeof(vertices));
    vmaFlushAllocation(context.allocator, vk_vertex_buffer_allocation, 0, sizeof(vertices));
```



### Что нужно сделать и почему

[Задание, страница 2](Lab%20%233%20Texture%20mapping.pdf#page=2): использовать staging и команды GPU на копирование. CPU-запись в промежуточный буфер не переносит данные в конечный ресурс. [Лекция 5.2, слайды 15–22](CG%20Lecture%20%235.2%20Textures%20and%20Sampling.pptx).

### Что должно быть использовано: определения

- **Командный буфер** — записанный список команд GPU
- **Пул команд** — объект выделения командных буферов
- **Очередь** — объект для отправки команд GPU
- **ONE_TIME_SUBMIT** — указание, что записанные команды предполагается отправить один раз
- **vkQueueWaitIdle** — ожидание завершения ранее отправленной работы очереди

### Что было сделано

Добавлена общая функция загрузки. Она создаёт временный пул, выделяет буфер, начинает запись, вызывает переданную функцию `record`, завершает запись, отправляет команды и ждёт выполнения; затем уничтожает пул.

**Источник кода:** [source/application.cpp](source/application.cpp), строки 286–353.

```cpp
bool uploadOnce(
    const std::function<void(VkCommandBuffer)>& record
) {
    auto& context = graphics::internal::context;

    VkCommandPool pool{};

    const VkCommandPoolCreateInfo pool_info{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
        .queueFamilyIndex = context.graphics_queue_index,
    };

    if (vkCreateCommandPool(
            context.device, &pool_info, nullptr, &pool
        ) != VK_SUCCESS) {
        return false;
    }

    VkCommandBuffer command{};

    const VkCommandBufferAllocateInfo allocate_info{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };

    VkResult result = vkAllocateCommandBuffers(
        context.device, &allocate_info, &command
    );

    if (result == VK_SUCCESS) {
        const VkCommandBufferBeginInfo begin_info{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };

        result = vkBeginCommandBuffer(command, &begin_info);
    }

    if (result == VK_SUCCESS) {
        record(command);
        result = vkEndCommandBuffer(command);
    }

    if (result == VK_SUCCESS) {
        const VkSubmitInfo submit_info{
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .commandBufferCount = 1,
            .pCommandBuffers = &command,
        };

        result = vkQueueSubmit(
            context.graphics_queue,
            1, &submit_info,
            VK_NULL_HANDLE
        );

        if (result == VK_SUCCESS) {
            result = vkQueueWaitIdle(context.graphics_queue);
        }
    }

    vkDestroyCommandPool(context.device, pool, nullptr);

    return result == VK_SUCCESS;
}
```

Это необходимо также для времени жизни staging: его можно уничтожить после завершения копирования. В лекции показан fence; здесь ожидание при запуске упрощено до `vkQueueWaitIdle`. Оно не добавлено в каждый кадр как часть текстурного эффекта. Результаты вызовов Vulkan проверяются, функция возвращает признак успеха.


## 6. Загрузка пикселей: staging, два барьера и копирование

### Что было

Текстурного переноса раньше не было. Существовавший путь загрузки данных был прямой CPU-записью в геометрический буфер; его нельзя считать готовой загрузкой `VkImage`.

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 468–475.

```cpp
    if (vmaMapMemory(context.allocator, vk_index_buffer_allocation,
                     (void**)&vk_index_buffer_memory) != VK_SUCCESS) {
        std::cerr << "Failed to map index buffer memory\n";
        shutdown();
        return false;
    }
    memcpy(vk_index_buffer_memory, indices, sizeof(indices));
    vmaFlushAllocation(context.allocator, vk_index_buffer_allocation, 0, sizeof(indices));
```



### Что нужно сделать и почему

[Задание, страница 1](Lab%20%233%20Texture%20mapping.pdf#page=1): создать используемую при рисовании текстуру из файла. Способ переноса из RAM в изображение GPU раскрыт в [лекции 5.2, слайды 11–14 и 18–22](CG%20Lecture%20%235.2%20Textures%20and%20Sampling.pptx).

### Что должно быть использовано: определения

- **Staging-буфер** — промежуточный ресурс, доступный CPU и используемый GPU как источник копирования
- **memcpy** — копирование байтов со стороны CPU
- **Flush** — обеспечение видимости CPU-записей для GPU при необходимости явного flush
- **Image layout** — состояние использования изображения, не layout набора дескрипторов
- **Барьер** — зависимость выполнения и доступа к памяти; для изображения может менять layout

### Что было сделано

**1. Заполнение staging:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 466–466.

```cpp
    const VkDeviceSize byte_size = pixels.size();
```

**Источник кода:** [source/application.cpp](source/application.cpp), строки 543–565.

```cpp
    Buffer staging{};

    if (!createBuffer(
            staging,
            byte_size,
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT
        )) {
        destroyBuffer(staging);
        return false;
    }

    std::memcpy(
        staging.memory,
        pixels.data(),
        pixels.size()
    );

    vmaFlushAllocation(
        context.allocator,
        staging.allocation,
        0,
        byte_size
    );
```

`byte_size = pixels.size()` — число байтов декодированного массива.

**2. Перевод изображения в цель копирования:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 567–592.

```cpp
    const bool success = uploadOnce([&](VkCommandBuffer command) {
        VkImageMemoryBarrier barrier{
            VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
        };

        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = texture.image;
        barrier.subresourceRange.aspectMask =
            VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;

        vkCmdPipelineBarrier(
            command,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,
            0, nullptr,
            0, nullptr,
            1, &barrier
        );
```

**3. Копирование всех пикселей:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 594–607.

```cpp
        VkBufferImageCopy copy{};

        copy.imageSubresource.aspectMask =
            VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.layerCount = 1;
        copy.imageExtent = {width, height, 1};

        vkCmdCopyBufferToImage(
            command,
            staging.handle,
            texture.image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1, &copy
        );
```

**4. Перевод для чтения фрагментным шейдером, ожидание через uploadOnce и удаление staging:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 609–628.

```cpp
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        vkCmdPipelineBarrier(
            command,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0,
            0, nullptr,
            0, nullptr,
            1, &barrier
        );
    });

    destroyBuffer(staging);

    return success;
}
```

Первый барьер задаёт `UNDEFINED → TRANSFER_DST_OPTIMAL` и разрешает transfer-запись. Второй — `TRANSFER_DST_OPTIMAL → SHADER_READ_ONLY_OPTIMAL` с зависимостью transfer write → shader read. Нулевые rowLength/imageHeight означают плотное расположение пикселей. Успешное завершение означает, что изображение заполнено и готово к выборке.


## 7. Перенос вершин и индексов в device-local буферы

### Что было

Оба геометрических буфера создавались с доступом CPU, отображались через `vmaMapMemory` и заполнялись напрямую. Хранились отдельные указатели на их память.

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 75–80.

```cpp
VkBuffer vk_vertex_buffer{};
VmaAllocation vk_vertex_buffer_allocation{};
Vertex* vk_vertex_buffer_memory{};
VkBuffer vk_index_buffer{};
VmaAllocation vk_index_buffer_allocation{};
uint32_t* vk_index_buffer_memory{};
```

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 425–449.

```cpp
    const VkBufferCreateInfo vertex_buffer = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = sizeof(vertices),
        .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    const VmaAllocationCreateInfo vertex_buffer_allocation = {
        .flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
                 VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO,
    };
    if (vmaCreateBuffer(context.allocator, &vertex_buffer, &vertex_buffer_allocation,
                        &vk_vertex_buffer, &vk_vertex_buffer_allocation, nullptr) != VK_SUCCESS) {
        std::cerr << "Failed to create and allocate vertex buffer\n";
        shutdown();
        return false;
    }
    if (vmaMapMemory(context.allocator, vk_vertex_buffer_allocation,
                     (void**)&vk_vertex_buffer_memory) != VK_SUCCESS) {
        std::cerr << "Failed to map vertex buffer memory\n";
        shutdown();
        return false;
    }
    memcpy(vk_vertex_buffer_memory, vertices, sizeof(vertices));
    vmaFlushAllocation(context.allocator, vk_vertex_buffer_allocation, 0, sizeof(vertices));
```

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 451–475.

```cpp
    const VkBufferCreateInfo index_buffer = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = sizeof(indices),
        .usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    const VmaAllocationCreateInfo index_buffer_allocation = {
        .flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
                 VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO,
    };
    if (vmaCreateBuffer(context.allocator, &index_buffer, &index_buffer_allocation,
                        &vk_index_buffer, &vk_index_buffer_allocation, nullptr) != VK_SUCCESS) {
        std::cerr << "Failed to create and allocate index buffer\n";
        shutdown();
        return false;
    }
    if (vmaMapMemory(context.allocator, vk_index_buffer_allocation,
                     (void**)&vk_index_buffer_memory) != VK_SUCCESS) {
        std::cerr << "Failed to map index buffer memory\n";
        shutdown();
        return false;
    }
    memcpy(vk_index_buffer_memory, indices, sizeof(indices));
    vmaFlushAllocation(context.allocator, vk_index_buffer_allocation, 0, sizeof(indices));
```

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 1220–1221.

```cpp
    vkCmdBindVertexBuffers(fd.command_buffer, 0, 1, &vk_vertex_buffer, &vertex_buffer_offset);
    vkCmdBindIndexBuffer(fd.command_buffer, vk_index_buffer, 0, VK_INDEX_TYPE_UINT32);
```



### Что нужно сделать и почему

[Задание, страница 2, и базовое задание](Lab%20%233%20Texture%20mapping.pdf#page=2): вершины и индексы должны находиться в памяти GPU, загрузка — через staging. [Лекция 6, слайды 13–15](CG%20Lecture%20%236%20Dynamic%20UBOs%20and%20Push%20constants.pptx).

### Что должно быть использовано: определения

- **Vertex buffer** — буфер атрибутов вершин
- **Index buffer** — буфер номеров вершин, задающих треугольники
- **TRANSFER_SRC / DST** — использование ресурса как источника / цели переноса
- **Device-local** — свойство конечной памяти GPU
- **Vertex input barrier** — зависимость, позволяющая читать геометрию после transfer-записи

### Что было сделано

**1. Геометрические ресурсы переведены на общую структуру Buffer:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 81–89.

```cpp
struct Buffer {
    VkBuffer handle{};
    VmaAllocation allocation{};
    void* memory{};
};

Buffer vertex_buffer;
Buffer index_buffer;

```

**2. Добавлена функция создания и загрузки device-local буфера:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 355–443.

```cpp
bool createGpuBuffer(
    Buffer& destination,
    const void* data,
    VkDeviceSize size,
    VkBufferUsageFlags usage,
    VkAccessFlags read_access
) {
    auto& context = graphics::internal::context;

    Buffer staging{};

    if (!createBuffer(
            staging,
            size,
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT
        )) {
        destroyBuffer(staging);
        return false;
    }

    std::memcpy(staging.memory, data, static_cast<size_t>(size));

    vmaFlushAllocation(
        context.allocator, staging.allocation, 0, size
    );

    const VkBufferCreateInfo buffer_info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };

    const VmaAllocationCreateInfo allocation_info{
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        .requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
    };

    if (vmaCreateBuffer(
            context.allocator,
            &buffer_info,
            &allocation_info,
            &destination.handle,
            &destination.allocation,
            nullptr
        ) != VK_SUCCESS) {
        destroyBuffer(staging);
        return false;
    }

    const bool success = uploadOnce([&](VkCommandBuffer command) {
        const VkBufferCopy copy{
            .size = size,
        };

        vkCmdCopyBuffer(
            command,
            staging.handle,
            destination.handle,
            1, &copy
        );

        VkBufferMemoryBarrier barrier{
            VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER
        };

        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = read_access;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.buffer = destination.handle;
        barrier.offset = 0;
        barrier.size = size;

        vkCmdPipelineBarrier(
            command,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
            0,
            0, nullptr,
            1, &barrier,
            0, nullptr
        );
    });

    destroyBuffer(staging);

    return success;
}
```

Внутри выполняются все связанные изменения: staging, memcpy, flush, конечный ресурс с TRANSFER_DST и DEVICE_LOCAL, `vkCmdCopyBuffer`, барьер transfer → vertex input и освобождение staging после ожидания.

**3. Функция применяется к вершинам и индексам с разными типами использования и доступа:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 825–842.

```cpp
    if (!createGpuBuffer(
            vertex_buffer,
            vertices,
            sizeof(vertices),
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT
        ) ||
        !createGpuBuffer(
            index_buffer,
            indices,
            sizeof(indices),
            VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
            VK_ACCESS_INDEX_READ_BIT
        )) {
        std::cerr << "Failed to upload geometry\n";
        shutdown();
        return false;
    }
```

**4. При рисовании привязываются новые handles:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1657–1670.

```cpp

    vkCmdBindVertexBuffers(
        fd.command_buffer,
        0, 1,
        &vertex_buffer.handle,
        &vertex_buffer_offset
    );

    vkCmdBindIndexBuffer(
        fd.command_buffer,
        index_buffer.handle,
        0,
        VK_INDEX_TYPE_UINT32
    );
```

Указатели для прямого отображения конечной геометрии больше не используются. Удаление новых буферов показано в последнем пункте.


## 8. Один динамический UBO: хранение, выравнивание и выделение

### Что было

У каждой модели были собственный буфер и собственное выделение памяти на одну структуру.

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 87–88.

```cpp
Buffer scene_buffer;
Buffer model_buffers[2];
```

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 487–497.

```cpp
    for (int i = 0; i < 2; ++i) {
        if (!createBuffer(
                model_buffers[i],
                sizeof(ModelUniforms),
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
            )) {
            std::cerr << "Failed to create model buffer\n";
            shutdown();
            return false;
        }
    }
```



### Что нужно сделать и почему

[Задание, страница 2](Lab%20%233%20Texture%20mapping.pdf#page=2): вместо множества UBO использовать один динамический буфер со структурами моделей. [Лекция 6, слайды 2–6](CG%20Lecture%20%236%20Dynamic%20UBOs%20and%20Push%20constants.pptx).

### Что должно быть использовано: определения

- **UBO** — uniform-буфер параметров, читаемых шейдером
- **Динамический UBO** — буфер, участок чтения которого выбирается дополнительным смещением при привязке
- **Выравнивание** — требование кратности динамического байтового смещения
- **Stride** — расстояние между началами соседних структур в байтах

### Что было сделано

**1. Вместо массива ресурсов создан один буфер и stride:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 90–92.

```cpp
Buffer scene_buffer;
Buffer model_buffer;
VkDeviceSize model_stride = 0;
```

**2. Получено выравнивание GPU и выделено место для двух объектов:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 854–876.

```cpp
    VkPhysicalDeviceProperties properties{};

    vkGetPhysicalDeviceProperties(
        context.physical_device,
        &properties
    );

    const VkDeviceSize alignment =
        properties.limits.minUniformBufferOffsetAlignment;

    model_stride =
        ((sizeof(ModelUniforms) + alignment - 1) / alignment) *
        alignment;

    if (!createBuffer(
            model_buffer,
            model_stride * 2,
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
        )) {
        std::cerr << "Failed to create dynamic model buffer\n";
        shutdown();
        return false;
    }
```

Формула `S = ((B + A − 1) / A) * A`: B — `sizeof(ModelUniforms)`, A — `alignment`, S — `model_stride`. Целочисленное деление округляет размер вверх до кратного A. Например, B=96, A=256 дают S=256 и размер буфера S×2=512. Это пример, фактическое A запрашивается у устройства. Буфер остаётся доступным CPU, потому что матрицы и материал обновляются каждый кадр. Шейдерный ModelUniforms не превращается в массив: динамическое смещение выбирает одну структуру.


## 9. Дескрипторы базы: dynamic UBO и изображение в одном наборе

### Что было

Layout модели содержал только обычный UBO. Пул выделял три обычных UBO, набор сцены и два отдельных набора моделей; записи указывали на разные model_buffers[i].

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 580–593.

```cpp
    const VkDescriptorSetLayoutBinding model_binding{
        .binding = 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = 1,
        .stageFlags =
            VK_SHADER_STAGE_VERTEX_BIT |
            VK_SHADER_STAGE_FRAGMENT_BIT,
    };

    const VkDescriptorSetLayoutCreateInfo model_layout_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1,
        .pBindings = &model_binding,
    };
```

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 606–616.

```cpp
    const VkDescriptorPoolSize pool_sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
    };

    const VkDescriptorPoolCreateInfo pool_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 3,
        .poolSizeCount = 2,
        .pPoolSizes = pool_sizes,
    };
```

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 628–641.

```cpp
    const VkDescriptorSetLayout allocation_layouts[] = {
        scene_descriptor_layout,
        model_descriptor_layout,
        model_descriptor_layout
    };

    VkDescriptorSet allocated_sets[3]{};

    const VkDescriptorSetAllocateInfo allocation_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = vk_descriptor_pool,
        .descriptorSetCount = 3,
        .pSetLayouts = allocation_layouts,
    };
```

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 703–726.

```cpp
    for (int i = 0; i < 2; ++i) {
        const VkDescriptorBufferInfo model_buffer_info{
            .buffer = model_buffers[i].handle,
            .offset = 0,
            .range = sizeof(ModelUniforms),
        };

        const VkWriteDescriptorSet model_write{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = model_descriptor_sets[i],
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .pBufferInfo = &model_buffer_info,
        };

        vkUpdateDescriptorSets(
            context.device,
            1,
            &model_write,
            0,
            nullptr
        );
    }
```



### Что нужно сделать и почему

[Базовое задание, страницы 2–3](Lab%20%233%20Texture%20mapping.pdf#page=2): общий набор моделей с динамическим UBO и одним кортежем изображение–сэмплер. Набор сцены из предыдущей работы при этом сохраняется. [Лекция 5.2, слайды 23–25](CG%20Lecture%20%235.2%20Textures%20and%20Sampling.pptx); [лекция 6, слайды 7–9](CG%20Lecture%20%236%20Dynamic%20UBOs%20and%20Push%20constants.pptx).

### Что должно быть использовано: определения

- **Дескриптор** — описание ресурса для шейдера, не копия его данных
- **Набор дескрипторов** — группа привязок ресурсов
- **Layout набора** — описание типов и стадий доступа привязок
- **Пул дескрипторов** — источник выделения наборов и дескрипторов
- **binding / set** — номер привязки внутри набора / номер самого набора

### Что было сделано

**1. Layout изменён и остаётся таким в итоговой реализации:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 965–988.

```cpp
    const VkDescriptorSetLayoutBinding model_bindings[] = {
        {
            .binding = 0,
            .descriptorType =
                VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            .descriptorCount = 1,
            .stageFlags =
                VK_SHADER_STAGE_VERTEX_BIT |
                VK_SHADER_STAGE_FRAGMENT_BIT,
        },
        {
            .binding = 1,
            .descriptorType =
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        },
    };

    const VkDescriptorSetLayoutCreateInfo model_layout_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2,
        .pBindings = model_bindings,
    };
```

**2. В завершённой базе пул и выделение наборов были заменены следующим кодом:**

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 955–967.

```cpp
    const VkDescriptorPoolSize pool_sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1},
    };

    const VkDescriptorPoolCreateInfo pool_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 2,
        .poolSizeCount = 4,
        .pPoolSizes = pool_sizes,
    };
```

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 979–1005.

```cpp
    const VkDescriptorSetLayout allocation_layouts[] = {
        scene_descriptor_layout,
        model_descriptor_layout
    };

    VkDescriptorSet allocated_sets[2]{};

    const VkDescriptorSetAllocateInfo allocation_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = vk_descriptor_pool,
        .descriptorSetCount = 2,
        .pSetLayouts = allocation_layouts,
    };

    if (vkAllocateDescriptorSets(
            context.device,
            &allocation_info,
            allocated_sets
        ) != VK_SUCCESS) {
        std::cerr << "Failed to allocate descriptor sets\n";
        shutdown();
        return false;
    }

    scene_descriptor_set = allocated_sets[0];

    model_descriptor_set = allocated_sets[1];
```

**3. В базе в общий набор записаны dynamic UBO и текстура:**

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 1052–1083.

```cpp
    const VkDescriptorBufferInfo model_buffer_info{
        .buffer = model_buffer.handle,
        .offset = 0,
        .range = sizeof(ModelUniforms),
    };

    const VkDescriptorImageInfo image_info{
        .sampler = albedo_sampler,
        .imageView = albedo_view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };

    const VkWriteDescriptorSet model_writes[] = {
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = model_descriptor_set,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            .pBufferInfo = &model_buffer_info,
        },
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = model_descriptor_set,
            .dstBinding = 1,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &image_info,
        },
    };

    vkUpdateDescriptorSets(context.device, 2, model_writes, 0, nullptr);
```

`range = sizeof(ModelUniforms)` ограничивает доступ одной структурой; начало меняется динамическим offset. Layout конвейера сохраняет set 0 сцены и set 1 модели. Эти блоки базы приведены именно из её коммита, потому что дополнительный пункт 1 позже расширил количество наборов до числа текстур; итоговая замена разобрана ниже, а не скрыта под видом неизменённой базы.


## 10. Обновление общего UBO каждый кадр

### Что было

Данные записывались в начало отдельного буфера каждой модели, flush также выполнялся отдельно.

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 1167–1179.

```cpp
    for (int i = 0; i < 2; ++i) {
        ModelUniforms model_data{};
        const math::Matrix4 model = modelMatrix(i);
        std::memcpy(model_data.model, model.elements, sizeof(model_data.model));
        for (int component = 0; component < 3; ++component) {
            model_data.albedo[component] = objects[i].color[component];
            model_data.specular_shininess[component] = objects[i].specular[component];
        }
        model_data.specular_shininess[3] = objects[i].shininess;
        std::memcpy(model_buffers[i].memory, &model_data, sizeof(model_data));
        vmaFlushAllocation(context.allocator, model_buffers[i].allocation,
                           0, sizeof(model_data));
    }
```



### Что нужно сделать и почему

[Задание, страница 2](Lab%20%233%20Texture%20mapping.pdf#page=2): структуры моделей должны размещаться в общем dynamic UBO. После объединения ресурсов запись должна учитывать stride, иначе структуры перезапишут друг друга. [Лекция 6, слайд 10](CG%20Lecture%20%236%20Dynamic%20UBOs%20and%20Push%20constants.pptx).

### Что должно быть использовано: определения

- **Байтовая арифметика** — вычисление адреса со смещением, измеренным в байтах
- **memcpy** — перенос байтов подготовленной структуры в отображённую память
- **Flush** — операция обеспечения видимости CPU-записей для GPU в памяти, требующей явного flush

### Что было сделано

Все изменения цикла: данные модели готовятся как прежде, адрес вычисляется с учётом i и stride, memcpy пишет туда; flush выполняется после цикла для общей области.

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1602–1616.

```cpp
    for (int i = 0; i < 2; ++i) {
        ModelUniforms model_data{};
        const math::Matrix4 model = modelMatrix(i);
        std::memcpy(model_data.model, model.elements, sizeof(model_data.model));
        for (int component = 0; component < 3; ++component) {
            model_data.albedo[component] = objects[i].color[component];
            model_data.specular_shininess[component] = objects[i].specular[component];
        }
        model_data.specular_shininess[3] = objects[i].shininess;
        auto* destination = static_cast<unsigned char*>(model_buffer.memory) +
                            model_stride * i;
        std::memcpy(destination, &model_data, sizeof(model_data));
    }
    vmaFlushAllocation(context.allocator, model_buffer.allocation,
                       0, model_stride * 2);
```

Формула `address_i = base + S×i`: base — `model_buffer.memory`, S — `model_stride`, i — номер модели, address_i — `destination`. Приведение к `unsigned char*` делает прибавление байтовым. Первая структура начинается с 0, вторая с S. Поле albedo по-прежнему копируется для сохранения старой структуры, но в итоговом фрагментном шейдере цвет берётся из текстуры; это поле больше не определяет видимый цвет.


## 11. Выбор участка UBO при рисовании

### Что было

Вместо смещения выбирался один из двух наборов model_descriptor_sets[i]; динамических offsets не было.

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 1223–1228.

```cpp
    vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vk_pipeline_layout, 0, 1, &scene_descriptor_set, 0, nullptr);
    for (int i=0; i<2; ++i) {
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &model_descriptor_sets[i], 0, nullptr);
        vkCmdDrawIndexed(fd.command_buffer, sizeof(indices) / sizeof(indices[0]), 1, 0, 0, 0);
```



### Что нужно сделать и почему

[Задание, страница 2](Lab%20%233%20Texture%20mapping.pdf#page=2): сдвиг должен задаваться командой привязки набора к конвейеру. [Лекция 6, слайд 11](CG%20Lecture%20%236%20Dynamic%20UBOs%20and%20Push%20constants.pptx).

### Что должно быть использовано: определения

- **Dynamic offset** — дополнительный байтовый сдвиг чтения dynamic UBO
- **vkCmdBindDescriptorSets** — команда выбора наборов и динамических смещений
- **Draw** — команда рисования с текущими привязками

### Что было сделано

**В базе введена привязка общего набора с одним offset:**

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 1600–1605.

```cpp
    for (int i=0; i<2; ++i) {
        const uint32_t dynamic_offset = static_cast<uint32_t>(model_stride * i);
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &model_descriptor_set,
                                1, &dynamic_offset);
        vkCmdDrawIndexed(fd.command_buffer, sizeof(indices) / sizeof(indices[0]), 1, 0, 0, 0);
```

**В итоговом коде формула сохранена; сам набор выбирается по текстуре:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1674–1680.

```cpp
    for (int i=0; i<2; ++i) {
        const uint32_t dynamic_offset = static_cast<uint32_t>(model_stride * i);
        const VkDescriptorSet descriptor_set =
            textures[objects[i].texture_index].descriptor_set;
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &descriptor_set,
                                1, &dynamic_offset);
```

`dynamic_offset = model_stride × i`. Значение совпадает со смещением при записи UBO, поэтому GPU читает структуру нужного объекта. После `vk_pipeline_layout`: 1 — номер набора, следующий 1 — число наборов, затем адрес набора; последние 1 и адрес offset — одно динамическое смещение. Первый дополнительный пункт изменил выбор набора, но не принцип выбора данных объекта.


## 12. Замена сплошного альбедо текстурным во всём освещении и интерфейсе

### Что было

И diffuse, и ambient читали цвет model_uniforms.albedo. Пользователь менял его через ColorEdit3. Функция blinnPhong не получала отдельного текстурного альбедо.

**Источник кода:** Git `0d9c739:shaders/octahedron.frag`, строки 54–59.

```glsl
vec3 blinnPhong(
    vec3 N,
    vec3 L,
    vec3 V,
    vec3 light_energy
) {
```

**Источник кода:** Git `0d9c739:shaders/octahedron.frag`, строки 73–77.

```glsl
    vec3 diffuse =
        model_uniforms.albedo.rgb * diffuse_factor;

    vec3 specular =
        model_uniforms.specular_shininess.rgb * specular_factor;
```

**Источник кода:** Git `0d9c739:shaders/octahedron.frag`, строки 158–165.

```glsl
    vec3 ambient_light =
        model_uniforms.albedo.rgb *
        scene_uniforms.ambient.rgb;

    out_color = vec4(
        ambient_light + direct_light,
        1.0
    );
```

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 1097–1107.

```cpp
    ImGui::SeparatorText("Material");

    ImGui::ColorEdit3("Albedo", object.color);

    ImGui::ColorEdit3("Specular", object.specular);

    ImGui::SliderFloat(
        "Shininess",
        &object.shininess,
        1.0f,
        128.0f
```



### Что нужно сделать и почему

[Задание, страница 1](Lab%20%233%20Texture%20mapping.pdf#page=1): использовать текстуру как альбедо вместо сплошного цвета. Значит, нельзя заменить только вывод в out_color: нужно сохранить освещение и заменить источник цвета материала. [Лекция 5.2, слайд 26](CG%20Lecture%20%235.2%20Textures%20and%20Sampling.pptx).

### Что должно быть использовано: определения

- **Альбедо** — основной цвет материала до учёта освещения
- **sampler2D** — GLSL-доступ к двумерной текстуре и настройкам выборки
- **Diffuse** — диффузная составляющая освещения
- **Ambient** — фоновое освещение, здесь умножаемое на альбедо
- **Specular / shininess** — цвет блика и показатель степени, определяющий его концентрацию

### Что было сделано

**1. Объявлен sampler, в базе добавлена обычная выборка:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 26–26.

```glsl
layout(set = 1, binding = 1) uniform sampler2D albedo_texture;
```

**Источник кода:** Git `fddfc3a:shaders/octahedron.frag`, строки 88–90.

```glsl
void main() {
    vec3 albedo = texture(albedo_texture, fragment_uv).rgb;
    vec3 N = safeNormalize(world_normal);
```

**2. Текстурное альбедо передаётся параметром функции и используется в diffuse:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 61–67.

```glsl
vec3 blinnPhong(
    vec3 N,
    vec3 L,
    vec3 V,
    vec3 light_energy,
    vec3 albedo
) {
```

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 81–90.

```glsl
    vec3 diffuse =
        albedo * diffuse_factor;

    vec3 specular =
        model_uniforms.specular_shininess.rgb * specular_factor;

    return
        (diffuse + specular) *
        diffuse_factor *
        light_energy;
```

**3. Изменены все вызовы: направленный, точечные и прожекторные источники:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 129–135.

```glsl
    vec3 direct_light = blinnPhong(
        N,
        directional_L,
        V,
        scene_uniforms.light_color.rgb,
        albedo
    );
```

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 154–161.

```glsl
        direct_light += blinnPhong(
            N,
            L,
            V,
            light_energy,
            albedo
        );
    }
```

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 188–188.

```glsl
        direct_light += blinnPhong(N, L, V, light_energy, albedo);
```

**4. Текстурное альбедо используется в ambient и общем результате:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 191–198.

```glsl
    vec3 ambient_light =
        albedo *
        scene_uniforms.ambient.rgb;

    out_color = vec4(
        ambient_light + direct_light,
        1.0
    );
```

**5. В итоговом коде выбор альбедо делегирован sampleAlbedo, чтобы второй дополнительный пункт мог подменить обычную выборку эффектом:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 93–96.

```glsl
vec3 sampleAlbedo() {
    if (sampling.enabled == 0u) {
        return texture(albedo_texture, fragment_uv).rgb;
    }
```

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 118–119.

```glsl
void main() {
    vec3 albedo = sampleAlbedo();
```

**6. Удалён неработающий ColorEdit3("Albedo"). Его место заняли выбор Texture и переключатель Waves; Specular и Shininess сохранены:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1522–1546.

```cpp
    ImGui::SeparatorText("Material");
    if (selected_object == 0) {
        ImGui::Checkbox("Waves", &waves_enabled);
    }
    if (ImGui::BeginCombo("Texture", textures[object.texture_index].name.c_str())) {
        for (int i = 0; i < static_cast<int>(textures.size()); ++i) {
            const bool selected = object.texture_index == i;
            if (ImGui::Selectable(textures[i].name.c_str(), selected)) {
                object.texture_index = i;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    ImGui::ColorEdit3("Specular", object.specular);

    ImGui::SliderFloat(
        "Shininess",
        &object.shininess,
        1.0f,
        128.0f
    );

    ImGui::SeparatorText("Animation");
```

Значения RGB умножаются поканально. В `albedo * diffuse_factor` albedo — выборка, diffuse_factor — `max(dot(N,L),0)` в строке 68: N — нормаль, L — направление к свету. В итоговой старой модели blinnPhong есть ещё одно умножение суммы diffuse и specular на diffuse_factor, показанное выше; его здесь не меняли. Ambient — `albedo × scene_uniforms.ambient.rgb`. Итог — `ambient_light + direct_light`; альфа 1 означает непрозрачность. Текстура не подменяет параметры блика.


## 13. Дополнительный пункт 1: коллекция ресурсов и загрузка всех PNG

### Что было

В базе существовали один комплект глобальных ресурсов и фиксированный путь albedo.png.

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 87–90.

```cpp
VkImage albedo_image{};
VmaAllocation albedo_allocation{};
VkImageView albedo_view{};
VkSampler albedo_sampler{};
```

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 427–441.

```cpp
bool createAlbedoTexture() {
    auto& context = graphics::internal::context;

    std::vector<unsigned char> pixels;
    unsigned width = 0;
    unsigned height = 0;

    const auto texture_path = resourcePath("textures/albedo.png");
    if (texture_path.empty()) return false;
    const unsigned error = lodepng::decode(
        pixels,
        width,
        height,
        texture_path.string()
    );
```



### Что нужно сделать и почему

[Дополнительное задание 1, страница 3](Lab%20%233%20Texture%20mapping.pdf#page=3): загрузить разные текстуры с выбором для каждой модели. Одна глобальная текстура не позволяет сохранять независимый выбор двух моделей.

### Что должно быть использовано: определения

- **Коллекция textures** — динамический массив структур ресурсов
- **std::filesystem::directory_iterator** — перебор содержимого папки
- **std::sort** — сортировка найденных путей для стабильного порядка списка
- **Параметр функции** — входное значение, позволяющее использовать один загрузчик для разных файлов

### Что было сделано

**1. Глобальные image/view/sampler объединены в Texture, добавлены имя и descriptor_set:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 97–106.

```cpp
struct Texture {
    std::string name;
    VkImage image{};
    VmaAllocation allocation{};
    VkImageView view{};
    VkSampler sampler{};
    VkDescriptorSet descriptor_set{};
};

std::vector<Texture> textures;
```

**2. Загрузчик теперь получает структуру и путь:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 445–458.

```cpp
bool createAlbedoTexture(Texture& texture, const std::filesystem::path& texture_path) {
    auto& context = graphics::internal::context;

    std::vector<unsigned char> pixels;
    unsigned width = 0;
    unsigned height = 0;

    if (texture_path.empty()) return false;
    const unsigned error = lodepng::decode(
        pixels,
        width,
        height,
        texture_path.string()
    );
```

**3. Все старые обращения к albedo_image/allocation/view/sampler в загрузчике заменены на texture.image/allocation/view/sampler:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 489–498.

```cpp
    if (vmaCreateImage(
            context.allocator,
            &image_info,
            &allocation_info,
            &texture.image,
            &texture.allocation,
            nullptr
        ) != VK_SUCCESS) {
        return false;
    }
```

**Источник кода:** [source/application.cpp](source/application.cpp), строки 512–519.

```cpp
    if (vkCreateImageView(
            context.device,
            &view_info,
            nullptr,
            &texture.view
        ) != VK_SUCCESS) {
        return false;
    }
```

**Источник кода:** [source/application.cpp](source/application.cpp), строки 534–541.

```cpp
    if (vkCreateSampler(
            context.device,
            &sampler_info,
            nullptr,
            &texture.sampler
        ) != VK_SUCCESS) {
        return false;
    }
```

**Источник кода:** [source/application.cpp](source/application.cpp), строки 578–582.

```cpp
        barrier.image = texture.image;
        barrier.subresourceRange.aspectMask =
            VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;
```

**Источник кода:** [source/application.cpp](source/application.cpp), строки 601–607.

```cpp
        vkCmdCopyBufferToImage(
            command,
            staging.handle,
            texture.image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1, &copy
        );
```

**4. Добавлено сканирование папки и вызов загрузчика для каждого файла:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 631–658.

```cpp
bool loadTextures() {
    const auto directory = resourcePath("textures");
    std::error_code error;
    std::vector<std::filesystem::path> paths;
    std::filesystem::directory_iterator iterator(directory, error);
    const std::filesystem::directory_iterator end;
    for (; !error && iterator != end; iterator.increment(error)) {
        if (!iterator->is_regular_file(error)) continue;
        auto extension = iterator->path().extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (extension == ".png") paths.push_back(iterator->path());
    }
    if (error || paths.empty()) {
        std::cerr << "No readable PNG textures in: " << directory << '\n';
        return false;
    }
    std::sort(paths.begin(), paths.end());
    textures.resize(paths.size());
    for (size_t i = 0; i < paths.size(); ++i) {
        textures[i].name = paths[i].filename().string();
        if (!createAlbedoTexture(textures[i], paths[i])) {
            std::cerr << "Failed to load texture: " << paths[i] << '\n';
            return false;
        }
    }
    return true;
}
```

**5. Инициализация вызывает загрузку коллекции вместо единственной текстуры:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 919–923.

```cpp
    if (!loadTextures()) {
        std::cerr << "Failed to load textures\n";
        shutdown();
        return false;
    }
```

Папки пропускаются, расширение приводится к нижнему регистру. Каждый PNG получает отдельные GPU-ресурсы. `name` заполняется именем файла для интерфейса. Сканирование выполняется при запуске, горячая загрузка не реализована. В репозитории есть `textures/albedo.png` и `textures/albedo2.PNG`.


## 14. Дополнительный пункт 1: пул, выделение и запись наборов для всех текстур

### Что было

В базе был один набор материала, фиксированные размеры пула и ровно два выделяемых набора вместе со сценой.

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 955–967.

```cpp
    const VkDescriptorPoolSize pool_sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1},
    };

    const VkDescriptorPoolCreateInfo pool_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 2,
        .poolSizeCount = 4,
        .pPoolSizes = pool_sizes,
    };
```

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 979–1005.

```cpp
    const VkDescriptorSetLayout allocation_layouts[] = {
        scene_descriptor_layout,
        model_descriptor_layout
    };

    VkDescriptorSet allocated_sets[2]{};

    const VkDescriptorSetAllocateInfo allocation_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = vk_descriptor_pool,
        .descriptorSetCount = 2,
        .pSetLayouts = allocation_layouts,
    };

    if (vkAllocateDescriptorSets(
            context.device,
            &allocation_info,
            allocated_sets
        ) != VK_SUCCESS) {
        std::cerr << "Failed to allocate descriptor sets\n";
        shutdown();
        return false;
    }

    scene_descriptor_set = allocated_sets[0];

    model_descriptor_set = allocated_sets[1];
```

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 1058–1083.

```cpp
    const VkDescriptorImageInfo image_info{
        .sampler = albedo_sampler,
        .imageView = albedo_view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };

    const VkWriteDescriptorSet model_writes[] = {
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = model_descriptor_set,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            .pBufferInfo = &model_buffer_info,
        },
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = model_descriptor_set,
            .dstBinding = 1,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &image_info,
        },
    };

    vkUpdateDescriptorSets(context.device, 2, model_writes, 0, nullptr);
```



### Что нужно сделать и почему

[Дополнительное задание 1, страница 3](Lab%20%233%20Texture%20mapping.pdf#page=3): для каждого материала (текстуры) нужен свой набор дескрипторов. Создать дополнительные изображения недостаточно, если все draw продолжают привязывать старый набор.

### Что должно быть использовано: определения

- **Набор материала** — привязки общего dynamic UBO и конкретного изображения–sampler
- **Ёмкость пула** — количество наборов и дескрипторов разных типов, доступных для выделения
- **Общий UBO** — одна область данных моделей, на которую ссылаются все наборы

### Что было сделано

**1. Размер пула зависит от количества текстур:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1001–1013.

```cpp
    const uint32_t texture_count = static_cast<uint32_t>(textures.size());
    const VkDescriptorPoolSize pool_sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, texture_count},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, texture_count},
    };

    const VkDescriptorPoolCreateInfo pool_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = texture_count + 1,
        .poolSizeCount = 4,
        .pPoolSizes = pool_sizes,
```

**2. Выделяется набор сцены и N наборов одинакового layout материала, handles записываются в Texture:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1026–1052.

```cpp
    std::vector<VkDescriptorSetLayout> allocation_layouts(
        texture_count + 1, model_descriptor_layout);
    allocation_layouts[0] = scene_descriptor_layout;
    std::vector<VkDescriptorSet> allocated_sets(texture_count + 1);

    const VkDescriptorSetAllocateInfo allocation_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = vk_descriptor_pool,
        .descriptorSetCount = texture_count + 1,
        .pSetLayouts = allocation_layouts.data(),
    };

    if (vkAllocateDescriptorSets(
            context.device,
            &allocation_info,
            allocated_sets.data()
        ) != VK_SUCCESS) {
        std::cerr << "Failed to allocate descriptor sets\n";
        shutdown();
        return false;
    }

    scene_descriptor_set = allocated_sets[0];

    for (size_t i = 0; i < textures.size(); ++i) {
        textures[i].descriptor_set = allocated_sets[i + 1];
    }
```

**3. Дескрипторы записываются в цикле:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1099–1132.

```cpp
    const VkDescriptorBufferInfo model_buffer_info{
        .buffer = model_buffer.handle,
        .offset = 0,
        .range = sizeof(ModelUniforms),
    };

    for (const Texture& texture : textures) {
        const VkDescriptorImageInfo image_info{
            .sampler = texture.sampler,
            .imageView = texture.view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };

        const VkWriteDescriptorSet model_writes[] = {
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = texture.descriptor_set,
                .dstBinding = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                .pBufferInfo = &model_buffer_info,
            },
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = texture.descriptor_set,
                .dstBinding = 1,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &image_info,
            },
        };

        vkUpdateDescriptorSets(context.device, 2, model_writes, 0, nullptr);
    }
```

При N=`texture_count` требуется N dynamic-UBO дескрипторов, N image–sampler дескрипторов и N+1 наборов. Дополнительная единица — сцена. Во всех binding 0 находится один model_buffer, в binding 1 — разные view и sampler. Количество наборов растёт с количеством текстур, а не количеством объектов.


## 15. Дополнительный пункт 1: состояние объекта, интерфейс и привязка при рисовании

### Что было

В базе Object не хранил индекс текстуры, интерфейс предлагал только Specular и Shininess, а при обоих draw привязывался общий model_descriptor_set.

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 109–117.

```cpp
struct Object {
    float position[3];
    float rotation[3];
    float scale[3];
    float color[3];
    float specular[3] = {1.0f, 1.0f, 1.0f};
    float shininess = 32.0f;
};

```

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 1453–1468.

```cpp
    ImGui::SeparatorText("Objects");
    ImGui::RadioButton("First", &selected_object, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Second", &selected_object, 1);
    Object& object = objects[selected_object];
    ImGui::SliderFloat3("Position XYZ", object.position, -4, 4, "%.2f");
    ImGui::SliderFloat3("Rotation XYZ", object.rotation, -180, 180, "%.0f");
    ImGui::SliderFloat3("Scale XYZ", object.scale, 0.1f, 2.5f, "%.2f");
    ImGui::SeparatorText("Material");

    ImGui::ColorEdit3("Specular", object.specular);

    ImGui::SliderFloat(
        "Shininess",
        &object.shininess,
        1.0f,
```

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 1600–1605.

```cpp
    for (int i=0; i<2; ++i) {
        const uint32_t dynamic_offset = static_cast<uint32_t>(model_stride * i);
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &model_descriptor_set,
                                1, &dynamic_offset);
        vkCmdDrawIndexed(fd.command_buffer, sizeof(indices) / sizeof(indices[0]), 1, 0, 0, 0);
```



### Что нужно сделать и почему

[Дополнительное задание 1, страница 3](Lab%20%233%20Texture%20mapping.pdf#page=3), а также [условие интерфейса, страница 1](Lab%20%233%20Texture%20mapping.pdf#page=1): выбор отдельной текстуры для каждой модели через UI. Нужно изменить не только список, но и данные объекта и фактическую привязку GPU.

### Что должно быть использовано: определения

- **texture_index** — номер элемента textures для конкретного объекта
- **Object&** — ссылка на существующий объект: изменение через неё меняет оригинал
- **BeginCombo** — начало выпадающего списка ImGui
- **Selectable** — выбираемый пункт; возвращает true при выборе
- **Привязка** — запись команды выбора набора ресурсов перед draw

### Что было сделано

**1. В Object добавлено поле с начальным выбором 0:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 124–132.

```cpp
struct Object {
    float position[3];
    float rotation[3];
    float scale[3];
    float color[3];
    float specular[3] = {1.0f, 1.0f, 1.0f};
    float shininess = 32.0f;
    int texture_index = 0;
};
```

**2. UI меняет индекс у выбранного экземпляра:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1515–1518.

```cpp
    ImGui::RadioButton("First", &selected_object, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Second", &selected_object, 1);
    Object& object = objects[selected_object];
```

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1526–1535.

```cpp
    if (ImGui::BeginCombo("Texture", textures[object.texture_index].name.c_str())) {
        for (int i = 0; i < static_cast<int>(textures.size()); ++i) {
            const bool selected = object.texture_index == i;
            if (ImGui::Selectable(textures[i].name.c_str(), selected)) {
                object.texture_index = i;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
```

**3. Цикл рисования берёт набор по индексу объекта:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1674–1680.

```cpp
    for (int i=0; i<2; ++i) {
        const uint32_t dynamic_offset = static_cast<uint32_t>(model_stride * i);
        const VkDescriptorSet descriptor_set =
            textures[objects[i].texture_index].descriptor_set;
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &descriptor_set,
                                1, &dynamic_offset);
```

Причинная цепочка: пользователь выбирает имя → Selectable записывает `object.texture_index` → render обращается к `textures[objects[i].texture_index]` → привязывает её descriptor_set → GLSL читает binding 1 этого набора. Динамическое смещение UBO остаётся отдельным выбором свойств объекта. Поэтому два объекта могут иметь разные текстуры или разделять одну, сохраняя разные матрицы.


## 16. Дополнительный пункт 2: блок push-констант и его описание конвейеру

### Что было

После первого дополнительного пункта шейдер всегда выполнял одну обычную выборку. Pipeline layout описывал только наборы, без диапазона push-констант.

**Источник кода:** Git `bb540c8:shaders/octahedron.frag`, строки 88–90.

```glsl
void main() {
    vec3 albedo = texture(albedo_texture, fragment_uv).rgb;
    vec3 N = safeNormalize(world_normal);
```

**Источник кода:** Git `bb540c8:source/application.cpp`, строки 1124–1135.

```cpp
    const VkDescriptorSetLayout pipeline_set_layouts[] = {
        scene_descriptor_layout,
        model_descriptor_layout
    };

    const VkPipelineLayoutCreateInfo pipeline_layout{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 2,
        .pSetLayouts = pipeline_set_layouts,
    };

    if (vkCreatePipelineLayout(
```



### Что нужно сделать и почему

[Дополнительное задание 2, страница 3](Lab%20%233%20Texture%20mapping.pdf#page=3) и [условие, страница 2](Lab%20%233%20Texture%20mapping.pdf#page=2): включение нетривиального сэмплирования реализовать через push-константы, не добавляя флаг в uniform-структуру модели. [Лекция 6, слайды 16–18](CG%20Lecture%20%236%20Dynamic%20UBOs%20and%20Push%20constants.pptx).

### Что должно быть использовано: определения

- **Push-константы** — небольшой блок параметров шейдера, значения которого задаются командами Vulkan без отдельного UBO-дескриптора
- **Pipeline layout** — описание наборов и диапазонов push-констант конвейера
- **static_assert** — проверка условия при компиляции
- **sizeof / offsetof** — размер типа / смещение поля в байтах
- **uint32_t и uint** — использованные 32-битные типы целого флага на CPU и в GLSL

### Что было сделано

**1. Добавлена структура C++ и проверки размера и смещения:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 61–67.

```cpp
struct SamplingPushConstants {
    float time;
    uint32_t enabled;
};

static_assert(sizeof(SamplingPushConstants) == 8);
static_assert(offsetof(SamplingPushConstants, enabled) == 4);
```

**2. Объявлен диапазон и подключён к pipeline layout:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1139–1151.

```cpp
    const VkPushConstantRange sampling_push_range{
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(SamplingPushConstants),
    };

    const VkPipelineLayoutCreateInfo pipeline_layout{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 2,
        .pSetLayouts = pipeline_set_layouts,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &sampling_push_range,
    };
```

**3. Объявлен соответствующий GLSL-блок:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 28–31.

```glsl
layout(push_constant) uniform SamplingPushConstants {
    float time;
    uint enabled;
} sampling;
```

Поле time занимает первые 4 байта, enabled — следующие 4. Структуры совпадают по расположению; размер 8 байт и offset 4 проверяются. Диапазон offset 0, size 8 доступен fragment stage. Сами значения здесь ещё не отправляются — это отдельная команда перед draw.


## 17. Дополнительный пункт 2: время, переключатель и передача перед каждым draw

### Что было

Имелось время анимации геометрии, которое увеличивалось только при playing. В цикле рисования не было передачи параметров эффекта.

**Источник кода:** Git `bb540c8:source/application.cpp`, строки 1295–1300.

```cpp
void update(double time) {
    double delta = last_time < 0 ? 0 : time-last_time;
    last_time = time;
    if (playing) animation_time += delta * speed;
    ImGui_ImplVulkan_NewFrame();

```

**Источник кода:** Git `bb540c8:source/application.cpp`, строки 1652–1660.

```cpp
    for (int i=0; i<2; ++i) {
        const uint32_t dynamic_offset = static_cast<uint32_t>(model_stride * i);
        const VkDescriptorSet descriptor_set =
            textures[objects[i].texture_index].descriptor_set;
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &descriptor_set,
                                1, &dynamic_offset);
        vkCmdDrawIndexed(fd.command_buffer, sizeof(indices) / sizeof(indices[0]), 1, 0, 0, 0);
    }
```



### Что нужно сделать и почему

[Дополнительное задание 2, страница 3](Lab%20%233%20Texture%20mapping.pdf#page=3): эффект должен зависеть от времени, применяться к одному объекту и включаться через push-константы. UI-переключатель добавлен для сравнения обычной и волновой выборки; его внешний вид заданием не предписан.

### Что должно быть использовано: определения

- **Время эффекта** — число секунд основного цикла, независимое от playing геометрии
- **enabled** — флаг 0 или 1
- **vkCmdPushConstants** — команда записи блока параметров для последующих операций
- **Состояние командного буфера** — установленные параметры действуют для следующих команд до изменения

### Что было сделано

**1. Добавлены состояние и время:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 155–156.

```cpp
bool waves_enabled = true;
float waves_time = 0.0f;
```

**2. Каждый кадр время обновляется независимо от playing:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1313–1318.

```cpp
void update(double time) {
    waves_time = static_cast<float>(time);
    double delta = last_time < 0 ? 0 : time-last_time;
    last_time = time;
    if (playing) animation_time += delta * speed;
    ImGui_ImplVulkan_NewFrame();
```

**3. Для выбранного First показывается Checkbox:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1523–1525.

```cpp
    if (selected_object == 0) {
        ImGui::Checkbox("Waves", &waves_enabled);
    }
```

**4. Перед каждым объектом передаётся блок:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1681–1688.

```cpp
        const SamplingPushConstants sampling{
            .time = waves_time,
            .enabled = (waves_enabled && i == 0) ? 1u : 0u,
        };
        vkCmdPushConstants(fd.command_buffer, vk_pipeline_layout,
                           VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(sampling), &sampling);
        vkCmdDrawIndexed(fd.command_buffer, sizeof(indices) / sizeof(indices[0]), 1, 0, 0, 0);
```

`i` — номер объекта. Условие `(waves_enabled && i == 0)` превращается в 1 только для первого объекта, иначе в 0. `1u/0u` — беззнаковые целые. Передача выполняется и для второго draw, чтобы он не использовал включённый флаг первого. `time` содержит waves_time; данные записываются с offset 0, размером sizeof(sampling), для fragment stage. Кнопка Play останавливает геометрию, но волны продолжают двигаться: это намеренное разделение для демонстрации.


## 18. Дополнительный пункт 2: обе формулы волновых UV

### Что было

Использовались только исходные интерполированные UV, поэтому на неподвижной поверхности рисунок не менялся.

**Источник кода:** Git `bb540c8:shaders/octahedron.frag`, строки 88–90.

```glsl
void main() {
    vec3 albedo = texture(albedo_texture, fragment_uv).rgb;
    vec3 N = safeNormalize(world_normal);
```



### Что нужно сделать и почему

[Дополнительное задание 2, страница 3](Lab%20%233%20Texture%20mapping.pdf#page=3): несколько выборок одного изображения по разным координатам, зависящим от времени. Волны через sin — выбранная нами реализация, конкретные числа и формулы в задании не предписаны.

### Что должно быть использовано: определения

- **Смещение UV** — изменение места чтения изображения без перемещения геометрии
- **sin** — периодическая функция со значениями [−1;1], аргумент в радианах
- **Амплитуда** — максимальное отклонение смещения от нуля
- **Фаза** — аргумент колебания, изменение которого сдвигает волну
- **Пространственная частота** — коэффициент при UV внутри sin в радианах на единицу UV
- **REPEAT** — повторение текстуры за пределами исходного диапазона UV

### Что было сделано

**1. Сохранена обычная ветка при enabled=0 и получено время:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 93–98.

```glsl
vec3 sampleAlbedo() {
    if (sampling.enabled == 0u) {
        return texture(albedo_texture, fragment_uv).rgb;
    }

    float t = sampling.time;
```

**2. Вычислен первый слой:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 99–102.

```glsl
    vec2 uv1 = fragment_uv + vec2(
        0.04 * sin(fragment_uv.y * 12.0 + t),
        0.03 * sin(fragment_uv.x * 12.0 + t * 0.8)
    );
```

Пусть `u=fragment_uv.x`, `v=fragment_uv.y`, `t=sampling.time` из строки 98. Тогда `u1=u+0.04·sin(12v+t)`, `v1=v+0.03·sin(12u+0.8t)`. Результаты — `uv1.x/y`. Амплитуды 0.04 и 0.03 измерены в UV; 12 — радианы на единицу UV, а не число полных волн. Скорости временной фазы — 1 и 0.8 радиана в секунду. Смещение по U зависит от V и наоборот, поэтому рисунок изгибается, а не просто целиком сдвигается.

**3. Вычислен второй слой:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 103–106.

```glsl
    vec2 uv2 = fragment_uv * 1.5 + vec2(
        0.03 * sin(fragment_uv.y * 9.0 - t * 0.7) - t * 0.025,
        0.03 * sin(fragment_uv.x * 9.0 - t) + t * 0.015
    );
```

`u2=1.5u+0.03·sin(9v−0.7t)−0.025t`, `v2=1.5v+0.03·sin(9u−t)+0.015t`; результаты — `uv2.x/y`. u,v,t имеют прежний смысл. 1.5 — масштаб координат; 0.03 — амплитуда; 9 — пространственная частота; −0.7 и −1 — скорости фаз. Последние члены задают равномерный сдвиг со скоростями −0.025 UV/с по U и +0.015 UV/с по V. При REPEAT масштаб увеличивает повторяемость, выход за [0;1] допускается. Если бы обе выборки использовали одинаковые UV, смешивались бы одинаковые цвета, поэтому второй слой намеренно отличается.


## 19. Дополнительный пункт 2: две выборки, смешивание, модуляция и возврат в освещение

### Что было

После первого дополнительного задания была одна выборка, напрямую становившаяся альбедо. Отдельного смешивания и цветового множителя не было.

**Источник кода:** Git `bb540c8:shaders/octahedron.frag`, строки 88–90.

```glsl
void main() {
    vec3 albedo = texture(albedo_texture, fragment_uv).rgb;
    vec3 N = safeNormalize(world_normal);
```



### Что нужно сделать и почему

[Дополнительное задание 2, страница 3](Lab%20%233%20Texture%20mapping.pdf#page=3): выполнить множественное сэмплирование того же изображения и модуляцию цвета, эффект должен меняться во времени. Требование альбедо из [страницы 1](Lab%20%233%20Texture%20mapping.pdf#page=1) продолжает действовать: результат должен участвовать в освещении.

### Что должно быть использовано: определения

- **Выборка** — получение цвета текстуры по конкретным UV
- **mix** — взвешенное смешивание двух значений
- **Модуляция** — поканальное умножение цвета на множитель
- **RGB-канал** — красная, зелёная или синяя компонента vec3
- **Фазовый сдвиг цвета** — разное положение каналов в цикле изменения множителя

### Что было сделано

**1. Одно изображение читается дважды по разным координатам, результаты смешиваются:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 108–110.

```glsl
    vec3 first = texture(albedo_texture, uv1).rgb;
    vec3 second = texture(albedo_texture, uv2).rgb;
    vec3 blended = mix(first, second, 0.5);
```

`first` и `second` — RGB двух выборок; `blended = first·(1−k)+second·k`, где k=0.5. Значит, вклад каждого 50%, вычисление поканальное.

**2. Вычисляется меняющийся цветовой множитель:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 112–115.

```glsl
    vec3 tint = vec3(0.85) + 0.15 * sin(
        vec3(t * 0.7) + vec3(0.0, 2.1, 4.2)
    );
    return blended * tint;
```

Для канала c: `tint_c=0.85+0.15·sin(0.7t+phase_c)`, `result_c=blended_c·tint_c`. t — время из строки 98; 0.85 — средний множитель, 0.15 — амплитуда, 0.7 — скорость фазы в рад/с. Фазы вектора `vec3(0.0,2.1,4.2)` относятся к R,G,B, в радианах. Каждый канал tint находится от 0.70 до 1.00. Из-за разных фаз меняется оттенок, а не только яркость.

**3. Результат используется как альбедо, а не выводится в обход света:**

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 118–120.

```glsl
void main() {
    vec3 albedo = sampleAlbedo();
    vec3 N = safeNormalize(world_normal);
```

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 81–82.

```glsl
    vec3 diffuse =
        albedo * diffuse_factor;
```

**Источник кода:** [shaders/octahedron.frag](shaders/octahedron.frag), строки 191–198.

```glsl
    vec3 ambient_light =
        albedo *
        scene_uniforms.ambient.rgb;

    out_color = vec4(
        ambient_light + direct_light,
        1.0
    );
```

Итоговый путь: enabled=0 → обычная texture; enabled=1 → два изменённых UV → две texture → mix → умножение на tint. Затем общий расчёт diffuse, specular и ambient. Блик не подменяется текстурой и геометрия не деформируется.


## 20. Пути ресурсов, копирование файлов и воспроизводимая сборка

### Что было

В репозиторном состоянии до лабораторной № 3 не было копирования текстур и подключения их к сборке. В завершённой базе копировался один фиксированный файл. Путь к шейдерам на Windows уже вычислялся относительно exe внутри loadShaderModule — сама эта идея не появилась впервые в лабораторной № 3.

**Источник кода:** Git `0d9c739:CMakeLists.txt`, строки 23–27.

```cmake
endif()

set_target_properties(${PROJECT_NAME} PROPERTIES CXX_STANDARD_REQUIRED TRUE CXX_STANDARD 20)

FetchContent_Declare(
```

**Источник кода:** Git `fddfc3a:CMakeLists.txt`, строки 35–42.

```cmake
add_custom_target(runtime_textures ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${PROJECT_NAME}>/textures"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/textures/albedo.png"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/textures/albedo.png"
    COMMENT "Copying albedo texture next to the executable"
)
add_dependencies(${PROJECT_NAME} runtime_textures)
```

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 145–158.

```cpp

VkShaderModule loadShaderModule(const char path[]) {
    std::filesystem::path shader_path(path);
#ifdef _WIN32
    std::vector<wchar_t> executable_path(32768);
    const DWORD length = GetModuleFileNameW(nullptr, executable_path.data(),
                                           static_cast<DWORD>(executable_path.size()));
    if (length == 0 || length >= executable_path.size()) {
        std::cerr << "Failed to locate executable\n";
        return VK_NULL_HANDLE;
    }
    shader_path = std::filesystem::path(executable_path.data()).parent_path() / shader_path;
#endif
    std::ifstream file(shader_path, std::ios::binary | std::ios::ate);
```



### Что нужно сделать и почему

Прямое требование [страницы 1 задания](Lab%20%233%20Texture%20mapping.pdf#page=1) — загрузка изображений из файловой системы и работа программы. Конкретная схема расположения файлов не предписана. Копирование, общий helper путей и build-lab.cmd — обеспечивающие изменения, чтобы реализованные требования можно было собрать и запустить.

### Что должно быть использовано: определения

- **Рабочая папка** — папка, относительно которой обычно разрешаются относительные пути процесса
- **Папка exe** — место исполняемого файла, которое может отличаться от рабочей папки
- **SPIR-V** — скомпилированное представление шейдера
- **CMake target** — именованная цель сборки и связанных действий

### Что было сделано

**1. Существовавшая логика поиска папки exe вынесена в общий resourcePath и переиспользована шейдером и текстурами:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 163–176.

```cpp
std::filesystem::path resourcePath(const char path[]) {
    std::filesystem::path resource_path(path);
#ifdef _WIN32
    std::vector<wchar_t> executable_path(32768);
    const DWORD length = GetModuleFileNameW(nullptr, executable_path.data(),
                                           static_cast<DWORD>(executable_path.size()));
    if (length == 0 || length >= executable_path.size()) {
        std::cerr << "Failed to locate executable\n";
        return {};
    }
    resource_path = std::filesystem::path(executable_path.data()).parent_path() / resource_path;
#endif
    return resource_path;
}
```

**Источник кода:** [source/application.cpp](source/application.cpp), строки 178–180.

```cpp
VkShaderModule loadShaderModule(const char path[]) {
    const auto shader_path = resourcePath(path);
    std::ifstream file(shader_path, std::ios::binary | std::ios::ate);
```

**Источник кода:** [source/application.cpp](source/application.cpp), строки 632–632.

```cpp
    const auto directory = resourcePath("textures");
```

**2. Шейдеры и вся папка текстур копируются рядом с exe, определён LAB_SHADER_DIR:**

**Источник кода:** [CMakeLists.txt](CMakeLists.txt), строки 25–48.

```cmake
add_custom_target(runtime_shaders ALL
	COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${PROJECT_NAME}>/shaders"
	COMMAND ${CMAKE_COMMAND} -E copy_if_different
		"${CMAKE_SOURCE_DIR}/shaders/octahedron.vert.spv"
		"${CMAKE_SOURCE_DIR}/shaders/octahedron.frag.spv"
		"$<TARGET_FILE_DIR:${PROJECT_NAME}>/shaders"
	COMMENT "Copying shaders next to the executable"
)
add_dependencies(${PROJECT_NAME} runtime_shaders)

add_custom_target(runtime_textures ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${PROJECT_NAME}>/textures"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/textures"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/textures"
    COMMENT "Copying textures next to the executable"
)
add_dependencies(${PROJECT_NAME} runtime_textures)

set_target_properties(${PROJECT_NAME} PROPERTIES CXX_STANDARD_REQUIRED TRUE CXX_STANDARD 20)

target_compile_definitions(${PROJECT_NAME} PRIVATE LAB_SHADER_DIR="shaders")

FetchContent_Declare(
```

**3. Подключены компиляция обоих GLSL и зависимость копирования от неё:**

**Источник кода:** [CMakeLists.txt](CMakeLists.txt), строки 139–145.

```cmake
	compile_shader(octahedron.vert)
	compile_shader(octahedron.frag)

	add_custom_target(shaders DEPENDS ${_SHADER_BINARIES})
	add_dependencies(${PROJECT_NAME} shaders)
	add_dependencies(runtime_shaders shaders)
endif()
```

**4. Сохранён сценарий сборки под MSVC:**

**Источник кода:** [build-lab.cmd](build-lab.cmd), строки 1–18.

```bat
@echo off
setlocal
cd /d "%~dp0"
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
set "LAB_VS="
for /f "tokens=*" %%i in ('vswhere -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath') do set "LAB_VS=%%i"
if not defined LAB_VS exit /b 1
call "%LAB_VS%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if not exist "%VULKAN_SDK%\Include\vulkan\vulkan.h" for /d %%i in ("C:\VulkanSDK\*") do if exist "%%i\Include\vulkan\vulkan.h" set "VULKAN_SDK=%%i"
set "PATH=%VULKAN_SDK%\Bin;%PATH%"
set "LAB_CMAKE=%LAB_VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
set "LAB_NINJA=%LAB_VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
"%LAB_CMAKE%" -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="%LAB_NINJA%" -DFETCHCONTENT_UPDATES_DISCONNECTED=ON
if errorlevel 1 exit /b 1
"%LAB_CMAKE%" --build build-release --parallel
if errorlevel 1 exit /b 1
echo Build complete: build-release\vulkan-starter-app.exe
```

Он находит инструменты Visual Studio, задаёт SDK и Ninja, конфигурирует и собирает build-release. Изображения — отдельные входные файлы, не встроены в exe. Запуск: `./build-release/vulkan-starter-app.exe` из PowerShell; после правок сначала `./build-lab.cmd`. В Windows resourcePath не зависит от текущей рабочей папки. Для переноса exe нужны соседние папки shaders и textures.


## 21. Освобождение ресурсов с учётом всех замен

### Что было

Удалялись отображённые геометрические буферы и два model_buffers[i]. В базе добавилось удаление одной текстуры; после первого дополнительного пункта ресурсов уже несколько.

**Источник кода:** Git `0d9c739:source/application.cpp`, строки 868–887.

```cpp
void shutdown() {
	auto& context = graphics::internal::context;
	vkQueueWaitIdle(context.graphics_queue);

    vkDestroyPipeline(context.device, vk_pipeline, nullptr);
    vkDestroyPipelineLayout(context.device, vk_pipeline_layout, nullptr);
    vkDestroyDescriptorPool(context.device, vk_descriptor_pool, nullptr);
    vkDestroyDescriptorSetLayout(context.device, scene_descriptor_layout, nullptr);
    vkDestroyDescriptorSetLayout(context.device, model_descriptor_layout, nullptr);
    if (vk_vertex_buffer_memory) vmaUnmapMemory(context.allocator, vk_vertex_buffer_allocation);
    if (vk_vertex_buffer) vmaDestroyBuffer(context.allocator, vk_vertex_buffer, vk_vertex_buffer_allocation);
    if (vk_index_buffer_memory) vmaUnmapMemory(context.allocator, vk_index_buffer_allocation);
    if (vk_index_buffer) vmaDestroyBuffer(context.allocator, vk_index_buffer, vk_index_buffer_allocation);
    destroyBuffer(scene_buffer);
    for (int i=0; i<2; ++i) {
        destroyBuffer(model_buffers[i]);
    }
    destroyBuffer(point_lights_buffer);
    destroyBuffer(spot_lights_buffer);
}
```

**Источник кода:** Git `fddfc3a:source/application.cpp`, строки 1240–1250.

```cpp
    destroyBuffer(vertex_buffer);
    destroyBuffer(index_buffer);
    destroyBuffer(scene_buffer);
    destroyBuffer(model_buffer);
    vkDestroySampler(context.device, albedo_sampler, nullptr);
    vkDestroyImageView(context.device, albedo_view, nullptr);
    if (albedo_image) {
        vmaDestroyImage(context.allocator, albedo_image, albedo_allocation);
    }
    destroyBuffer(point_lights_buffer);
    destroyBuffer(spot_lights_buffer);
```



### Что нужно сделать и почему

[Задание, страница 1](Lab%20%233%20Texture%20mapping.pdf#page=1) требует работающую Vulkan-программу, но не задаёт отдельный текстовый пункт о cleanup. Освобождение — обязательное следствие создания ресурсов. Оно должно соответствовать заменам буферов и количеству текстур, иначе возможны утечки или обращение GPU к удалённым данным.

### Что должно быть использовано: определения

- **Время жизни ресурса** — период от создания до безопасного уничтожения
- **Ожидание GPU** — гарантия завершения команд перед освобождением используемой памяти
- **Пул дескрипторов** — при уничтожении освобождает выделенные из него наборы
- **Unmap** — завершение отображения памяти CPU; сам по себе не уничтожает ресурс

### Что было сделано

**1. Для Buffer применяется helper: он снимает mapping только если он есть, уничтожает ресурс и обнуляет поля:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 275–284.

```cpp
void destroyBuffer(Buffer& buffer) {
    auto& context = graphics::internal::context;
    if (buffer.memory) {
        vmaUnmapMemory(context.allocator, buffer.allocation);
    }
    if (buffer.handle) {
        vmaDestroyBuffer(context.allocator, buffer.handle, buffer.allocation);
    }
    buffer = {};
}
```

**2. Итоговый shutdown соответствует новым ресурсам:**

**Источник кода:** [source/application.cpp](source/application.cpp), строки 1288–1311.

```cpp
void shutdown() {
	auto& context = graphics::internal::context;
	vkQueueWaitIdle(context.graphics_queue);

    vkDestroyPipeline(context.device, vk_pipeline, nullptr);
    vkDestroyPipelineLayout(context.device, vk_pipeline_layout, nullptr);
    vkDestroyDescriptorPool(context.device, vk_descriptor_pool, nullptr);
    vkDestroyDescriptorSetLayout(context.device, scene_descriptor_layout, nullptr);
    vkDestroyDescriptorSetLayout(context.device, model_descriptor_layout, nullptr);
    destroyBuffer(vertex_buffer);
    destroyBuffer(index_buffer);
    destroyBuffer(scene_buffer);
    destroyBuffer(model_buffer);
    for (const Texture& texture : textures) {
        vkDestroySampler(context.device, texture.sampler, nullptr);
        vkDestroyImageView(context.device, texture.view, nullptr);
        if (texture.image) {
            vmaDestroyImage(context.allocator, texture.image, texture.allocation);
        }
    }
    textures.clear();
    destroyBuffer(point_lights_buffer);
    destroyBuffer(spot_lights_buffer);
}
```

Сначала ждём очередь, затем удаляем pipeline, layout и пул. Геометрия и общий UBO удаляются через destroyBuffer. Текстуры освобождаются в цикле: sampler, view, image и allocation, затем очищается textures. Для push-констант отдельного буфера и отдельного удаления нет. Источники света и scene_buffer остаются частью предыдущей работы и также освобождаются.
