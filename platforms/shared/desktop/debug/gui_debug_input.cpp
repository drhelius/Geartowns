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

#define GUI_DEBUG_INPUT_IMPORT
#include "gui_debug_input.h"

#include "imgui.h"
#include "geartowns.h"
#include "input/input.h"
#include "input/keyboard.h"
#include "system/serial_port.h"
#include "../config.h"
#include "../emu.h"
#include "../gui.h"
#include "../gui_colors.h"
#include "gui_debug_constants.h"
#include "gui_debug_widgets.h"

static void draw_game_port(Input* input, int port);
static void draw_button(const char* name, u16 mask, u16 buttons, u16 present);
static void draw_flag(const char* name, bool on);

void gui_debug_window_keyboard(void)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::SetNextWindowPos(ImVec2(217, 179), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(216, 332), ImGuiCond_FirstUseEver);
    ImGui::Begin("Keyboard", &config_debug.show_keyboard);

    ImGui::PushFont(gui_default_font);

    Keyboard* keyboard = emu_get_core()->GetKeyboard();
    Keyboard::Keyboard_State* state = keyboard->GetState();
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float character = ImGui::CalcTextSize("0").x;
    float space = ImGui::CalcTextSize(" ").x;

    ImGui::TextColored(cyan, "INTERFACE (0600-0604)"); ImGui::Separator();

    if (ImGui::BeginTable("##keyboard_interface", 4, flags))
    {
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 12);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 4);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 6);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 3);

        ImGui::TableNextRow();
        gui_debug_grid_label("DATA");
        ImGui::TextColored(state->fifo_count ? white : gray, "$%02X", keyboard->Peek(0x0600));
        gui_debug_grid_label("STATUS");
        ImGui::TextColored(white, "$%02X", keyboard->Peek(0x0602));

        ImGui::TableNextRow();
        gui_debug_grid_label("IRQ ENABLE");
        ImGui::TextColored(state->irq_enabled ? green : gray, "%s", state->irq_enabled ? "ON" : "OFF");
        gui_debug_grid_label("KBINT");
        ImGui::TextColored(state->kbint ? yellow : gray, "%s", state->kbint ? "ON" : "OFF");

        ImGui::TableNextRow();
        gui_debug_grid_label("LAST COMMAND");
        ImGui::TextColored(white, "$%02X", state->last_command);

        ImGui::EndTable();
    }

    ImGui::NewLine(); ImGui::TextColored(cyan, "QUEUE"); ImGui::Separator();

    for (int i = 0; i < KEYBOARD_FIFO_SIZE; i++)
    {
        if ((i & 7) != 0)
            ImGui::SameLine(0.0f, space);

        if (i < state->fifo_count)
        {
            u8 value = state->fifo[(state->fifo_read + i) & (KEYBOARD_FIFO_SIZE - 1)];
            bool event = (value & 0x80) != 0;

            ImGui::TextColored(event ? orange : white, "%02X", value);

            if (ImGui::IsItemHovered())
            {
                if (event)
                    ImGui::SetTooltip("%s%s%s", (value & 0x10) ? "BREAK" : "MAKE", (value & 0x08) ? " +CTRL" : "",
                        (value & 0x04) ? " +SHIFT" : "");
                else
                {
                    const char* name = gui_debug_key_name(value);
                    ImGui::SetTooltip("%s", IsValidPointer(name) ? name : "UNKNOWN");
                }
            }
        }
        else
            ImGui::TextColored(gray, "--");
    }

    ImGui::NewLine(); ImGui::TextColored(cyan, "PRESSED"); ImGui::Separator();

    if (ImGui::BeginTable("##keyboard_pressed", 4, flags))
    {
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 2);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 17);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 2);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 16);

        int pressed = 0;

        for (int key = GT_KEY_NONE + 1; key < GT_KEY_COUNT && pressed < 8; key++)
        {
            if (!state->keys[key])
                continue;

            const char* name = gui_debug_key_name(key);

            if ((pressed & 1) == 0)
                ImGui::TableNextRow();

            ImGui::TableNextColumn();
            ImGui::TextColored(white, "%02X", key);
            ImGui::TableNextColumn();
            ImGui::TextColored(green, "%s", IsValidPointer(name) ? name : "UNKNOWN");
            pressed++;
        }

        for (; pressed < 8; pressed++)
        {
            if ((pressed & 1) == 0)
                ImGui::TableNextRow();

            ImGui::TableNextColumn();
            ImGui::TextColored(gray, "--");
            ImGui::TableNextColumn();
        }

        ImGui::EndTable();
    }

    ImGui::PopFont();

    ImGui::End();
    ImGui::PopStyleVar();
}

void gui_debug_window_game_ports(void)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::SetNextWindowPos(ImVec2(240, 179), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(219, 472), ImGuiCond_FirstUseEver);
    ImGui::Begin("Game Ports", &config_debug.show_game_ports);

    ImGui::PushFont(gui_default_font);

    Input* input = emu_get_core()->GetInput();
    Input::Input_State* state = input->GetState();
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float character = ImGui::CalcTextSize("0").x;

    ImGui::TextColored(cyan, "OUTPUT (04D6)"); ImGui::Separator();

    if (ImGui::BeginTable("##game_ports_output", 2, flags))
    {
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 8);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 22);

        ImGui::TableNextRow();
        gui_debug_grid_label("OUTPUT");
        ImGui::TextColored(white, "$%02X", state->output);

        ImGui::EndTable();
    }

    for (int port = 0; port < GT_MAX_GAMEPADS; port++)
        draw_game_port(input, port);

    ImGui::PopFont();

    ImGui::End();
    ImGui::PopStyleVar();
}

void gui_debug_window_serial_port(void)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::SetNextWindowPos(ImVec2(260, 199), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(262, 270), ImGuiCond_FirstUseEver);
    ImGui::Begin("Serial Port", &config_debug.show_serial_port);

    ImGui::PushFont(gui_default_font);

    static const char* const k_stop_bits[4] = { "?", "1", "1.5", "2" };
    SerialPort* port = emu_get_core()->GetSerialPort();
    SerialPort::SerialPort_State* state = port->GetState();
    I8251* uart = port->GetUART();
    I8251::I8251_State* chip = uart->GetState();
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float character = ImGui::CalcTextSize("0").x;
    float space = ImGui::CalcTextSize(" ").x;
    bool cable = port->GetCable()->IsAttached();
    u8 status = uart->ReadStatus();
    u8 causes = port->GetCauses();
    u8 inputs = port->GetInputs();
    u32 baud = port->GetFormat().baud;

    ImGui::TextColored(cyan, "RS-232C (0A00-0A0E) IRQ %d", k_serial_port_irq); ImGui::Separator();

    if (ImGui::BeginTable("##serial_port", 2, flags))
    {
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 8);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 31);

        ImGui::TableNextRow();
        gui_debug_grid_label("DEVICE");
        ImGui::TextColored(cable ? orange : gray, "%s", cable ? "HOST DEVICE" : "NOTHING ATTACHED");

        ImGui::TableNextRow();
        gui_debug_grid_label("LINE");

        if ((state->control & k_serial_port_external_tx) != 0)
            ImGui::TextColored(white, "EXTERNAL CLOCK");
        else if (chip->step != I8251::I8251_STEP_COMMAND)
            ImGui::TextColored(gray, "WAITING FOR THE MODE");
        else if (uart->IsSynchronous())
            ImGui::TextColored(white, "SYNCHRONOUS");
        else if (baud == 0)
            ImGui::TextColored(gray, "NO CLOCK");
        else
            ImGui::TextColored(white, "%u bps %d%c%s", baud, 5 + ((chip->mode >> 2) & 0x03),
                (chip->mode & 0x10) == 0 ? 'N' : ((chip->mode & 0x20) != 0 ? 'E' : 'O'), k_stop_bits[chip->mode >> 6]);

        ImGui::TableNextRow();
        gui_debug_grid_label("MODE");
        ImGui::TextColored(white, "$%02X", chip->mode);

        ImGui::TableNextRow();
        gui_debug_grid_label("COMMAND");
        ImGui::TextColored(white, "$%02X", chip->command); ImGui::SameLine(0.0f, space);
        draw_flag("TXEN", (chip->command & k_i8251_command_transmit) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("RXE", (chip->command & k_i8251_command_receive) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("DTR", (port->GetOutputs() & k_serial_cable_dtr) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("RTS", (port->GetOutputs() & k_serial_cable_rts) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("BRK", (chip->command & k_i8251_command_break) != 0);

        ImGui::TableNextRow();
        gui_debug_grid_label("STATUS");
        ImGui::TextColored(white, "$%02X", status); ImGui::SameLine(0.0f, space);
        draw_flag("TXRDY", (status & k_i8251_status_tx_ready) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("RXRDY", (status & k_i8251_status_rx_ready) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("TXE", (status & k_i8251_status_tx_empty) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("OE", (status & k_i8251_status_overrun) != 0);

        ImGui::TableNextRow();
        gui_debug_grid_label("LINES");
        ImGui::TextColored(white, "$%02X", port->Peek(0x0A04)); ImGui::SameLine(0.0f, space);
        draw_flag("CTS", (inputs & k_serial_port_input_cts) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("DSR", (inputs & k_serial_port_input_dsr) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("CD", (inputs & k_serial_port_input_cd) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("CI", (inputs & k_serial_port_input_ci) != 0);

        ImGui::TableNextRow();
        gui_debug_grid_label("IRQ MASK");
        ImGui::TextColored(white, "$%02X", state->control); ImGui::SameLine(0.0f, space);
        draw_flag("TX", (state->control & k_serial_port_enable_tx) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("RX", (state->control & k_serial_port_enable_rx) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("SYN", (state->control & k_serial_port_enable_sync) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("CTS", (state->control & k_serial_port_enable_cts) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("CI", (state->control & k_serial_port_enable_ci) != 0);

        ImGui::TableNextRow();
        gui_debug_grid_label("CAUSES");
        ImGui::TextColored(white, "$%02X", port->Peek(0x0A06)); ImGui::SameLine(0.0f, space);
        draw_flag("DATA", (causes & k_serial_port_cause_uart) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("CTS", (causes & k_serial_port_cause_cts) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("CI", (causes & k_serial_port_cause_ci) != 0); ImGui::SameLine(0.0f, space);
        draw_flag("IRQ", state->irq);

        ImGui::TableNextRow();
        gui_debug_grid_label("FIFO");

        if (port->HasFIFO())
        {
            ImGui::TextColored(white, "$%02X", port->GetFIFOStatus()); ImGui::SameLine(0.0f, space);
            draw_flag(chip->fifo ? "ON" : "OFF", chip->fifo); ImGui::SameLine(0.0f, space);
        }
        else
        {
            ImGui::TextColored(gray, "NONE"); ImGui::SameLine(0.0f, space);
        }

        ImGui::TextColored(gray, "RX %d TX %d", chip->rx_count, chip->tx_count + (chip->shift_full ? 1 : 0));

        ImGui::EndTable();
    }

    ImGui::PopFont();

    ImGui::End();
    ImGui::PopStyleVar();
}

static void draw_flag(const char* name, bool on)
{
    ImGui::TextColored(on ? green : gray, "%s", name);
}

static void draw_game_port(Input* input, int port)
{
    static const char* k_types[5] = { "NONE", "ORIGINAL PAD", "MARTY PAD", "6-BUTTON PAD", "MOUSE" };
    static const char* k_phases[4] = { "X HIGH", "X LOW", "Y HIGH", "Y LOW" };
    Input::Input_State* state = input->GetState();
    GT_Controller_Type type = input->GetControllerType(port);
    bool mouse = type == GT_CONTROLLER_MOUSE;
    u16 buttons = state->gamepads[port].buttons;
    u8 output = state->output;
    float character = ImGui::CalcTextSize("0").x;
    float space = ImGui::CalcTextSize(" ").x;
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    char table_id[32];
    u16 address = port == 0 ? 0x04D0 : 0x04D2;

    ImGui::NewLine(); ImGui::TextColored(cyan, "PORT %d (%04X)", port + 1, address); ImGui::Separator();
    snprintf(table_id, sizeof(table_id), "##game_port_%d", port);

    if (!ImGui::BeginTable(table_id, 2, flags))
        return;

    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 8);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 22);

    ImGui::TableNextRow();
    gui_debug_grid_label("TYPE");
    ImGui::TextColored(type == GT_CONTROLLER_NONE ? gray : orange, "%s", k_types[type % 5]);

    ImGui::TableNextRow();
    gui_debug_grid_label("READ");
    ImGui::TextColored(white, "$%02X", input->Peek(address));

    ImGui::TableNextRow();
    gui_debug_grid_label("LINES");
    ImGui::TextColored((output & (k_input_com << port)) ? green : gray, "COM"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored((output & (0x01 << (port * 2))) ? green : gray, "TRIG1"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored((output & (0x02 << (port * 2))) ? green : gray, "TRIG2");

    u16 pad = GT_GAMEPAD_UP | GT_GAMEPAD_DOWN | GT_GAMEPAD_LEFT | GT_GAMEPAD_RIGHT | GT_GAMEPAD_SELECT |
        GT_GAMEPAD_RUN | GT_GAMEPAD_A | GT_GAMEPAD_B;
    u16 present = 0;

    if (type == GT_CONTROLLER_ORIGINAL_GAMEPAD)
        present = pad;
    else if (type == GT_CONTROLLER_MARTY_GAMEPAD)
        present = pad | GT_GAMEPAD_ZOOM;
    else if (type == GT_CONTROLLER_6_BUTTON_GAMEPAD)
        present = pad | GT_GAMEPAD_C | GT_GAMEPAD_X | GT_GAMEPAD_Y | GT_GAMEPAD_Z;
    else if (mouse)
        present = GT_GAMEPAD_A | GT_GAMEPAD_B;

    ImGui::TableNextRow();
    gui_debug_grid_label("BUTTONS");
    draw_button("UP", GT_GAMEPAD_UP, buttons, present); ImGui::SameLine(0.0f, space);
    draw_button("DOWN", GT_GAMEPAD_DOWN, buttons, present); ImGui::SameLine(0.0f, space);
    draw_button("LEFT", GT_GAMEPAD_LEFT, buttons, present); ImGui::SameLine(0.0f, space);
    draw_button("RIGHT", GT_GAMEPAD_RIGHT, buttons, present);

    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TableNextColumn();
    draw_button("SEL", GT_GAMEPAD_SELECT, buttons, present); ImGui::SameLine(0.0f, space);
    draw_button("RUN", GT_GAMEPAD_RUN, buttons, present); ImGui::SameLine(0.0f, space);
    draw_button("A", GT_GAMEPAD_A, buttons, present); ImGui::SameLine(0.0f, space);
    draw_button("B", GT_GAMEPAD_B, buttons, present); ImGui::SameLine(0.0f, space);
    draw_button("C", GT_GAMEPAD_C, buttons, present); ImGui::SameLine(0.0f, space);
    draw_button("X", GT_GAMEPAD_X, buttons, present); ImGui::SameLine(0.0f, space);
    draw_button("Y", GT_GAMEPAD_Y, buttons, present); ImGui::SameLine(0.0f, space);
    draw_button("Z", GT_GAMEPAD_Z, buttons, present);

    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TableNextColumn();
    draw_button("ZOOM", GT_GAMEPAD_ZOOM, buttons, present);

    ImGui::TableNextRow();
    gui_debug_grid_label("PHASE");

    if (mouse)
        ImGui::TextColored(white, "%s", k_phases[state->mouse_phase[port] & 3]);
    else
        ImGui::TextColored(gray, "--");

    ImGui::TableNextRow();
    gui_debug_grid_label("SAMPLE");

    if (mouse)
    {
        ImGui::TextColored(violet, "X"); ImGui::SameLine(0.0f, space);
        ImGui::TextColored(white, "%+4d", (s8)state->mouse_sample_x[port]); ImGui::SameLine(0.0f, space);
        ImGui::TextColored(violet, "Y"); ImGui::SameLine(0.0f, space);
        ImGui::TextColored(white, "%+4d", (s8)state->mouse_sample_y[port]);
    }
    else
        ImGui::TextColored(gray, "--");

    ImGui::TableNextRow();
    gui_debug_grid_label("PENDING");

    if (mouse)
    {
        ImGui::TextColored(violet, "X"); ImGui::SameLine(0.0f, space);
        ImGui::TextColored(white, "%+4d", state->mouse_x[port]); ImGui::SameLine(0.0f, space);
        ImGui::TextColored(violet, "Y"); ImGui::SameLine(0.0f, space);
        ImGui::TextColored(white, "%+4d", state->mouse_y[port]);
    }
    else
        ImGui::TextColored(gray, "--");

    ImGui::EndTable();
}

static void draw_button(const char* name, u16 mask, u16 buttons, u16 present)
{
    bool available = (present & mask) != 0;
    bool pressed = available && (buttons & mask) != 0;

    ImGui::TextColored(pressed ? green : (available ? white : gray), "%s", name);
}

