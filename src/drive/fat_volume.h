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

#ifndef FAT_VOLUME_H
#define FAT_VOLUME_H

#include <string>
#include <vector>
#include "../common/common.h"

enum FatVolume_Error
{
    FAT_VOLUME_OK = 0,
    FAT_VOLUME_NOT_FAT,
    FAT_VOLUME_FULL,
    FAT_VOLUME_ROOT_FULL,
    FAT_VOLUME_UNREADABLE
};

struct FatVolume_Result
{
    FatVolume_Error error;
    u32 files;
    u32 folders;
    u32 renamed;
    u32 replaced;
    u32 left_out;
    u32 free_entries;
    u64 needed;
    u64 free;
    std::string path;
};

struct FatVolume_Item
{
    std::string name;
    std::string path;
    bool directory;
    u64 size;
    s64 modified;
    u8 short_name[11];
    u32 replaces;
    std::vector<u32> children;
};

class FatVolume
{
public:
    FatVolume();
    bool Open(u8* raw, u32 size, u32 sector_size);
    bool AddFolder(const char* path);
    bool AddFiles(const std::vector<std::string>& paths);
    const FatVolume_Result& GetResult() const;
    static void WriteEntry(u8* entry, const u8* short_name, u8 attributes, s64 modified, u32 cluster, u32 size);

private:
    void Clear();
    bool Fail(FatVolume_Error error, const std::string& path = "");
    bool Walk(const std::string& path, u32 directory);
    u32 AddItem(u32 directory, const std::string& path, const std::string& name, bool is_directory);
    bool Write();
    void MatchReplacements();
    void AssignNames(u32 directory, u32 path_length);
    void CountNeeded(u32 directory, u64* clusters, u32* entries, u32* freed) const;
    u32 CountItems(u32 directory) const;
    bool WriteDirectory(u32 directory, u32 cluster);
    void ListRootNames(std::vector<std::string>* names, std::vector<bool>* folders) const;
    void ClearRootTail();
    u8* GetRootEntry(u32 index) const;
    u8* FindRootFile(const u8* short_name) const;
    u8* FindFreeRootEntry() const;
    u32 CountFreeRootEntries() const;
    u8* GetDirectoryEntry(u32 cluster, u32 index) const;
    u8* GetCluster(u32 cluster) const;
    u32 GetClusters(u64 size) const;
    u32 GetFatEntry(u32 cluster) const;
    void SetFatEntry(u32 cluster, u32 value);
    bool IsDataCluster(u32 cluster) const;
    u32 CountFreeClusters() const;
    u32 CountChain(u32 cluster) const;
    void FreeChain(u32 cluster);
    u32 Allocate(u32 count);
    void WriteChain(u32 cluster, const u8* data, u32 size);

private:
    u8* m_raw;
    u32 m_cluster_size;
    u32 m_fat;
    u32 m_fat_size;
    u32 m_fats;
    u32 m_root;
    u32 m_root_entries;
    u32 m_data;
    u32 m_clusters;
    u32 m_next;
    bool m_overflow;
    std::vector<FatVolume_Item> m_items;
    FatVolume_Result m_result;
};

static const u32 k_fat_volume_entry_size = 32;
static const u32 k_fat_volume_max_clusters = 4084;
static const u32 k_fat_volume_end = 0xFFF;
static const u32 k_fat_volume_max_path = 63;
static const size_t k_fat_volume_max_items = 65536;
static const u8 k_fat_volume_volume_label = 0x08;
static const u8 k_fat_volume_directory = 0x10;
static const u8 k_fat_volume_archive = 0x20;
static const u8 k_fat_volume_long_name = 0x0F;
static const u8 k_fat_volume_deleted = 0xE5;

#endif /* FAT_VOLUME_H */
