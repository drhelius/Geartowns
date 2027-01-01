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

#include "media_file_libretro.h"
#include "media_file_native.h"

#if defined(__LIBRETRO__)

#include "../common/common.h"
#include "../cdrom/cdrom_common.h"

const retro_vfs_interface* MediaFileLibretro::s_vfs_interface = NULL;
unsigned MediaFileLibretro::s_vfs_version = 0;

MediaFileLibretro::MediaFileLibretro(bool frequent_access)
{
    m_path = NULL;
    m_position = 0;
    m_writable = false;
    m_frequent_access = frequent_access;
}

MediaFileLibretro::~MediaFileLibretro()
{
    Close();
}

void MediaFileLibretro::SetVfsInterface(const retro_vfs_interface* iface, unsigned version)
{
    s_vfs_interface = iface;
    s_vfs_version = IsValidPointer(iface) ? version : 0;
}

bool MediaFileLibretro::HasVfsInterface()
{
    return s_vfs_interface && s_vfs_interface->open;
}

bool MediaFileLibretro::HasVfsDirectories()
{
    return HasVfsInterface() && (s_vfs_version >= 3) && s_vfs_interface->opendir && s_vfs_interface->readdir &&
        s_vfs_interface->dirent_get_name && s_vfs_interface->dirent_is_dir && s_vfs_interface->closedir;
}

bool MediaFileLibretro::ListDirectory(const char* path, std::vector<std::string>& folders, std::vector<std::string>& files)
{
    retro_vfs_dir_handle* dir = s_vfs_interface->opendir(path, false);

    if (!IsValidPointer(dir))
        return false;

    while (s_vfs_interface->readdir(dir))
    {
        const char* name = s_vfs_interface->dirent_get_name(dir);

        if (!IsValidPointer(name) || !strcmp(name, ".") || !strcmp(name, ".."))
            continue;

        if (s_vfs_interface->dirent_is_dir(dir))
            folders.push_back(name);
        else
            files.push_back(name);
    }

    s_vfs_interface->closedir(dir);
    return true;
}

bool MediaFileLibretro::GetFileInfo(const char* path, bool* found, u64* size, s64* modified)
{
    int flags = 0;
    int64_t bytes = -1;

    if ((s_vfs_version >= 4) && IsValidPointer(s_vfs_interface->stat_64))
        flags = s_vfs_interface->stat_64(path, &bytes);
    else if ((s_vfs_version >= 3) && IsValidPointer(s_vfs_interface->stat))
    {
        int32_t bytes_32 = -1;
        flags = s_vfs_interface->stat(path, &bytes_32);
        bytes = bytes_32;
    }
    else
        return false;

    *found = ((flags & RETRO_VFS_STAT_IS_VALID) != 0) && ((flags & RETRO_VFS_STAT_IS_DIRECTORY) == 0);

    if (!*found)
        return true;

    if (bytes < 0)
        return false;

    int64_t mtime = 0;

    if ((s_vfs_version >= 5) && IsValidPointer(s_vfs_interface->get_mtime) && (s_vfs_interface->get_mtime(path, &mtime) != 0))
        mtime = 0;

    *size = (u64)bytes;
    *modified = (s64)mtime;
    return true;
}

bool MediaFileLibretro::Exists(const char* path)
{
    if (IsValidPointer(s_vfs_interface->stat))
        return (s_vfs_interface->stat(path, NULL) & RETRO_VFS_STAT_IS_VALID) != 0;

    MediaFile* file = MediaFile::OpenFile(path);

    if (IsValidPointer(file))
    {
        SafeDelete(file);
        return true;
    }

    return MediaFileNative::Exists(path);
}

bool MediaFileLibretro::IsDirectory(const char* path)
{
    if (IsValidPointer(s_vfs_interface->stat))
    {
        int flags = s_vfs_interface->stat(path, NULL);
        return ((flags & RETRO_VFS_STAT_IS_VALID) != 0) && ((flags & RETRO_VFS_STAT_IS_DIRECTORY) != 0);
    }

    retro_vfs_dir_handle* dir = s_vfs_interface->opendir(path, false);

    if (!IsValidPointer(dir))
        return false;

    s_vfs_interface->closedir(dir);
    return true;
}

bool MediaFileLibretro::RenameFile(const char* from, const char* to)
{
    if (IsValidPointer(s_vfs_interface->rename))
        return s_vfs_interface->rename(from, to) == 0;

    return rename_file_utf8(from, to);
}

bool MediaFileLibretro::MakeDirectory(const char* path)
{
    if ((s_vfs_version < 3) || !IsValidPointer(s_vfs_interface->mkdir))
        return false;

    int result = s_vfs_interface->mkdir(path);
    return (result == 0) || (result == -2);
}

bool MediaFileLibretro::RemoveFile(const char* path)
{
    if (IsValidPointer(s_vfs_interface->remove))
        return s_vfs_interface->remove(path) == 0;

    return remove_file_utf8(path);
}

unsigned MediaFileLibretro::GetOpenHints(const char* path)
{
    return (m_frequent_access && (s_vfs_version >= 4) && !IsCdRomUri(path)) ?
        RETRO_VFS_FILE_ACCESS_HINT_FREQUENT_ACCESS : RETRO_VFS_FILE_ACCESS_HINT_NONE;
}

unsigned MediaFileLibretro::GetOpenMode() const
{
    return m_writable ? RETRO_VFS_FILE_ACCESS_READ_WRITE | RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING :
        RETRO_VFS_FILE_ACCESS_READ;
}

bool MediaFileLibretro::Open(const char* path, bool writable)
{
    Close();

    if (!IsValidPointer(path))
        return false;

    if (!s_vfs_interface || !s_vfs_interface->open || !s_vfs_interface->close || !s_vfs_interface->size || !s_vfs_interface->read)
        return false;

    size_t path_size = strlen(path) + 1;
    m_path = new char[path_size];
    memcpy(m_path, path, path_size);
    m_file.SetInterface(s_vfs_interface);
    m_writable = writable;

    unsigned hints = GetOpenHints(path);

    if (!m_file.Open(path, GetOpenMode(), hints))
    {
        SafeDeleteArray(m_path);
        m_position = 0;
        return false;
    }

    s64 position = m_file.Tell();
    m_position = (position >= 0) ? position : 0;

    return true;
}

bool MediaFileLibretro::Create(const char* path)
{
    Close();

    if (!IsValidPointer(path) || !s_vfs_interface || !s_vfs_interface->open || !s_vfs_interface->close ||
        !s_vfs_interface->write)
        return false;

    size_t path_size = strlen(path) + 1;
    m_path = new char[path_size];
    memcpy(m_path, path, path_size);
    m_file.SetInterface(s_vfs_interface);
    m_writable = true;

    if (!m_file.Open(path, RETRO_VFS_FILE_ACCESS_READ_WRITE, RETRO_VFS_FILE_ACCESS_HINT_NONE))
    {
        SafeDeleteArray(m_path);
        m_position = 0;
        return false;
    }

    m_position = 0;
    return true;
}

void MediaFileLibretro::Close()
{
    m_file.SetInterface(NULL);
    SafeDeleteArray(m_path);
    m_position = 0;
}

bool MediaFileLibretro::IsOpen() const
{
    return m_file.IsOpen();
}

bool MediaFileLibretro::IsValid() const
{
    return m_file.IsOpen();
}

bool MediaFileLibretro::CanSeek() const
{
    return m_file.CanReadAt();
}

s64 MediaFileLibretro::GetSize()
{
    return m_file.GetSize();
}

s64 MediaFileLibretro::Tell()
{
    if (!m_file.IsOpen())
        return -1;

    s64 position = m_file.Tell();
    if (position >= 0)
        m_position = position;

    return m_position;
}

bool MediaFileLibretro::Seek(s64 offset)
{
    if (offset < 0)
        return false;

    if (!m_file.IsOpen())
        return false;

    s64 before = Tell();

    if (m_file.CanSeek())
    {
        if (before == offset)
            return true;

        s64 result = m_file.Seek(offset, RETRO_VFS_SEEK_POSITION_START);
        s64 after = m_file.Tell();

        if (result >= 0)
            m_position = (after >= 0) ? after : offset;

        return result >= 0;
    }

    if (offset < before)
    {
        if (!Reopen())
            return false;
    }

    if (offset < m_position)
        return false;

    s64 bytes_to_skip = offset - m_position;
    bool skipped = SkipBytes(bytes_to_skip);

    return skipped && (m_position == offset);
}

s64 MediaFileLibretro::Read(void* buffer, u64 size)
{
    if (!IsValidPointer(buffer))
        return -1;

    if (!m_file.IsOpen())
        return -1;

    if (size > (u64)INT64_MAX)
        return -1;

    s64 before = Tell();
    s64 read = m_file.Read(buffer, size);

    if (read > 0)
        m_position = before + read;

    return read;
}

s64 MediaFileLibretro::Write(const void* buffer, u64 size)
{
    if (!IsValidPointer(buffer))
        return -1;

    if (!m_file.IsOpen() || !m_writable)
        return -1;

    if (size > (u64)INT64_MAX)
        return -1;

    s64 before = Tell();
    s64 written = m_file.Write(buffer, size);

    if (written > 0)
        m_position = before + written;

    return written;
}

bool MediaFileLibretro::Flush()
{
    return m_file.IsOpen() && m_file.Flush();
}

bool MediaFileLibretro::Reopen()
{
    if (!m_path)
        return false;

    unsigned hints = GetOpenHints(m_path);

    if (!m_file.Open(m_path, GetOpenMode(), hints))
    {
        m_position = 0;
        return false;
    }

    m_position = 0;
    s64 position = m_file.Tell();
    if (position >= 0)
        m_position = position;

    return true;
}

bool MediaFileLibretro::SkipBytes(s64 bytes)
{
    if (bytes < 0)
        return false;

    if (bytes == 0)
        return true;

    if (!m_file.IsOpen())
        return false;

    s64 remaining = bytes;

    while (remaining > 0)
    {
        u64 to_read = (remaining > (s64)sizeof(m_skip_buffer)) ? (u64)sizeof(m_skip_buffer) : (u64)remaining;
        s64 read = m_file.Read(m_skip_buffer, to_read);

        if (read <= 0)
            return false;

        m_position += read;
        remaining -= read;
    }

    return true;
}

#endif
