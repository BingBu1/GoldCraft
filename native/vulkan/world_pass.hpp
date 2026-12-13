#pragma once

#include "world_mesh.hpp"

#include <vulkan/vulkan_raii.hpp>

namespace goldcraft::vulkan {

class Buffer {
    vk::raii::DeviceMemory memory_{nullptr};
    vk::raii::Buffer buffer_{nullptr};

public:
    Buffer(const vk::raii::Device&, const vk::PhysicalDeviceMemoryProperties&, vk::DeviceSize,
           vk::BufferUsageFlags, vk::MemoryPropertyFlags);
    vk::Buffer handle() const { return *buffer_; }
    const vk::raii::DeviceMemory& memory() const { return memory_; }
};

std::uint32_t memory_type(const vk::PhysicalDeviceMemoryProperties&, std::uint32_t mask,
                          vk::MemoryPropertyFlags);

// The caller owns command submission, render targets and frame synchronization.
class WorldPass {
    struct Texture {
        vk::raii::DeviceMemory memory{nullptr};
        vk::raii::Image image{nullptr};
        vk::raii::ImageView view{nullptr};

        Texture(const vk::raii::Device&, const vk::PhysicalDeviceMemoryProperties&, const AtlasImage&);
        void upload(const vk::raii::CommandBuffer&, vk::Buffer, vk::DeviceSize, const AtlasImage&) const;
    };

    vk::DeviceSize index_offset_;
    std::uint32_t index_count_;
    Buffer geometry_;
    Texture material_, light_;
    vk::raii::Sampler sampler_;
    vk::raii::DescriptorSetLayout descriptor_layout_{nullptr};
    vk::raii::DescriptorPool descriptor_pool_{nullptr};
    vk::raii::DescriptorSet descriptor_{nullptr};
    vk::raii::PipelineLayout layout_;
    vk::raii::Pipeline pipeline_{nullptr};

public:
    WorldPass(const vk::raii::Device&, const vk::PhysicalDeviceMemoryProperties&,
              vk::Format color, vk::Format depth, const WorldMesh&,
              std::span<const std::uint32_t> vertex_spirv, std::span<const std::uint32_t> fragment_spirv);
    // Retain the returned staging buffer until the upload submission completes.
    [[nodiscard]] Buffer upload(const vk::raii::Device&, const vk::PhysicalDeviceMemoryProperties&,
                                const vk::raii::CommandBuffer&, const WorldMesh&) const;
    void draw(const vk::raii::CommandBuffer&, vk::Extent2D,
              const std::array<float, 16>& clip_from_world) const;
};

}
