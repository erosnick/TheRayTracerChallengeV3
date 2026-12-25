#include "ShadowWorld.h"

#include <iostream>

using namespace raytracer;

int main()
{
    const ShadowWorld world(defaultWorld());
    const bool shadowed = world.isShadowed(point(10, -10, 10));
    std::cout << (shadowed ? "Shadow detected\n" : "No shadow\n");
    return shadowed ? 0 : 1;
}
