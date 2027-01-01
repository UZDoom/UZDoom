/*
** sdlglvideo.cpp
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 2005-2016 Marisa Heit
** Copyright 2005-2016 Christoph Oelckers
** Copyright 2017-2025 GZDoom Maintainers and Contributors
** Copyright 2025-2026 UZDoom Maintainers and Contributors
**
** SPDX-License-Identifier: GPL-3.0-or-later
**
**---------------------------------------------------------------------------
**
** Code written prior to 2026 is also licensed under:
**
** SPDX-License-Identifier: BSD-3-Clause
**
**---------------------------------------------------------------------------
**
*/

// HEADER FILES ------------------------------------------------------------

#include <SDL3/SDL.h>

#ifdef HAVE_VULKAN
#include <SDL3/SDL_vulkan.h>
#include <zvulkan/vulkanbuilders.h>
#include <zvulkan/vulkandevice.h>
#include <zvulkan/vulkaninstance.h>
#include <zvulkan/vulkansurface.h>
#endif

#include "basics.h"
#include "c_buttons.h"
#include "c_dispatch.h"
#include "gl_framebuffer.h"
#include "gl_sysfb.h"
#include "i_soundinternal.h"
#include "i_video.h"
#include "m_argv.h"
#include "printf.h"
#include "v_video.h"
#include "version.h"

#ifdef HAVE_GLES2
#include "gles_framebuffer.h"
#endif

#ifdef HAVE_VULKAN
#include "vulkan/system/vk_renderdevice.h"
#endif

// MACROS ------------------------------------------------------------------

// TYPES -------------------------------------------------------------------

// PUBLIC FUNCTION PROTOTYPES ----------------------------------------------

// PRIVATE FUNCTION PROTOTYPES ---------------------------------------------

// EXTERNAL DATA DECLARATIONS ----------------------------------------------

extern IVideo *Video;

EXTERN_CVAR (Int, vid_adapter)
EXTERN_CVAR (Int, vid_displaybits)
EXTERN_CVAR (Int, vid_defwidth)
EXTERN_CVAR (Int, vid_defheight)
EXTERN_CVAR (Bool, cl_capfps)
EXTERN_CVAR (Bool, vid_vsync)
EXTERN_CVAR(Bool, vk_debug)
EXTERN_FARG(glversion);

FARG(0, "Debug", "Resets window position.", "",
	"Resets the window position to the top-left corner of the screen.");

// PUBLIC DATA DEFINITIONS -------------------------------------------------

CUSTOM_CVAR(Bool, gl_debug, false, CVAR_ARCHIVE | CVAR_GLOBALCONFIG | CVAR_NOINITCALL)
{
	Printf("This won't take effect until " GAMENAME " is restarted.\n");
}
CUSTOM_CVAR(Bool, gl_es, false, CVAR_ARCHIVE | CVAR_GLOBALCONFIG | CVAR_NOINITCALL)
{
	Printf("This won't take effect until " GAMENAME " is restarted.\n");
}
CUSTOM_CVAR(Bool, vr_enable_quadbuffered, false, CVAR_ARCHIVE | CVAR_GLOBALCONFIG | CVAR_NOINITCALL)
{
	Printf("You must restart " GAMENAME " to switch quad stereo mode\n");
}
CUSTOM_CVAR(Bool, gl_control_tear, false, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
{
	vid_vsync->Callback();
}

CUSTOM_CVAR(String, vid_sdl_render_driver, "", CVAR_ARCHIVE | CVAR_GLOBALCONFIG | CVAR_NOINITCALL)
{
	Printf("This won't take effect until " GAMENAME " is restarted.\n");
}

CCMD(vid_list_sdl_render_drivers)
{
	for (int i = 0; i < SDL_GetNumRenderDrivers(); ++i)
	{
		const char *name = SDL_GetRenderDriver(i);
		if (name != nullptr)
			Printf("%s\n", name);
	}
}

#ifdef _WIN32
extern void I_ApplyWin32WindowTheme(void *hwnd, bool dark);
#endif
void I_UpdateWindowTheme();

// PRIVATE DATA DEFINITIONS ------------------------------------------------

namespace Priv
{
	SDL_Window *window;
	bool vulkanEnabled;
	bool softpolyEnabled;
	bool pendingWindowResize;
	int numberOfDisplays;
	SDL_DisplayID* displays = nullptr;
	SDL_Rect* displayBounds = nullptr;

	int getDisplayIndex(int adapter)
	{
		if (Priv::displays == nullptr || Priv::numberOfDisplays <= 0)
			return -1;
		int idx = adapter % Priv::numberOfDisplays;
		if (idx < 0) idx += Priv::numberOfDisplays;
		return idx;
	}

	SDL_DisplayID getDisplayID(int adapter)
	{
		int idx = getDisplayIndex(adapter);
		return (idx >= 0) ? Priv::displays[idx] : 0;
	}

	void updateDisplayInfo()
	{
		if (Priv::displays != nullptr) {
			SDL_free(Priv::displays);
			Priv::displays = nullptr;
		}
		Priv::displays = SDL_GetDisplays(&Priv::numberOfDisplays);
		if (Priv::displays == nullptr || Priv::numberOfDisplays <= 0) {
			Printf("%sWrong number of displays detected.\n", TEXTCOLOR_BOLD);
			Priv::numberOfDisplays = 0;
			return;
		}
		Printf("Number of detected displays %d .\n", Priv::numberOfDisplays);

		if (Priv::displayBounds != nullptr) {
			free(Priv::displayBounds);
		}
		Priv::displayBounds = (SDL_Rect*) calloc(Priv::numberOfDisplays, sizeof(SDL_Rect));

		for (int i=0; i < Priv::numberOfDisplays; i++) {
			if (!SDL_GetDisplayBounds(Priv::displays[i], &Priv::displayBounds[i])) {
				Printf("%sError getting display %d size: %s\n", TEXTCOLOR_BOLD, i, SDL_GetError());
				if (i == 0) {
					free(Priv::displayBounds);
					displayBounds = nullptr;
				}
				Priv::numberOfDisplays = i;
				return;
			}
		}
	}

	void CreateSDLWindow(SDL_WindowFlags extraFlags)
	{
		assert(Priv::window == nullptr);

		// Get displays and default display size
		updateDisplayInfo();

		int displayIdx = getDisplayIndex(vid_adapter);
		SDL_Rect* bounds = (displayIdx >= 0 && displayBounds != nullptr) ? &displayBounds[displayIdx] : nullptr;

		if (win_w <= 0 || win_h <= 0)
		{
			if (bounds != nullptr)
			{
				win_w = bounds->w * 8 / 10;
				win_h = bounds->h * 8 / 10;
			}
			else
			{
				win_w = VID_MIN_WIDTH;
				win_h = VID_MIN_HEIGHT;
			}
		}

		const bool resetPos = Args != nullptr && Args->CheckParm(FArg_0);
		const bool startFullscreen = (extraFlags & SDL_WINDOW_FULLSCREEN) != 0;
		SDL_DisplayID displayID = getDisplayID(vid_adapter);
		int xWindowPos = resetPos ? 0 : SDL_WINDOWPOS_CENTERED_DISPLAY(displayID);
		int yWindowPos = resetPos ? 0 : SDL_WINDOWPOS_CENTERED_DISPLAY(displayID);
		if (!startFullscreen && !resetPos && (win_x != -1 || win_y != -1) && displayBounds != nullptr && numberOfDisplays > 0)
		{
			const SDL_Rect winRect = { win_x, win_y, win_w, win_h };
			for (int i = 0; i < numberOfDisplays; ++i)
			{
				if (SDL_HasRectIntersection(&winRect, &displayBounds[i]))
				{
					xWindowPos = win_x;
					yWindowPos = win_y;
					break;
				}
			}
		}
		Printf("Creating window [%dx%d] on adapter %d\n", (*win_w), (*win_h), (*vid_adapter));

		FString caption;
		caption.Format(GAMENAME " %s (%s)", GetVersionString(), GetGitTime());

		const SDL_WindowFlags windowFlags = ((!startFullscreen && !resetPos && win_maximized) ? SDL_WINDOW_MAXIMIZED : 0) | SDL_WINDOW_RESIZABLE | extraFlags;
		SDL_PropertiesID props = SDL_CreateProperties();
		SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, caption.GetChars());
		SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, xWindowPos);
		SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, yWindowPos);
		SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, win_w);
		SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, win_h);
		SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, static_cast<Sint64>(windowFlags));
		Priv::window = SDL_CreateWindowWithProperties(props);
		SDL_DestroyProperties(props);

		if (Priv::window != nullptr)
		{
			// Enforce minimum size limit
			SDL_SetWindowMinimumSize(Priv::window, VID_MIN_WIDTH, VID_MIN_HEIGHT);
			I_UpdateWindowTheme();
		}
	}

	void DestroySDLWindow()
	{
		assert(Priv::window != nullptr);

		SDL_DestroyWindow(Priv::window);
		Priv::window = nullptr;

		if (Priv::displayBounds != nullptr) {
			free(Priv::displayBounds);
			Priv::displayBounds = nullptr;
		}
		if (Priv::displays != nullptr) {
			SDL_free(Priv::displays);
			Priv::displays = nullptr;
		}
	}

	void SetupPixelFormat(int multisample, const int *glver)
	{
		SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
		SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
		SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
		SDL_GL_SetAttribute(SDL_GL_STEREO, vr_enable_quadbuffered ? 1 : 0);
		if (multisample > 0) {
			SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
			SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, multisample);
		}
		if (gl_debug)
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);

		if (gl_es)
		{
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
		}
		else if (glver[0] > 2)
		{
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, glver[0]);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, glver[1]);
		}
		else
		{
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
		}
	}
}

CUSTOM_CVAR(Int, vid_adapter, 0, CVAR_ARCHIVE | CVAR_GLOBALCONFIG | CVAR_NOINITCALL)
{
	if (Priv::window != nullptr) {
		// Get displays and default display size
		Priv::updateDisplayInfo();

		if (Priv::numberOfDisplays <= 0)
			return;

		int displayIdx = Priv::getDisplayIndex(*self);
		if (displayIdx < 0 || Priv::displayBounds == nullptr)
			return;

		SDL_DisplayID displayID = Priv::displays[displayIdx];
		SDL_Rect* bounds = &Priv::displayBounds[displayIdx];

		if (win_w <= 0 || win_h <= 0)
		{
			win_w = bounds->w * 8 / 10;
			win_h = bounds->h * 8 / 10;
		}
		// Forces to set to the ini this vars to -1, so +vid_adapter keeps working the next time that the game it's launched
		win_x = -1;
		win_y = -1;

		if ((SDL_GetWindowFlags(Priv::window) & SDL_WINDOW_FULLSCREEN) != 0) {
			SDL_SetWindowFullscreen(Priv::window, false);
			SDL_SetWindowPosition(Priv::window, SDL_WINDOWPOS_CENTERED_DISPLAY(displayID), SDL_WINDOWPOS_CENTERED_DISPLAY(displayID));
			SDL_SetWindowFullscreen(Priv::window, true);
		} else {
			SDL_SetWindowSize(Priv::window, win_w, win_h);
			SDL_SetWindowPosition(Priv::window, SDL_WINDOWPOS_CENTERED_DISPLAY(displayID), SDL_WINDOWPOS_CENTERED_DISPLAY(displayID));
		}

		SDL_DisplayID currentDisplay = SDL_GetDisplayForWindow(Priv::window);
		if (currentDisplay != 0) {
			Printf("New display is %u\n", currentDisplay );
		} else {
			Printf("A problem occured trying to change of display %s\n", SDL_GetError());
		}
	}
}

class SDLVideo : public IVideo
{
public:
	SDLVideo ();
	~SDLVideo ();

	void DumpAdapters();

	DFrameBuffer *CreateFrameBuffer ();

private:
#ifdef HAVE_VULKAN
	std::shared_ptr<VulkanSurface> surface;
#endif
};

// CODE --------------------------------------------------------------------

SDL_Window *I_GetSDLWindow()
{
	return Priv::window;
}

void I_UpdateWindowTheme()
{
#ifdef _WIN32
	if (Priv::window != nullptr)
	{
		void *hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(Priv::window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
		I_ApplyWin32WindowTheme(hwnd, SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK);
	}
#endif
}

#ifdef HAVE_VULKAN
void I_GetVulkanDrawableSize(int *width, int *height)
{
	assert(Priv::vulkanEnabled);
	assert(Priv::window != nullptr);
	SDL_GetWindowSizeInPixels(Priv::window, width, height);
}

bool I_GetVulkanPlatformExtensions(unsigned int *count, const char **names)
{
	assert(Priv::vulkanEnabled);
	assert(Priv::window != nullptr);
	Uint32 sdlCount = 0;
	const char *const *sdlNames = SDL_Vulkan_GetInstanceExtensions(&sdlCount);
	if (sdlNames == nullptr)
		return false;
	if (names == nullptr)
	{
		*count = sdlCount;
		return true;
	}
	if (*count < sdlCount)
		return false;
	*count = sdlCount;
	for (Uint32 i = 0; i < sdlCount; ++i)
		names[i] = sdlNames[i];
	return true;
}

bool I_CreateVulkanSurface(VkInstance instance, VkSurfaceKHR *surface)
{
	assert(Priv::vulkanEnabled);
	assert(Priv::window != nullptr);
	return SDL_Vulkan_CreateSurface(Priv::window, instance, nullptr, surface);
}
#endif


SDLVideo::SDLVideo ()
{
#ifdef HAVE_VULKAN
	Priv::vulkanEnabled = vid_preferbackend == BACKEND_VULKAN;

	if (Priv::vulkanEnabled)
	{
		Priv::CreateSDLWindow(SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN | (vid_fullscreen ? SDL_WINDOW_FULLSCREEN : 0));

		if (Priv::window == nullptr)
		{
			Priv::vulkanEnabled = false;
		}
	}
#endif
}

SDLVideo::~SDLVideo ()
{
#ifdef HAVE_VULKAN
	surface.reset();
#endif
	if (Priv::window != nullptr)
	{
		Priv::DestroySDLWindow();
	}
}

void SDLVideo::DumpAdapters()
{
	Priv::updateDisplayInfo();
  for (int i=0; i < Priv::numberOfDisplays; i++) {
	Printf("%s%d. [%dx%d @ (%d,%d)]\n",
		vid_adapter == i ? TEXTCOLOR_BOLD : "",
		i,
		Priv::displayBounds[i].w,
		Priv::displayBounds[i].h,
		Priv::displayBounds[i].x,
		Priv::displayBounds[i].y
	  );
  }
}


DFrameBuffer *SDLVideo::CreateFrameBuffer ()
{
	SystemBaseFrameBuffer *fb = nullptr;

	// first try Vulkan, if that fails OpenGL
#ifdef HAVE_VULKAN
	if (Priv::vulkanEnabled)
	{
		try
		{
			unsigned int count = 64;
			const char* names[64];
			if (!I_GetVulkanPlatformExtensions(&count, names))
				VulkanError("I_GetVulkanPlatformExtensions failed");

			VulkanInstanceBuilder builder;
			builder.DebugLayer(vk_debug);
			for (unsigned int i = 0; i < count; i++)
				builder.RequireExtension(names[i]);
			auto instance = builder.Create();

			VkSurfaceKHR surfacehandle = nullptr;
			if (!I_CreateVulkanSurface(instance->Instance, &surfacehandle))
				VulkanError("I_CreateVulkanSurface failed");

			surface = std::make_shared<VulkanSurface>(instance, surfacehandle);
#ifdef VK_USE_PLATFORM_WIN32_KHR
			surface->Window = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(Priv::window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
#endif

			fb = new VulkanRenderDevice(nullptr, vid_fullscreen, surface);
		}
		catch (CVulkanError const &error)
		{
			surface.reset();
			if (Priv::window != nullptr)
			{
				Priv::DestroySDLWindow();
			}

			Printf(TEXTCOLOR_RED "Initialization of Vulkan failed: %s\n", error.what());
			Priv::vulkanEnabled = false;
		}
	}
#endif

	if (fb == nullptr)
	{
#ifdef HAVE_GLES2
		if (vid_preferbackend != BACKEND_OPENGL)
			fb = new OpenGLESRenderer::OpenGLFrameBuffer(0, vid_fullscreen);
		else
#endif
			fb = new OpenGLRenderer::OpenGLFrameBuffer(0, vid_fullscreen);
	}

	return fb;
}


IVideo *gl_CreateVideo()
{
	return new SDLVideo();
}


// FrameBuffer Implementation -----------------------------------------------

SystemBaseFrameBuffer::SystemBaseFrameBuffer (void *, bool fullscreen)
: DFrameBuffer (vid_defwidth, vid_defheight)
{
}

int SystemBaseFrameBuffer::GetClientWidth()
{
	int width = 0;


#ifdef HAVE_VULKAN
	assert(Priv::vulkanEnabled);
	SDL_GetWindowSizeInPixels(Priv::window, &width, nullptr);
#endif

	return width;
}

int SystemBaseFrameBuffer::GetClientHeight()
{
	int height = 0;

#ifdef HAVE_VULKAN
	assert(Priv::vulkanEnabled);
	SDL_GetWindowSizeInPixels(Priv::window, nullptr, &height);
#endif

	return height;
}

bool SystemBaseFrameBuffer::IsFullscreen ()
{
	return (SDL_GetWindowFlags(Priv::window) & SDL_WINDOW_FULLSCREEN) != 0;
}

void SystemBaseFrameBuffer::ToggleFullscreen(bool yes)
{
	const bool wasFullscreen = IsFullscreen();
	SDL_ShowWindow(Priv::window);
	if (yes != wasFullscreen)
	{
		SDL_SetWindowFullscreen(Priv::window, yes);
	}
	if (!yes && Priv::pendingWindowResize)
	{
		Priv::pendingWindowResize = false;
		SetWindowSize(win_w, win_h);
	}
}

void SystemBaseFrameBuffer::SetWindowSize(int w, int h)
{
	if (w < VID_MIN_WIDTH || h < VID_MIN_HEIGHT)
	{
		w = VID_MIN_WIDTH;
		h = VID_MIN_HEIGHT;
	}
	win_w = w;
	win_h = h;
	if (vid_fullscreen)
	{
		win_maximized = false;
		Priv::pendingWindowResize = true;
		vid_fullscreen = false;
	}
	else
	{
		win_maximized = false;
		if (SDL_GetWindowFlags(Priv::window) & SDL_WINDOW_MAXIMIZED)
		{
			SDL_RestoreWindow(Priv::window);
		}
		SDL_SetWindowSize(Priv::window, w, h);
		SDL_DisplayID displayID = Priv::getDisplayID(vid_adapter);
		SDL_SetWindowPosition(Priv::window, SDL_WINDOWPOS_CENTERED_DISPLAY(displayID), SDL_WINDOWPOS_CENTERED_DISPLAY(displayID));
		SetSize(GetClientWidth(), GetClientHeight());
		int x, y;
		SDL_GetWindowPosition(Priv::window, &x, &y);
		win_x = x;
		win_y = y;
	}
}


SystemGLFrameBuffer::SystemGLFrameBuffer(void *hMonitor, bool fullscreen)
: SystemBaseFrameBuffer(hMonitor, fullscreen)
{
	// NOTE: Core profiles were added with GL 3.2, so there's no sense trying
	// to set core 3.1 or 3.0. We could try a forward-compatible context
	// instead, but that would be too restrictive (w.r.t. shaders).
	static const int glvers[][2] = {
		{ 4, 6 }, { 4, 5 }, { 4, 4 }, { 4, 3 }, { 4, 2 }, { 4, 1 }, { 4, 0 },
		{ 3, 3 }, { 3, 2 }, { 2, 0 },
		{ 0, 0 },
	};
	int glveridx = 0;

	const char *version = Args->CheckValue(FArg_glversion);
	if (version != NULL)
	{
		double gl_version = strtod(version, NULL) + 0.01;
		int vermaj = (int)gl_version;
		int vermin = (int)(gl_version*10.0) % 10;

		while (glvers[glveridx][0] > vermaj || (glvers[glveridx][0] == vermaj &&
				glvers[glveridx][1] > vermin))
		{
			glveridx++;
			if (glvers[glveridx][0] == 0)
			{
				glveridx = 0;
				break;
			}
		}
	}

	for ( ; glvers[glveridx][0] > 0; ++glveridx)
	{
		Priv::SetupPixelFormat(0, glvers[glveridx]);
		Priv::CreateSDLWindow(SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN | (fullscreen ? SDL_WINDOW_FULLSCREEN : 0));

		if (Priv::window == nullptr)
		{
			continue;
		}

		GLContext = SDL_GL_CreateContext(Priv::window);
		if (GLContext == nullptr)
		{
			Priv::DestroySDLWindow();
		}
		else
		{
			break;
		}
	}

	if (Priv::window == nullptr)
	{
		I_FatalError("Could not create OpenGL window:\n%s\n",SDL_GetError());
	}
}

SystemGLFrameBuffer::~SystemGLFrameBuffer ()
{
	if (Priv::window)
	{
		if (GLContext)
		{
			SDL_GL_DestroyContext(GLContext);
		}

		Priv::DestroySDLWindow();
	}
}

int SystemGLFrameBuffer::GetClientWidth()
{
	int width = 0;
	SDL_GetWindowSizeInPixels(Priv::window, &width, nullptr);
	return width;
}

int SystemGLFrameBuffer::GetClientHeight()
{
	int height = 0;
	SDL_GetWindowSizeInPixels(Priv::window, nullptr, &height);
	return height;
}

void SystemGLFrameBuffer::SetVSync( bool vsync )
{
#if defined (__APPLE__)
	const GLint value = vsync ? 1 : 0;
	CGLSetParameter( CGLGetCurrentContext(), kCGLCPSwapInterval, &value );
#else
	if (vsync)
	{
		if (!gl_control_tear || !SDL_GL_SetSwapInterval(-1))
			SDL_GL_SetSwapInterval(1);
	}
	else
	{
		SDL_GL_SetSwapInterval(0);
	}
#endif
}

void SystemGLFrameBuffer::SwapBuffers()
{
	SDL_GL_SwapWindow(Priv::window);
}


void ProcessSDLWindowEvent(const SDL_WindowEvent &event)
{
	if (Priv::window == nullptr || event.windowID != SDL_GetWindowID(Priv::window))
		return;

	switch (event.type)
	{
	extern bool AppActive;

	case SDL_EVENT_WINDOW_FOCUS_GAINED:
		S_SetSoundPaused(1);
		AppActive = true;
		break;

	case SDL_EVENT_WINDOW_FOCUS_LOST:
		buttonMap.ResetButtonStates();
		S_SetSoundPaused(0);
		AppActive = false;
		break;

	case SDL_EVENT_WINDOW_MOVED:
		if (!vid_fullscreen && (Args == nullptr || !Args->CheckParm(FArg_0)))
		{
			const SDL_WindowFlags flags = SDL_GetWindowFlags(Priv::window);
			if (!(flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED)))
			{
				win_x = event.data1;
				win_y = event.data2;
			}
		}
		break;

	case SDL_EVENT_WINDOW_RESIZED:
		if (!vid_fullscreen && !Priv::pendingWindowResize && (Args == nullptr || !Args->CheckParm(FArg_0)))
		{
			const SDL_WindowFlags flags = SDL_GetWindowFlags(Priv::window);
			if (!(flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED)))
			{
				win_w = event.data1;
				win_h = event.data2;
			}
		}
		break;

	case SDL_EVENT_WINDOW_MAXIMIZED:
		if (!vid_fullscreen && !(SDL_GetWindowFlags(Priv::window) & SDL_WINDOW_FULLSCREEN) && (Args == nullptr || !Args->CheckParm(FArg_0)))
			win_maximized = true;
		break;

	case SDL_EVENT_WINDOW_RESTORED:
		if (!vid_fullscreen && !(SDL_GetWindowFlags(Priv::window) & SDL_WINDOW_FULLSCREEN) && (Args == nullptr || !Args->CheckParm(FArg_0)))
			win_maximized = false;
		break;
	}
}


// each platform has its own specific version of this function.
void I_SetWindowTitle(const char* caption)
{
	if (Priv::window == nullptr)
		return;

	if (caption)
	{
		SDL_SetWindowTitle(Priv::window, caption);
	}
	else
	{
		FString default_caption;
		default_caption.Format(GAMENAME " %s (%s)", GetVersionString(), GetGitTime());
		SDL_SetWindowTitle(Priv::window, default_caption.GetChars());
	}
}
