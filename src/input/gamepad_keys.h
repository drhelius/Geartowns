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

#ifndef GAMEPAD_KEYS_H
#define GAMEPAD_KEYS_H

#include "../common/common.h"

enum GT_Gamepad_Input
{
    GT_GAMEPAD_INPUT_A = 0,
    GT_GAMEPAD_INPUT_B,
    GT_GAMEPAD_INPUT_X,
    GT_GAMEPAD_INPUT_Y,
    GT_GAMEPAD_INPUT_DPAD_UP,
    GT_GAMEPAD_INPUT_DPAD_DOWN,
    GT_GAMEPAD_INPUT_DPAD_LEFT,
    GT_GAMEPAD_INPUT_DPAD_RIGHT,
    GT_GAMEPAD_INPUT_L1,
    GT_GAMEPAD_INPUT_R1,
    GT_GAMEPAD_INPUT_L2,
    GT_GAMEPAD_INPUT_R2,
    GT_GAMEPAD_INPUT_L3,
    GT_GAMEPAD_INPUT_R3,
    GT_GAMEPAD_INPUT_BACK,
    GT_GAMEPAD_INPUT_START,
    GT_GAMEPAD_INPUT_LEFT_STICK_UP,
    GT_GAMEPAD_INPUT_LEFT_STICK_DOWN,
    GT_GAMEPAD_INPUT_LEFT_STICK_LEFT,
    GT_GAMEPAD_INPUT_LEFT_STICK_RIGHT,
    GT_GAMEPAD_INPUT_RIGHT_STICK_UP,
    GT_GAMEPAD_INPUT_RIGHT_STICK_DOWN,
    GT_GAMEPAD_INPUT_RIGHT_STICK_LEFT,
    GT_GAMEPAD_INPUT_RIGHT_STICK_RIGHT,
    GT_GAMEPAD_INPUT_COUNT
};

enum GT_Gamepad_Axis
{
    GT_GAMEPAD_AXIS_LEFT_X = 0,
    GT_GAMEPAD_AXIS_LEFT_Y,
    GT_GAMEPAD_AXIS_RIGHT_X,
    GT_GAMEPAD_AXIS_RIGHT_Y,
    GT_GAMEPAD_AXIS_COUNT
};

enum GT_Gamepad_Use
{
    GT_GAMEPAD_USE_PAD = 0,
    GT_GAMEPAD_USE_KEYS,
    GT_GAMEPAD_USE_COUNT
};

enum GT_Gamepad_Mouse
{
    GT_GAMEPAD_MOUSE_OFF = 0,
    GT_GAMEPAD_MOUSE_LEFT_STICK,
    GT_GAMEPAD_MOUSE_RIGHT_STICK,
    GT_GAMEPAD_MOUSE_DPAD,
    GT_GAMEPAD_MOUSE_COUNT
};

enum GT_Gamepad_Target
{
    GT_GAMEPAD_TARGET_NONE = 0,
    GT_GAMEPAD_TARGET_MOUSE_LEFT = 0x100,
    GT_GAMEPAD_TARGET_MOUSE_RIGHT,
    GT_GAMEPAD_TARGET_END
};

struct GT_Host_Gamepad_State
{
    u32 buttons;
    s16 axes[GT_GAMEPAD_AXIS_COUNT];
};

struct GT_Gamepad_Mapping
{
    int use;
    int mouse;
    int mouse_speed;
    int dead_zone;
    int targets[GT_GAMEPAD_INPUT_COUNT];
};

struct GT_Gamepad_Output
{
    bool keys[GT_KEY_COUNT];
    u16 mouse_buttons;
};

struct GT_Gamepad_Info
{
    const char* name;
    const char* id;
};

const GT_Gamepad_Info k_gamepad_inputs[GT_GAMEPAD_INPUT_COUNT] =
{
    { "A", "A" },
    { "B", "B" },
    { "X", "X" },
    { "Y", "Y" },
    { "D-Pad Up", "DpadUp" },
    { "D-Pad Down", "DpadDown" },
    { "D-Pad Left", "DpadLeft" },
    { "D-Pad Right", "DpadRight" },
    { "L1", "L1" },
    { "R1", "R1" },
    { "L2", "L2" },
    { "R2", "R2" },
    { "L3", "L3" },
    { "R3", "R3" },
    { "Back", "Back" },
    { "Start", "Start" },
    { "Left Stick Up", "LeftStickUp" },
    { "Left Stick Down", "LeftStickDown" },
    { "Left Stick Left", "LeftStickLeft" },
    { "Left Stick Right", "LeftStickRight" },
    { "Right Stick Up", "RightStickUp" },
    { "Right Stick Down", "RightStickDown" },
    { "Right Stick Left", "RightStickLeft" },
    { "Right Stick Right", "RightStickRight" }
};

const GT_Gamepad_Info k_gamepad_uses[GT_GAMEPAD_USE_COUNT] =
{
    { "Gamepad", "gamepad" },
    { "Keyboard and Mouse", "keys" }
};

const GT_Gamepad_Info k_gamepad_mice[GT_GAMEPAD_MOUSE_COUNT] =
{
    { "Off", "off" },
    { "Left Stick", "left_stick" },
    { "Right Stick", "right_stick" },
    { "D-Pad", "dpad" }
};

const int k_gamepad_mouse_speed_default = 5;
const int k_gamepad_dead_zone_default = 15;

class GamepadKeys
{
public:
    GamepadKeys();
    void Reset();
    void Update(const GT_Host_Gamepad_State& state, const GT_Gamepad_Mapping& mapping, GT_Gamepad_Output& output);
    void MoveMouse(const GT_Host_Gamepad_State& state, const GT_Gamepad_Mapping& mapping, int& x, int& y);
    static void MoveDpadMouse(int dx, int dy, float max_speed, int& frames, float& x, float& y);
    static void GetDefaultMapping(GT_Gamepad_Mapping* mapping);
    static bool MovesMouse(int mouse, int input);
    static int FindUse(const char* id);
    static int FindMouse(const char* id);
    static int FindTarget(const char* name);
    static const char* GetTargetName(int target);
    static const char* GetTargetLabel(int target);

private:
    float m_remainder[2];
    int m_dpad_frames;
};

#endif
