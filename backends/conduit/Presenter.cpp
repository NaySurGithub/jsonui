#include "Presenter.hpp"

#include <algorithm>
#include <cstring>

namespace jsonui::preview {
Presenter::Presenter(conduit::api api) {
    instance_ = conduit::create_instance(api);
    if (!instance_)
        return;
    for (const auto& adapter : instance_->adapters()) {
        if (!adapter.usable)
            continue;
        conduit::device_options options;
        options.adapter_index = adapter.index;
        options.frames_in_flight = 2;
        device_ = instance_->create_device(options);
        if (device_)
            break;
    }
}

bool Presenter::present(uint32_t width, uint32_t height, std::span<const uint8_t> rgba) {
    using namespace conduit;
    if (!device_ || !width || !height || width > 4096 || height > 4096 ||
        rgba.size() != size_t(width) * height * 4)
        return false;
    if (!swapchain_) {
        swapchain_desc desc;
        desc.width = width;
        desc.height = height;
        desc.image_count = 2;
        swapchain_ = device_->create_swapchain(desc);
    }
    if (!swapchain_ || ((swapchain_->width() != width || swapchain_->height() != height) &&
                        !swapchain_->resize(width, height)))
        return false;
    if (swapchain_->get_format() != format::rgba8_unorm)
        return false;
    if (!device_->next_frame_ready().value_or(true))
        return false;
    const uint32_t alignment = std::max(1u, device_->caps().limits.copy_row_pitch_alignment);
    const uint32_t row_pitch = ((width * 4 + alignment - 1) / alignment) * alignment;
    buffer_desc upload_desc;
    upload_desc.size = uint64_t(row_pitch) * height;
    upload_desc.usage = buffer_usage::copy_src;
    upload_desc.memory = memory_class::upload;
    const auto upload = device_->create_buffer(upload_desc);
    if (!upload)
        return false;
    auto* mapped = device_->map(upload);
    if (!mapped) {
        device_->destroy(upload);
        return false;
    }
    for (uint32_t y = 0; y < height; ++y) {
        auto* row = mapped + size_t(y) * row_pitch;
        std::memcpy(row, rgba.data() + size_t(y) * width * 4, size_t(width) * 4);
        if (row_pitch > width * 4)
            std::memset(row + width * 4, 0, row_pitch - width * 4);
    }
    device_->flush(upload, 0, upload_desc.size);
    device_->begin_frame();
    swapchain::image image;
    if (!swapchain_->acquire(image)) {
        device_->end_frame();
        device_->destroy(upload);
        return false;
    }
    auto* cmd = device_->acquire_command_list(queue_type::graphics);
    cmd->barrier(texture_barrier{image.texture, state::undefined, state::copy_dst});
    buffer_texture_copy region;
    region.buffer_row_pitch = row_pitch;
    region.width = width;
    region.height = height;
    cmd->copy_buffer_to_texture(image.texture, upload, std::span(&region, 1));
    cmd->barrier(texture_barrier{image.texture, state::copy_dst, state::present});
    device_->submit(queue_type::graphics, cmd);
    swapchain_->present();
    device_->end_frame();
    device_->destroy(upload);
    return true;
}
}
