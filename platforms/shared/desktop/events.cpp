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

#include <SDL3/SDL.h>
#include "application.h"
#include "config.h"
#include "emu.h"
#include "emu_game.h"
#include "gamepad.h"
#include "gui.h"
#include "gui_filedialogs.h"
#include "game_focus.h"

#define EVENTS_IMPORT
#include "events.h"

static u16 input_last_buttons[GT_MAX_GAMEPADS] = { };
static bool input_updated = false;
static u16 mouse_buttons = 0;
static u16 gamepad_mouse_buttons = 0;
static GamepadKeys gamepad_keys[GT_MAX_GAMEPADS];
static float mouse_remainder_x = 0.0f;
static float mouse_remainder_y = 0.0f;
static bool keyboard_scancode_down[SDL_SCANCODE_COUNT] = { };

static void input_update(void);
static GT_GamePad_State input_build_state(int controller);
static u16 input_filter_opposing_directions(int controller, u16 buttons);
static void keyboard_send_key(SDL_Scancode scancode, bool pressed);
static bool keyboard_captures_event(const SDL_Event* event);
static bool keyboard_controller_uses_key(SDL_Scancode scancode);
static bool keyboard_modifiers_held(void);
static int mouse_get_controller(void);

void events_emu(const SDL_Event* event, bool shortcut_consumed)
{
    if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_KEY_UP)
    {
        SDL_Scancode scancode = event->key.scancode;

        // Keys already held by the Towns are released even when a menu has just taken focus
        if (event->type == SDL_EVENT_KEY_UP)
            keyboard_send_key(scancode, false);
        else if (keyboard_captures_event(event) && !shortcut_consumed && event->key.repeat == 0 &&
            !keyboard_controller_uses_key(scancode))
            keyboard_send_key(scancode, true);
    }

    if (gui_in_use && event->type != SDL_EVENT_MOUSE_BUTTON_UP)
        return;

    switch (event->type)
    {
        case SDL_EVENT_MOUSE_MOTION:
        {
            int controller = mouse_get_controller();

            if (controller < 0 || (!game_focus_pointer_captured() && !gui_main_window_hovered) ||
                emu_key_mapper_is_open() || emu_virtual_keyboard_is_open())
                break;

            float scale = (float)MAX(config_emulator.mouse_sensitivity, 1) / 6.0f;
            mouse_remainder_x += event->motion.xrel * scale;
            mouse_remainder_y += event->motion.yrel * scale;
            int x = (int)mouse_remainder_x;
            int y = (int)mouse_remainder_y;
            mouse_remainder_x -= (float)x;
            mouse_remainder_y -= (float)y;
            emu_set_mouse_delta((GT_Controllers)controller, x, y);
            break;
        }

        // Clicks outside the screen, like those on debugger windows, stay with the GUI
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        {
            u16 button = 0;

            if (event->button.button == SDL_BUTTON_LEFT)
                button = GT_GAMEPAD_A;
            else if (event->button.button == SDL_BUTTON_RIGHT)
                button = GT_GAMEPAD_B;

            if (event->type == SDL_EVENT_MOUSE_BUTTON_UP)
                mouse_buttons &= (u16)~button;
            else if ((game_focus_pointer_captured() || (gui_main_window_hovered && (gui_main_window_focused || !config_debug.debug))) &&
                !emu_key_mapper_is_open() && !emu_virtual_keyboard_is_open())
                mouse_buttons |= button;

            input_update();
            input_updated = true;
            break;
        }

        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        {
            input_update();
            input_updated = true;
            break;
        }

        default:
            break;
    }
}

void events_emu(void)
{
    if (input_updated || gui_in_use)
        return;

    SDL_PumpEvents();
    input_update();
    input_updated = true;
}

void events_update_gamepad_keys(bool move_mouse)
{
    VirtualKeyboard* keyboard = emu_get_core()->GetVirtualKeyboard();
    for (int pad = 0; pad < GT_MAX_GAMEPADS; pad++)
    {
        if (!keyboard->IsPadCaptured(pad))
            continue;

        if (pad == keyboard->GetPad() && (gui_in_use || gui_dialog_in_use || !SDL_GetKeyboardFocus() ||
            gui_file_dialog_is_active()))
            keyboard->ReleaseAll();
        else
        {
            GT_Host_Gamepad_State state = { };
            GT_Runtime_Info info;
            if (IsValidPointer(gamepad_controller[pad]))
                gamepad_read_state(gamepad_controller[pad], &state);
            emu_get_runtime(info);
            keyboard->UpdateGamepad(pad, state, info.frame_time);
        }

        input_update();
    }

    if ((emu_game_get(Emu_Game_Setting_GamepadUse1) != GT_GAMEPAD_USE_KEYS) &&
        (emu_game_get(Emu_Game_Setting_GamepadUse2) != GT_GAMEPAD_USE_KEYS))
        return;

    bool active = events_is_keyboard_active() && SDL_GetKeyboardFocus() && !gui_file_dialog_is_active() &&
        !emu_key_mapper_is_open();
    int mouse = mouse_get_controller();
    GT_Gamepad_Output output = { };

    for (int pad = 0; pad < GT_MAX_GAMEPADS; pad++)
    {
        SDL_Gamepad* controller = gamepad_controller[pad];

        if (!active || !IsValidPointer(controller) || gamepad_keyboard_captured(pad) ||
            (emu_game_get(Emu_Game_Setting_GamepadUse1 + pad) != GT_GAMEPAD_USE_KEYS))
        {
            gamepad_keys[pad].Reset();
            continue;
        }

        GT_Host_Gamepad_State state;
        GT_Gamepad_Mapping mapping;
        gamepad_read_state(controller, &state);
        emu_game_get_gamepad(pad, &mapping);
        gamepad_keys[pad].Update(state, mapping, output);

        if (move_mouse && (mouse >= 0))
        {
            int dx, dy;
            gamepad_keys[pad].MoveMouse(state, mapping, dx, dy);

            if ((dx != 0) || (dy != 0))
                emu_set_mouse_delta((GT_Controllers)mouse, dx, dy);
        }
        else
            gamepad_keys[pad].Reset();
    }

    emu_get_core()->GetKeyMap()->SetPadKeys(output.keys);

    if (mouse < 0)
        output.mouse_buttons = 0;

    if (gamepad_mouse_buttons != output.mouse_buttons)
    {
        gamepad_mouse_buttons = output.mouse_buttons;
        input_update();
    }
}

void events_sync_input(void)
{
    events_release_keyboard();
    events_release_mouse();
    SDL_PumpEvents();
    input_update();
}

void events_update_keyboard_layout(void)
{
    static u32 chars[GT_HOST_KEY_COUNT][GT_KEY_MAP_LEVELS];
#if defined(__APPLE__)
    static const SDL_Keymod k_level_mod = SDL_KMOD_ALT;
    static const u16 k_level_keys[] = { SDL_SCANCODE_LALT, SDL_SCANCODE_RALT };
#else
    static const SDL_Keymod k_level_mod = SDL_KMOD_MODE;
    static const u16 k_level_keys[] = { SDL_SCANCODE_RALT };
#endif
    static const SDL_Keymod k_mods[GT_KEY_MAP_LEVELS] = { SDL_KMOD_NONE, SDL_KMOD_SHIFT, k_level_mod,
        (SDL_Keymod)(k_level_mod | SDL_KMOD_SHIFT) };

    memset(chars, 0, sizeof(chars));

    for (int usage = 0; usage < GT_HOST_KEY_COUNT; usage++)
    {
        if (!KeyMap::IsLayoutHostKey((u16)usage))
            continue;

        for (int level = 0; level < GT_KEY_MAP_LEVELS; level++)
        {
            SDL_Keycode key = SDL_GetKeyFromScancode((SDL_Scancode)usage, k_mods[level], false);

            if ((key & SDLK_SCANCODE_MASK) == 0)
                chars[usage][level] = (u32)key;
        }
    }

    emu_set_host_chars(&chars[0][0], k_level_keys, (int)(sizeof(k_level_keys) / sizeof(k_level_keys[0])));
    emu_set_keyboard_layout(config_input.keyboard_layout);
}

void events_release_keyboard(void)
{
    memset(keyboard_scancode_down, 0, sizeof(keyboard_scancode_down));
    emu_release_all_host_keys();
}

void events_release_mouse(void)
{
    int controller = mouse_get_controller();

    mouse_buttons = 0;
    mouse_remainder_x = 0.0f;
    mouse_remainder_y = 0.0f;

    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
        gamepad_keys[i].Reset();

    if (controller >= 0)
    {
        emu_clear_mouse((GT_Controllers)controller);

        if (gamepad_mouse_buttons != 0)
        {
            GT_GamePad_State state = input_build_state(controller);
            state.buttons &= GT_GAMEPAD_A | GT_GAMEPAD_B;
            emu_set_gamepad_state((GT_Controllers)controller, state);
        }
    }

    gamepad_mouse_buttons = 0;
}

bool events_is_keyboard_active(void)
{
    return gui_main_window_focused && !gui_in_use && !gui_dialog_in_use && !emu_is_empty();
}

bool events_is_keyboard_captured(void)
{
    return config_debug.debug && events_is_keyboard_active();
}

void events_reset_input(void)
{
    input_updated = false;
}

bool events_input_updated(void)
{
    return input_updated;
}

static void input_update(void)
{
    for (int controller = 0; controller < GT_MAX_GAMEPADS; controller++)
    {
        GT_GamePad_State state = { 0 };
        int type = emu_get_pad_type((GT_Controllers)controller);

        if (type != GT_CONTROLLER_NONE)
            state = input_build_state(controller);

        if (type == GT_CONTROLLER_MOUSE)
        {
            state.buttons &= GT_GAMEPAD_A | GT_GAMEPAD_B;

            if (controller == mouse_get_controller())
                state.buttons |= mouse_buttons | gamepad_mouse_buttons;
        }

        state.buttons = input_filter_opposing_directions(controller, state.buttons);
        emu_set_gamepad_state((GT_Controllers)controller, state);
        input_last_buttons[controller] = state.buttons;
    }
}

static GT_GamePad_State input_build_state(int controller)
{
    GT_GamePad_State state = { 0 };
    bool six_button = emu_get_pad_type((GT_Controllers)controller) == GT_CONTROLLER_6_BUTTON_GAMEPAD;

    if (emu_game_get(Emu_Game_Setting_Keyboard1 + controller) == config_KeyboardMode_Gamepad &&
        !keyboard_modifiers_held())
    {
        const bool* keyboard = SDL_GetKeyboardState(NULL);
        const config_Input_Keyboard& keys = config_input_keyboard[controller];
        SDL_Scancode key_A = six_button ? keys.key_6_A : keys.key_A;
        SDL_Scancode key_B = six_button ? keys.key_6_B : keys.key_B;

        if (keyboard[keys.key_left]) state.buttons |= GT_GAMEPAD_LEFT;
        if (keyboard[keys.key_right]) state.buttons |= GT_GAMEPAD_RIGHT;
        if (keyboard[keys.key_up]) state.buttons |= GT_GAMEPAD_UP;
        if (keyboard[keys.key_down]) state.buttons |= GT_GAMEPAD_DOWN;
        if (keyboard[keys.key_select]) state.buttons |= GT_GAMEPAD_SELECT;
        if (keyboard[keys.key_run]) state.buttons |= GT_GAMEPAD_RUN;
        if (keyboard[key_A]) state.buttons |= GT_GAMEPAD_A;
        if (keyboard[key_B]) state.buttons |= GT_GAMEPAD_B;
        if (keyboard[keys.key_C]) state.buttons |= GT_GAMEPAD_C;
        if (keyboard[keys.key_X]) state.buttons |= GT_GAMEPAD_X;
        if (keyboard[keys.key_Y]) state.buttons |= GT_GAMEPAD_Y;
        if (keyboard[keys.key_Z]) state.buttons |= GT_GAMEPAD_Z;
        if (keyboard[keys.key_zoom]) state.buttons |= GT_GAMEPAD_ZOOM;
    }

    SDL_Gamepad* gamepad = gamepad_controller[controller];

    if (!IsValidPointer(gamepad) || gamepad_keyboard_captured(controller) ||
        (emu_game_get(Emu_Game_Setting_GamepadUse1 + controller) == GT_GAMEPAD_USE_KEYS))
        return state;

    const config_Input_Gamepad& mapping = config_input_gamepad[controller];
    int button_A = six_button ? mapping.gamepad_6_A : mapping.gamepad_A;
    int button_B = six_button ? mapping.gamepad_6_B : mapping.gamepad_B;

    if (gamepad_get_button(gamepad, mapping.gamepad_select)) state.buttons |= GT_GAMEPAD_SELECT;
    if (gamepad_get_button(gamepad, mapping.gamepad_run)) state.buttons |= GT_GAMEPAD_RUN;
    if (gamepad_get_button(gamepad, button_A)) state.buttons |= GT_GAMEPAD_A;
    if (gamepad_get_button(gamepad, button_B)) state.buttons |= GT_GAMEPAD_B;
    if (gamepad_get_button(gamepad, mapping.gamepad_C)) state.buttons |= GT_GAMEPAD_C;
    if (gamepad_get_button(gamepad, mapping.gamepad_X)) state.buttons |= GT_GAMEPAD_X;
    if (gamepad_get_button(gamepad, mapping.gamepad_Y)) state.buttons |= GT_GAMEPAD_Y;
    if (gamepad_get_button(gamepad, mapping.gamepad_Z)) state.buttons |= GT_GAMEPAD_Z;
    if (gamepad_get_button(gamepad, mapping.gamepad_zoom)) state.buttons |= GT_GAMEPAD_ZOOM;

    if (mapping.gamepad_directional == 0 || mapping.gamepad_directional == 2)
    {
        if (SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_LEFT))
            state.buttons |= GT_GAMEPAD_LEFT;

        if (SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT))
            state.buttons |= GT_GAMEPAD_RIGHT;

        if (SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_UP))
            state.buttons |= GT_GAMEPAD_UP;

        if (SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_DOWN))
            state.buttons |= GT_GAMEPAD_DOWN;
    }

    if (mapping.gamepad_directional == 1 || mapping.gamepad_directional == 2)
    {
        int x = SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)mapping.gamepad_x_axis);
        int y = SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)mapping.gamepad_y_axis);

        if (mapping.gamepad_invert_x_axis) x = -x;
        if (mapping.gamepad_invert_y_axis) y = -y;

        const int dead_zone = 8000;

        if (x < -dead_zone) state.buttons |= GT_GAMEPAD_LEFT;
        if (x > dead_zone) state.buttons |= GT_GAMEPAD_RIGHT;
        if (y < -dead_zone) state.buttons |= GT_GAMEPAD_UP;
        if (y > dead_zone) state.buttons |= GT_GAMEPAD_DOWN;
    }

    return state;
}

static u16 input_filter_opposing_directions(int controller, u16 buttons)
{
    if (config_input.allow_up_down)
        return buttons;

    u16 previous = input_last_buttons[controller];

    if ((buttons & GT_GAMEPAD_UP) && (buttons & GT_GAMEPAD_DOWN))
    {
        if (previous & GT_GAMEPAD_UP)
            buttons = (u16)(buttons & ~GT_GAMEPAD_DOWN);
        else if (previous & GT_GAMEPAD_DOWN)
            buttons = (u16)(buttons & ~GT_GAMEPAD_UP);
        else
            buttons = (u16)(buttons & ~GT_GAMEPAD_DOWN);
    }

    if ((buttons & GT_GAMEPAD_LEFT) && (buttons & GT_GAMEPAD_RIGHT))
    {
        if (previous & GT_GAMEPAD_LEFT)
            buttons = (u16)(buttons & ~GT_GAMEPAD_RIGHT);
        else if (previous & GT_GAMEPAD_RIGHT)
            buttons = (u16)(buttons & ~GT_GAMEPAD_LEFT);
        else
            buttons = (u16)(buttons & ~GT_GAMEPAD_RIGHT);
    }

    return buttons;
}

static bool keyboard_captures_event(const SDL_Event* event)
{
    if (event->type != SDL_EVENT_KEY_DOWN && event->type != SDL_EVENT_KEY_UP)
        return false;

    if (!events_is_keyboard_active())
        return false;

    return (gui_main_window_sdl_window_id == 0) || (event->key.windowID == gui_main_window_sdl_window_id);
}

static void keyboard_send_key(SDL_Scancode scancode, bool pressed)
{
    if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_SCANCODE_COUNT)
        return;

    if (keyboard_scancode_down[scancode] == pressed)
        return;

    keyboard_scancode_down[scancode] = pressed;

    if (pressed)
        emu_host_key_pressed((int)scancode);
    else
        emu_host_key_released((int)scancode);
}

// Keys bound to a gamepad driven by the keyboard never reach the Towns keyboard
static bool keyboard_controller_uses_key(SDL_Scancode scancode)
{
    if (keyboard_modifiers_held())
        return false;

    for (int controller = 0; controller < GT_MAX_GAMEPADS; controller++)
    {
        int type = emu_get_pad_type((GT_Controllers)controller);

        if (emu_game_get(Emu_Game_Setting_Keyboard1 + controller) != config_KeyboardMode_Gamepad || type == GT_CONTROLLER_NONE)
            continue;

        const config_Input_Keyboard& keys = config_input_keyboard[controller];
        bool six_button = type == GT_CONTROLLER_6_BUTTON_GAMEPAD;
        const SDL_Scancode mapped[12] =
        {
            six_button ? keys.key_6_A : keys.key_A, six_button ? keys.key_6_B : keys.key_B, keys.key_left,
            keys.key_right, keys.key_up, keys.key_down, keys.key_select, keys.key_run, keys.key_C, keys.key_X,
            keys.key_Y, keys.key_Z
        };
        int count = six_button ? 12 : (type == GT_CONTROLLER_MOUSE ? 2 : 8);

        for (int i = 0; i < count; i++)
        {
            if (mapped[i] == scancode)
                return true;
        }

        if (type == GT_CONTROLLER_MARTY_GAMEPAD && keys.key_zoom == scancode)
            return true;
    }

    return false;
}

static bool keyboard_modifiers_held(void)
{
    return (SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0;
}

static int mouse_get_controller(void)
{
    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        if (emu_get_pad_type((GT_Controllers)i) == GT_CONTROLLER_MOUSE)
            return i;
    }

    return -1;
}

