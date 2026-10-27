#include "application.hpp"
#include "math.hpp"

#include <imgui.h>
#include <backends/imgui_impl_vulkan.h>

#include <array>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <vector>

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

    // X — количество точечных источников.
    // Y — количество прожекторов.
    uint32_t light_counts[4];
};

struct alignas(16) ModelUniforms {
    float model[16];

    float albedo[4];
    float specular_shininess[4];
};

struct alignas(16) PointLight {
    float position[4];
    float color[4];
};

struct alignas(16) SpotLight {
    float position[4];  // XYZ — мировая позиция.
    float color[4];     // RGB — цвет, W — интенсивность.
    float direction[4]; // XYZ — направление лучей.
    float angles[4];    // X — внутренний угол, Y — внешний.
};

static_assert(sizeof(SceneUniforms) == 144);
static_assert(sizeof(ModelUniforms) == 96);
static_assert(sizeof(PointLight) == 32);
static_assert(sizeof(SpotLight) == 64);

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

Buffer point_lights_buffer;
Buffer spot_lights_buffer;

std::vector<PointLight> point_lights;

size_t point_lights_capacity = 1;

std::vector<SpotLight> spot_lights;

size_t spot_lights_capacity = 1;

VkDescriptorSet scene_descriptor_set{};
VkDescriptorSet model_descriptor_sets[2]{};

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

void resetObjects() {
    objects[0] = {{-1.1f,0,0}, {30,45,0}, {1,1,1}, {1,1,1}};
    objects[1] = {{1.1f,0,0}, {35,-35,10}, {0.75f,0.75f,0.75f}, {0.55f,0.85f,1}};
}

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
    }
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

    if (!createBuffer(
            scene_buffer,
            sizeof(SceneUniforms),
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
        )) {
        std::cerr << "Failed to create scene buffer\n";
        shutdown();
        return false;
    }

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

    model_descriptor_sets[0] = allocated_sets[1];
    model_descriptor_sets[1] = allocated_sets[2];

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

void update(double time) {
    double delta = last_time < 0 ? 0 : time-last_time;
    last_time = time;
    if (playing) animation_time += delta * speed;
    ImGui_ImplVulkan_NewFrame();

    ImGui::Begin("Lab 1 - variant 2");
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

    ImGui::ColorEdit3("Albedo", object.color);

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
    // Only successfully uploaded records may be read by the shaders.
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
        std::memcpy(model_buffers[i].memory, &model_data, sizeof(model_data));
        vmaFlushAllocation(context.allocator, model_buffers[i].allocation,
                           0, sizeof(model_data));
    }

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
    vkCmdBindVertexBuffers(fd.command_buffer, 0, 1, &vk_vertex_buffer, &vertex_buffer_offset);
    vkCmdBindIndexBuffer(fd.command_buffer, vk_index_buffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdBindPipeline(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_pipeline);
    vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vk_pipeline_layout, 0, 1, &scene_descriptor_set, 0, nullptr);
    for (int i=0; i<2; ++i) {
        vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                vk_pipeline_layout, 1, 1, &model_descriptor_sets[i], 0, nullptr);
        vkCmdDrawIndexed(fd.command_buffer, sizeof(indices) / sizeof(indices[0]), 1, 0, 0, 0);
    }
    vkCmdEndRenderPass(fd.command_buffer);
    vkEndCommandBuffer(fd.command_buffer);
}

} // namespace application
