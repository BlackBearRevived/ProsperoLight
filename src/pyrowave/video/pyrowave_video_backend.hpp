// SPDX-License-Identifier: MIT
#pragma once
#include "decoded_presenter.hpp"
#include "../pyrowave/pyrowave_decoder.hpp"
#include <memory>
#include "../pyrowaveframing.h"
class PyroWaveVideoBackend final : public DecodedPresenter
{
  public:
    explicit PyroWaveVideoBackend(VulkanContext &context) : DecodedPresenter(context)
    {
    }
    ~PyroWaveVideoBackend()
    {
        shutdown();
    }

    bool ingest(const uint8_t *data, const std::vector<PyroWaveFraming::Span> &spans, bool partial);

  private:
    void open_source(unsigned width, unsigned height, bool chroma444, bool ten_bit) override;
    void record_source(VkCommandBuffer cmd, Output &planes) override;
    void close_source() override;
    PyroWaveDecoder decoder_;
};
