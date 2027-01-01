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

#include <utility>
#include "cdrom_media.h"
#include "../drive/iso_image.h"
#include "cdrom_cuebin_image.h"
#include "cdrom_chd_image.h"
#if defined(GT_ENABLE_PHYSICAL_CDROM)
#include "cdrom_physical_image.h"
#endif

CdRomMedia::CdRomMedia()
{
    InitPointer(m_current_image);
    m_media_generation = 0;
    m_folder_left_out = 0;
    InitPointer(m_cue_bin_image);
    InitPointer(m_chd_image);
#if defined(GT_ENABLE_PHYSICAL_CDROM)
    InitPointer(m_physical_image);
#endif
}

CdRomMedia::~CdRomMedia()
{
    SafeDelete(m_cue_bin_image);
    SafeDelete(m_chd_image);
#if defined(GT_ENABLE_PHYSICAL_CDROM)
    SafeDelete(m_physical_image);
#endif
}

void CdRomMedia::Init()
{
    m_cue_bin_image = new CdRomCueBinImage();
    m_cue_bin_image->Init();

    m_chd_image = new CdRomChdImage();
    m_chd_image->Init();

#if defined(GT_ENABLE_PHYSICAL_CDROM)
    m_physical_image = new CdRomPhysicalImage();
    m_physical_image->Init();
#endif

    Reset();
}

void CdRomMedia::SetImage(CdRomImage* image)
{
    if (IsFolder() && IsValidPointer(image) && (image != m_cue_bin_image))
        m_cue_bin_image->Reset();

    m_current_image = image;
    m_media_generation++;
    m_folder.clear();
    m_folder_error.clear();
    m_folder_left_out = 0;
}

void CdRomMedia::Reset()
{
    SetImage(NULL);
    m_cue_bin_image->Reset();
    m_chd_image->Reset();
#if defined(GT_ENABLE_PHYSICAL_CDROM)
    m_physical_image->Reset();
#endif
}

void CdRomMedia::Swap(CdRomMedia& other)
{
    m_folder.swap(other.m_folder);
    m_folder_error.swap(other.m_folder_error);
    std::swap(m_folder_left_out, other.m_folder_left_out);
    std::swap(m_current_image, other.m_current_image);
    std::swap(m_cue_bin_image, other.m_cue_bin_image);
    std::swap(m_chd_image, other.m_chd_image);
#if defined(GT_ENABLE_PHYSICAL_CDROM)
    std::swap(m_physical_image, other.m_physical_image);
#endif
    m_media_generation++;
    other.m_media_generation++;
}

bool CdRomMedia::LoadFromFile(const char* path, bool preload)
{
    if (!IsCdRomUri(path) && MediaFile::IsDirectory(path))
        return LoadFromFolder(path, preload);

    if (ends_with_no_case(path, ".chd"))
        return LoadChdFromFile(path, preload);

    if (ends_with_no_case(path, ".iso"))
        return LoadIsoFromFile(path, preload);

    return LoadCueFromFile(path, preload);
}

bool CdRomMedia::LoadFromFolder(const char* path, bool preload)
{
    m_folder = trim_trailing_separators(path);
    m_folder_error.clear();
    m_folder_left_out = 0;
    m_cue_bin_image->SetLoadOptions(GT_CdRomCueBinDefaultLoadOptions());

    if (!m_cue_bin_image->LoadFromIsoFile(m_folder.c_str(), preload, ResolveFolder, this))
    {
        std::string error = m_folder_error.empty() ? "Unable to load the folder as a CD-ROM" : m_folder_error;
        Reset();
        m_folder_error = error;
        Error("%s: %s", error.c_str(), path);
        return false;
    }

    m_current_image = m_cue_bin_image;
    m_media_generation++;
    return true;
}

MediaFile* CdRomMedia::ResolveFolder(const char* reference, char* resolved_path, size_t resolved_size, void* user_data)
{
    CdRomMedia* media = (CdRomMedia*)user_data;
    strncpy_fit(resolved_path, reference, resolved_size);
    IsoImageFile* file = new IsoImageFile();
    static const u32 k_max_sectors = 100 * 60 * 75 - k_cdrom_lead_in - 1;
    static const u32 k_max_bytes = k_max_sectors * 2048;

    if (!file->Open(media->m_folder.c_str(), false))
        media->m_folder_error = file->GetError();
    else if (file->GetSize() > k_max_bytes)
    {
        char message[128];
        u32 extra = (u32)((file->GetSize() - k_max_bytes) / 2048);
        snprintf(message, sizeof(message), "The folder doesn't fit on a CD-ROM (%.1f MiB limit exceeded by %u %s)",
            k_max_bytes / 1048576.0, extra, extra == 1 ? "sector" : "sectors");
        media->m_folder_error = message;
    }
    else
    {
        media->m_folder_left_out = file->GetLeftOut();
        return file;
    }

    SafeDelete(file);
    return NULL;
}

bool CdRomMedia::LoadCueFromFile(const char* path, bool preload)
{
    bool cdrom_uri_path = IsCdRomUri(path);
    GT_CdRomCueBinLoadOptions options = cdrom_uri_path ?
        GT_CdRomCueBinStreamingLoadOptions() : GT_CdRomCueBinDefaultLoadOptions();

    m_cue_bin_image->SetLoadOptions(options);

    if (m_cue_bin_image->LoadFromFile(path, preload))
    {
        SetImage(m_cue_bin_image);
        return true;
    }
    else
    {
        Error("Failed to load CUE file from %s", path);
        Reset();
        return false;
    }
}

bool CdRomMedia::LoadChdFromFile(const char* path, bool preload)
{
    if (m_chd_image->LoadFromFile(path, preload))
    {
        SetImage(m_chd_image);
        return true;
    }
    else
    {
        Error("Failed to load CHD file from %s", path);
        Reset();
        return false;
    }
}

bool CdRomMedia::IsChdParentMissing() const
{
    return m_chd_image->IsParentMissing();
}

bool CdRomMedia::LoadIsoFromFile(const char* path, bool preload)
{
    m_cue_bin_image->SetLoadOptions(GT_CdRomCueBinDefaultLoadOptions());

    if (m_cue_bin_image->LoadFromIsoFile(path, preload))
    {
        SetImage(m_cue_bin_image);
        return true;
    }
    else
    {
        Error("Failed to load ISO file from %s", path);
        Reset();
        return false;
    }
}

#if defined(GT_ENABLE_PHYSICAL_CDROM)
bool CdRomMedia::LoadPhysicalDrive(const char* device_id, bool preload)
{
    if (m_physical_image->LoadFromDevice(device_id, preload))
    {
        SetImage(m_physical_image);
        return true;
    }
    else
    {
        Error("Failed to load physical CD-ROM from %s", device_id);
        Reset();
        return false;
    }
}

bool CdRomMedia::HasPhysicalDriveError()
{
    return IsValidPointer(m_physical_image) && m_physical_image->HasDiscError();
}
#endif

bool CdRomMedia::ReadSector(u32 lba, u8* buffer)
{
    if (IsValidPointer(m_current_image))
    {
        return m_current_image->ReadSector(lba, buffer);
    }
    else
    {
        Error("ReadSector failed - Current image is NULL");
        return false;
    }
}

bool CdRomMedia::ReadRawSector2352(u32 lba, u8* buffer)
{
    if (IsValidPointer(m_current_image))
    {
        return m_current_image->ReadRawSector2352(lba, buffer);
    }
    else
    {
        Error("ReadRawSector2352 failed - Current image is NULL");
        return false;
    }
}

bool CdRomMedia::ReadSamples(u32 lba, u32 offset, s16* buffer, u32 count)
{
    if (IsValidPointer(m_current_image))
    {
        return m_current_image->ReadSamples(lba, offset, buffer, count);
    }
    else
    {
        Error("ReadBytes failed - Current image is NULL");
        return false;
    }
}

bool CdRomMedia::PreloadTrack(u32 track_number, u32 lba)
{
    if (IsValidPointer(m_current_image))
    {
        return m_current_image->PreloadTrack(track_number, lba);
    }
    else
    {
        Error("PreloadTrack failed - Current image is NULL");
        return false;
    }
}

s32 CdRomMedia::FindTrackFromLBA(u32 lba, bool include_lead_in)
{
    if (IsValidPointer(m_current_image))
        return m_current_image->FindTrackFromLBA(lba, include_lead_in);

    return -1;
}
