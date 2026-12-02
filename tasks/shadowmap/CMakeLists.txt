# shadowmap is the course sample; this target is the standalone assignment.
add_executable(sun_shadows main.cpp App.cpp Landscape.cpp)
target_link_libraries(sun_shadows PRIVATE glfw etna glm::glm wsi gui)
target_add_shaders(sun_shadows
  shaders/landscape.vert
  shaders/gbuffer.frag
  shaders/fullscreen.vert
  shaders/lighting.frag
  shaders/moments.frag
)
