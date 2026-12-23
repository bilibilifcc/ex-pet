#pragma once

// Startup runs before the UI is created. Later SD/NVS work runs on the worker.
void wallpaper_service_start();
void wallpaper_files_changed();
