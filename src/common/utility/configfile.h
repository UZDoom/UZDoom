/*
** configfile.h
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 1998-2016 Marisa Heit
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

#ifndef __CONFIGFILE_H__
#define __CONFIGFILE_H__

#include <stdio.h>
#include "files.h"
#include "zstring.h"



class FConfigFile
{
public:
	FConfigFile ();
	FConfigFile (const char *pathname);
	FConfigFile (const FConfigFile &other);
	virtual ~FConfigFile ();

	void ClearConfig ();
	FConfigFile &operator= (const FConfigFile &other);

	class Tokens
	{
	public:
		static const inline FString path = FString("Path");
		static const inline FString pathlist = FString("PathList");
		static const inline FString recursive_path = FString("RecursivePath");
		static const inline FString iwad_search_directories = FString("IWADSearch.Directories");
		static const inline FString name = FString("Name");
		static const inline FString command = FString("Command");
		static const inline FString empty = FString("");
	};

	bool HaveSections() const { return Sections != NULL; }
	void CreateSectionAtStart (const FString& name);
	void MoveSectionToStart (const FString& name);
	void SetSectionNote (const FString& section, const FString& note);
	void SetSectionNote (const FString& note);
	bool SetSection (const FString& section, bool allowCreate=false);
	bool SetFirstSection ();
	bool SetNextSection ();
	const char *GetCurrentSection () const;
	void ClearCurrentSection ();
	bool DeleteCurrentSection ();
	void ClearKey (const FString& key);

	bool SectionIsEmpty ();
	bool NextInSection(FString& key, FString& value);
	const FString& GetValueForKey(const FString& key) const;
	void SetValueForKey(const FString& key, const FString& value, bool duplicates = false);

	void EnsureValueForKey(const FString& key, const FString& value);

	const FString& GetPathName() const { return PathName; }
	void ChangePathName(const FString& path);

	void LoadConfigFile ();
	bool WriteConfigFile () const;

protected:
	virtual void WriteCommentHeader (FileWriter *file) const;

	uint8_t *ReadLine (TArray<uint8_t> &string, FileReader *file) const;
	bool ReadConfig (FileReader *file);
	static FString GenerateEndTag(const FString& value);
	void RenameSection(const FString& oldname, const FString& newname) const;

	bool OkayToWrite;
	bool FileExisted;
	mutable bool QueueWrite;

private:
	struct FConfigEntry final
	{
		FConfigEntry* Next = nullptr;

		FString Key;
		FString Value;

		void SetValue (const FString& val);
		FConfigEntry() = default;
		~FConfigEntry() = default;
	};
	struct FConfigSection
	{
		FString SectionName;
		FConfigEntry* RootEntry = nullptr;
		FConfigEntry** LastEntryPtr = nullptr;
		FConfigSection* Next = nullptr;
		FString Note;
		//char Name[1];	// + length of name
	};

	FConfigSection* Sections = nullptr;
	FConfigSection **LastSectionPtr;
	FConfigSection *CurrentSection = nullptr;
	FConfigEntry *CurrentEntry = nullptr;
	FString PathName;

	FConfigSection *FindSection (const FString& name) const;
	FConfigEntry *FindEntry (FConfigSection* section, const FString& key) const;
	FConfigSection *NewConfigSection (const FString& name);
	FConfigEntry *NewConfigEntry (FConfigSection* section, const FString& key, const FString& value);
	FConfigEntry *ReadMultiLineValue (FileReader* file, FConfigSection *section, const FString& key, const FString& terminator);
	void SetSectionNote (FConfigSection* section, const FString& note);

public:
	class Position
	{
		friend class FConfigFile;

		FConfigSection* Section = nullptr;
		FConfigEntry* Entry = nullptr;
	};

	void GetPosition (Position &pos) const;
	void SetPosition (const Position &pos);
};

#endif //__CONFIGFILE_H__
