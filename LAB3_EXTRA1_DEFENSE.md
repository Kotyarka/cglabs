# Защита лабораторной № 3: дополнительное задание 1

## Определения

- **Текстура** — изображение, используемое шейдером как источник данных. В работе содержит основной цвет поверхности.
- **Материал** — параметры внешнего вида объекта: текстура альбедо, цвет блика и коэффициент блика. В задании отдельный набор дескрипторов создаётся для каждой текстуры.
- **Объект / модель** — рисуемый экземпляр геометрии со своей трансформацией и параметрами материала. Два объекта могут использовать одну текстуру.
- **Альбедо** — основной цвет поверхности до учёта освещения, получаемый здесь из текстуры.
- **`Texture`** — наша C++-структура, объединяющая имя изображения, его ресурсы Vulkan и набор дескрипторов.
- **Индекс текстуры (`texture_index`)** — целый номер элемента в `textures`, начиная с нуля. Это не индекс вершины и не дескриптор Vulkan.
- **Декодирование PNG** — преобразование сжатого файла изображения в массив пикселей. В работе выполняется библиотекой LodePNG.
- **Staging-буфер** — промежуточный буфер с доступом CPU, из которого GPU копирует данные в конечный ресурс.
- **VMA / `VmaAllocation`** — библиотека управления памятью Vulkan и обозначение выделенного участка памяти.
- **`VkImage`** — ресурс изображения GPU. `VkImageView` описывает представление изображения для доступа.
- **Sampler (`VkSampler`)** — настройки чтения текстуры: фильтрация и поведение при выходе координат за диапазон.
- **UV-координаты** — две координаты места на текстуре. Сэмплирование — получение цвета по этим координатам с учётом sampler.
- **Шейдер / GLSL** — программа GPU и язык, на котором она написана в проекте.
- **Дескриптор** — описание ресурса, доступного шейдеру. Дескриптор ссылается на данные, а не хранит их копию.
- **Набор дескрипторов (`descriptor set`)** — группа привязок ресурсов. В нашем наборе материала находятся динамический UBO и пара изображение–sampler.
- **`set` и `binding`** — номер набора в pipeline layout и номер привязки внутри набора соответственно.
- **`COMBINED_IMAGE_SAMPLER`** — тип дескриптора, объединяющий представление изображения и sampler.
- **Descriptor set layout** — описание структуры набора: какие привязки и типы ресурсов в нём допустимы. Один layout может использоваться для множества наборов.
- **Пул дескрипторов** — объект Vulkan, из которого выделяются наборы и дескрипторы. Его размер задаётся с учётом количества текстур.
- **Uniform-буфер (UBO)** — буфер параметров шейдера, например матрицы модели и свойств материала.
- **Динамический UBO** — UBO, участок чтения которого выбирается байтовым смещением при привязке набора. Общий буфер не дублируется при создании новых дескрипторов.
- **Выравнивание и stride** — выравнивание задаёт допустимую кратность смещения; `model_stride` хранит расстояние между структурами моделей с учётом этого требования.
- **Динамическое смещение (`dynamic_offset`)** — добавочный сдвиг начала чтения UBO в байтах для текущего рисования.
- **Pipeline layout** — описание наборов дескрипторов и push-констант, используемых конвейером.
- **Привязка ресурсов** — выбор набора и динамического смещения командами перед рисованием. `vkCmdBindDescriptorSets` записывает этот выбор в командный буфер.
- **ImGui / Combo / Selectable** — библиотека интерфейса, выпадающий список и выбираемый пункт этого списка.
- **Push-константы** — небольшой блок параметров, записываемый командами Vulkan для шейдеров. В текущем проекте относится к волнам из второго дополнительного пункта.

Номера строк относятся к текущим исходникам с волновым эффектом. Этот текст объясняет переход от одной общей текстуры к нескольким материалам. Определения выше сохранены.

**Логика изменения:** несколько файлов → несколько ресурсов Texture → набор на каждую текстуру → индекс выбора у объекта → привязка соответствующего набора перед draw.

## 1. Почему нельзя оставить одну глобальную текстуру

«В базе оба объекта ссылались на одно изображение. Для независимого выбора нужны несколько изображений одновременно. Перезагружать единственный ресурс при выборе неудобно: изменение затронуло бы общий ресурс. Поэтому храню все текстуры, а у объекта буду менять только выбор.»

**Показать:** [source/application.cpp](source/application.cpp), строки **97–106**.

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

«Каждый элемент Texture хранит собственные image, allocation, view, sampler и descriptor_set. name нужен интерфейсу. Вектор textures позволяет создать столько ресурсов, сколько найдено файлов. Теперь нужно наполнить эту коллекцию.»

## 2. Почему загрузчик получает путь параметром

«Раньше загрузчик читал фиксированный albedo.png. Тогда вызов функции несколько раз загрузил бы одно и то же изображение. Поэтому сначала собираю пути всех PNG, затем передаю каждый путь и соответствующую структуру в загрузчик.»

**Показать:** [source/application.cpp](source/application.cpp), строки **631–643**.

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
```
**Показать:** [source/application.cpp](source/application.cpp), строки **648–656**.

```cpp
    std::sort(paths.begin(), paths.end());
    textures.resize(paths.size());
    for (size_t i = 0; i < paths.size(); ++i) {
        textures[i].name = paths[i].filename().string();
        if (!createAlbedoTexture(textures[i], paths[i])) {
            std::cerr << "Failed to load texture: " << paths[i] << '\n';
            return false;
        }
    }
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

«directory_iterator просматривает папку, приведение расширения к нижнему регистру позволяет принять .PNG и .png. Сортировка стабилизирует порядок. resize создаёт нужное количество элементов. В цикле createAlbedoTexture заполняет конкретную структуру конкретным изображением; ошибка любого файла прерывает инициализацию вместо создания нерабочего пункта списка.»

## 3. Почему увеличение числа изображений меняет пул

«Текстуры уже загружены, но шейдер получает ресурсы через наборы дескрипторов. По заданию для каждой текстуры нужен свой набор. Значит, прежней ёмкости пула для одного материала больше недостаточно. Вычисляю её из textures.size().»

**Показать:** [source/application.cpp](source/application.cpp), строки **1001–1013**.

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

«При N = texture_count нужны N дескрипторов изображения–sampler и N дескрипторов динамического UBO. Наборов нужно N + 1: материалы и сцена. Это N ссылок на общий UBO, а не N копий его данных.»

## 4. Как каждый ресурс получает собственный набор

«Одного увеличения пула недостаточно — наборы ещё нужно выделить и запомнить. Для материалов использую одинаковый layout, потому что у каждого одинаковые типы привязок. Изображения при этом могут различаться.»

**Показать:** [source/application.cpp](source/application.cpp), строки **1026–1029**.

```cpp
    std::vector<VkDescriptorSetLayout> allocation_layouts(
        texture_count + 1, model_descriptor_layout);
    allocation_layouts[0] = scene_descriptor_layout;
    std::vector<VkDescriptorSet> allocated_sets(texture_count + 1);
```
**Показать:** [source/application.cpp](source/application.cpp), строки **1048–1052**.

```cpp
    scene_descriptor_set = allocated_sets[0];

    for (size_t i = 0; i < textures.size(); ++i) {
        textures[i].descriptor_set = allocated_sets[i + 1];
    }
```
**Показать:** [source/application.cpp](source/application.cpp), строки **1099–1103**.

```cpp
    const VkDescriptorBufferInfo model_buffer_info{
        .buffer = model_buffer.handle,
        .offset = 0,
        .range = sizeof(ModelUniforms),
    };
```
**Показать:** [source/application.cpp](source/application.cpp), строки **1105–1132**.

```cpp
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

«Первый набор принадлежит сцене. textures[i] получает allocated_sets[i + 1], потому что нулевой набор уже занят. Во всех наборах binding 0 указывает на model_buffer, а binding 1 — на view и sampler текущей текстуры. vkUpdateDescriptorSets записывает эти связи. Теперь можно выбрать готовый набор, не создавая ресурсы заново.»

## 5. Почему выбор хранится у объекта, а не глобально

«Если хранить один общий индекс выбранной текстуры, оба объекта снова будут переключаться вместе. Поэтому добавляю texture_index в Object: каждый экземпляр хранит собственный номер элемента textures.»

**Показать:** [source/application.cpp](source/application.cpp), строки **131–131**.

```cpp
    int texture_index = 0;
```
**Показать:** [source/application.cpp](source/application.cpp), строки **1518–1518**.

```cpp
    Object& object = objects[selected_object];
```
**Показать:** [source/application.cpp](source/application.cpp), строки **1526–1535**.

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

«object — ссылка на выбранный через First или Second объект. BeginCombo показывает имя его текущей текстуры. Нажатие Selectable записывает индекс только в object.texture_index. Интерфейс изменяет состояние объекта, но пока это лишь число на CPU: следующий шаг должен использовать его в рисовании.»

## 6. Как выбор из интерфейса становится изображением на объекте

«Изменение texture_index само по себе не переключает ресурс GPU. Перед каждым draw беру набор по сохранённому индексу и записываю команду его привязки.»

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
**Показать:** [shaders/octahedron.frag](shaders/octahedron.frag), строки **26–26**.

```glsl
layout(set = 1, binding = 1) uniform sampler2D albedo_texture;
```

«Цепочка textures[objects[i].texture_index].descriptor_set превращает выбор объекта в конкретный набор. vkCmdBindDescriptorSets привязывает его как set 1. Шейдер читает binding 1 этого набора и получает нужную текстуру. Отдельный индекс и массив текстур в GLSL не нужны: выбор уже сделан привязкой.»

## 7. Почему выбор материала не ломает разные трансформации

«Набор теперь выбирается по текстуре, поэтому два объекта могут привязать один и тот же набор. Но матрицы должны оставаться разными. Для этого сохраняю динамическое смещение общего UBO.»

**Показать:** [source/application.cpp](source/application.cpp), строки **1675–1680**.

```cpp
        const uint32_t dynamic_offset = static_cast<uint32_t>(model_stride * i);
        const VkDescriptorSet descriptor_set =
            textures[objects[i].texture_index].descriptor_set;
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &descriptor_set,
                                1, &dynamic_offset);
```

«dynamic_offset = model_stride * i, где i — номер объекта, а model_stride — расстояние между структурами в байтах. Для первого смещение ноль, для второго — model_stride. Набор выбирает текстуру; dynamic_offset выбирает матрицу и материал текущего объекта. Поэтому одинаковая текстура не делает объекты одинаковыми.»

## 8. Что меняется при добавлении файла и при закрытии

«Чтобы новые PNG попали рядом с exe без изменения CMake для каждого файла, копирую всю папку textures. Поскольку ресурсов теперь несколько, освобождение тоже выполняю для всей коллекции.»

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
**Показать:** [source/application.cpp](source/application.cpp), строки **1301–1308**.

```cpp
    for (const Texture& texture : textures) {
        vkDestroySampler(context.device, texture.sampler, nullptr);
        vkDestroyImageView(context.device, texture.view, nullptr);
        if (texture.image) {
            vmaDestroyImage(context.allocator, texture.image, texture.allocation);
        }
    }
    textures.clear();
```

«После добавления файла нужна сборка для копирования и перезапуск для повторного сканирования. При закрытии удаляются ресурсы каждого элемента. Для демонстрации выбираю разные текстуры у First и Second и возвращаюсь к First: его выбор сохраняется. Waves отключаю, чтобы показать только этот пункт.»
