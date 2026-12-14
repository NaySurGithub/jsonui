#pragma once

#include <conduit/device.hpp>
#include <cstdint>
#include <memory>
#include <span>

namespace jsonui::preview {

class Presenter {
  public:
    explicit Presenter(conduit::api api = conduit::api::gles);
    bool present(uint32_t width, uint32_t height, std::span<const uint8_t> rgba);

    bool ready() const {
        return device_ != nullptr;
    }

  private:
    std::unique_ptr<conduit::instance> instance_;
    std::unique_ptr<conduit::device> device_;
    std::unique_ptr<conduit::swapchain> swapchain_;
};
}
