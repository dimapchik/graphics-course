add_executable(terrain main.cpp App.cpp Island.cpp MaterialMaps.cpp)
target_link_libraries(terrain PRIVATE glfw etna glm::glm wsi gui tinygltf)
target_add_shaders(terrain
  shaders/height.comp
  shaders/island.vert
  shaders/island.frag
)
