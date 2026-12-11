#pragma once

#include <etna/ComputePipeline.hpp>
#include <etna/Image.hpp>
#include <etna/Sampler.hpp>
#include <glm/glm.hpp>

class Sky
{
public:
  Sky();
  void drawGui();
  void bakeIfNeeded(vk::CommandBuffer cmd);
  etna::ImageBinding binding() const;
  glm::vec4 sun() const;
  glm::vec3 sunColor() const { return settings.sunColor; }

private:
  struct Settings
  {
    float azimuth = -34.0f;
    float elevation = 12.0f;
    float intensity = 4.0f;
    glm::vec3 sunColor{1.0f, 0.86f, 0.69f};
    float coverage = 0.64f;
    float density = 1.15f;
    float scale = 5200.0f;
    float bottom = 650.0f;
    float top = 1180.0f;
    int viewSteps = 32;
    int shadowSteps = 6;
    bool operator==(const Settings&) const = default;
  };
  Settings settings, editing;
  bool dirty = true;
  unsigned int bakeCount = 0;
  etna::Image noise, clouds, sky;
  etna::Sampler repeat, clamp;
  etna::ComputePipeline noisePass, cloudPass, skyPass;
};
