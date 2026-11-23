/* -*- C++ -*-
 *
 *  Launcher.h - OnVita's own screens: the game list and the return prompt
 *
 *  Copyright (C) 2026 OnVita contributors
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */
#pragma once

#include <SDL2/SDL_render.h>
#include <functional>
#include <string>
#include <vector>

const char *const KIRIKIRI_ARG = "--kirikiri";

// Lists the game folders directly under roots and lets the user pick one and
// edit its options, which are kept in the folder's ons_args file for the engine
// to read, and OnVita's own settings. Returns the engine arguments for the
// chosen game, or nothing if the window closed. A Kirikiri game is returned as
// KIRIKIRI_ARG followed by the arguments for that engine.
std::vector<std::string> runLauncher(const std::vector<std::string> &roots);

// Asks over the game screen, which background draws, whether to leave the game
// for the game list. Input meant for the prompt is consumed; other events are
// put back for the engine. Returns true if the user chose to leave.
bool askReturnToList(SDL_Renderer *renderer, bool confirm_cross, const std::function<void()> &background);
