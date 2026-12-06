// ORION Media Center - Per-game settings written to existing emulator configuration files.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

namespace hui::orion
{

// Zero when this emulator build's existing file has no editable Video scale.
int ps5sx3_resolution_scale(const std::string &app_root, const std::string &serial);
// Updates only the existing Video setting and leaves other YAML byte-for-byte.
bool set_ps5sx3_resolution_scale(const std::string &app_root, const std::string &serial, int scale);

int ps5sx2_resolution_multiplier(const std::string &game_path);
bool set_ps5sx2_resolution_multiplier(const std::string &game_path, int multiplier);

} // namespace hui::orion
