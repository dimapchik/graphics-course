add_executable(skybox main.cpp App.cpp Landscape.cpp Sky.cpp)
target_link_libraries(skybox PRIVATE glfw etna glm::glm wsi gui)
target_add_shaders(skybox
  shaders/noise.comp
  shaders/clouds.comp
  shaders/sky.comp
  shaders/landscape.vert
  shaders/gbuffer.frag
  shaders/fullscreen.vert
  shaders/lighting.frag
)
