#pragma once

#include "graphics_internal.hpp"

#include <array>
#include <cstddef>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <vector>

namespace application {

    struct Vertex {
        glm::vec3 pos;
        glm::vec3 color;

        static VkVertexInputBindingDescription getBindingDescription() {
            VkVertexInputBindingDescription b{};
            b.binding = 0;
            b.stride = sizeof(Vertex);
            b.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
            return b;
        }

        static std::array<VkVertexInputAttributeDescription, 2> getAttributeDescriptions() {
            std::array<VkVertexInputAttributeDescription, 2> a{};
            a[0].binding = 0;
            a[0].location = 0;
            a[0].format = VK_FORMAT_R32G32B32_SFLOAT;
            a[0].offset = offsetof(Vertex, pos);
            a[1].binding = 0;
            a[1].location = 1;
            a[1].format = VK_FORMAT_R32G32B32_SFLOAT;
            a[1].offset = offsetof(Vertex, color);
            return a;
        }
    };

    struct UniformBufferObject {
        glm::mat4 mvp;
        glm::vec4 userColor;
    };

    bool initialize();
    void shutdown();

    void update(double time);
    void render(const graphics::internal::FrameData& fd);

} // namespace application