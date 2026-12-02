#pragma once

#include <etna/PerFrameCmdMgr.hpp>
#include <etna/Window.hpp>
#include "gui/ImGuiRenderer.hpp"
#include "wsi/OsWindowingManager.hpp"
#include "Landscape.hpp"

class App
{
public:
  App();
  ~App();
  void run();

private:
  void resize(glm::uvec2 size);
  void updateCamera(float dt);
  void drawFrame();
  void releaseGui();

  OsWindowingManager windowing;
  std::unique_ptr<OsWindow> window;
  std::unique_ptr<etna::Window> swapchain;
  std::unique_ptr<etna::PerFrameCmdMgr> commands;
  std::unique_ptr<Landscape> landscape;
  std::unique_ptr<ImGuiRenderer> gui;
  Camera camera;
  vk::Extent2D extent{};
  vk::Format guiFormat = vk::Format::eUndefined;
  glm::uvec2 framebufferSize{};
  bool needsResize = true;
};
