#include "Island.hpp"
#include "MaterialMaps.hpp"
#include "shaders/grid.h"

#include <etna/Etna.hpp>
#include <etna/GlobalContext.hpp>
#include <etna/PipelineManager.hpp>
#include <etna/RenderTargetStates.hpp>
#include <imgui.h>

#include <cmath>

namespace
{
struct Scene
{
  glm::mat4 viewProjection;
  glm::vec4 eye, sun, material;
};
static_assert(sizeof(Scene) == 112);
} // namespace

Island::Island()
{
  auto& ctx = etna::get_context();
  etna::create_program("terrain_height", {TERRAIN_SHADERS_ROOT "height.comp.spv"});
  etna::create_program(
    "terrain_surface",
    {TERRAIN_SHADERS_ROOT "island.vert.spv", TERRAIN_SHADERS_ROOT "island.frag.spv"});
  generator = ctx.getPipelineManager().createComputePipeline("terrain_height", {});
  heightMap = ctx.createImage(etna::Image::CreateInfo{
    .extent = {TERRAIN_HEIGHT_SIZE, TERRAIN_HEIGHT_SIZE, 1},
    .name = "island height",
    .format = vk::Format::eR32Sfloat,
    .imageUsage = vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled});
  heightSampler = etna::Sampler({.name = "clamped height", .maxLod = 0.0f});
  tileSampler =
    etna::Sampler({.addressMode = vk::SamplerAddressMode::eRepeat, .name = "tiled materials"});
  albedoMaps = load_material_array(
    GRAPHICS_COURSE_RESOURCES_ROOT "/textures/terrain/albedo.jpg", vk::Format::eR8G8B8A8Srgb, 4);
  detailMaps = load_material_array(
    GRAPHICS_COURSE_RESOURCES_ROOT "/textures/terrain/roughness_height.png",
    vk::Format::eR8G8Unorm,
    2);
}

void Island::resize(vk::Extent2D new_extent, vk::Format format)
{
  extent = new_extent;
  auto& ctx = etna::get_context();
  constexpr auto DEPTH_FORMAT = vk::Format::eD32Sfloat;
  depth = ctx.createImage(etna::Image::CreateInfo{
    .extent = {extent.width, extent.height, 1},
    .name = "terrain depth",
    .format = DEPTH_FORMAT,
    .imageUsage = vk::ImageUsageFlagBits::eDepthStencilAttachment});
  if (colorFormat != format)
  {
    colorFormat = format;
    etna::GraphicsPipeline::CreateInfo info;
    info.inputAssemblyConfig.topology = vk::PrimitiveTopology::eTriangleStrip;
    info.fragmentShaderOutput.colorAttachmentFormats = {format};
    info.fragmentShaderOutput.depthAttachmentFormat = DEPTH_FORMAT;
    surface = ctx.getPipelineManager().createGraphicsPipeline("terrain_surface", info);
  }
}

void Island::drawGui()
{
  ImGui::SetNextWindowPos({12, 12}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Island", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
  {
    ImGui::TextUnformatted("Height map");
    ImGui::InputInt("Seed", &noise.seed);
    ImGui::SliderInt("Octaves", &noise.octaves, 1, 9, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat(
      "Frequency", &noise.frequency, 1.0f, 9.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat(
      "Persistence", &noise.persistence, 0.2f, 0.8f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::Button("Regenerate island"))
      regenerate = true;
    ImGui::Separator();
    ImGui::SliderFloat(
      "Sun azimuth", &azimuth, -180.0f, 180.0f, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat(
      "Sun elevation", &elevation, 2.0f, 88.0f, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat(
      "Sun intensity", &intensity, 0.0f, 8.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat("Ambient", &ambient, 0.0f, 1.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat("Tile size", &tileSize, 1.0f, 12.0f, "%.1f m", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat(
      "Bump height", &bumpHeight, 0.0f, 0.20f, "%.3f m", ImGuiSliderFlags_AlwaysClamp);
    ImGui::Separator();
    ImGui::TextUnformatted("RMB: mouse look | WASD: fly\nR/F: rise/descend | Shift: faster");
  }
  ImGui::End();
}

void Island::generateHeight(vk::CommandBuffer cmd)
{
  auto program = etna::get_shader_program("terrain_height");
  auto set = etna::create_descriptor_set(
    program.getDescriptorLayoutId(0),
    cmd,
    {etna::Binding{0, heightMap.genBinding({}, vk::ImageLayout::eGeneral)}});
  etna::flush_barriers(cmd);
  auto layout = generator.getVkPipelineLayout();
  cmd.bindPipeline(vk::PipelineBindPoint::eCompute, generator.getVkPipeline());
  cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, layout, 0, {set.getVkSet()}, {});
  cmd.pushConstants(layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(noise), &noise);
  cmd.dispatch(TERRAIN_HEIGHT_SIZE / 16, TERRAIN_HEIGHT_SIZE / 16, 1);
  regenerate = false;
}

void Island::render(
  vk::CommandBuffer cmd, vk::Image target, vk::ImageView view, const Camera& camera)
{
  if (regenerate)
    generateHeight(cmd);
  auto program = etna::get_shader_program("terrain_surface");
  constexpr auto READ = vk::ImageLayout::eShaderReadOnlyOptimal;
  const etna::Image::ViewParams layers{.type = vk::ImageViewType::e2DArray};
  auto set = etna::create_descriptor_set(
    program.getDescriptorLayoutId(0),
    cmd,
    {etna::Binding{0, heightMap.genBinding(heightSampler.get(), READ)},
     etna::Binding{1, albedoMaps.genBinding(tileSampler.get(), READ, layers)},
     etna::Binding{2, detailMaps.genBinding(tileSampler.get(), READ, layers)}});
  const bool srgb = colorFormat == vk::Format::eB8G8R8A8Srgb ||
    colorFormat == vk::Format::eR8G8B8A8Srgb || colorFormat == vk::Format::eA8B8G8R8SrgbPack32;
  const float az = glm::radians(azimuth), el = glm::radians(elevation);
  const Scene scene{
    camera.projTm(static_cast<float>(extent.width) / static_cast<float>(extent.height)) *
      camera.viewTm(),
    glm::vec4(camera.position, 1.0f),
    {std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az), intensity},
    {tileSize, bumpHeight, ambient, srgb ? 0.0f : 1.0f}};
  const std::array<float, 4> sky =
    srgb ? std::array{0.32f, 0.51f, 0.68f, 1.0f} : std::array{0.60f, 0.74f, 0.84f, 1.0f};
  etna::RenderTargetState targets(
    cmd,
    {{0, 0}, extent},
    {{.image = target, .view = view, .clearColorValue = sky}},
    {.image = depth.get(), .view = depth.getView({})});
  const auto layout = surface.getVkPipelineLayout();
  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, surface.getVkPipeline());
  cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, layout, 0, {set.getVkSet()}, {});
  cmd.pushConstants(
    layout,
    vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
    0,
    sizeof(scene),
    &scene);
  cmd.draw(2 * (TERRAIN_CELLS + 1), TERRAIN_CELLS, 0, 0);
  cmd.draw(4, 1, 0, TERRAIN_CELLS);
}
