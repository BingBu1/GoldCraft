#include "world_pass.hpp"

#include <cstring>
#include <stdexcept>

namespace goldcraft::vulkan {

std::uint32_t memory_type(const vk::PhysicalDeviceMemoryProperties& properties,
                          std::uint32_t mask, vk::MemoryPropertyFlags flags) {
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        if ((mask & (1u << i)) && (properties.memoryTypes[i].propertyFlags & flags) == flags)
            return i;
    }
    throw std::runtime_error("required Vulkan memory type unavailable");
}

Buffer::Buffer(const vk::raii::Device& device, const vk::PhysicalDeviceMemoryProperties& properties,
               vk::DeviceSize bytes, vk::BufferUsageFlags usage, vk::MemoryPropertyFlags flags)
    : buffer_(device, vk::BufferCreateInfo({}, bytes, usage, vk::SharingMode::eExclusive)) {
    const auto req = buffer_.getMemoryRequirements();
    memory_ = device.allocateMemory(vk::MemoryAllocateInfo(req.size, memory_type(properties, req.memoryTypeBits, flags)));
    buffer_.bindMemory(*memory_, 0);
}

WorldPass::WorldPass(const vk::raii::Device& device, const vk::PhysicalDeviceMemoryProperties& properties,
                     vk::Format color, vk::Format depth, const WorldMesh& mesh,
                     std::span<const std::uint32_t> vertex_spirv, std::span<const std::uint32_t> fragment_spirv)
    : index_offset_(vk::DeviceSize(mesh.vertices.size()) * sizeof(WorldVertex)),
      index_count_(static_cast<std::uint32_t>(mesh.indices.size())),
      geometry_(device, properties, index_offset_ + vk::DeviceSize(index_count_) * sizeof(std::uint32_t),
                vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eVertexBuffer
                    | vk::BufferUsageFlagBits::eIndexBuffer, vk::MemoryPropertyFlagBits::eDeviceLocal),
      layout_(nullptr) {
    const vk::PushConstantRange camera(vk::ShaderStageFlagBits::eVertex, 0, sizeof(float) * 16);
    layout_ = device.createPipelineLayout(vk::PipelineLayoutCreateInfo().setPushConstantRanges(camera));
    const auto vertex = device.createShaderModule(vk::ShaderModuleCreateInfo({}, vertex_spirv.size_bytes(), vertex_spirv.data()));
    const auto fragment = device.createShaderModule(vk::ShaderModuleCreateInfo({}, fragment_spirv.size_bytes(), fragment_spirv.data()));
    const std::array shaders{
        vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eVertex, *vertex, "main"),
        vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eFragment, *fragment, "main"),
    };
    const vk::VertexInputBindingDescription binding(0, sizeof(WorldVertex), vk::VertexInputRate::eVertex);
    const std::array attributes{
        vk::VertexInputAttributeDescription(0, 0, vk::Format::eR32G32B32Sfloat, offsetof(WorldVertex, position)),
        vk::VertexInputAttributeDescription(1, 0, vk::Format::eR8G8B8A8Unorm, offsetof(WorldVertex, color)),
    };
    const auto input = vk::PipelineVertexInputStateCreateInfo().setVertexBindingDescriptions(binding)
        .setVertexAttributeDescriptions(attributes);
    const auto assembly = vk::PipelineInputAssemblyStateCreateInfo({}, vk::PrimitiveTopology::eTriangleList);
    const auto viewport = vk::PipelineViewportStateCreateInfo().setViewportCount(1).setScissorCount(1);
    const auto raster = vk::PipelineRasterizationStateCreateInfo().setPolygonMode(vk::PolygonMode::eFill)
        .setCullMode(vk::CullModeFlagBits::eBack).setFrontFace(vk::FrontFace::eCounterClockwise).setLineWidth(1);
    const auto samples = vk::PipelineMultisampleStateCreateInfo({}, vk::SampleCountFlagBits::e1);
    const auto z = vk::PipelineDepthStencilStateCreateInfo().setDepthTestEnable(true).setDepthWriteEnable(true)
        .setDepthCompareOp(vk::CompareOp::eLess);
    const auto attachment = vk::PipelineColorBlendAttachmentState().setColorWriteMask(
        vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
        vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
    const auto blend = vk::PipelineColorBlendStateCreateInfo().setAttachments(attachment);
    const std::array dynamic_states{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const auto dynamic = vk::PipelineDynamicStateCreateInfo().setDynamicStates(dynamic_states);
    const auto rendering = vk::PipelineRenderingCreateInfo().setColorAttachmentFormats(color).setDepthAttachmentFormat(depth);
    pipeline_ = device.createGraphicsPipeline(nullptr, vk::GraphicsPipelineCreateInfo().setPNext(&rendering)
        .setStages(shaders).setPVertexInputState(&input).setPInputAssemblyState(&assembly)
        .setPViewportState(&viewport).setPRasterizationState(&raster).setPMultisampleState(&samples)
        .setPDepthStencilState(&z).setPColorBlendState(&blend).setPDynamicState(&dynamic).setLayout(*layout_));
}

Buffer WorldPass::upload(const vk::raii::Device& device, const vk::PhysicalDeviceMemoryProperties& properties,
                         const vk::raii::CommandBuffer& cmd, const WorldMesh& mesh) const {
    if (mesh.vertices.size() != index_offset_ / sizeof(WorldVertex) || mesh.indices.size() != index_count_)
        throw std::runtime_error("geometry size changed after allocation");
    const vk::DeviceSize index_bytes = vk::DeviceSize(index_count_) * sizeof(std::uint32_t);
    const vk::DeviceSize bytes = index_offset_ + index_bytes;
    Buffer staging(device, properties, bytes, vk::BufferUsageFlagBits::eTransferSrc,
                   vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    auto* mapped = static_cast<std::byte*>(staging.memory().mapMemory(0, bytes));
    std::memcpy(mapped, mesh.vertices.data(), static_cast<std::size_t>(index_offset_));
    std::memcpy(mapped + index_offset_, mesh.indices.data(), static_cast<std::size_t>(index_bytes));
    staging.memory().unmapMemory();
    cmd.copyBuffer(staging.handle(), geometry_.handle(), vk::BufferCopy(0, 0, bytes));
    const vk::BufferMemoryBarrier ready(vk::AccessFlagBits::eTransferWrite,
        vk::AccessFlagBits::eVertexAttributeRead | vk::AccessFlagBits::eIndexRead,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, geometry_.handle(), 0, bytes);
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eVertexInput,
                        {}, {}, ready, {});
    return staging;
}

void WorldPass::draw(const vk::raii::CommandBuffer& cmd, vk::Extent2D extent,
                     const std::array<float, 16>& clip_from_world) const {
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, *pipeline_);
    cmd.setViewport(0, vk::Viewport(0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1));
    cmd.setScissor(0, vk::Rect2D({}, extent));
    cmd.pushConstants<float>(*layout_, vk::ShaderStageFlagBits::eVertex, 0, clip_from_world);
    cmd.bindVertexBuffers(0, geometry_.handle(), vk::DeviceSize(0));
    cmd.bindIndexBuffer(geometry_.handle(), index_offset_, vk::IndexType::eUint32);
    cmd.drawIndexed(index_count_, 1, 0, 0, 0);
}

}
