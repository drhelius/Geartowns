/*
 * Geartowns - FM Towns Emulator
 * Copyright (C) 2026  Ignacio Sanchez

 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see http://www.gnu.org/licenses/
 *
 */

#ifndef MEDIA_FILE_NATIVE_H
#define MEDIA_FILE_NATIVE_H

#include <fstream>
#include "media_file.h"

class MediaFileNative : public MediaFile
{
public:
    MediaFileNative();
    virtual ~MediaFileNative();

    static bool ListDirectory(const char* path, std::vector<std::string>& folders, std::vector<std::string>& files);
    static bool GetFileInfo(const char* path, u64* size, s64* modified);
    static bool Exists(const char* path);
    static bool IsDirectory(const char* path);
    static bool IsFolderLink(const char* path);
    static bool MakeDirectory(const char* path);

    virtual bool Open(const char* path, bool writable) override;
    virtual bool Create(const char* path) override;
    virtual void Close() override;
    virtual bool IsOpen() const override;
    virtual bool IsValid() const override;
    virtual bool CanSeek() const override;
    virtual s64 GetSize() override;
    virtual s64 Tell() override;
    virtual bool Seek(s64 offset) override;
    virtual s64 Read(void* buffer, u64 size) override;
    virtual s64 Write(const void* buffer, u64 size) override;
    virtual bool Flush() override;

private:
    std::fstream m_file;
};

#endif /* MEDIA_FILE_NATIVE_H */
