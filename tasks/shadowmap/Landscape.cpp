#include "Landscape.hpp"
#include "shaders/mesh.h"

#include <etna/GlobalContext.hpp>
#include <etna/PipelineManager.hpp>
#include <etna/RenderTargetStates.hpp>
#include <imgui.h>

namespace
{
constexpr auto COLOR = vk::Format::eR8G8B8A8Unorm;
constexpr auto DEPTH = vk::Format::eD32Sfloat;
constexpr auto NORMALS = vk::Format::eR16G16B16A16Unorm;
constexpr auto MOMENTS = vk::Format::eR32G32Sfloat;
constexpr auto READ = vk::ImageLayout::eShaderReadOnlyOptimal;
constexpr uint32_t SHADOW_SIZE = 4096;
constexpr uint32_t MOMENT_SIZE = SHADOW_SIZE / 2;
constexpr auto DEPTH_USAGE =
  vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled;

// std140 layout shared with lighting.frag.
struct Frame
{
  glm::mat4 inverseViewProjection, lightViewProjection;
  glm::vec4 sun;
  float depthPerMeter;
  int32_t filter, showVisibility, encodeSrgb;
};
static_assert(sizeof(Frame) == 160);

etna::GraphicsPipeline fullscreen_pipeline(const char* program, vk::Format format)
{
  etna::GraphicsPipeline::CreateInfo info;
  info.depthConfig.depthTestEnable = false;
  info.depthConfig.depthWriteEnable = false;
  info.fragmentShaderOutput.colorAttachmentFormats = {format};
  return etna::get_context().getPipelineManager().createGraphicsPipeline(program, info);
}

void draw_landscape(
  vk::CommandBuffer cmd, const etna::GraphicsPipeline& pipeline, const glm::mat4& view_projection)
{
  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline.getVkPipeline());
  cmd.pushConstants(
    pipeline.getVkPipelineLayout(),
    vk::ShaderStageFlagBits::eVertex,
    0,
    sizeof(view_projection),
    &view_projection);
  cmd.draw(2 * (LAND_CELLS + 1), LAND_CELLS, 0, 0);
  cmd.draw(2 * (ROCK_SIDES + 1), ROCK_GRID * ROCK_GRID * ROCK_RINGS, 0, LAND_CELLS);
}
} // namespace

Landscape::Landscape()
{
  etna::create_program("sun_depth", {SUN_SHADOWS_SHADERS_ROOT "landscape.vert.spv"});
  etna::create_program(
    "sun_geometry",
    {SUN_SHADOWS_SHADERS_ROOT "landscape.vert.spv", SUN_SHADOWS_SHADERS_ROOT "gbuffer.frag.spv"});
  etna::create_program(
    "sun_moments",
    {SUN_SHADOWS_SHADERS_ROOT "fullscreen.vert.spv", SUN_SHADOWS_SHADERS_ROOT "moments.frag.spv"});
  etna::create_program(
    "sun_lighting",
    {SUN_SHADOWS_SHADERS_ROOT "fullscreen.vert.spv", SUN_SHADOWS_SHADERS_ROOT "lighting.frag.spv"});

  auto& ctx = etna::get_context();
  etna::GraphicsPipeline::CreateInfo info;
  info.inputAssemblyConfig.topology = vk::PrimitiveTopology::eTriangleStrip;
  info.fragmentShaderOutput.depthAttachmentFormat = DEPTH;
  info.fragmentShaderOutput.colorAttachmentFormats = {COLOR, NORMALS};
  info.blendingConfig.attachments.resize(2, info.blendingConfig.attachments.front());
  geometry = ctx.getPipelineManager().createGraphicsPipeline("sun_geometry", info);

  info.fragmentShaderOutput.colorAttachmentFormats.clear();
  info.blendingConfig.attachments.clear();
  info.depthConfig.depthCompareOp = vk::CompareOp::eGreater;
  // Move grazing casters away by a fraction of their depth change across one texel.
  info.rasterizationConfig.depthBiasEnable = true;
  info.rasterizationConfig.depthBiasSlopeFactor = -0.75f;
  caster = ctx.getPipelineManager().createGraphicsPipeline("sun_depth", info);

  nearest = etna::Sampler(
    {.filter = vk::Filter::eNearest,
     .mipmapMode = vk::SamplerMipmapMode::eNearest,
     .name = "Nearest texel"});
  shadowDepth = ctx.createImage(
    {.extent = {SHADOW_SIZE, SHADOW_SIZE, 1},
     .name = "Sun depth (reversed Z)",
     .format = DEPTH,
     .imageUsage = DEPTH_USAGE});
  frameBuffer = ctx.createBuffer(
    {.size = sizeof(Frame),
     .bufferUsage = vk::BufferUsageFlagBits::eUniformBuffer | vk::BufferUsageFlagBits::eTransferDst,
     .name = "Deferred lighting frame"});
}

void Landscape::resize(vk::Extent2D size, vk::Format format)
{
  extent = size;
  const vk::Extent3D resolution{size.width, size.height, 1};
  auto& ctx = etna::get_context();
  albedo = ctx.createImage({.extent = resolution, .name = "Albedo", .format = COLOR});
  normals = ctx.createImage({.extent = resolution, .name = "World normals", .format = NORMALS});
  depth = ctx.createImage(
    {.extent = resolution, .name = "Camera depth", .format = DEPTH, .imageUsage = DEPTH_USAGE});
  if (colorFormat != format)
  {
    colorFormat = format;
    lighting = fullscreen_pipeline("sun_lighting", format);
  }
}

void Landscape::updateShadowMap(vk::CommandBuffer cmd, glm::vec3 sun)
{
  // ground() stays in [-6, 51] m; allow another 6 m above and below for the boulders.
  const glm::vec3 center{0, 22.5f, 0};
  const glm::vec3 halfSize{LAND_WIDTH * 0.5f, 34.5f, LAND_WIDTH * 0.5f};
  const auto up = sun.y > 0.99f ? glm::vec3{0, 0, 1} : glm::vec3{0, 1, 0};
  const auto view = glm::lookAtRH(center, center - sun, up);
  // Project the whole world AABB onto the three light axes, including a margin for PCF.
  const auto axes = glm::mat3(view);
  const auto radius = glm::abs(axes[0]) * halfSize.x + glm::abs(axes[1]) * halfSize.y +
    glm::abs(axes[2]) * halfSize.z + 1.0f;
  auto proj = glm::orthoRH_ZO(-radius.x, radius.x, -radius.y, radius.y, radius.z, -radius.z);
  proj[1][1] *= -1.0f;
  lightViewProjection = proj * view;
  depthPerMeter = 0.5f / radius.z;
  etna::RenderTargetState pass(
    cmd,
    {{0, 0}, {SHADOW_SIZE, SHADOW_SIZE}},
    {},
    {.image = shadowDepth.get(),
     .view = shadowDepth.getView({}),
     .clearDepthStencilValue = {0.0f, 0}});
  draw_landscape(cmd, caster, lightViewProjection);
  lastSun = sun;
  momentsReady = false;
}

void Landscape::filterMoments(vk::CommandBuffer cmd)
{
  if (!moments.get())
  {
    moments = etna::get_context().createImage(
      {.extent = {MOMENT_SIZE, MOMENT_SIZE, 1}, .name = "Filtered sun moments", .format = MOMENTS});
    momentFilter = fullscreen_pipeline("sun_moments", MOMENTS);
  }
  auto set = etna::create_descriptor_set(
    etna::get_shader_program("sun_moments").getDescriptorLayoutId(0),
    cmd,
    {{0, shadowDepth.genBinding(nearest.get(), READ)}});
  etna::RenderTargetState pass(
    cmd,
    {{0, 0}, {MOMENT_SIZE, MOMENT_SIZE}},
    {{.image = moments.get(),
      .view = moments.getView({}),
      .loadOp = vk::AttachmentLoadOp::eDontCare}},
    {});
  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, momentFilter.getVkPipeline());
  cmd.bindDescriptorSets(
    vk::PipelineBindPoint::eGraphics, momentFilter.getVkPipelineLayout(), 0, {set.getVkSet()}, {});
  cmd.draw(3, 1, 0, 0);
  momentsReady = true;
}

void Landscape::render(
  vk::CommandBuffer cmd, vk::Image target, vk::ImageView view, const Camera& camera)
{
  const auto az = glm::radians(azimuth);
  const auto el = glm::radians(elevation);
  const glm::vec3 sun{glm::cos(az) * glm::cos(el), glm::sin(el), glm::sin(az) * glm::cos(el)};
  if (sun != lastSun)
    updateShadowMap(cmd, sun);
  if (filter == SHADOW_VSM && !momentsReady)
    filterMoments(cmd);

  const auto viewProjection =
    camera.projTm(static_cast<float>(extent.width) / static_cast<float>(extent.height)) *
    camera.viewTm();
  const bool srgb = colorFormat == vk::Format::eB8G8R8A8Srgb ||
    colorFormat == vk::Format::eR8G8B8A8Srgb || colorFormat == vk::Format::eA8B8G8R8SrgbPack32;
  const Frame frame{
    glm::inverse(viewProjection),
    lightViewProjection,
    glm::vec4(sun, sunIntensity),
    depthPerMeter,
    filter,
    showVisibility,
    !srgb};
  etna::set_state(
    cmd,
    frameBuffer.get(),
    vk::PipelineStageFlagBits2::eTransfer,
    vk::AccessFlagBits2::eTransferWrite);
  etna::flush_barriers(cmd);
  cmd.updateBuffer(frameBuffer.get(), 0, sizeof(frame), &frame);
  {
    etna::RenderTargetState gbuffer(
      cmd,
      {{0, 0}, extent},
      {{.image = albedo.get(), .view = albedo.getView({})},
       {.image = normals.get(), .view = normals.getView({})}},
      {.image = depth.get(), .view = depth.getView({})});
    draw_landscape(cmd, geometry, viewProjection);
  }

  auto& shadow = filter == SHADOW_VSM ? moments : shadowDepth;
  auto set = etna::create_descriptor_set(
    etna::get_shader_program("sun_lighting").getDescriptorLayoutId(0),
    cmd,
    {{0, albedo.genBinding(nearest.get(), READ)},
     {1, normals.genBinding(nearest.get(), READ)},
     {2, depth.genBinding(nearest.get(), READ)},
     {3, shadow.genBinding(nearest.get(), READ)},
     {4, frameBuffer.genBinding()}});
  etna::RenderTargetState output(cmd, {{0, 0}, extent}, {{.image = target, .view = view}}, {});
  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, lighting.getVkPipeline());
  cmd.bindDescriptorSets(
    vk::PipelineBindPoint::eGraphics, lighting.getVkPipelineLayout(), 0, {set.getVkSet()}, {});
  cmd.draw(3, 1, 0, 0);
}

void Landscape::drawGui()
{
  ImGui::Begin("Sun shadows");
  ImGui::Combo("Filter", &filter, "Off\0Hard\0PCF (5 x 5)\0Variance\0");
  ImGui::SliderFloat("Sun azimuth", &azimuth, -180.0f, 180.0f, "%.0f deg");
  ImGui::SliderFloat("Sun elevation", &elevation, 5.0f, 90.0f, "%.0f deg");
  ImGui::SliderFloat("Sun intensity", &sunIntensity, 0.0f, 8.0f);
  ImGui::Checkbox("Show visibility", &showVisibility);
  ImGui::End();
}
