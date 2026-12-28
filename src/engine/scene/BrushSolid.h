#pragma once
// A brush as an exact solid, before any cut. Only for code that works with Manifold itself.
#include <engine/scene/Object.h>
#include <manifold/manifold.h>

namespace cave {
glm::vec3 BrushSize(const Object& object);  // full size in metres, never zero
manifold::Manifold BrushSolid(const Object& object);
}
