#pragma once
// The session log's start lines about the build, the PC and the display (sysinfo.cpp).
namespace rt::sysinfo {
void logStart();    // the build's commit and package, how it was started; CPU threads / AVX2, RAM, GPU driver and video memory
void logDisplay();  // the window's display (mode, refresh, HDR) and the window, once Aurora is up
void logMemory();   // the memory the program uses now and the most so far, its video memory, what the PC has free
// Windows: the window's monitor is driven by another graphics adapter than the one the game renders on
// (a laptop's integrated chip showing what its dedicated one draws: every frame crosses between them).
// Before the window exists: the rendering adapter drives no monitor at all. Elsewhere false.
bool framesCrossGpus();
bool vsyncOn();  // the V-Sync setting as it applies now (Auto: on when framesCrossGpus)
}  // namespace rt::sysinfo
