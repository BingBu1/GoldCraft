#include "window_presenter.hpp"

#include <algorithm>
#include <stdexcept>

namespace goldcraft::vulkan {
namespace {

constexpr auto color_range = vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
constexpr auto depth_range = vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1);
constexpr auto color_stage = vk::PipelineStageFlagBits::eColorAttachmentOutput;
constexpr auto depth_stages =
    vk::PipelineStageFlagBits::eEarlyFragmentTests | vk::PipelineStageFlagBits::eLateFragmentTests;
constexpr std::size_t frames_in_flight = 2;

vk::ImageMemoryBarrier transition(vk::Image image, vk::ImageSubresourceRange range,
    vk::ImageLayout before, vk::ImageLayout after, vk::AccessFlags source, vk::AccessFlags target) {
    return {source, target, before, after, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, range};
}

struct Frame {
    vk::raii::DeviceMemory depth_memory{nullptr};
    vk::raii::Image depth{nullptr};
    vk::raii::ImageView depth_view{nullptr};
    vk::raii::Semaphore acquired;
    vk::raii::Fence done;
    vk::raii::CommandBuffer commands;

    Frame(const vk::raii::Device& device, const vk::PhysicalDeviceMemoryProperties& memory,
          vk::CommandPool pool, vk::Format depth_format, vk::Extent2D extent)
        : depth(device, vk::ImageCreateInfo({}, vk::ImageType::e2D, depth_format,
              vk::Extent3D(extent.width, extent.height, 1), 1, 1, vk::SampleCountFlagBits::e1,
              vk::ImageTiling::eOptimal, vk::ImageUsageFlagBits::eDepthStencilAttachment,
              vk::SharingMode::eExclusive)),
          acquired(device.createSemaphore({})), done(device.createFence({vk::FenceCreateFlagBits::eSignaled})),
          commands(std::move(device.allocateCommandBuffers({pool, vk::CommandBufferLevel::ePrimary, 1}).front())) {
        const auto req = depth.getMemoryRequirements();
        depth_memory = device.allocateMemory({req.size,
            memory_type(memory, req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal)});
        depth.bindMemory(*depth_memory, 0);
        depth_view = device.createImageView(vk::ImageViewCreateInfo({}, *depth, vk::ImageViewType::e2D,
                                                                  depth_format, {}, depth_range));
    }
};

struct PresentImage {
    vk::Image image;
    vk::raii::ImageView view;
    // This semaphore is reused when the swapchain reacquires the same image.
    vk::raii::Semaphore ready;

    PresentImage(const vk::raii::Device& device, vk::Image target, vk::Format format)
        : image(target), view(device, vk::ImageViewCreateInfo({}, target, vk::ImageViewType::e2D,
                                                            format, {}, color_range)),
          ready(device.createSemaphore({})) {}
};

}

struct WindowPresenter::State {
    vk::Extent2D extent;
    vk::raii::SwapchainKHR swapchain;
    vk::raii::CommandPool pool;
    std::vector<PresentImage> images;
    std::vector<Frame> frames;
    std::size_t next_frame = 0;

    State(const vk::raii::Device& device, const vk::PhysicalDeviceMemoryProperties& memory,
          const vk::SwapchainCreateInfoKHR& info, std::uint32_t family, vk::Format depth_format)
        : extent(info.imageExtent), swapchain(device, info),
          pool(device.createCommandPool(vk::CommandPoolCreateInfo(vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
                                                                 family))) {
        auto swap_images = swapchain.getImages();
        images.reserve(swap_images.size());
        for (auto image : swap_images) images.emplace_back(device, image, info.imageFormat);
        frames.reserve(frames_in_flight);
        for (std::size_t i = 0; i < frames_in_flight; ++i)
            frames.emplace_back(device, memory, *pool, depth_format, extent);
    }
};

WindowPresenter::WindowPresenter(const vk::raii::PhysicalDevice& adapter, const vk::raii::Device& device,
    const vk::raii::Queue& queue, std::uint32_t family, vk::SurfaceKHR surface,
    vk::SurfaceFormatKHR format, vk::Format depth_format)
    : adapter_(adapter), device_(device), queue_(queue), family_(family), surface_(surface),
      format_(format), depth_format_(depth_format) {
    if (!adapter_.getSurfaceSupportKHR(family_, surface_))
        throw std::runtime_error("Vulkan queue cannot present to the game window");
}

WindowPresenter::~WindowPresenter() {
    try { drain(); } catch (const vk::DeviceLostError&) {}
}

void WindowPresenter::drain() {
    if (state_) queue_.waitIdle();
}

WindowPresenter::Result WindowPresenter::present(const WorldPass& world,
    const std::array<float, 16>& clip_from_world, vk::Extent2D window_size) {
    if (!window_size.width || !window_size.height) return Result::unavailable;
    if (recreate_ || state_->extent != window_size) {
        const auto caps = adapter_.getSurfaceCapabilitiesKHR(surface_);
        auto extent = caps.currentExtent;
        if (extent.width == UINT32_MAX) {
            extent.width = std::clamp(window_size.width, caps.minImageExtent.width, caps.maxImageExtent.width);
            extent.height = std::clamp(window_size.height, caps.minImageExtent.height, caps.maxImageExtent.height);
        }
        if (!extent.width || !extent.height) return Result::unavailable;
        if (!(caps.supportedUsageFlags & vk::ImageUsageFlagBits::eColorAttachment) ||
            !(caps.supportedCompositeAlpha & vk::CompositeAlphaFlagBitsKHR::eOpaque))
            throw std::runtime_error("unsupported game window swapchain capabilities");
        if (recreate_ || state_->extent != extent) {
            drain();
            const auto old = state_ ? *state_->swapchain : vk::SwapchainKHR{};
            const auto count = caps.maxImageCount && caps.minImageCount >= caps.maxImageCount
                ? caps.minImageCount : caps.minImageCount + 1;
            const auto info = vk::SwapchainCreateInfoKHR({}, surface_, count, format_.format, format_.colorSpace,
                extent, 1, vk::ImageUsageFlagBits::eColorAttachment, vk::SharingMode::eExclusive, {},
                caps.currentTransform, vk::CompositeAlphaFlagBitsKHR::eOpaque, vk::PresentModeKHR::eFifo, true, old);
            recreate_ = true;
            try {
                state_ = std::make_unique<State>(device_, adapter_.getMemoryProperties(), info, family_, depth_format_);
            } catch (...) {
                // A successful vkCreateSwapchainKHR retires oldSwapchain even if later allocation fails.
                state_.reset();
                throw;
            }
            recreate_ = false;
        }
    }

    auto& state = *state_;
    auto& frame = state.frames[state.next_frame];
    if (device_.waitForFences(*frame.done, true, UINT64_MAX) != vk::Result::eSuccess)
        throw std::runtime_error("Vulkan frame fence did not signal");
    std::uint32_t index;
    try {
        const auto [result, acquired] = state.swapchain.acquireNextImage(UINT64_MAX, *frame.acquired);
        recreate_ = result == vk::Result::eSuboptimalKHR;
        index = acquired;
    } catch (const vk::OutOfDateKHRError&) {
        recreate_ = true;
        return Result::unavailable;
    }
    const auto& image = state.images[index];
    const auto& commands = frame.commands;
    commands.reset();
    commands.begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
    const auto color_ready = transition(image.image, color_range, vk::ImageLayout::eUndefined,
        vk::ImageLayout::eColorAttachmentOptimal, {}, vk::AccessFlagBits::eColorAttachmentWrite);
    const auto depth_ready = transition(*frame.depth, depth_range, vk::ImageLayout::eUndefined,
        vk::ImageLayout::eDepthStencilAttachmentOptimal, {},
        vk::AccessFlagBits::eDepthStencilAttachmentRead | vk::AccessFlagBits::eDepthStencilAttachmentWrite);
    commands.pipelineBarrier(color_stage, color_stage, {}, {}, {}, color_ready);
    commands.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, depth_stages, {}, {}, {}, depth_ready);
    const auto color = vk::RenderingAttachmentInfo().setImageView(*image.view)
        .setImageLayout(vk::ImageLayout::eColorAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear)
        .setStoreOp(vk::AttachmentStoreOp::eStore).setClearValue(vk::ClearColorValue(0.0f, 0.0f, 0.0f, 1.0f));
    const auto depth = vk::RenderingAttachmentInfo().setImageView(*frame.depth_view)
        .setImageLayout(vk::ImageLayout::eDepthStencilAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear)
        .setStoreOp(vk::AttachmentStoreOp::eDontCare).setClearValue(vk::ClearDepthStencilValue(1, 0));
    commands.beginRendering(vk::RenderingInfo().setRenderArea(vk::Rect2D({}, state.extent)).setLayerCount(1)
        .setColorAttachments(color).setPDepthAttachment(&depth));
    world.draw(commands, state.extent, clip_from_world);
    commands.endRendering();
    const auto color_done = transition(image.image, color_range, vk::ImageLayout::eColorAttachmentOptimal,
        vk::ImageLayout::ePresentSrcKHR, vk::AccessFlagBits::eColorAttachmentWrite, {});
    commands.pipelineBarrier(color_stage, vk::PipelineStageFlagBits::eBottomOfPipe, {}, {}, {}, color_done);
    commands.end();
    const vk::PipelineStageFlags wait_stage = color_stage;
    device_.resetFences(*frame.done);
    queue_.submit(vk::SubmitInfo().setCommandBuffers(*commands).setWaitSemaphores(*frame.acquired)
                    .setWaitDstStageMask(wait_stage).setSignalSemaphores(*image.ready), *frame.done);
    state.next_frame = (state.next_frame + 1) % state.frames.size();
    try {
        const auto result = queue_.presentKHR(vk::PresentInfoKHR().setWaitSemaphores(*image.ready)
            .setSwapchains(*state.swapchain).setImageIndices(index));
        recreate_ = recreate_ || result == vk::Result::eSuboptimalKHR;
        return Result::presented;
    } catch (const vk::OutOfDateKHRError&) {
        recreate_ = true;
        return Result::unavailable;
    }
}

}
