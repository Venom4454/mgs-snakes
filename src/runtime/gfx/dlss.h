// NVIDIA DLSS (dlss.cpp): Windows, Direct3D 12, RTX GPUs; builds without the SDK have none
#pragma once
#include <string>

namespace rt::gfx::dlss {
void beforeDevice();     // before Aurora starts (tests: Direct3D's debug layer)
void init();             // after Aurora is up: can this PC have it?
void update();           // between frames: the setting (settings::Settings::dlss) applied, NGX started when wanted
void shutdown();
bool built();            // this build has it
bool capable();          // an NVIDIA card on Direct3D 12, nothing failed so far
std::string status();    // for the menu: "on", "it needs an NVIDIA GeForce RTX graphics card", ...
std::string perfText();  // for the log's perf line; empty when off
}  // namespace rt::gfx::dlss
