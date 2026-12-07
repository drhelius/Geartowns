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

#include <algorithm>
#include "fat_volume.h"
#include "dos_fs.h"
#include "../media/media_file.h"

static const u8 k_fat_volume_dot[11] = { '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };
static const u8 k_fat_volume_dot_dot[11] = { '.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };

FatVolume::FatVolume()
{
    InitPointer(m_raw);
    m_cluster_size = 0;
    m_fat = 0;
    m_fat_size = 0;
    m_fats = 0;
    m_root = 0;
    m_root_entries = 0;
    m_data = 0;
    m_clusters = 0;
    m_next = 2;
    Clear();
}

bool FatVolume::Open(u8* raw, u32 size, u32 sector_size)
{
    InitPointer(m_raw);
    Clear();

    if (!IsValidPointer(raw) || (size < 512) || (read_u16_le(raw + 11) != sector_size))
        return Fail(FAT_VOLUME_NOT_FAT);

    u32 cluster_sectors = raw[13];
    u32 reserved = read_u16_le(raw + 14);
    u32 fats = raw[16];
    u32 root_entries = read_u16_le(raw + 17);
    u32 total = read_u16_le(raw + 19) != 0 ? read_u16_le(raw + 19) : read_u32_le(raw + 32);
    u32 fat_sectors = read_u16_le(raw + 22);

    if ((sector_size < 128) || ((sector_size & (sector_size - 1)) != 0) || (cluster_sectors == 0) ||
        ((cluster_sectors & (cluster_sectors - 1)) != 0) || (reserved == 0) || (fats == 0) || (fats > 2) ||
        (root_entries == 0) || (fat_sectors == 0))
        return Fail(FAT_VOLUME_NOT_FAT);

    u64 end = (u64)total * sector_size;
    u64 root = (u64)(reserved + (fats * fat_sectors)) * sector_size;
    u64 data = root + ((((u64)root_entries * k_fat_volume_entry_size) + sector_size - 1) / sector_size) * sector_size;
    u64 cluster_size = (u64)cluster_sectors * sector_size;
    u64 fat_size = (u64)fat_sectors * sector_size;

    if ((end > size) || (data >= end))
        return Fail(FAT_VOLUME_NOT_FAT);

    u64 clusters = (end - data) / cluster_size;

    const u8* fat = raw + (reserved * sector_size);

    if ((clusters == 0) || (clusters > k_fat_volume_max_clusters) || ((((clusters + 2) * 3) + 1) / 2 > fat_size) ||
        (fat[0] < 0xF0) || (fat[1] != 0xFF) || (fat[2] != 0xFF))
        return Fail(FAT_VOLUME_NOT_FAT);

    m_raw = raw;
    m_cluster_size = (u32)cluster_size;
    m_fat = reserved * sector_size;
    m_fat_size = (u32)fat_size;
    m_fats = fats;
    m_root = (u32)root;
    m_root_entries = root_entries;
    m_data = (u32)data;
    m_clusters = (u32)clusters;
    m_next = 2;
    return true;
}

bool FatVolume::AddFolder(const char* path)
{
    if (!IsValidPointer(m_raw))
        return false;

    Clear();

    if (!IsValidPointer(path) || !Walk(path, 0))
        return Fail(FAT_VOLUME_UNREADABLE, IsValidPointer(path) ? path : "");

    return Write();
}

bool FatVolume::AddFiles(const std::vector<std::string>& paths)
{
    if (!IsValidPointer(m_raw))
        return false;

    Clear();

    for (size_t i = 0; (i < paths.size()) && !m_overflow; i++)
    {
        if (MediaFile::IsDirectory(paths[i].c_str()))
            m_result.left_out++;
        else
            AddItem(0, paths[i], path_filename(paths[i]), false);
    }

    return Write();
}

const FatVolume_Result& FatVolume::GetResult() const
{
    return m_result;
}

void FatVolume::WriteEntry(u8* entry, const u8* short_name, u8 attributes, s64 modified, u32 cluster, u32 size)
{
    u16 date = 0;
    u16 time_value = 0;
    host_time_to_dos(modified, &date, &time_value);
    memset(entry, 0, k_fat_volume_entry_size);
    memcpy(entry, short_name, 11);
    entry[11] = attributes;
    write_u16_le(entry + 22, time_value);
    write_u16_le(entry + 24, date);
    write_u16_le(entry + 26, (u16)cluster);
    write_u32_le(entry + 28, size);
}

void FatVolume::Clear()
{
    m_items.clear();
    m_items.resize(1);
    m_items[0].directory = true;
    m_items[0].size = 0;
    m_items[0].modified = 0;
    m_items[0].replaces = 0;
    memset(m_items[0].short_name, ' ', sizeof(m_items[0].short_name));
    m_overflow = false;
    m_result.error = FAT_VOLUME_OK;
    m_result.files = 0;
    m_result.folders = 0;
    m_result.renamed = 0;
    m_result.replaced = 0;
    m_result.left_out = 0;
    m_result.free_entries = 0;
    m_result.needed = 0;
    m_result.free = 0;
    m_result.path.clear();
}

bool FatVolume::Fail(FatVolume_Error error, const std::string& path)
{
    m_result.error = error;
    m_result.path = path;
    return false;
}

bool FatVolume::Walk(const std::string& path, u32 directory)
{
    std::vector<std::string> folders;
    std::vector<std::string> files;

    if (!MediaFile::ListDirectory(path.c_str(), folders, files))
        return false;

    for (size_t i = 0; (i < files.size()) && !m_overflow; i++)
    {
        if (dos_fs_is_clutter(files[i]))
            continue;

        std::string item(path);
        append_path_component(item, files[i].c_str());
        AddItem(directory, item, files[i], false);
    }

    for (size_t i = 0; (i < folders.size()) && !m_overflow; i++)
    {
        std::string item(path);
        append_path_component(item, folders[i].c_str());

        if (dos_fs_is_clutter(folders[i]) || MediaFile::IsFolderLink(item.c_str()))
            continue;

        u32 folder = AddItem(directory, item, folders[i], true);

        if ((folder != 0) && !Walk(item, folder))
            m_result.left_out++;
    }

    return true;
}

u32 FatVolume::AddItem(u32 directory, const std::string& path, const std::string& name, bool is_directory)
{
    u64 size = 0;
    s64 modified = 0;

    if (!MediaFile::GetFileInfo(path.c_str(), &size, &modified))
    {
        m_result.left_out++;
        return 0;
    }

    if (m_items.size() >= k_fat_volume_max_items)
    {
        m_overflow = true;
        return 0;
    }

    u32 index = (u32)m_items.size();
    m_items.resize(index + 1);
    FatVolume_Item& item = m_items[index];
    item.name = name;
    item.path = path;
    item.directory = is_directory;
    item.size = is_directory ? 0 : size;
    item.modified = modified;
    item.replaces = 0;
    memset(item.short_name, ' ', sizeof(item.short_name));
    m_items[directory].children.push_back(index);
    return index;
}

bool FatVolume::Write()
{
    ClearRootTail();
    MatchReplacements();
    AssignNames(0, 0);

    u64 clusters = 0;
    u32 entries = 0;
    u32 freed = 0;
    CountNeeded(0, &clusters, &entries, &freed);
    m_result.needed = clusters * m_cluster_size;
    m_result.free = (u64)(CountFreeClusters() + freed) * m_cluster_size;
    m_result.free_entries = CountFreeRootEntries();

    if (m_overflow || (m_result.needed > m_result.free))
        return Fail(FAT_VOLUME_FULL);

    if (entries > m_result.free_entries)
        return Fail(FAT_VOLUME_ROOT_FULL);

    const std::vector<u32>& children = m_items[0].children;

    for (size_t i = 0; i < children.size(); i++)
    {
        const FatVolume_Item& item = m_items[children[i]];

        if (item.replaces != 0)
            FreeChain(read_u16_le(m_raw + item.replaces + 26));
    }

    return WriteDirectory(0, 0);
}

void FatVolume::MatchReplacements()
{
    const std::vector<u32>& children = m_items[0].children;

    for (size_t i = 0; i < children.size(); i++)
    {
        FatVolume_Item& item = m_items[children[i]];

        if (item.directory)
            continue;

        std::vector<std::string> names(1, item.name);
        std::vector<bool> folders(1, false);
        std::vector<std::string> short_names;
        dos_fs_assign_names(names, folders, k_dos_fat_names, &short_names);
        const u8* short_name = (const u8*)short_names[0].data();
        u8* entry = FindRootFile(short_name);

        if (!IsValidPointer(entry) || (dos_fs_entry_name(short_name) != to_upper_ascii(item.name)))
            continue;

        u32 offset = (u32)(entry - m_raw);
        bool taken = false;

        for (size_t j = 0; (j < i) && !taken; j++)
            taken = m_items[children[j]].replaces == offset;

        if (taken)
            continue;

        item.replaces = offset;
        memcpy(item.short_name, short_name, sizeof(item.short_name));
    }
}

void FatVolume::AssignNames(u32 directory, u32 path_length)
{
    std::vector<u32> pending;
    std::vector<std::string> names;
    std::vector<bool> folders;
    std::vector<std::string> short_names;
    std::vector<u32>& children = m_items[directory].children;

    if (directory == 0)
        ListRootNames(&names, &folders);

    size_t existing = names.size();

    for (size_t i = 0; i < children.size(); i++)
    {
        const FatVolume_Item& item = m_items[children[i]];

        if (item.replaces != 0)
            continue;

        pending.push_back(children[i]);
        names.push_back(item.name);
        folders.push_back(item.directory);
    }

    dos_fs_assign_names(names, folders, k_dos_fat_names, &short_names);

    for (size_t i = 0; i < pending.size(); i++)
        memcpy(m_items[pending[i]].short_name, short_names[existing + i].data(), sizeof(m_items[pending[i]].short_name));

    std::vector<std::pair<std::string, u32> > sorted;

    for (size_t i = 0; i < children.size(); i++)
    {
        const FatVolume_Item& item = m_items[children[i]];
        std::string name = dos_fs_entry_name(item.short_name);

        if (item.directory && (path_length + (path_length > 0 ? 1 : 0) + name.size() > k_fat_volume_max_path))
        {
            m_result.left_out += 1 + CountItems(children[i]);
            continue;
        }

        if (name != to_upper_ascii(item.name))
            m_result.renamed++;

        sorted.push_back(std::make_pair(std::string((const char*)item.short_name, sizeof(item.short_name)), children[i]));
    }

    std::sort(sorted.begin(), sorted.end());
    children.clear();

    for (size_t i = 0; i < sorted.size(); i++)
        children.push_back(sorted[i].second);

    for (size_t i = 0; i < children.size(); i++)
    {
        const FatVolume_Item& item = m_items[children[i]];

        if (item.directory)
            AssignNames(children[i], path_length + (path_length > 0 ? 1 : 0) +
                (u32)dos_fs_entry_name(item.short_name).size());
    }
}

void FatVolume::CountNeeded(u32 directory, u64* clusters, u32* entries, u32* freed) const
{
    const std::vector<u32>& children = m_items[directory].children;

    for (size_t i = 0; i < children.size(); i++)
    {
        const FatVolume_Item& item = m_items[children[i]];

        if (item.replaces != 0)
            *freed += CountChain(read_u16_le(m_raw + item.replaces + 26));
        else if (directory == 0)
            (*entries)++;

        if (item.directory)
        {
            *clusters += GetClusters((u64)(item.children.size() + 2) * k_fat_volume_entry_size);
            CountNeeded(children[i], clusters, entries, freed);
        }
        else
            *clusters += GetClusters(item.size);
    }
}

u32 FatVolume::CountItems(u32 directory) const
{
    const std::vector<u32>& children = m_items[directory].children;
    u32 count = (u32)children.size();

    for (size_t i = 0; i < children.size(); i++)
        count += CountItems(children[i]);

    return count;
}

bool FatVolume::WriteDirectory(u32 directory, u32 cluster)
{
    const std::vector<u32>& children = m_items[directory].children;

    for (size_t i = 0; i < children.size(); i++)
    {
        const FatVolume_Item& item = m_items[children[i]];
        u8* entry = NULL;

        if (directory != 0)
            entry = GetDirectoryEntry(cluster, (u32)i + 2);
        else if (item.replaces != 0)
            entry = m_raw + item.replaces;
        else
            entry = FindFreeRootEntry();

        if (item.directory)
        {
            u32 first = Allocate(GetClusters((u64)(item.children.size() + 2) * k_fat_volume_entry_size));

            if (first == 0)
                return Fail(FAT_VOLUME_FULL);

            WriteChain(first, NULL, 0);
            WriteEntry(GetDirectoryEntry(first, 0), k_fat_volume_dot, k_fat_volume_directory, item.modified, first, 0);
            WriteEntry(GetDirectoryEntry(first, 1), k_fat_volume_dot_dot, k_fat_volume_directory, item.modified, cluster, 0);
            WriteEntry(entry, item.short_name, k_fat_volume_directory, item.modified, first, 0);
            m_result.folders++;

            if (!WriteDirectory(children[i], first))
                return false;

            continue;
        }

        std::vector<u8> data;

        if (!MediaFile::ReadFile(item.path.c_str(), (u64)m_clusters * m_cluster_size, &data, true))
            return Fail(FAT_VOLUME_UNREADABLE, item.path);

        u32 count = GetClusters(data.size());
        u32 first = Allocate(count);

        if ((count > 0) && (first == 0))
            return Fail(FAT_VOLUME_FULL);

        WriteChain(first, data.data(), (u32)data.size());
        WriteEntry(entry, item.short_name, k_fat_volume_archive, item.modified, first, (u32)data.size());
        m_result.files++;

        if (item.replaces != 0)
            m_result.replaced++;
    }

    return true;
}

void FatVolume::ListRootNames(std::vector<std::string>* names, std::vector<bool>* folders) const
{
    for (u32 i = 0; i < m_root_entries; i++)
    {
        const u8* entry = GetRootEntry(i);

        if (entry[0] == 0)
            break;

        if ((entry[0] == k_fat_volume_deleted) || (entry[11] == k_fat_volume_long_name))
            continue;

        names->push_back(dos_fs_entry_name(entry));
        folders->push_back((entry[11] & k_fat_volume_directory) != 0);
    }
}

void FatVolume::ClearRootTail()
{
    bool ended = false;

    for (u32 i = 0; i < m_root_entries; i++)
    {
        u8* entry = GetRootEntry(i);

        if (ended)
            entry[0] = 0;
        else
            ended = entry[0] == 0;
    }
}

u8* FatVolume::GetRootEntry(u32 index) const
{
    return m_raw + m_root + (index * k_fat_volume_entry_size);
}

u8* FatVolume::FindRootFile(const u8* short_name) const
{
    for (u32 i = 0; i < m_root_entries; i++)
    {
        u8* entry = GetRootEntry(i);

        if (entry[0] == 0)
            break;

        if ((entry[0] != k_fat_volume_deleted) && (entry[11] != k_fat_volume_long_name) &&
            ((entry[11] & (k_fat_volume_volume_label | k_fat_volume_directory)) == 0) &&
            (memcmp(entry, short_name, 11) == 0))
            return entry;
    }

    return NULL;
}

u8* FatVolume::FindFreeRootEntry() const
{
    for (u32 i = 0; i < m_root_entries; i++)
    {
        u8* entry = GetRootEntry(i);

        if ((entry[0] == 0) || (entry[0] == k_fat_volume_deleted))
            return entry;
    }

    return NULL;
}

u32 FatVolume::CountFreeRootEntries() const
{
    u32 count = 0;

    for (u32 i = 0; i < m_root_entries; i++)
    {
        const u8* entry = GetRootEntry(i);

        if ((entry[0] == 0) || (entry[0] == k_fat_volume_deleted))
            count++;
    }

    return count;
}

u8* FatVolume::GetDirectoryEntry(u32 cluster, u32 index) const
{
    u32 per_cluster = m_cluster_size / k_fat_volume_entry_size;

    for (u32 i = 0; i < index / per_cluster; i++)
        cluster = GetFatEntry(cluster);

    return GetCluster(cluster) + ((index % per_cluster) * k_fat_volume_entry_size);
}

u8* FatVolume::GetCluster(u32 cluster) const
{
    return m_raw + m_data + ((cluster - 2) * m_cluster_size);
}

u32 FatVolume::GetClusters(u64 size) const
{
    return (u32)((size + m_cluster_size - 1) / m_cluster_size);
}

u32 FatVolume::GetFatEntry(u32 cluster) const
{
    u32 value = read_u16_le(m_raw + m_fat + cluster + (cluster / 2));
    return (cluster & 1) ? (value >> 4) : (value & 0xFFF);
}

void FatVolume::SetFatEntry(u32 cluster, u32 value)
{
    for (u32 i = 0; i < m_fats; i++)
    {
        u8* entry = m_raw + m_fat + (i * m_fat_size) + cluster + (cluster / 2);
        u32 old = read_u16_le(entry);
        u32 updated = (cluster & 1) ? ((old & 0x000F) | (value << 4)) : ((old & 0xF000) | (value & 0xFFF));
        write_u16_le(entry, (u16)updated);
    }
}

bool FatVolume::IsDataCluster(u32 cluster) const
{
    return (cluster >= 2) && (cluster < m_clusters + 2);
}

u32 FatVolume::CountFreeClusters() const
{
    u32 count = 0;

    for (u32 cluster = 2; cluster < m_clusters + 2; cluster++)
    {
        if (GetFatEntry(cluster) == 0)
            count++;
    }

    return count;
}

u32 FatVolume::CountChain(u32 cluster) const
{
    u32 count = 0;

    while (IsDataCluster(cluster) && (count < m_clusters))
    {
        count++;
        cluster = GetFatEntry(cluster);
    }

    return count;
}

void FatVolume::FreeChain(u32 cluster)
{
    for (u32 count = 0; IsDataCluster(cluster) && (count < m_clusters); count++)
    {
        u32 next = GetFatEntry(cluster);
        SetFatEntry(cluster, 0);
        cluster = next;
    }
}

u32 FatVolume::Allocate(u32 count)
{
    u32 first = 0;
    u32 previous = 0;

    for (u32 i = 0; i < count; i++)
    {
        u32 cluster = 0;

        for (u32 j = 0; (j < m_clusters) && (cluster == 0); j++)
        {
            u32 candidate = 2 + ((m_next - 2 + j) % m_clusters);

            if (GetFatEntry(candidate) == 0)
                cluster = candidate;
        }

        if (cluster == 0)
            return 0;

        SetFatEntry(cluster, k_fat_volume_end);

        if (previous != 0)
            SetFatEntry(previous, cluster);
        else
            first = cluster;

        previous = cluster;
        m_next = cluster + 1;
    }

    return first;
}

void FatVolume::WriteChain(u32 cluster, const u8* data, u32 size)
{
    u32 offset = 0;

    for (u32 count = 0; IsDataCluster(cluster) && (count < m_clusters); count++)
    {
        u8* target = GetCluster(cluster);
        u32 chunk = offset < size ? MIN(size - offset, m_cluster_size) : 0;

        if (chunk > 0)
            memcpy(target, data + offset, chunk);

        memset(target + chunk, 0, m_cluster_size - chunk);
        offset += chunk;
        cluster = GetFatEntry(cluster);
    }
}
