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

#include <string>
#include <algorithm>
#include "cdrom_image.h"
#include "cdrom_audio.h"
#include "../media/crc.h"

CdRomImage::CdRomImage()
{
    Reset();
}

CdRomImage::~CdRomImage()
{
}

// Images that only keep the user data get a synthesized Mode 1 header, EDC and ECC stay zero
bool CdRomImage::ReadRawSector2352(u32 lba, u8* buffer)
{
    if (!m_ready || !IsValidPointer(buffer) || (lba >= m_toc.sector_count) || IsAudioSector(lba))
        return false;

    GT_CdRomMSF msf;
    LbaToMsf(lba + k_cdrom_lead_in, &msf);

    memset(buffer, 0, 2352);
    memset(buffer + 1, 0xFF, 10);
    buffer[12] = dec_to_bcd(msf.minutes);
    buffer[13] = dec_to_bcd(msf.seconds);
    buffer[14] = dec_to_bcd(msf.frames);
    buffer[15] = 0x01;

    return ReadSector(lba, buffer + 16);
}

void CdRomImage::Init()
{
}

void CdRomImage::Reset()
{
    m_toc.tracks.clear();
    m_toc.total_length = {0, 0, 0};
    m_toc.sector_count = 0;
    m_ready = false;
    m_file_path[0] = 0;
    m_file_directory[0] = 0;
    m_file_name[0] = 0;
    m_file_extension[0] = 0;
    m_current_sector = 0;
    m_crc = 0;
    m_state_crc = 0;
    m_state_crc_valid = false;
    m_volume_key = 0;
}

bool CdRomImage::IsReady()
{
    return m_ready;
}

s32 CdRomImage::GetTrackFromLBA(u32 lba)
{
    if (lba >= m_toc.sector_count)
    {
        Error("GetTrackNumber failed - LBA %d out of bounds (max: %d)", lba, m_toc.sector_count - 1);
        return -1;
    }

    s32 track = FindTrackFromLBA(lba, false);

    if (track >= 0)
        return track;

    Error("GetTrackNumber failed - LBA %d not found in any track", lba);
    return -1;
}

bool CdRomImage::IsAudioSector(u32 lba, bool include_lead_in)
{
    if (lba >= m_toc.sector_count)
        return false;

    s32 track = FindTrackFromLBA(lba, include_lead_in);
    return (track >= 0) && (m_toc.tracks[(size_t)track].type == GT_CDROM_AUDIO_TRACK);
}

// A stored pregap after a data track holds the end of that track, not audio
bool CdRomImage::IsPlayableAudioSector(u32 lba)
{
    if (lba >= m_toc.sector_count)
        return false;

    s32 track = FindTrackFromLBA(lba, true);

    if ((track < 0) || (m_toc.tracks[(size_t)track].type != GT_CDROM_AUDIO_TRACK))
        return false;

    if (lba >= m_toc.tracks[(size_t)track].start_lba)
        return true;

    return m_toc.tracks[(size_t)track].lead_in_stored && (track > 0) &&
        (m_toc.tracks[(size_t)track - 1].type == GT_CDROM_AUDIO_TRACK);
}

const char* CdRomImage::GetFilePath()
{
    return m_file_path;
}

const char* CdRomImage::GetFileDirectory()
{
    return m_file_directory;
}

const char* CdRomImage::GetFileName()
{
    return m_file_name;
}

const char* CdRomImage::GetFileExtension()
{
    return m_file_extension;
}

CdRomImage::TableOfContents* CdRomImage::GetTOC()
{
    return &m_toc;
}

u32 CdRomImage::GetCRC()
{
    return m_crc;
}

u32 CdRomImage::GetVolumeKey()
{
    return m_volume_key;
}

void CdRomImage::CheckVolumeDescriptor(u32 sector, const u8* data)
{
    if ((sector != 16) || (memcmp(data + 1, "CD001", 5) != 0))
        return;

    bool dated = false;

    for (int i = 813; i < 829; i++)
        dated = dated || ((data[i] != '0') && (data[i] != 0));

    if (dated)
        m_volume_key = CalculateCRC32(CalculateCRC32(0, data + 40, 32), data + 813, 17);
}

bool CdRomImage::GetStateCRC(u32* crc) const
{
    if (!m_state_crc_valid)
        return false;

    *crc = m_state_crc;
    return true;
}

u32 CdRomImage::GetCurrentSector()
{
    return m_current_sector;
}

void CdRomImage::SetCurrentSector(u32 sector)
{
    if (sector < m_toc.sector_count)
        m_current_sector = sector;
    else
        m_current_sector = m_toc.sector_count - 1;
}

void CdRomImage::GatherPaths(const char* path)
{
    using namespace std;

    string fullpath(path);
    size_t pos = fullpath.find_last_of("/\\");
    string directory = pos != string::npos ? fullpath.substr(0, pos) : "";
    string filename = path_filename(fullpath);
    string extension = to_lower_ascii(fullpath.substr(fullpath.find_last_of(".") + 1));

    snprintf(m_file_path, sizeof(m_file_path), "%s", path);
    snprintf(m_file_directory, sizeof(m_file_directory), "%s", directory.c_str());
    snprintf(m_file_name, sizeof(m_file_name), "%s", filename.c_str());
    snprintf(m_file_extension, sizeof(m_file_extension), "%s", extension.c_str());
}

void CdRomImage::InitTrack(Track& track)
{
    track.type = GT_CDROM_AUDIO_TRACK;
    track.sector_size = 0;
    track.sector_count = 0;
    track.start_lba = 0;
    track.end_lba = 0;
    track.has_lead_in = false;
    track.lead_in_lba = 0;
    track.lead_in_stored = false;
    track.file_offset = 0;
    track.control_flags = 0;
}

void CdRomImage::CalculateCRC()
{
    m_crc = 0;
    m_state_crc = 0;
    m_state_crc_valid = false;
    m_volume_key = 0;
    s32 track_index = -1;

    for (size_t i = 0; i < m_toc.tracks.size(); i++)
    {
        if (m_toc.tracks[i].type != GT_CDROM_AUDIO_TRACK)
        {
            track_index = (s32)i;
            break;
        }
    }

    u32 current_sector = m_current_sector;

    if (track_index < 0)
    {
        m_state_crc_valid = CalculateAudioCRC();
        m_current_sector = current_sector;
        return;
    }

    const Track& track = m_toc.tracks[(size_t)track_index];
    u32 sectors = (track.sector_count > 1) ? MIN((u32)64, track.sector_count - 1) : 0;
    u8 buffer[2048];

    for (u32 i = 1; i <= sectors; i++)
    {
        if (!ReadCRCSector(track.start_lba + i, buffer))
        {
            m_current_sector = current_sector;
            return;
        }

        m_crc = CalculateCRC32(m_crc, buffer, sizeof(buffer));
        CheckVolumeDescriptor(i, buffer);
    }

    m_current_sector = current_sector;
    m_state_crc = m_crc;
    m_state_crc_valid = true;
    Debug("CD-ROM CRC calculated from track %d: %08X", track_index + 1, m_crc);
}

bool CdRomImage::CalculateAudioCRC()
{
    if (!m_ready || m_toc.tracks.empty())
        return false;

    u8 header[8];
    write_u32_le(header, (u32)m_toc.tracks.size());
    write_u32_le(header + 4, m_toc.sector_count);
    u32 crc = CalculateCRC32(0, header, sizeof(header));

    for (size_t i = 0; i < m_toc.tracks.size(); i++)
    {
        const Track& track = m_toc.tracks[i];
        u8 data[14];
        data[0] = (u8)track.type;
        data[1] = track.control_flags;
        write_u32_le(data + 2, track.start_lba);
        write_u32_le(data + 6, track.end_lba);
        write_u32_le(data + 10, track.has_lead_in ? track.start_lba - track.lead_in_lba : 0);
        crc = CalculateCRC32(crc, data, sizeof(data));
    }

    s16 samples[CDROM_AUDIO_SECTOR_SAMPLES * 2];
    for (size_t i = 0; i < m_toc.tracks.size(); i++)
    {
        if (i != 0 && i != m_toc.tracks.size() / 2 && i != m_toc.tracks.size() - 1)
            continue;

        const Track& track = m_toc.tracks[i];
        u32 middle = track.start_lba + (track.end_lba - track.start_lba) / 2;

        if (!ReadAudioCRCSector(track.start_lba, samples))
            return false;

        crc = CalculateCRC32(crc, samples, sizeof(samples));

        if (middle != track.start_lba)
        {
            if (!ReadAudioCRCSector(middle, samples))
                return false;

            crc = CalculateCRC32(crc, samples, sizeof(samples));
        }
    }

    m_state_crc = crc;
    return true;
}

bool CdRomImage::ReadAudioCRCSector(u32 lba, s16* samples)
{
    if (!ReadSamples(lba, 0, samples, CDROM_AUDIO_SECTOR_SAMPLES * 2))
        return false;

#if defined(GT_BIG_ENDIAN)
    SwapSamples16(samples, CDROM_AUDIO_SECTOR_SAMPLES * 2);
#endif
    return true;
}

bool CdRomImage::ReadCRCSector(u32 lba, u8* buffer)
{
    if (ReadSector(lba, buffer))
        return true;

    Error("CRC ReadSector failed for LBA %u", lba);
    return false;
}

s32 CdRomImage::FindSamplesTrack(u32 lba, const s16* buffer)
{
    if (!m_ready || (buffer == NULL))
    {
        Error("ReadBytes failed - Media not ready or buffer is NULL");
        return -1;
    }

    if (lba >= m_toc.sector_count)
    {
        Error("ReadBytes failed - LBA %d out of bounds (max: %d)", lba, m_toc.sector_count - 1);
        return -1;
    }

    s32 track_index = FindTrackFromLBA(lba, true);
    if (track_index < 0)
    {
        Error("ReadBytes failed - LBA %d not found in any track", lba);
        return -1;
    }

    if ((lba < m_toc.tracks[(size_t)track_index].start_lba) && !m_toc.tracks[(size_t)track_index].lead_in_stored)
    {
        Error("ReadBytes failed - LBA %d is in a pregap the image does not store", lba);
        return -1;
    }

    return track_index;
}

bool CdRomImage::SetTotalLength()
{
    m_toc.sector_count = 0;
    m_toc.total_length = {0, 0, 0};

    if (!m_toc.tracks.empty())
    {
        u32 total_frames = 0;
        if (!checked_add_u32(m_toc.tracks.back().end_lba, 1, &m_toc.sector_count) ||
            !checked_add_u32(m_toc.sector_count, k_cdrom_lead_in, &total_frames))
        {
            Error("Invalid CD-ROM table of contents - Total length overflow");
            return false;
        }

        LbaToMsf(total_frames, &m_toc.total_length);
    }

    Debug("CD-ROM length: %02d:%02d:%02d, Total sectors: %d",
        m_toc.total_length.minutes, m_toc.total_length.seconds, m_toc.total_length.frames,
        m_toc.sector_count);

    return true;
}

s32 CdRomImage::FindTrackFromLBA(u32 lba, bool include_lead_in)
{
    for (size_t i = 0; i < m_toc.tracks.size(); i++)
    {
        const Track& track = m_toc.tracks[i];

        if ((lba >= track.start_lba) && (lba <= track.end_lba))
            return (s32)i;

        if (include_lead_in && track.has_lead_in &&
            (lba >= track.lead_in_lba) && (lba < track.start_lba))
            return (s32)i;
    }

    return -1;
}
