#pragma once
#include "nixie_assets.h"

// 只在 SD FAT 挂载期间调用。
const NixieAssets *clock_assets_load();
