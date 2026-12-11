#include "Island.hpp"
#include "MaterialMaps.hpp"
#include "Sky.hpp"
#include "shaders/grid.h"

#include <etna/Etna.hpp>
#include <etna/GlobalContext.hpp>
#include <etna/PipelineManager.hpp>
#include <etna/RenderTargetStates.hpp>
#include <imgui.h>

namespace
{
struct Scene
{
  glm::mat4 viewProjection;
  glm::vec4 eye, sun, material, sunColor;
};
static_assert(sizeof(Scene) == 128);

struct SkyView
{
  glm::mat4 inverseViewProjection;
  glm::vec4 eye, inverseExtent;
};
static_assert(sizeof(SkyView) == 96);
} // namespace

Island::Island()
{
  auto& ctx = etna::get_context();
  etna::create_program("terrain_height", {TONEMAPPING_SHADERS_ROOT "height.comp.spv"});
  etna::create_program(
    "terrain_surface",
    {TONEMAPPING_SHADERS_ROOT "island.vert.spv", TONEMAPPING_SHADERS_ROOT "island.frag.spv"});
  etna::create_program(
    "terrain_background",
    {TONEMAPPING_SHADERS_ROOT "fullscreen.vert.spv", TONEMAPPING_SHADERS_ROOT "skybox.frag.spv"});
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

    info.inputAssemblyConfig.topology = vk::PrimitiveTopology::eTriangleList;
    info.depthConfig.depthTestEnable = vk::False;
    info.depthConfig.depthWriteEnable = vk::False;
    background = ctx.getPipelineManager().createGraphicsPipeline("terrain_background", info);
  }
}

void Island::drawGui()
{
  ImGui::TextUnformatted("Height map");
  ImGui::InputInt("Seed", &noise.seed);
  constexpr auto FLAGS = ImGuiSliderFlags_AlwaysClamp;
  ImGui::SliderInt("Octaves", &noise.octaves, 1, 9, "%d", FLAGS);
  ImGui::SliderFloat("Frequency", &noise.frequency, 1.0f, 9.0f, "%.3f", FLAGS);
  ImGui::SliderFloat("Persistence", &noise.persistence, 0.2f, 0.8f, "%.3f", FLAGS);
  if (ImGui::Button("Regenerate island"))
    regenerate = true;
  ImGui::Separator();
  ImGui::SliderFloat("Ambient", &ambient, 0.0f, 1.0f, "%.3f", FLAGS);
  ImGui::SliderFloat("Tile size", &tileSize, 1.0f, 12.0f, "%.1f m", FLAGS);
  ImGui::SliderFloat("Bump height", &bumpHeight, 0.0f, 0.20f, "%.3f m", FLAGS);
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
  vk::CommandBuffer cmd, vk::Image target, vk::ImageView view, const Camera& camera, const Sky& sky)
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
     etna::Binding{2, detailMaps.genBinding(tileSampler.get(), READ, layers)},
     etna::Binding{3, sky.binding()}});
  const auto skySet = etna::create_descriptor_set(
    etna::get_shader_program("terrain_background").getDescriptorLayoutId(0),
    cmd,
    {etna::Binding{0, sky.binding()}});
  const float width = static_cast<float>(extent.width);
  const float height = static_cast<float>(extent.height);
  const glm::mat4 viewProjection = camera.projTm(width / height) * camera.viewTm();
  const Scene scene{
    viewProjection,
    glm::vec4(camera.position, 1.0f),
    sky.sun(),
    {tileSize, bumpHeight, ambient, 0.0f},
    glm::vec4(sky.sunColor(), 0.0f)};
  const SkyView skyView{
    glm::inverse(viewProjection), scene.eye, {1.0f / width, 1.0f / height, 0, 0}};
  etna::RenderTargetState targets(
    cmd,
    {{0, 0}, extent},
    {{.image = target, .view = view, .loadOp = vk::AttachmentLoadOp::eDontCare}},
    {.image = depth.get(), .view = depth.getView({})});

  const auto backgroundLayout = background.getVkPipelineLayout();
  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, background.getVkPipeline());
  cmd.bindDescriptorSets(
    vk::PipelineBindPoint::eGraphics, backgroundLayout, 0, {skySet.getVkSet()}, {});
  cmd.pushConstants(
    backgroundLayout, vk::ShaderStageFlagBits::eFragment, 0, sizeof(skyView), &skyView);
  cmd.draw(3, 1, 0, 0);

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
