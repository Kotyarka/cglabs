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
    3,4,0, 3,1,4, 3,5,1, 3,0,5
};

struct alignas(16) SceneUniforms {
    float view_projection[16];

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

Object objects[2];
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

void resetObjects() {
    objects[0] = {{-1.1f,0,0}, {30,45,0}, {1,1,1}, {1,1,1}};
    objects[1] = {{1.1f,0,0}, {35,-35,10}, {0.75f,0.75f,0.75f}, {0.55f,0.85f,1}};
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
    Vertex vertices[6]{};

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
            model_stride * 2,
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

    if (!loadTextures()) {
        std::cerr << "Failed to load textures\n";
        shutdown();
        return false;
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
    };

    const VkDescriptorSetLayoutCreateInfo scene_layout_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 3,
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
    return true;
}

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

void update(double time) {
    waves_time = static_cast<float>(time);
    double delta = last_time < 0 ? 0 : time-last_time;
    last_time = time;
    if (playing) animation_time += delta * speed;
    ImGui_ImplVulkan_NewFrame();

    ImGui::Begin("Lab 3 - variant 2");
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

    const bool point_lights_ready = uploadPointLights();
    const bool spot_lights_ready = uploadSpotLights();

    SceneUniforms scene_data{};
    std::memcpy(scene_data.view_projection, view_projection.elements,
                sizeof(scene_data.view_projection));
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

    vkResetCommandBuffer(fd.command_buffer, 0);
    const VkCommandBufferBeginInfo command_buffer_begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vkBeginCommandBuffer(fd.command_buffer, &command_buffer_begin);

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
    for (int i=0; i<2; ++i) {
        const uint32_t dynamic_offset = static_cast<uint32_t>(model_stride * i);
        const VkDescriptorSet descriptor_set =
            textures[objects[i].texture_index].descriptor_set;
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &descriptor_set,
                                1, &dynamic_offset);
        const SamplingPushConstants sampling{
            .time = waves_time,
            .enabled = (waves_enabled && i == 0) ? 1u : 0u,
        };
        vkCmdPushConstants(fd.command_buffer, vk_pipeline_layout,
                           VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(sampling), &sampling);
        vkCmdDrawIndexed(fd.command_buffer, sizeof(indices) / sizeof(indices[0]), 1, 0, 0, 0);
    }
    vkCmdEndRenderPass(fd.command_buffer);
    vkEndCommandBuffer(fd.command_buffer);
}

} // namespace application
