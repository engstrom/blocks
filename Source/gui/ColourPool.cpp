/*
  ==============================================================================

    ColourPool.cpp
    Created: 8 May 2021 2:13:27am
    Author:  Dan German

  ==============================================================================
*/

#include "gui/ColourPool.h"
#include <algorithm>
#include <vector>

int ColourPool::getRandomId() const {
  const int fewest = *std::min_element(uses_.begin(), uses_.end());
  std::vector<int> ids;
  for (int id = 0; id < kSize; id++)
    if (uses_[id] == fewest) ids.push_back(id);
  return ids[Random().nextInt((int)ids.size())];
}

ModuleColour ColourPool::get(int id) {
  if (!exists(id)) id = getRandomId();
  uses_[id]++;
  return { colours[id], id };
}

void ColourPool::retire(int id) {
  if (exists(id) && uses_[id] > 0) uses_[id]--;
}
