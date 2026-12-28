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

#include <time.h>
#include <libchdr/chd.h>
#include "hard_disk_image.h"
#include "floppy_image.h"
#include "../media/media_file.h"
#include "../media/chd_file_adapter.h"
#include "../media/crc.h"

struct HardDiskImage_Format
{
    u16 sector_size;
    u8 sectors_per_cluster;
    u16 root_entries;
    u16 fat_sectors;
    u8 fat_bits;
    u8 media_descriptor;
    u8 fat_id;
};

static const int k_hard_disk_formats = 7;
static const HardDiskImage_Format k_hard_disk_format[k_hard_disk_formats] =
{
    { 1024, 1, 256, 3, 12, 0xFD, 0xF9 },
    { 1024, 1, 256, 6, 12, 0xFD, 0xF9 },
    { 2048, 1, 512, 3, 12, 0xFD, 0xF9 },
    { 2048, 2, 512, 3, 12, 0xFD, 0xF9 },
    { 2048, 4, 512, 3, 12, 0xFD, 0xF9 },
    { 2048, 8, 512, 3, 12, 0xFD, 0xF9 },
    { 2048, 2, 1024, 32, 16, 0xFE, 0xFA }
};

static u64 s_sessions = 0;
static const u32 k_end_mark_size = 32;
static const u32 k_no_hunk = 0xFFFFFFFF;
static const u32 k_hard_disk_reserved_blocks = 3;
static const u32 k_hard_disk_partition_blocks = 127 * 2048;
static const int k_hard_disk_partitions = 10;
static const u8 k_hard_disk_signature[6] = { 0x95, 0x78, 0x8E, 0x6D, 0x92, 0xCA };
static const u8 k_hard_disk_boot_header[11] = { 'I', 'P', 'L', '4', 0xEB, 0x4D, 0x06, ' ', ' ', ' ', ' ' };
static const char k_hard_disk_label[] = "USERDISK";
static const char k_hard_disk_mark[] = "GEARTOWNS";
static const u32 k_hard_disk_mark_offset = 0x1F0;
static const u8 k_hard_disk_ipl[275] =
{
    0x49, 0x50, 0x4C, 0x34, 0xEB, 0x15, 0x90, 0x48, 0x44, 0x20, 0x49, 0x50, 0x4C, 0x20, 0x56, 0x31,
    0x2E, 0x31, 0x20, 0x38, 0x37, 0x2F, 0x30, 0x39, 0x2F, 0x31, 0x36, 0xBF, 0x10, 0x01, 0x2E, 0x89,
    0x25, 0x8C, 0xCA, 0x8E, 0xDA, 0x50, 0x53, 0xB4, 0x05, 0xB0, 0xB0, 0x80, 0xE7, 0x07, 0x0A, 0xC7,
    0x50, 0x2B, 0xC9, 0xBA, 0x01, 0x00, 0xBB, 0x01, 0x00, 0x1E, 0x8C, 0xDF, 0x81, 0xC7, 0x00, 0x01,
    0x8E, 0xDF, 0x8E, 0xC7, 0x2B, 0xFF, 0x9A, 0x14, 0x00, 0xFB, 0xFF, 0xB4, 0x01, 0x73, 0x03, 0xE9,
    0xA7, 0x00, 0x1F, 0xB9, 0x06, 0x00, 0xBE, 0x00, 0x01, 0xBF, 0x00, 0x00, 0x26, 0x8A, 0x05, 0xF6,
    0xD0, 0x3A, 0x04, 0x75, 0x06, 0x46, 0x47, 0xE2, 0xF3, 0xEB, 0x1C, 0xB9, 0x06, 0x00, 0xBE, 0x06,
    0x01, 0xBF, 0x00, 0x00, 0x26, 0x8A, 0x05, 0xF6, 0xD0, 0x3A, 0x04, 0x75, 0x06, 0x46, 0x47, 0xE2,
    0xF3, 0xEB, 0x04, 0xB4, 0x02, 0xEB, 0x72, 0xBF, 0x20, 0x00, 0xB9, 0x0A, 0x00, 0x26, 0x80, 0x3D,
    0xFF, 0x74, 0x0A, 0x83, 0xC7, 0x30, 0xE2, 0xF5, 0xB4, 0x02, 0xEB, 0x5D, 0x90, 0x26, 0x80, 0x7D,
    0x01, 0x90, 0xB4, 0x00, 0x74, 0x53, 0x0E, 0x06, 0x57, 0x8C, 0xC0, 0x05, 0x00, 0x01, 0x50, 0x07,
    0x2B, 0xF6, 0x2B, 0xFF, 0xB9, 0x00, 0x01, 0xF3, 0xA5, 0xB8, 0xBF, 0x00, 0x06, 0x50, 0xCB, 0x5F,
    0x07, 0x1F, 0x58, 0x26, 0x8A, 0x4D, 0x04, 0x26, 0x8B, 0x55, 0x02, 0xBB, 0x01, 0x00, 0x2B, 0xFF,
    0x9A, 0x14, 0x00, 0xFB, 0xFF, 0xB4, 0x01, 0x72, 0x20, 0x2B, 0xF6, 0x0E, 0x07, 0xBF, 0x0C, 0x01,
    0xB9, 0x04, 0x00, 0xF3, 0xA6, 0xB4, 0x02, 0x75, 0x10, 0x5B, 0x58, 0x8C, 0xDE, 0xBF, 0x14, 0x01,
    0x2E, 0x89, 0x35, 0xBF, 0x12, 0x01, 0x2E, 0xFF, 0x1D, 0xBF, 0x10, 0x01, 0x2E, 0x8B, 0x25, 0xCB,
    0x6A, 0x87, 0x71, 0x92, 0x6D, 0x35, 0x70, 0x43, 0x76, 0x45, 0x7D, 0x9D, 0x49, 0x50, 0x4C, 0x34,
    0x00, 0x00, 0x04
};

static chd_file* OpenHardDiskChd(const char* path, ChdFileAdapter* adapter, u32* blocks, chd_error* error)
{
    chd_file* chd = NULL;
    *error = adapter->Open(path) ? chd_open_core_file(adapter->GetCoreFile(), CHD_OPEN_READ, NULL, &chd) :
        CHDERR_FILE_NOT_FOUND;

    if (*error != CHDERR_NONE)
        return NULL;

    const chd_header* header = chd_get_header(chd);
    char metadata[256] = { };
    int cylinders = 0;
    int heads = 0;
    int sectors = 0;
    int bytes = 0;
    *error = chd_get_metadata(chd, HARD_DISK_METADATA_TAG, 0, metadata, sizeof(metadata) - 1, NULL, NULL, NULL);

    if ((*error == CHDERR_NONE) && (sscanf(metadata, HARD_DISK_METADATA_FORMAT, &cylinders, &heads, &sectors, &bytes) == 4) &&
        (bytes == (int)k_hard_disk_block_size) && (cylinders > 0) && (heads > 0) && (sectors > 0) &&
        (header->hunkbytes != 0) && ((header->hunkbytes % k_hard_disk_block_size) == 0))
    {
        u64 total = MIN((u64)cylinders * heads * sectors, header->logicalbytes / k_hard_disk_block_size);

        if ((total != 0) && (total <= 0xFFFFFFFF))
        {
            *blocks = (u32)total;
            return chd;
        }
    }

    *error = CHDERR_INVALID_DATA;
    chd_close(chd);
    return NULL;
}

static bool FormatPartition(FILE* file, u32 start, u32 blocks)
{
    u32 megabytes = (blocks + 2047) / 2048;
    int index = 0;

    while ((index < (k_hard_disk_formats - 1)) && (megabytes >= (2U << index)))
        index++;

    const HardDiskImage_Format& format = k_hard_disk_format[index];
    u32 sector_blocks = format.sector_size / k_hard_disk_block_size;
    u32 root_sector = 1 + (2 * format.fat_sectors);
    u32 data_sector = root_sector + ((format.root_entries * 32) / format.sector_size);
    u8 fat_id[4] = { format.fat_id, 0xFF, 0xFF, 0xFF };
    size_t fat_id_size = (format.fat_bits == 16) ? 4 : 3;
    std::vector<u8> sectors((size_t)data_sector * format.sector_size, 0);
    u8* boot = &sectors[0];

    memcpy(boot, k_hard_disk_boot_header, sizeof(k_hard_disk_boot_header));
    write_u16_le(boot + 0x0B, format.sector_size);
    boot[0x0D] = format.sectors_per_cluster;
    write_u16_le(boot + 0x0E, 1);
    boot[0x10] = 2;
    write_u16_le(boot + 0x11, format.root_entries);
    write_u16_le(boot + 0x13, (u16)(blocks / sector_blocks));
    boot[0x15] = format.media_descriptor;
    write_u16_le(boot + 0x16, format.fat_sectors);
    write_u16_le(boot + 0x1E, (u16)data_sector);
    write_u32_le(boot + 0x20, data_sector * sector_blocks);
    write_u32_le(boot + 0x24, blocks);
    FloppyImage::CopyBootLoader(boot);
    memcpy(boot + 0x200, fat_id, fat_id_size);

    for (u32 fat = 0; fat < 2; fat++)
        memcpy(&sectors[(1 + (fat * format.fat_sectors)) * format.sector_size], fat_id, fat_id_size);

    u8* root = &sectors[(size_t)root_sector * format.sector_size];
    FloppyImage::WriteVolumeLabel(root);

    for (u32 i = 1; i < format.root_entries; i++)
        memset(root + (i * 32) + 1, 0xF6, 31);

    return (fseek(file, (long)(start * k_hard_disk_block_size), SEEK_SET) == 0) &&
        (fwrite(&sectors[0], 1, sectors.size(), file) == sectors.size());
}

static bool FormatImage(FILE* file, u32 blocks)
{
    u8 sectors[3 * k_hard_disk_block_size] = { };
    u8* table = sectors + k_hard_disk_block_size;
    u8* info = sectors + (2 * k_hard_disk_block_size);
    memcpy(sectors, k_hard_disk_ipl, sizeof(k_hard_disk_ipl));
    memcpy(sectors + k_hard_disk_mark_offset, k_hard_disk_mark, strlen(k_hard_disk_mark));
    memcpy(table, k_hard_disk_signature, sizeof(k_hard_disk_signature));
    write_u16_le(table + 0x06, k_hard_disk_reserved_blocks);
    write_u32_le(table + 0x0A, blocks - k_hard_disk_reserved_blocks);
    write_u16_le(table + 0x0E, k_hard_disk_block_size);
    write_u32_le(info + 0x10, blocks);
    write_u32_le(info + 0x14, k_hard_disk_reserved_blocks);
    write_u16_le(info + 0x18, k_hard_disk_block_size);

    u32 start = k_hard_disk_reserved_blocks;
    bool ok = true;

    // MS-DOS Setup doesn't mark the partition it installs to, so the first one is the boot one from the start
    table[0x20] = 0xFF;

    for (int i = 0; i < k_hard_disk_partitions; i++)
    {
        u8* entry = table + 0x20 + (i * 0x30);
        u32 size = MIN(blocks - start, k_hard_disk_partition_blocks);
        memset(entry + 0x10, ' ', 0x20);

        if (size == 0)
            continue;

        entry[0x01] = 1;
        write_u32_le(entry + 0x02, start);
        write_u32_le(entry + 0x06, size);
        memcpy(entry + 0x10, "MS-DOS", 6);
        memcpy(entry + 0x20, k_hard_disk_label, strlen(k_hard_disk_label));
        ok = ok && FormatPartition(file, start, size);
        start += size;
    }

    return ok && (fseek(file, 0, SEEK_SET) == 0) && (fwrite(sectors, 1, sizeof(sectors), file) == sizeof(sectors));
}

HardDiskImage::HardDiskImage()
{
    InitPointer(m_file);
    InitPointer(m_chd_adapter);
    InitPointer(m_chd);
    m_hunk_index = k_no_hunk;
    m_blocks = 0;
    m_write_protected = false;
    m_overlay_blocks = 0;
    m_write_count = 0;
    m_flush_failed = false;
    m_session = 0;
    m_next_write = 1;
    m_last_write = 0;
    m_previous_session = 0;
    m_previous_write = 0;
    m_journal_base = 0;
    m_journal_start = 0;
    m_journal_count = 0;
}

HardDiskImage::~HardDiskImage()
{
    Close();
}

bool HardDiskImage::Open(const char* path, bool write_protected, const char* working_path)
{
    Close();

    if (!IsValidPointer(path) || (path[0] == 0))
        return false;

    bool copy_on_write = IsValidPointer(working_path) && (working_path[0] != 0);
    bool working_copy = false;

    if (copy_on_write)
    {
        m_file = MediaFile::OpenFile(working_path, !write_protected);
        working_copy = IsValidPointer(m_file);

        if (working_copy)
            Log("Hard disk working copy %s", working_path);
        else if (!write_protected)
            m_working_path = working_path;
    }

    if (!IsValidPointer(m_file) && ends_with_no_case(path, ".chd"))
    {
        if (!OpenChd(path))
            return false;

        write_protected = write_protected || m_working_path.empty();
    }
    else
    {
        if (!IsValidPointer(m_file))
            m_file = (write_protected || copy_on_write) ? NULL : MediaFile::OpenFile(path, true);

        if (!IsValidPointer(m_file))
        {
            m_file = MediaFile::OpenFile(path, false);
            write_protected = write_protected || !copy_on_write;
        }

        if (!IsValidPointer(m_file))
        {
            Error("Unable to open hard disk image %s", path);
            return false;
        }

        s64 size = m_file->GetSize();

        if ((size < (s64)k_hard_disk_block_size) || !m_file->CanSeek())
        {
            Error("Invalid hard disk image %s", path);
            SafeDelete(m_file);
            return false;
        }

        if ((size % k_hard_disk_block_size) != 0)
            Log("Hard disk image %s is not a whole number of 512 byte sectors, the last %d bytes are ignored", path,
                (int)(size % k_hard_disk_block_size));

        u64 blocks = (u64)size / k_hard_disk_block_size;
        m_blocks = (u32)MIN(blocks, (u64)0xFFFFFFFF);
    }

    u32 source_blocks = 0;

    if (working_copy && (!GetImageBlocks(path, &source_blocks) || (source_blocks != m_blocks)))
    {
        Error("Hard disk working copy %s doesn't match %s", working_path, path);
        Close();
        return false;
    }

    m_write_protected = write_protected;
    m_path = path;
    m_session = ((u64)time(NULL) << 20) + ++s_sessions;
    m_data_path = copy_on_write ? working_path : path;

    m_file_name = path_filename(m_path);
    return true;
}

void HardDiskImage::Close()
{
    if (IsOpen() && (m_overlay_blocks != 0))
        Flush();

    Discard();
}

void HardDiskImage::Discard()
{
    SafeDelete(m_file);
    CloseChd();
    m_path.clear();
    m_file_name.clear();
    m_working_path.clear();
    m_data_path.clear();
    m_blocks = 0;
    m_write_protected = false;
    m_overlay_index.clear();
    m_overlay.clear();
    m_overlay_blocks = 0;
    m_flush_failed = false;
    m_session = 0;
    m_next_write = 1;
    m_last_write = 0;
    m_previous_session = 0;
    m_previous_write = 0;
    m_journal_base = 0;
    ClearJournal();
    std::vector<HardDiskJournalEntry>().swap(m_redo);
}

bool HardDiskImage::IsOpen() const
{
    return IsValidPointer(m_file) || IsValidPointer(m_chd);
}

const char* HardDiskImage::GetPath() const
{
    return m_path.c_str();
}

const char* HardDiskImage::GetFileName() const
{
    return m_file_name.c_str();
}

u32 HardDiskImage::GetBlocks() const
{
    return m_blocks;
}

bool HardDiskImage::IsWriteProtected() const
{
    return m_write_protected;
}

bool HardDiskImage::ReadBlock(u32 lba, u8* buffer)
{
    if (!IsOpen() || (lba >= m_blocks))
        return false;

    if (!m_overlay_index.empty() && (m_overlay_index[lba] != 0))
    {
        memcpy(buffer, &m_overlay[(size_t)(m_overlay_index[lba] - 1) * k_hard_disk_block_size],
            k_hard_disk_block_size);
        return true;
    }

    return ReadImage(lba, buffer, 1);
}

bool HardDiskImage::WriteBlock(u32 lba, const u8* buffer)
{
    if (!IsOpen() || m_write_protected || (lba >= m_blocks))
        return false;

    u8 old[k_hard_disk_block_size];

    if (!ReadBlock(lba, old))
    {
        ClearJournal();
        m_journal_base = m_next_write;
    }
    else if (memcmp(old, buffer, k_hard_disk_block_size) == 0)
        return true;
    else
        Journal(lba, old, m_next_write);

    m_redo.clear();
    m_last_write = m_next_write++;
    StoreBlock(lba, buffer);
    return true;
}

bool HardDiskImage::Flush()
{
    if (!IsOpen() || (m_overlay_blocks == 0))
        return true;

    bool copied = m_working_path.empty() ? IsValidPointer(m_file) : CreateWorkingCopy();
    u32 lba = 0;
    u32 count = 1;

    for (; copied && (lba < m_blocks); lba += count)
    {
        u32 slot = m_overlay_index[lba];
        count = 1;

        if (slot == 0)
            continue;

        while ((lba + count < m_blocks) && (m_overlay_index[lba + count] == slot + count))
            count++;

        if (!m_file->WriteAt((u64)lba * k_hard_disk_block_size, &m_overlay[(size_t)(slot - 1) * k_hard_disk_block_size],
            (u64)count * k_hard_disk_block_size))
            break;
    }

    if (!copied || !m_file->Flush() || (lba < m_blocks))
    {
        if (!m_flush_failed)
            Error("Unable to write hard disk image %s, its changes stay in memory", m_path.c_str());

        m_flush_failed = true;
        return false;
    }

    m_overlay_index.clear();
    m_overlay.clear();
    m_overlay_blocks = 0;
    m_flush_failed = false;
    return true;
}

u32 HardDiskImage::GetUnflushedBlocks() const
{
    return m_overlay_blocks;
}

u32 HardDiskImage::GetWriteCount() const
{
    return m_write_count;
}

u64 HardDiskImage::GetSession() const
{
    return ((m_last_write == 0) && (m_previous_session != 0)) ? m_previous_session : m_session;
}

u64 HardDiskImage::GetLastWrite() const
{
    return ((m_last_write == 0) && (m_previous_session != 0)) ? m_previous_write : m_last_write;
}

bool HardDiskImage::Restore(u64 session, u64 write)
{
    if (!IsOpen())
        return false;

    if ((m_previous_session != 0) && (session == m_previous_session) && (write == m_previous_write))
    {
        session = m_session;
        write = 0;
    }

    if (session != m_session)
        return false;

    if (write == m_last_write)
        return true;

    return (write < m_last_write) ? Undo(write) : Redo(write);
}

void HardDiskImage::SetPrevious(u64 session, u64 write)
{
    m_previous_session = session;
    m_previous_write = write;
}

bool HardDiskImage::SaveEndMark(const char* folder) const
{
    u8 data[k_end_mark_size];
    u64 size = 0;
    s64 modified = 0;

    if (!IsOpen() || m_data_path.empty() || !IsValidPointer(folder) || (folder[0] == 0) || (m_overlay_blocks != 0) ||
        !GetDataInfo(&size, &modified))
        return false;

    write_u64_le(data, GetSession());
    write_u64_le(data + 8, GetLastWrite());
    write_u64_le(data + 16, size);
    write_u64_le(data + 24, (u64)modified);
    MediaFile::MakeDirectory(folder);
    return MediaFile::WriteFileAtomic(GetEndMarkPath(folder).c_str(), data, sizeof(data));
}

void HardDiskImage::LoadEndMark(const char* folder)
{
    std::string data;
    u64 size = 0;
    s64 modified = 0;

    if (!IsOpen() || m_data_path.empty() || !IsValidPointer(folder) || (folder[0] == 0) ||
        !MediaFile::ReadFile(GetEndMarkPath(folder).c_str(), k_end_mark_size, &data) || (data.size() != k_end_mark_size) ||
        !GetDataInfo(&size, &modified))
        return;

    const u8* bytes = (const u8*)data.data();

    if ((read_u64_le(bytes + 16) == size) && ((s64)read_u64_le(bytes + 24) == modified))
        SetPrevious(read_u64_le(bytes), read_u64_le(bytes + 8));
}

std::string HardDiskImage::GetEndMarkPath(const char* folder) const
{
    return path_join(folder, m_file_name + "." + crc_key(m_path) + ".mark");
}

bool HardDiskImage::GetDataInfo(u64* size, s64* modified) const
{
    return MediaFile::GetFileInfo(m_data_path.c_str(), size, modified) ||
        ((m_data_path != m_path) && MediaFile::GetFileInfo(m_path.c_str(), size, modified));
}

static bool WriteImageChunk(MediaFile* file, u64 offset, const u8* data, size_t size)
{
    static const u8 zero[4096] = { };
    size_t start = 0;

    for (size_t i = 0; i < size; i += sizeof(zero))
    {
        size_t length = MIN(sizeof(zero), size - i);

        if (memcmp(data + i, zero, length) != 0)
            continue;

        if ((i > start) && !file->WriteAt(offset + start, data + start, i - start))
            return false;

        start = i + length;
    }

    return (start == size) || file->WriteAt(offset + start, data + start, size - start);
}

bool HardDiskImage::CreateWorkingCopy()
{
    std::string temporary = m_working_path + ".tmp";
    MediaFile* copy = MediaFile::OpenNewFile(temporary.c_str(), true);

    if (!IsValidPointer(copy))
        return false;

    std::vector<u8> chunk(1024 * 1024);
    u32 chunk_blocks = (u32)chunk.size() / k_hard_disk_block_size;
    s64 last = (s64)m_blocks * k_hard_disk_block_size - 1;
    u8 zero = 0;
    bool sparse = copy->Seek(last) && (copy->Tell() == last);
    bool ok = !sparse || (copy->Write(&zero, 1) == 1);

    for (u64 lba = 0; ok && (lba < m_blocks); lba += chunk_blocks)
    {
        u32 count = (u32)MIN((u64)chunk_blocks, m_blocks - lba);
        size_t size = (size_t)count * k_hard_disk_block_size;
        u64 offset = lba * k_hard_disk_block_size;
        ok = ReadImage((u32)lba, chunk.data(), count) &&
            (sparse ? WriteImageChunk(copy, offset, chunk.data(), size) : copy->WriteAt(offset, chunk.data(), size));
    }

    ok = copy->Flush() && ok;
    SafeDelete(copy);
    MediaFile* existing = ok ? MediaFile::OpenFile(m_working_path.c_str()) : NULL;
    ok = ok && !IsValidPointer(existing) && MediaFile::RenameFile(temporary.c_str(), m_working_path.c_str());
    SafeDelete(existing);
    MediaFile* file = ok ? MediaFile::OpenFile(m_working_path.c_str(), true) : NULL;

    if (!ok)
        MediaFile::RemoveFile(temporary.c_str());

    if (!IsValidPointer(file))
        return false;

    SafeDelete(m_file);
    CloseChd();
    m_file = file;
    Log("Hard disk working copy created: %s", m_working_path.c_str());
    m_working_path.clear();
    return true;
}

bool HardDiskImage::OpenChd(const char* path)
{
    chd_error error = CHDERR_NONE;
    m_chd_adapter = new ChdFileAdapter;
    m_chd = OpenHardDiskChd(path, m_chd_adapter, &m_blocks, &error);

    if (!IsValidPointer(m_chd))
    {
        Error("Unable to open hard disk CHD %s: %s", path, chd_error_string(error));
        SafeDelete(m_chd_adapter);
        m_blocks = 0;
        return false;
    }

    m_hunk.resize(chd_get_header(m_chd)->hunkbytes);
    m_hunk_index = k_no_hunk;
    return true;
}

void HardDiskImage::CloseChd()
{
    if (IsValidPointer(m_chd))
        chd_close(m_chd);

    InitPointer(m_chd);
    SafeDelete(m_chd_adapter);
    std::vector<u8>().swap(m_hunk);
    m_hunk_index = k_no_hunk;
}

bool HardDiskImage::ReadImage(u32 lba, u8* buffer, u32 count)
{
    if (IsValidPointer(m_file))
        return m_file->ReadAt((u64)lba * k_hard_disk_block_size, buffer, (u64)count * k_hard_disk_block_size);

    u32 hunk_blocks = (u32)m_hunk.size() / k_hard_disk_block_size;

    for (u32 i = 0; i < count; i++)
    {
        u32 hunk = (lba + i) / hunk_blocks;

        if (hunk != m_hunk_index)
        {
            m_hunk_index = (chd_read(m_chd, hunk, m_hunk.data()) == CHDERR_NONE) ? hunk : k_no_hunk;

            if (m_hunk_index == k_no_hunk)
                return false;
        }

        memcpy(buffer + ((size_t)i * k_hard_disk_block_size),
            &m_hunk[(size_t)((lba + i) % hunk_blocks) * k_hard_disk_block_size], k_hard_disk_block_size);
    }

    return true;
}

void HardDiskImage::StoreBlock(u32 lba, const u8* buffer)
{
    if (m_overlay_index.empty())
        m_overlay_index.assign(m_blocks, 0);

    if (m_overlay_index[lba] == 0)
    {
        m_overlay.resize(m_overlay.size() + k_hard_disk_block_size);
        m_overlay_index[lba] = ++m_overlay_blocks;
    }

    memcpy(&m_overlay[(size_t)(m_overlay_index[lba] - 1) * k_hard_disk_block_size], buffer, k_hard_disk_block_size);
    m_write_count++;
}

bool HardDiskImage::Undo(u64 write)
{
    u32 newer = 0;

    while ((newer < m_journal_count) &&
        (m_journal[(m_journal_start + m_journal_count - 1 - newer) % k_hard_disk_journal_entries].write > write))
        newer++;

    if (newer == m_journal_count ? write != m_journal_base :
        m_journal[(m_journal_start + m_journal_count - 1 - newer) % k_hard_disk_journal_entries].write != write)
        return false;

    HardDiskJournalEntry redo;
    bool keep = true;

    for (u32 i = 0; i < newer; i++)
    {
        m_journal_count--;
        const HardDiskJournalEntry& entry = m_journal[(m_journal_start + m_journal_count) % k_hard_disk_journal_entries];
        redo.write = entry.write;
        redo.lba = entry.lba;
        keep = keep && ReadBlock(entry.lba, redo.data);

        if (keep)
            m_redo.push_back(redo);
        else
            m_redo.clear();

        StoreBlock(entry.lba, entry.data);
    }

    m_last_write = write;
    return true;
}

bool HardDiskImage::Redo(u64 write)
{
    size_t count = m_redo.size();
    size_t older = 0;

    while ((older < count) && (m_redo[count - 1 - older].write < write))
        older++;

    if ((older == count) || (m_redo[count - 1 - older].write != write))
        return false;

    u8 current[k_hard_disk_block_size];

    for (size_t i = 0; i <= older; i++)
    {
        HardDiskJournalEntry entry = m_redo.back();
        m_redo.pop_back();

        if (ReadBlock(entry.lba, current))
            Journal(entry.lba, current, entry.write);
        else
        {
            ClearJournal();
            m_journal_base = entry.write;
        }

        StoreBlock(entry.lba, entry.data);
    }

    m_last_write = write;
    return true;
}

void HardDiskImage::Journal(u32 lba, const u8* data, u64 write)
{
    if (m_journal_count == k_hard_disk_journal_entries)
    {
        m_journal_base = m_journal[m_journal_start].write;
        m_journal_start = (m_journal_start + 1) % k_hard_disk_journal_entries;
        m_journal_count--;
    }

    u32 index = (m_journal_start + m_journal_count) % k_hard_disk_journal_entries;

    if (index == m_journal.size())
        m_journal.push_back(HardDiskJournalEntry());

    HardDiskJournalEntry& entry = m_journal[index];
    entry.write = write;
    entry.lba = lba;
    memcpy(entry.data, data, k_hard_disk_block_size);
    m_journal_count++;
}

void HardDiskImage::ClearJournal()
{
    std::vector<HardDiskJournalEntry>().swap(m_journal);
    m_journal_start = 0;
    m_journal_count = 0;
}

bool HardDiskImage::IsImage(const char* path)
{
    if (!IsValidPointer(path))
        return false;

    if (ends_with_no_case(path, ".hdd") || (GetImageId(path) >= 0))
        return true;

    if (ends_with_no_case(path, ".chd"))
        return GetChdHash(path, NULL);

    if (!ends_with_no_case(path, ".hdm"))
        return false;

    MediaFile* file = MediaFile::OpenFile(path);
    bool hard_disk = IsValidPointer(file) && (file->GetSize() > (s64)k_floppy_max_image_size);
    SafeDelete(file);
    return hard_disk;
}

int HardDiskImage::GetImageId(const char* path)
{
    size_t length = IsValidPointer(path) ? strlen(path) : 0;

    if ((length > 3) && (path[length - 3] == '.') && ((path[length - 2] | 0x20) == 'h') &&
        (path[length - 1] >= '0') && (path[length - 1] < '0' + GT_MAX_HARD_DISKS))
        return path[length - 1] - '0';

    return -1;
}

bool HardDiskImage::GetImageBlocks(const char* path, u32* blocks)
{
    if (ends_with_no_case(path, ".chd"))
    {
        ChdFileAdapter adapter;
        chd_error error = CHDERR_NONE;
        chd_file* chd = OpenHardDiskChd(path, &adapter, blocks, &error);

        if (!IsValidPointer(chd))
            return false;

        chd_close(chd);
        return true;
    }

    MediaFile* file = MediaFile::OpenFile(path);
    s64 size = IsValidPointer(file) ? file->GetSize() : -1;
    SafeDelete(file);

    if (size < (s64)k_hard_disk_block_size)
        return false;

    *blocks = (u32)MIN((u64)size / k_hard_disk_block_size, (u64)0xFFFFFFFF);
    return true;
}

bool HardDiskImage::GetChdHash(const char* path, u32* hash)
{
    ChdFileAdapter adapter;
    chd_error error = CHDERR_NONE;
    u32 blocks = 0;
    chd_file* chd = IsValidPointer(path) ? OpenHardDiskChd(path, &adapter, &blocks, &error) : NULL;

    if (!IsValidPointer(chd))
        return false;

    if (IsValidPointer(hash))
    {
        const u8* sha1 = chd_get_header(chd)->sha1;
        *hash = read_u32_be(sha1);
    }

    chd_close(chd);
    return true;
}

bool HardDiskImage::Create(const char* path, u64 size, bool formatted)
{
    u64 min_size = formatted ? (1024 * 1024) : k_hard_disk_block_size;

    if (!IsValidPointer(path) || (size < min_size) || (size > 0x7FFFFFFF))
        return false;

    FILE* file = fopen_utf8(path, "wb");

    if (!IsValidPointer(file))
    {
        Error("Unable to create hard disk image %s", path);
        return false;
    }

    set_file_sparse(path);
    u8 zero = 0;
    bool ok = (fseek(file, (long)(size - 1), SEEK_SET) == 0) && (fwrite(&zero, 1, 1, file) == 1);
    ok = ok && (!formatted || FormatImage(file, (u32)(size / k_hard_disk_block_size)));
    ok = (fclose(file) == 0) && ok;

    if (!ok)
        Error("Unable to create hard disk image %s", path);

    return ok;
}
