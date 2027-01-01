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

#include <SDL3/SDL_main.h>
#include <stdlib.h>
#if !defined(_WIN32)
#include <signal.h>
#endif
#include "geartowns.h"
#include "application.h"
#include "emu_serial.h"
#include "application_headless.h"
#include "config.h"
#include "console_utils.h"
#include "emu.h"
#include "emu_game.h"

extern bool g_mcp_stdio_mode;
extern bool g_mcp_router_enabled;
extern bool g_mcp_pretty_json;

static bool option_has_value(const char* option);
static const char* option_value(int argc, char* argv[], int* i);
static int machine_option(const char* option);
static int hard_disk_option(const char* option);
static void print_wrapped(const char* label, const std::string& text);
static void print_usage(const char* program);

int main(int argc, char* argv[])
{
#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN);
#endif

    attach_parent_console(argc, argv);

    ApplicationParams app_params;
    bool show_usage = false;
    int ret = 0;
    bool mcp_stdio_set = false;
    bool mcp_http_set = false;
    bool headless = false;
    bool portable = false;

    for (int i = 1; i < argc; i++)
    {
        if (argv[i][0] == '-' || strcmp(argv[i], "/?") == 0)
        {
            if ((strcmp(argv[i], "-h") == 0) || (strcmp(argv[i], "-?") == 0) ||
                (strcmp(argv[i], "--help") == 0) || (strcmp(argv[i], "/?") == 0))
            {
                show_usage = true;
                ret = 0;
            }
            else if ((strcmp(argv[i], "-v") == 0) || (strcmp(argv[i], "--version") == 0))
            {
                printf("%s\n", GT_TITLE_ASCII);
                printf("Build: %s\n", GT_VERSION);
                printf("Author: Ignacio Sánchez (drhelius)\n");
                return 0;
            }
            else if ((strcmp(argv[i], "-f") == 0) || (strcmp(argv[i], "--fullscreen") == 0))
            {
                app_params.force_fullscreen = true;
            }
            else if ((strcmp(argv[i], "-w") == 0) || (strcmp(argv[i], "--windowed") == 0))
            {
                app_params.force_windowed = true;
            }
            else if (strcmp(argv[i], "--mcp-stdio") == 0)
            {
                g_mcp_stdio_mode = true;  // Disable logging immediately
                mcp_stdio_set = true;
                app_params.mcp_mode = 0;
            }
            else if (strcmp(argv[i], "--mcp-http") == 0)
            {
                mcp_http_set = true;
                app_params.mcp_mode = 1;
            }
            else if ((strcmp(argv[i], "--mcp-router") == 0) || (strcmp(argv[i], "--mcp-enable-router") == 0))
            {
                g_mcp_router_enabled = true;
            }
            else if (strcmp(argv[i], "--mcp-pretty") == 0)
            {
                g_mcp_pretty_json = true;
            }
            else if (strcmp(argv[i], "--headless") == 0)
            {
                headless = true;
            }
            else if (strcmp(argv[i], "--portable") == 0)
            {
                portable = true;
            }
            else if (strcmp(argv[i], "--cd") == 0)
            {
                if (!(app_params.cd_file = option_value(argc, argv, &i)))
                    return -1;
            }
            else if ((strcmp(argv[i], "--fd1") == 0) || (strcmp(argv[i], "--fd2") == 0))
            {
                int drive = argv[i][4] - '1';

                if (!(app_params.floppy_files[drive] = option_value(argc, argv, &i)))
                    return -1;
            }
            else if (strcmp(argv[i], "--card") == 0)
            {
                if (!(app_params.memory_card_file = option_value(argc, argv, &i)))
                    return -1;
            }
            else if (strcmp(argv[i], "--serial") == 0)
            {
                const char* device = option_value(argc, argv, &i);

                if (!device)
                    return -1;

                emu_serial_set_command_line(device);
            }
            else if (strcmp(argv[i], "--load-state") == 0)
            {
                const char* value = option_value(argc, argv, &i);

                if (!value)
                    return -1;

                if ((strlen(value) == 1) && (value[0] >= '1') && (value[0] <= '5'))
                    app_params.state_slot = value[0] - '0';
                else
                    app_params.state_file = value;
            }
            else if (strcmp(argv[i], "--boot-device") == 0)
            {
                const char* value = option_value(argc, argv, &i);

                if (!value)
                    return -1;

                if (!emu_parse_boot_device(value, &app_params.boot_device))
                {
                    fprintf(stderr, "Invalid value for --boot-device: %s\n", value);
                    return -1;
                }

                app_params.boot_device_set = true;
            }
            else if (hard_disk_option(argv[i]) >= 0)
            {
                int id = hard_disk_option(argv[i]);

                if (!(app_params.hard_disk_files[id] = option_value(argc, argv, &i)))
                    return -1;
            }
            else if (machine_option(argv[i]) >= 0)
            {
                const char* option = argv[i];
                const char* text = option_value(argc, argv, &i);
                int value = GT_MACHINE_AUTO;

                if (!text)
                    return -1;

                if (!emu_game_parse(machine_option(option), text, &value))
                {
                    fprintf(stderr, "Invalid value for %s: %s\n", option, text);
                    return -1;
                }

                emu_game_set_session(machine_option(option), value);
            }
            else if (strcmp(argv[i], "--mcp-http-port") == 0)
            {
                const char* value = option_value(argc, argv, &i);

                if (!value)
                    return -1;

                char* end = NULL;
                long port = strtol(value, &end, 10);

                if (!end || *end != '\0' || port <= 0 || port > 65535)
                {
                    fprintf(stderr, "Invalid port number: %s\n", value);
                    return -1;
                }

                app_params.mcp_tcp_port = (int)port;
                app_params.mcp_tcp_port_set = true;
            }
            else if (strcmp(argv[i], "--mcp-http-address") == 0)
            {
                if (i + 1 >= argc || argv[i + 1][0] == '-')
                {
                    fprintf(stderr, "Missing value for --mcp-http-address\n");
                    return -1;
                }

                app_params.mcp_http_address = argv[++i];
                app_params.mcp_http_address_set = true;
            }
            else
            {
                printf("Unknown option: %s\n", argv[i]);
                show_usage = true;
                ret = -1;
            }
        }
    }

    int non_option_count = 0;

    for (int i = 1; i < argc; i++)
    {
        if (option_has_value(argv[i]))
        {
            if (i + 1 < argc)
                i++;

            continue;
        }

        if (argv[i][0] != '-' && strcmp(argv[i], "/?") != 0)
        {
            if (non_option_count == 0)
                app_params.rom_file = argv[i];
            else if (non_option_count == 1)
                app_params.symbol_file = argv[i];

            non_option_count++;

            if (non_option_count > 2)
            {
                show_usage = true;
                ret = -1;
                break;
            }
        }
    }

    if (mcp_stdio_set && mcp_http_set)
    {
        printf("Error: Cannot use both --mcp-stdio and --mcp-http at the same time\n");
        return -1;
    }

    if (show_usage)
    {
        print_usage(argv[0]);
        return ret;
    }

    if (app_params.force_fullscreen && app_params.force_windowed)
        app_params.force_fullscreen = false;

    if (!app_params.rom_file && !app_params.cd_file && app_params.floppy_files[0])
    {
        app_params.rom_file = app_params.floppy_files[0];
        app_params.floppy_files[0] = NULL;
        emu_game_lock_disk(Emu_Game_Disk_Floppy);
    }

    config_init(portable);
    config_read();

    if (app_params.mcp_tcp_port_set)
        config_emulator.mcp_tcp_port = app_params.mcp_tcp_port;
    else
        app_params.mcp_tcp_port = config_emulator.mcp_tcp_port;

    if (app_params.mcp_http_address_set)
        config_emulator.mcp_http_address = app_params.mcp_http_address;
    else
        app_params.mcp_http_address = config_emulator.mcp_http_address;

    if (headless)
    {
        ret = application_headless_init(app_params);

        if (ret == 0)
        {
            application_headless_mainloop();
            application_headless_destroy();
            config_write();
        }

        config_destroy();

        return ret;
    }

    const char* forward_file = app_params.rom_file ? app_params.rom_file :
        app_params.cd_file ? app_params.cd_file : app_params.memory_card_file;

    if (!application_check_single_instance(forward_file, app_params.symbol_file))
    {
        config_destroy();
        return 0;
    }

    ret = application_init(app_params);

    if (ret == 0)
        application_mainloop();

    application_destroy();

    if (ret == 0)
        config_write();

    config_destroy();

    return ret;
}

static bool option_has_value(const char* option)
{
    static const char* const k_options[] = { "--mcp-http-port", "--mcp-http-address", "--cd", "--fd1", "--fd2",
        "--card", "--load-state", "--boot-device", "--serial" };

    for (size_t i = 0; i < sizeof(k_options) / sizeof(k_options[0]); i++)
    {
        if (strcmp(option, k_options[i]) == 0)
            return true;
    }

    return (machine_option(option) >= 0) || (hard_disk_option(option) >= 0);
}

static int machine_option(const char* option)
{
    static const char* const k_options[] = { "--model", "--cpu-mhz", "--ram", "--fpu", "--speed-mode", "--midi-card" };

    for (int i = Emu_Game_Setting_Model; i <= Emu_Game_Setting_MidiCard; i++)
    {
        if (strcmp(option, k_options[i]) == 0)
            return i;
    }

    return -1;
}

static int hard_disk_option(const char* option)
{
    bool valid = (strncmp(option, "--hd", 4) == 0) && (option[4] >= '0') && (option[4] < '0' + GT_MAX_HARD_DISKS) &&
        (option[5] == 0);
    return valid ? option[4] - '0' : -1;
}

static const char* option_value(int argc, char* argv[], int* i)
{
    if ((*i + 1 >= argc) || (argv[*i + 1][0] == '-'))
    {
        fprintf(stderr, "Missing value for %s\n", argv[*i]);
        return NULL;
    }

    return argv[++(*i)];
}

static void print_wrapped(const char* label, const std::string& text)
{
    const size_t k_column = 28;
    const size_t k_width = 79;
    std::string line(label);
    size_t start = 0;

    line.resize(k_column, ' ');

    while (start < text.size())
    {
        size_t end = text.find(' ', start);
        std::string word = text.substr(start, end == std::string::npos ? std::string::npos : end - start);

        if ((line.size() > k_column) && (line.size() + 1 + word.size() > k_width))
        {
            printf("%s\n", line.c_str());
            line.assign(k_column, ' ');
        }

        if (line.size() > k_column)
            line += ' ';

        line += word;
        start = end == std::string::npos ? text.size() : end + 1;
    }

    printf("%s\n", line.c_str());
}

static void print_usage(const char* program)
{
    const char* name = strrchr(program, '/');
    const char* name_windows = strrchr(program, '\\');
    std::string models("auto");
    std::string speeds("auto");
    std::string sizes("auto");
    char number[16];

    if (name_windows > name)
        name = name_windows;

    for (int i = 0; i < GT_MACHINE_RELEASE_ORDER_COUNT; i++)
    {
        if (k_machine_profiles[k_machine_release_order[i]].emulated)
            models += std::string(", ") + k_machine_profiles[k_machine_release_order[i]].key;
    }

    for (int i = 0; i < GT_MACHINE_CPU_SPEED_COUNT; i++)
    {
        snprintf(number, sizeof(number), ", %d", k_machine_cpu_speeds_mhz[i]);
        speeds += number;
    }

    for (int i = 0; i < GT_MACHINE_RAM_SIZE_COUNT; i++)
    {
        snprintf(number, sizeof(number), ", %d", k_machine_ram_sizes_mb[i]);
        sizes += number;
    }

    printf("Usage: %s [options] [media_file] [symbol_file]\n", name ? name + 1 : program);
    printf("\nArguments:\n");
    print_wrapped("  media_file", "CD-ROM (.cue .chd .iso or folder), floppy (.d77 .d88 .hdm .xdf .img .mfm), .m3u playlist, "
        ".zip, hard disk (.hdd .h0-.h6, hard disk .chd, .hdm over 8 MB), or IC memory card (.icm)");
    print_wrapped("  symbol_file", "Symbol file for debugging");
    printf("\nMedia:\n");
    print_wrapped("      --cd PATH", "CD-ROM image, read-only folder or .m3u playlist");
    print_wrapped("      --fd1 FILE", "Floppy image in drive 1");
    print_wrapped("      --fd2 FILE", "Floppy image in drive 2");
    print_wrapped("      --hd0 FILE", "Hard disk image at SCSI ID 0, up to --hd6");
    print_wrapped("      --card FILE", "IC memory card image");
    print_wrapped("      --load-state SLOT", "Load save state slot 1-5, or a state file, once the media is loaded");
    printf("\nMachine (for this run only, over the saved and per-game settings):\n");
    print_wrapped("      --model MODEL", models);
    print_wrapped("      --cpu-mhz MHZ", speeds);
    print_wrapped("      --ram MB", sizes);
    print_wrapped("      --fpu FPU", "auto, none, 80387 (a 487SX on the 486 models)");
    print_wrapped("      --speed-mode MODE", "auto, compatible, high");
    print_wrapped("      --midi-card CARD", "auto, none, fitted");
    print_wrapped("      --boot-device DEVICE", "auto, cdrom, floppy1, floppy2, hard_disk0, up to hard_disk4, "
        "memory_card");
    printf("\nSerial port (for this run only):\n");
    print_wrapped("      --serial DEVICE", "Connects the serial port to a serial device of this computer");
    printf("\nOptions:\n");
    print_wrapped("  -f, --fullscreen", "Start in fullscreen mode");
    print_wrapped("  -w, --windowed", "Start in windowed mode with menu visible");
    print_wrapped("      --mcp-stdio", "Auto-start MCP server with stdio transport");
    print_wrapped("      --mcp-http", "Auto-start MCP server with HTTP transport");
    print_wrapped("      --mcp-router", "Enable compact MCP tool routing");
    print_wrapped("      --mcp-pretty", "Indent MCP tool results as readable JSON");
    print_wrapped("      --mcp-http-address A", "HTTP bind address (default: 127.0.0.1)");
    print_wrapped("      --mcp-http-port N", "HTTP port for MCP server (default: 7777)");
    print_wrapped("      --headless", "Run without GUI (requires MCP)");
    print_wrapped("      --portable", "Store configuration and user data beside the application");
    print_wrapped("  -v, --version", "Display version information");
    print_wrapped("  -h, --help", "Display this help message");
}
