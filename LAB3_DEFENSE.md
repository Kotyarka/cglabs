# Речь для защиты лабораторной работы № 3

## Определения

- **Текстура** — изображение, из которого шейдер получает данные, например цвет поверхности.
- **Тексель** — элемент изображения текстуры, аналог пикселя. Тексель текстуры и пиксель экрана — разные понятия.
- **UV-координаты** — две координаты места на текстуре: U по горизонтали и V по вертикали. Обычно исходные значения задают в диапазоне от 0 до 1.
- **Интерполяция** — вычисление промежуточных значений между данными вершин. GPU получает UV и другие атрибуты для фрагментов внутри треугольника.
- **Сэмплирование** — получение значения текстуры по координатам с учётом правил sampler.
- **Sampler (`VkSampler`)** — объект с настройками фильтрации и адресации текстуры; сам пиксели не хранит.
- **Линейная фильтрация** — смешивание соседних текселей при выборке. Для двумерной текстуры внутри одного mip-уровня это билинейная фильтрация.
- **Адресация `REPEAT`** — повторение изображения при выходе UV за диапазон от 0 до 1.
- **Mip-уровень** — версия текстуры с определённым разрешением. В базовом задании создан только исходный уровень.
- **RGBA8 / `R8G8B8A8_UNORM`** — четыре канала по 8 бит: красный, зелёный, синий и альфа. `UNORM` преобразует целые значения каналов в числа от 0 до 1 при чтении.
- **Альбедо** — основной цвет поверхности, используемый в расчёте освещения; теперь берётся из текстуры.
- **Ambient** — фоновая составляющая освещения, которая в нашей модели не зависит от направления источника.
- **Блинн-Фонг** — используемая модель освещения с диффузной составляющей и бликом. Для блика используется полувектор между направлениями к свету и камере.
- **Staging-буфер** — временный буфер, в который записывает CPU и из которого GPU копирует данные в конечный ресурс.
- **Device-local память** — память с флагом `DEVICE_LOCAL`, подходящая для работы GPU. Этот флаг сам по себе не означает запрет доступа CPU.
- **Изображение (`VkImage`)** — ресурс Vulkan для хранения изображения с размерами, форматом и уровнями.
- **Представление изображения (`VkImageView`)** — описание того, какую часть изображения и в каком виде использовать для доступа.
- **Барьер памяти** — команда синхронизации: задаёт зависимости между операциями и доступность результатов записи для последующего чтения. Барьер изображения также может менять его layout.
- **Image layout** — состояние использования изображения, например для копирования или чтения в шейдере. Это не то же самое, что layout дескрипторов.
- **Командный буфер** — записанный список команд для отправки GPU. Пул командных буферов выделяет память для таких списков.
- **Очередь GPU** — объект, в который отправляют командные буферы на выполнение. `vkQueueWaitIdle` ждёт завершения ранее отправленной работы очереди.
- **Uniform-буфер (UBO)** — буфер с параметрами, которые шейдер читает при рисовании: матрицами, материалом и другими данными.
- **Динамический UBO** — uniform-буфер, участок чтения которого выбирается дополнительным байтовым смещением при привязке набора дескрипторов.
- **Дескриптор** — описание ресурса для доступа из шейдера. Сам ресурс и его данные не копируются в дескриптор.
- **Pipeline / конвейер** — объект с шейдерами и настройками обработки геометрии. Pipeline layout описывает наборы дескрипторов и диапазоны push-констант.
- **Выравнивание** — требование к кратности адреса или смещения. `model_stride` — расстояние между началами структур моделей с учётом этого требования.
- **LodePNG** — библиотека декодирования PNG в массив пикселей. PNG — файловый формат, а не готовый ресурс Vulkan.

Номера строк сверены с текущим кодом, включающим оба дополнительных задания. Здесь объясняется именно переход от лабораторной № 2 к базовому заданию № 3. Для демонстрации базы нужно отключить `Waves` и выбрать одинаковую текстуру у обоих объектов.

**Логика работы:** PNG-файл → пиксели в RAM → изображение GPU → доступ через дескриптор → выборка по UV → альбедо в освещении. Отдельное требование базы: геометрия в памяти GPU и один динамический UBO моделей.

## 1. Почему вместо цвета потребовалось изображение

«В лабораторной № 2 основной цвет поверхности задавался одним RGB-значением. Поэтому поверхность не могла показывать рисунок. В лабораторной № 3 нужно заменить постоянное альбедо цветом из изображения. Но PNG — сжатый файл, который шейдер не может читать напрямую. Сначала подключаю LodePNG и декодирую файл на CPU.»

**Показать:** [CMakeLists.txt](CMakeLists.txt), строки **72–76**.

```cmake
FetchContent_Declare(
	lodepng
	GIT_REPOSITORY https://github.com/lvandeve/lodepng.git
	GIT_TAG master
)
```
**Показать:** [CMakeLists.txt](CMakeLists.txt), строки **93–94**.

```cmake
target_sources(${PROJECT_NAME} PRIVATE ${lodepng_SOURCE_DIR}/lodepng.cpp)
target_include_directories(${PROJECT_NAME} PRIVATE ${lodepng_SOURCE_DIR})
```
**Показать:** [source/application.cpp](source/application.cpp), строки **453–458**.

```cpp
    const unsigned error = lodepng::decode(
        pixels,
        width,
        height,
        texture_path.string()
    );
```

«Получаю массив pixels и размеры width и height. Теперь есть распакованные пиксели, но они ещё находятся в оперативной памяти. Следовательно, следующий шаг — создать изображение, которое сможет использовать GPU.»

## 2. Почему массива пикселей недостаточно

«Вектор pixels — обычная память C++. Он не описывает текстуру Vulkan и не привязан к шейдеру. Поэтому создаю VkImage с размерами декодированного файла и выделяю для него device-local память.»

**Показать:** [source/application.cpp](source/application.cpp), строки **468–487**.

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
```

«Формат R8G8B8A8_UNORM соответствует четырём каналам по 8 бит. TRANSFER_DST разрешает загрузить пиксели копированием, SAMPLED — использовать их при выборке. Создано место для текстуры, но его ещё нужно заполнить.»

## 3. Почему нужен staging, а не memcpy в изображение

«В выбранном способе загрузки я не отображаю память VkImage для CPU. Поэтому нельзя просто передать VkImage в memcpy. Создаю промежуточный staging-буфер с доступом CPU, записываю туда пиксели и делаю flush.»

**Показать:** [source/application.cpp](source/application.cpp), строки **545–565**.

```cpp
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
**Показать:** [source/application.cpp](source/application.cpp), строки **601–607**.

```cpp
        vkCmdCopyBufferToImage(
            command,
            staging.handle,
            texture.image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1, &copy
        );
```

«memcpy заполняет промежуточную память, а vkCmdCopyBufferToImage уже поручает GPU перенести эти байты в изображение. Это две разные операции. После копирования пиксели оказываются в конечном ресурсе GPU.»

## 4. Почему копирование сопровождается барьерами и ожиданием

«В Vulkan нужно явно описать, когда изображение является целью копирования, а когда источником чтения шейдера. Поэтому до копирования перевожу его из UNDEFINED в TRANSFER_DST_OPTIMAL, после — в SHADER_READ_ONLY_OPTIMAL.»

**Показать:** [source/application.cpp](source/application.cpp), строки **572–575**.

```cpp
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
```
**Показать:** [source/application.cpp](source/application.cpp), строки **609–612**.

```cpp
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
```

«Барьеры рядом с этими настройками обеспечивают нужную зависимость записи и чтения. Команды выполняются через uploadOnce, начало функции — строка 286. Она отправляет их в очередь и ждёт завершения. Только после этого можно удалить staging: иначе GPU мог бы ещё читать уже освобождённую память.»

## 5. Зачем изображению view и sampler

«Данные уже находятся в VkImage, но для привязки нужно описать доступ к изображению и правила выборки. Поэтому создаю VkImageView и VkSampler.»

**Показать:** [source/application.cpp](source/application.cpp), строки **504–510**.

```cpp
    view_info.image = texture.image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    view_info.subresourceRange.aspectMask =
        VK_IMAGE_ASPECT_COLOR_BIT;
    view_info.subresourceRange.levelCount = 1;
    view_info.subresourceRange.layerCount = 1;
```
**Показать:** [source/application.cpp](source/application.cpp), строки **525–530**.

```cpp
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
```

«View выбирает цветное изображение, его уровень и слой. Sampler задаёт линейную фильтрацию и REPEAT. При выборке между текселями цвета смешиваются; при выходе UV за диапазон от нуля до единицы рисунок повторяется. Однако пока не определено, какое место изображения соответствует поверхности — для этого нужны UV.»

## 6. Почему вершинам нужны UV

«Позиция вершины показывает её место в модели, а нормаль — направление для освещения. Ни одно из этих полей само по себе не задаёт место чтения изображения. Поэтому добавляю uv и вычисляю их из X и Z.»

**Показать:** [source/application.cpp](source/application.cpp), строки **29–33**.

```cpp
struct Vertex {
    float position[3];
    float normal[3];
    float uv[2];
};
```
**Показать:** [source/application.cpp](source/application.cpp), строки **821–822**.

```cpp
        vertices[i].uv[0] = (positions[i][0] + 1.0f) * 0.5f;
        vertices[i].uv[1] = (positions[i][2] + 1.0f) * 0.5f;
```

«В формулах u = (x + 1) / 2 и v = (z + 1) / 2 переменные x и z — positions[i][0] и positions[i][2]. Результаты u и v записываются в uv[0] и uv[1]. Координаты от −1 до 1 переводятся в диапазон от 0 до 1. Так получается простая проекция по X и Z без увеличения числа вершин; верхняя и нижняя половины используют одинаковое отображение.»

## 7. Почему UV нужно провести через конвейер

«Добавить поле в C++ недостаточно: GPU должен знать его формат и смещение в вершине. Для этого в vertex_attributes описан location = 2, формат из двух float и offsetof(Vertex, uv). Далее передаю этот атрибут из вершинного шейдера во фрагментный.»

**Показать:** [shaders/octahedron.vert](shaders/octahedron.vert), строки **3–9**.

```glsl
layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;

layout(location = 0) out vec3 world_position;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec2 fragment_uv;
```
**Показать:** [shaders/octahedron.vert](shaders/octahedron.vert), строки **29–32**.

```glsl
void main() {
    vec4 position = model_uniforms.model * vec4(in_position, 1.0);
    fragment_uv = in_uv;
    world_position = position.xyz;
```
**Показать:** [shaders/octahedron.frag](shaders/octahedron.frag), строки **3–5**.

```glsl
layout(location = 0) in vec3 world_position;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec2 fragment_uv;
```

«Вершины задают UV только в углах треугольника. GPU интерполирует их внутри него, поэтому fragment_uv содержит координаты текущего фрагмента. Теперь шейдер знает, откуда читать текстуру.»

## 8. Почему ресурсы связываются дескрипторами

«Наличие изображения в памяти и переменной sampler2D в GLSL ещё не связывает их друг с другом. Поэтому в layout материала описываю привязку текстуры, а при записи набора передаю реальные view и sampler.»

**Показать:** [source/application.cpp](source/application.cpp), строки **975–981**.

```cpp
        {
            .binding = 1,
            .descriptorType =
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        },
```
**Показать:** [source/application.cpp](source/application.cpp), строки **1106–1110**.

```cpp
        const VkDescriptorImageInfo image_info{
            .sampler = texture.sampler,
            .imageView = texture.view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };
```
**Показать:** [source/application.cpp](source/application.cpp), строки **1121–1128**.

```cpp
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = texture.descriptor_set,
                .dstBinding = 1,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &image_info,
            },
```
**Показать:** [shaders/octahedron.frag](shaders/octahedron.frag), строки **26–26**.

```glsl
layout(set = 1, binding = 1) uniform sampler2D albedo_texture;
```

«binding = 1 в C++ соответствует binding = 1 в GLSL, а набор материала привязывается как set = 1. Поэтому вызов texture получает доступ к загруженному изображению. В текущем коде эта запись выполняется для каждой текстуры — это уже расширение первого дополнительного задания; в базе использовался один общий набор материала.»

## 9. Почему изменены и diffuse, и ambient

«Полученный из текстуры цвет должен заменить прежнее альбедо в освещении. Если использовать его только при выводе, можно потерять освещение; если заменить только diffuse, фоновая составляющая останется старого цвета. Поэтому использую текстурный albedo в обеих составляющих.»

**Показать:** [shaders/octahedron.frag](shaders/octahedron.frag), строки **93–96**.

```glsl
vec3 sampleAlbedo() {
    if (sampling.enabled == 0u) {
        return texture(albedo_texture, fragment_uv).rgb;
    }
```
**Показать:** [shaders/octahedron.frag](shaders/octahedron.frag), строки **118–119**.

```glsl
void main() {
    vec3 albedo = sampleAlbedo();
```
**Показать:** [shaders/octahedron.frag](shaders/octahedron.frag), строки **81–82**.

```glsl
    vec3 diffuse =
        albedo * diffuse_factor;
```
**Показать:** [shaders/octahedron.frag](shaders/octahedron.frag), строки **191–198**.

```glsl
    vec3 ambient_light =
        albedo *
        scene_uniforms.ambient.rgb;

    out_color = vec4(
        ambient_light + direct_light,
        1.0
    );
```

«При выключенных волнах sampleAlbedo возвращает обычную выборку. Её RGB становится albedo. В выражении albedo * diffuse_factor цвет умножается на коэффициент освещения поверхности; в albedo * scene_uniforms.ambient.rgb — на фоновое освещение. Затем ambient_light и direct_light складываются. Блик по-прежнему задаётся параметрами материала. Итоговое выражение существующей blinnPhong на строках 87–90 дополнительно умножает сумму diffuse и specular на diffuse_factor.»

## 10. Зачем вершины и индексы тоже перенесены через staging

«Текстура уже загружается в память GPU, но базовое задание требует того же для геометрии. Старые буферы заполнялись непосредственно с CPU. Поэтому заменяю их конечными device-local буферами с TRANSFER_DST, а запись выполняю через staging.»

**Показать:** [source/application.cpp](source/application.cpp), строки **381–391**.

```cpp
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
```
**Показать:** [source/application.cpp](source/application.cpp), строки **410–415**.

```cpp
        vkCmdCopyBuffer(
            command,
            staging.handle,
            destination.handle,
            1, &copy
        );
```

«Для линейных данных используется vkCmdCopyBuffer, а не копирование в изображение. Барьер на строках 417–437 обеспечивает чтение вершин и индексов после записи. Одна функция createGpuBuffer применяется к обоим буферам при запуске; каждый кадр они заново не загружаются.»

## 11. Почему вместо двух UBO сделан один динамический

«У объектов разные матрицы и параметры блика. Раньше для каждой структуры выделялся свой буфер. По заданию нужно хранить их в одном буфере и выбирать нужную структуру при рисовании. Но начала структур нельзя размещать произвольно: GPU требует выравнивание динамических смещений.»

**Показать:** [source/application.cpp](source/application.cpp), строки **861–871**.

```cpp
    const VkDeviceSize alignment =
        properties.limits.minUniformBufferOffsetAlignment;

    model_stride =
        ((sizeof(ModelUniforms) + alignment - 1) / alignment) *
        alignment;

    if (!createBuffer(
            model_buffer,
            model_stride * 2,
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
```

«B = sizeof(ModelUniforms) — размер структуры, A = alignment — требуемое выравнивание. Выражение ((B + A − 1) / A) * A округляет размер вверх до кратного A; результат model_stride — расстояние между структурами. Например, при B = 96 и A = 256 получаю stride 256. Для двух объектов выделяется model_stride * 2 байт. Это требование к расположению данных, а не увеличение самих структур.»

## 12. Как общий буфер сохраняет независимость объектов

«Одного выделения буфера недостаточно: данные нужно записать по тем же адресам, по которым их потом прочитает GPU. Поэтому использую одинаковую формулу смещения при записи и при рисовании.»

**Показать:** [source/application.cpp](source/application.cpp), строки **1611–1616**.

```cpp
        auto* destination = static_cast<unsigned char*>(model_buffer.memory) +
                            model_stride * i;
        std::memcpy(destination, &model_data, sizeof(model_data));
    }
    vmaFlushAllocation(context.allocator, model_buffer.allocation,
                       0, model_stride * 2);
```
**Показать:** [source/application.cpp](source/application.cpp), строки **1674–1680**.

```cpp
    for (int i=0; i<2; ++i) {
        const uint32_t dynamic_offset = static_cast<uint32_t>(model_stride * i);
        const VkDescriptorSet descriptor_set =
            textures[objects[i].texture_index].descriptor_set;
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &descriptor_set,
                                1, &dynamic_offset);
```

«Адрес записи равен base + stride * i: base — model_buffer.memory, stride — model_stride, i — индекс объекта. Приведение к unsigned char* делает арифметику байтовой. Динамическое смещение равно stride * i. Для первого объекта оно ноль, для второго — stride. Поэтому каждый draw читает свои свойства. Для базы набор был общим; в текущем коде выбор набора по текстуре добавлен первым дополнительным пунктом.»

## 13. Почему ресурсы копируются рядом с программой и удаляются при закрытии

«После сборки программа должна найти изображение и шейдеры, а после выполнения — освободить выделенные ресурсы. Поэтому CMake копирует файлы рядом с exe, resourcePath строит путь от exe в Windows, а shutdown удаляет ресурсы после ожидания GPU.»

**Показать:** [CMakeLists.txt](CMakeLists.txt), строки **35–42**.

```cmake
add_custom_target(runtime_textures ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${PROJECT_NAME}>/textures"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/textures"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/textures"
    COMMENT "Copying textures next to the executable"
)
add_dependencies(${PROJECT_NAME} runtime_textures)
```
**Показать:** [source/application.cpp](source/application.cpp), строки **1297–1308**.

```cpp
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
```

«Ресурсы доступны при запуске из другой рабочей папки. При закрытии не остаются выделенные буферы и изображения. В текущем коде текстуры удаляются в цикле, потому что первое дополнительное задание расширило их количество.»
