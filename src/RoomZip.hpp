// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "GameFiles.hpp"

namespace saga {
// Expose supported files from classic, uncompressed ZIPs as seekable,
// read-only views. Names are catalog labels and are never extracted.
void appendRoomZips(GameFiles& catalog,unsigned game);
}
