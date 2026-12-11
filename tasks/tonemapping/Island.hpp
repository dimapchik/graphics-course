#pragma once

#include <etna/ComputePipeline.hpp>
#include <etna/GraphicsPipeline.hpp>
#include <etna/Image.hpp>
#include <etna/Sampler.hpp>

#include "scene/Camera.hpp"

class Sky;

class Island
{
public:
  Island();
  void resize(vk::Extent2D extent, vk::Format format);
  void drawGui();
  void render(
    vk::CommandBuffer cmd,
    vk::Image target,
    vk::ImageView view,
    const Camera& camera,
    const Sky& sky);

private:
  void generateHeight(vk::CommandBuffer cmd);

  struct Noise
  {
    int32_t seed = 41;
    int32_t octaves = 6;
    float frequency = 3.2f;
    float persistence = 0.53f;
  } noise;
  static_assert(sizeof(Noise) == 16);
  bool regenerate = true;
  float ambient = 0.28f;
  float tileSize = 4.0f;
  float bumpHeight = 0.06f;

  vk::Extent2D extent{};
  vk::Format colorFormat = vk::Format::eUndefined;
  etna::Image heightMap, albedoMaps, detailMaps, depth;
  etna::Sampler heightSampler, tileSampler;
  etna::ComputePipeline generator;
  etna::GraphicsPipeline surface, background;
};
