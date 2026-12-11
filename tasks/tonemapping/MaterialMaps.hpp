#pragma once

#include <etna/Image.hpp>

// Four square tiles stacked vertically in sand, grass, rock, snow order.
etna::Image load_material_array(const char* path, vk::Format format, int channels);
