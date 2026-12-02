#pragma once

#include <etna/Buffer.hpp>
#include <etna/GraphicsPipeline.hpp>
#include <etna/Image.hpp>
#include <etna/Sampler.hpp>

#include "scene/Camera.hpp"
#include "shaders/filter.h"

class Landscape
{
public:
  Landscape();
  void resize(vk::Extent2D size, vk::Format format);
  void drawGui();
  void render(vk::CommandBuffer cmd, vk::Image target, vk::ImageView view, const Camera& camera);

private:
  void updateShadowMap(vk::CommandBuffer cmd, glm::vec3 sun);
  void filterMoments(vk::CommandBuffer cmd);

  float azimuth = -58.0f;
  float elevation = 22.0f;
  float sunIntensity = 3.8f;
  int filter = SHADOW_PCF;
  bool showVisibility = false;
  glm::vec3 lastSun{};
  glm::mat4 lightViewProjection{1};
  float depthPerMeter = 0.0f;
  bool momentsReady = false;

  vk::Extent2D extent{};
  vk::Format colorFormat = vk::Format::eUndefined;
  etna::Image shadowDepth, moments, albedo, normals, depth;
  etna::Buffer frameBuffer;
  etna::Sampler nearest;
  etna::GraphicsPipeline caster, geometry, momentFilter, lighting;
};
