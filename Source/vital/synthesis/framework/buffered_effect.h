/* Copyright 2013-2019 Matt Tytel
 *
 * vital is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * vital is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with vital.  If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

#include <memory>

namespace vital {

// One effect's audio memory, detached from the effect.
struct EffectBuffers {
  virtual ~EffectBuffers() = default;
};

enum class InitialBuffers {
  kAllocated,
  kNone
};

// An effect whose audio memory can be handed over and taken back while the engine runs. Every effect exists for every
// voice whether or not it's in use, so only the ones in use should hold memory. Without buffers an effect is silent.
class BufferedEffect {
public:
  virtual ~BufferedEffect() = default;

  // Allocates zeroed buffers without touching the effect's own, so it can run while audio does.
  virtual std::unique_ptr<EffectBuffers> makeBuffers() const = 0;

  // Whether the buffers are the size this effect needs now. The sample rate can change between making and installing.
  virtual bool fits(const EffectBuffers& buffers) const = 0;

  // Installs the given buffers, or none if null, and gives back the previous ones. The audio thread must not be
  // processing. The caller frees what it gets back, which can wait until audio is running again.
  virtual void swapBuffers(std::unique_ptr<EffectBuffers>& buffers) = 0;
};
} // namespace vital
