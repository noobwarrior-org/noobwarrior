# Copyright (C) 2026 Hattozo
#
# This file is part of noobWarrior.
#
# noobWarrior is free software; you can redistribute it and/or
# modify it under the terms of the GNU Lesser General Public
# License as published by the Free Software Foundation; either
# version 3 of the License, or (at your option) any later version.
#
# noobWarrior is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
# Lesser General Public License for more details.
#
# You should have received a copy of the GNU Lesser General Public
# License along with noobWarrior; if not, see
# <https://www.gnu.org/licenses/>.
# === noobWarrior ===
# File: FindLibJuice.cmake
# Description: Hands Core's pinned libjuice (which also backs the TURN relay) to
#              libdatachannel, so the two never link duplicate juice_* symbols.

if (NOT TARGET noobwarrior_voice_juice)
    set(LibJuice_FOUND FALSE)
    if (LibJuice_FIND_REQUIRED)
        message(FATAL_ERROR "Core's noobwarrior_voice_juice target is unavailable")
    endif()
    return()
endif()

if (NOT TARGET LibJuice::LibJuice)
    add_library(LibJuice::LibJuice INTERFACE IMPORTED GLOBAL)
    set_property(TARGET LibJuice::LibJuice PROPERTY
        INTERFACE_LINK_LIBRARIES noobwarrior_voice_juice)
endif()

set(LibJuice_VERSION "1.7.0")
set(LibJuice_FOUND TRUE)
