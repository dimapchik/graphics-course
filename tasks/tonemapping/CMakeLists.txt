add_executable(tonemapping
  main.cpp
  App.cpp
  Island.cpp
  MaterialMaps.cpp
  Sky.cpp
  ToneMapping.cpp
)

target_link_libraries(tonemapping PRIVATE glfw etna glm::glm wsi gui tinygltf)

target_add_shaders(tonemapping
  shaders/height.comp
  shaders/island.vert
  shaders/island.frag
  shaders/noise.comp
  shaders/clouds.comp
  shaders/sky.comp
  shaders/skybox.frag
  shaders/fullscreen.vert
  shaders/luminance_range.comp
  shaders/histogram.comp
  shaders/exposure.comp
  shaders/tonemap.frag
)
