#include "App.hpp"

#include <etna/Etna.hpp>
#include <etna/GlobalContext.hpp>
#include <etna/Profiling.hpp>
#include <GLFW/glfw3.h>
#include <imgui.h>

#include <algorithm>

App::App()
{
  const auto extensions = windowing.getRequiredVulkanInstanceExtensions();
  const std::array deviceExtensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  etna::initialize(etna::InitParams{
    .applicationName = "Landscape tone mapping",
    .applicationVersion = VK_MAKE_VERSION(1, 0, 0),
    .instanceExtensions = extensions,
    .deviceExtensions = deviceExtensions,
    .numFramesInFlight = 1});
  auto& ctx = etna::get_context();
  window =
    windowing.createWindow(OsWindow::CreateInfo{.resolution = {1280, 720}, .resizeable = true});
  glfwSetWindowTitle(window->native(), "Landscape tone mapping");
  commands = ctx.createPerFrameCmdMgr();
  swapchain = ctx.createWindow({.surface = window->createVkSurface(ctx.getInstance())});
  toneMapping = std::make_unique<ToneMapping>();
  island = std::make_unique<Island>();
  sky = std::make_unique<Sky>();
  camera.zNear = 0.1f;
  camera.zFar = 3000.0f;
  camera.lookAt({63.0f, 39.0f, 76.0f}, {0, 20, 0}, {0, 1, 0});
}

void App::releaseGui()
{
  if (gui)
  {
    // The course renderer shuts down its backends; the ImGui context is owned separately.
    auto* context = ImGui::GetCurrentContext();
    gui.reset();
    ImGui::DestroyContext(context);
  }
}

App::~App()
{
  ETNA_CHECK_VK_RESULT(etna::get_context().getDevice().waitIdle());
  releaseGui();
}

void App::resize(glm::uvec2 size)
{
  ETNA_CHECK_VK_RESULT(etna::get_context().getDevice().waitIdle());
  extent = swapchain->recreateSwapchain(
    {.resolution = {size.x, size.y},
     .vsync = true,
     .autoGamma = false, // Prefer an sRGB attachment for hardware encoding.
     .numFramesInFlight = static_cast<uint32_t>(commands->getCmdBufferCount())});
  const auto format = swapchain->getCurrentFormat();
  toneMapping->resize(extent, format);
  island->resize(extent, ToneMapping::HDR_FORMAT);
  if (format != guiFormat)
  {
    releaseGui();
    gui = std::make_unique<ImGuiRenderer>(format);
    ImGuiRenderer::enableImGuiForWindow(window->native());
    ImGui::GetIO().IniFilename = nullptr;
    guiFormat = format;
  }
  framebufferSize = size;
  needsResize = false;
}

void App::updateCamera(float dt)
{
  auto& io = ImGui::GetIO();
  if (glfwGetWindowAttrib(window->native(), GLFW_FOCUSED) != GLFW_TRUE)
    window->captureMouse = false;
  else if (
    window->mouse[MouseButton::mbRight] == ButtonState::Rising &&
    (window->captureMouse || !io.WantCaptureMouse))
    window->captureMouse = !window->captureMouse;
  if (window->captureMouse)
  {
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
    const auto delta = window->mouse.capturedPosDelta;
    camera.rotate(-0.1f * delta.y, -0.1f * delta.x);
  }
  else
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;

  if (io.WantCaptureKeyboard || glfwGetWindowAttrib(window->native(), GLFW_FOCUSED) != GLFW_TRUE)
    return;
  const auto down = [this](KeyboardKey key) {
    return static_cast<float>(is_held_down(window->keyboard[key]));
  };
  auto direction = camera.forward() * (down(KeyboardKey::kW) - down(KeyboardKey::kS)) +
    camera.right() * (down(KeyboardKey::kD) - down(KeyboardKey::kA));
  direction.y += down(KeyboardKey::kR) - down(KeyboardKey::kF);
  if (glm::dot(direction, direction) > 0.0001f)
    camera.move(
      glm::normalize(direction) * dt *
      (is_held_down(window->keyboard[KeyboardKey::kLeftShift]) ? 48.0f : 12.0f));
}

void App::run()
{
  double previous = windowing.getTime();
  while (!window->isBeingClosed())
  {
    windowing.poll();
    if (window->isBeingClosed() || window->keyboard[KeyboardKey::kEscape] == ButtonState::Rising)
      break;
    glm::ivec2 size{};
    glfwGetFramebufferSize(window->native(), &size.x, &size.y);
    if (
      size.x == 0 || size.y == 0 ||
      glfwGetWindowAttrib(window->native(), GLFW_ICONIFIED) == GLFW_TRUE)
    {
      glfwWaitEventsTimeout(0.1);
      previous = windowing.getTime();
      continue;
    }
    if (needsResize || glm::uvec2(size) != framebufferSize)
      resize(glm::uvec2(size));
    const double now = windowing.getTime();
    gui->nextFrame();
    ImGui::NewFrame();
    const float dt = static_cast<float>(now - previous);
    drawGui();
    updateCamera(std::min(dt, 0.1f));
    previous = now;
    ImGui::Render();
    drawFrame(dt);
    FrameMark;
  }
}

void App::drawGui()
{
  if (!ImGui::GetIO().WantCaptureKeyboard)
  {
    if (window->keyboard[KeyboardKey::kT] == ButtonState::Rising)
      toneMapping->toggle();
    if (window->keyboard[KeyboardKey::kM] == ButtonState::Rising)
      toneMapping->toggleSharedMemory();
  }

  ImGui::SetNextWindowPos({12, 12}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Landscape", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
  {
    ImGui::PushItemWidth(125.0f);
    if (ImGui::CollapsingHeader("Tone mapping settings", ImGuiTreeNodeFlags_DefaultOpen))
      toneMapping->drawGui();
    if (ImGui::CollapsingHeader("Terrain"))
      island->drawGui();
    if (ImGui::CollapsingHeader("Skybox"))
      sky->drawGui();
    ImGui::PopItemWidth();
    ImGui::Separator();
    ImGui::TextUnformatted("RMB: mouse look | WASD: fly\nR/F: rise/descend | Shift: faster");
  }
  ImGui::End();
}

void App::drawFrame(float dt)
{
  auto cmd = commands->acquireNext();
  etna::begin_frame();
  auto frame = swapchain->acquireNext();
  if (frame)
  {
    auto [image, view, available, ready] = *frame;
    ETNA_CHECK_VK_RESULT(cmd.begin(vk::CommandBufferBeginInfo{}));
    sky->bakeIfNeeded(cmd);
    const auto& hdr = toneMapping->target();
    island->render(cmd, hdr.get(), hdr.getView({}), camera, *sky);
    toneMapping->draw(cmd, image, view, dt);

    // The GUI pass loads the LDR color produced by tone mapping.
    const vk::MemoryBarrier2 colorReady{
      .srcStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
      .srcAccessMask = vk::AccessFlagBits2::eColorAttachmentWrite,
      .dstStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
      .dstAccessMask =
        vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite};
    cmd.pipelineBarrier2(vk::DependencyInfo{
      .dependencyFlags = vk::DependencyFlagBits::eByRegion,
      .memoryBarrierCount = 1,
      .pMemoryBarriers = &colorReady});
    gui->render(cmd, {{0, 0}, extent}, image, view, ImGui::GetDrawData());
    etna::set_state(
      cmd,
      image,
      vk::PipelineStageFlagBits2::eColorAttachmentOutput,
      {},
      vk::ImageLayout::ePresentSrcKHR,
      vk::ImageAspectFlagBits::eColor);
    etna::flush_barriers(cmd);
    ETNA_READ_BACK_GPU_PROFILING(cmd);
    ETNA_CHECK_VK_RESULT(cmd.end());
    auto done = commands->submit(cmd, available, std::move(ready));
    needsResize = !swapchain->present(done, view);
  }
  else
    needsResize = true;
  etna::end_frame();
}
