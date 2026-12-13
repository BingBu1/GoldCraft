#pragma once

#include "world_pass.hpp"

#include <memory>

namespace goldcraft::vulkan {

class WindowPresenter {
    struct State;
    const vk::raii::PhysicalDevice& adapter_;
    const vk::raii::Device& device_;
    const vk::raii::Queue& queue_;
    std::uint32_t family_;
    vk::SurfaceKHR surface_;
    vk::SurfaceFormatKHR format_;
    vk::Format depth_format_;
    std::unique_ptr<State> state_;
    bool recreate_ = true;

public:
    enum class Result { presented, unavailable };
    WindowPresenter(const vk::raii::PhysicalDevice&, const vk::raii::Device&, const vk::raii::Queue&,
                    std::uint32_t family, vk::SurfaceKHR, vk::SurfaceFormatKHR, vk::Format depth_format);
    ~WindowPresenter();
    WindowPresenter(const WindowPresenter&) = delete;
    WindowPresenter& operator=(const WindowPresenter&) = delete;

    // Used at map retirement so its static resources can be destroyed.
    void drain();
    Result present(const WorldPass&, const std::array<float, 16>& clip_from_world, vk::Extent2D window_size);
};

}
