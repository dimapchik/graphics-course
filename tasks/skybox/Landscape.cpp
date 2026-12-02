#include "Landscape.hpp"
#include "shaders/mesh.h"

#include <etna/GlobalContext.hpp>
#include <etna/PipelineManager.hpp>
#include <etna/RenderTargetStates.hpp>

namespace
{
constexpr auto COLOR = vk::Format::eR8G8B8A8Unorm;
constexpr auto DEPTH = vk::Format::eD32Sfloat;
constexpr auto READ = vk::ImageLayout::eShaderReadOnlyOptimal;
constexpr uint32_t ROCK_COUNT = ROCK_GRID * ROCK_GRID;
} // namespace

Landscape::Landscape()
{
  etna::create_program(
    "sky_geometry",
    {SKYBOX_SHADERS_ROOT "landscape.vert.spv", SKYBOX_SHADERS_ROOT "gbuffer.frag.spv"});
  etna::create_program(
    "sky_lighting",
    {SKYBOX_SHADERS_ROOT "fullscreen.vert.spv", SKYBOX_SHADERS_ROOT "lighting.frag.spv"});

  etna::GraphicsPipeline::CreateInfo info;
  info.inputAssemblyConfig.topology = vk::PrimitiveTopology::eTriangleStrip;
  info.fragmentShaderOutput.colorAttachmentFormats = {COLOR, COLOR};
  info.blendingConfig.attachments.push_back(info.blendingConfig.attachments.front());
  info.fragmentShaderOutput.depthAttachmentFormat = DEPTH;
  geometry = etna::get_context().getPipelineManager().createGraphicsPipeline("sky_geometry", info);
  nearest = etna::Sampler(
    {.filter = vk::Filter::eNearest,
     .mipmapMode = vk::SamplerMipmapMode::eNearest,
     .name = "G-buffer texels"});
}

void Landscape::resize(vk::Extent2D size, vk::Format format)
{
  extent = size;
  const vk::Extent3D resolution{size.width, size.height, 1};
  auto& ctx = etna::get_context();
  albedo = ctx.createImage({.extent = resolution, .name = "Albedo", .format = COLOR});
  normals = ctx.createImage({.extent = resolution, .name = "World normals", .format = COLOR});
  depth = ctx.createImage(
    {.extent = resolution,
     .name = "Scene depth",
     .format = DEPTH,
     .imageUsage =
       vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled});

  if (colorFormat != format)
  {
    colorFormat = format;
    etna::GraphicsPipeline::CreateInfo info;
    info.depthConfig.depthTestEnable = false;
    info.depthConfig.depthWriteEnable = false;
    info.fragmentShaderOutput.colorAttachmentFormats = {format};
    lighting = ctx.getPipelineManager().createGraphicsPipeline("sky_lighting", info);
  }
}

void Landscape::render(
  vk::CommandBuffer cmd, vk::Image target, vk::ImageView view, const Camera& camera)
{
  sky.bakeIfNeeded(cmd);
  const auto viewProjection =
    camera.projTm(static_cast<float>(extent.width) / static_cast<float>(extent.height)) *
    camera.viewTm();
  {
    etna::RenderTargetState gbuffer(
      cmd,
      {{0, 0}, extent},
      {{.image = albedo.get(), .view = albedo.getView({})},
       {.image = normals.get(), .view = normals.getView({})}},
      {.image = depth.get(), .view = depth.getView({})});
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, geometry.getVkPipeline());
    cmd.pushConstants(
      geometry.getVkPipelineLayout(),
      vk::ShaderStageFlagBits::eVertex,
      0,
      sizeof(viewProjection),
      &viewProjection);
    cmd.draw(2 * (LAND_CELLS + 1), LAND_CELLS, 0, 0);
    cmd.draw(2 * (ROCK_SIDES + 1), ROCK_COUNT * ROCK_RINGS, 0, LAND_CELLS);
  }

  auto set = etna::create_descriptor_set(
    etna::get_shader_program("sky_lighting").getDescriptorLayoutId(0),
    cmd,
    {{0, albedo.genBinding(nearest.get(), READ)},
     {1, normals.genBinding(nearest.get(), READ)},
     {2, depth.genBinding(nearest.get(), READ)},
     {3, sky.binding()}});
  etna::RenderTargetState output(cmd, {{0, 0}, extent}, {{.image = target, .view = view}}, {});
  const auto layout = lighting.getVkPipelineLayout();
  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, lighting.getVkPipeline());
  cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, layout, 0, {set.getVkSet()}, {});
  struct Frame
  {
    glm::mat4 inverseViewProjection;
    glm::vec4 eye, sun, sunColor;
  };
  static_assert(sizeof(Frame) == 112);
  const bool srgb = colorFormat == vk::Format::eB8G8R8A8Srgb ||
    colorFormat == vk::Format::eR8G8B8A8Srgb || colorFormat == vk::Format::eA8B8G8R8SrgbPack32;
  const Frame frame{
    glm::inverse(viewProjection),
    glm::vec4(camera.position, 1),
    sky.sun(),
    glm::vec4(sky.sunColor(), srgb ? 0.0f : 1.0f)};
  cmd.pushConstants(layout, vk::ShaderStageFlagBits::eFragment, 0, sizeof(frame), &frame);
  cmd.draw(3, 1, 0, 0);
}
