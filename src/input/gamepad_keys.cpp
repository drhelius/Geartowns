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

#include <math.h>
#include "gamepad_keys.h"
#include "key_map.h"

static const int k_gamepad_keys_stick_threshold = 16384;
static const float k_gamepad_keys_speed_scale = 8.0f;
static const int k_gamepad_keys_dpad_ramp = 30;

static const GT_Gamepad_Info k_gamepad_mouse_targets[2] =
{
    { "Left Click", "mouse_left" },
    { "Right Click", "mouse_right" }
};

static const int k_gamepad_default_targets[GT_GAMEPAD_INPUT_COUNT] =
{
    GT_GAMEPAD_TARGET_MOUSE_LEFT, GT_GAMEPAD_TARGET_MOUSE_RIGHT, GT_KEY_SPACE, GT_KEY_CTRL,
    GT_KEY_UP, GT_KEY_DOWN, GT_KEY_LEFT, GT_KEY_RIGHT,
    GT_KEY_ALT, GT_KEY_SHIFT, GT_GAMEPAD_TARGET_NONE, GT_GAMEPAD_TARGET_NONE,
    GT_GAMEPAD_TARGET_NONE, GT_GAMEPAD_TARGET_NONE, GT_KEY_ESCAPE, GT_KEY_RETURN,
    GT_GAMEPAD_TARGET_NONE, GT_GAMEPAD_TARGET_NONE, GT_GAMEPAD_TARGET_NONE, GT_GAMEPAD_TARGET_NONE,
    GT_GAMEPAD_TARGET_NONE, GT_GAMEPAD_TARGET_NONE, GT_GAMEPAD_TARGET_NONE, GT_GAMEPAD_TARGET_NONE
};

static bool is_valid_target(int target)
{
    return ((target > GT_KEY_NONE) && (target < GT_KEY_COUNT)) ||
        ((target >= GT_GAMEPAD_TARGET_MOUSE_LEFT) && (target < GT_GAMEPAD_TARGET_END));
}

static int find_info(const GT_Gamepad_Info* infos, int count, const char* id)
{
    for (int i = 0; IsValidPointer(id) && (i < count); i++)
    {
        if (strcmp(id, infos[i].id) == 0)
            return i;
    }

    return -1;
}

GamepadKeys::GamepadKeys()
{
    Reset();
}

void GamepadKeys::Reset()
{
    m_remainder[0] = 0.0f;
    m_remainder[1] = 0.0f;
    m_dpad_frames = 0;
}

void GamepadKeys::Update(const GT_Host_Gamepad_State& state, const GT_Gamepad_Mapping& mapping, GT_Gamepad_Output& output)
{
    for (int i = 0; i < GT_GAMEPAD_INPUT_COUNT; i++)
    {
        bool down = false;

        if (i < GT_GAMEPAD_INPUT_LEFT_STICK_UP)
            down = (state.buttons & (1u << i)) != 0;
        else
        {
            int stick = i - GT_GAMEPAD_INPUT_LEFT_STICK_UP;
            int direction = stick & 3;
            int value = state.axes[((stick >> 2) * 2) + (direction < 2 ? 1 : 0)];
            down = (direction & 1) == 0 ? (value < -k_gamepad_keys_stick_threshold) :
                (value > k_gamepad_keys_stick_threshold);
        }

        if (!down || MovesMouse(mapping.mouse, i))
            continue;

        int target = mapping.targets[i];

        if (target == GT_GAMEPAD_TARGET_MOUSE_LEFT)
            output.mouse_buttons |= GT_GAMEPAD_A;
        else if (target == GT_GAMEPAD_TARGET_MOUSE_RIGHT)
            output.mouse_buttons |= GT_GAMEPAD_B;
        else if ((target > GT_KEY_NONE) && (target < GT_KEY_COUNT))
            output.keys[target] = true;
    }
}

void GamepadKeys::GetDefaultMapping(GT_Gamepad_Mapping* mapping)
{
    mapping->use = GT_GAMEPAD_USE_PAD;
    mapping->mouse = GT_GAMEPAD_MOUSE_LEFT_STICK;
    mapping->mouse_speed = k_gamepad_mouse_speed_default;
    mapping->dead_zone = k_gamepad_dead_zone_default;

    for (int i = 0; i < GT_GAMEPAD_INPUT_COUNT; i++)
        mapping->targets[i] = k_gamepad_default_targets[i];
}

bool GamepadKeys::MovesMouse(int mouse, int input)
{
    switch (mouse)
    {
        case GT_GAMEPAD_MOUSE_LEFT_STICK:
            return (input >= GT_GAMEPAD_INPUT_LEFT_STICK_UP) && (input <= GT_GAMEPAD_INPUT_LEFT_STICK_RIGHT);
        case GT_GAMEPAD_MOUSE_RIGHT_STICK:
            return (input >= GT_GAMEPAD_INPUT_RIGHT_STICK_UP) && (input <= GT_GAMEPAD_INPUT_RIGHT_STICK_RIGHT);
        case GT_GAMEPAD_MOUSE_DPAD:
            return (input >= GT_GAMEPAD_INPUT_DPAD_UP) && (input <= GT_GAMEPAD_INPUT_DPAD_RIGHT);
        default:
            return false;
    }
}

int GamepadKeys::FindUse(const char* id)
{
    return find_info(k_gamepad_uses, GT_GAMEPAD_USE_COUNT, id);
}

int GamepadKeys::FindMouse(const char* id)
{
    return find_info(k_gamepad_mice, GT_GAMEPAD_MOUSE_COUNT, id);
}

int GamepadKeys::FindTarget(const char* name)
{
    if (!IsValidPointer(name))
        return -1;

    if (strcmp(name, "none") == 0)
        return GT_GAMEPAD_TARGET_NONE;

    int mouse = find_info(k_gamepad_mouse_targets, 2, name);

    if (mouse >= 0)
        return GT_GAMEPAD_TARGET_MOUSE_LEFT + mouse;

    int key = KeyMap::FindKey(name);
    return key > GT_KEY_NONE ? key : -1;
}

const char* GamepadKeys::GetTargetName(int target)
{
    if ((target >= GT_GAMEPAD_TARGET_MOUSE_LEFT) && (target < GT_GAMEPAD_TARGET_END))
        return k_gamepad_mouse_targets[target - GT_GAMEPAD_TARGET_MOUSE_LEFT].id;

    const char* name = is_valid_target(target) ? KeyMap::GetKeyName((GT_Keys)target) : NULL;
    return IsValidPointer(name) ? name : "none";
}

const char* GamepadKeys::GetTargetLabel(int target)
{
    if ((target >= GT_GAMEPAD_TARGET_MOUSE_LEFT) && (target < GT_GAMEPAD_TARGET_END))
        return k_gamepad_mouse_targets[target - GT_GAMEPAD_TARGET_MOUSE_LEFT].name;

    if (target == GT_KEY_YEN)
        return "Yen";

    const char* label = is_valid_target(target) ? KeyMap::GetKeyLabel((GT_Keys)target) : NULL;
    return IsValidPointer(label) ? label : "None";
}

void GamepadKeys::MoveMouse(const GT_Host_Gamepad_State& state, const GT_Gamepad_Mapping& mapping, int& dx_out, int& dy_out)
{
    dx_out = 0;
    dy_out = 0;
    float max_speed = k_gamepad_keys_speed_scale * powf(2.0f, (float)(CLAMP(mapping.mouse_speed, 1, 15) - 7) / 2.0f);
    float x = 0.0f;
    float y = 0.0f;

    if ((mapping.mouse == GT_GAMEPAD_MOUSE_LEFT_STICK) || (mapping.mouse == GT_GAMEPAD_MOUSE_RIGHT_STICK))
    {
        int axis = mapping.mouse == GT_GAMEPAD_MOUSE_LEFT_STICK ? GT_GAMEPAD_AXIS_LEFT_X : GT_GAMEPAD_AXIS_RIGHT_X;
        float fx = (float)state.axes[axis] / 32767.0f;
        float fy = (float)state.axes[axis + 1] / 32767.0f;
        float magnitude = sqrtf((fx * fx) + (fy * fy));
        float dead_zone = (float)CLAMP(mapping.dead_zone, 0, 90) / 100.0f;
        m_dpad_frames = 0;

        if (magnitude > dead_zone)
        {
            float amount = (MIN(magnitude, 1.0f) - dead_zone) / (1.0f - dead_zone);
            float speed = (amount * amount * max_speed) / magnitude;
            x = fx * speed;
            y = fy * speed;
        }
    }
    else if (mapping.mouse == GT_GAMEPAD_MOUSE_DPAD)
    {
        int dx = ((state.buttons >> GT_GAMEPAD_INPUT_DPAD_RIGHT) & 1) - ((state.buttons >> GT_GAMEPAD_INPUT_DPAD_LEFT) & 1);
        int dy = ((state.buttons >> GT_GAMEPAD_INPUT_DPAD_DOWN) & 1) - ((state.buttons >> GT_GAMEPAD_INPUT_DPAD_UP) & 1);

        MoveDpadMouse(dx, dy, max_speed, m_dpad_frames, x, y);
    }
    else
    {
        Reset();
        return;
    }

    m_remainder[0] += x;
    m_remainder[1] += y;
    dx_out = (int)m_remainder[0];
    dy_out = (int)m_remainder[1];
    m_remainder[0] -= (float)dx_out;
    m_remainder[1] -= (float)dy_out;
}

void GamepadKeys::MoveDpadMouse(int dx, int dy, float max_speed, int& frames, float& x, float& y)
{
    if ((dx == 0) && (dy == 0))
    {
        frames = 0;
        return;
    }

    frames = MIN(frames + 1, k_gamepad_keys_dpad_ramp);
    float ramp = (float)frames / (float)k_gamepad_keys_dpad_ramp;
    float speed = max_speed * (0.1f + (0.9f * ramp)) * (((dx != 0) && (dy != 0)) ? 0.7071f : 1.0f);
    x += (float)dx * speed;
    y += (float)dy * speed;
}
