/*
** findfile.cpp
**
** Wrapper around the native directory scanning API
**
**---------------------------------------------------------------------------
**
** Copyright 1998-2016 Marisa Heit
** Copyright 2005-2020 Christoph Oelckers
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

#include <cstring>

#ifdef __unix__
#include <dirent.h>
#include <sys/stat.h>
#endif // __unix__

#include "c_console.h"
#include "c_cvars.h"
#include "cmdlib.h"
#include "configfile.h"
#include "findfile.h"
#include "fs_findfile.h"
#include "m_misc.h"
#include "printf.h"
#include "zstring.h"

CUSTOM_CVARD(Int, i_exit_on_not_found, REQUIRE_DEFAULT, CVAR_ARCHIVE|CVAR_GLOBALCONFIG, "Exits game if a specified file is not found") {
	int masked = self & REQUIRE_ALL;
	if (self != masked) self = masked;
};

#ifdef _WIN32
static constexpr char PATH_SEPARATOR = ';';
#else
static constexpr char PATH_SEPARATOR = ':';
#endif

//==========================================================================
//
// D_AddFile
//
//==========================================================================

bool D_AddFile(std::vector<FileSys::ResourceName>& wadfiles, const char* file, bool check, int position, FConfigFile* config, bool optional)
{
	if (file == nullptr || *file == '\0')
	{
		return false;
	}
#ifdef __unix__
	// Confirm file exists in filesystem.
	struct stat info;
	bool found = stat(file, &info) == 0;
	FString fullpath = file;
	if (!found)
	{
		// File not found, so split file into path and filename so we can enumerate the path for the file.
		auto lastindex = fullpath.LastIndexOf("/");
		FString basepath = fullpath.Left(lastindex);
		FString filename = fullpath.Right(fullpath.Len() - lastindex - 1);

		// Proceed only if locating a file (i.e. `file` isn't a path to just a directory.)
		if (filename.IsNotEmpty())
		{
			DIR *d;
			struct dirent *dir;
			d = opendir(basepath.GetChars());
			if (d)
			{
				while ((dir = readdir(d)) != NULL)
				{
					if (filename.CompareNoCase(dir->d_name) == 0)
					{
						found = true;
						filename = dir->d_name;
						fullpath = basepath << "/" << filename;
						file = fullpath.GetChars();
						break;
					}
				}
				closedir(d);
				if (!found)
				{
					DPrintf(DMSG_WARNING, "Can't find file '%s' in '%s'\n", filename.GetChars(), basepath.GetChars());
					return false;
				}
			}
			else
			{
				DPrintf(DMSG_WARNING, "Can't open directory '%s'\n", basepath.GetChars());
				return false;
			}
		}
	}
#endif

	if (check && !DirEntryExists(file))
	{
		const char* f = BaseFileSearch(file, ".wad", false, config);
		if (f == nullptr)
		{
			Printf("Can't find '%s'\n", file);
			return false;
		}
		file = f;
	}

	std::string f = file;
	for (auto& c : f) if (c == '\\') c = '/';
	if (position == -1) wadfiles.push_back({ f, optional });
	else wadfiles.insert(wadfiles.begin() + position, { f, optional });
	return true;
}

//==========================================================================
//
// D_AddWildFile
//
//==========================================================================

void D_AddWildFile(std::vector<FileSys::ResourceName>& wadfiles, const char* value, const char *extension, FConfigFile* config, bool optional)
{
	if (value == nullptr || *value == '\0')
	{
		return;
	}

	const char* wadfile = BaseFileSearch(value, extension, false, config);

	if (wadfile != nullptr)
	{
		D_AddFile(wadfiles, wadfile, true, -1, config, optional);
		return;
	}

	// Try pattern matching
	FileSys::FileList list;
	auto path = ExtractFilePath(value);
	auto name = ExtractFileBase(value, true);
	if (path.IsEmpty()) path = ".";

	bool found = false;
	if (FileSys::ScanDirectory(list, path.GetChars(), name.GetChars(), true))
	{
		for(auto& entry : list)
		{
			D_AddFile(wadfiles, entry.FilePath.c_str(), true, -1, config, optional);
			found = true;
		}
	}

	if (!found)
	{
		if (optional)
		{
			D_FileNotFound(REQUIRE_OPTFILE, "optional wad", value);
		}
		else
		{
			D_FileNotFound(REQUIRE_FILE, "wad", value);
		}
	}
}

//==========================================================================
//
// D_AddConfigWads
//
// Adds all files in the specified config file section.
//
//==========================================================================

void D_AddConfigFiles(std::vector<FileSys::ResourceName>& wadfiles, const char* section, const char* extension, FConfigFile *config, bool optional)
{
	if (config && config->SetSection(section))
	{
		FString key;
		FString value;
		FConfigFile::Position pos;

		while (config->NextInSection(key, value))
		{
			if (key.IsEqualNoCase(FConfigFile::Tokens::path))
			{
				// D_AddWildFile resets config's position, so remember it
				config->GetPosition(pos);
				D_AddWildFile(wadfiles, ExpandEnvVars(value.GetChars()).GetChars(), extension, config, optional);
				// Reset config's position to get next wad
				config->SetPosition(pos);
			}
		}
	}
}

//==========================================================================
//
// D_AddDirectory
//
// Add all .wad files in a directory. Does not descend into subdirectories.
//
//==========================================================================

void D_AddDirectory(std::vector<FileSys::ResourceName>& wadfiles, const char* dir, const char *filespec, FConfigFile* config, bool optional)
{
	FileSys::FileList list;
	if (FileSys::ScanDirectory(list, dir, "*.wad", true))
	{
		for (auto& entry : list)
		{
			if (!entry.isDirectory)
			{
				D_AddFile(wadfiles, entry.FilePath.c_str(), true, -1, config, optional);
			}
		}
	}
}

static FString BFSwad; // outside the function to evade C++'s insane rules for constructing static variables inside functions.

//==========================================================================
//
// BaseFileSearch
//
// If a file does not exist at <file>, looks for it in the directories
// specified in the config file. Returns the path to the file, if found,
// or nullptr if it could not be found.
//
//==========================================================================

const char* _BaseFileSearch(FString prefix, const char*file, const char* ext, bool lookfirstinprogdir, FConfigFile* config)
{
	if (file == nullptr || *file == '\0')
	{
		return nullptr;
	}

	if (lookfirstinprogdir)
	{
		BFSwad = prefix / progdir / file;
		DEBUG_LOG("%s", BFSwad.GetChars());
		if (DirEntryExists(BFSwad.GetChars()))
		{
			return BFSwad.GetChars();
		}
	}

	BFSwad = prefix / file;
	if (DirEntryExists(BFSwad.GetChars()))
	{
		DEBUG_LOG("%s", BFSwad.GetChars());
		return BFSwad.GetChars();
	}

	if (config != nullptr && config->SetSection("FileSearch.Directories"))
	{
		FString key;
		FString value;

		while (config->NextInSection(key, value))
		{
			if (key.IsEqualNoCase(FConfigFile::Tokens::path))
			{
				FString dir;

				dir = NicePath(value.GetChars());
				if (dir.IsNotEmpty())
				{
					BFSwad = prefix / dir / file;
					DEBUG_LOG("%s", BFSwad.GetChars());
					if (DirEntryExists(BFSwad.GetChars()))
					{
						return BFSwad.GetChars();
					}
				}
			}
			else if (key.IsEqualNoCase(FConfigFile::Tokens::recursive_path))
			{
				FString dir = prefix / NicePath(value.GetChars());
				DEBUG_LOG("%s", dir.GetChars());
				if (dir.IsNotEmpty())
				{
					if (dir.Back() == '/')
						dir.Truncate(dir.Len() - 1);

					// Folders can't be used here since those are going to be checked
					// recursively, so only find actual files.
					FString path = RecursiveFileExists(dir, file);
					DEBUG_LOG("%s", path.GetChars());
					if (path.IsNotEmpty())
					{
						return path.GetChars();
					}
				}
			}
			else if (key ==  FConfigFile::Tokens::pathlist)
			{
				FString dir;
				TArray<FString> dirlist = ExpandEnvVars(value.GetChars()).Split(PATH_SEPARATOR, FString::TOK_SKIPEMPTY);

				for (FString& dirname : dirlist)
				{
					dir = NicePath(dirname.GetChars());
					if (dir.IsNotEmpty())
					{
						BFSwad = prefix / dir / file;
						DEBUG_LOG("%s", BFSwad.GetChars());
						if (DirEntryExists(BFSwad.GetChars()))
						{
							return BFSwad.GetChars();
						}
					}
				}
			}
		}
	}

	// Retry, this time with a default extension
	if (ext != nullptr)
	{
		FString tmp = file;
		DefaultExtension(tmp, ext);
		return BaseFileSearch(tmp.GetChars(), nullptr, lookfirstinprogdir, config);
	}

	return nullptr;
}


const char* BaseFileSearch(const char* file, const char* ext, bool lookfirstinprogdir, FConfigFile* config)
{
	if (file == nullptr || *file == '\0')
	{
		return nullptr;
	}

	const char *prefix = nullptr;

#ifdef __linux__
	prefix = getenv("APPDIR");
#endif

	if (prefix)
	{
		auto result = _BaseFileSearch(prefix, file, ext, lookfirstinprogdir, config);
		if (result) return result;
	}

	return _BaseFileSearch("", file, ext, lookfirstinprogdir, config);
}


//==========================================================================
//
// D_FileNotFound
//
// Prints warning that a file is not found. If test flag in
// i_exit_on_not_found is set, exits game with fatal error.
//
//==========================================================================

void D_FileNotFound(EFileRequirements test, const char* type, const char* file)
{
	Printf(TEXTCOLOR_ORANGE " %s not found: %s\n", type, file);

	if (!(i_exit_on_not_found & test)) return;

	I_FatalError(
		"Cannot find %s \'%s\'\n"
		"To ignore this error and continue, set cvar i_exit_on_not_found to %d\n"
	, type, file, i_exit_on_not_found-test);
}
