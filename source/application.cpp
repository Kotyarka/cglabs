#include "application.hpp"
#include "math.hpp"

#include <imgui.h>
#include <backends/imgui_impl_vulkan.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <vector>
#include "lodepng.h"

#include <functional>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace application {

namespace {

struct Vertex {
    float position[3];
    float normal[3];
    float uv[2];
};

constexpr float positions[6][3] = {
    {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
};
constexpr uint32_t indices[] = {
    2,0,4, 2,4,1, 2,1,5, 2,5,0,
    3,4,0, 3,1,4, 3,5,1, 3,0,5, // ЛР4: сохраняем индексы нижних граней октаэдра; добавленная запятая позволяет дописать после них геометрию пола.
    6,8,7, 6,9,8 // ЛР4: два треугольника пола используют вершины 6–9; порядок индексов согласован с существующим frontFace CLOCKWISE.
};

struct alignas(16) SceneUniforms {
    float view_projection[16];
    float shadow_projection[16]; // ЛР4: добавляем в UBO сцены матрицу projection * view света; порядок полей совпадает с SceneUniforms в обоих основных шейдерах.

    float camera_position[4];
    float light_direction[4];
    float light_color[4];
    float ambient[4];

    uint32_t light_counts[4];
};

struct alignas(16) ModelUniforms {
    float model[16];

    float albedo[4];
    float specular_shininess[4];
};

struct SamplingPushConstants {
    float time;
    uint32_t enabled;
};

static_assert(sizeof(SamplingPushConstants) == 8);
static_assert(offsetof(SamplingPushConstants, enabled) == 4);

struct alignas(16) PointLight {
    float position[4];
    float color[4];
};

struct alignas(16) SpotLight {
    float position[4];
    float color[4];
    float direction[4];
    float angles[4];
};

struct Buffer {
    VkBuffer handle{};
    VmaAllocation allocation{};
    void* memory{};
};

Buffer vertex_buffer;
Buffer index_buffer;

Buffer scene_buffer;
Buffer model_buffer;
VkDeviceSize model_stride = 0;

Buffer point_lights_buffer;
Buffer spot_lights_buffer;

struct Texture {
    std::string name;
    VkImage image{};
    VmaAllocation allocation{};
    VkImageView view{};
    VkSampler sampler{};
    VkDescriptorSet descriptor_set{};
};

std::vector<Texture> textures;

constexpr uint32_t shadow_map_size = 4096; // ЛР4: карта теней имеет разрешение 4096×4096 текселей; её физический охват задаётся отдельно через shadow_area_size.
struct ShadowMap { // ЛР4: собираем ресурсы теневого прохода в одном объекте, чтобы создавать, использовать и освобождать их согласованно.
    VkFormat format{}; // ЛР4: храним выбранный поддерживаемый формат глубины; нулевое значение соответствует VK_FORMAT_UNDEFINED до поиска.
    VkImage image{}; // ЛР4: изображение хранит глубины ближайших поверхностей со стороны направленного источника света.
    VmaAllocation allocation{}; // ЛР4: VMA-аллокация содержит память изображения карты и освобождается вместе с ним.
    VkImageView view{}; // ЛР4: представление depth-аспекта используется и как attachment записи, и как изображение для проверки тени.
    VkSampler sampler{}; // ЛР4: сравнивающий sampler сопоставляет глубину фрагмента с картой через LESS, вместо возврата обычного цвета.
    Buffer uniforms; // ЛР4: отдельный UBO хранит одну матрицу света для нового shadow.vert; модели берутся из существующего динамического UBO.
    VkDescriptorSet descriptor_set{}; // ЛР4: отдельный набор set 0 связывает UBO матрицы света с теневым вершинным шейдером.
    VkPipeline pipeline{}; // ЛР4: отдельный graphics pipeline рисует только глубину, без фрагментного шейдера и цветовых attachments.
    bool initialized = false; // ЛР4: до первого прохода изображение имеет UNDEFINED layout, а в следующих кадрах его возвращают из состояния чтения.
} shadow; // ЛР4: завершаем описание и создаём общий экземпляр shadow с нулевыми дескрипторами ресурсов.

VkImageAspectFlags shadowAspect() { // ЛР4: выбираем аспекты изображения для переходов layout, учитывая возможное наличие stencil у резервного формата.
    return shadow.format == VK_FORMAT_D32_SFLOAT // ЛР4: проверяем, выбран ли формат только с 32-битной глубиной, без stencil-компоненты.
        ? VK_IMAGE_ASPECT_DEPTH_BIT // ЛР4: для D32_SFLOAT барьер должен охватывать только depth-аспект.
        : VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT; // ЛР4: у резервных depth/stencil форматов переводим оба аспекта; view при этом предоставляет только depth для выборки.
} // ЛР4: завершаем определение маски аспектов, общей для обоих переходов карты в recordShadowPass().

std::vector<PointLight> point_lights;

size_t point_lights_capacity = 1;

std::vector<SpotLight> spot_lights;

size_t spot_lights_capacity = 1;

VkDescriptorSet scene_descriptor_set{};

VkDescriptorSetLayout scene_descriptor_layout{};
VkDescriptorSetLayout model_descriptor_layout{};
VkDescriptorPool vk_descriptor_pool{};
VkPipelineLayout vk_pipeline_layout{};
VkPipeline vk_pipeline{};

struct Object {
    float position[3];
    float rotation[3];
    float scale[3];
    float color[3];
    float specular[3] = {1.0f, 1.0f, 1.0f};
    float shininess = 32.0f;
    int texture_index = 0;
};

constexpr int object_count = 5; // ЛР4: теперь сцена содержит пять моделей: два октаэдра, пол, крону и ствол ёлки.
constexpr int floor_index = 2; // ЛР4: индекс 2 обозначает пол и выбирает его матрицу, текстуру и диапазон индексов.
constexpr int tree_index = 3; // ЛР4: индекс 3 обозначает крону, собранную из трёх пирамид и окрашенную постоянным зелёным материалом.
constexpr int trunk_index = 4; // ЛР4: индекс 4 обозначает отдельную модель ствола с коричневым материалом.
struct MeshRange { uint32_t first_index, index_count; }; // ЛР4: диапазон геометрии задаётся первым элементом и числом элементов индексного буфера, а не смещением в байтах.
MeshRange tree_mesh{}, trunk_mesh{}; // ЛР4: сохраняем диапазоны индексов кроны и ствола после процедурного создания их геометрии.
Object objects[object_count]; // ЛР4: расширяем массив моделей до object_count; те же пять записей используются в обоих проходах и в UBO.
bool playing = false;
int projection_type = 0;
int selected_object = 0;

float field_of_view = 45.0f;
constexpr float ortho_half_height = 3.0f;
float camera_position[3] = {0.0f, 1.75f, 7.0f};
float camera_rotation[3] = {-14.0f, 0.0f, 0.0f};
float light_direction[3] = {-1.0f, -1.0f, -1.0f};
float light_color[3] = {1.0f, 1.0f, 1.0f};
float light_intensity = 1.0f;
float ambient_color[3] = {1.0f, 1.0f, 1.0f};
float ambient_intensity = 0.12f;

float speed = 1;
float radius = 0.65f;
float amplitude = 0.4f;
float spin_speed = 45;
double animation_time = 0;
double last_time = -1;
bool waves_enabled = true;
float waves_time = 0.0f;
float shadow_area_size = 12.0f; // ЛР4: полная сторона квадратной области света равна 12; при фиксированных 4096 текселях больший охват снижает детализацию.
float shadow_depth_bias = 1.25f; // ЛР4: постоянный коэффициент depth bias уменьшает ложное самозатенение; его вклад зависит от формата глубины.
float shadow_slope_bias = 1.0f; // ЛР4: slope bias масштабирует поправку глубины по наклону поверхности и помогает убрать полосы shadow acne.

void resetObjects() {
    objects[0] = {{-1.1f,0,0}, {30,45,0}, {1,1,1}, {1,1,1}};
    objects[1] = {{1.1f,0,0}, {35,-35,10}, {0.75f,0.75f,0.75f}, {0.55f,0.85f,1}};
    objects[floor_index] = {{0,-1.5f,0}, {0,0,0}, {6,1,6}, {1,1,1}, {0.1f,0.1f,0.1f}}; // ЛР4: размещаем пол на Y = −1.5; масштаб 6 по X и Z превращает локальный квадрат 2×2 в площадку 12×12 со слабым бликом.
    objects[tree_index] = {{2.7f,-1.5f,-0.8f}, {0,0,0}, {1,1,1}, {0.025f,0.3f,0.07f}, {0.05f,0.05f,0.05f}, 8}; // ЛР4: размещаем крону над полом, задаём зелёное альбедо, слабый specular и shininess 8 для сплошного материала.
    objects[trunk_index] = {{2.7f,-1.5f,-0.8f}, {0,0,0}, {1,1,1}, {0.25f,0.10f,0.035f}, {0.02f,0.02f,0.02f}, 4}; // ЛР4: ствол имеет ту же опорную позицию, коричневое альбедо, слабый блик и shininess 4.
}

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

VkShaderModule loadShaderModule(const char path[]) {
    const auto shader_path = resourcePath(path);
    std::ifstream file(shader_path, std::ios::binary | std::ios::ate);
    if (!file) {
        std::cerr << "Failed to open shader: " << path << '\n';
        return VK_NULL_HANDLE;
    }
    const auto file_length = file.tellg();
    if (file_length <= 0 || file_length % sizeof(uint32_t) != 0) {
        std::cerr << "Invalid shader size: " << path << '\n';
        return VK_NULL_HANDLE;
    }
    const size_t size = static_cast<size_t>(file_length);
    std::vector<uint32_t> buffer(size / sizeof(uint32_t));

    file.seekg(0);
    file.read(reinterpret_cast<char*>(buffer.data()), size);
    if (!file) {
        std::cerr << "Failed to read shader: " << path << '\n';
        return VK_NULL_HANDLE;
    }
    file.close();

    VkShaderModuleCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = size,
        .pCode = buffer.data(),
    };

    VkShaderModule result;
    if (vkCreateShaderModule(graphics::internal::context.device,
                             &info, nullptr, &result) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return result;
}

math::Matrix4 modelMatrix(int index) {
    const Object& object = objects[index];
    if (index >= floor_index) { // ЛР4: пол, крона и ствол используют неподвижные матрицы; анимация и вращения октаэдров на них не распространяются.
        return math::Matrix4::translation(object.position[0], object.position[1], object.position[2]) * // ЛР4: перенос задаёт положение новой модели в мире; при умножении на столбец он применяется после масштаба.
               math::Matrix4::scale(object.scale[0], object.scale[1], object.scale[2]); // ЛР4: масштабируем локальные координаты пола или ёлки перед переносом; вращение в этой ветке не применяется.
    } // ЛР4: завершаем ранний возврат для неподвижных моделей; прежняя анимация ниже остаётся только у двух октаэдров.
    float x = object.position[0], y = object.position[1], z = object.position[2];
    float rx = math::radians(object.rotation[0]);
    float ry = math::radians(object.rotation[1]);
    float rz = math::radians(object.rotation[2]);
    float t = static_cast<float>(animation_time);
    float phase = t + index * math::pi;
    x += radius * (std::cos(phase) - std::cos(index * math::pi));
    y += amplitude * std::sin(2*phase);
    z += radius * std::sin(phase);
    rx += math::radians(spin_speed) * t * 0.35f;
    ry += math::radians(spin_speed) * t;
    return math::Matrix4::translation(x,y,z) * math::Matrix4::rotationZ(rz) *
           math::Matrix4::rotationY(ry) * math::Matrix4::rotationX(rx) *
           math::Matrix4::scale(object.scale[0], object.scale[1], object.scale[2]);
}

bool createBuffer(
    Buffer& buffer,
    VkDeviceSize size,
    VkBufferUsageFlags usage
) {
    auto& context = graphics::internal::context;

    const VkBufferCreateInfo buffer_info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };

    const VmaAllocationCreateInfo allocation_info{
        .flags =
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO,
    };

    if (vmaCreateBuffer(
            context.allocator,
            &buffer_info,
            &allocation_info,
            &buffer.handle,
            &buffer.allocation,
            nullptr
        ) != VK_SUCCESS) {
        return false;
    }

    if (vmaMapMemory(
            context.allocator,
            buffer.allocation,
            &buffer.memory
        ) != VK_SUCCESS) {
        return false;
    }

    return true;
}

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

    const VkDeviceSize byte_size = pixels.size();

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


bool createShadowResources() { // ЛР4: создаём depth image, его view, сравнивающий sampler и UBO матрицы света для построения карты теней.
    auto& context = graphics::internal::context; // ЛР4: используем устройство, физический GPU и VMA-аллокатор из существующего графического контекста.
    const VkFormat candidates[] = { // ЛР4: задаём приоритетный список форматов глубины с резервными depth/stencil вариантами.
        VK_FORMAT_D32_SFLOAT, // ЛР4: первым проверяем D32_SFLOAT, содержащий 32-битную вещественную глубину без stencil.
        VK_FORMAT_D32_SFLOAT_S8_UINT, // ЛР4: резервный формат сочетает ту же глубину с 8-битным stencil, который алгоритм теней не читает.
        VK_FORMAT_D24_UNORM_S8_UINT, // ЛР4: последний кандидат содержит 24-битную нормализованную глубину и 8-битный stencil.
    }; // ЛР4: завершаем список форматов, один из которых должен поддерживать и depth attachment, и выборку изображения.
    for (VkFormat format : candidates) { // ЛР4: проверяем кандидатов по очереди, останавливаясь на первом подходящем формате.
        VkFormatProperties properties{}; // ЛР4: готовим структуру свойств формата, которую заполнит выбранное физическое устройство.
        vkGetPhysicalDeviceFormatProperties(context.physical_device, format, &properties); // ЛР4: запрашиваем аппаратную поддержку операций с текущим форматом изображения.
        const VkFormatFeatureFlags required = // ЛР4: формируем набор обязательных возможностей для двух способов использования карты теней.
            VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT; // ЛР4: нужны запись глубины в attachment и чтение изображения sampler-ом при оптимальном tiling.
        if ((properties.optimalTilingFeatures & required) == required) { // ЛР4: проверяем наличие обоих обязательных флагов, а не только одного из них.
            shadow.format = format; // ЛР4: сохраняем первый поддерживаемый формат для создания изображения, view и depth-only pipeline.
            break; // ЛР4: завершаем поиск после успешного выбора формата глубины.
        } // ЛР4: заканчиваем обработку подходящего кандидата; иначе цикл проверит следующий формат.
    } // ЛР4: завершаем обход списка допустимых depth-форматов.
    if (shadow.format == VK_FORMAT_UNDEFINED) { // ЛР4: UNDEFINED после поиска означает, что ни один кандидат не удовлетворил требованиям.
        std::cerr << "No sampled depth attachment format available\n"; // ЛР4: выводим диагностику отсутствия формата, пригодного одновременно для карты глубины и чтения шейдером.
        return false; // ЛР4: прекращаем создание ресурсов, поскольку без поддерживаемого depth image тени построить нельзя.
    } // ЛР4: завершаем проверку выбранного формата перед описанием изображения.
    const VkImageCreateInfo image_info{ // ЛР4: описываем отдельное offscreen-изображение, которое каждый кадр хранит карту глубины света.
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, // ЛР4: указываем обязательный тип структуры VkImageCreateInfo для создания изображения Vulkan.
        .imageType = VK_IMAGE_TYPE_2D, // ЛР4: карта направленного света является двумерным изображением, а не кубической картой точечного источника.
        .format = shadow.format, // ЛР4: используем формат глубины, предварительно проверенный на физическом устройстве.
        .extent = {shadow_map_size, shadow_map_size, 1}, // ЛР4: задаём ширину и высоту 4096, глубину 1; это разрешение карты, а не размеры области в мировых единицах.
        .mipLevels = 1, // ЛР4: карта имеет один mip-уровень, поскольку уменьшенные копии глубины не строятся.
        .arrayLayers = 1, // ЛР4: одного слоя достаточно для единственной карты направленного источника света.
        .samples = VK_SAMPLE_COUNT_1_BIT, // ЛР4: используем один sample на тексель без multisampling карты глубины.
        .tiling = VK_IMAGE_TILING_OPTIMAL, // ЛР4: OPTIMAL позволяет драйверу выбрать размещение изображения для работы GPU.
        .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, // ЛР4: разрешаем и запись в depth attachment первого прохода, и выборку карты вторым проходом.
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, // ЛР4: карта используется графическим семейством очередей без совместного владения между семействами.
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, // ЛР4: начальное содержимое не определено; первый теневой проход переведёт layout и очистит глубину.
    }; // ЛР4: завершаем описание изображения глубины с двумя назначениями: attachment и sampled image.
    const VmaAllocationCreateInfo memory_info{ // ЛР4: отдельно задаём требования VMA к памяти offscreen-изображения.
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE, // ЛР4: предпочитаем память устройства, поскольку CPU не читает и не заполняет карту напрямую.
        .requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, // ЛР4: требуем DEVICE_LOCAL для хранения карты, создаваемой и используемой на GPU.
    }; // ЛР4: завершаем описание выделения памяти карты глубины.
    if (vmaCreateImage(context.allocator, &image_info, &memory_info, // ЛР4: создаём VkImage и выделяем память через VMA с подготовленными параметрами изображения и аллокации.
                       &shadow.image, &shadow.allocation, nullptr) != VK_SUCCESS) return false; // ЛР4: сохраняем image и allocation в shadow; при ошибке возвращаем false для общей очистки в initialize().
    const VkImageViewCreateInfo view_info{ // ЛР4: описываем view, через который карту будут записывать как attachment и читать как глубину.
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, // ЛР4: указываем тип VkImageViewCreateInfo, обязательный для создания представления.
        .image = shadow.image, // ЛР4: view относится к только что созданному изображению shadow.image.
        .viewType = VK_IMAGE_VIEW_TYPE_2D, // ЛР4: двумерный view соответствует sampler2DShadow и типу карты направленного света.
        .format = shadow.format, // ЛР4: формат view совпадает с выбранным форматом самого изображения.
        .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}, // ЛР4: представление открывает только depth-аспект, mip 0 и слой 0; stencil из резервных форматов шейдер не читает.
    }; // ЛР4: завершаем параметры единственного представления карты глубины.
    if (vkCreateImageView(context.device, &view_info, nullptr, &shadow.view) != VK_SUCCESS) return false; // ЛР4: создаём view на устройстве; неуспех прерывает инициализацию и передаёт очистку вызывающему коду.
    const VkSamplerCreateInfo sampler_info{ // ЛР4: описываем sampler с аппаратным сравнением глубины вместо обычного чтения RGB-текстуры.
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, // ЛР4: задаём обязательный тип структуры параметров sampler.
        .magFilter = VK_FILTER_LINEAR, // ЛР4: линейная фильтрация объединяет результаты сравнений соседних текселей при увеличении выборки.
        .minFilter = VK_FILTER_LINEAR, // ЛР4: при уменьшении также используется линейная фильтрация результатов depth comparison.
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST, // ЛР4: выбираем ближайший mip; фактически карта содержит только нулевой уровень.
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, // ЛР4: вне диапазона U используем заданный border color вместо повторения карты теней.
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, // ЛР4: то же ограничение по границе задаём для координаты V.
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, // ЛР4: задаём CLAMP_TO_EDGE для W; выборка sampler2DShadow использует XY как UV, а третий аргумент — как глубину сравнения.
        .compareEnable = VK_TRUE, // ЛР4: включаем сравнение, чтобы texture(sampler2DShadow, ...) возвращал видимость, а не сохранённое значение глубины.
        .compareOp = VK_COMPARE_OP_LESS, // ЛР4: LESS считает фрагмент освещённым, если его reference depth меньше глубины, записанной со стороны света.
        .minLod = 0.0f, // ЛР4: минимальный доступный LOD равен нулю — единственному уровню карты.
        .maxLod = 0.0f, // ЛР4: максимальный LOD тоже нулевой, дополнительные mip-уровни не используются.
        .borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE, // ЛР4: белая граница задаёт глубину 1, поэтому точки с reference depth < 1 на границе обычно считаются освещёнными.
    }; // ЛР4: завершаем параметры сравнивающего sampler для солнечной карты теней.
    if (vkCreateSampler(context.device, &sampler_info, nullptr, &shadow.sampler) != VK_SUCCESS) return false; // ЛР4: создаём sampler и сохраняем его в shadow; при ошибке дальнейшее создание ресурсов прекращается.
    return createBuffer(shadow.uniforms, sizeof(math::Matrix4), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT); // ЛР4: создаём CPU-доступный UBO размером в одну Matrix4 для матрицы света, читаемой shadow.vert.
} // ЛР4: завершаем создание ресурсов карты; изображение будет впервые заполнено во время recordShadowPass().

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

bool uploadPointLights() {
    auto& context = graphics::internal::context;

    if (point_lights.empty()) {
        return true;
    }

    const VkDeviceSize bytes =
        VkDeviceSize(point_lights.size()) * sizeof(PointLight);

    if (point_lights.size() > point_lights_capacity) {
        Buffer new_buffer{};

        if (!createBuffer(
                new_buffer,
                bytes,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
            )) {
            destroyBuffer(new_buffer);
            std::cerr << "Failed to grow point light buffer\n";
            return false;
        }

        destroyBuffer(point_lights_buffer);

        point_lights_buffer = new_buffer;
        point_lights_capacity = point_lights.size();

        const VkDescriptorBufferInfo buffer_info{
            .buffer = point_lights_buffer.handle,
            .offset = 0,
            .range = bytes,
        };

        const VkWriteDescriptorSet write{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = scene_descriptor_set,
            .dstBinding = 1,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .pBufferInfo = &buffer_info,
        };

        vkUpdateDescriptorSets(
            context.device,
            1,
            &write,
            0,
            nullptr
        );
    }

    std::memcpy(
        point_lights_buffer.memory,
        point_lights.data(),
        static_cast<size_t>(bytes)
    );

    vmaFlushAllocation(
        context.allocator,
        point_lights_buffer.allocation,
        0,
        bytes
    );

    return true;
}

bool uploadSpotLights() {
    auto& context = graphics::internal::context;

    if (spot_lights.empty()) {
        return true;
    }

    const VkDeviceSize bytes =
        VkDeviceSize(spot_lights.size()) * sizeof(SpotLight);

    if (spot_lights.size() > spot_lights_capacity) {
        Buffer new_buffer{};

        if (!createBuffer(
                new_buffer,
                bytes,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
            )) {
            destroyBuffer(new_buffer);
            std::cerr << "Failed to grow spot light buffer\n";
            return false;
        }

        destroyBuffer(spot_lights_buffer);
        spot_lights_buffer = new_buffer;
        spot_lights_capacity = spot_lights.size();

        const VkDescriptorBufferInfo buffer_info{
            .buffer = spot_lights_buffer.handle,
            .offset = 0,
            .range = bytes,
        };

        const VkWriteDescriptorSet write{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = scene_descriptor_set,
            .dstBinding = 2,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .pBufferInfo = &buffer_info,
        };

        vkUpdateDescriptorSets(context.device, 1, &write, 0, nullptr);
    }

    std::memcpy(spot_lights_buffer.memory, spot_lights.data(),
                static_cast<size_t>(bytes));
    vmaFlushAllocation(context.allocator, spot_lights_buffer.allocation,
                       0, bytes);
    return true;
}

math::Matrix4 shadowProjectionMatrix() { // ЛР4: вычисляем матрицу перехода из мировых координат в clip-пространство направленного света.
    math::Vec3 direction{light_direction[0], light_direction[1], light_direction[2]}; // ЛР4: берём направление солнца из того же параметра, который использует расчёт направленного освещения.
    if (math::dot(direction, direction) < 0.000001f) direction = {-1,-1,-1}; // ЛР4: заменяем почти нулевой вектор безопасным направлением, чтобы normalize и lookAt не выродились.
    direction = math::normalize(direction); // ЛР4: нормализуем направление: его длина не должна менять положение и охват камеры света.
    const math::Vec3 center{0, 0, 0}; // ЛР4: центр области теней фиксирован в начале мировых координат, а не следует за камерой пользователя.
    const math::Vec3 eye = center - math::Vec3{ // ЛР4: ставим виртуальную камеру света против направления распространения лучей относительно центра сцены.
        direction.x * 20.0f, direction.y * 20.0f, direction.z * 20.0f}; // ЛР4: удаляем камеру на 20 мировых единиц; это положение для построения view, а не конечная позиция солнца.
    const math::Vec3 up = std::abs(direction.y) > 0.99f // ЛР4: проверяем почти вертикальный свет, при котором обычный up по Y оказался бы почти параллелен направлению.
        ? math::Vec3{0,0,1} : math::Vec3{0,1,0}; // ЛР4: выбираем up по Z для вертикального света, иначе используем Y, предотвращая вырождение базиса lookAt.
    const auto view = math::Matrix4::lookAt(eye, center, up); // ЛР4: строим view-матрицу камеры света, направленной из eye в центр сцены.
    const auto projection = math::Matrix4::orthographic(shadow_area_size * 0.5f, 1.0f, 0.1f, 50.0f); // ЛР4: ортографическая проекция охватывает квадрат со стороной shadow_area_size и глубины 0.1–50; функция принимает половину высоты.
    return projection * view; // ЛР4: для принятого умножения матрицы на столбец сначала применяется view, затем projection.
} // ЛР4: завершаем матрицу света, одну и ту же для записи карты и последующего сравнения глубин.

void drawGeometry(VkCommandBuffer command, int object_index) { // ЛР4: выбираем диапазон общей геометрии по объекту; функция переиспользуется в теневом и основном проходах.
    MeshRange mesh{0,24}; // ЛР4: по умолчанию рисуем октаэдр — первые 24 индекса, то есть восемь треугольников.
    if (object_index == floor_index) mesh = {24,6}; // ЛР4: пол занимает следующие шесть индексов с позиции 24 и состоит из двух треугольников.
    if (object_index == tree_index) mesh = tree_mesh; // ЛР4: для кроны выбираем диапазон процедурно добавленных пирамид, записанный при initialize().
    if (object_index == trunk_index) mesh = trunk_mesh; // ЛР4: ствол использует собственный диапазон индексов граней прямоугольной призмы.
    vkCmdDrawIndexed(command, mesh.index_count, 1, mesh.first_index, 0, 0); // ЛР4: рисуем один экземпляр выбранного диапазона; first_index измеряется в индексах, vertexOffset и firstInstance равны 0.
} // ЛР4: завершаем общий выбор геометрии, исключая прежнее рисование всего буфера для каждого объекта.

void recordShadowPass(VkCommandBuffer command) { // ЛР4: записываем первый проход кадра — глубину всей сцены со стороны солнца в отдельную карту.
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; // ЛР4: готовим image barrier для перехода карты из состояния чтения или UNDEFINED в depth attachment.
    barrier.srcAccessMask = shadow.initialized ? VK_ACCESS_SHADER_READ_BIT : 0; // ЛР4: после первого кадра учитываем предыдущее чтение карты фрагментным шейдером; у нового изображения прежнего доступа нет.
    barrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | // ЛР4: назначением зависимости становится доступ depth/stencil attachment, включая чтение при проверке глубины.
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT; // ЛР4: также разрешаем запись новых глубин и очистку карты в текущем теневом проходе.
    barrier.oldLayout = shadow.initialized // ЛР4: выбираем исходный layout в зависимости от того, записывался ли теневой проход ранее.
        ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED; // ЛР4: готовая карта приходит из SHADER_READ_ONLY_OPTIMAL, а первый проход начинает с UNDEFINED.
    barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL; // ЛР4: переводим изображение в layout, допускающий depth/stencil attachment операции.
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // ЛР4: исходное семейство очереди игнорируется, поскольку владение изображением не передаётся.
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // ЛР4: семейство назначения также игнорируется; оба прохода выполняются графической очередью.
    barrier.image = shadow.image; // ЛР4: барьер относится к offscreen-карте глубины, а не к depth-буферу основного framebuffer.
    barrier.subresourceRange = {shadowAspect(), 0, 1, 0, 1}; // ЛР4: охватываем единственный mip и слой; shadowAspect() добавляет stencil для соответствующих резервных форматов.
    vkCmdPipelineBarrier(command, // ЛР4: записываем переход карты перед началом dynamic rendering.
        shadow.initialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, // ЛР4: ждём предыдущее fragment-чтение; для первого использования достаточно исходной стадии TOP_OF_PIPE.
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, // ЛР4: синхронизируемся с обеими возможными стадиями depth test — EARLY и LATE_FRAGMENT_TESTS.
        0, 0, nullptr, 0, nullptr, 1, &barrier); // ЛР4: передаём один image barrier без глобальных и буферных барьеров.

    const VkRenderingAttachmentInfo depth_attachment{ // ЛР4: описываем depth attachment напрямую, без создания отдельного VkRenderPass или VkFramebuffer.
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, // ЛР4: задаём обязательный тип структуры VkRenderingAttachmentInfo.
        .imageView = shadow.view, // ЛР4: attachment использует depth-view изображения карты теней.
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, // ЛР4: layout attachment должен совпадать с результатом только что записанного image barrier.
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, // ЛР4: очищаем карту перед каждым проходом, чтобы глубины предыдущего кадра не оставались в тенях.
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE, // ЛР4: сохраняем полученные глубины после прохода, поскольку основной шейдер будет их читать.
        .clearValue = {.depthStencil = {1.0f, 0}}, // ЛР4: очищаем глубину значением 1 — дальней границей диапазона; stencil в этом attachment не используется.
    }; // ЛР4: завершаем описание очистки и хранения единственного depth attachment.
    const VkRenderingInfo rendering_info{ // ЛР4: задаём область и attachments текущего dynamic rendering прохода.
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, // ЛР4: указываем тип VkRenderingInfo для vkCmdBeginRendering.
        .renderArea = {{0,0}, {shadow_map_size,shadow_map_size}}, // ЛР4: проход заполняет всю карту от (0, 0) до её разрешения 4096×4096.
        .layerCount = 1, // ЛР4: используем один слой, поскольку карта не является массивом или cubemap.
        .pDepthAttachment = &depth_attachment, // ЛР4: подключаем только depth attachment; цветовых attachments и отдельного stencil attachment нет.
    }; // ЛР4: завершаем параметры dynamic rendering для depth-only прохода.
    vkCmdBeginRendering(command, &rendering_info); // ЛР4: начинаем offscreen-отрисовку глубины через Vulkan 1.3 Dynamic Rendering.
    const VkViewport viewport{ // ЛР4: задаём viewport для преобразования clip-координат света в тексели карты.
        .x = 0, .y = 0, // ЛР4: верхний левый угол viewport соответствует началу изображения карты.
        .width = float(shadow_map_size), .height = float(shadow_map_size), // ЛР4: viewport охватывает все 4096×4096 текселей, независимо от размеров окна пользователя.
        .minDepth = 0, .maxDepth = 1, // ЛР4: используем диапазон глубины Vulkan от 0 до 1, совпадающий с проверкой в sunVisibility().
    }; // ЛР4: завершаем параметры viewport теневого прохода.
    const VkRect2D scissor{{0,0}, {shadow_map_size,shadow_map_size}}; // ЛР4: scissor разрешает запись во всю карту и не обрезает её область дополнительным прямоугольником.
    vkCmdSetViewport(command, 0, 1, &viewport); // ЛР4: записываем динамический viewport; соответствующее состояние включено в shadow pipeline.
    vkCmdSetScissor(command, 0, 1, &scissor); // ЛР4: записываем динамический scissor для полного разрешения карты.
    vkCmdSetDepthBias(command, shadow_depth_bias, 0.0f, shadow_slope_bias); // ЛР4: применяем constant и slope bias из UI; clamp равен 0, поправка уменьшает ложное самозатенение.
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow.pipeline); // ЛР4: выбираем отдельный pipeline с одним вершинным шейдером и записью только глубины.
    const VkDeviceSize offset = 0; // ЛР4: геометрия начинается с нулевого байтового смещения общего vertex buffer.
    vkCmdBindVertexBuffers(command, 0, 1, &vertex_buffer.handle, &offset); // ЛР4: привязываем те же вершины, что рисуются в основном проходе; shadow pipeline читает только position.
    vkCmdBindIndexBuffer(command, index_buffer.handle, 0, VK_INDEX_TYPE_UINT32); // ЛР4: привязываем общий индексный буфер октаэдров, пола, кроны и ствола как UINT32.
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, // ЛР4: готовим привязку отдельного набора сцены теневого прохода.
                            vk_pipeline_layout, 0, 1, &shadow.descriptor_set, 0, nullptr); // ЛР4: в set 0 привязываем shadow.descriptor_set с UBO матрицы света, без динамических смещений.
    for (int i = 0; i < object_count; ++i) { // ЛР4: все пять моделей участвуют в построении карты и могут закрывать свет другим поверхностям.
        const uint32_t dynamic_offset = static_cast<uint32_t>(model_stride * i); // ЛР4: выбираем запись ModelUniforms текущего объекта в общем выровненном UBO моделей.
        const auto descriptor_set = textures[objects[i].texture_index].descriptor_set; // ЛР4: берём существующий набор материала; shadow.vert использует из него только матрицу модели на binding 0.
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, // ЛР4: записываем привязку набора модели перед рисованием очередного объекта в карте.
                                vk_pipeline_layout, 1, 1, &descriptor_set, 1, &dynamic_offset); // ЛР4: set 1 и одно dynamic offset выбирают матрицу нужного объекта; текстура в этом проходе не читается.
        drawGeometry(command, i); // ЛР4: рисуем только диапазон геометрии данного объекта с точки зрения света.
    } // ЛР4: завершаем запись всех моделей в карту глубины.
    vkCmdEndRendering(command); // ЛР4: заканчиваем dynamic rendering; storeOp STORE сохраняет глубины для второго прохода.

    barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT; // ЛР4: источником следующей зависимости являются записи depth attachment после построения карты.
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT; // ЛР4: результат должен стать доступным для чтения sampler2DShadow фрагментным шейдером.
    barrier.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL; // ЛР4: исходный layout соответствует только что использованному depth/stencil attachment.
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; // ЛР4: переводим готовую карту в состояние чтения, совпадающее с layout её дескриптора.
    vkCmdPipelineBarrier(command, // ЛР4: записываем барьер между теневым и основным проходами в тот же командный буфер кадра.
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, // ЛР4: учитываем записи глубины как на ранней, так и на поздней стадии fragment tests.
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, // ЛР4: назначением зависимости является fragment shader основного прохода, выполняющий сравнение глубины.
        0, 0, nullptr, 0, nullptr, 1, &barrier); // ЛР4: используем один image barrier, сохраняя ранее заданные image, аспекты, mip и слой.
    shadow.initialized = true; // ЛР4: помечаем карту использованной, чтобы следующий проход выбрал исходное состояние SHADER_READ_ONLY_OPTIMAL.
} // ЛР4: завершаем построение карты; ниже основной проход рисует сцену со стороны камеры с учётом видимости солнца.

math::Matrix4 cameraViewMatrix() {
    const float rx = math::radians(camera_rotation[0]);
    const float ry = math::radians(camera_rotation[1]);
    const float rz = math::radians(camera_rotation[2]);

    return
        math::Matrix4::rotationX(-rx) *
        math::Matrix4::rotationY(-ry) *
        math::Matrix4::rotationZ(-rz) *
        math::Matrix4::translation(
            -camera_position[0],
            -camera_position[1],
            -camera_position[2]
        );
}

}

bool initialize() {
    auto& context = graphics::internal::context;
    resetObjects();
    std::vector<Vertex> vertices(10); // ЛР4: используем расширяемый массив: первые шесть вершин принадлежат октаэдру, ещё четыре зарезервированы под пол.
    std::vector<uint32_t> geometry_indices(std::begin(indices), std::end(indices)); // ЛР4: копируем начальные индексы октаэдра и пола в vector, чтобы затем дописать процедурные треугольники ёлки.

    for (int i = 0; i < 6; ++i) {
        const math::Vec3 position{
            positions[i][0],
            positions[i][1],
            positions[i][2]
        };

        const math::Vec3 normal = math::normalize(position); //

        for (int component = 0; component < 3; ++component) {
            vertices[i].position[component] =
                positions[i][component];
        }

        vertices[i].normal[0] = normal.x;
        vertices[i].normal[1] = normal.y;
        vertices[i].normal[2] = normal.z;

        vertices[i].uv[0] = (positions[i][0] + 1.0f) * 0.5f;
        vertices[i].uv[1] = (positions[i][2] + 1.0f) * 0.5f;
    }

    const Vertex floor_vertices[] = { // ЛР4: задаём четыре вершины локального квадрата пола на плоскости XZ с нормалью вверх и UV всей картинки.
        {{-1,0,-1}, {0,1,0}, {0,0}}, // ЛР4: первый угол пола имеет X = −1, Z = −1 и UV (0, 0); мировой размер задаётся масштабом модели.
        {{-1,0, 1}, {0,1,0}, {0,1}}, // ЛР4: второй угол находится при X = −1, Z = 1 и соответствует UV (0, 1).
        {{ 1,0, 1}, {0,1,0}, {1,1}}, // ЛР4: третий угол находится при X = 1, Z = 1 и соответствует UV (1, 1).
        {{ 1,0,-1}, {0,1,0}, {1,0}}, // ЛР4: четвёртый угол замыкает квадрат при X = 1, Z = −1 с UV (1, 0).
    }; // ЛР4: завершаем массив пола; общая нормаль (0, 1, 0) обеспечивает освещение верхней поверхности.
    std::memcpy(vertices.data() + 6, floor_vertices, sizeof(floor_vertices)); // ЛР4: копируем пол в позиции 6–9 общего массива вершин, совпадающие с новыми индексами в indices[].

    // Flat-shaded triangles; reverse winding to match the existing CLOCKWISE pipeline. // ЛР4: используем отдельные вершины на грань для плоских нормалей; обход индексов согласуем с CLOCKWISE основного pipeline.
    auto triangle = [&](math::Vec3 a, math::Vec3 b, math::Vec3 c) { // ЛР4: лямбда добавляет один треугольник ёлки в общие массивы и захватывает их по ссылке.
        const auto n = math::normalize(math::cross(b-a, c-a)); // ЛР4: нормаль грани вычисляется нормализованным векторным произведением рёбер и одинакова у её трёх вершин.
        const uint32_t first = static_cast<uint32_t>(vertices.size()); // ЛР4: запоминаем индекс первой добавляемой вершины, чтобы сформировать глобальные индексы треугольника.
        for (const auto p : {a,b,c}) { // ЛР4: добавляем все три позиции отдельно, не объединяя вершины соседних граней с разными нормалями.
            vertices.push_back({{p.x,p.y,p.z}, {n.x,n.y,n.z}, {0,0}}); // ЛР4: сохраняем позицию, нормаль грани и UV (0, 0); для сплошного материала ёлки выборка PNG не используется.
        } // ЛР4: завершаем добавление трёх вершин одной плоско затенённой грани.
        geometry_indices.insert(geometry_indices.end(), {first,first+2,first+1}); // ЛР4: меняем порядок второй и третьей вершин в индексах, чтобы треугольник не отсекался существующим CLOCKWISE pipeline.
    }; // ЛР4: завершаем построитель треугольника, общий для пирамид кроны и граней ствола.
    auto pyramid = [&](float base_radius, float bottom, float height) { // ЛР4: лямбда строит квадратную пирамиду; base_radius здесь задаёт половину стороны основания.
        const math::Vec3 corners[] = { // ЛР4: определяем четыре угла квадратного основания на высоте bottom.
            {-base_radius,bottom,-base_radius}, {base_radius,bottom,-base_radius}, // ЛР4: первые два угла образуют сторону основания при Z = −base_radius.
            {base_radius,bottom,base_radius}, {-base_radius,bottom,base_radius} // ЛР4: следующие два угла замыкают основание на стороне Z = +base_radius.
        }; // ЛР4: завершаем массив углов основания, общий для боковых граней и нижней крышки.
        const math::Vec3 tip{0,bottom+height,0}; // ЛР4: вершина пирамиды находится над центром основания на высоте bottom + height.
        for (int i=0;i<4;++i) triangle(corners[i],tip,corners[(i+1)%4]); // ЛР4: создаём четыре боковых треугольника; modulo 4 соединяет последний угол основания с первым.
        triangle(corners[0],corners[1],corners[2]); // ЛР4: первый треугольник закрывает половину квадратного дна пирамиды.
        triangle(corners[0],corners[2],corners[3]); // ЛР4: второй треугольник завершает дно; замкнутая геометрия также участвует в depth-проходе.
    }; // ЛР4: завершаем построение одной пирамиды из четырёх боковых граней и двух треугольников основания.
    tree_mesh.first_index = static_cast<uint32_t>(geometry_indices.size()); // ЛР4: отмечаем начало индексов кроны после уже записанных октаэдра и пола.
    pyramid(0.6f,0.25f,0.75f); // ЛР4: добавляем нижний широкий ярус кроны с полуразмером основания 0.6 и высотой 0.75.
    pyramid(0.46f,0.65f,0.65f); // ЛР4: второй ярус уже и расположен выше, частично перекрывая нижнюю пирамиду.
    pyramid(0.3f,1.0f,0.6f); // ЛР4: верхняя узкая пирамида завершает силуэт ёлки и её тень.
    tree_mesh.index_count = static_cast<uint32_t>(geometry_indices.size()) - tree_mesh.first_index; // ЛР4: число индексов кроны равно приросту общего массива после добавления трёх пирамид.
    auto quad = [&](math::Vec3 a, math::Vec3 b, math::Vec3 c, math::Vec3 d) { // ЛР4: вспомогательная лямбда строит четырёхугольную грань ствола из двух треугольников.
        triangle(a,b,c); triangle(a,c,d); // ЛР4: разбиваем четырёхугольник по диагонали a–c; triangle() добавляет нормали и согласованный обход индексов.
    }; // ЛР4: завершаем построитель грани прямоугольной призмы ствола.
    trunk_mesh.first_index = static_cast<uint32_t>(geometry_indices.size()); // ЛР4: запоминаем начало геометрии ствола непосредственно после индексов кроны.
    constexpr float r=0.10f, h=0.5f; // ЛР4: ствол имеет квадратное сечение шириной 0.2 и локальную высоту 0.5.
    quad({-r,0,-r},{-r,h,-r},{r,h,-r},{r,0,-r}); // ЛР4: добавляем боковую грань ствола при Z = −r, от пола до высоты h.
    quad({r,0,r},{r,h,r},{-r,h,r},{-r,0,r}); // ЛР4: добавляем противоположную боковую грань при Z = +r.
    quad({-r,0,r},{-r,h,r},{-r,h,-r},{-r,0,-r}); // ЛР4: строим боковую грань при X = −r.
    quad({r,0,-r},{r,h,-r},{r,h,r},{r,0,r}); // ЛР4: строим противоположную боковую грань при X = +r.
    quad({-r,h,-r},{-r,h,r},{r,h,r},{r,h,-r}); // ЛР4: закрываем верхний торец ствола на высоте h.
    quad({-r,0,r},{-r,0,-r},{r,0,-r},{r,0,r}); // ЛР4: закрываем нижний торец на Y = 0, получая замкнутую призму для обоих проходов.
    trunk_mesh.index_count = static_cast<uint32_t>(geometry_indices.size()) - trunk_mesh.first_index; // ЛР4: сохраняем число индексов ствола как разность текущего размера массива и его начального индекса.

    if (!createGpuBuffer(
            vertex_buffer,
            vertices.data(), // ЛР4: передаём указатель на непрерывную память vector<Vertex> вместо прежнего фиксированного массива.
            vertices.size() * sizeof(Vertex), // ЛР4: размер загрузки теперь включает все вершины октаэдра, пола, кроны и ствола, а не sizeof самого vector.
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT
        ) ||
        !createGpuBuffer(
            index_buffer,
            geometry_indices.data(), // ЛР4: загружаем расширенный динамический массив индексов всей сцены.
            geometry_indices.size() * sizeof(uint32_t), // ЛР4: вычисляем фактический размер индексных данных в байтах по числу uint32_t в vector.
            VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
            VK_ACCESS_INDEX_READ_BIT
        )) {
        std::cerr << "Failed to upload geometry\n";
        shutdown();
        return false;
    }

    if (!createBuffer(
            scene_buffer,
            sizeof(SceneUniforms),
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
        )) {
        std::cerr << "Failed to create scene buffer\n";
        shutdown();
        return false;
    }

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
            model_stride * object_count, // ЛР4: расширяем общий UBO до пяти выровненных записей моделей вместо прежних двух.
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
        )) {
        std::cerr << "Failed to create dynamic model buffer\n";
        shutdown();
        return false;
    }

    if (!createBuffer(
            point_lights_buffer,
            sizeof(PointLight),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
        ) ||
        !createBuffer(
            spot_lights_buffer,
            sizeof(SpotLight),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
        )) {
        std::cerr << "Failed to create light buffers\n";
        shutdown();
        return false;
    }

    std::memset(
        point_lights_buffer.memory,
        0,
        sizeof(PointLight)
    );

    std::memset(
        spot_lights_buffer.memory,
        0,
        sizeof(SpotLight)
    );

    vmaFlushAllocation(
        context.allocator,
        point_lights_buffer.allocation,
        0,
        sizeof(PointLight)
    );

    vmaFlushAllocation(
        context.allocator,
        spot_lights_buffer.allocation,
        0,
        sizeof(SpotLight)
    );

    if (!createShadowResources()) { // ЛР4: создаём ресурсы карты до описания её дескрипторов и графического pipeline.
        std::cerr << "Failed to create shadow map\n"; // ЛР4: сообщаем, что не удалось подготовить изображение, view, sampler или UBO теневого прохода.
        shutdown(); // ЛР4: общая очистка освобождает также частично созданные ресурсы shadow.
        return false; // ЛР4: прерываем initialize(), чтобы кадр не использовал отсутствующую карту глубины.
    } // ЛР4: завершаем проверку создания ресурсов теней; далее сохраняется прежняя загрузка PNG.

    if (!loadTextures()) {
        std::cerr << "Failed to load textures\n";
        shutdown();
        return false;
    } // ЛР4: завершаем проверку loadTextures(); выбирать снежный материал можно только после успешной загрузки списка PNG.
    for (size_t i = 0; i < textures.size(); ++i) { // ЛР4: ищем снежную картинку в отсортированном списке уже загруженных текстур.
        if (textures[i].name == "winter-snow-texture-photo.png") { // ЛР4: сравниваем имя с добавленным PNG снега; если его нет, у пола остаётся начальный texture_index = 0.
            objects[floor_index].texture_index = static_cast<int>(i); // ЛР4: назначаем снежный материал только полу, не меняя выбор текстуры двух октаэдров.
        } // ЛР4: завершаем обработку совпавшего имени файла; внешний цикл продолжает просмотр списка.
    }

    const VkDescriptorSetLayoutBinding scene_bindings[] = {
        {
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .descriptorCount = 1,
            .stageFlags =
                VK_SHADER_STAGE_VERTEX_BIT |
                VK_SHADER_STAGE_FRAGMENT_BIT,
        },
        {
            .binding = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        },
        {
            .binding = 2,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        },
        { // ЛР4: добавляем четвёртую привязку в layout набора сцены для карты направленного света.
            .binding = 3, // ЛР4: binding 3 совпадает с sampler2DShadow shadow_texture в set 0 основного fragment shader.
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, // ЛР4: дескриптор объединяет depth image view и sampler с включённым сравнением LESS.
            .descriptorCount = 1, // ЛР4: на binding 3 находится одна карта, поскольку реализованы тени одного направленного источника.
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT, // ЛР4: карту читает фрагментный шейдер основного прохода; вершинной стадии сам sampler не нужен.
        }, // ЛР4: завершаем описание новой привязки карты теней в наборе сцены.
    };

    const VkDescriptorSetLayoutCreateInfo scene_layout_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 4, // ЛР4: layout сцены теперь включает UBO, два SSBO локальных источников и sampler карты — всего четыре binding.
        .pBindings = scene_bindings,
    };

    if (vkCreateDescriptorSetLayout(
            context.device,
            &scene_layout_info,
            nullptr,
            &scene_descriptor_layout
        ) != VK_SUCCESS) {
        std::cerr << "Failed to create scene descriptor layout\n";
        shutdown();
        return false;
    }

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

    if (vkCreateDescriptorSetLayout(
            context.device,
            &model_layout_info,
            nullptr,
            &model_descriptor_layout
        ) != VK_SUCCESS) {
        std::cerr << "Failed to create model descriptor layout\n";
        shutdown();
        return false;
    }

    const uint32_t texture_count = static_cast<uint32_t>(textures.size());
    const VkDescriptorPoolSize pool_sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2}, // ЛР4: резервируем два обычных UBO-дескриптора: SceneUniforms основного прохода и матрицу света теневого.
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4}, // ЛР4: два набора с scene layout резервируют по два SSBO-дескриптора, хотя shadow.vert их не читает.
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, texture_count},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, texture_count + 2}, // ЛР4: помимо sampler каждой PNG учитываем binding карты в обоих наборах с scene layout.
    };

    const VkDescriptorPoolCreateInfo pool_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = texture_count + 2, // ЛР4: пул должен вместить все наборы текстур, основной набор сцены и дополнительный теневой набор.
        .poolSizeCount = 4,
        .pPoolSizes = pool_sizes,
    };

    if (vkCreateDescriptorPool(
            context.device,
            &pool_info,
            nullptr,
            &vk_descriptor_pool
        ) != VK_SUCCESS) {
        std::cerr << "Failed to create descriptor pool\n";
        shutdown();
        return false;
    }
    std::vector<VkDescriptorSetLayout> allocation_layouts(
        texture_count + 2, model_descriptor_layout); // ЛР4: увеличиваем список выделяемых layout на дополнительный набор теневого прохода.
    allocation_layouts[0] = scene_descriptor_layout;
    allocation_layouts[texture_count + 1] = scene_descriptor_layout; // ЛР4: последний набор использует существующий scene layout; shadow.vert обращается в нём только к binding 0.
    std::vector<VkDescriptorSet> allocated_sets(texture_count + 2); // ЛР4: готовим N + 2 выходных descriptor set: N материалов и два набора сцены.

    const VkDescriptorSetAllocateInfo allocation_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = vk_descriptor_pool,
        .descriptorSetCount = texture_count + 2, // ЛР4: запрашиваем все N + 2 наборов одним выделением из расширенного пула.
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
    shadow.descriptor_set = allocated_sets[texture_count + 1]; // ЛР4: сохраняем последний набор отдельно для UBO матрицы света; первый остаётся основным scene_descriptor_set.

    for (size_t i = 0; i < textures.size(); ++i) {
        textures[i].descriptor_set = allocated_sets[i + 1];
    }

    const VkDescriptorBufferInfo scene_buffer_infos[] = {
        {
            .buffer = scene_buffer.handle,
            .offset = 0,
            .range = sizeof(SceneUniforms),
        },
        {
            .buffer = point_lights_buffer.handle,
            .offset = 0,
            .range = sizeof(PointLight),
        },
        {
            .buffer = spot_lights_buffer.handle,
            .offset = 0,
            .range = sizeof(SpotLight),
        },
    };

    const VkDescriptorType scene_descriptor_types[] = {
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
    };

    VkWriteDescriptorSet scene_writes[3]{};

    for (uint32_t binding = 0; binding < 3; ++binding) {
        scene_writes[binding] = VkWriteDescriptorSet{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = scene_descriptor_set,
            .dstBinding = binding,
            .descriptorCount = 1,
            .descriptorType = scene_descriptor_types[binding],
            .pBufferInfo = &scene_buffer_infos[binding],
        };
    }

    vkUpdateDescriptorSets(
        context.device,
        3,
        scene_writes,
        0,
        nullptr
    );

    const VkDescriptorImageInfo shadow_image_info{ // ЛР4: описываем готовую карту теней для записи в binding 3 основного набора сцены.
        .sampler = shadow.sampler, // ЛР4: используем сравнивающий sampler, который возвращает результат проверки глубины LESS.
        .imageView = shadow.view, // ЛР4: выбираем depth-представление offscreen-изображения карты.
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, // ЛР4: дескриптор объявляет layout чтения, в который карта переводится после теневого прохода.
    }; // ЛР4: завершаем image info, используемое при обновлении sampler2DShadow основного шейдера.
    const VkDescriptorBufferInfo shadow_buffer_info{ // ЛР4: описываем отдельный небольшой буфер матрицы света для set 0 теневого прохода.
        .buffer = shadow.uniforms.handle, // ЛР4: буфер shadow.uniforms содержит только shadow_projection, без остальных полей SceneUniforms.
        .offset = 0, // ЛР4: матрица начинается с нулевого смещения UBO света.
        .range = sizeof(math::Matrix4), // ЛР4: диапазон дескриптора равен одной Matrix4, как блок ShadowUniforms в shadow.vert.
    }; // ЛР4: завершаем buffer info матрицы света, обновляемой перед построением карты.
    const VkWriteDescriptorSet shadow_writes[] = { // ЛР4: готовим две записи дескрипторов для разных проходов: карту в основной набор и матрицу в теневой.
        { // ЛР4: начинаем запись карты глубины в существующий набор основной сцены.
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, // ЛР4: задаём обязательный тип структуры VkWriteDescriptorSet.
            .dstSet = scene_descriptor_set, // ЛР4: карта принадлежит основному scene_descriptor_set, который привязывается при отрисовке с камеры.
            .dstBinding = 3, // ЛР4: записываем карту в новый binding 3, совпадающий с объявлением в octahedron.frag.
            .descriptorCount = 1, // ЛР4: обновляем один дескриптор карты, без массива sampler-ов.
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, // ЛР4: тип записи должен совпадать с COMBINED_IMAGE_SAMPLER нового binding сцены.
            .pImageInfo = &shadow_image_info, // ЛР4: передаём depth view, сравнивающий sampler и layout чтения из shadow_image_info.
        }, // ЛР4: завершаем запись ресурса, используемого основным проходом для определения тени.
        { // ЛР4: начинаем отдельную запись матрицы света для теневого вершинного шейдера.
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, // ЛР4: указываем тип структуры обновления дескриптора буфера.
            .dstSet = shadow.descriptor_set, // ЛР4: назначением является отдельный shadow.descriptor_set, привязываемый при построении карты.
            .dstBinding = 0, // ЛР4: binding 0 совпадает с ShadowUniforms в set 0 файла shadow.vert.
            .descriptorCount = 1, // ЛР4: обновляем один дескриптор UBO матрицы света.
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, // ЛР4: это обычный UBO без динамического смещения; динамически выбираются только модели в set 1.
            .pBufferInfo = &shadow_buffer_info, // ЛР4: указываем shadow.uniforms с диапазоном одной Matrix4.
        }, // ЛР4: завершаем запись буфера, который заменяет UBO основной сцены в теневом проходе.
    }; // ЛР4: завершаем массив двух обновлений для основного и теневого наборов.
    vkUpdateDescriptorSets(context.device, 2, shadow_writes, 0, nullptr); // ЛР4: одним вызовом записываем оба дескриптора; оставшиеся binding теневого набора шейдером не используются.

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

    const VkDescriptorSetLayout pipeline_set_layouts[] = {
        scene_descriptor_layout,
        model_descriptor_layout
    };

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

    if (vkCreatePipelineLayout(
            context.device,
            &pipeline_layout,
            nullptr,
            &vk_pipeline_layout
        ) != VK_SUCCESS) {
        std::cerr << "Failed to create pipeline layout\n";
        shutdown();
        return false;
    }
    VkShaderModule vk_vertex_shader = loadShaderModule(LAB_SHADER_DIR "/octahedron.vert.spv");
    VkShaderModule vk_fragment_shader = loadShaderModule(LAB_SHADER_DIR "/octahedron.frag.spv");
    if (!vk_vertex_shader || !vk_fragment_shader) {
        vkDestroyShaderModule(context.device, vk_vertex_shader, nullptr);
        vkDestroyShaderModule(context.device, vk_fragment_shader, nullptr);
        shutdown();
        return false;
    }
    VkPipelineShaderStageCreateInfo stage_infos[2];
    stage_infos[0] = VkPipelineShaderStageCreateInfo{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_VERTEX_BIT,
        .module = vk_vertex_shader,
        .pName = "main",
    };
    stage_infos[1] = VkPipelineShaderStageCreateInfo{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
        .module = vk_fragment_shader,
        .pName = "main",
    };
    const VkVertexInputBindingDescription vertex_bindings[] = {
        {
            .binding = 0,
            .stride = sizeof(Vertex),
            .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
        },
    };
    const VkVertexInputAttributeDescription vertex_attributes[] = {
        {
            .location = 0,
            .binding = 0,
            .format = VK_FORMAT_R32G32B32_SFLOAT,
            .offset = offsetof(Vertex, position),
        },
        {
            .location = 1,
            .binding = 0,
            .format = VK_FORMAT_R32G32B32_SFLOAT,
            .offset = offsetof(Vertex, normal),
        },
        {
            .location = 2,
            .binding = 0,
            .format = VK_FORMAT_R32G32_SFLOAT,
            .offset = offsetof(Vertex, uv),
        },
    };
    VkPipelineVertexInputStateCreateInfo input_state_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = sizeof(vertex_bindings) / sizeof(vertex_bindings[0]),
        .pVertexBindingDescriptions = vertex_bindings,
        .vertexAttributeDescriptionCount = sizeof(vertex_attributes) / sizeof(vertex_attributes[0]),
        .pVertexAttributeDescriptions = vertex_attributes,
    };
    VkPipelineInputAssemblyStateCreateInfo assembly_state_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    VkPipelineViewportStateCreateInfo viewport_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
    VkPipelineRasterizationStateCreateInfo raster_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_BACK_BIT,
        .frontFace = VK_FRONT_FACE_CLOCKWISE,
        .lineWidth = 1.0f,
    };
    VkPipelineMultisampleStateCreateInfo sample_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    VkPipelineDepthStencilStateCreateInfo depth_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = true,
        .depthWriteEnable = true,
        .depthCompareOp = VK_COMPARE_OP_LESS,
    };
    VkPipelineColorBlendAttachmentState attachment_info{
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
    };
    VkPipelineColorBlendStateCreateInfo blend_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &attachment_info,
    };
    const VkDynamicState dynamic_states[] = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
    };
    VkPipelineDynamicStateCreateInfo dynamic_state = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = sizeof(dynamic_states) / sizeof(dynamic_states[0]),
        .pDynamicStates = dynamic_states,
    };
    const VkGraphicsPipelineCreateInfo pipeline_info = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = sizeof(stage_infos) / sizeof(stage_infos[0]),
        .pStages = stage_infos,
        .pVertexInputState = &input_state_info,
        .pInputAssemblyState = &assembly_state_info,
        .pViewportState = &viewport_info,
        .pRasterizationState = &raster_info,
        .pMultisampleState = &sample_info,
        .pDepthStencilState = &depth_info,
        .pColorBlendState = &blend_info,
        .pDynamicState = &dynamic_state,
        .layout = vk_pipeline_layout,
        .renderPass = context.render_pass,
    };
    VkResult result = vkCreateGraphicsPipelines(context.device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &vk_pipeline);
    vkDestroyShaderModule(context.device, vk_vertex_shader, nullptr);
    vkDestroyShaderModule(context.device, vk_fragment_shader, nullptr);
    if (result != VK_SUCCESS) {
        std::cerr << "Failed to create graphics pipeline\n";
        shutdown();
        return false;
    }
    VkShaderModule shadow_vertex = loadShaderModule(LAB_SHADER_DIR "/shadow.vert.spv"); // ЛР4: загружаем SPIR-V нового shadow.vert, который преобразует позиции в пространство света.
    if (!shadow_vertex) { shutdown(); return false; } // ЛР4: если модуль не загрузился, очищаем уже созданные ресурсы и прекращаем инициализацию.
    const VkPipelineShaderStageCreateInfo shadow_stage{ // ЛР4: описываем единственную shader stage нового depth-only конвейера.
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, // ЛР4: задаём обязательный тип VkPipelineShaderStageCreateInfo.
        .stage = VK_SHADER_STAGE_VERTEX_BIT, // ЛР4: подключаем только вершинную стадию; цвет не нужен, глубину запишет rasterization/depth test.
        .module = shadow_vertex, // ЛР4: используем модуль с матрицами света и модели вместо основного вершинного шейдера.
        .pName = "main", // ЛР4: точкой входа SPIR-V является функция main нового shadow.vert.
    }; // ЛР4: завершаем описание вершинной стадии теневого прохода.
    const VkVertexInputAttributeDescription shadow_attribute{ // ЛР4: shadow.vert читает только позицию, поэтому отдельное описание input исключает нормаль и UV.
        .location = 0, // ЛР4: location 0 соответствует входу vec3 in_position в теневом шейдере.
        .binding = 0, // ЛР4: позиция читается из прежнего vertex buffer binding 0.
        .format = VK_FORMAT_R32G32B32_SFLOAT, // ЛР4: формат позиции — три 32-битных float, соответствующие Vertex::position.
        .offset = offsetof(Vertex, position), // ЛР4: вычисляем положение position внутри общей структуры Vertex, сохраняя её прежний stride.
    }; // ЛР4: завершаем описание единственного атрибута теневого vertex input.
    auto shadow_input = input_state_info; // ЛР4: копируем vertex input основного pipeline, сохраняя описание binding и шаг структуры Vertex.
    shadow_input.vertexAttributeDescriptionCount = 1; // ЛР4: уменьшаем число входных атрибутов до одной позиции.
    shadow_input.pVertexAttributeDescriptions = &shadow_attribute; // ЛР4: заменяем массив основных атрибутов на отдельное описание shadow_attribute.
    auto shadow_raster = raster_info; // ЛР4: наследуем rasterization основного прохода, включая согласованный с геометрией frontFace и culling.
    shadow_raster.depthBiasEnable = VK_TRUE; // ЛР4: включаем поправку глубины при записи карты; значения задаются динамически из UI через vkCmdSetDepthBias.
    const VkPipelineColorBlendStateCreateInfo shadow_blend{ // ЛР4: описываем color blend state без цветовых attachments для depth-only прохода.
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, // ЛР4: указываем тип структуры; нулевой attachmentCount означает отсутствие цветовых выходов.
    }; // ЛР4: завершаем пустое состояние смешивания цвета, поскольку карта хранит только глубину.
    const VkDynamicState shadow_states[] = { // ЛР4: перечисляем состояния теневого pipeline, значения которых задаются командами при записи кадра.
        VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS, // ЛР4: viewport и scissor соответствуют размеру карты; depth bias регулируется без пересоздания pipeline.
    }; // ЛР4: завершаем массив трёх динамических состояний теневого конвейера.
    const VkPipelineDynamicStateCreateInfo shadow_dynamic{ // ЛР4: связываем список динамических состояний с параметрами создания pipeline.
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, // ЛР4: задаём тип VkPipelineDynamicStateCreateInfo.
        .dynamicStateCount = 3, // ЛР4: объявляем три динамических состояния, перечисленных в shadow_states.
        .pDynamicStates = shadow_states, // ЛР4: передаём их массив в описание нового pipeline.
    }; // ЛР4: завершаем описание динамических состояний карты глубины.
    const VkPipelineRenderingCreateInfo shadow_formats{ // ЛР4: при Dynamic Rendering форматы attachments задаются через pNext вместо совместимости с VkRenderPass.
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, // ЛР4: указываем тип VkPipelineRenderingCreateInfo для расширения параметров graphics pipeline.
        .depthAttachmentFormat = shadow.format, // ЛР4: depth attachment pipeline имеет тот же формат, что созданные image и view карты.
    }; // ЛР4: завершаем форматное описание; число цветовых attachments остаётся нулевым.
    auto shadow_pipeline_info = pipeline_info; // ЛР4: берём основную конфигурацию pipeline за основу, сохраняя layout, topology, multisample и depth test.
    shadow_pipeline_info.pNext = &shadow_formats; // ЛР4: подключаем сведения о формате Dynamic Rendering через цепочку pNext.
    shadow_pipeline_info.stageCount = 1; // ЛР4: оставляем одну стадию вместо пары vertex/fragment основного прохода.
    shadow_pipeline_info.pStages = &shadow_stage; // ЛР4: указываем подготовленную теневую vertex stage с точкой входа main.
    shadow_pipeline_info.pVertexInputState = &shadow_input; // ЛР4: используем vertex input только с позицией при сохранённом шаге общего Vertex.
    shadow_pipeline_info.pRasterizationState = &shadow_raster; // ЛР4: используем rasterization с включённым depth bias для подавления самозатенения.
    shadow_pipeline_info.pColorBlendState = &shadow_blend; // ЛР4: заменяем blend state на вариант без цветовых attachments.
    shadow_pipeline_info.pDynamicState = &shadow_dynamic; // ЛР4: подключаем динамические viewport, scissor и depth bias теневого прохода.
    shadow_pipeline_info.renderPass = VK_NULL_HANDLE; // ЛР4: VK_NULL_HANDLE означает pipeline для Dynamic Rendering, без традиционного render pass.
    result = vkCreateGraphicsPipelines(context.device, VK_NULL_HANDLE, 1, // ЛР4: создаём один graphics pipeline на текущем устройстве без отдельного pipeline cache.
                                       &shadow_pipeline_info, nullptr, &shadow.pipeline); // ЛР4: сохраняем готовый конвейер в shadow.pipeline для первого прохода каждого кадра.
    vkDestroyShaderModule(context.device, shadow_vertex, nullptr); // ЛР4: освобождаем временный shader module после попытки создания pipeline; готовый pipeline от него уже не зависит.
    if (result != VK_SUCCESS) { shutdown(); return false; } // ЛР4: при ошибке создания конвейера очищаем ресурсы и не запускаем рендеринг с неполным состоянием.
    return true;
}

void shutdown() {
	auto& context = graphics::internal::context;
	vkQueueWaitIdle(context.graphics_queue);

    vkDestroyPipeline(context.device, shadow.pipeline, nullptr); // ЛР4: после ожидания очереди уничтожаем отдельный shadow pipeline до освобождения общего pipeline layout.
    vkDestroyPipeline(context.device, vk_pipeline, nullptr);
    vkDestroyPipelineLayout(context.device, vk_pipeline_layout, nullptr);
    vkDestroyDescriptorPool(context.device, vk_descriptor_pool, nullptr);
    vkDestroyDescriptorSetLayout(context.device, scene_descriptor_layout, nullptr);
    vkDestroyDescriptorSetLayout(context.device, model_descriptor_layout, nullptr);
    destroyBuffer(vertex_buffer);
    destroyBuffer(index_buffer);
    destroyBuffer(scene_buffer);
    destroyBuffer(model_buffer);
    destroyBuffer(shadow.uniforms); // ЛР4: освобождаем отдельный UBO матрицы света и его VMA-аллокацию через существующую обёртку.
    vkDestroySampler(context.device, shadow.sampler, nullptr); // ЛР4: удаляем сравнивающий sampler карты после прекращения работы GPU с этими ресурсами.
    vkDestroyImageView(context.device, shadow.view, nullptr); // ЛР4: удаляем depth view до уничтожения изображения, которому он принадлежит.
    if (shadow.image) vmaDestroyImage(context.allocator, shadow.image, shadow.allocation); // ЛР4: если image успело создаться, освобождаем и его, и связанную память VMA.
    shadow = {}; // ЛР4: сбрасываем дескрипторы, формат и initialized, чтобы объект shadow не сохранял устаревшее состояние.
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

void update(double time) {
    waves_time = static_cast<float>(time);
    double delta = last_time < 0 ? 0 : time-last_time;
    last_time = time;
    if (playing) animation_time += delta * speed;
    ImGui_ImplVulkan_NewFrame();

    ImGui::Begin("Lab 4 - shadow mapping"); // ЛР4: заголовок панели отражает новую лабораторную и реализованный алгоритм shadow mapping.
    ImGui::SeparatorText("Camera");

    ImGui::SliderFloat3(
        "Camera position",
        camera_position,
        -15.0f,
        15.0f
    );

    ImGui::SliderFloat3(
        "Camera rotation",
        camera_rotation,
        -180.0f,
        180.0f
    );

    ImGui::SliderFloat(
        "Field of view",
        &field_of_view,
        20.0f,
        100.0f
    );

    ImGui::SeparatorText("Directional light");

    ImGui::SliderFloat3(
        "Light direction",
        light_direction,
        -1.0f,
        1.0f
    );

    ImGui::ColorEdit3(
        "Light color",
        light_color
    );

    ImGui::SliderFloat(
        "Light intensity",
        &light_intensity,
        0.0f,
        3.0f
    );

    ImGui::SeparatorText("Sun shadows"); // ЛР4: добавляем отдельную секцию управления картой теней направленного источника.
    ImGui::TextWrapped("Move shadows with Directional light > Light direction."); // ЛР4: подсказываем, что положение тени меняется направлением света в существующей секции Directional light.
    ImGui::SliderFloat("Shadow area side", &shadow_area_size, 2.0f, 30.0f, "%.1f", // ЛР4: регулируем полную сторону области карты от 2 до 30 мировых единиц; это охват, а не разрешение 4096.
                       ImGuiSliderFlags_AlwaysClamp); // ЛР4: AlwaysClamp ограничивает значение указанным диапазоном и при ручном вводе, предотвращая нулевую область проекции.
    ImGui::Text("Area: %.1f x %.1f", shadow_area_size, shadow_area_size); // ЛР4: показываем реальные квадратные размеры охвата, чтобы отличать их от половины высоты в orthographic().
    ImGui::TextWrapped("Area controls coverage and detail, not the physical shadow size."); // ЛР4: поясняем компромисс охвата и детализации: размер области сам по себе не задаёт физическую длину тени.
    ImGui::SliderFloat("Depth bias", &shadow_depth_bias, 0.0f, 5.0f, "%.2f", // ЛР4: регулируем постоянный коэффициент смещения записываемой глубины в диапазоне 0–5.
                       ImGuiSliderFlags_AlwaysClamp); // ЛР4: ограничиваем ручной ввод depth bias тем же диапазоном, что используется ползунком.
    ImGui::SliderFloat("Slope bias", &shadow_slope_bias, 0.0f, 5.0f, "%.2f", // ЛР4: регулируем slope-scaled коэффициент поправки глубины по наклону поверхности от 0 до 5.
                       ImGuiSliderFlags_AlwaysClamp); // ЛР4: не допускаем выход slope bias за заданные границы даже при вводе числа с клавиатуры.
    ImGui::TextWrapped("Bias corrects self-shadow stripes. Constant bias is very subtle; try slope bias 0 vs 1."); // ЛР4: объясняем назначение bias и предлагаем сравнить slope bias 0 и 1, поскольку постоянный вклад может быть малозаметен.

    ImGui::SeparatorText("Ambient");

    ImGui::ColorEdit3(
        "Ambient color",
        ambient_color
    );

    ImGui::SliderFloat(
        "Ambient intensity",
        &ambient_intensity,
        0.0f,
        1.0f
    );

    ImGui::SeparatorText("Point lights");

    if (ImGui::Button("Add point light")) {
        PointLight light{
            {0.0f, 2.0f, 3.0f, 1.0f},
            {1.0f, 1.0f, 1.0f, 1.0f}
        };

        point_lights.push_back(light);
    }

    for (int i = 0; i < static_cast<int>(point_lights.size()); ) {
        ImGui::PushID(i);

        ImGui::Text("Point light %d", i + 1);

        PointLight& light = point_lights[i];

        ImGui::SliderFloat3(
            "Position",
            light.position,
            -10.0f,
            10.0f
        );

        ImGui::ColorEdit3(
            "Color",
            light.color
        );

        ImGui::SliderFloat(
            "Intensity",
            &light.color[3],
            0.0f,
            20.0f
        );

        const bool remove = ImGui::Button("Remove");

        ImGui::Separator();
        ImGui::PopID();

        if (remove) {
            point_lights.erase(point_lights.begin() + i);
        } else {
            ++i;
        }
    }

    ImGui::SeparatorText("Spot lights");

    if (ImGui::Button("Add spot light")) {
        SpotLight light{
            {0.0f, 2.0f, 3.0f, 1.0f},
            {1.0f, 1.0f, 1.0f, 1.0f},
            {0.0f, -2.0f, -3.0f, 0.0f},
            {20.0f, 30.0f, 0.0f, 0.0f}
        };

        spot_lights.push_back(light);
    }

    for (int i = 0; i < static_cast<int>(spot_lights.size()); ) {
        ImGui::PushID("Spot light");
        ImGui::PushID(i);

        ImGui::Text("Spot light %d", i + 1);

        SpotLight& light = spot_lights[i];

        ImGui::SliderFloat3(
            "Position",
            light.position,
            -10.0f,
            10.0f
        );

        ImGui::SliderFloat3(
            "Direction",
            light.direction,
            -5.0f,
            5.0f
        );

        ImGui::ColorEdit3(
            "Color",
            light.color
        );

        ImGui::SliderFloat(
            "Intensity",
            &light.color[3],
            0.0f,
            20.0f
        );

        ImGui::SliderFloat(
            "Inner angle",
            &light.angles[0],
            0.0f,
        89.0f,
        "%.1f",
        ImGuiSliderFlags_AlwaysClamp
        );

        ImGui::SliderFloat(
            "Outer angle",
            &light.angles[1],
            0.0f,
        89.0f,
        "%.1f",
        ImGuiSliderFlags_AlwaysClamp
        );

        if (light.angles[1] < light.angles[0]) {
            light.angles[1] = light.angles[0];
        }

        const bool remove = ImGui::Button("Remove");

        ImGui::Separator();

        ImGui::PopID();
        ImGui::PopID();

        if (remove) {
            spot_lights.erase(spot_lights.begin() + i);
        } else {
            ++i;
        }
    }
    ImGui::SeparatorText("Projection");
    ImGui::RadioButton("Perspective", &projection_type, 0);
    ImGui::RadioButton("Orthographic", &projection_type, 1);

    ImGui::SeparatorText("Objects");
    ImGui::RadioButton("First", &selected_object, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Second", &selected_object, 1);
    Object& object = objects[selected_object];
    ImGui::SliderFloat3("Position XYZ", object.position, -4, 4, "%.2f");
    ImGui::SliderFloat3("Rotation XYZ", object.rotation, -180, 180, "%.0f");
    ImGui::SliderFloat3("Scale XYZ", object.scale, 0.1f, 2.5f, "%.2f");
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
    if (ImGui::Button(playing ? "Pause" : "Play")) playing = !playing;
    ImGui::SliderFloat("Speed", &speed, 0.1f, 3, "%.2f");
    ImGui::SliderFloat("Radius", &radius, 0, 2, "%.2f");
    ImGui::SliderFloat("Height", &amplitude, 0, 1.5f, "%.2f");
    ImGui::SliderFloat("Spin, deg/sec", &spin_speed, 0, 180, "%.0f");
    ImGui::End();
}

void render(const graphics::internal::FrameData& fd) {
    auto& context = graphics::internal::context;
    if (!fd.command_buffer || !fd.framebuffer) return;
    const float aspect =
        float(context.swapchain_extent.width) /
        float(context.swapchain_extent.height);

    const math::Matrix4 view = cameraViewMatrix();

    const math::Matrix4 projection = projection_type == 0
        ? math::Matrix4::perspective(
            math::radians(field_of_view),
            aspect,
            0.1f,
            100.0f
        )
        : math::Matrix4::orthographic(
            ortho_half_height,
            aspect,
            0.1f,
            100.0f
        );

    const math::Matrix4 view_projection = projection * view;
    const math::Matrix4 shadow_projection = shadowProjectionMatrix(); // ЛР4: каждый кадр пересчитываем матрицу света с актуальными направлением и областью карты из интерфейса.
    std::memcpy(shadow.uniforms.memory, shadow_projection.elements, sizeof(shadow_projection)); // ЛР4: записываем матрицу в отдельный UBO, который shadow.vert использует при построении карты.
    vmaFlushAllocation(context.allocator, shadow.uniforms.allocation, 0, sizeof(shadow_projection)); // ЛР4: сбрасываем CPU-записи аллокации, обеспечивая видимость матрицы света для GPU.

    const bool point_lights_ready = uploadPointLights();
    const bool spot_lights_ready = uploadSpotLights();

    SceneUniforms scene_data{};
    std::memcpy(scene_data.view_projection, view_projection.elements,
                sizeof(scene_data.view_projection));
    std::memcpy(scene_data.shadow_projection, shadow_projection.elements, // ЛР4: ту же матрицу света копируем в расширенный UBO основной сцены для вычисления координат сравнения.
                sizeof(scene_data.shadow_projection)); // ЛР4: копируем все 16 float, сохраняя побитовое совпадение матрицы записи карты и её чтения.
    for (int component = 0; component < 3; ++component) {
        scene_data.camera_position[component] = camera_position[component];
        scene_data.light_direction[component] = light_direction[component];
        scene_data.light_color[component] = light_color[component] * light_intensity;
        scene_data.ambient[component] = ambient_color[component] * ambient_intensity;
    }
    scene_data.light_counts[0] = point_lights_ready
        ? static_cast<uint32_t>(point_lights.size())
        : 0;

    scene_data.light_counts[1] = spot_lights_ready
        ? static_cast<uint32_t>(spot_lights.size())
        : 0;
    std::memcpy(scene_buffer.memory, &scene_data, sizeof(scene_data));
    vmaFlushAllocation(context.allocator, scene_buffer.allocation, 0, sizeof(scene_data));

    for (int i = 0; i < object_count; ++i) { // ЛР4: обновляем ModelUniforms всех пяти моделей, чтобы их преобразования совпадали в основном и теневом проходах.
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
                       0, model_stride * object_count); // ЛР4: flush охватывает все object_count выровненных записей моделей вместо прежних двух.

    vkResetCommandBuffer(fd.command_buffer, 0);
    const VkCommandBufferBeginInfo command_buffer_begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vkBeginCommandBuffer(fd.command_buffer, &command_buffer_begin);

    recordShadowPass(fd.command_buffer); // ЛР4: сначала записываем карту глубины света; внутренний барьер подготовит её чтение последующим основным проходом.

    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(fd.command_buffer,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
        0, 1, &barrier, 0, nullptr, 0, nullptr);

    const VkClearValue clear_values[] = {
        {.color = {.float32 = {0.1f, 0.1f, 0.1f, 1.0f}}},
        {.depthStencil = {1.0f, 0}},
    };
    const VkRenderPassBeginInfo render_pass_begin = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = context.render_pass,
        .framebuffer = fd.framebuffer,
        .renderArea = {.extent = context.swapchain_extent},
        .clearValueCount = sizeof(clear_values) / sizeof(clear_values[0]),
        .pClearValues = clear_values,
    };
    vkCmdBeginRenderPass(fd.command_buffer, &render_pass_begin, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport = {
        .x = 0, .y = 0,
        .width = float(context.swapchain_extent.width),
        .height = float(context.swapchain_extent.height),
        .minDepth = 0, .maxDepth = 1,
    };
    const VkRect2D scissor = {.extent = context.swapchain_extent};
    vkCmdSetViewport(fd.command_buffer, 0, 1, &viewport);
    vkCmdSetScissor(fd.command_buffer, 0, 1, &scissor);
    const VkDeviceSize vertex_buffer_offset = 0;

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
    vkCmdBindPipeline(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_pipeline);
    vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vk_pipeline_layout, 0, 1, &scene_descriptor_set, 0, nullptr);
    for (int i=0; i<object_count; ++i) { // ЛР4: основной проход теперь рисует все пять объектов — оба октаэдра, снежный пол и две части ёлки.
        const uint32_t dynamic_offset = static_cast<uint32_t>(model_stride * i);
        const VkDescriptorSet descriptor_set =
            textures[objects[i].texture_index].descriptor_set;
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &descriptor_set,
                                1, &dynamic_offset);
        const SamplingPushConstants sampling{
            .time = waves_time,
            .enabled = i >= tree_index ? 2u : ((waves_enabled && i == 0) ? 1u : 0u), // ЛР4: режим 2 выбирает сплошной цвет ёлки; режим 1 включает волны только у первого октаэдра, режим 0 читает обычную текстуру.
        };
        vkCmdPushConstants(fd.command_buffer, vk_pipeline_layout,
                           VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(sampling), &sampling);
        drawGeometry(fd.command_buffer, i); // ЛР4: вместо всего массива индексов рисуем диапазон текущей модели, как и при построении карты глубины.
    }
    vkCmdEndRenderPass(fd.command_buffer);
    vkEndCommandBuffer(fd.command_buffer);
}

} // namespace application
