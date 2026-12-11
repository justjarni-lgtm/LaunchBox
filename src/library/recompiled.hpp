// ORION Media Center - Identify native PS5 recompilations.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace hui::library
{

struct Title;

// Native PS5 recompilations with published title IDs.
bool is_recompiled_game(const Title &title);

} // namespace hui::library
