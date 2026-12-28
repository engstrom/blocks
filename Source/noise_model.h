#pragma once
#include "module_new.h"

namespace model {
class NoiseModel: public Block {
public:
  NoiseModel(int number): Block("noise", number) {
    add({ .name = "level", .default_value = 1.0, .value_scale = ValueScale::kQuadratic }); 
    add({ .name = "pan", .min = -1.0 }); 
  }
};
}
