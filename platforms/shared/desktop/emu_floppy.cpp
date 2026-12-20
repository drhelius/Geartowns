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

#define EMU_FLOPPY_IMPORT
#include "emu_floppy.h"

#include <fstream>
#include <string>
#include <vector>
#include <SDL3/SDL.h>
#include "emu.h"
#include "config.h"
#include "rewind.h"
#include "utils.h"
#include "drive/floppy_disk.h"
#include "drive/floppy_image.h"
#include "drive/floppy_set.h"
#include "media/crc.h"
#include "media/media_file.h"
#include "common/idle_flush.h"

struct Floppy_Entry
{
    std::string path;
    int image;
    int disk;
    u32 crc;
    std::string name;
};

// What the host knows about each drive: the file behind the disk, where its changes go and the other disks
// of the same image or playlist
struct Floppy_Host
{
    std::string source_path;
    std::string working_path;
    u32 base_crc;
    bool state_owned;
    std::vector<Floppy_Entry> entries;
    int entry;
    IdleFlush idle_flush;
};

static Floppy_Host hosts[config_floppy_drives];

static bool valid_drive(int drive);
static void clear_host(int drive);
static int find_disk(int drive, const std::string& path, int image, int disk);
static int find_file(int drive, const std::string& path);
static bool read_playlist(const char* path, std::vector<std::string>& entries);
static bool build_entries(const char* path, std::vector<Floppy_Entry>& entries);
static bool add_file_entries(const char* path, std::vector<Floppy_Entry>& entries);
static int find_boot_entry(const std::vector<Floppy_Entry>& entries);
static bool insert_entries(int drive, const std::vector<Floppy_Entry>& entries, int index, bool discard_changes);
static std::string make_working_path(const char* source_path, u32 base_crc, int member, int disk);
static bool is_raw_name(const char* path);
static bool can_write_image(const char* path, const std::vector<u8>& file);
static bool drive_write_protected(int drive);
static bool write_disk(FloppyDisk* disk, const char* path, bool report_errors = true);
static bool write_working_copy(int drive, bool report_errors = true);
static bool mount(int drive, int index, bool discard_changes);
static bool create_disk(int drive, const char* path, int type, bool formatted, const char* folder, FatVolume_Result* result,
    bool discard_changes);
static bool add_disk_files(FloppyDisk* disk, const char* folder, const std::vector<std::string>* files,
    FatVolume_Result* result, std::vector<u8>* raw);

void emu_floppy_init(void)
{
    for (int i = 0; i < config_floppy_drives; i++)
        clear_host(i);
}

bool emu_floppy_is_image(const char* path)
{
    if (!IsValidPointer(path))
        return false;

    if (ends_with_no_case(path, ".m3u"))
    {
        std::vector<std::string> entries;

        if (!read_playlist(path, entries))
            return true;

        for (size_t i = 0; i < entries.size(); i++)
        {
            const char* entry = entries[i].c_str();
            if (MediaFile::IsDirectory(entry) || (!ends_with_no_case(entry, ".m3u") && !emu_floppy_is_image(entry)))
                return false;
        }

        return true;
    }

    return FloppySet::IsFloppyFile(path);
}

bool emu_floppy_insert(int drive, const char* path, bool discard_changes)
{
    if (!valid_drive(drive) || !IsValidPointer(path))
        return false;

    std::vector<Floppy_Entry> entries;

    if (!build_entries(path, entries))
    {
        Error("Not a floppy disk image: %s", path);
        return false;
    }

    int index = 0;

    while ((index + 1 < (int)entries.size()) &&
        (find_disk(drive, entries[index].path, entries[index].image, entries[index].disk) >= 0))
        index++;

    if (!insert_entries(drive, entries, index, discard_changes))
        return false;

    config_push_recent_floppy(path);
    Log("Floppy %d: %s", drive + 1, path);
    return true;
}

bool emu_floppy_open(const char* path, bool discard_changes, bool* second)
{
    if (IsValidPointer(second))
        *second = false;

    if (!valid_drive(0) || !IsValidPointer(path))
        return false;

    std::vector<Floppy_Entry> entries;

    if (!build_entries(path, entries))
    {
        Error("Not a floppy disk image: %s", path);
        return false;
    }

    GeartownsCore* core = emu_get_core();
    int drives = emu_is_empty() ? core->GetPendingMachineConfig().floppy_drives : core->GetMachineConfig().floppy_drives;

    int boot = ends_with_no_case(path, ".zip") ? find_boot_entry(entries) : 0;
    const Floppy_Entry& entry = entries[boot];

    if ((find_disk(0, entry.path, entry.image, entry.disk) == 1) && !emu_floppy_eject(1, false))
        return false;

    if (!insert_entries(0, entries, boot, discard_changes))
        return false;

    config_push_recent_floppy(path);
    Log("Floppy 1: %s", path);

    if ((drives < 2) || !valid_drive(1))
        return true;

    if (entries.size() < 2)
    {
        if (core->GetFloppy(1)->IsInserted() && !emu_floppy_eject(1, false))
            Error("Unable to save the disk in floppy drive 2");

        return true;
    }

    if (insert_entries(1, entries, (boot + 1) % (int)entries.size(), false))
    {
        Log("Floppy 2: %s", path);

        if (IsValidPointer(second))
            *second = true;
    }

    return true;
}

bool emu_floppy_select_disk(int drive, int index, bool discard_changes)
{
    if (!valid_drive(drive) || index < 0 || index >= (int)hosts[drive].entries.size())
        return false;

    return index == hosts[drive].entry || mount(drive, index, discard_changes);
}

bool emu_floppy_create_blank(int drive, const char* path, int type, bool formatted, bool discard_changes)
{
    return create_disk(drive, path, type, formatted, NULL, NULL, discard_changes);
}

bool emu_floppy_create_from_folder(int drive, const char* path, int type, const char* folder, FatVolume_Result* result,
    bool discard_changes)
{
    return IsValidPointer(folder) && create_disk(drive, path, type, true, folder, result, discard_changes);
}

bool emu_floppy_add_files(int drive, const std::vector<std::string>& files, FatVolume_Result* result)
{
    if (!valid_drive(drive))
        return false;

    FloppyDisk* disk = emu_get_core()->GetFloppy(drive);
    std::vector<u8> raw;

    if (!disk->IsInserted() || disk->IsWriteProtected() || !add_disk_files(disk, NULL, &files, result, &raw) ||
        !emu_get_core()->ImportFloppyRaw(drive, raw.data(), (u32)raw.size()))
        return false;

    rewind_reset();
    return true;
}

bool emu_floppy_eject(int drive, bool discard_changes)
{
    if (!valid_drive(drive))
        return false;

    FloppyDisk* disk = emu_get_core()->GetFloppy(drive);

    if (disk->IsDirty() && !discard_changes && !write_working_copy(drive))
        return false;

    emu_get_core()->EjectFloppy(drive);
    clear_host(drive);
    rewind_reset();
    return true;
}

bool emu_floppy_save(int drive)
{
    if (!valid_drive(drive) || !write_working_copy(drive))
        return false;

    rewind_reset();
    return true;
}

// The new file becomes the source and the place where later changes go
bool emu_floppy_save_as(int drive, const char* path)
{
    if (!valid_drive(drive) || !IsValidPointer(path))
        return false;

    int other = find_file(drive, path);

    if (other >= 0)
    {
        Error("Floppy drive %d is using %s", other + 1, path);
        return false;
    }

    FloppyDisk* disk = emu_get_core()->GetFloppy(drive);

    if (!disk->IsInserted() || !write_disk(disk, path))
        return false;

    Floppy_Host& host = hosts[drive];
    Floppy_Entry entry;
    entry.path = path;
    entry.image = 0;
    entry.disk = 0;
    entry.crc = disk->GetBaseCRC();
    entry.name = get_filename(path);
    host.entries.clear();
    host.entries.push_back(entry);
    host.entry = 0;
    host.source_path = path;
    host.working_path = path;
    host.state_owned = false;
    disk->ClearDirty();
    config_push_recent_floppy(path);
    rewind_reset();
    return true;
}

// Discarding reloads the disk as it was last saved
bool emu_floppy_discard(int drive)
{
    if (!valid_drive(drive) || hosts[drive].state_owned || hosts[drive].entries.empty())
        return false;

    return mount(drive, hosts[drive].entry, true);
}

bool emu_floppy_set_write_protected(int drive, bool write_protected)
{
    if (!valid_drive(drive))
        return false;

    FloppyDisk* disk = emu_get_core()->GetFloppy(drive);

    if (!disk->IsInserted() || (!write_protected && !hosts[drive].state_owned && hosts[drive].working_path.empty()))
        return false;

    disk->SetWriteProtected(write_protected);
    config_emulator.floppy_write_protected[drive] = write_protected;
    rewind_reset();
    return true;
}

// Working copies are named after the disk, not the drive, so they follow their disks
bool emu_floppy_swap(void)
{
    emu_get_core()->SwapFloppies();
    Floppy_Host host = hosts[0];
    hosts[0] = hosts[1];
    hosts[1] = host;
    bool write_protected = config_emulator.floppy_write_protected[0];
    config_emulator.floppy_write_protected[0] = config_emulator.floppy_write_protected[1];
    config_emulator.floppy_write_protected[1] = write_protected;
    rewind_reset();
    return true;
}

bool emu_floppy_flush(void)
{
    bool flushed = true;

    for (int i = 0; i < config_floppy_drives; i++)
    {
        FloppyDisk* disk = emu_get_core()->GetFloppy(i);

        if (disk->IsInserted() && disk->IsDirty() && !write_working_copy(i))
            flushed = false;
    }

    return flushed;
}

void emu_floppy_update(void)
{
    for (int i = 0; i < config_floppy_drives; i++)
    {
        FloppyDisk* disk = emu_get_core()->GetFloppy(i);
        Floppy_Host& host = hosts[i];

        if (!disk->IsInserted() || host.working_path.empty() ||
            !host.idle_flush.Tick(disk->GetWriteCount(), disk->IsDirty(), k_idle_flush_floppy_frames))
            continue;

        bool saved = write_working_copy(i, !host.idle_flush.HasFailed());

        if (host.idle_flush.Done(saved))
            Error("Unable to save the floppy %d changes to %s", i + 1, host.working_path.c_str());
    }
}

bool emu_floppy_get_info(int drive, Emu_FloppyInfo* info)
{
    if (!IsValidPointer(info))
        return false;

    memset(info, 0, sizeof(*info));

    if (!valid_drive(drive))
        return false;

    FloppyDisk* disk = emu_get_core()->GetFloppy(drive);
    const Floppy_Host& host = hosts[drive];

    if (!disk->IsInserted())
        return true;

    info->inserted = true;
    info->write_protected = disk->IsWriteProtected();
    info->dirty = disk->IsDirty();
    info->state_owned = host.state_owned;
    info->disk_count = (int)host.entries.size();
    info->disk_index = host.entry;

    for (int i = 0; i < host.entry; i++)
        info->file_index += host.entries[i].path == host.source_path ? 1 : 0;

    strncpy_fit(info->path, host.source_path.c_str(), sizeof(info->path));
    strncpy_fit(info->working_path, host.working_path.c_str(), sizeof(info->working_path));
    return true;
}

const char* emu_floppy_get_disk_name(int drive, int index)
{
    if (!valid_drive(drive) || index < 0 || index >= (int)hosts[drive].entries.size())
        return "";

    return hosts[drive].entries[index].name.c_str();
}

int emu_floppy_get_disk_drive(int drive, int index)
{
    if (!valid_drive(drive) || index < 0 || index >= (int)hosts[drive].entries.size())
        return -1;

    const Floppy_Entry& entry = hosts[drive].entries[index];
    return find_disk(drive, entry.path, entry.image, entry.disk);
}

// Names save states when no CD-ROM is in the drive
const char* emu_floppy_get_content_path(void)
{
    for (int i = 0; i < config_floppy_drives; i++)
    {
        if (!hosts[i].source_path.empty())
            return hosts[i].source_path.c_str();
    }

    return "";
}

// A state brings back its own disks, a disk the host does not know becomes a saved-state image
// It is protected as a disk inserted now would be, and its changes stay unsaved until Save As
void emu_floppy_reconcile(void)
{
    for (int i = 0; i < config_floppy_drives; i++)
    {
        FloppyDisk* disk = emu_get_core()->GetFloppy(i);

        if (!disk->IsInserted())
        {
            clear_host(i);
            continue;
        }

        if (!hosts[i].source_path.empty() && hosts[i].base_crc == disk->GetBaseCRC())
        {
            if (hosts[i].working_path.empty())
            {
                disk->SetWriteProtected(true);
                disk->ClearDirty();
            }
            continue;
        }

        const u8* image = disk->GetImage();
        bool tab = IsValidPointer(image) && ((image[0x1A] & 0x10) != 0);

        clear_host(i);
        hosts[i].state_owned = true;
        hosts[i].base_crc = disk->GetBaseCRC();
        disk->SetWriteProtected(tab || drive_write_protected(i));
        disk->ClearDirty();
    }
}

// A machine with fewer drives than before ejects the disks it no longer reaches
void emu_floppy_check_drives(void)
{
    int drives = emu_get_core()->GetMachineConfig().floppy_drives;

    for (int i = drives; i < config_floppy_drives; i++)
    {
        if (emu_get_core()->GetFloppy(i)->IsInserted() && !emu_floppy_eject(i, false))
            Error("Unable to save the disk in floppy drive %d", i + 1);
    }
}

static bool valid_drive(int drive)
{
    return drive >= 0 && drive < config_floppy_drives && IsValidPointer(emu_get_core());
}

static void clear_host(int drive)
{
    Floppy_Host& host = hosts[drive];
    host.source_path.clear();
    host.working_path.clear();
    host.base_crc = 0;
    host.state_owned = false;
    host.entries.clear();
    host.entry = 0;
    host.idle_flush.Reset();
}

static int find_disk(int drive, const std::string& path, int image, int disk)
{
    for (int i = 0; i < config_floppy_drives; i++)
    {
        const Floppy_Host& host = hosts[i];

        if ((i != drive) && (host.entry < (int)host.entries.size()) && (host.source_path == path) &&
            (host.entries[host.entry].image == image) && (host.entries[host.entry].disk == disk))
            return i;
    }

    return -1;
}

static int find_file(int drive, const std::string& path)
{
    for (int i = 0; i < config_floppy_drives; i++)
    {
        if ((i != drive) && !path.empty() && ((hosts[i].source_path == path) || (hosts[i].working_path == path)))
            return i;
    }

    return -1;
}

static bool read_playlist(const char* path, std::vector<std::string>& entries)
{
    std::vector<u8> data;
    std::vector<Media::PlaylistEntry> playlist;

    if (!MediaFile::ReadFile(path, k_floppy_max_file_size, &data) ||
        !Media::ParsePlaylist(path, reinterpret_cast<const char*>(data.data()), data.size(), playlist))
        return false;

    for (size_t i = 0; i < playlist.size(); i++)
    {
        if (!playlist[i].save_disk)
            entries.push_back(playlist[i].path);
    }

    return true;
}

// Every disk of a multi-disk image gets an entry, a playlist adds the disks of each listed file
static bool build_entries(const char* path, std::vector<Floppy_Entry>& entries)
{
    entries.clear();

    if (!ends_with_no_case(path, ".m3u"))
        return add_file_entries(path, entries);

    std::vector<std::string> paths;

    if (!read_playlist(path, paths))
        return false;

    for (size_t i = 0; i < paths.size(); i++)
    {
        const char* entry = paths[i].c_str();

        if (MediaFile::IsDirectory(entry) || (!ends_with_no_case(entry, ".m3u") && !emu_floppy_is_image(entry)))
            continue;

        if (ends_with_no_case(entry, ".m3u") || !add_file_entries(entry, entries))
        {
            Error("Playlist entry is missing or not a floppy image: %s", entry);
            return false;
        }
    }

    return !entries.empty();
}

static bool add_file_entries(const char* path, std::vector<Floppy_Entry>& entries)
{
    std::vector<FloppySet_Disk> disks;

    if (!FloppySet::ListDisks(path, disks))
        return false;

    for (size_t i = 0; i < disks.size(); i++)
    {
        const FloppySet_Disk& disk = disks[i];
        Floppy_Entry entry;
        entry.path = path;
        entry.image = disk.image;
        entry.disk = disk.disk;
        entry.crc = disk.crc;
        entry.name = get_filename(disk.images > 1 ? disk.member.c_str() : path) + FloppySet::GetDiskLabel(disk);
        entries.push_back(entry);
    }

    return true;
}

static int find_boot_entry(const std::vector<Floppy_Entry>& entries)
{
    for (size_t i = 0; i < entries.size(); i++)
    {
        if (FloppySet::IsBootDisk(entries[i].path.c_str(), entries[i].image, entries[i].disk))
            return (int)i;
    }

    return 0;
}

static bool insert_entries(int drive, const std::vector<Floppy_Entry>& entries, int index, bool discard_changes)
{
    std::vector<Floppy_Entry> previous_entries = hosts[drive].entries;
    int previous_entry = hosts[drive].entry;
    hosts[drive].entries = entries;

    if (!mount(drive, index, discard_changes))
    {
        hosts[drive].entries = previous_entries;
        hosts[drive].entry = previous_entry;
        return false;
    }

    return true;
}

static std::string make_working_path(const char* source_path, u32 base_crc, int member, int disk)
{
    char directory[GT_MAX_PATH];

    switch ((Directory_Location)config_emulator.savefiles_dir_option)
    {
        case Directory_Location_ROM:
            get_directory(source_path, directory, sizeof(directory));
            break;
        case Directory_Location_Custom:
            strncpy_fit(directory, config_emulator.savefiles_path.c_str(), sizeof(directory));
            break;
        default:
            strncpy_fit(directory, config_root_path, sizeof(directory));
            break;
    }

    char name[GT_MAX_PATH];
    char file_name[GT_MAX_PATH];
    char path[GT_MAX_PATH];
    get_filename_without_extension(source_path, name, sizeof(name));

    if (member > 0)
        snprintf(file_name, sizeof(file_name), "%s.%08X.%d.%d.geartowns.d77", name, base_crc, member, disk);
    else if (disk > 0)
        snprintf(file_name, sizeof(file_name), "%s.%08X.%d.geartowns.d77", name, base_crc, disk);
    else
        snprintf(file_name, sizeof(file_name), "%s.%08X.geartowns.d77", name, base_crc);

    join_path(directory, file_name, path, sizeof(path));
    return path;
}

static bool is_raw_name(const char* path)
{
    return ends_with_no_case(path, ".hdm") || ends_with_no_case(path, ".xdf") || ends_with_no_case(path, ".img") ||
        ends_with_no_case(path, ".bin");
}

static bool can_write_image(const char* path, const std::vector<u8>& file)
{
    const u8* data = file.data();
    u32 size = (u32)file.size();
    bool d77 = FloppyImage::IsD77(data, size);
    bool raw = is_raw_name(path) && !d77 && FloppyImage::IsRaw(data, size);
    bool single = (ends_with_no_case(path, ".d77") || ends_with_no_case(path, ".d88")) && d77 &&
        (FloppyImage::GetDiskCount(data, size) == 1);

    if (!raw && !single)
        return false;

    MediaFile* probe = MediaFile::OpenFile(path, true);
    bool writable = IsValidPointer(probe);
    SafeDelete(probe);
    return writable;
}

static bool drive_write_protected(int drive)
{
    return (config_emulator.floppy_changes == config_FloppyChanges_Off) || config_emulator.floppy_write_protected[drive];
}

// Raw names get a raw image when every track has the standard layout, anything else is written as D77
// The file is replaced only once it is fully written
static bool write_disk(FloppyDisk* disk, const char* path, bool report_errors)
{
    const u8* data = disk->GetImage();
    u32 size = disk->GetImageSize();
    std::vector<u8> raw;

    if (is_raw_name(path))
    {
        u32 raw_size = FloppyImage::GetRawSize(data, size);

        if (raw_size == 0)
        {
            if (report_errors)
                Error("This disk does not have a standard layout, save it as D77: %s", path);

            return false;
        }

        raw.resize(raw_size);
        FloppyImage::ExportRaw(data, size, raw.data(), raw_size);
        data = raw.data();
        size = raw_size;
    }

    if (!MediaFile::WriteFileAtomic(path, data, size))
    {
        if (report_errors)
            Error("Unable to write floppy image: %s", path);

        return false;
    }

    return true;
}

static bool write_working_copy(int drive, bool report_errors)
{
    FloppyDisk* disk = emu_get_core()->GetFloppy(drive);

    if (!disk->IsInserted() || !disk->IsDirty())
        return true;

    if (hosts[drive].working_path.empty() || !write_disk(disk, hosts[drive].working_path.c_str(), report_errors))
        return false;

    disk->ClearDirty();
    Log("Floppy %d changes saved to %s", drive + 1, hosts[drive].working_path.c_str());
    return true;
}

// Changes go into the image itself or into its working copy, which loads in place of the original
// Without remembered changes the disk is write protected, so nothing can be lost
static bool mount(int drive, int index, bool discard_changes)
{
    Floppy_Host& host = hosts[drive];
    FloppyDisk* current = emu_get_core()->GetFloppy(drive);
    const Floppy_Entry& entry = host.entries[index];
    int other = find_disk(drive, entry.path, entry.image, entry.disk);

    if (other >= 0)
    {
        Error("This disk is already in floppy drive %d: %s", other + 1, entry.path.c_str());
        return false;
    }

    if (current->IsDirty() && !discard_changes && !write_working_copy(drive))
        return false;

    std::vector<u8> file;
    u32 offset = 0;
    u32 size = 0;

    if (!FloppySet::ReadDisk(entry.path.c_str(), entry.image, entry.disk, file, &offset, &size))
    {
        Error("Not a floppy disk image: %s", entry.path.c_str());
        return false;
    }

    u32 base_crc = CalculateCRC32(0, file.data() + offset, size);
    int changes = config_emulator.floppy_changes;
    bool in_place = (changes == config_FloppyChanges_Image) && can_write_image(entry.path.c_str(), file);
    bool use_copy = (changes != config_FloppyChanges_Off) && !in_place;

    std::string working = in_place ? entry.path : std::string();

    if (use_copy)
    {
        int member = 0;

        for (int i = 0; (entry.image > 0) && (i < index); i++)
        {
            const Floppy_Entry& earlier = host.entries[i];

            if ((earlier.image < entry.image) && (earlier.crc == base_crc) && (earlier.path == entry.path))
            {
                member = entry.image + 1;
                break;
            }
        }

        bool repeated = (member > 0) || FloppyImage::HasEarlierCopy(file.data(), (u32)file.size(), entry.disk);
        working = make_working_path(entry.path.c_str(), base_crc, member, repeated ? entry.disk + 1 : 0);
    }

    other = find_file(drive, working);

    if (other >= 0)
    {
        Error("Floppy drive %d is using %s", other + 1, working.c_str());
        return false;
    }

    std::vector<u8> copy;
    const u8* data = file.data() + offset;
    const u8* source = data;
    u32 source_size = size;
    u32 data_crc = 0;

    if (use_copy && FloppySet::ReadWorkingCopy(working.c_str(), copy))
    {
        Log("Loading floppy working copy: %s", working.c_str());
        data_crc = FloppyImage::CalculateDataCRC(data, size);
        data = copy.data();
        size = (u32)copy.size();
    }

    if (!emu_get_core()->InsertFloppy(drive, data, size, drive_write_protected(drive), base_crc, data_crc, source,
        source_size))
    {
        Error("Unable to insert floppy image: %s", entry.path.c_str());
        return false;
    }

    host.source_path = entry.path;
    host.working_path = working;
    host.base_crc = base_crc;
    host.state_owned = false;
    host.entry = index;
    host.idle_flush.Reset();
    rewind_reset();
    return true;
}

// A stale working copy of an earlier blank with the same name would come back, so it goes first
static bool create_disk(int drive, const char* path, int type, bool formatted, const char* folder, FatVolume_Result* result,
    bool discard_changes)
{
    if (!valid_drive(drive) || !IsValidPointer(path))
        return false;

    int other = find_file(drive, path);

    if (other >= 0)
    {
        Error("Floppy drive %d is using %s", other + 1, path);
        return false;
    }

    if (!discard_changes && !write_working_copy(drive))
        return false;

    u32 size = 0;
    u8* image = FloppyImage::CreateBlank((FloppyImage_Blank)type, formatted, &size);

    if (!IsValidPointer(image))
        return false;

    FloppyDisk disk;
    bool created = disk.Insert(image, size, false, 0);
    u32 base_crc = 0;

    if (created && IsValidPointer(folder))
    {
        std::vector<u8> raw;
        created = add_disk_files(&disk, folder, NULL, result, &raw) && disk.ImportRaw(raw.data(), (u32)raw.size());
    }

    if (created && is_raw_name(path) && FloppyImage::GetRawSize(image, size) == 0)
    {
        Error("An unformatted disk can only be saved as D77: %s", path);
        created = false;
    }

    if (created)
        created = write_disk(&disk, path);

    if (created)
    {
        std::vector<u8> written;
        MediaFile::ReadFile(path, k_floppy_max_file_size, &written);
        base_crc = CalculateCRC32(0, written.data(), written.size());
    }

    SafeDeleteArray(image);

    if (!created)
        return false;

    std::string working = make_working_path(path, base_crc, 0, 0);

    if (find_file(drive, working) < 0)
        SDL_RemovePath(working.c_str());

    return emu_floppy_insert(drive, path, discard_changes);
}

static bool add_disk_files(FloppyDisk* disk, const char* folder, const std::vector<std::string>* files,
    FatVolume_Result* result, std::vector<u8>* raw)
{
    FatVolume volume;
    std::vector<u32> sectors;
    u32 sector_size = 0;
    bool exported = FloppyImage::GetRawSectors(disk->GetImage(), disk->GetImageSize(), &sectors, &sector_size);
    raw->assign(sectors.size() * sector_size, 0);
    exported = exported && FloppyImage::ExportRaw(disk->GetImage(), disk->GetImageSize(), raw->data(), (u32)raw->size());
    bool ok = volume.Open(exported ? raw->data() : NULL, (u32)raw->size(), sector_size) &&
        (IsValidPointer(folder) ? volume.AddFolder(folder) : volume.AddFiles(*files));

    if (IsValidPointer(result))
        *result = volume.GetResult();

    return ok;
}
