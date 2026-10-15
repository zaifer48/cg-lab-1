#include "application.hpp"
#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#endif
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>

#include <imgui.h>

namespace application {

    namespace {

        // ГЛОБАЛЬНЫЕ ОБЪЕКТЫ

        VkBuffer        g_vertexBuffer = VK_NULL_HANDLE;
        VmaAllocation   g_vertexAllocation = VK_NULL_HANDLE;

        VkBuffer        g_indexBuffer = VK_NULL_HANDLE;
        VmaAllocation   g_indexAllocation = VK_NULL_HANDLE;
        uint32_t        g_indexCount = 0;

        VkBuffer        g_uniformBuffer = VK_NULL_HANDLE;
        VmaAllocation   g_uniformAllocation = VK_NULL_HANDLE;
        void* g_uniformMapped = nullptr;

        VkDescriptorSetLayout g_descriptorSetLayout = VK_NULL_HANDLE;
        VkDescriptorPool      g_descriptorPool = VK_NULL_HANDLE;
        VkDescriptorSet       g_descriptorSet = VK_NULL_HANDLE;

        VkPipelineLayout g_pipelineLayout = VK_NULL_HANDLE;
        VkPipeline       g_pipeline = VK_NULL_HANDLE;

        // НАСТРОЙКИ ВИДА

        struct Settings {
            bool  usePerspective = true;
            float fov = 45.0f;
            float orthoSize = 2.0f;

            glm::vec3 position = { 0.0f, 0.0f, 0.0f };
            glm::vec3 rotation = { 0.0f, 0.0f, 0.0f };  // в градусах
            glm::vec3 scale = { 1.0f, 1.0f, 1.0f };

            bool  animate = false;
            float animSpeed = 1.0f;
            float animRadius = 2.0f;
            float animTime = 0.0f;

            float color[3] = { 1.0f, 1.0f, 1.0f };
        };

        Settings g_settings;

        // ВЕРШИНЫ ОКТАЭДРА

        std::vector<Vertex> makeOctahedronVertices() {
            // Процедурный цвет по позиции: смещаем [-1;1] -> [0;1]
            auto colorFromPos = [](glm::vec3 p) {
                return glm::vec3((p.x + 1.0f) * 0.5f,
                    (p.y + 1.0f) * 0.5f,
                    (p.z + 1.0f) * 0.5f);
                };

            std::vector<glm::vec3> positions = {
                { 0.0f,  1.0f,  0.0f}, // 0 верх
                { 0.0f, -1.0f,  0.0f}, // 1 низ
                { 1.0f,  0.0f,  0.0f}, // 2 право
                {-1.0f,  0.0f,  0.0f}, // 3 лево
                { 0.0f,  0.0f,  1.0f}, // 4 перед
                { 0.0f,  0.0f, -1.0f}, // 5 зад
            };

            std::vector<Vertex> verts;
            verts.reserve(positions.size());
            for (auto& p : positions) {
                verts.push_back({ p, colorFromPos(p) });
            }
            return verts;
        }

        std::vector<uint32_t> makeOctahedronIndices() {
            // 8 треугольников, обход против часовой при взгляде снаружи
            return {
                0, 4, 2,  // верх-перед-право
                0, 2, 5,  // верх-право-зад
                0, 5, 3,  // верх-зад-лево
                0, 3, 4,  // верх-лево-перед
                1, 2, 4,  // низ-право-перед
                1, 5, 2,  // низ-зад-право
                1, 3, 5,  // низ-лево-зад
                1, 4, 3,  // низ-перед-лево
            };
        }

        // ХЕЛПЕРЫ

        std::vector<char> readFile(const std::string& path) {
            std::ifstream f(path, std::ios::ate | std::ios::binary);
            if (!f.is_open()) {
                throw std::runtime_error("Не могу открыть файл: " + path);
            }
            size_t size = static_cast<size_t>(f.tellg());
            std::vector<char> buf(size);
            f.seekg(0);
            f.read(buf.data(), static_cast<std::streamsize>(size));
            return buf;
        }

        VkShaderModule createShaderModule(const std::vector<char>& code) {
            VkShaderModuleCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            info.codeSize = code.size();
            info.pCode = reinterpret_cast<const uint32_t*>(code.data());

            VkShaderModule module = VK_NULL_HANDLE;
            if (vkCreateShaderModule(graphics::internal::context.device, &info, nullptr, &module) != VK_SUCCESS) {
                throw std::runtime_error("Не удалось создать shader module");
            }
            return module;
        }

        void createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
            VkBuffer& outBuffer, VmaAllocation& outAlloc,
            VmaMemoryUsage memUsage,
            VmaAllocationCreateFlags flags = 0)
        {
            VkBufferCreateInfo bi{};
            bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            bi.size = size;
            bi.usage = usage;
            bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

            VmaAllocationCreateInfo ai{};
            ai.usage = memUsage;
            ai.flags = flags;

            if (vmaCreateBuffer(graphics::internal::context.allocator, &bi, &ai,
                &outBuffer, &outAlloc, nullptr) != VK_SUCCESS) {
                throw std::runtime_error("VMA: не удалось создать буфер");
            }
        }

    } // namespace

    // INITIALIZE

    bool initialize() {
        auto& ctx = graphics::internal::context;

        try {
            // 1. Вершины и индексы октаэдра
            auto vertices = makeOctahedronVertices();
            auto indices = makeOctahedronIndices();
            g_indexCount = static_cast<uint32_t>(indices.size());

            VkDeviceSize vbSize = sizeof(Vertex) * vertices.size();
            VkDeviceSize ibSize = sizeof(uint32_t) * indices.size();

            // 2. Vertex buffer (host visible + mapped, чтобы сразу залить данные)
            createBuffer(vbSize,
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                g_vertexBuffer, g_vertexAllocation,
                VMA_MEMORY_USAGE_AUTO,
                VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                VMA_ALLOCATION_CREATE_MAPPED_BIT);

            void* vbMapped = nullptr;
            vmaMapMemory(ctx.allocator, g_vertexAllocation, &vbMapped);
            std::memcpy(vbMapped, vertices.data(), static_cast<size_t>(vbSize));
            vmaUnmapMemory(ctx.allocator, g_vertexAllocation);

            // 3. Index buffer
            createBuffer(ibSize,
                VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                g_indexBuffer, g_indexAllocation,
                VMA_MEMORY_USAGE_AUTO,
                VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                VMA_ALLOCATION_CREATE_MAPPED_BIT);

            void* ibMapped = nullptr;
            vmaMapMemory(ctx.allocator, g_indexAllocation, &ibMapped);
            std::memcpy(ibMapped, indices.data(), static_cast<size_t>(ibSize));
            vmaUnmapMemory(ctx.allocator, g_indexAllocation);

            // 4. Uniform buffer (mapped постоянно)
            createBuffer(sizeof(UniformBufferObject),
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                g_uniformBuffer, g_uniformAllocation,
                VMA_MEMORY_USAGE_AUTO,
                VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                VMA_ALLOCATION_CREATE_MAPPED_BIT);

            VmaAllocationInfo uboInfo{};
            vmaGetAllocationInfo(ctx.allocator, g_uniformAllocation, &uboInfo);
            g_uniformMapped = uboInfo.pMappedData;

            // 5. Descriptor set layout
            VkDescriptorSetLayoutBinding uboBinding{};
            uboBinding.binding = 0;
            uboBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            uboBinding.descriptorCount = 1;
            uboBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

            VkDescriptorSetLayoutCreateInfo dslInfo{};
            dslInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            dslInfo.bindingCount = 1;
            dslInfo.pBindings = &uboBinding;

            if (vkCreateDescriptorSetLayout(ctx.device, &dslInfo, nullptr,
                &g_descriptorSetLayout) != VK_SUCCESS) {
                throw std::runtime_error("Не удалось создать descriptor set layout");
            }

            // 6. Descriptor pool
            VkDescriptorPoolSize poolSize{};
            poolSize.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            poolSize.descriptorCount = 1;

            VkDescriptorPoolCreateInfo poolInfo{};
            poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            poolInfo.poolSizeCount = 1;
            poolInfo.pPoolSizes = &poolSize;
            poolInfo.maxSets = 1;

            if (vkCreateDescriptorPool(ctx.device, &poolInfo, nullptr,
                &g_descriptorPool) != VK_SUCCESS) {
                throw std::runtime_error("Не удалось создать descriptor pool");
            }

            // 7. Аллокация descriptor set
            VkDescriptorSetAllocateInfo dsAlloc{};
            dsAlloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            dsAlloc.descriptorPool = g_descriptorPool;
            dsAlloc.descriptorSetCount = 1;
            dsAlloc.pSetLayouts = &g_descriptorSetLayout;

            if (vkAllocateDescriptorSets(ctx.device, &dsAlloc, &g_descriptorSet) != VK_SUCCESS) {
                throw std::runtime_error("Не удалось выделить descriptor set");
            }

            // 8. Обновляем descriptor set: привязываем uniform buffer
            VkDescriptorBufferInfo bufInfo{};
            bufInfo.buffer = g_uniformBuffer;
            bufInfo.offset = 0;
            bufInfo.range = sizeof(UniformBufferObject);

            VkWriteDescriptorSet write{};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = g_descriptorSet;
            write.dstBinding = 0;
            write.dstArrayElement = 0;
            write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            write.descriptorCount = 1;
            write.pBufferInfo = &bufInfo;

            vkUpdateDescriptorSets(ctx.device, 1, &write, 0, nullptr);

            // 9. Загружаем SPIR-V шейдеры
            std::string shaderDir = SHADERS_DIR;
            auto vertCode = readFile(shaderDir + "shader.vert.spv");
            auto fragCode = readFile(shaderDir + "shader.frag.spv");

            VkShaderModule vertModule = createShaderModule(vertCode);
            VkShaderModule fragModule = createShaderModule(fragCode);

            // 10. Shader stages
            VkPipelineShaderStageCreateInfo vertStage{};
            vertStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            vertStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
            vertStage.module = vertModule;
            vertStage.pName = "main";

            VkPipelineShaderStageCreateInfo fragStage{};
            fragStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            fragStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            fragStage.module = fragModule;
            fragStage.pName = "main";

            VkPipelineShaderStageCreateInfo stages[] = { vertStage, fragStage };

            // 11. Vertex input
            auto bindingDesc = Vertex::getBindingDescription();
            auto attrDescs = Vertex::getAttributeDescriptions();

            VkPipelineVertexInputStateCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
            vi.vertexBindingDescriptionCount = 1;
            vi.pVertexBindingDescriptions = &bindingDesc;
            vi.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrDescs.size());
            vi.pVertexAttributeDescriptions = attrDescs.data();

            // 12. Input assembly
            VkPipelineInputAssemblyStateCreateInfo ia{};
            ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

            // 13. Viewport / scissor (динамические)
            VkPipelineViewportStateCreateInfo vp{};
            vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
            vp.viewportCount = 1;
            vp.scissorCount = 1;

            VkDynamicState dynStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
            VkPipelineDynamicStateCreateInfo dyn{};
            dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
            dyn.dynamicStateCount = 2;
            dyn.pDynamicStates = dynStates;

            // 14. Rasterizer
            VkPipelineRasterizationStateCreateInfo rast{};
            rast.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
            rast.polygonMode = VK_POLYGON_MODE_FILL;
            rast.cullMode = VK_CULL_MODE_NONE;
            rast.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
            rast.lineWidth = 1.0f;

            // 15. Multisample
            VkPipelineMultisampleStateCreateInfo ms{};
            ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
            ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

            // 16. Color blend
            VkPipelineColorBlendAttachmentState cba{};
            cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            cba.blendEnable = VK_FALSE;

            VkPipelineColorBlendStateCreateInfo cb{};
            cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
            cb.attachmentCount = 1;
            cb.pAttachments = &cba;

            // 17. Pipeline layout
            VkPipelineLayoutCreateInfo plInfo{};
            plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
            plInfo.setLayoutCount = 1;
            plInfo.pSetLayouts = &g_descriptorSetLayout;

            if (vkCreatePipelineLayout(ctx.device, &plInfo, nullptr, &g_pipelineLayout) != VK_SUCCESS) {
                throw std::runtime_error("Не удалось создать pipeline layout");
            }

            // 18. Graphics pipeline
            // Depth / stencil state (обязательно, т.к. render pass имеет depth)
            VkPipelineDepthStencilStateCreateInfo ds{};
            ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
            ds.depthTestEnable = VK_TRUE;
            ds.depthWriteEnable = VK_TRUE;
            ds.depthCompareOp = VK_COMPARE_OP_LESS;
            ds.depthBoundsTestEnable = VK_FALSE;
            ds.stencilTestEnable = VK_FALSE;
            VkGraphicsPipelineCreateInfo gp{};
            gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gp.stageCount = 2;
            gp.pStages = stages;
            gp.pVertexInputState = &vi;
            gp.pInputAssemblyState = &ia;
            gp.pViewportState = &vp;
            gp.pRasterizationState = &rast;
            gp.pMultisampleState = &ms;
            gp.pColorBlendState = &cb;
            gp.pDepthStencilState = &ds;
            gp.pDynamicState = &dyn;
            gp.layout = g_pipelineLayout;
            gp.renderPass = ctx.render_pass;
            gp.subpass = 0;

            if (vkCreateGraphicsPipelines(ctx.device, VK_NULL_HANDLE, 1, &gp,
                nullptr, &g_pipeline) != VK_SUCCESS) {
                throw std::runtime_error("Не удалось создать graphics pipeline");
            }

            vkDestroyShaderModule(ctx.device, vertModule, nullptr);
            vkDestroyShaderModule(ctx.device, fragModule, nullptr);

            }
            catch (const std::exception& e) {
#ifdef _WIN32
                MessageBoxA(nullptr, e.what(), "Ошибка initialize()", MB_OK | MB_ICONERROR);
#else
                std::fprintf(stderr, "[initialize error] %s\n", e.what());
#endif
                return false;
            }

        return true;
    }

    // SHUTDOWN

    void shutdown() {
        auto& ctx = graphics::internal::context;
        vkDeviceWaitIdle(ctx.device);

        if (g_pipeline)            vkDestroyPipeline(ctx.device, g_pipeline, nullptr);
        if (g_pipelineLayout)      vkDestroyPipelineLayout(ctx.device, g_pipelineLayout, nullptr);
        if (g_descriptorPool)      vkDestroyDescriptorPool(ctx.device, g_descriptorPool, nullptr);
        if (g_descriptorSetLayout) vkDestroyDescriptorSetLayout(ctx.device, g_descriptorSetLayout, nullptr);

        if (g_uniformBuffer)       vmaDestroyBuffer(ctx.allocator, g_uniformBuffer, g_uniformAllocation);
        if (g_indexBuffer)         vmaDestroyBuffer(ctx.allocator, g_indexBuffer, g_indexAllocation);
        if (g_vertexBuffer)        vmaDestroyBuffer(ctx.allocator, g_vertexBuffer, g_vertexAllocation);
    }

    // UPDATE

    void update(double time) {
        (void)time;

        // ImGui окно настроек
        ImGui::Begin("Octahedron controls");

        ImGui::Checkbox("Perspective projection", &g_settings.usePerspective);
        if (g_settings.usePerspective) {
            ImGui::SliderFloat("FOV", &g_settings.fov, 20.0f, 90.0f, "%.1f deg");
        }
        else {
            ImGui::SliderFloat("Ortho size", &g_settings.orthoSize, 0.5f, 5.0f);
        }

        ImGui::Separator();
        ImGui::Text("Transform");
        ImGui::DragFloat3("Position", &g_settings.position.x, 0.01f);
        ImGui::DragFloat3("Rotation", &g_settings.rotation.x, 1.0f);
        ImGui::DragFloat3("Scale", &g_settings.scale.x, 0.01f, 0.01f, 10.0f);

        ImGui::Separator();
        ImGui::Text("Animation");
        ImGui::Checkbox("Play", &g_settings.animate);
        ImGui::SliderFloat("Speed", &g_settings.animSpeed, 0.0f, 5.0f);
        ImGui::SliderFloat("Radius", &g_settings.animRadius, 0.0f, 5.0f);

        ImGui::Separator();
        ImGui::Text("Color");
        ImGui::ColorEdit3("Tint", g_settings.color);

        ImGui::End();

        // Анимация
        if (g_settings.animate) {
            g_settings.animTime += static_cast<float>(ImGui::GetIO().DeltaTime) * g_settings.animSpeed;
        }

        // Если анимация включена — перезаписываем позицию и доворот
        glm::vec3 pos = g_settings.position;
        float     yaw = glm::radians(g_settings.rotation.y);
        if (g_settings.animate) {
            pos.x = glm::cos(g_settings.animTime) * g_settings.animRadius;
            pos.z = glm::sin(g_settings.animTime) * g_settings.animRadius;
            yaw = g_settings.animTime;
        }

        // Матрицы
        float aspect = static_cast<float>(graphics::internal::context.swapchain_extent.width) /
            static_cast<float>(graphics::internal::context.swapchain_extent.height);

        glm::mat4 model = glm::mat4(1.0f);
        model = glm::translate(model, pos);
        model = glm::rotate(model, yaw, glm::vec3(0.0f, 1.0f, 0.0f));
        model = glm::rotate(model, glm::radians(g_settings.rotation.x), glm::vec3(1.0f, 0.0f, 0.0f));
        model = glm::rotate(model, glm::radians(g_settings.rotation.z), glm::vec3(0.0f, 0.0f, 1.0f));
        model = glm::scale(model, g_settings.scale);

        glm::mat4 view = glm::lookAt(glm::vec3(0.0f, 0.0f, 5.0f),
            glm::vec3(0.0f, 0.0f, 0.0f),
            glm::vec3(0.0f, 1.0f, 0.0f));

        glm::mat4 proj;
        if (g_settings.usePerspective) {
            proj = glm::perspective(glm::radians(g_settings.fov), aspect, 0.1f, 100.0f);
        }
        else {
            float s = g_settings.orthoSize;
            proj = glm::ortho(-s * aspect, s * aspect, -s, s, 0.1f, 100.0f);
        }

        // Vulkan: Y в NDC смотрит вниз, GLM — вверх. Флипаем.
        proj[1][1] *= -1.0f;

        UniformBufferObject ubo{};
        ubo.mvp = proj * view * model;
        ubo.userColor = glm::vec4(g_settings.color[0], g_settings.color[1], g_settings.color[2], 1.0f);

        std::memcpy(g_uniformMapped, &ubo, sizeof(ubo));
    }

    // RENDER

    void render(const graphics::internal::FrameData& fd) {
        VkCommandBuffer cmd = fd.command_buffer;
        VkExtent2D extent = graphics::internal::context.swapchain_extent;

        // 1. Сбрасываем и начинаем запись в командный буфер
        vkResetCommandBuffer(cmd, 0);

        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &beginInfo);

        // 2. Начинаем render pass
        VkClearValue clearValues[2]{};
        clearValues[0].color = { {0.05f, 0.05f, 0.08f, 1.0f} }; // фон
        clearValues[1].depthStencil = { 1.0f, 0 };

        VkRenderPassBeginInfo rp{};
        rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rp.renderPass = graphics::internal::context.render_pass;
        rp.framebuffer = fd.framebuffer;
        rp.renderArea.offset = { 0, 0 };
        rp.renderArea.extent = extent;
        rp.clearValueCount = 2;
        rp.pClearValues = clearValues;

        vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

        // 3. Динамические состояния
        VkViewport viewport{};
        viewport.x = 0.0f;
        viewport.y = 0.0f;
        viewport.width = static_cast<float>(extent.width);
        viewport.height = static_cast<float>(extent.height);
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &viewport);

        VkRect2D scissor{};
        scissor.offset = { 0, 0 };
        scissor.extent = extent;
        vkCmdSetScissor(cmd, 0, 1, &scissor);

        // 4. Рисуем октаэдр
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pipeline);

        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
            g_pipelineLayout, 0, 1, &g_descriptorSet,
            0, nullptr);

        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &g_vertexBuffer, &offset);
        vkCmdBindIndexBuffer(cmd, g_indexBuffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, g_indexCount, 1, 0, 0, 0);

        // 5. Завершаем render pass и командный буфер
        vkCmdEndRenderPass(cmd);
        vkEndCommandBuffer(cmd);
    }

} // namespace application