#include "ToneMapping.hpp"

#include <etna/Assert.hpp>
#include <etna/Etna.hpp>
#include <etna/GlobalContext.hpp>
#include <etna/PipelineManager.hpp>
#include <etna/Profiling.hpp>
#include <etna/RenderTargetStates.hpp>

#include <imgui.h>

#include <cmath>
#include <cstdint>
#include <limits>

#include "shaders/metering_config.h"


namespace
{
constexpr const char* TONEMAP_PROGRAM = "tonemapping_post";
constexpr const char* RANGE_PROGRAM = "tonemapping_range";
constexpr const char* HISTOGRAM_PROGRAM = "tonemapping_histogram";
constexpr const char* EXPOSURE_PROGRAM = "tonemapping_exposure";

// The std430 storage buffer holds a float exposure, two uint extrema and the histogram.
constexpr vk::DeviceSize MINIMUM_OFFSET = sizeof(float);
constexpr vk::DeviceSize MAXIMUM_OFFSET = MINIMUM_OFFSET + sizeof(uint32_t);
constexpr vk::DeviceSize METERING_SIZE = MAXIMUM_OFFSET + (1 + HISTOGRAM_BINS) * sizeof(uint32_t);

bool is_srgb(vk::Format format)
{
  return format == vk::Format::eB8G8R8A8Srgb || format == vk::Format::eR8G8B8A8Srgb ||
    format == vk::Format::eA8B8G8R8SrgbPack32 || format == vk::Format::eR8G8B8Srgb ||
    format == vk::Format::eB8G8R8Srgb;
}

} // namespace

ToneMapping::ToneMapping()
{
  auto& ctx = etna::get_context();
  constexpr auto REQUIRED_HDR_FEATURES =
    vk::FormatFeatureFlagBits::eColorAttachment | vk::FormatFeatureFlagBits::eSampledImage;
  const auto hdrFeatures =
    ctx.getPhysicalDevice().getFormatProperties(HDR_FORMAT).optimalTilingFeatures;
  ETNA_VERIFYF(
    (hdrFeatures & REQUIRED_HDR_FEATURES) == REQUIRED_HDR_FEATURES,
    "The device does not support B10G11R11_UFLOAT_PACK32 as a sampled color attachment.");

  etna::create_program(
    TONEMAP_PROGRAM,
    {TONEMAPPING_SHADERS_ROOT "fullscreen.vert.spv", TONEMAPPING_SHADERS_ROOT "tonemap.frag.spv"});
  etna::create_program(RANGE_PROGRAM, {TONEMAPPING_SHADERS_ROOT "luminance_range.comp.spv"});
  etna::create_program(HISTOGRAM_PROGRAM, {TONEMAPPING_SHADERS_ROOT "histogram.comp.spv"});
  etna::create_program(EXPOSURE_PROGRAM, {TONEMAPPING_SHADERS_ROOT "exposure.comp.spv"});

  auto& pipelineManager = ctx.getPipelineManager();
  rangePipeline = pipelineManager.createComputePipeline(RANGE_PROGRAM, {});
  histogramPipeline = pipelineManager.createComputePipeline(HISTOGRAM_PROGRAM, {});
  exposurePipeline = pipelineManager.createComputePipeline(EXPOSURE_PROGRAM, {});

  hdrSampler = etna::Sampler(etna::Sampler::CreateInfo{
    .filter = vk::Filter::eNearest,
    .mipmapMode = vk::SamplerMipmapMode::eNearest,
    .name = "hdr_sampler",
  });
  metering = ctx.createBuffer(etna::Buffer::CreateInfo{
    .size = METERING_SIZE,
    .bufferUsage = vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst,
    .name = "exposure_and_histogram",
  });
}

void ToneMapping::resize(vk::Extent2D new_extent, vk::Format format)
{
  extent = new_extent;
  if (outputFormat != format)
  {
    const bool unorm = format == vk::Format::eB8G8R8A8Unorm ||
      format == vk::Format::eR8G8B8A8Unorm || format == vk::Format::eA8B8G8R8UnormPack32 ||
      format == vk::Format::eR8G8B8Unorm || format == vk::Format::eB8G8R8Unorm;
    ETNA_VERIFYF(
      is_srgb(format) || unorm,
      "Tone mapping requires an 8-bit RGB swapchain, but Etna selected {}.",
      vk::to_string(format));

    etna::GraphicsPipeline::CreateInfo info;
    info.depthConfig.depthTestEnable = vk::False;
    info.depthConfig.depthWriteEnable = vk::False;
    info.fragmentShaderOutput.colorAttachmentFormats = {format};
    tonemapPipeline =
      etna::get_context().getPipelineManager().createGraphicsPipeline(TONEMAP_PROGRAM, info);
    outputFormat = format;
  }

  hdrImage = etna::get_context().createImage(etna::Image::CreateInfo{
    .extent = vk::Extent3D{extent.width, extent.height, 1},
    .name = "hdr landscape",
    .format = HDR_FORMAT,
    .imageUsage = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled,
  });
}

void ToneMapping::drawGui()
{
  ImGui::Checkbox("Tone mapping", &enabled);
  ImGui::Checkbox("Use shared memory", &useSharedMemory);
  constexpr auto FLAGS = ImGuiSliderFlags_AlwaysClamp;
  ImGui::SliderInt("Metering percentile", &percentile, 50, 99, "%d%%", FLAGS);
  ImGui::SliderFloat("Exposure compensation", &compensation, -3.0f, 3.0f, "%+.1f EV", FLAGS);
  ImGui::SliderFloat("Adaptation time", &adaptationTime, 0.1f, 3.0f, "%.2f s", FLAGS);
}

void ToneMapping::bindMetering(
  vk::CommandBuffer cmd_buf,
  vk::PipelineBindPoint bind_point,
  const etna::PipelineBase& pipeline,
  const char* program) const
{
  auto shader = etna::get_shader_program(program);
  auto set = etna::create_descriptor_set(
    shader.getDescriptorLayoutId(0),
    cmd_buf,
    {etna::Binding{
       0, hdrImage.genBinding(hdrSampler.get(), vk::ImageLayout::eShaderReadOnlyOptimal)},
     etna::Binding{1, metering.genBinding()}},
    BarrierBehavior::eSuppressBarriers);

  cmd_buf.bindPipeline(bind_point, pipeline.getVkPipeline());
  cmd_buf.bindDescriptorSets(bind_point, pipeline.getVkPipelineLayout(), 0, {set.getVkSet()}, {});
}

void ToneMapping::measureExposure(vk::CommandBuffer cmd_buf, float dt)
{
  etna::set_state(
    cmd_buf,
    hdrImage.get(),
    vk::PipelineStageFlagBits2::eComputeShader | vk::PipelineStageFlagBits2::eFragmentShader,
    vk::AccessFlagBits2::eShaderSampledRead,
    vk::ImageLayout::eShaderReadOnlyOptimal,
    vk::ImageAspectFlagBits::eColor);
  etna::set_state(
    cmd_buf,
    metering.get(),
    vk::PipelineStageFlagBits2::eTransfer,
    vk::AccessFlagBits2::eTransferWrite);
  etna::flush_barriers(cmd_buf);
  // Reset this frame's extrema and bins while keeping the previous exposure.
  cmd_buf.fillBuffer(
    metering.get(), MINIMUM_OFFSET, sizeof(uint32_t), std::numeric_limits<uint32_t>::max());
  cmd_buf.fillBuffer(metering.get(), MAXIMUM_OFFSET, vk::WholeSize, 0);

  const auto prepareCompute = [&]() {
    etna::set_state(
      cmd_buf,
      metering.get(),
      vk::PipelineStageFlagBits2::eComputeShader,
      vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
      ForceSetState::eTrue);
    etna::flush_barriers(cmd_buf);
  };
  const auto dispatchTiles = [&](const etna::ComputePipeline& pipeline, const char* program) {
    prepareCompute();
    bindMetering(cmd_buf, vk::PipelineBindPoint::eCompute, pipeline, program);
    const uint32_t shared = useSharedMemory ? 1u : 0u;
    cmd_buf.pushConstants(
      pipeline.getVkPipelineLayout(),
      vk::ShaderStageFlagBits::eCompute,
      0,
      sizeof(shared),
      &shared);
    cmd_buf.dispatch(
      (extent.width + METERING_TILE_WIDTH - 1) / METERING_TILE_WIDTH,
      (extent.height + METERING_TILE_HEIGHT - 1) / METERING_TILE_HEIGHT,
      1);
  };

  {
    ETNA_PROFILE_GPU(cmd_buf, luminanceRange);
    dispatchTiles(rangePipeline, RANGE_PROGRAM);
  }
  {
    ETNA_PROFILE_GPU(cmd_buf, luminanceHistogram);
    dispatchTiles(histogramPipeline, HISTOGRAM_PROGRAM);
  }

  prepareCompute();
  bindMetering(cmd_buf, vk::PipelineBindPoint::eCompute, exposurePipeline, EXPOSURE_PROGRAM);
  const float adaptation = exposureReady ? 1.0f - std::exp(-dt / adaptationTime) : 1.0f;
  const float exposureParams[] = {adaptation, static_cast<float>(percentile) / 100.0f};
  cmd_buf.pushConstants(
    exposurePipeline.getVkPipelineLayout(),
    vk::ShaderStageFlagBits::eCompute,
    0,
    sizeof(exposureParams),
    exposureParams);
  cmd_buf.dispatch(1, 1, 1);
  exposureReady = true;

  etna::set_state(
    cmd_buf,
    metering.get(),
    vk::PipelineStageFlagBits2::eFragmentShader | vk::PipelineStageFlagBits2::eComputeShader,
    vk::AccessFlagBits2::eShaderStorageRead);
}


void ToneMapping::draw(vk::CommandBuffer cmd, vk::Image backbuffer, vk::ImageView view, float dt)
{
  measureExposure(cmd, dt);
  etna::RenderTargetState targets(
    cmd,
    {{0, 0}, extent},
    {{.image = backbuffer, .view = view, .loadOp = vk::AttachmentLoadOp::eDontCare}},
    {});
  bindMetering(cmd, vk::PipelineBindPoint::eGraphics, tonemapPipeline, TONEMAP_PROGRAM);
  struct Post
  {
    uint32_t useTonemapping;
    uint32_t encodeSrgb;
    float compensation;
  };
  static_assert(sizeof(Post) == 12);
  const Post params{enabled ? 1u : 0u, is_srgb(outputFormat) ? 0u : 1u, compensation};
  cmd.pushConstants(
    tonemapPipeline.getVkPipelineLayout(),
    vk::ShaderStageFlagBits::eFragment,
    0,
    sizeof(params),
    &params);
  cmd.draw(3, 1, 0, 0);
}
