/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 */
#pragma once

#include "gs2.hpp"
#include "util/SystemSettings.hpp"

#include <string>

class computer_t;

void init_hostfst(computer_t *computer, SlotType_t slot);

/** Resolved Host FST root (GS2HostFiles if unset). */
std::string hostfst_resolved_dir();

// Call between guest operations. Empty means success, otherwise show the error.
std::string hostfst_apply_dir(const std::string &path);
std::string hostfst_apply_access(HostOS os, HostAccess access);
bool hostfst_prepare_dir();
HostAccess hostfst_access(HostOS os);
