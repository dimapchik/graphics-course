#pragma once

#include <etna/Buffer.hpp>
#include <etna/ComputePipeline.hpp>
#include <etna/GraphicsPipeline.hpp>
#include <etna/Image.hpp>
#include <etna/Sampler.hpp>

class ToneMapping
{
public:
  static constexpr vk::Format HDR_FORMAT = vk::Format::eB10G11R11UfloatPack32;

  ToneMapping();
  void resize(vk::Extent2D new_extent, vk::Format format);
  void drawGui();
  void toggle() { enabled = !enabled; }
  void toggleSharedMemory() { useSharedMemory = !useSharedMemory; }
  const etna::Image& target() const { return hdrImage; }
  void draw(vk::CommandBuffer cmd, vk::Image backbuffer, vk::ImageView view, float dt);

private:
  void measureExposure(vk::CommandBuffer cmd, float dt);
  void bindMetering(
    vk::CommandBuffer cmd,
    vk::PipelineBindPoint bind_point,
    const etna::PipelineBase& pipeline,
    const char* program) const;

  vk::Extent2D extent{};
  vk::Format outputFormat = vk::Format::eUndefined;
  etna::GraphicsPipeline tonemapPipeline;
  etna::ComputePipeline rangePipeline;
  etna::ComputePipeline histogramPipeline;
  etna::ComputePipeline exposurePipeline;
  etna::Image hdrImage;
  etna::Sampler hdrSampler;
  etna::Buffer metering;

  bool enabled = true;
  bool useSharedMemory = true;
  int percentile = 80;
  float compensation = 0.0f;
  float adaptationTime = 0.6f;
  bool exposureReady = false;
};
