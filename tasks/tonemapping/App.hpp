#pragma once

#include <etna/PerFrameCmdMgr.hpp>
#include <etna/Window.hpp>
#include "gui/ImGuiRenderer.hpp"
#include "wsi/OsWindowingManager.hpp"
#include "Island.hpp"
#include "Sky.hpp"
#include "ToneMapping.hpp"

class App
{
public:
  App();
  ~App();
  void run();

private:
  void resize(glm::uvec2 size);
  void updateCamera(float dt);
  void drawGui();
  void drawFrame(float dt);
  void releaseGui();

  OsWindowingManager windowing;
  std::unique_ptr<OsWindow> window;
  std::unique_ptr<etna::Window> swapchain;
  std::unique_ptr<etna::PerFrameCmdMgr> commands;
  std::unique_ptr<Island> island;
  std::unique_ptr<Sky> sky;
  std::unique_ptr<ToneMapping> toneMapping;
  std::unique_ptr<ImGuiRenderer> gui;
  Camera camera;
  vk::Extent2D extent{};
  vk::Format guiFormat = vk::Format::eUndefined;
  glm::uvec2 framebufferSize{};
  bool needsResize = true;
};
