// The disc and the boot (boot.cpp): what a platform's start-up calls besides runtime.h's disc
// functions. findDisc and startTb come from the platform's start-up (main.cpp on the PC).
#pragma once
#include <string>

#include "ctx.h"

namespace rt {

// the disc number (0 = disc 1) of an image of a release built in (revision 0), or -1; *idOut its game ID
int imageDiscNumber(const std::string& path, std::string* idOut = nullptr);
// "" if the image is disc 2 of the release with game ID `first` ("" = any), else why not
std::string secondProblem(const std::string& path, const std::string& first);
// the discs given on the command line, each taken as the disc it is
void sortGivenDiscs(std::string& d1, std::string& d2);
std::string& discSecondGiven();  // disc 2 given for this start (--disc2), "" if none
void discSetPath(int number, const std::string& path);  // the image of disc `number` (0 = disc 1)
void discFindSecond();  // at boot: disc 2 for disc 1, logged
void loadFst();         // the disc's file list (discFileAt)
u32 bootDisc();         // main.dol loaded, low memory set up: the entry point

// from the platform's start-up
std::string findDisc(int number = 0, const std::string& gameId = {});  // an image in the usual folders
u64 startTb();  // the time base when the session started

}  // namespace rt
