#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "model/Index.h"
#include "module_new.h"

namespace model {
// What a block was like when it was copied. The pool gives a deleted module's name and object to the next one of its type,
// so neither can be used to find the original later.
struct CopiedModulation {
  std::shared_ptr<Module> source;
  // Tells whether the source is still the same modulator. See Module::times_retired.
  int source_times_retired;
  std::string parameter_name;
  float amount;
  float bipolar;
  // The ones of its amount.
  std::vector<CopiedModulation> modulations;
};

struct CopiedBlock {
  std::string type;
  Index index;
  std::map<std::string, float> values;
  std::vector<CopiedModulation> modulations;
};
} // namespace model
