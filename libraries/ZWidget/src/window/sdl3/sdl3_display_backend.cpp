#include "sdl3_display_backend.h"
#include "sdl3_display_window.h"
#include "window/window.h"
#include <cstring>
#include <stdexcept>
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_joystick.h>

SDL3DisplayBackend::SDL3DisplayBackend()
{
	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD))
		throw std::runtime_error(std::string("Unable to initialize SDL:") + SDL_GetError());

	SDL3DisplayWindow::PaintEventNumber = SDL_RegisterEvents(1);
	SDL3DisplayWindow::NotifyEventNumber = SDL_RegisterEvents(1);
	SDL3DisplayWindow::TimerEventNumber = SDL_RegisterEvents(1);

#if !defined(WIN32) && !defined(__APPLE__)
	const char* driver = SDL_GetCurrentVideoDriver();
	if (driver && std::strcmp(driver, "x11") == 0)
	{
		SDL_DisplayID primaryDisplay = SDL_GetPrimaryDisplay();
		if (primaryDisplay != 0)
		{
			float scale = SDL_GetDisplayContentScale(primaryDisplay);
			if (scale > 0.0f)
			{
				UIScale = scale;
			}
		}
	}
#endif

	int count = 0;
	SDL_JoystickID* joysticks = SDL_GetJoysticks(&count);
	if (joysticks)
	{
		for (int i = 0; i < count; i++)
		{
			if (SDL_IsGamepad(joysticks[i]))
			{
				SDL_OpenGamepad(joysticks[i]);
			}
		}
		SDL_free(joysticks);
	}
}

std::unique_ptr<DisplayWindow> SDL3DisplayBackend::Create(DisplayWindowHost* windowHost, DisplayWindow* owner, RenderAPI renderAPI, struct WindowParams params)
{
	return std::make_unique<SDL3DisplayWindow>(windowHost, static_cast<SDL3DisplayWindow*>(owner), renderAPI, UIScale, params);
}

void SDL3DisplayBackend::ProcessEvents()
{
	SDL3DisplayWindow::ProcessEvents();
}

void SDL3DisplayBackend::RunLoop()
{
	SDL3DisplayWindow::RunLoop();
}

void SDL3DisplayBackend::ExitLoop()
{
	SDL3DisplayWindow::ExitLoop();
}

Size SDL3DisplayBackend::GetScreenSize()
{
	SDL_Rect rect = {};
	SDL_DisplayID primaryDisplay = SDL_GetPrimaryDisplay();
	if (primaryDisplay == 0 || !SDL_GetDisplayBounds(primaryDisplay, &rect))
		throw std::runtime_error(std::string("Unable to get screen size:") + SDL_GetError());

	return Size(rect.w / UIScale, rect.h / UIScale);
}

void* SDL3DisplayBackend::StartTimer(int timeoutMilliseconds, std::function<void()> onTimer)
{
	return SDL3DisplayWindow::StartTimer(timeoutMilliseconds, std::move(onTimer));
}

void SDL3DisplayBackend::StopTimer(void* timerID)
{
	SDL3DisplayWindow::StopTimer(timerID);
}
