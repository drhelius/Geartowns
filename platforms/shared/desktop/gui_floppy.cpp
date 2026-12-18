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

#define GUI_FLOPPY_IMPORT
#include "gui_floppy.h"

#include <string>
#include "imgui.h"
#include "gui.h"
#include "gui_colors.h"
#include "gui_filedialogs.h"
#include "gui_game.h"
#include "gui_notifications.h"
#include "application.h"
#include "config.h"
#include "emu.h"
#include "emu_floppy.h"
#include "emu_game.h"
#include "emu_memory_card.h"
#include "utils.h"
#include "debug/gui_debug.h"

enum Floppy_Action
{
    Floppy_Action_None = 0,
    Floppy_Action_Insert,
    Floppy_Action_Select,
    Floppy_Action_Blank,
    Floppy_Action_Eject
};

static const char* blank_types = "2HD 1.23 MB (FM Towns)\0" "2DD 640 KB\0" "2DD 720 KB\0" "2HD 1.44 MB\0\0";

static Floppy_Action pending_action = Floppy_Action_None;
static int pending_drive = -1;
static int pending_index = 0;
static std::string pending_path;
static bool pending_open = false;
static bool pending_symbols = false;
static std::string pending_symbol_path;
static int dialog_drive = 0;
static int blank_type = 0;
static bool blank_formatted = true;
static std::string blank_folder;
static bool open_dirty = false;
static bool open_discard = false;
static bool open_blank = false;
static bool open_quit = false;
static bool open_second = false;
static std::string second_path;
static std::string second_name;
static int second_count = 0;

static bool request(int drive, Floppy_Action action, const char* path, int index);
static bool perform(bool discard_changes);
static void clear_pending(void);
static void draw_dirty_popup(void);
static void draw_discard_popup(void);
static void draw_blank_popup(void);
static void draw_quit_popup(void);
static bool flush_floppies(void);
static void draw_second_popup(void);
static int machine_drives(void);
static void drive_menu(int drive);
static void changes_menu(void);
static std::string get_files_error(const FatVolume_Result& result);
static void notify_files(const FatVolume_Result& result);

void gui_floppy_menu(int drives)
{
    if (!ImGui::BeginMenu("Floppies"))
        return;

    for (int i = 0; i < drives; i++)
        drive_menu(i);

    ImGui::Separator();
    changes_menu();

    if (drives > 1)
    {
        Emu_FloppyInfo first;
        Emu_FloppyInfo second;
        emu_floppy_get_info(0, &first);
        emu_floppy_get_info(1, &second);

        if ((first.inserted || second.inserted) && ImGui::MenuItem("Swap Floppy 1 and 2"))
            emu_floppy_swap();
    }

    ImGui::EndMenu();
}

static void drive_menu(int drive)
{
    char label[24];
    snprintf(label, sizeof(label), "Drive %d", drive + 1);

    if (!ImGui::BeginMenu(label))
        return;

    Emu_FloppyInfo info;
    emu_floppy_get_info(drive, &info);
    bool loading = gui_is_rom_loading() || emu_is_media_loading();

    if (ImGui::MenuItem("Insert...", NULL, false, !loading))
        gui_file_dialog_open_floppy(drive);

    if (ImGui::MenuItem("New Blank Disk...", NULL, false, !loading))
    {
        dialog_drive = drive;
        blank_folder.clear();
        open_blank = true;
    }

    if (ImGui::MenuItem("New Disk From Folder...", NULL, false, !loading))
        gui_file_dialog_new_floppy_folder(drive);

    if (ImGui::MenuItem("Eject", NULL, false, info.inserted))
        request(drive, Floppy_Action_Eject, NULL, 0);

    ImGui::Separator();

    if (!info.inserted)
        ImGui::TextDisabled("Empty");
    else
    {
        const char* name = info.state_owned ? "Saved-state image" :
            emu_floppy_get_disk_name(drive, info.disk_index);
        ImGui::Text("%.40s%s", name, strlen(name) > 40 ? "..." : "");

        if (ImGui::IsItemHovered() && info.path[0])
            ImGui::SetTooltip("%s", info.path);

        if (info.dirty)
            ImGui::TextColored(orange, "Unsaved changes");
    }

    ImGui::Separator();

    if (ImGui::MenuItem("Add Files to Disk...", NULL, false, info.inserted && !info.write_protected && !loading))
        gui_file_dialog_add_floppy_files(drive);

    if (info.inserted && info.write_protected && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("The disk is write protected.");

    if ((info.disk_count > 1) && ImGui::BeginMenu("Disk in Image"))
    {
        for (int i = 0; i < info.disk_count; i++)
        {
            ImGui::PushID(i);
            int other = emu_floppy_get_disk_drive(drive, i);

            if (ImGui::MenuItem(emu_floppy_get_disk_name(drive, i), NULL, i == info.disk_index, other < 0) &&
                i != info.disk_index)
                request(drive, Floppy_Action_Select, NULL, i);

            if ((other >= 0) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("In floppy drive %d", other + 1);

            ImGui::PopID();
        }

        ImGui::EndMenu();
    }

    bool write_protected = info.inserted ? info.write_protected : config_emulator.floppy_write_protected[drive];
    bool can_change = !info.inserted || info.state_owned || info.working_path[0];

    if (ImGui::MenuItem("Write Protected", NULL, &write_protected, can_change))
    {
        if (!info.inserted)
            config_emulator.floppy_write_protected[drive] = write_protected;
        else if (!emu_floppy_set_write_protected(drive, write_protected))
            gui_notify(gui_NotificationError, NULL, "Unable to change the write protection of this disk");
    }

    if (!can_change && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("This disk has no save destination.\nUse Save As before turning off write protection.");

    gui_game_keep_disk_item(Emu_Game_Disk_Floppy + drive);

    if (ImGui::MenuItem("Save Changes", NULL, false, info.dirty && info.working_path[0]))
    {
        if (emu_floppy_save(drive))
            gui_notify(gui_NotificationSuccess, ICON_MD_SAVE, "Disk saved", info.working_path);
        else
            gui_set_error_message("Unable to save the disk changes.\nUse Save As to write them somewhere else.");
    }

    if (ImGui::IsItemHovered() && info.working_path[0])
        ImGui::SetTooltip("%s", info.working_path);

    if (ImGui::MenuItem("Save As...", NULL, false, info.inserted))
        gui_file_dialog_save_floppy(drive);

    if (ImGui::MenuItem("Discard Changes...", NULL, false, info.dirty && !info.state_owned))
    {
        dialog_drive = drive;
        open_discard = true;
    }

    ImGui::Separator();

    if (ImGui::BeginMenu("Recent", !loading))
    {
        for (int i = 0; i < config_max_recent_floppies; i++)
        {
            const std::string& recent = config_emulator.recent_floppies[i];

            if (recent.empty())
                continue;

            ImGui::PushID(i);

            if (ImGui::MenuItem(get_filename(recent.c_str())))
                request(drive, Floppy_Action_Insert, recent.c_str(), 0);

            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", recent.c_str());

            ImGui::PopID();
        }

        ImGui::EndMenu();
    }

    ImGui::EndMenu();
}

static void changes_menu(void)
{
    if (ImGui::BeginMenu("Remember Changes"))
    {
        static const char* const k_changes[config_FloppyChanges_Count] = { "Off", "Original Image", "Working Copy" };
        static const char* const k_image_tooltip = "Writes go straight into the image file.\n"
            "ZIP, MFM, multi-disk and read-only images\nuse a working copy instead.";
        static const char* const k_tooltips[config_FloppyChanges_Count] =
        {
            "Disks are inserted write protected.",
            k_image_tooltip,
            "The image file is never written.\nWrites go to a copy in the save files folder."
        };
        int selected = config_emulator.floppy_changes;
        float text_width = 0.0f;

        for (int i = 0; i < config_FloppyChanges_Count; i++)
            text_width = MAX(text_width, ImGui::CalcTextSize(k_changes[i]).x);

        ImGui::PushItemWidth(gui_get_combo_width(text_width));

        if (ImGui::BeginCombo("##floppy_changes", k_changes[selected]))
        {
            for (int i = 0; i < config_FloppyChanges_Count; i++)
            {
                if (ImGui::Selectable(k_changes[i], selected == i))
                    config_emulator.floppy_changes = i;

                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", k_tooltips[i]);
            }

            ImGui::EndCombo();
        }
        else if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", k_tooltips[selected]);

        ImGui::PopItemWidth();
        ImGui::EndMenu();
    }

    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Where floppy writes go.\nApplies from the next disk inserted.");
}

void gui_floppy_popups(void)
{
    if (open_dirty)
    {
        open_dirty = false;
        gui_dialog_in_use = true;
        ImGui::OpenPopup("Unsaved Floppy Changes");
    }

    if (open_discard)
    {
        open_discard = false;
        gui_dialog_in_use = true;
        ImGui::OpenPopup("Discard Floppy Changes");
    }

    if (open_blank)
    {
        open_blank = false;
        gui_dialog_in_use = true;
        ImGui::OpenPopup(blank_folder.empty() ? "New Blank Disk" : "New Disk From Folder");
    }

    if (open_quit)
    {
        open_quit = false;
        gui_dialog_in_use = true;
        ImGui::OpenPopup("Unsaved Floppy Changes on Quit");
    }

    if (open_second)
    {
        open_second = false;
        gui_dialog_in_use = true;
        ImGui::OpenPopup("Multi-Disk Image");
    }

    draw_dirty_popup();
    draw_discard_popup();
    draw_blank_popup();
    draw_quit_popup();
    draw_second_popup();
}

void gui_floppy_open_disks(const char* path)
{
    pending_open = true;
    request(0, Floppy_Action_Insert, path, 0);
}

bool gui_floppy_open(const char* path, const char* symbol_path)
{
    pending_open = true;
    pending_symbols = true;
    pending_symbol_path = IsValidPointer(symbol_path) ? symbol_path : "";
    return request(0, Floppy_Action_Insert, path, 0);
}

bool gui_floppy_is_pending(void)
{
    return pending_action != Floppy_Action_None;
}

bool gui_floppy_insert(int drive, const char* path)
{
    return request(drive, Floppy_Action_Insert, path, 0);
}

void gui_floppy_dialog_insert(int drive, const char* path)
{
    request(drive, Floppy_Action_Insert, path, 0);
}

void gui_floppy_dialog_save_as(int drive, const char* path)
{
    if (emu_floppy_save_as(drive, path))
        gui_notify(gui_NotificationSuccess, ICON_MD_SAVE, "Disk saved", path);
    else
        gui_set_error_message("Unable to save the disk.\nRaw images need a standard 1.23 MB, 1.44 MB, 720 KB or "
            "640 KB layout, D77 takes any disk.");
}

void gui_floppy_dialog_new_blank(int drive, const char* path)
{
    request(drive, Floppy_Action_Blank, path, 0);
}

void gui_floppy_dialog_new_folder(int drive, const char* folder)
{
    dialog_drive = drive;
    blank_folder = folder;
    open_blank = true;
}

void gui_floppy_dialog_add_files(int drive, const std::vector<std::string>& files)
{
    FatVolume_Result result = FatVolume_Result();

    if (!emu_floppy_add_files(drive, files, &result))
    {
        std::string message = get_files_error(result);
        gui_set_error_message(message.empty() ? "Unable to add the files to the disk." : message.c_str());
        return;
    }

    char message[64];
    char detail[64];
    snprintf(message, sizeof(message), "%u %s added to floppy drive %d", result.files, result.files == 1 ? "file" : "files",
        drive + 1);
    snprintf(detail, sizeof(detail), "%u replaced %s", result.replaced, result.replaced == 1 ? "a file" : "files");
    gui_notify(gui_NotificationSuccess, ICON_MD_SAVE, message, result.replaced > 0 ? detail : NULL);
    notify_files(result);
}

void gui_floppy_open_quit_confirmation(void)
{
    open_quit = true;
}

static bool request(int drive, Floppy_Action action, const char* path, int index)
{
    pending_action = action;
    pending_drive = drive;
    pending_index = index;
    pending_path = IsValidPointer(path) ? path : "";

    Emu_FloppyInfo info;
    emu_floppy_get_info(drive, &info);

    if (info.dirty)
    {
        open_dirty = true;
        return true;
    }

    return perform(false);
}

static bool perform(bool discard_changes)
{
    bool done = false;
    bool second = false;
    const char* error = "Unable to load the floppy image.";
    FatVolume_Result files = FatVolume_Result();
    bool floppy_session = !emu_get_core()->GetMedia()->IsReady();
    std::string previous_content = emu_floppy_get_content_path();

    if (floppy_session)
        gui_debug_auto_save_settings();

    switch (pending_action)
    {
        case Floppy_Action_Insert:
            done = pending_open ? emu_floppy_open(pending_path.c_str(), discard_changes, &second) :
                emu_floppy_insert(pending_drive, pending_path.c_str(), discard_changes);
            break;
        case Floppy_Action_Select:
            done = emu_floppy_select_disk(pending_drive, pending_index, discard_changes);
            break;
        case Floppy_Action_Blank:
            if (blank_folder.empty())
                done = emu_floppy_create_blank(pending_drive, pending_path.c_str(), blank_type, blank_formatted,
                    discard_changes);
            else
                done = emu_floppy_create_from_folder(pending_drive, pending_path.c_str(), blank_type,
                    blank_folder.c_str(), &files, discard_changes);
            error = blank_folder.empty() ? "Unable to create the blank disk." : "Unable to create the disk.";
            break;
        case Floppy_Action_Eject:
            done = emu_floppy_eject(pending_drive, discard_changes);
            error = "Unable to save the disk changes before ejecting.";
            break;
        default:
            return true;
    }

    if (!done)
    {
        std::string message = get_files_error(files);

        if (message.empty())
        {
            message = error;

            if (!pending_path.empty())
                message += "\n" + pending_path;
        }

        gui_set_error_message(message.c_str());
    }
    else
    {
        if (pending_symbols && floppy_session)
            gui_debug_reset_symbols();

        if (pending_symbols)
            gui_load_media_symbols(pending_path.c_str(), pending_symbol_path.c_str());

        if (floppy_session && (pending_symbols || previous_content != emu_floppy_get_content_path()))
            gui_debug_auto_load_settings();

        if (pending_symbols && floppy_session && (pending_action == Floppy_Action_Insert) && emu_latch_auto_media())
        {
            emu_reset();

            if (emu_get_start_paused() && !config_debug.debug)
                emu_pause();
        }

        Emu_FloppyInfo info;
        emu_floppy_get_info(pending_drive, &info);
        bool eject = pending_action == Floppy_Action_Eject;
        const char* detail = eject ? NULL : info.path;
        char message[64];

        if (pending_action == Floppy_Action_Select)
            detail = emu_floppy_get_disk_name(pending_drive, pending_index);

        if (eject)
            snprintf(message, sizeof(message), "Disk ejected from floppy drive %d", pending_drive + 1);
        else if ((pending_action == Floppy_Action_Blank) && !blank_folder.empty())
            snprintf(message, sizeof(message), "Disk created from folder in floppy drive %d", pending_drive + 1);
        else if (pending_action == Floppy_Action_Blank)
            snprintf(message, sizeof(message), "Blank disk created in floppy drive %d", pending_drive + 1);
        else if (second)
            snprintf(message, sizeof(message), "Disks inserted in floppy drives 1 and 2");
        else
            snprintf(message, sizeof(message), "Disk inserted in floppy drive %d", pending_drive + 1);

        gui_notify(gui_NotificationInfo, eject ? ICON_MD_EJECT : ICON_MD_SAVE, message, detail);
        notify_files(files);

        if ((pending_action == Floppy_Action_Insert) && (config_emulator.floppy_changes == config_FloppyChanges_Image) &&
            info.working_path[0] && (strcmp(info.working_path, info.path) != 0))
            gui_notify(gui_NotificationInfo, ICON_MD_SAVE, "This image can't be written, changes go to a working copy",
                info.working_path, NULL, gui_NotificationDurationLong);

        Emu_FloppyInfo second;

        if ((pending_action == Floppy_Action_Insert) && !pending_open && (pending_drive == 0) &&
            (info.disk_count > 1) && (machine_drives() > 1) && emu_floppy_get_info(1, &second) && !second.inserted)
        {
            const char* name = emu_floppy_get_disk_name(0, info.disk_index == 0 ? 1 : 0);
            second_path = pending_path;
            second_name = IsValidPointer(name) ? name : "";
            second_count = info.disk_count;
            open_second = true;
        }
    }

    clear_pending();
    return done;
}

static void clear_pending(void)
{
    if (pending_action == Floppy_Action_Blank)
        blank_folder.clear();

    pending_action = Floppy_Action_None;
    pending_open = false;
    pending_symbols = false;
}

static void draw_dirty_popup(void)
{
    gui_center_next_window();

    if (!ImGui::BeginPopupModal("Unsaved Floppy Changes", NULL, ImGuiWindowFlags_AlwaysAutoResize))
        return;

    Emu_FloppyInfo info;
    emu_floppy_get_info(pending_drive, &info);

    ImGui::Text("The disk in floppy drive %d has unsaved changes.\n\n", pending_drive + 1);
    ImGui::Separator();

    if (info.state_owned)
    {
        if (ImGui::Button("Save As...", ImVec2(150, 0)))
        {
            gui_close_popup();
            clear_pending();
            gui_file_dialog_save_floppy(pending_drive);
        }
    }
    else if (ImGui::Button("Save and Continue", ImVec2(150, 0)))
    {
        gui_close_popup();
        perform(false);
    }

    ImGui::SameLine();

    if (ImGui::Button("Discard", ImVec2(100, 0)))
    {
        gui_close_popup();
        perform(true);
    }

    ImGui::SameLine();

    if (ImGui::Button("Cancel", ImVec2(100, 0)))
    {
        gui_close_popup();
        clear_pending();
    }

    ImGui::EndPopup();
}

static void draw_discard_popup(void)
{
    gui_center_next_window();

    if (!ImGui::BeginPopupModal("Discard Floppy Changes", NULL, ImGuiWindowFlags_AlwaysAutoResize))
        return;

    ImGui::Text("Discard the unsaved changes in floppy drive %d?\n\n", dialog_drive + 1);
    ImGui::Text("The disk goes back to its last saved contents.\n\n");
    ImGui::Separator();

    if (ImGui::Button("Discard", ImVec2(120, 0)))
    {
        gui_close_popup();

        if (!emu_floppy_discard(dialog_drive))
            gui_notify(gui_NotificationError, NULL, "Unable to reload the floppy image");
    }

    ImGui::SameLine();

    if (ImGui::Button("Cancel", ImVec2(120, 0)))
    {
        gui_close_popup();
    }

    ImGui::SetItemDefaultFocus();
    ImGui::EndPopup();
}

static void draw_blank_popup(void)
{
    bool folder = !blank_folder.empty();
    gui_center_next_window();

    if (!ImGui::BeginPopupModal(folder ? "New Disk From Folder" : "New Blank Disk", NULL,
        ImGuiWindowFlags_AlwaysAutoResize))
        return;

    if (folder)
    {
        const char* name = get_filename(blank_folder.c_str());
        ImGui::Text("Create a disk in floppy drive %d with the files in:", dialog_drive + 1);
        ImGui::Text("%.40s%s\n\n", name, strlen(name) > 40 ? "..." : "");

        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", blank_folder.c_str());
    }
    else
        ImGui::Text("Create a blank disk in floppy drive %d.\n\n", dialog_drive + 1);

    ImGui::Text("Disk type:");
    ImGui::PushItemWidth(248.0f);
    ImGui::Combo("##blank_type", &blank_type, blank_types);
    ImGui::PopItemWidth();

    if (folder)
        ImGui::TextDisabled("Formatted FAT12 data disk");
    else
        ImGui::Checkbox("Formatted", &blank_formatted);

    if (!folder && ImGui::IsItemHovered())
    {
        ImGui::BeginTooltip();
        ImGui::Text("Formatted disks are empty FAT12 data disks, ready to use.");
        ImGui::Text("Unformatted disks need formatting by Towns OS or the game before use.");
        ImGui::EndTooltip();
    }

    ImGui::NewLine();
    ImGui::Separator();

    if (ImGui::Button("Create...", ImVec2(120, 0)))
    {
        gui_close_popup();
        gui_file_dialog_new_floppy(dialog_drive);
    }

    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();

    if (ImGui::Button("Cancel", ImVec2(120, 0)))
    {
        gui_close_popup();
    }

    ImGui::EndPopup();
}

static void draw_second_popup(void)
{
    gui_center_next_window();

    if (!ImGui::BeginPopupModal("Multi-Disk Image", NULL, ImGuiWindowFlags_AlwaysAutoResize))
        return;

    ImGui::Text("This image has %d disks.\n\n", second_count);
    ImGui::Text("Insert %s in floppy drive 2 too?\n\n", second_name.c_str());
    ImGui::Separator();

    if (ImGui::Button("Yes", ImVec2(120, 0)))
    {
        gui_close_popup();
        request(1, Floppy_Action_Insert, second_path.c_str(), 0);
    }

    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();

    if (ImGui::Button("No", ImVec2(120, 0)))
    {
        gui_close_popup();
    }

    ImGui::EndPopup();
}

static bool flush_floppies(void)
{
    return emu_floppy_flush() && emu_memory_card_flush();
}

static void draw_quit_popup(void)
{
    gui_center_next_window();

    if (!ImGui::BeginPopupModal("Unsaved Floppy Changes on Quit", NULL, ImGuiWindowFlags_AlwaysAutoResize))
        return;

    ImGui::Text("Some floppy changes could not be saved.\n");
    ImGui::Text("Use Save As to write them to another file, or quit without them.\n\n");
    ImGui::Separator();

    for (int i = 0; i < config_floppy_drives; i++)
    {
        Emu_FloppyInfo info;
        emu_floppy_get_info(i, &info);

        if (!info.dirty)
            continue;

        ImGui::PushID(i);
        ImGui::Text("Floppy %d: %s", i + 1, info.path[0] ? get_filename(info.path) : "Saved-state image");
        ImGui::SameLine();

        if (ImGui::Button("Save As..."))
            gui_file_dialog_save_floppy(i);

        ImGui::PopID();
    }

    ImGui::Separator();

    gui_draw_unsaved_quit_buttons(flush_floppies, "Unable to save the floppy changes.");

    ImGui::EndPopup();
}

static int machine_drives(void)
{
    GeartownsCore* core = emu_get_core();
    return emu_is_empty() ? core->GetPendingMachineConfig().floppy_drives : core->GetMachineConfig().floppy_drives;
}

static std::string get_files_error(const FatVolume_Result& result)
{
    char text[160];

    switch (result.error)
    {
        case FAT_VOLUME_NOT_FAT:
            return "This disk has no standard FAT file system.\nFormat it in Towns OS or use a formatted blank disk.";
        case FAT_VOLUME_FULL:
            if (result.needed <= result.free)
                return "The files don't fit on this disk.";

            snprintf(text, sizeof(text), "The files don't fit on this disk.\nThey need %u KB and the disk has %u KB free.",
                (u32)((result.needed + 1023) / 1024), (u32)(result.free / 1024));
            return text;
        case FAT_VOLUME_ROOT_FULL:
            snprintf(text, sizeof(text), "Too many files for the root folder of this disk.\nIt has room for %u more.",
                result.free_entries);
            return text;
        case FAT_VOLUME_UNREADABLE:
            return "Unable to read:\n" + result.path;
        default:
            return "";
    }
}

static void notify_files(const FatVolume_Result& result)
{
    char message[64];

    if (result.renamed > 0)
    {
        snprintf(message, sizeof(message), "%u %s changed to fit DOS", result.renamed,
            result.renamed == 1 ? "name was" : "names were");
        gui_notify(gui_NotificationInfo, ICON_MD_SAVE, message, "Long names and other characters become 8.3 names");
    }

    if (result.left_out > 0)
    {
        snprintf(message, sizeof(message), "%u %s left out", result.left_out,
            result.left_out == 1 ? "file or folder was" : "files or folders were");
        gui_notify(gui_NotificationWarning, NULL, message, "Unreadable, not a file, or too deep for DOS");
    }
}
