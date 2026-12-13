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

WorldPass::Texture::Texture(const vk::raii::Device& device, const vk::PhysicalDeviceMemoryProperties& properties,
                            const AtlasImage& source) {
    constexpr auto format = vk::Format::eR8G8B8A8Unorm;
    const auto levels = static_cast<std::uint32_t>(source.levels.size());
    image = device.createImage(vk::ImageCreateInfo({}, vk::ImageType::e2D, format,
        vk::Extent3D(source.width, source.height, 1), levels, 1, vk::SampleCountFlagBits::e1,
        vk::ImageTiling::eOptimal, vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst,
        vk::SharingMode::eExclusive));
    const auto req = image.getMemoryRequirements();
    memory = device.allocateMemory({req.size,
        memory_type(properties, req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal)});
    image.bindMemory(*memory, 0);
    view = device.createImageView(vk::ImageViewCreateInfo({}, *image, vk::ImageViewType::e2D, format, {},
        vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, levels, 0, 1)));
}

void WorldPass::Texture::upload(const vk::raii::CommandBuffer& cmd, vk::Buffer staging,
                                vk::DeviceSize offset, const AtlasImage& source) const {
    const auto levels = static_cast<std::uint32_t>(source.levels.size());
    const auto aspect = vk::ImageAspectFlagBits::eColor;
    const vk::ImageSubresourceRange range(aspect, 0, levels, 0, 1);
    const auto begin = vk::ImageMemoryBarrier({}, vk::AccessFlagBits::eTransferWrite,
        vk::ImageLayout::eUndefined, vk::ImageLayout::eTransferDstOptimal,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, *image, range);
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, vk::PipelineStageFlagBits::eTransfer,
                        {}, {}, {}, begin);
    std::vector<vk::BufferImageCopy> regions;
    regions.reserve(levels);
    for (std::uint32_t i = 0; i < levels; ++i) {
        regions.emplace_back(offset, 0, 0, vk::ImageSubresourceLayers(aspect, i, 0, 1), vk::Offset3D{},
                             vk::Extent3D(source.width >> i, source.height >> i, 1));
        offset += source.levels[i].size();
    }
    cmd.copyBufferToImage(staging, *image, vk::ImageLayout::eTransferDstOptimal, regions);
    const auto ready = vk::ImageMemoryBarrier(vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eShaderRead,
        vk::ImageLayout::eTransferDstOptimal, vk::ImageLayout::eShaderReadOnlyOptimal,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, *image, range);
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eFragmentShader,
                        {}, {}, {}, ready);
}

WorldPass::WorldPass(const vk::raii::Device& device, const vk::PhysicalDeviceMemoryProperties& properties,
                     vk::Format color, vk::Format depth, const WorldMesh& mesh,
                     std::span<const std::uint32_t> vertex_spirv, std::span<const std::uint32_t> fragment_spirv)
    : index_offset_(vk::DeviceSize(mesh.vertices.size()) * sizeof(WorldVertex)),
      index_count_(static_cast<std::uint32_t>(mesh.indices.size())),
      geometry_(device, properties, index_offset_ + vk::DeviceSize(index_count_) * sizeof(std::uint32_t),
                vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eVertexBuffer
                    | vk::BufferUsageFlagBits::eIndexBuffer, vk::MemoryPropertyFlagBits::eDeviceLocal),
      material_(device, properties, mesh.material), light_(device, properties, mesh.light),
      sampler_(device, vk::SamplerCreateInfo().setMinFilter(vk::Filter::eLinear).setMagFilter(vk::Filter::eLinear)
          .setMipmapMode(vk::SamplerMipmapMode::eLinear).setMaxLod(3)
          .setAddressModeU(vk::SamplerAddressMode::eClampToEdge).setAddressModeV(vk::SamplerAddressMode::eClampToEdge)),
      layout_(nullptr) {
    constexpr auto sampled = vk::DescriptorType::eCombinedImageSampler;
    std::array bindings{
        vk::DescriptorSetLayoutBinding(0, sampled, 1, vk::ShaderStageFlagBits::eFragment),
        vk::DescriptorSetLayoutBinding(1, sampled, 1, vk::ShaderStageFlagBits::eFragment),
    };
    descriptor_layout_ = device.createDescriptorSetLayout(vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));
    const auto size = vk::DescriptorPoolSize(sampled, 2);
    descriptor_pool_ = device.createDescriptorPool(vk::DescriptorPoolCreateInfo()
        .setFlags(vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet).setMaxSets(1).setPoolSizes(size));
    auto sets = device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo().setDescriptorPool(*descriptor_pool_)
        .setSetLayouts(*descriptor_layout_));
    descriptor_ = std::move(sets.front());
    const std::array images{
        vk::DescriptorImageInfo(*sampler_, *material_.view, vk::ImageLayout::eShaderReadOnlyOptimal),
        vk::DescriptorImageInfo(*sampler_, *light_.view, vk::ImageLayout::eShaderReadOnlyOptimal),
    };
    const std::array writes{
        vk::WriteDescriptorSet(*descriptor_, 0, 0, 1, sampled, &images[0]),
        vk::WriteDescriptorSet(*descriptor_, 1, 0, 1, sampled, &images[1]),
    };
    device.updateDescriptorSets(writes, {});
    const vk::PushConstantRange camera(vk::ShaderStageFlagBits::eVertex, 0, sizeof(float) * 16);
    layout_ = device.createPipelineLayout(vk::PipelineLayoutCreateInfo().setPushConstantRanges(camera)
        .setSetLayouts(*descriptor_layout_));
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
        vk::VertexInputAttributeDescription(2, 0, vk::Format::eR32G32Sfloat, offsetof(WorldVertex, base_uv)),
        vk::VertexInputAttributeDescription(3, 0, vk::Format::eR32G32B32A32Sfloat, offsetof(WorldVertex, base_rect)),
        vk::VertexInputAttributeDescription(4, 0, vk::Format::eR32G32Sfloat, offsetof(WorldVertex, light_uv)),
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
    const auto atlas_bytes = [](const auto& atlas) {
        vk::DeviceSize result = 0;
        for (const auto& level : atlas.levels) result += level.size();
        return result;
    };
    const auto light_offset = bytes + atlas_bytes(mesh.material);
    const auto total = light_offset + atlas_bytes(mesh.light);
    Buffer staging(device, properties, total, vk::BufferUsageFlagBits::eTransferSrc,
                   vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    auto* mapped = static_cast<std::byte*>(staging.memory().mapMemory(0, total));
    std::memcpy(mapped, mesh.vertices.data(), static_cast<std::size_t>(index_offset_));
    std::memcpy(mapped + index_offset_, mesh.indices.data(), static_cast<std::size_t>(index_bytes));
    auto* dest = mapped + bytes;
    for (const auto* atlas : {&mesh.material, &mesh.light}) {
        for (const auto& level : atlas->levels) {
            std::memcpy(dest, level.data(), level.size());
            dest += level.size();
        }
    }
    staging.memory().unmapMemory();
    cmd.copyBuffer(staging.handle(), geometry_.handle(), vk::BufferCopy(0, 0, bytes));
    const vk::BufferMemoryBarrier ready(vk::AccessFlagBits::eTransferWrite,
        vk::AccessFlagBits::eVertexAttributeRead | vk::AccessFlagBits::eIndexRead,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, geometry_.handle(), 0, bytes);
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eVertexInput,
                        {}, {}, ready, {});
    material_.upload(cmd, staging.handle(), bytes, mesh.material);
    light_.upload(cmd, staging.handle(), light_offset, mesh.light);
    return staging;
}

void WorldPass::draw(const vk::raii::CommandBuffer& cmd, vk::Extent2D extent,
                     const std::array<float, 16>& clip_from_world) const {
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, *pipeline_);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *layout_, 0, *descriptor_, {});
    cmd.setViewport(0, vk::Viewport(0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1));
    cmd.setScissor(0, vk::Rect2D({}, extent));
    cmd.pushConstants<float>(*layout_, vk::ShaderStageFlagBits::eVertex, 0, clip_from_world);
    cmd.bindVertexBuffers(0, geometry_.handle(), vk::DeviceSize(0));
    cmd.bindIndexBuffer(geometry_.handle(), index_offset_, vk::IndexType::eUint32);
    cmd.drawIndexed(index_count_, 1, 0, 0, 0);
}

}
