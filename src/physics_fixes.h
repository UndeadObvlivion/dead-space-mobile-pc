// Movement and physics that depended on the frame rate in the original game (made for 30 to 60 frames a second),
// and things that fell out of the level.
#pragma once
#include "memory.h"
#include "objects.h"

namespace physics_fixes {

struct Hit {
    bool hit = false;
    float at = 1;  // 0..1 along the way
    objs::Vec3 normal;
};
// A ray (radius 0) or a ball through the level, as GameObject::snapToFloor does it.
Hit sweep(u32 world, objs::Vec3 from, objs::Vec3 to, float radius, u32 group, u32 mask);

void world_destroyed();  // the level is being deleted: forget its objects
void install();
void update(u32 world, int dt_ms);  // every player update

}  // namespace physics_fixes
