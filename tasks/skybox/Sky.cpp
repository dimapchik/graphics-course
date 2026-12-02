#include "Sky.hpp"

#include <etna/GlobalContext.hpp>
#include <etna/PipelineManager.hpp>
#include <imgui.h>

#include <cmath>

namespace
{
constexpr uint32_t NOISE_SIZE = 128;
constexpr uint32_t CLOUD_SIZE = 512;
constexpr uint32_t SKY_SIZE = 2048;
constexpr auto STORAGE_SAMPLED =
  vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled;
constexpr auto READ = vk::ImageLayout::eShaderReadOnlyOptimal;
constexpr auto WRITE = vk::ImageLayout::eGeneral;

etna::Image create_cube(uint32_t side, const char* name)
{
  return etna::get_context().createImage(etna::Image::CreateInfo{
    .extent = {side, side, 1},
    .name = name,
    .format = vk::Format::eR16G16B16A16Sfloat,
    .imageUsage = STORAGE_SAMPLED,
    .layers = 6,
    .flags = vk::ImageCreateFlagBits::eCubeCompatible});
}

etna::ComputePipeline create_pass(const char* name, const char* shader)
{
  etna::create_program(name, {shader});
  return etna::get_context().getPipelineManager().createComputePipeline(name, {});
}

void bind_pass(
  vk::CommandBuffer cmd,
  const etna::ComputePipeline& pipeline,
  const char* name,
  std::vector<etna::Binding> bindings)
{
  const auto set = etna::create_descriptor_set(
    etna::get_shader_program(name).getDescriptorLayoutId(0), cmd, std::move(bindings));
  etna::flush_barriers(cmd);
  cmd.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline.getVkPipeline());
  cmd.bindDescriptorSets(
    vk::PipelineBindPoint::eCompute, pipeline.getVkPipelineLayout(), 0, {set.getVkSet()}, {});
}

const etna::Image::ViewParams ARRAY_VIEW{
  .type = vk::ImageViewType::e2DArray, .usageFlags = vk::ImageUsageFlagBits::eStorage};
const etna::Image::ViewParams CUBE_VIEW{
  .type = vk::ImageViewType::eCube, .usageFlags = vk::ImageUsageFlagBits::eSampled};
} // namespace

Sky::Sky()
{
  noise = etna::get_context().createImage(etna::Image::CreateInfo{
    .extent = {NOISE_SIZE, NOISE_SIZE, NOISE_SIZE},
    .name = "Periodic cloud fBm",
    .format = vk::Format::eR8G8B8A8Unorm,
    .imageUsage = STORAGE_SAMPLED,
    .type = vk::ImageType::e3D});
  clouds = create_cube(CLOUD_SIZE, "Cloud scattering and transmittance");
  sky = create_cube(SKY_SIZE, "Baked HDR sky");
  repeat =
    etna::Sampler({.addressMode = vk::SamplerAddressMode::eRepeat, .name = "Periodic volume"});
  clamp = etna::Sampler({.name = "Seamless cubemap"});
  noisePass = create_pass("sky_noise", SKYBOX_SHADERS_ROOT "noise.comp.spv");
  cloudPass = create_pass("sky_clouds", SKYBOX_SHADERS_ROOT "clouds.comp.spv");
  skyPass = create_pass("sky_composite", SKYBOX_SHADERS_ROOT "sky.comp.spv");
}

glm::vec4 Sky::sun() const
{
  const float az = glm::radians(settings.azimuth);
  const float el = glm::radians(settings.elevation);
  return {
    std::cos(el) * std::sin(az), std::sin(el), -std::cos(el) * std::cos(az), settings.intensity};
}

etna::ImageBinding Sky::binding() const
{
  return sky.genBinding(clamp.get(), READ, CUBE_VIEW);
}

void Sky::bakeIfNeeded(vk::CommandBuffer cmd)
{
  if (!dirty)
    return;
  if (bakeCount == 0)
  {
    bind_pass(cmd, noisePass, "sky_noise", {{0, noise.genBinding({}, WRITE)}});
    cmd.dispatch(NOISE_SIZE / 4, NOISE_SIZE / 4, NOISE_SIZE / 4);
  }
  // Matches the push constant block in bake.glsl.
  struct Bake
  {
    glm::vec4 sun, color;
    float coverage, density, scale, bottom, top;
    int32_t viewSteps, shadowSteps;
  };
  static_assert(sizeof(Bake) == 60);
  const Bake bake{
    sun(),
    glm::vec4(settings.sunColor, 1),
    settings.coverage,
    settings.density,
    settings.scale,
    settings.bottom,
    settings.top,
    settings.viewSteps,
    settings.shadowSteps};
  bind_pass(
    cmd,
    cloudPass,
    "sky_clouds",
    {{0, noise.genBinding(repeat.get(), READ)}, {1, clouds.genBinding({}, WRITE, ARRAY_VIEW)}});
  cmd.pushConstants(
    cloudPass.getVkPipelineLayout(), vk::ShaderStageFlagBits::eCompute, 0, sizeof(bake), &bake);
  cmd.dispatch(CLOUD_SIZE / 8, CLOUD_SIZE / 8, 6);
  bind_pass(
    cmd,
    skyPass,
    "sky_composite",
    {{0, clouds.genBinding(clamp.get(), READ, CUBE_VIEW)},
     {1, sky.genBinding({}, WRITE, ARRAY_VIEW)}});
  cmd.pushConstants(
    skyPass.getVkPipelineLayout(), vk::ShaderStageFlagBits::eCompute, 0, sizeof(bake), &bake);
  cmd.dispatch(SKY_SIZE / 8, SKY_SIZE / 8, 6);
  ++bakeCount;
  dirty = false;
}

void Sky::drawGui()
{
  constexpr auto FLAGS = ImGuiSliderFlags_AlwaysClamp;
  ImGui::SetNextWindowPos({12, 12}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Procedural sky", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
  {
    ImGui::SliderFloat("Sun azimuth", &editing.azimuth, -180, 180, "%.0f deg", FLAGS);
    ImGui::SliderFloat("Sun elevation", &editing.elevation, 2, 88, "%.0f deg", FLAGS);
    ImGui::SliderFloat("Sun intensity", &editing.intensity, 0, 12, "%.2f", FLAGS);
    ImGui::ColorEdit3("Sun color", &editing.sunColor.x, ImGuiColorEditFlags_Float);
    ImGui::Separator();
    ImGui::SliderFloat("Cloud cover", &editing.coverage, 0, 1, "%.2f", FLAGS);
    ImGui::SliderFloat("Cloud density", &editing.density, 0, 3, "%.2f", FLAGS);
    ImGui::SliderFloat("Noise scale", &editing.scale, 1400, 9000, "%.0f m", FLAGS);
    ImGui::SliderFloat("Layer bottom", &editing.bottom, 100, editing.top - 50, "%.0f m", FLAGS);
    ImGui::SliderFloat("Layer top", &editing.top, editing.bottom + 50, 3500, "%.0f m", FLAGS);
    ImGui::SliderInt("View steps", &editing.viewSteps, 4, 64, "%d", FLAGS);
    ImGui::SliderInt("Shadow steps", &editing.shadowSteps, 1, 12, "%d", FLAGS);
    ImGui::Text("Cubemap bakes: %u", bakeCount);
    ImGui::Separator();
    ImGui::TextUnformatted("RMB: mouse look | WASD: fly\nR/F: rise/descend | Shift: faster");
  }
  ImGui::End();
  // Commit a drag once, so the sky and terrain always see the same sun.
  if (!ImGui::IsAnyItemActive() && editing != settings)
  {
    settings = editing;
    dirty = true;
  }
}
