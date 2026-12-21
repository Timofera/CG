#include "application.hpp"
#include "graphics_internal.hpp"

#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/constants.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace application {
    namespace {

        using graphics::internal::context;

        constexpr uint32_t SPHERE_SEGMENTS = 32;
        constexpr uint32_t SPHERE_RINGS = 20;
        constexpr float CAMERA_FOV_DEGREES = 55.0f;

        struct Vertex {
            glm::vec3 position;
            glm::vec3 normal;
        };

        struct alignas(16) SceneUBO {
            glm::mat4 viewProjection;
            glm::vec4 cameraPosition;
            glm::vec4 ambientColor;
            glm::vec4 directionalDirection;
            glm::vec4 directionalColorIntensity;
        };

        struct alignas(16) ModelUBO {
            glm::mat4 model;
            glm::vec4 albedo;
            glm::vec4 specularColor;
            glm::vec4 materialParameters;
        };

        struct Buffer {
            VkBuffer handle = VK_NULL_HANDLE;
            VmaAllocation allocation = VK_NULL_HANDLE;
            void* mapped = nullptr;
        };

        Buffer vertexBuffer;
        Buffer indexBuffer;
        Buffer sceneBuffer;
        Buffer modelBuffer;

        uint32_t indexCount = 0;

        VkDescriptorSetLayout sceneSetLayout = VK_NULL_HANDLE;
        VkDescriptorSetLayout modelSetLayout = VK_NULL_HANDLE;
        VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
        VkDescriptorSet sceneSet = VK_NULL_HANDLE;
        VkDescriptorSet modelSet = VK_NULL_HANDLE;

        VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;

        glm::vec3 cameraPosition{ 0.0f, 0.0f, 5.0f };
        glm::vec3 cameraTarget{ 0.0f, 0.0f, 0.0f };

        glm::vec3 albedo{ 0.72f, 0.38f, 0.22f };
        glm::vec3 specularColor{ 1.0f, 1.0f, 1.0f };
        float shininess = 48.0f;

        glm::vec3 ambientColor{ 0.18f, 0.20f, 0.24f };
        float ambientIntensity = 0.25f;

        glm::vec3 directionalDirection{ -0.5f, -1.0f, -0.4f };
        glm::vec3 directionalColor{ 1.0f, 0.95f, 0.85f };
        float directionalIntensity = 1.0f;

        Buffer createBuffer(
            VkDeviceSize size,
            VkBufferUsageFlags usage,
            bool hostVisible = true)
        {
            Buffer result{};

            VkBufferCreateInfo bufferInfo{
                .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                .size = size,
                .usage = usage
            };

            VmaAllocationCreateInfo allocationInfo{};
            allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;

            if (hostVisible) {
                allocationInfo.flags =
                    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                    VMA_ALLOCATION_CREATE_MAPPED_BIT;
            }

            VmaAllocationInfo allocationResult{};

            if (vmaCreateBuffer(
                context.allocator,
                &bufferInfo,
                &allocationInfo,
                &result.handle,
                &result.allocation,
                &allocationResult) != VK_SUCCESS) {
                throw std::runtime_error("vmaCreateBuffer failed");
            }

            result.mapped = allocationResult.pMappedData;
            return result;
        }

        void destroyBuffer(Buffer& buffer)
        {
            if (buffer.handle != VK_NULL_HANDLE) {
                vmaDestroyBuffer(
                    context.allocator,
                    buffer.handle,
                    buffer.allocation
                );
            }

            buffer = {};
        }

        void writeBuffer(const Buffer& buffer, const void* data, size_t size)
        {
            if (buffer.mapped == nullptr) {
                throw std::runtime_error("Attempted to write to an unmapped buffer");
            }

            std::memcpy(buffer.mapped, data, size);

            if (vmaFlushAllocation(
                context.allocator,
                buffer.allocation,
                0,
                size) != VK_SUCCESS) {
                throw std::runtime_error("vmaFlushAllocation failed");
            }
        }

        std::vector<char> readFile(const std::string& filename)
        {
            const std::array<std::string, 8> candidates = {
                "shaders/" + filename,
                "Lab2/shaders/" + filename,
                "build-mingw-debug/shaders/" + filename,
                "Lab2/build-mingw-debug/shaders/" + filename,
                "build-mingw-release/shaders/" + filename,
                "Lab2/build-mingw-release/shaders/" + filename,
                "build-vs-debug/shaders/" + filename,
                "Lab2/build-vs-debug/shaders/" + filename
            };

            for (const auto& path : candidates) {
                std::ifstream file(path, std::ios::ate | std::ios::binary);

                if (!file.is_open()) {
                    continue;
                }

                const auto fileSize = file.tellg();

                if (fileSize <= 0) {
                    continue;
                }

                std::vector<char> contents(static_cast<size_t>(fileSize));
                file.seekg(0);
                file.read(contents.data(), fileSize);

                if (file) {
                    std::cout << "Loaded shader: " << path << '\n';
                    return contents;
                }
            }

            throw std::runtime_error(
                "Cannot find shader " + filename +
                ". Check the shader compilation output and working directory."
            );
        }

        VkShaderModule createShaderModule(const std::vector<char>& code)
        {
            if (code.empty() || code.size() % sizeof(uint32_t) != 0) {
                throw std::runtime_error("Invalid SPIR-V shader file");
            }

            VkShaderModuleCreateInfo createInfo{
                .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                .codeSize = code.size(),
                .pCode = reinterpret_cast<const uint32_t*>(code.data())
            };

            VkShaderModule shaderModule = VK_NULL_HANDLE;

            if (vkCreateShaderModule(
                context.device,
                &createInfo,
                nullptr,
                &shaderModule) != VK_SUCCESS) {
                throw std::runtime_error("vkCreateShaderModule failed");
            }

            return shaderModule;
        }

        void createSphere()
        {
            std::vector<Vertex> vertices;
            std::vector<uint32_t> indices;

            for (uint32_t ring = 0; ring <= SPHERE_RINGS; ++ring) {
                const float v = static_cast<float>(ring) / SPHERE_RINGS;
                const float theta = v * glm::pi<float>();

                for (uint32_t segment = 0; segment <= SPHERE_SEGMENTS; ++segment) {
                    const float u = static_cast<float>(segment) / SPHERE_SEGMENTS;
                    const float phi = u * glm::two_pi<float>();

                    glm::vec3 normal{
                        std::sin(theta) * std::cos(phi),
                        std::cos(theta),
                        std::sin(theta) * std::sin(phi)
                    };

                    vertices.push_back({ normal, glm::normalize(normal) });
                }
            }

            for (uint32_t ring = 0; ring < SPHERE_RINGS; ++ring) {
                for (uint32_t segment = 0; segment < SPHERE_SEGMENTS; ++segment) {
                    const uint32_t a = ring * (SPHERE_SEGMENTS + 1) + segment;
                    const uint32_t b = a + SPHERE_SEGMENTS + 1;

                    indices.push_back(a);
                    indices.push_back(b);
                    indices.push_back(a + 1);

                    indices.push_back(a + 1);
                    indices.push_back(b);
                    indices.push_back(b + 1);
                }
            }

            vertexBuffer = createBuffer(
                vertices.size() * sizeof(Vertex),
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
            );
            indexBuffer = createBuffer(
                indices.size() * sizeof(uint32_t),
                VK_BUFFER_USAGE_INDEX_BUFFER_BIT
            );

            writeBuffer(vertexBuffer, vertices.data(),
                vertices.size() * sizeof(Vertex));
            writeBuffer(indexBuffer, indices.data(),
                indices.size() * sizeof(uint32_t));

            indexCount = static_cast<uint32_t>(indices.size());
        }

        void createDescriptorLayouts()
        {
            VkDescriptorSetLayoutBinding sceneBinding{
                .binding = 0,
                .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                .descriptorCount = 1,
                .stageFlags =
                    VK_SHADER_STAGE_VERTEX_BIT |
                    VK_SHADER_STAGE_FRAGMENT_BIT
            };

            VkDescriptorSetLayoutCreateInfo sceneLayoutInfo{
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                .bindingCount = 1,
                .pBindings = &sceneBinding
            };

            if (vkCreateDescriptorSetLayout(
                context.device, &sceneLayoutInfo, nullptr,
                &sceneSetLayout) != VK_SUCCESS) {
                throw std::runtime_error("Failed to create scene descriptor layout");
            }

            VkDescriptorSetLayoutBinding modelBinding{
                .binding = 0,
                .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                .descriptorCount = 1,
                .stageFlags =
                    VK_SHADER_STAGE_VERTEX_BIT |
                    VK_SHADER_STAGE_FRAGMENT_BIT
            };

            VkDescriptorSetLayoutCreateInfo modelLayoutInfo{
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                .bindingCount = 1,
                .pBindings = &modelBinding
            };

            if (vkCreateDescriptorSetLayout(
                context.device, &modelLayoutInfo, nullptr,
                &modelSetLayout) != VK_SUCCESS) {
                throw std::runtime_error("Failed to create model descriptor layout");
            }
        }

        void createDescriptors()
        {
            sceneBuffer = createBuffer(
                sizeof(SceneUBO),
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
            );

            modelBuffer = createBuffer(
                sizeof(ModelUBO),
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
            );

            VkDescriptorPoolSize poolSize{
                .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                .descriptorCount = 2
            };

            VkDescriptorPoolCreateInfo poolInfo{
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                .maxSets = 2,
                .poolSizeCount = 1,
                .pPoolSizes = &poolSize
            };

            if (vkCreateDescriptorPool(
                context.device, &poolInfo, nullptr,
                &descriptorPool) != VK_SUCCESS) {
                throw std::runtime_error("Failed to create descriptor pool");
            }

            const std::array<VkDescriptorSetLayout, 2> layouts = {
                sceneSetLayout,
                modelSetLayout
            };

            std::array<VkDescriptorSet, 2> sets{};

            VkDescriptorSetAllocateInfo allocateInfo{
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                .descriptorPool = descriptorPool,
                .descriptorSetCount = static_cast<uint32_t>(layouts.size()),
                .pSetLayouts = layouts.data()
            };

            if (vkAllocateDescriptorSets(
                context.device, &allocateInfo, sets.data()) != VK_SUCCESS) {
                throw std::runtime_error("Failed to allocate descriptor sets");
            }

            sceneSet = sets[0];
            modelSet = sets[1];

            VkDescriptorBufferInfo sceneInfo{
                .buffer = sceneBuffer.handle,
                .offset = 0,
                .range = sizeof(SceneUBO)
            };

            VkDescriptorBufferInfo modelInfo{
                .buffer = modelBuffer.handle,
                .offset = 0,
                .range = sizeof(ModelUBO)
            };

            const std::array<VkWriteDescriptorSet, 2> writes = { {
                {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = sceneSet,
                    .dstBinding = 0,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                    .pBufferInfo = &sceneInfo
                },
                {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = modelSet,
                    .dstBinding = 0,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                    .pBufferInfo = &modelInfo
                }
            } };

            vkUpdateDescriptorSets(
                context.device,
                static_cast<uint32_t>(writes.size()),
                writes.data(),
                0,
                nullptr
            );
        }

        void createPipeline()
        {
            const auto vertexCode = readFile("vert.spv");
            const auto fragmentCode = readFile("frag.spv");

            VkShaderModule vertexModule = createShaderModule(vertexCode);
            VkShaderModule fragmentModule = VK_NULL_HANDLE;

            try {
                fragmentModule = createShaderModule(fragmentCode);

                VkPipelineShaderStageCreateInfo vertexStage{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_VERTEX_BIT,
                    .module = vertexModule,
                    .pName = "main"
                };

                VkPipelineShaderStageCreateInfo fragmentStage{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                    .module = fragmentModule,
                    .pName = "main"
                };

                const std::array<VkPipelineShaderStageCreateInfo, 2> stages = {
                    vertexStage, fragmentStage
                };

                VkVertexInputBindingDescription vertexBinding{
                    .binding = 0,
                    .stride = sizeof(Vertex),
                    .inputRate = VK_VERTEX_INPUT_RATE_VERTEX
                };

                const std::array<VkVertexInputAttributeDescription, 2> attributes = { {
                    {
                        .location = 0,
                        .binding = 0,
                        .format = VK_FORMAT_R32G32B32_SFLOAT,
                        .offset = offsetof(Vertex, position)
                    },
                    {
                        .location = 1,
                        .binding = 0,
                        .format = VK_FORMAT_R32G32B32_SFLOAT,
                        .offset = offsetof(Vertex, normal)
                    }
                } };

                VkPipelineVertexInputStateCreateInfo vertexInput{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                    .vertexBindingDescriptionCount = 1,
                    .pVertexBindingDescriptions = &vertexBinding,
                    .vertexAttributeDescriptionCount =
                        static_cast<uint32_t>(attributes.size()),
                    .pVertexAttributeDescriptions = attributes.data()
                };

                VkPipelineInputAssemblyStateCreateInfo inputAssembly{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                    .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                    .primitiveRestartEnable = VK_FALSE
                };

                VkPipelineViewportStateCreateInfo viewportState{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                    .viewportCount = 1,
                    .scissorCount = 1
                };

                VkPipelineRasterizationStateCreateInfo rasterizer{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                    .depthClampEnable = VK_FALSE,
                    .rasterizerDiscardEnable = VK_FALSE,
                    .polygonMode = VK_POLYGON_MODE_FILL,
                    .cullMode = VK_CULL_MODE_NONE,
                    .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
                    .depthBiasEnable = VK_FALSE,
                    .lineWidth = 1.0f
                };

                VkPipelineMultisampleStateCreateInfo multisampling{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                    .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT
                };

                VkPipelineDepthStencilStateCreateInfo depthStencil{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                    .depthTestEnable = VK_TRUE,
                    .depthWriteEnable = VK_TRUE,
                    .depthCompareOp = VK_COMPARE_OP_LESS,
                    .depthBoundsTestEnable = VK_FALSE,
                    .stencilTestEnable = VK_FALSE
                };

                VkPipelineColorBlendAttachmentState colorBlendAttachment{};
                colorBlendAttachment.colorWriteMask =
                    VK_COLOR_COMPONENT_R_BIT |
                    VK_COLOR_COMPONENT_G_BIT |
                    VK_COLOR_COMPONENT_B_BIT |
                    VK_COLOR_COMPONENT_A_BIT;
                colorBlendAttachment.blendEnable = VK_FALSE;

                VkPipelineColorBlendStateCreateInfo colorBlending{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                    .logicOpEnable = VK_FALSE,
                    .attachmentCount = 1,
                    .pAttachments = &colorBlendAttachment
                };

                const std::array<VkDynamicState, 2> dynamicStates = {
                    VK_DYNAMIC_STATE_VIEWPORT,
                    VK_DYNAMIC_STATE_SCISSOR
                };

                VkPipelineDynamicStateCreateInfo dynamicState{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                    .dynamicStateCount = static_cast<uint32_t>(dynamicStates.size()),
                    .pDynamicStates = dynamicStates.data()
                };

                const std::array<VkDescriptorSetLayout, 2> setLayouts = {
                    sceneSetLayout, modelSetLayout
                };

                VkPipelineLayoutCreateInfo layoutInfo{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                    .setLayoutCount = static_cast<uint32_t>(setLayouts.size()),
                    .pSetLayouts = setLayouts.data()
                };

                if (vkCreatePipelineLayout(
                    context.device, &layoutInfo, nullptr,
                    &pipelineLayout) != VK_SUCCESS) {
                    throw std::runtime_error("Failed to create pipeline layout");
                }

                VkGraphicsPipelineCreateInfo pipelineInfo{
                    .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                    .stageCount = static_cast<uint32_t>(stages.size()),
                    .pStages = stages.data(),
                    .pVertexInputState = &vertexInput,
                    .pInputAssemblyState = &inputAssembly,
                    .pViewportState = &viewportState,
                    .pRasterizationState = &rasterizer,
                    .pMultisampleState = &multisampling,
                    .pDepthStencilState = &depthStencil,
                    .pColorBlendState = &colorBlending,
                    .pDynamicState = &dynamicState,
                    .layout = pipelineLayout,
                    .renderPass = context.render_pass,
                    .subpass = 0
                };

                if (vkCreateGraphicsPipelines(
                    context.device, VK_NULL_HANDLE, 1,
                    &pipelineInfo, nullptr, &pipeline) != VK_SUCCESS) {
                    throw std::runtime_error("Failed to create graphics pipeline");
                }
            }
            catch (...) {
                if (fragmentModule != VK_NULL_HANDLE) {
                    vkDestroyShaderModule(context.device, fragmentModule, nullptr);
                }
                vkDestroyShaderModule(context.device, vertexModule, nullptr);
                throw;
            }

            vkDestroyShaderModule(context.device, fragmentModule, nullptr);
            vkDestroyShaderModule(context.device, vertexModule, nullptr);
        }

        void updateImGui()
        {
            ImGui::Begin("Lab 2 - Camera and Lighting");

            if (ImGui::CollapsingHeader(
                "Camera", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::DragFloat3(
                    "Camera position", glm::value_ptr(cameraPosition), 0.05f);
                ImGui::DragFloat3(
                    "Look at", glm::value_ptr(cameraTarget), 0.05f);
            }

            if (ImGui::CollapsingHeader(
                "Ambient and directional lighting",
                ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::ColorEdit3(
                    "Ambient color", glm::value_ptr(ambientColor));
                ImGui::SliderFloat(
                    "Ambient intensity", &ambientIntensity, 0.0f, 2.0f);

                ImGui::DragFloat3(
                    "Directional direction",
                    glm::value_ptr(directionalDirection), 0.02f);
                ImGui::ColorEdit3(
                    "Directional color", glm::value_ptr(directionalColor));
                ImGui::SliderFloat(
                    "Directional intensity", &directionalIntensity, 0.0f, 5.0f);
            }

            if (ImGui::CollapsingHeader(
                "Material", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::ColorEdit3("Albedo", glm::value_ptr(albedo));
                ImGui::ColorEdit3(
                    "Specular color", glm::value_ptr(specularColor));
                ImGui::SliderFloat("Shininess", &shininess, 1.0f, 256.0f);
            }

            ImGui::End();
        }

        void updateGpuBuffers()
        {
            const VkExtent2D extent = context.swapchain_extent;

            if (extent.width == 0 || extent.height == 0) {
                return;
            }

            const float aspect =
                static_cast<float>(extent.width) /
                static_cast<float>(extent.height);

            glm::vec3 forward = cameraTarget - cameraPosition;

            if (glm::length(forward) < 0.0001f) {
                forward = glm::vec3(0.0f, 0.0f, -1.0f);
            }

            glm::vec3 up{ 0.0f, 1.0f, 0.0f };

            if (std::abs(glm::dot(glm::normalize(forward), up)) > 0.99f) {
                up = glm::vec3(0.0f, 0.0f, 1.0f);
            }

            const glm::mat4 view = glm::lookAt(
                cameraPosition,
                cameraPosition + forward,
                up
            );

            glm::mat4 projection = glm::perspective(
                glm::radians(CAMERA_FOV_DEGREES),
                aspect,
                0.1f,
                100.0f
            );

            projection[1][1] *= -1.0f;

            SceneUBO scene{};
            scene.viewProjection = projection * view;
            scene.cameraPosition = glm::vec4(cameraPosition, 1.0f);
            scene.ambientColor = glm::vec4(ambientColor, ambientIntensity);

            glm::vec3 dir = directionalDirection;
            if (glm::length(dir) < 0.0001f) {
                dir = glm::vec3(0.0f, -1.0f, 0.0f);
            }

            scene.directionalDirection =
                glm::vec4(glm::normalize(dir), 0.0f);
            scene.directionalColorIntensity =
                glm::vec4(directionalColor, directionalIntensity);

            writeBuffer(sceneBuffer, &scene, sizeof(scene));

            ModelUBO model{};
            model.model = glm::mat4(1.0f);
            model.albedo = glm::vec4(albedo, 1.0f);
            model.specularColor = glm::vec4(specularColor, 1.0f);
            model.materialParameters = glm::vec4(shininess, 0.0f, 0.0f, 0.0f);

            writeBuffer(modelBuffer, &model, sizeof(model));
        }

    } // namespace

    bool initialize()
    {
        try {
            static_assert(sizeof(SceneUBO) == 128);
            static_assert(sizeof(ModelUBO) == 112);

            createSphere();
            createDescriptorLayouts();
            createDescriptors();
            createPipeline();

            return true;
        }
        catch (const std::exception& error) {
            std::cerr << "Lab2 initialization failed: "
                << error.what() << '\n';
            shutdown();
            return false;
        }
    }

    void shutdown()
    {
        if (context.device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(context.device);

            if (pipeline != VK_NULL_HANDLE) {
                vkDestroyPipeline(context.device, pipeline, nullptr);
                pipeline = VK_NULL_HANDLE;
            }

            if (pipelineLayout != VK_NULL_HANDLE) {
                vkDestroyPipelineLayout(
                    context.device, pipelineLayout, nullptr);
                pipelineLayout = VK_NULL_HANDLE;
            }

            if (descriptorPool != VK_NULL_HANDLE) {
                vkDestroyDescriptorPool(
                    context.device, descriptorPool, nullptr);
                descriptorPool = VK_NULL_HANDLE;
            }

            if (sceneSetLayout != VK_NULL_HANDLE) {
                vkDestroyDescriptorSetLayout(
                    context.device, sceneSetLayout, nullptr);
                sceneSetLayout = VK_NULL_HANDLE;
            }

            if (modelSetLayout != VK_NULL_HANDLE) {
                vkDestroyDescriptorSetLayout(
                    context.device, modelSetLayout, nullptr);
                modelSetLayout = VK_NULL_HANDLE;
            }
        }

        destroyBuffer(vertexBuffer);
        destroyBuffer(indexBuffer);
        destroyBuffer(sceneBuffer);
        destroyBuffer(modelBuffer);

        sceneSet = VK_NULL_HANDLE;
        modelSet = VK_NULL_HANDLE;
        indexCount = 0;
    }

    void update(double /*time*/)
    {
        updateImGui();
    }

    void render(const graphics::internal::FrameData& fd)
    {
        if (pipeline == VK_NULL_HANDLE ||
            indexCount == 0 ||
            context.swapchain_extent.width == 0 ||
            context.swapchain_extent.height == 0) {
            return;
        }

        updateGpuBuffers();

        VkCommandBuffer commandBuffer = fd.command_buffer;

        VkViewport viewport{
            .x = 0.0f,
            .y = 0.0f,
            .width = static_cast<float>(context.swapchain_extent.width),
            .height = static_cast<float>(context.swapchain_extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f
        };

        VkRect2D scissor{
            .offset = { 0, 0 },
            .extent = context.swapchain_extent
        };

        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

        vkCmdBindPipeline(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipeline
        );

        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(
            commandBuffer, 0, 1, &vertexBuffer.handle, &offset);

        vkCmdBindIndexBuffer(
            commandBuffer, indexBuffer.handle, 0, VK_INDEX_TYPE_UINT32);

        const std::array<VkDescriptorSet, 2> sets = {
            sceneSet, modelSet
        };

        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelineLayout,
            0,
            static_cast<uint32_t>(sets.size()),
            sets.data(),
            0,
            nullptr
        );

        vkCmdDrawIndexed(commandBuffer, indexCount, 1, 0, 0, 0);
    }

    void rotateCamera(float deltaX, float deltaY)
    {
        glm::vec3 offset = cameraTarget - cameraPosition;
        float distance = glm::length(offset);

        if (distance < 0.001f) {
            return;
        }

        glm::vec3 direction = glm::normalize(offset);

        float yaw = std::atan2(direction.z, direction.x);
        float pitch = std::asin(
            std::clamp(direction.y, -1.0f, 1.0f)
        );

        constexpr float sensitivity = 0.005f;

        yaw += deltaX * sensitivity;
        pitch += deltaY * sensitivity;

        constexpr float maxPitch = 1.5f;
        pitch = std::clamp(pitch, -maxPitch, maxPitch);

        glm::vec3 newDirection{
            std::cos(yaw) * std::cos(pitch),
            std::sin(pitch),
            std::sin(yaw) * std::cos(pitch)
        };

        cameraTarget = cameraPosition + newDirection * distance;
    }

    void processInput(
        float deltaTime,
        bool forward,
        bool backward,
        bool left,
        bool right,
        bool up,
        bool down,
        bool fast)
    {
        glm::vec3 viewDirection = cameraTarget - cameraPosition;

        if (glm::length(viewDirection) < 0.001f) {
            return;
        }

        viewDirection = glm::normalize(viewDirection);

        const glm::vec3 worldUp{ 0.0f, 1.0f, 0.0f };

        glm::vec3 horizontalForward{
            viewDirection.x, 0.0f, viewDirection.z
        };

        if (glm::length(horizontalForward) > 0.001f) {
            horizontalForward = glm::normalize(horizontalForward);
        }
        else {
            horizontalForward = { 0.0f, 0.0f, -1.0f };
        }

        const glm::vec3 rightDirection =
            glm::normalize(glm::cross(horizontalForward, worldUp));

        glm::vec3 movement{ 0.0f };

        if (forward)  movement += horizontalForward;
        if (backward) movement -= horizontalForward;
        if (right)    movement += rightDirection;
        if (left)     movement -= rightDirection;
        if (up)       movement += worldUp;
        if (down)     movement -= worldUp;

        if (glm::length(movement) < 0.001f) {
            return;
        }

        movement = glm::normalize(movement);

        const float baseSpeed = 2.5f;
        const float speed = fast ? baseSpeed * 2.5f : baseSpeed;
        const glm::vec3 displacement = movement * speed * deltaTime;

        cameraPosition += displacement;
        cameraTarget += displacement;
    }

} // namespace application