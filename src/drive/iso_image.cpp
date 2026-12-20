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
#include <algorithm>
#include "iso_image.h"
#include "dos_fs.h"
#include "../media/crc.h"

static const u32 k_iso_sector_size = 2048;
static const u32 k_iso_descriptor_sector = 16;
static const u32 k_iso_path_table_sector = 18;
static const u32 k_iso_record_size = 33;
static const u32 k_iso_max_identifier = 14;
static const u32 k_iso_label_size = 32;
static const u32 k_iso_fingerprint_offset = 883;
static const int k_iso_max_level = 8;
static const size_t k_iso_max_entries = 131072;
static const size_t k_iso_max_directories = 65535;
static const u64 k_iso_max_file_size = 0xFFFFFFFFULL;
static const char k_iso_standard[] = "CD001";
static const char k_iso_system[] = "GEARTOWNS";
static const char k_iso_label[] = "CDROM";
static const char k_iso_tag[] = "GTWN";

static void write_both_16(u8* p, u16 value)
{
    write_u16_le(p, value);
    write_u16_be(p + 2, value);
}

static void write_both_32(u8* p, u32 value)
{
    write_u32_le(p, value);
    write_u32_be(p + 4, value);
}

static bool get_time_fields(s64 modified, struct tm* local, int* offset)
{
    struct tm utc;

    if ((modified == 0) || !get_host_time((time_t)modified, false, local) || !get_host_time((time_t)modified, true, &utc))
        return false;

    int days = 0;

    if (local->tm_year != utc.tm_year)
        days = (local->tm_year > utc.tm_year) ? 1 : -1;
    else
        days = local->tm_yday - utc.tm_yday;

    int minutes = (days * 1440) + ((local->tm_hour - utc.tm_hour) * 60) + (local->tm_min - utc.tm_min);
    *offset = CLAMP(minutes / 15, -48, 52);
    return true;
}

static void write_record_time(u8* out, s64 modified)
{
    struct tm local;
    int offset = 0;
    memset(out, 0, 7);

    if (!get_time_fields(modified, &local, &offset))
        return;

    out[0] = (u8)CLAMP(local.tm_year, 0, 255);
    out[1] = (u8)(local.tm_mon + 1);
    out[2] = (u8)local.tm_mday;
    out[3] = (u8)local.tm_hour;
    out[4] = (u8)local.tm_min;
    out[5] = (u8)local.tm_sec;
    out[6] = (u8)(s8)offset;
}

static void write_volume_time(u8* out, s64 modified)
{
    struct tm local;
    int offset = 0;
    memset(out, '0', 16);
    out[16] = 0;

    if (!get_time_fields(modified, &local, &offset))
        return;

    char text[32];
    snprintf(text, sizeof(text), "%04d%02d%02d%02d%02d%02d00", CLAMP(local.tm_year + 1900, 1, 9999), local.tm_mon + 1,
        local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
    memcpy(out, text, 16);
    out[16] = (u8)(s8)offset;
}

static u32 get_identifier(const IsoImage_Entry& entry, u8* identifier)
{
    std::string name = dos_fs_entry_name((const u8*)entry.short_name);

    if (!entry.directory)
        name += entry.short_name[8] == ' ' ? ".;1" : ";1";

    memcpy(identifier, name.data(), name.size());
    return (u32)name.size();
}

static void add_record(std::vector<u8>* content, const u8* identifier, u32 identifier_size, u32 extent, u32 length,
    bool directory, s64 modified)
{
    u32 size = (k_iso_record_size + identifier_size + 1) & ~1U;
    u32 used = (u32)(content->size() % k_iso_sector_size);

    if ((used + size) > k_iso_sector_size)
        content->resize(content->size() + (k_iso_sector_size - used), 0);

    size_t start = content->size();
    content->resize(start + size, 0);
    u8* record = content->data() + start;
    record[0] = (u8)size;
    write_both_32(record + 2, extent);
    write_both_32(record + 10, length);
    write_record_time(record + 18, modified);
    record[25] = directory ? 0x02 : 0x00;
    write_both_16(record + 28, 1);
    record[32] = (u8)identifier_size;
    memcpy(record + 33, identifier, identifier_size);
}

IsoImageFile::IsoImageFile()
{
    for (u32 i = 0; i < k_iso_open_sources; i++)
        InitPointer(m_sources[i]);

    Close();
}

IsoImageFile::~IsoImageFile()
{
    Close();
}

bool IsoImageFile::Open(const char* path, bool writable)
{
    Close();

    if (writable || !IsValidPointer(path))
        return false;

    std::string name = path_filename(path);
    SetLabel(name.empty() ? k_iso_label : name.c_str());
    m_entries.resize(1);
    m_entries[0].directory = true;

    if (!WalkFolder(path, 0, 1))
    {
        m_error = "Unable to read the folder";
        return false;
    }

    for (size_t i = 1; i < m_entries.size(); i++)
    {
        if (!m_entries[i].directory && (m_entries[i].modified > m_volume_time))
            m_volume_time = m_entries[i].modified;
    }

    DateFolder(0);
    AssignNames(0);

    if (!Build())
    {
        m_error = "The folder has too many directories or files for an ISO 9660 disc";
        return false;
    }

    return true;
}

s64 IsoImageFile::DateFolder(u32 directory)
{
    s64 newest = 0;

    for (size_t i = 0; i < m_entries[directory].children.size(); i++)
    {
        u32 child = m_entries[directory].children[i];
        s64 modified = m_entries[child].directory ? DateFolder(child) : m_entries[child].modified;
        newest = MAX(newest, modified);
    }

    m_entries[directory].modified = newest != 0 ? newest : m_volume_time;
    return newest;
}

void IsoImageFile::SetLabel(const char* label)
{
    std::string text(label);
    std::string result;

    for (size_t i = 0; (i < text.size()) && (result.size() < k_iso_label_size); i++)
    {
        u8 byte = (u8)text[i];

        if ((byte & 0xC0) == 0x80)
            continue;

        char c = to_upper_ascii(text[i]);
        result += dos_fs_is_character(c, k_dos_iso_names.characters) ? c : '_';
    }

    memcpy(m_label, result.c_str(), result.size() + 1);
}

u32 IsoImageFile::GetFingerprint() const
{
    u32 crc = CalculateCRC32(0, m_label, strlen(m_label));
    HashEntries(0, &crc);
    return crc;
}

u32 IsoImageFile::GetLeftOut() const
{
    return m_left_out;
}

static bool sort_runs(const IsoImage_Run& a, const IsoImage_Run& b)
{
    return a.first < b.first;
}

bool IsoImageFile::Build()
{
    if (!Layout())
        return false;

    u8 sector[k_iso_sector_size] = { };
    WriteDescriptor(sector);
    AddMetadata(k_iso_descriptor_sector, sector, sizeof(sector));
    memset(sector, 0, sizeof(sector));
    sector[0] = 255;
    memcpy(sector + 1, k_iso_standard, 5);
    sector[6] = 1;
    AddMetadata(k_iso_descriptor_sector + 1, sector, sizeof(sector));
    std::vector<u8> content;
    BuildPathTable(false, &content);
    content.resize((size_t)m_path_sectors * k_iso_sector_size, 0);
    AddMetadata(k_iso_path_table_sector, content.data(), content.size());
    BuildPathTable(true, &content);
    content.resize((size_t)m_path_sectors * k_iso_sector_size, 0);
    AddMetadata(k_iso_path_table_sector + m_path_sectors, content.data(), content.size());

    for (size_t i = 0; i < m_order.size(); i++)
    {
        BuildDirectory(m_order[i], &content);
        AddMetadata(m_entries[m_order[i]].extent, content.data(), content.size());
        const std::vector<u32>& children = m_entries[m_order[i]].children;

        for (size_t j = 0; j < children.size(); j++)
        {
            const IsoImage_Entry& entry = m_entries[children[j]];

            if (entry.directory || (entry.size == 0))
                continue;

            IsoImage_Run run = { entry.extent, (u32)((entry.size + k_iso_sector_size - 1) / k_iso_sector_size),
                (int)children[j], 0 };
            m_runs.push_back(run);
        }
    }

    std::sort(m_runs.begin(), m_runs.end(), sort_runs);
    return true;
}

void IsoImageFile::ReadSector(u32 lba, u8* buffer)
{
    memset(buffer, 0, k_iso_sector_size);
    size_t low = 0;
    size_t high = m_runs.size();

    while (low < high)
    {
        size_t middle = (low + high) / 2;

        if (m_runs[middle].first + m_runs[middle].count <= lba)
            low = middle + 1;
        else
            high = middle;
    }

    if ((low >= m_runs.size()) || (m_runs[low].first > lba))
        return;

    const IsoImage_Run& run = m_runs[low];
    u64 offset = run.offset + ((u64)(lba - run.first) * k_iso_sector_size);

    if (run.entry < 0)
    {
        memcpy(buffer, m_metadata.data() + offset, k_iso_sector_size);
        return;
    }

    const IsoImage_Entry& entry = m_entries[run.entry];
    MediaFile* file = offset < entry.size ? OpenSource((u32)run.entry) : NULL;

    if (IsValidPointer(file))
        file->ReadAt(offset, buffer, MIN((u64)k_iso_sector_size, entry.size - offset));
}

void IsoImageFile::AddMetadata(u32 first, const u8* data, size_t size)
{
    IsoImage_Run run = { first, (u32)(size / k_iso_sector_size), -1, (u64)m_metadata.size() };
    m_metadata.insert(m_metadata.end(), data, data + size);
    m_runs.push_back(run);
}

MediaFile* IsoImageFile::OpenSource(u32 index)
{
    for (u32 i = 0; i < k_iso_open_sources; i++)
    {
        if (IsValidPointer(m_sources[i]) && (m_source_index[i] == index))
            return m_sources[i];
    }

    u32 slot = m_next_source;
    m_next_source = (m_next_source + 1) % k_iso_open_sources;
    SafeDelete(m_sources[slot]);
    const char* path = m_entries[index].source.c_str();
    if (MediaFile::IsFolderLink(path))
        return NULL;

    m_sources[slot] = MediaFile::OpenFile(path);
    m_source_index[slot] = index;
    return m_sources[slot];
}

const char* IsoImageFile::GetError() const
{
    return m_error;
}

bool IsoImageFile::Create(const char* path)
{
    UNUSED(path);
    return false;
}

void IsoImageFile::Close()
{
    for (u32 i = 0; i < k_iso_open_sources; i++)
        SafeDelete(m_sources[i]);

    m_next_source = 0;
    m_entries.clear();
    m_order.clear();
    m_metadata.clear();
    m_runs.clear();
    m_left_out = 0;
    m_total = 0;
    m_volume_time = 0;
    m_position = 0;
    m_error = "";
}

bool IsoImageFile::IsOpen() const
{
    return m_total != 0;
}

bool IsoImageFile::IsValid() const
{
    return IsOpen();
}

bool IsoImageFile::CanSeek() const
{
    return IsOpen();
}

s64 IsoImageFile::GetSize()
{
    return (s64)m_total * k_iso_sector_size;
}

s64 IsoImageFile::Tell()
{
    return m_position;
}

bool IsoImageFile::Seek(s64 offset)
{
    if (offset < 0 || !IsOpen())
        return false;

    m_position = offset;
    return true;
}

s64 IsoImageFile::Read(void* buffer, u64 size)
{
    u64 end = (u64)GetSize();

    if ((m_position < 0) || ((u64)m_position >= end))
        return 0;

    size = MIN(size, end - (u64)m_position);
    u8* out = (u8*)buffer;
    u8 sector[k_iso_sector_size];
    u64 done = 0;

    while (done < size)
    {
        u64 offset = (u64)m_position + done;
        u32 skip = (u32)(offset % k_iso_sector_size);
        u32 chunk = (u32)MIN((u64)(k_iso_sector_size - skip), size - done);

        if ((skip == 0) && (chunk == k_iso_sector_size))
            ReadSector((u32)(offset / k_iso_sector_size), out + done);
        else
        {
            ReadSector((u32)(offset / k_iso_sector_size), sector);
            memcpy(out + done, sector + skip, chunk);
        }

        done += chunk;
    }

    m_position += (s64)size;
    return (s64)size;
}

s64 IsoImageFile::Write(const void* buffer, u64 size)
{
    UNUSED(buffer);
    UNUSED(size);
    return -1;
}

bool IsoImageFile::Flush()
{
    return true;
}

bool IsoImageFile::WalkFolder(const std::string& path, u32 directory, int level)
{
    std::vector<std::string> folders;
    std::vector<std::string> files;

    if (!MediaFile::ListDirectory(path.c_str(), folders, files))
        return false;

    for (size_t i = 0; i < files.size(); i++)
    {
        std::string item = path_join(path, files[i]);
        u64 size = 0;
        s64 modified = 0;

        if (dos_fs_is_clutter(files[i]) || MediaFile::IsFolderLink(item.c_str()))
            continue;

        if ((m_entries.size() >= k_iso_max_entries) || !MediaFile::GetFileInfo(item.c_str(), &size, &modified) ||
            (size > k_iso_max_file_size))
        {
            m_left_out++;
            continue;
        }

        u32 entry = AddEntry(directory, files[i], false);
        m_entries[entry].source = item;
        m_entries[entry].size = size;
        m_entries[entry].modified = modified;
    }

    for (size_t i = 0; i < folders.size(); i++)
    {
        std::string item = path_join(path, folders[i]);

        if (dos_fs_is_clutter(folders[i]) || MediaFile::IsFolderLink(item.c_str()))
            continue;

        if ((level >= k_iso_max_level) || (m_entries.size() >= k_iso_max_entries))
        {
            m_left_out++;
            continue;
        }

        u32 entry = AddEntry(directory, folders[i], true);

        if (!WalkFolder(item, entry, level + 1))
        {
            m_entries[directory].children.pop_back();
            m_entries.pop_back();
            m_left_out++;
        }
    }

    return true;
}

u32 IsoImageFile::AddEntry(u32 directory, const std::string& name, bool is_directory)
{
    u32 index = (u32)m_entries.size();
    m_entries.resize(index + 1);
    IsoImage_Entry& entry = m_entries[index];
    entry.name = name;
    memset(entry.short_name, ' ', sizeof(entry.short_name));
    entry.directory = is_directory;
    entry.size = 0;
    entry.modified = 0;
    entry.parent = directory;
    entry.extent = 0;
    entry.length = 0;
    m_entries[directory].children.push_back(index);
    return index;
}

void IsoImageFile::AssignNames(u32 directory)
{
    std::vector<u32>& children = m_entries[directory].children;
    std::vector<std::string> names;
    std::vector<bool> folders;
    std::vector<std::string> short_names;

    for (size_t i = 0; i < children.size(); i++)
    {
        names.push_back(m_entries[children[i]].name);
        folders.push_back(m_entries[children[i]].directory);
    }

    dos_fs_assign_names(names, folders, k_dos_iso_names, &short_names);
    std::vector<std::pair<std::string, u32> > sorted;

    for (size_t i = 0; i < children.size(); i++)
    {
        IsoImage_Entry& entry = m_entries[children[i]];
        memcpy(entry.short_name, short_names[i].data(), sizeof(entry.short_name));
        sorted.push_back(std::make_pair(short_names[i], children[i]));

        if (entry.directory)
            AssignNames(children[i]);
    }

    std::sort(sorted.begin(), sorted.end());

    for (size_t i = 0; i < sorted.size(); i++)
        children[i] = sorted[i].second;
}

void IsoImageFile::HashEntries(u32 directory, u32* crc) const
{
    for (size_t i = 0; i < m_entries[directory].children.size(); i++)
    {
        const IsoImage_Entry& entry = m_entries[m_entries[directory].children[i]];
        u8 data[17];
        write_u64_le(data, entry.directory ? entry.children.size() : entry.size);
        write_u64_le(data + 8, (u64)entry.modified);
        data[16] = entry.directory ? 1 : 0;

        *crc = CalculateCRC32(*crc, entry.name.data(), entry.name.size());
        *crc = CalculateCRC32(*crc, data, sizeof(data));

        if (entry.directory)
            HashEntries(m_entries[directory].children[i], crc);
    }
}

bool IsoImageFile::Layout()
{
    m_order.clear();
    m_order.push_back(0);

    for (size_t i = 0; i < m_order.size(); i++)
    {
        const std::vector<u32>& children = m_entries[m_order[i]].children;

        for (size_t j = 0; j < children.size(); j++)
        {
            if (m_entries[children[j]].directory)
                m_order.push_back(children[j]);
        }
    }

    if (m_order.size() > k_iso_max_directories)
        return false;

    std::vector<u8> content;
    BuildPathTable(false, &content);
    m_path_size = (u32)content.size();
    m_path_sectors = (m_path_size + k_iso_sector_size - 1) / k_iso_sector_size;
    u64 next = k_iso_path_table_sector + (2 * m_path_sectors);

    for (size_t i = 0; i < m_order.size(); i++)
    {
        IsoImage_Entry& entry = m_entries[m_order[i]];
        BuildDirectory(m_order[i], &content);
        entry.length = (u32)content.size();
        entry.extent = (u32)next;
        next += content.size() / k_iso_sector_size;
    }

    for (size_t i = 0; i < m_order.size(); i++)
    {
        const std::vector<u32>& children = m_entries[m_order[i]].children;

        for (size_t j = 0; j < children.size(); j++)
        {
            IsoImage_Entry& entry = m_entries[children[j]];

            if (entry.directory)
                continue;

            u64 sectors = (entry.size + k_iso_sector_size - 1) / k_iso_sector_size;
            entry.extent = (u32)next;
            next += MAX(sectors, (u64)1);
        }
    }

    if (next > 0xFFFFFFFFULL)
        return false;

    m_total = (u32)next;
    return true;
}

void IsoImageFile::BuildDirectory(u32 directory, std::vector<u8>* content) const
{
    const IsoImage_Entry& entry = m_entries[directory];
    const IsoImage_Entry& parent = m_entries[entry.parent];
    const u8 self_identifier[1] = { 0 };
    const u8 parent_identifier[1] = { 1 };
    content->clear();
    add_record(content, self_identifier, 1, entry.extent, entry.length, true, entry.modified);
    add_record(content, parent_identifier, 1, parent.extent, parent.length, true, parent.modified);

    for (size_t i = 0; i < entry.children.size(); i++)
    {
        const IsoImage_Entry& child = m_entries[entry.children[i]];
        u8 identifier[k_iso_max_identifier];
        u32 size = get_identifier(child, identifier);
        add_record(content, identifier, size, child.extent, child.directory ? child.length : (u32)child.size,
            child.directory, child.modified);
    }

    content->resize((content->size() + k_iso_sector_size - 1) / k_iso_sector_size * k_iso_sector_size, 0);
}

void IsoImageFile::BuildPathTable(bool big_endian, std::vector<u8>* content) const
{
    std::vector<u32> numbers(m_entries.size(), 1);
    content->clear();

    for (size_t i = 0; i < m_order.size(); i++)
    {
        const IsoImage_Entry& entry = m_entries[m_order[i]];
        u8 identifier[k_iso_max_identifier] = { };
        u32 size = (i == 0) ? 1 : get_identifier(entry, identifier);
        u8 record[8] = { };
        numbers[m_order[i]] = (u32)i + 1;
        record[0] = (u8)size;

        if (big_endian)
        {
            write_u32_be(record + 2, entry.extent);
            write_u16_be(record + 6, (u16)numbers[entry.parent]);
        }
        else
        {
            write_u32_le(record + 2, entry.extent);
            write_u16_le(record + 6, (u16)numbers[entry.parent]);
        }

        content->insert(content->end(), record, record + sizeof(record));
        content->insert(content->end(), identifier, identifier + size);

        if ((size & 1) != 0)
            content->push_back(0);
    }
}

void IsoImageFile::WriteDescriptor(u8* sector) const
{
    const IsoImage_Entry& root = m_entries[0];
    memset(sector, 0, k_iso_sector_size);
    memset(sector + 8, ' ', 32);
    memset(sector + 40, ' ', 32);
    memset(sector + 190, ' ', 128 * 4);
    memset(sector + 702, ' ', 37 * 3);
    sector[0] = 1;
    memcpy(sector + 1, k_iso_standard, 5);
    sector[6] = 1;
    memcpy(sector + 8, k_iso_system, strlen(k_iso_system));
    memcpy(sector + 40, m_label, strlen(m_label));
    write_both_32(sector + 80, m_total);
    write_both_16(sector + 120, 1);
    write_both_16(sector + 124, 1);
    write_both_16(sector + 128, (u16)k_iso_sector_size);
    write_both_32(sector + 132, m_path_size);
    write_u32_le(sector + 140, k_iso_path_table_sector);
    write_u32_be(sector + 148, k_iso_path_table_sector + m_path_sectors);
    std::vector<u8> record;
    const u8 self_identifier[1] = { 0 };
    add_record(&record, self_identifier, 1, root.extent, root.length, true, root.modified);
    memcpy(sector + 156, record.data(), 34);
    memcpy(sector + 574, k_iso_system, strlen(k_iso_system));
    write_volume_time(sector + 813, m_volume_time);
    write_volume_time(sector + 830, m_volume_time);
    write_volume_time(sector + 847, 0);
    write_volume_time(sector + 864, m_volume_time);
    sector[881] = 1;
    memcpy(sector + k_iso_fingerprint_offset, k_iso_tag, 4);
    write_u32_le(sector + k_iso_fingerprint_offset + 4, GetFingerprint());
}
