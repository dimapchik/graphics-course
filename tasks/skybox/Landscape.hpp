#pragma once

#include <etna/GraphicsPipeline.hpp>

#include "Sky.hpp"
#include "scene/Camera.hpp"

class Landscape
{
public:
  Landscape();
  void resize(vk::Extent2D size, vk::Format format);
  void drawGui() { sky.drawGui(); }
  void render(vk::CommandBuffer cmd, vk::Image target, vk::ImageView view, const Camera& camera);

private:
  Sky sky;
  vk::Extent2D extent{};
  vk::Format colorFormat = vk::Format::eUndefined;
  etna::Image albedo, normals, depth;
  etna::Sampler nearest;
  etna::GraphicsPipeline geometry, lighting;
};
