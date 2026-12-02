#include "MaterialMaps.hpp"

#include <etna/Etna.hpp>
#include <etna/GlobalContext.hpp>
#include <etna/OneShotCmdMgr.hpp>
#include <stb_image.h>

#include <bit>
#include <cstring>
#include <memory>


etna::Image load_material_array(const char* path, vk::Format format, int channels)
{
  constexpr uint32_t LAYERS = 4;
  int width = 0, height = 0;
  std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels{
    stbi_load(path, &width, &height, nullptr, channels), stbi_image_free};
  ETNA_VERIFYF(pixels != nullptr, "Could not load {}: {}", path, stbi_failure_reason());
  ETNA_VERIFYF(
    width > 0 && height == width * static_cast<int>(LAYERS),
    "Expected four square tiles in {}",
    path);

  auto& ctx = etna::get_context();
  const auto side = static_cast<uint32_t>(width);
  const uint32_t levels = std::bit_width(side);
  auto image = ctx.createImage(etna::Image::CreateInfo{
    .extent = {side, side, 1},
    .name = path,
    .format = format,
    .imageUsage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst |
      vk::ImageUsageFlagBits::eTransferSrc,
    .layers = LAYERS,
    .mipLevels = levels});
  const size_t bytes = static_cast<size_t>(width) * height * channels;
  auto staging = ctx.createBuffer(etna::Buffer::CreateInfo{
    .size = bytes,
    .bufferUsage = vk::BufferUsageFlagBits::eTransferSrc,
    .memoryUsage = VMA_MEMORY_USAGE_CPU_ONLY,
    .name = "material upload"});
  std::memcpy(staging.map(), pixels.get(), bytes);
  staging.unmap();

  auto commands = ctx.createOneShotCmdMgr();
  auto cmd = commands->start();
  ETNA_CHECK_VK_RESULT(cmd.begin(vk::CommandBufferBeginInfo{}));
  // All levels share one layout while blitting. Each blit reads the previous level across all
  // layers.
  constexpr auto LAYOUT = vk::ImageLayout::eGeneral;
  etna::set_state(
    cmd,
    image.get(),
    vk::PipelineStageFlagBits2::eTransfer,
    vk::AccessFlagBits2::eTransferRead | vk::AccessFlagBits2::eTransferWrite,
    LAYOUT,
    vk::ImageAspectFlagBits::eColor);
  etna::flush_barriers(cmd);
  vk::ImageSubresourceLayers layer{vk::ImageAspectFlagBits::eColor, 0, 0, LAYERS};
  cmd.copyBufferToImage(
    staging.get(),
    image.get(),
    LAYOUT,
    vk::BufferImageCopy{.imageSubresource = layer, .imageExtent = {side, side, 1}});
  int size = width;
  for (uint32_t level = 1; level < levels; ++level)
  {
    const vk::MemoryBarrier2 ready{
      .srcStageMask = vk::PipelineStageFlagBits2::eTransfer,
      .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
      .dstStageMask = vk::PipelineStageFlagBits2::eTransfer,
      .dstAccessMask = vk::AccessFlagBits2::eTransferRead};
    cmd.pipelineBarrier2(vk::DependencyInfo{.memoryBarrierCount = 1, .pMemoryBarriers = &ready});
    vk::ImageBlit blit{};
    blit.srcSubresource = layer;
    blit.srcOffsets[1] = vk::Offset3D{size, size, 1};
    size = std::max(1, size / 2);
    layer.mipLevel = level;
    blit.dstSubresource = layer;
    blit.dstOffsets[1] = vk::Offset3D{size, size, 1};
    cmd.blitImage(image.get(), LAYOUT, image.get(), LAYOUT, blit, vk::Filter::eLinear);
  }
  etna::set_state(
    cmd,
    image.get(),
    vk::PipelineStageFlagBits2::eFragmentShader,
    vk::AccessFlagBits2::eShaderSampledRead,
    vk::ImageLayout::eShaderReadOnlyOptimal,
    vk::ImageAspectFlagBits::eColor);
  etna::flush_barriers(cmd);
  ETNA_CHECK_VK_RESULT(cmd.end());
  commands->submitAndWait(std::move(cmd));
  return image;
}
