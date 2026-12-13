#include "native/vulkan/world_pass.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <numbers>
#include <optional>
#include <stdexcept>

namespace {
using namespace goldcraft::vulkan;
constexpr vk::Extent2D extent(1280, 720);
constexpr std::uint32_t draws = 96;
constexpr auto depth_format = vk::Format::eD32Sfloat;
constexpr auto color_aspect = vk::ImageAspectFlagBits::eColor;
constexpr auto depth_aspect = vk::ImageAspectFlagBits::eDepth;

template<class T>
std::vector<T> read_file(const char* path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size > 256 * 1024 * 1024 || size % sizeof(T))
        throw std::runtime_error("invalid input file size");
    std::vector<T> result(static_cast<std::size_t>(size) / sizeof(T));
    if (!file.seekg(0).read(reinterpret_cast<char*>(result.data()), size))
        throw std::runtime_error("unable to read input file");
    return result;
}

struct Target {
    vk::raii::DeviceMemory memory{nullptr};
    vk::raii::Image image{nullptr};
    vk::raii::ImageView view{nullptr};

    Target(const vk::raii::Device& device, const vk::PhysicalDeviceMemoryProperties& properties,
           vk::Format format, vk::ImageUsageFlags usage, vk::ImageAspectFlags aspect)
        : image(device, vk::ImageCreateInfo({}, vk::ImageType::e2D, format,
              vk::Extent3D(extent.width, extent.height, 1), 1, 1, vk::SampleCountFlagBits::e1,
              vk::ImageTiling::eOptimal, usage, vk::SharingMode::eExclusive)) {
        const auto req = image.getMemoryRequirements();
        memory = device.allocateMemory({req.size,
            memory_type(properties, req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal)});
        image.bindMemory(*memory, 0);
        view = device.createImageView(vk::ImageViewCreateInfo({}, *image, vk::ImageViewType::e2D, format, {},
                                                            vk::ImageSubresourceRange(aspect, 0, 1, 0, 1)));
    }
};

vk::ImageMemoryBarrier barrier(const Target& target, vk::ImageAspectFlags aspect,
    vk::ImageLayout before, vk::ImageLayout after, vk::AccessFlags from, vk::AccessFlags to) {
    return {from, to, before, after, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
            *target.image, vk::ImageSubresourceRange(aspect, 0, 1, 0, 1)};
}

std::array<float, 16> view_from_above(const WorldMesh& mesh) {
    const auto dx = mesh.maxs[0] - mesh.mins[0];
    const auto dy = mesh.maxs[1] - mesh.mins[1];
    const auto dz = mesh.maxs[2] - mesh.mins[2];
    if (dx <= 0 || dy <= 0 || dz <= 0)
        throw std::runtime_error("empty world volume");
    const auto scale = 1.9f / std::max(dy, dx * extent.height / extent.width);
    const auto sx = scale * extent.height / extent.width;
    const auto sy = -scale;
    const auto sz = -0.9f / dz;
    return {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, sz, 0,
            -sx * (mesh.mins[0] + mesh.maxs[0]) / 2,
            -sy * (mesh.mins[1] + mesh.maxs[1]) / 2, 0.05f - sz * mesh.maxs[2], 1};
}

struct Camera {
    std::array<float, 3> eye;
    float yaw;

    std::array<float, 16> projection() const {
        const auto radians = yaw * (std::numbers::pi_v<float> / 180);
        const auto x = std::cos(radians);
        const auto y = std::sin(radians);
        const auto position = x * eye[0] + y * eye[1];
        constexpr auto aspect = static_cast<float>(extent.width) / extent.height;
        constexpr float near_plane = 4, far_plane = 16384;
        constexpr float depth = far_plane / (far_plane - near_plane);
        return {y, 0, depth * x, x, -x, 0, depth * y, y, 0, -aspect, 0, 0,
                -y * eye[0] + x * eye[1], aspect * eye[2], -depth * (position + near_plane), -position};
    }
};

float parse_coordinate(const char* text) {
    float value;
    const auto end = text + std::strlen(text);
    const auto [last, error] = std::from_chars(text, end, value);
    if (error != std::errc{} || last != end || !std::isfinite(value))
        throw std::runtime_error("invalid camera coordinate");
    return value;
}

#ifdef VK_USE_PLATFORM_WIN32_KHR
struct ProbeWindow {
    HINSTANCE module = GetModuleHandleW(nullptr);
    HWND handle = nullptr;

    ProbeWindow() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = module;
        wc.lpszClassName = L"GoldCraftVulkanWorldTest";
        if (!RegisterClassW(&wc))
            throw std::runtime_error("unable to register Vulkan test window");
        handle = CreateWindowW(wc.lpszClassName, L"", WS_POPUP, 0, 0, extent.width, extent.height,
                               nullptr, nullptr, module, nullptr);
        if (!handle) throw std::runtime_error("unable to create Vulkan test window");
    }

    ~ProbeWindow() { DestroyWindow(handle); }
};

void present_once(const vk::raii::PhysicalDevice& gpu, const vk::raii::Device& device,
                  const vk::raii::Queue& queue, const vk::raii::CommandPool& pool, vk::SurfaceKHR surface,
                  vk::SurfaceFormatKHR format, const Target& depth, const WorldPass& world,
                  const std::array<float, 16>& clip) {
    const auto caps = gpu.getSurfaceCapabilitiesKHR(surface);
    if (caps.currentExtent != extent || !(caps.supportedUsageFlags & vk::ImageUsageFlagBits::eColorAttachment) ||
        !(caps.supportedCompositeAlpha & vk::CompositeAlphaFlagBitsKHR::eOpaque))
        throw std::runtime_error("unexpected test-window swapchain capabilities");
    const auto swapchain = device.createSwapchainKHR(vk::SwapchainCreateInfoKHR({}, surface, caps.minImageCount,
        format.format, format.colorSpace, extent, 1, vk::ImageUsageFlagBits::eColorAttachment,
        vk::SharingMode::eExclusive, {}, caps.currentTransform, vk::CompositeAlphaFlagBitsKHR::eOpaque,
        vk::PresentModeKHR::eFifo, true));
    const auto images = swapchain.getImages();
    const auto acquired = device.createSemaphore({});
    const auto ready = device.createSemaphore({});
    const auto fence = device.createFence({});
    const auto [result, index] = swapchain.acquireNextImage(UINT64_MAX, *acquired);
    if (result != vk::Result::eSuccess && result != vk::Result::eSuboptimalKHR)
        throw std::runtime_error("Vulkan swapchain image unavailable");
    const auto view = device.createImageView(vk::ImageViewCreateInfo({}, images.at(index), vk::ImageViewType::e2D,
        format.format, {}, vk::ImageSubresourceRange(color_aspect, 0, 1, 0, 1)));
    const auto commands = device.allocateCommandBuffers({*pool, vk::CommandBufferLevel::ePrimary, 1});
    const auto& cmd = commands[0];
    cmd.begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
    const vk::ImageSubresourceRange range(color_aspect, 0, 1, 0, 1);
    const auto color_ready = vk::ImageMemoryBarrier({}, vk::AccessFlagBits::eColorAttachmentWrite,
        vk::ImageLayout::eUndefined, vk::ImageLayout::eColorAttachmentOptimal,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, images[index], range);
    const auto depth_ready = barrier(depth, depth_aspect, vk::ImageLayout::eDepthStencilAttachmentOptimal,
        vk::ImageLayout::eDepthStencilAttachmentOptimal, vk::AccessFlagBits::eDepthStencilAttachmentWrite,
        vk::AccessFlagBits::eDepthStencilAttachmentRead | vk::AccessFlagBits::eDepthStencilAttachmentWrite);
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::PipelineStageFlagBits::eColorAttachmentOutput,
                        {}, {}, {}, color_ready);
    const auto depth_stages = vk::PipelineStageFlagBits::eEarlyFragmentTests | vk::PipelineStageFlagBits::eLateFragmentTests;
    cmd.pipelineBarrier(depth_stages, depth_stages, {}, {}, {}, depth_ready);
    const auto color_attachment = vk::RenderingAttachmentInfo().setImageView(*view)
        .setImageLayout(vk::ImageLayout::eColorAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear)
        .setStoreOp(vk::AttachmentStoreOp::eStore).setClearValue(vk::ClearColorValue(0.0f, 0.0f, 0.0f, 1.0f));
    const auto depth_attachment = vk::RenderingAttachmentInfo().setImageView(*depth.view)
        .setImageLayout(vk::ImageLayout::eDepthStencilAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear)
        .setStoreOp(vk::AttachmentStoreOp::eDontCare).setClearValue(vk::ClearDepthStencilValue(1, 0));
    cmd.beginRendering(vk::RenderingInfo().setRenderArea(vk::Rect2D({}, extent)).setLayerCount(1)
        .setColorAttachments(color_attachment).setPDepthAttachment(&depth_attachment));
    world.draw(cmd, extent, clip);
    cmd.endRendering();
    const auto present_ready = vk::ImageMemoryBarrier(vk::AccessFlagBits::eColorAttachmentWrite, {},
        vk::ImageLayout::eColorAttachmentOptimal, vk::ImageLayout::ePresentSrcKHR,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, images[index], range);
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::PipelineStageFlagBits::eBottomOfPipe,
                        {}, {}, {}, present_ready);
    cmd.end();
    const vk::PipelineStageFlags wait_stage = vk::PipelineStageFlagBits::eColorAttachmentOutput;
    queue.submit(vk::SubmitInfo().setCommandBuffers(*cmd).setWaitSemaphores(*acquired).setWaitDstStageMask(wait_stage)
                    .setSignalSemaphores(*ready), *fence);
    try {
        const auto presented = queue.presentKHR(vk::PresentInfoKHR().setWaitSemaphores(*ready)
            .setSwapchains(*swapchain).setImageIndices(index));
        if (presented != vk::Result::eSuccess && presented != vk::Result::eSuboptimalKHR)
            throw std::runtime_error("Vulkan swapchain presentation failed");
    } catch (...) {
        queue.waitIdle();
        throw;
    }
    queue.waitIdle();
    std::cout << "direct Win32 Vulkan swapchain draw and present passed\n";
}
#endif

void run(const WorldMesh& mesh, const char* vertex, const char* fragment, const char* output,
         bool present, const std::optional<Camera>& camera) {
    auto vertex_code = read_file<std::uint32_t>(vertex);
    auto fragment_code = read_file<std::uint32_t>(fragment);
    vk::raii::Context context;
    vk::ApplicationInfo app("GoldCraft Vulkan world test", 1, nullptr, 0, VK_API_VERSION_1_3);
    auto create_instance = vk::InstanceCreateInfo().setPApplicationInfo(&app);
    vk::SurfaceKHR native_surface;
#ifdef VK_USE_PLATFORM_WIN32_KHR
    const std::array extensions{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    std::unique_ptr<ProbeWindow> window;
    if (present) {
        window = std::make_unique<ProbeWindow>();
        create_instance.setPEnabledExtensionNames(extensions);
    }
#else
    if (present) throw std::runtime_error("presentation test requires Win32");
#endif
    const auto instance = context.createInstance(create_instance);
#ifdef VK_USE_PLATFORM_WIN32_KHR
    vk::raii::SurfaceKHR surface(nullptr);
    if (window) {
        surface = instance.createWin32SurfaceKHR(vk::Win32SurfaceCreateInfoKHR({}, window->module, window->handle));
        native_surface = *surface;
    }
#endif
    auto adapters = instance.enumeratePhysicalDevices();
    vk::raii::PhysicalDevice* gpu = nullptr;
    std::uint32_t family = 0, timestamp_bits = 0;
    for (auto& adapter : adapters) {
        const auto properties = adapter.getProperties();
        if (properties.apiVersion < VK_API_VERSION_1_3 || properties.deviceType == vk::PhysicalDeviceType::eCpu ||
            !adapter.getFeatures2<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceDynamicRenderingFeatures>()
                .get<vk::PhysicalDeviceDynamicRenderingFeatures>().dynamicRendering) continue;
        auto queues = adapter.getQueueFamilyProperties();
        for (std::uint32_t i = 0; i < queues.size(); ++i) {
            if ((queues[i].queueFlags & vk::QueueFlagBits::eGraphics) && queues[i].timestampValidBits &&
                (!native_surface || adapter.getSurfaceSupportKHR(i, native_surface))) {
                gpu = &adapter;
                family = i;
                timestamp_bits = queues[i].timestampValidBits;
                break;
            }
        }
        if (gpu == &adapter && properties.deviceType == vk::PhysicalDeviceType::eDiscreteGpu) break;
    }
    if (!gpu) throw std::runtime_error("no Vulkan 1.3 hardware graphics queue with timestamps");
    const auto properties = gpu->getProperties();
    const auto memory = gpu->getMemoryProperties();
    const float priority = 1;
    const auto queue_info = vk::DeviceQueueCreateInfo({}, family, 1, &priority);
    const auto dynamic = vk::PhysicalDeviceDynamicRenderingFeatures(true);
    auto device_info = vk::DeviceCreateInfo().setPNext(&dynamic).setQueueCreateInfos(queue_info);
    const char* swapchain_extension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    vk::SurfaceFormatKHR format(vk::Format::eR8G8B8A8Unorm);
    if (native_surface) {
        device_info.setPEnabledExtensionNames(swapchain_extension);
        const auto formats = gpu->getSurfaceFormatsKHR(native_surface);
        const auto match = std::ranges::find_if(formats, [](auto f) {
            return f.format == vk::Format::eR8G8B8A8Unorm || f.format == vk::Format::eB8G8R8A8Unorm;
        });
        if (match == formats.end()) throw std::runtime_error("no compatible Vulkan swapchain format");
        format = *match;
    }
    const auto device = gpu->createDevice(device_info);
    const auto queue = device.getQueue(family, 0);
    const auto pool = device.createCommandPool(vk::CommandPoolCreateInfo({}, family));
    const auto commands = device.allocateCommandBuffers({*pool, vk::CommandBufferLevel::ePrimary, 2});
    const auto& upload = commands[0];
    const auto& render = commands[1];
    const auto timestamps = device.createQueryPool(vk::QueryPoolCreateInfo({}, vk::QueryType::eTimestamp, 2 * draws));
    const auto fence = device.createFence({});
    const Target color(device, memory, format.format,
        vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc, color_aspect);
    const Target depth(device, memory, depth_format, vk::ImageUsageFlagBits::eDepthStencilAttachment, depth_aspect);
    constexpr vk::DeviceSize bytes = vk::DeviceSize(extent.width) * extent.height * 4;
    Buffer readback(device, memory, bytes, vk::BufferUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    const WorldPass world(device, memory, format.format, depth_format, mesh, vertex_code, fragment_code);
    auto submit = [&](const vk::raii::CommandBuffer& cmd) {
        const auto info = vk::SubmitInfo().setCommandBuffers(*cmd);
        queue.submit(info, *fence);
        if (device.waitForFences(*fence, true, UINT64_MAX) != vk::Result::eSuccess)
            throw std::runtime_error("Vulkan submission did not finish");
        device.resetFences(*fence);
    };
    {
        upload.begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
        const auto staging = world.upload(device, memory, upload, mesh);
        upload.end();
        submit(upload);
    }
    const auto color_attachment = vk::RenderingAttachmentInfo().setImageView(*color.view)
        .setImageLayout(vk::ImageLayout::eColorAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear)
        .setStoreOp(vk::AttachmentStoreOp::eStore).setClearValue(vk::ClearColorValue(0.0f, 0.0f, 0.0f, 1.0f));
    const auto depth_attachment = vk::RenderingAttachmentInfo().setImageView(*depth.view)
        .setImageLayout(vk::ImageLayout::eDepthStencilAttachmentOptimal).setLoadOp(vk::AttachmentLoadOp::eClear)
        .setStoreOp(vk::AttachmentStoreOp::eDontCare).setClearValue(vk::ClearDepthStencilValue(1.0f, 0));
    const auto rendering = vk::RenderingInfo().setRenderArea(vk::Rect2D({}, extent)).setLayerCount(1)
        .setColorAttachments(color_attachment).setPDepthAttachment(&depth_attachment);
    constexpr auto attachment_stages = vk::PipelineStageFlagBits::eColorAttachmentOutput |
        vk::PipelineStageFlagBits::eEarlyFragmentTests | vk::PipelineStageFlagBits::eLateFragmentTests;
    const auto clip = camera ? camera->projection() : view_from_above(mesh);
    render.begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
    render.resetQueryPool(*timestamps, 0, 2 * draws);
    for (std::uint32_t i = 0; i < draws; ++i) {
        auto previous_color = i ? vk::ImageLayout::eColorAttachmentOptimal : vk::ImageLayout::eUndefined;
        auto previous_depth = i ? vk::ImageLayout::eDepthStencilAttachmentOptimal : vk::ImageLayout::eUndefined;
        const std::array ready{
            barrier(color, color_aspect, previous_color, vk::ImageLayout::eColorAttachmentOptimal,
                i ? vk::AccessFlags(vk::AccessFlagBits::eColorAttachmentWrite) : vk::AccessFlags{},
                vk::AccessFlagBits::eColorAttachmentWrite),
            barrier(depth, depth_aspect, previous_depth, vk::ImageLayout::eDepthStencilAttachmentOptimal,
                i ? vk::AccessFlags(vk::AccessFlagBits::eDepthStencilAttachmentWrite) : vk::AccessFlags{},
                vk::AccessFlagBits::eDepthStencilAttachmentRead | vk::AccessFlagBits::eDepthStencilAttachmentWrite),
        };
        render.pipelineBarrier(i ? attachment_stages : vk::PipelineStageFlags(vk::PipelineStageFlagBits::eTopOfPipe),
                               attachment_stages, {}, {}, {}, ready);
        render.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, *timestamps, 2 * i);
        render.beginRendering(rendering);
        world.draw(render, extent, clip);
        render.endRendering();
        render.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, *timestamps, 2 * i + 1);
    }
    const auto copy_ready = barrier(color, color_aspect, vk::ImageLayout::eColorAttachmentOptimal,
        vk::ImageLayout::eTransferSrcOptimal, vk::AccessFlagBits::eColorAttachmentWrite, vk::AccessFlagBits::eTransferRead);
    render.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::PipelineStageFlagBits::eTransfer,
                           {}, {}, {}, copy_ready);
    render.copyImageToBuffer(*color.image, vk::ImageLayout::eTransferSrcOptimal, readback.handle(),
        vk::BufferImageCopy(0, 0, 0, vk::ImageSubresourceLayers(color_aspect, 0, 0, 1), {},
                            vk::Extent3D(extent.width, extent.height, 1)));
    render.end();
    submit(render);
    const auto [status, ticks] = timestamps.getResults<std::uint64_t>(0, 2 * draws, 2 * draws * sizeof(std::uint64_t),
                                      sizeof(std::uint64_t), vk::QueryResultFlagBits::e64);
    if (status != vk::Result::eSuccess) throw std::runtime_error("missing GPU timestamps");
    std::vector<double> ms;
    const auto mask = timestamp_bits == 64 ? UINT64_MAX : (std::uint64_t(1) << timestamp_bits) - 1;
    for (std::uint32_t i = 8; i < draws; ++i)
        ms.push_back(double((ticks[2 * i + 1] - ticks[2 * i - 1]) & mask) * properties.limits.timestampPeriod / 1e6);
    std::ranges::sort(ms);

    std::vector<char> rgb(extent.width * extent.height * 3);
    auto* rgba = static_cast<const char*>(readback.memory().mapMemory(0, bytes));
    std::size_t shaded = 0;
    for (std::size_t i = 0; i < extent.width * extent.height; ++i) {
        std::memcpy(rgb.data() + 3 * i, rgba + 4 * i, 3);
        if (format.format == vk::Format::eB8G8R8A8Unorm)
            std::swap(rgb[3 * i], rgb[3 * i + 2]);
        shaded += rgba[4 * i] != 0 || rgba[4 * i + 1] != 0 || rgba[4 * i + 2] != 0;
    }
    readback.memory().unmapMemory();
    if (shaded < extent.width * extent.height / 100 || (!camera && shaded == extent.width * extent.height))
        throw std::runtime_error("invalid world image coverage");
    std::ofstream ppm(output, std::ios::binary);
    ppm << "P6\n" << extent.width << ' ' << extent.height << "\n255\n";
    if (!ppm.write(rgb.data(), rgb.size())) throw std::runtime_error("unable to write world image");
    std::cout << properties.deviceName.data() << " | Vulkan " << VK_API_VERSION_MAJOR(properties.apiVersion)
              << '.' << VK_API_VERSION_MINOR(properties.apiVersion) << " | " << mesh.vertices.size()
              << " vertices, " << mesh.indices.size() / 3 << " triangles, " << shaded << " shaded pixels\n"
              << ms.size() << " GPU samples, " << ms[ms.size() / 2] << " ms median, "
              << ms[(ms.size() * 95 + 99) / 100 - 1] << " ms P95\n";
#ifdef VK_USE_PLATFORM_WIN32_KHR
    if (native_surface) present_once(*gpu, device, queue, pool, native_surface, format, depth, world, clip);
#endif
}
}

int main(int argc, char** argv) try {
    if (argc < 5) {
        std::cerr << "usage: vulkan_world_tests MAP.bsp VERT.spv FRAG.spv OUTPUT.ppm "
                     "[--present] [--camera X Y Z YAW [--pvs]]\n";
        return 2;
    }
    bool present = false, pvs = false;
    std::optional<Camera> camera;
    for (int i = 5; i < argc; ++i) {
        if (std::strcmp(argv[i], "--present") == 0) present = true;
        else if (std::strcmp(argv[i], "--pvs") == 0) pvs = true;
        else if (std::strcmp(argv[i], "--camera") == 0 && argc - i >= 5) {
            camera = Camera{{parse_coordinate(argv[i + 1]), parse_coordinate(argv[i + 2]),
                             parse_coordinate(argv[i + 3])}, parse_coordinate(argv[i + 4])};
            i += 4;
        } else {
            throw std::runtime_error("unrecognized test option");
        }
    }
    if (pvs && !camera) throw std::runtime_error("PVS requires a camera origin");
    auto bytes = read_file<std::byte>(argv[1]);
    run(read_world_mesh(bytes, pvs ? &camera->eye : nullptr), argv[2], argv[3], argv[4], present, camera);
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
