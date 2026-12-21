#pragma once

#include <string>
#include <vector>

struct SDL_Window;

class SDL3NativeHandle
{
public:
	SDL_Window* window = nullptr;
};
