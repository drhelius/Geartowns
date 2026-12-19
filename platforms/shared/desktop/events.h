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

#ifndef EVENTS_H
#define EVENTS_H

#include <SDL3/SDL.h>

#ifdef EVENTS_IMPORT
    #define EXTERN
#else
    #define EXTERN extern
#endif

EXTERN void events_emu(const SDL_Event* event, bool shortcut_consumed);
EXTERN void events_emu(void);
EXTERN void events_update_gamepad_keys(bool move_mouse);
EXTERN void events_sync_input(void);
EXTERN void events_update_keyboard_layout(void);
EXTERN void events_release_keyboard(void);
EXTERN void events_release_mouse(void);
EXTERN bool events_is_keyboard_active(void);
EXTERN bool events_is_keyboard_captured(void);
EXTERN void events_reset_input(void);
EXTERN bool events_input_updated(void);

#undef EVENTS_IMPORT
#undef EXTERN
#endif /* EVENTS_H */
