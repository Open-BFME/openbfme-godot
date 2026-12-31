// OpenBFME. GPL-3.0.
#pragma once

class Object;
class HordeContain;

// Enhanced only. Before taking a stride, the later leader may splice
// a faster way around a crossing into a direct march or yield in place.
// The order and its destination stay intact.
float friendlyCrossingSpeed(const Object &leader, const HordeContain &rank, float speed);
