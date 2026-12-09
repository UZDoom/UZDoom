if ( WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" )
	# clang on windows is stupid
	# https://github.com/llvm/llvm-project/issues/102982
	set( CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-reserved-identifier -Wreserved-macro-identifier")
	set( CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-reserved-identifier -Wreserved-macro-identifier")
endif()

add_subdirectory(miniz)
# GME is not currently released in a way that's conducive to using as a system
# library. Nevertheless at least one person tried, and so the ability to use a
# system copy exists soley to placate people following distro guidelines to the
# letter without regard as to why the vendored copy is forced.
# [Blzut3] Commented out per request from Graf Zahl.
#option(FORCE_INTERNAL_GME "Use internal gme (it is highly unlikely this should be turned off)" ON)
#mark_as_advanced(FORCE_INTERNAL_GME GME_INCLUDE_DIR GME_LIBRARY)
#find_package(GME QUIET)
#if(GME_FOUND AND NOT FORCE_INTERNAL_GME)
#	message(STATUS "Using system gme library, includes found at ${GME_INCLUDE_DIRS}")
#	set_property(TARGET gme PROPERTY IMPORTED_GLOBAL TRUE)
#	determine_package_config_dependency(ZMUSIC_PACKAGE_DEPENDENCIES TARGET gme MODULE GME)
#else()
#	message(STATUS "Using internal gme library")
	# Use MAME as it's a balanced emulator: well-accurate, but doesn't eats lot of CPU
	# Nuked OPN2 is very accurate emulator, but it eats too much CPU for the workflow
	set(GME_YM2612_EMU "Nuked" CACHE STRING "Which YM2612 emulator to use: \"Nuked\" (LGPLv2.1+), \"MAME\" (GPLv2+), or \"GENS\" (LGPLv2.1+)")
	mark_as_advanced(GME_YM2612_EMU)
	add_subdirectory(game-music-emu SYSTEM)
#endif()

add_subdirectory(dumb SYSTEM)
add_subdirectory(adlmidi SYSTEM)
add_subdirectory(opnmidi SYSTEM)
add_subdirectory(timidity SYSTEM)
add_subdirectory(timidityplus SYSTEM)
add_subdirectory(wildmidi SYSTEM)
add_subdirectory(oplsynth SYSTEM)
add_subdirectory(libxmp SYSTEM)

# do we really need to disable all of the stuff that's on by default?
set(enable-alsa OFF CACHE BOOL "" FORCE)
set(enable-aufile OFF CACHE BOOL "" FORCE)
set(enable-coreaudio OFF CACHE BOOL "" FORCE)
set(enable-coremidi OFF CACHE BOOL "" FORCE)
set(enable-dart OFF CACHE BOOL "" FORCE)
set(enable-dbus OFF CACHE BOOL "" FORCE)
set(enable-dsound OFF CACHE BOOL "" FORCE)
set(enable-framework OFF CACHE BOOL "" FORCE)
set(enable-ipv6 OFF CACHE BOOL "" FORCE)
set(enable-jack OFF CACHE BOOL "" FORCE)
set(enable-kai OFF CACHE BOOL "" FORCE)
set(enable-ladspa OFF CACHE BOOL "" FORCE)
set(enable-libinstpatch OFF CACHE BOOL "" FORCE)
set(enable-libsndfile OFF CACHE BOOL "" FORCE)
set(enable-midishare OFF CACHE BOOL "" FORCE)
set(enable-native-dls OFF CACHE BOOL "" FORCE)
set(enable-network OFF CACHE BOOL "" FORCE)
set(enable-openmp OFF CACHE BOOL "" FORCE)
set(enable-oss OFF CACHE BOOL "" FORCE)
set(enable-pipewire OFF CACHE BOOL "" FORCE)
set(enable-pulseaudio OFF CACHE BOOL "" FORCE)
set(enable-readline OFF CACHE BOOL "" FORCE)
set(enable-sdl3 OFF CACHE BOOL "" FORCE)
set(enable-systemd OFF CACHE BOOL "" FORCE)
set(enable-wasapi OFF CACHE BOOL "" FORCE)
set(enable-waveout OFF CACHE BOOL "" FORCE)
set(enable-winmidi OFF CACHE BOOL "" FORCE)
set(osal "cpp11" CACHE STRING "" FORCE)
add_subdirectory(fluidsynth EXCLUDE_FROM_ALL SYSTEM)
set_property(TARGET fluidsynth PROPERTY ENABLE_EXPORTS ON)
